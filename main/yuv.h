// Decoders put out three planes (I420). The ESP32-P4 pixel accelerator wants
// one packed plane: U Y Y for even lines, V Y Y for odd ones.
#pragma once
#include <stddef.h>
#include <stdint.h>

// width and height are even. out takes width * height * 3 / 2 bytes.
void yuv_pack(const uint8_t *y, int y_stride, const uint8_t *u, const uint8_t *v, int uv_stride,
              int width, int height, uint8_t *out);
