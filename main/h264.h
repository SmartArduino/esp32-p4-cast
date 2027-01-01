// Picks a decoder for a H.264 stream: esp_h264 is quick and only knows
// constrained baseline, OpenH264 knows the rest.
#pragma once
#include "h264_full.h"

#include <stdbool.h>

// Call with every parameter set. True when the stream can be decoded.
bool h264_config(const uint8_t *data, size_t length);
// One picture with start codes. 1: decoded, 0: nothing to show, -1: broken,
// a key frame is needed.
int h264_decode(const uint8_t *data, size_t length, h264_picture_t *out);
void h264_close(void);
bool h264_quick(void);          // which decoder is in use
bool h264_full_range(void);
bool h264_bt709(void);
