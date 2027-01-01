// Turns what the mirror senders deliver into pictures on the screen.
#include "app.h"
#include "h264.h"
#include "jpeg_info.h"
#include "mirror_server.h"
#include "net.h"
#include "screen.h"
#include "sys.h"
#include "video.h"
#include "yuv.h"

#include "driver/jpeg_decode.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { JPEG_WIDTH_MAX = 1920, JPEG_HEIGHT_MAX = 1088 };

static const char *TAG = "video";
static jpeg_decoder_handle_t engine;
static uint8_t *pixels;             // packed YUV or RGB565, aligned for the accelerators
static size_t pixels_size;
static bool mjpeg, skipped;
static unsigned count, dropped;
static uint32_t since, working;

static bool room(size_t size)
{
    size = (size + 127) & ~(size_t)127;
    if (size <= pixels_size) return true;
    screen_forget();
    free(pixels);
    pixels = heap_caps_aligned_calloc(128, 1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    pixels_size = pixels ? size : 0;
    return pixels != NULL;
}

static void report(void)
{
    uint32_t now = sys_ms();
    if (now - since < 5000) return;
    ESP_LOGI(TAG, "%u pictures/s, %u ms each, %u not shown, %s", (count * 1000 + 500) / (unsigned)(now - since),
             count ? (unsigned)working / count : 0, dropped, mjpeg ? "JPEG" : h264_quick() ? "quick decoder" : "full decoder");
    count = dropped = 0;
    working = 0;
    since = now;
}

void video_begin(const char *name)
{
    status_t *s = status_lock();
    snprintf(s->device, sizeof(s->device), "%s", name);
    s->title[0] = s->artist[0] = '\0';
    s->picture = true;
    status_unlock();
    count = dropped = 0;
    working = 0;
    skipped = false;
    since = sys_ms();
    screen_allow(true);
}

void video_end(void)
{
    screen_end();
    status_t *s = status_lock();
    s->picture = false;
    status_unlock();
}

bool video_jpeg(const uint8_t *data, size_t length, bool turn)
{
    jpeg_info_t info;
    uint32_t began = sys_ms(), written;
    if (!engine) {
        const jpeg_decode_engine_cfg_t cfg = {.timeout_ms = 200};
        if (jpeg_new_decoder_engine(&cfg, &engine) != ESP_OK) engine = NULL;
    }
    if (!engine || !jpeg_info(data, length, &info) || info.progressive || info.width > JPEG_WIDTH_MAX || info.height > JPEG_HEIGHT_MAX) return false;
    int w = (info.width + 15) & ~15, h = (info.height + 15) & ~15;
    if (!room((size_t)w * (size_t)h * 2)) return false;
    const jpeg_decode_cfg_t cfg = {
        .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,
        .rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
        .conv_std = JPEG_YUV_RGB_CONV_STD_BT601,
    };
    esp_err_t err = jpeg_decoder_process(engine, &cfg, data, (uint32_t)length, pixels, (uint32_t)pixels_size, &written);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "JPEG %dx%d: %s", info.width, info.height, esp_err_to_name(err));
        return false;
    }
    bool ok = screen_show(&(picture_t){.pixels = pixels, .buffer_w = w, .buffer_h = h, .width = info.width & ~1, .height = info.height & ~1, .fill = turn});
    count++;
    working += sys_ms() - began;
    report();
    return ok;
}

// ---- phones

static bool begin(const hello_t *hello)
{
    if (!stage_take(SHOW_MIRROR, mirror_stop)) return false;
    mjpeg = hello->codec == CODEC_MJPEG;
    ESP_LOGI(TAG, "%s sends %dx%d at %d/s", hello->name, hello->width, hello->height, hello->fps);
    video_begin(hello->name);
    return true;
}

static void config(const uint8_t *data, size_t length)
{
    if (!h264_config(data, length)) status_notice("这部手机的画面格式不支持", "The phone's picture format is not supported");
}

static bool picture(const uint8_t *data, size_t length, bool key, bool behind)
{
    (void)key;
    if (mjpeg) return video_jpeg(data, length, true);
    h264_picture_t p;
    uint32_t began = sys_ms();
    int got = h264_decode(data, length, &p);
    if (got <= 0) return got == 0;
    count++;
    // Every picture has to be decoded, the next one builds on it. When more
    // are waiting, showing every second one is enough.
    if (behind && !skipped) {
        skipped = true;
        dropped++;
    } else {
        skipped = false;
        int w = p.width & ~1, h = p.height & ~1;
        if (room((size_t)w * (size_t)h * 3 / 2)) {
            yuv_pack(p.y, p.y_stride, p.u, p.v, p.uv_stride, w, h, pixels);
            screen_show(&(picture_t){.pixels = pixels, .yuv = true, .full_range = h264_full_range(), .bt709 = h264_bt709(),
                                     .buffer_w = w, .buffer_h = h, .width = w, .height = h, .fill = true});
        }
    }
    working += sys_ms() - began;
    report();
    return true;
}

static void end(void)
{
    h264_close();
    video_end();
    stage_release(SHOW_MIRROR);
}

static bool self(mirror_self_t *out)
{
    uint8_t mac[6];
    memset(out, 0, sizeof(*out));
    if (!net_connected()) return false;
    esp_efuse_mac_get_default(mac);
    snprintf(out->id, sizeof(out->id), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(out->name, sizeof(out->name), "%s", settings.name);
    snprintf(out->ip, sizeof(out->ip), "%s", net_ip());
    out->port = MIRROR_TCP_PORT;
    out->short_edge = settings.short_edge;
    out->fps = 30;
    return true;
}

void video_start(void)
{
    static const mirror_sink_t sink = {.begin = begin, .config = config, .picture = picture, .end = end};
    mirror_start(self, &sink);
}
