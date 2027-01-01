// C interface to the OpenH264 decoder: Baseline, Main and High profile.
// Slower than esp_h264, which only takes constrained baseline.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t *y, *u, *v;   // valid until the next call
    int y_stride, uv_stride;
    int width, height;          // cropped
} h264_picture_t;

typedef struct h264_full h264_full_t;
h264_full_t *h264_full_open(void);
// One access unit with start codes. 1: a picture, 0: none yet, -1: broken.
int h264_full_decode(h264_full_t *d, const uint8_t *data, size_t length, h264_picture_t *out);
void h264_full_close(h264_full_t *d);

#ifdef __cplusplus
}
#endif
