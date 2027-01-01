// Pictures on the whole screen, in place of the user interface. Scaled,
// turned and converted by the chip's pixel accelerator.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const void *pixels;
    bool yuv;                   // packed as yuv_pack does it, otherwise RGB565
    bool full_range, bt709;     // for yuv
    int buffer_w, buffer_h;     // the whole buffer
    int width, height;          // the picture, at its start
    int turns;                  // quarter turns clockwise it needs to be upright
    bool fill;                  // turn it once more when that fills the screen better
} picture_t;

void screen_init(void);
// Brings the picture to the front. Its pixels have to stay in place until
// screen_forget or screen_end, the menu may ask for it again.
bool screen_show(const picture_t *p);
void screen_forget(void);
void screen_end(void);                  // back to the user interface
bool screen_busy(void);                 // a picture is in front

// A tap on the picture brings up the menu. screen_allow(true) returns to
// the picture, until then new ones only replace it out of sight.
void screen_allow(bool on);
