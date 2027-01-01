#include "h264.h"
#include "h264_info.h"
#include "sys.h"

#include "esp_h264_dec_sw.h"
#include "esp_log.h"

#include <stdlib.h>
#include <string.h>

enum { PIXELS_MAX = 1280 * 736 };

static const char *TAG = "h264";
static h264_info_t info;
static bool known;
static esp_h264_dec_handle_t quick;
static h264_full_t *full;
static uint8_t *header;             // parameter sets, the quick decoder takes them in front of a picture
static size_t header_length;
static bool header_due;
static uint8_t *joined;
static size_t joined_size;

bool h264_quick(void) { return quick != NULL; }
bool h264_full_range(void) { return info.full_range; }
bool h264_bt709(void) { return info.bt709; }

void h264_close(void)
{
    if (quick) {
        esp_h264_dec_close(quick);
        esp_h264_dec_del(quick);
        quick = NULL;
    }
    h264_full_close(full);
    full = NULL;
    free(header);
    free(joined);
    header = joined = NULL;
    header_length = joined_size = 0;
    known = header_due = false;
}

static bool open_quick(void)
{
    const esp_h264_dec_cfg_sw_t cfg = {.pic_type = ESP_H264_RAW_FMT_I420};
    if (esp_h264_dec_sw_new(&cfg, &quick) != ESP_H264_ERR_OK) {
        quick = NULL;
        return false;
    }
    if (esp_h264_dec_open(quick) == ESP_H264_ERR_OK) return true;
    esp_h264_dec_del(quick);
    quick = NULL;
    return false;
}

bool h264_config(const uint8_t *data, size_t length)
{
    h264_info_t next;
    if (!h264_info(data, length, &next)) return known;      // only a picture parameter set, or nothing new
    bool same = known && header_length == length && !memcmp(header, data, length);
    if (same) {
        header_due = true;
        return true;
    }
    h264_close();
    if (next.coded_width * next.coded_height > PIXELS_MAX) {
        ESP_LOGW(TAG, "%dx%d is too large", next.width, next.height);
        return false;
    }
    header = sys_alloc(length);
    if (!header) return false;
    memcpy(header, data, length);
    header_length = length;
    header_due = true;
    info = next;
    known = true;
    if (!info.simple || !open_quick()) full = h264_full_open();
    ESP_LOGI(TAG, "%dx%d, profile %d%s, %s decoder", info.width, info.height, info.profile, info.simple ? " constrained" : "",
             quick ? "quick" : "full");
    return quick || full;
}

static int decode_quick(const uint8_t *data, size_t length, h264_picture_t *out)
{
    esp_h264_dec_in_frame_t in = {.raw_data = {.buffer = (uint8_t *)data, .len = (uint32_t)length}};
    int got = 0;
    while (in.raw_data.len) {
        esp_h264_dec_out_frame_t frame = {0};
        if (esp_h264_dec_process(quick, &in, &frame) != ESP_H264_ERR_OK) return -1;
        if (!in.consume) break;
        in.raw_data.buffer += in.consume;
        in.raw_data.len -= in.consume < in.raw_data.len ? in.consume : in.raw_data.len;
        if (!frame.out_size) continue;
        // Whole macroblocks or the cropped picture: the size tells.
        bool whole = frame.out_size >= (uint32_t)info.coded_width * (uint32_t)info.coded_height * 3 / 2;
        int w = whole ? info.coded_width : info.width, h = whole ? info.coded_height : info.height;
        if (frame.out_size < (uint32_t)w * (uint32_t)h * 3 / 2) return -1;
        const uint8_t *u = frame.outbuf + w * h, *v = u + w * h / 4;
        int x = whole ? info.crop_x : 0, y = whole ? info.crop_y : 0;
        *out = (h264_picture_t){frame.outbuf + y * w + x, u + y / 2 * (w / 2) + x / 2, v + y / 2 * (w / 2) + x / 2,
                                w, w / 2, info.width, info.height};
        got = 1;
    }
    return got;
}

int h264_decode(const uint8_t *data, size_t length, h264_picture_t *out)
{
    if (!known) {
        // The parameter sets may come inside the first picture.
        if (!h264_config(data, length)) return -1;
        header_due = false;
    }
    if (header_due && header) {
        size_t total = header_length + length;
        if (total > joined_size) {
            free(joined);
            joined_size = (total + 65535) & ~(size_t)65535;
            joined = sys_alloc(joined_size);
            if (!joined) {
                joined_size = 0;
                return -1;
            }
        }
        memcpy(joined, header, header_length);
        memcpy(joined + header_length, data, length);
        data = joined;
        length = total;
        header_due = false;
    }
    int got = quick ? decode_quick(data, length, out) : full ? h264_full_decode(full, data, length, out) : -1;
    if (got < 0) header_due = true;
    if (got < 0 && quick && !full) {
        // It may use something the quick decoder does not know. Go on with the other one.
        static int failures;
        if (++failures < 3) return -1;
        failures = 0;
        ESP_LOGW(TAG, "Switching to the full decoder");
        esp_h264_dec_close(quick);
        esp_h264_dec_del(quick);
        quick = NULL;
        full = h264_full_open();
    }
    return got;
}
