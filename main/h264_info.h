// Reads what the decoder needs to know from a H.264 sequence parameter set.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int profile;            // 66 baseline, 77 main, 100 high
    bool simple;            // constrained baseline: the fast decoder can take it
    int coded_width, coded_height;      // whole macroblocks, what a decoder puts out
    int crop_x, crop_y, width, height;  // the picture inside them
    bool full_range, bt709;
} h264_info_t;

// Finds the SPS in Annex B data (start codes). False when there is none or it
// describes something other than 8-bit 4:2:0 frames.
bool h264_info(const uint8_t *data, size_t length, h264_info_t *out);

// Next NAL unit at or after *pos. Returns its type, or -1 at the end.
int h264_next_nal(const uint8_t *data, size_t length, size_t *pos, const uint8_t **nal, size_t *nal_length);
