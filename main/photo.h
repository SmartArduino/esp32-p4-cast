// JPEG files of any size, decoded in software to about the size needed.
#pragma once
#include "jpeg_info.h"

// RGB565 of at least what fits into fit_w x fit_h, released with photo_free.
// NULL for progressive, broken and very large files.
uint16_t *photo_decode(const uint8_t *data, size_t length, const jpeg_info_t *info, int fit_w, int fit_h, int *width, int *height);
void photo_free(uint16_t *pixels);
