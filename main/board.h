// ESPP4-A DevKit glue: screen, touch and the ES8311 speaker output.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_lcd_types.h"

// Call once at boot, before creating the UI. Starts the screen, touch and DAC.
esp_err_t board_init(void);

// Hold this lock for LVGL calls outside LVGL callbacks. Zero waits indefinitely.
bool board_lock(uint32_t timeout_ms);
void board_unlock(void);

// The panel reads one of these buffers all the time. A video picture is
// drawn into a free one and then shown, so it never tears.
enum { BOARD_BUFFERS = 3, BOARD_BUFFER_SIZE = 480 * 854 * 2 };
uint16_t *board_buffer(int *index);         // a buffer nobody reads, RGB565
void board_show(int index);

// Speaker output takes 16-bit stereo frames at the rate given to board_audio_open.
esp_err_t board_audio_open(int rate);
esp_err_t board_audio_write(const int16_t *frames, int count);
void board_audio_volume(int percent);
void board_audio_close(void);
