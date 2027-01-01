#include "board.h"
#include "app.h"

#include "driver/gpio.h"
#include "esp_board_manager_includes.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lvgl_port.h"

static const char *TAG = "board";
static esp_codec_dev_handle_t dac;
static int open_rate, volume;
static esp_lcd_panel_handle_t panel;
static uint16_t *buffers[BOARD_BUFFERS];
static int shown;                           // index of the buffer on the panel
static uint32_t replaced_at[BOARD_BUFFERS]; // value of refreshes when each one was taken off
static volatile uint32_t refreshes = 2;

bool board_lock(uint32_t timeout_ms)
{
    return lvgl_port_lock(timeout_ms);
}

void board_unlock(void)
{
    lvgl_port_unlock();
}

static esp_err_t start_device(const char *name, void **handle)
{
    ESP_RETURN_ON_ERROR(esp_board_device_init(name), TAG, "Init %s", name);
    ESP_RETURN_ON_ERROR(esp_board_device_get_handle(name, handle), TAG, "Get %s", name);
    ESP_RETURN_ON_FALSE(*handle, ESP_ERR_INVALID_STATE, TAG, "Missing %s handle", name);
    return ESP_OK;
}

static bool IRAM_ATTR on_refresh(esp_lcd_panel_handle_t p, esp_lcd_dpi_panel_event_data_t *event, void *arg)
{
    refreshes++;
    return false;
}

static bool IRAM_ATTR on_copied(esp_lcd_panel_handle_t p, esp_lcd_dpi_panel_event_data_t *event, void *display)
{
    lv_display_flush_ready(display);
    return false;
}

// LVGL draws small pieces, the panel driver copies them into the buffer it shows.
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    if (esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, pixels) != ESP_OK) {
        lv_display_flush_ready(display);
    }
}

uint16_t *board_buffer(int *index)
{
    *index = (shown + 1) % BOARD_BUFFERS;
    // The panel may have begun to read a buffer just before it was replaced, so give it two refreshes.
    for (int ms = 0; refreshes - replaced_at[*index] < 2 && ms < 50; ms++) vTaskDelay(pdMS_TO_TICKS(1));
    return buffers[*index];
}

void board_show(int index)
{
    // A pointer to one of the panel's own buffers is not copied, the next refresh starts there.
    esp_lcd_panel_draw_bitmap(panel, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, buffers[index]);
    replaced_at[shown] = refreshes;
    shown = index;
}

static esp_err_t attach_display(dev_lcd_touch_handles_t *touch)
{
    // The ST7102 panel is portrait, the UI is drawn in its native orientation.
    enum { LINES = 100, BYTES = SCREEN_WIDTH * LINES * 2 };
    void *a = heap_caps_aligned_alloc(128, BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    void *b = heap_caps_aligned_alloc(128, BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
    lv_display_t *display = lv_display_create(SCREEN_WIDTH, SCREEN_HEIGHT);
    ESP_RETURN_ON_FALSE(a && b && display, ESP_ERR_NO_MEM, TAG, "LVGL buffers");
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, a, b, BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    const esp_lcd_dpi_panel_event_callbacks_t events = {.on_color_trans_done = on_copied, .on_refresh_done = on_refresh};
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(panel, &events, display), TAG, "Panel events");
    const lvgl_port_touch_cfg_t touch_cfg = {
        .disp = display,
        .handle = touch->touch_handle,
    };
    ESP_RETURN_ON_FALSE(lvgl_port_add_touch(&touch_cfg), ESP_FAIL, TAG, "Touch registration failed");
    return ESP_OK;
}

esp_err_t board_init(void)
{
    // The ESPP4-A board definition owns panel reset, MIPI LDO and touch I2C.
    periph_gpio_handle_t *backlight;
    dev_display_lcd_handles_t *lcd;
    dev_display_lcd_config_t *shared, config;
    dev_lcd_touch_handles_t *touch;
    ESP_RETURN_ON_ERROR(start_device(ESP_BOARD_DEVICE_NAME_LCD_BRIGHTNESS, (void **)&backlight), TAG, "Backlight");
    ESP_RETURN_ON_ERROR(esp_board_device_get_config(ESP_BOARD_DEVICE_NAME_DISPLAY_LCD, (void **)&shared), TAG, "Panel config");
    config = *shared;
    config.sub_cfg.dsi.dpi_config.num_fbs = BOARD_BUFFERS;
    ESP_RETURN_ON_ERROR(esp_board_device_override_config(ESP_BOARD_DEVICE_NAME_DISPLAY_LCD, &config, sizeof(config)), TAG, "Panel buffers");
    ESP_RETURN_ON_ERROR(start_device(ESP_BOARD_DEVICE_NAME_DISPLAY_LCD, (void **)&lcd), TAG, "ST7102");
    panel = lcd->panel_handle;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(panel, BOARD_BUFFERS, (void **)&buffers[0], (void **)&buffers[1],
                                                           (void **)&buffers[2]), TAG, "Panel buffers");
    ESP_RETURN_ON_ERROR(start_device(ESP_BOARD_DEVICE_NAME_LCD_TOUCH, (void **)&touch), TAG, "ST7123");

    lvgl_port_cfg_t cfg = ESP_LVGL_PORT_INIT_CONFIG();
    cfg.task_stack = 16384;
    ESP_RETURN_ON_ERROR(lvgl_port_init(&cfg), TAG, "LVGL init failed");
    ESP_RETURN_ON_FALSE(board_lock(0), ESP_ERR_TIMEOUT, TAG, "LVGL lock failed");
    esp_err_t err = attach_display(touch);
    board_unlock();
    ESP_RETURN_ON_ERROR(err, TAG, "LVGL setup failed");
    ESP_RETURN_ON_ERROR(gpio_set_level(backlight->gpio_num, 1), TAG, "Backlight enable failed");

    // The screen stays usable without sound, playback then reports the error.
    dev_audio_codec_handles_t *codec = NULL;
    if (start_device(ESP_BOARD_DEVICE_NAME_AUDIO_DAC, (void **)&codec) == ESP_OK) dac = codec->codec_dev;
    else ESP_LOGE(TAG, "ES8311 not available");
    ESP_LOGI(TAG, "ESPP4-A ready (%dx%d)", SCREEN_WIDTH, SCREEN_HEIGHT);
    return ESP_OK;
}

esp_err_t board_audio_open(int rate)
{
    if (!dac) return ESP_ERR_INVALID_STATE;
    if (open_rate == rate) return ESP_OK;
    board_audio_close();
    // Same frame layout as the ESPP4-A audio example: two 16-bit channels.
    esp_codec_dev_sample_info_t format = {
        .bits_per_sample = 16,
        .channel = 2,
        .channel_mask = 0x03,
        .sample_rate = (uint32_t)rate,
    };
    if (esp_codec_dev_open(dac, &format) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "ES8311 rejected %d Hz", rate);
        return ESP_FAIL;
    }
    open_rate = rate;
    esp_codec_dev_set_out_vol(dac, volume);
    return ESP_OK;
}

esp_err_t board_audio_write(const int16_t *frames, int count)
{
    if (!open_rate) return ESP_ERR_INVALID_STATE;
    return esp_codec_dev_write(dac, (void *)frames, count * 4) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

void board_audio_volume(int percent)
{
    volume = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    if (open_rate) esp_codec_dev_set_out_vol(dac, volume);
}

void board_audio_close(void)
{
    if (open_rate) esp_codec_dev_close(dac);
    open_rate = 0;
}
