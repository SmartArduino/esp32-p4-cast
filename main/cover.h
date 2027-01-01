#pragma once
#include <stdint.h>

// Averages the centre square of an RGB565 picture down to size x size.
void cover_fit(const uint16_t *src, int w, int h, uint16_t *dst, int size);
