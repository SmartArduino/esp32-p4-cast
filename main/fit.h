// Where a picture goes on the screen. The pixel accelerator scales in steps
// of 1/16, so a picture that misses the screen by a few pixels is cropped
// instead of shrunk by a whole step.
#pragma once
#include <stdbool.h>

typedef struct {
    int in_x, in_y, in_w, in_h;         // part of the picture that is shown
    int out_x, out_y, out_w, out_h;     // on the screen, after turning
    int sixteenths;                     // scale
    bool turned;                        // by 90 degrees
} fit_t;

// turn: a landscape picture may be turned to fill a portrait screen, or the
// other way round. All sizes are kept even, as the accelerator needs for YUV.
bool fit_picture(int width, int height, int screen_w, int screen_h, bool turn, fit_t *out);
