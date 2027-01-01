#include "cover.h"

void cover_fit(const uint16_t *src, int w, int h, uint16_t *dst, int size)
{
    int side = w < h ? w : h, left = (w - side) / 2, top = (h - side) / 2;
    for (int y = 0; y < size; y++) {
        int y0 = top + y * side / size, y1 = top + (y + 1) * side / size;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < size; x++) {
            int x0 = left + x * side / size, x1 = left + (x + 1) * side / size;
            if (x1 <= x0) x1 = x0 + 1;
            uint32_t r = 0, g = 0, b = 0, n = (uint32_t)((x1 - x0) * (y1 - y0));
            for (int sy = y0; sy < y1; sy++) {
                for (int sx = x0; sx < x1; sx++) {
                    uint16_t p = src[sy * w + sx];
                    r += p >> 11;
                    g += (p >> 5) & 0x3F;
                    b += p & 0x1F;
                }
            }
            dst[y * size + x] = (uint16_t)((r + n / 2) / n << 11 | (g + n / 2) / n << 5 | (b + n / 2) / n);
        }
    }
}
