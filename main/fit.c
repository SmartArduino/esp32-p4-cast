#include "fit.h"

// Up to this share of a side may be cut off to reach the next larger scale.
enum { CROP_PERCENT = 4 };

static int gcd(int a, int b) { return b ? gcd(b, a % b) : a; }

// The longest even run of source pixels whose scaled size is whole and fits.
static int visible(int size, int limit, int k)
{
    int step = 16 / gcd(k, 16);
    if (step < 2) step = 2;
    int fits = limit * 16 / k;
    int n = (size < fits ? size : fits) / step * step;
    while (n > 0 && n * k / 16 % 2) n -= step;      // an even size on the screen too
    return n;
}

bool fit_picture(int width, int height, int screen_w, int screen_h, bool turn, fit_t *out)
{
    if (width < 16 || height < 16) return false;
    out->turned = turn && (width > height) != (screen_w > screen_h) && width != height;
    int w = out->turned ? screen_h : screen_w, h = out->turned ? screen_w : screen_h;
    int k = 16 * 16;
    while (k > 1 && (width * k * 100 > w * 16 * (100 + CROP_PERCENT) ||
                     height * k * 100 > h * 16 * (100 + CROP_PERCENT))) k--;
    out->sixteenths = k;
    out->in_w = visible(width, w, k);
    out->in_h = visible(height, h, k);
    if (out->in_w <= 0 || out->in_h <= 0) return false;
    out->in_x = (width - out->in_w) / 4 * 2;
    out->in_y = (height - out->in_h) / 4 * 2;
    int shown_w = out->in_w * k / 16, shown_h = out->in_h * k / 16;
    out->out_w = out->turned ? shown_h : shown_w;
    out->out_h = out->turned ? shown_w : shown_h;
    out->out_x = (screen_w - out->out_w) / 4 * 2;
    out->out_y = (screen_h - out->out_h) / 4 * 2;
    return true;
}
