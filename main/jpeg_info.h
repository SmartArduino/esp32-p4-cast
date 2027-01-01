// Size and orientation of a JPEG file, from its header.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int width, height;
    bool progressive;
    int turns;          // quarter turns clockwise to make it upright
} jpeg_info_t;

bool jpeg_info(const uint8_t *data, size_t length, jpeg_info_t *out);
// Size to decode to, so that the upright picture covers what fits on the
// screen. Multiples of 8 and at least an eighth, as the decoder asks. False:
// decode at full size.
bool jpeg_reduced(const jpeg_info_t *info, int screen_w, int screen_h, int *width, int *height);
