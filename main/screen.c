#include "screen.h"
#include "app.h"
#include "board.h"
#include "fit.h"
#include "sys.h"

#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "src/core/lv_refr_private.h"

#include <pthread.h>
#include <string.h>

static const char *TAG = "screen";
static ppa_client_handle_t ppa;
static volatile bool in_front, allowed = true;
// Whoever needs both takes the LVGL lock first.
static pthread_mutex_t drawing = PTHREAD_MUTEX_INITIALIZER;
static uint32_t drawn[BOARD_BUFFERS];   // what area the picture in each buffer covers
static picture_t last;

static void on_tap(lv_event_t *e)
{
    (void)e;
    screen_allow(false);
}

void screen_init(void)
{
    const ppa_client_config_t client = {.oper_type = PPA_OPERATION_SRM};
    ESP_ERROR_CHECK(ppa_register_client(&client, &ppa));
    board_lock(0);
    lv_obj_add_event_cb(lv_layer_top(), on_tap, LV_EVENT_CLICKED, NULL);
    board_unlock();
}

// While a picture is in front LVGL keeps running for the touch screen, but
// has nothing to draw, and its top layer catches the taps.
static void front(bool picture)
{
    board_lock(0);
    pthread_mutex_lock(&drawing);
    bool change = in_front != picture && (!picture || allowed);
    if (change && picture) {
        lv_inv_area(NULL, NULL);
        lv_display_enable_invalidation(NULL, false);
        lv_obj_add_flag(lv_layer_top(), LV_OBJ_FLAG_CLICKABLE);
        memset(drawn, 0, sizeof(drawn));
    } else if (change) {
        lv_obj_remove_flag(lv_layer_top(), LV_OBJ_FLAG_CLICKABLE);
        lv_display_enable_invalidation(NULL, true);
        lv_obj_invalidate(lv_screen_active());
    }
    if (change) in_front = picture;
    pthread_mutex_unlock(&drawing);
    board_unlock();
    if (change && picture) sys_sleep(5);        // the last piece LVGL drew is still being copied
}

bool screen_busy(void) { return in_front; }

void screen_forget(void)
{
    pthread_mutex_lock(&drawing);
    last.pixels = NULL;
    pthread_mutex_unlock(&drawing);
}

void screen_end(void)
{
    screen_forget();
    front(false);
}

static bool draw(const picture_t *p)
{
    fit_t f;
    int w = p->turns & 1 ? p->height : p->width, h = p->turns & 1 ? p->width : p->height;
    // Placement is worked out for the upright picture.
    if (!fit_picture(w, h, SCREEN_WIDTH, SCREEN_HEIGHT, p->fill, &f)) return false;
    int turns = p->turns + (f.turned ? (settings.flipped ? 3 : 1) : 0);
    // Back to the picture as it lies in memory.
    int block_w = p->turns & 1 ? f.in_h : f.in_w, block_h = p->turns & 1 ? f.in_w : f.in_h;
    int block_x = (p->width - block_w) / 4 * 2, block_y = (p->height - block_h) / 4 * 2;

    int index;
    uint16_t *to = board_buffer(&index);
    uint32_t area = 1u << 31 | (uint32_t)f.out_w << 15 | (uint32_t)f.out_h;
    if (drawn[index] != area) {
        drawn[index] = area;
        memset(to, 0, BOARD_BUFFER_SIZE);
        esp_cache_msync(to, BOARD_BUFFER_SIZE, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }
    // The accelerator turns counter-clockwise.
    static const ppa_srm_rotation_angle_t angles[] = {
        PPA_SRM_ROTATION_ANGLE_0, PPA_SRM_ROTATION_ANGLE_270, PPA_SRM_ROTATION_ANGLE_180, PPA_SRM_ROTATION_ANGLE_90,
    };
    const ppa_srm_oper_config_t op = {
        .in = {.buffer = p->pixels, .pic_w = (uint32_t)p->buffer_w, .pic_h = (uint32_t)p->buffer_h,
               .block_w = (uint32_t)block_w, .block_h = (uint32_t)block_h,
               .block_offset_x = (uint32_t)block_x, .block_offset_y = (uint32_t)block_y,
               .srm_cm = p->yuv ? PPA_SRM_COLOR_MODE_YUV420 : PPA_SRM_COLOR_MODE_RGB565,
               .yuv_range = p->full_range ? PPA_COLOR_RANGE_FULL : PPA_COLOR_RANGE_LIMIT,
               .yuv_std = p->bt709 ? PPA_COLOR_CONV_STD_RGB_YUV_BT709 : PPA_COLOR_CONV_STD_RGB_YUV_BT601},
        .out = {.buffer = to, .buffer_size = BOARD_BUFFER_SIZE, .pic_w = SCREEN_WIDTH, .pic_h = SCREEN_HEIGHT,
                .block_offset_x = (uint32_t)f.out_x, .block_offset_y = (uint32_t)f.out_y, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .rotation_angle = angles[turns & 3],
        .scale_x = f.sixteenths / 16.0f,
        .scale_y = f.sixteenths / 16.0f,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    esp_err_t err = ppa_do_scale_rotate_mirror(ppa, &op);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%dx%d at %d/16: %s", p->width, p->height, f.sixteenths, esp_err_to_name(err));
        return false;
    }
    board_show(index);
    return true;
}

static bool redraw(void)
{
    front(true);
    pthread_mutex_lock(&drawing);
    bool ok = !in_front || !last.pixels || draw(&last);
    pthread_mutex_unlock(&drawing);
    return ok;
}

bool screen_show(const picture_t *p)
{
    pthread_mutex_lock(&drawing);
    last = *p;
    pthread_mutex_unlock(&drawing);
    return allowed ? redraw() : true;
}

void screen_allow(bool on)
{
    board_lock(0);
    allowed = on;
    board_unlock();
    if (!on) front(false);
    else if (last.pixels) redraw();
}
