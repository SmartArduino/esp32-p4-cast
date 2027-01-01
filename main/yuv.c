#include "yuv.h"

// Eight pixels become three words. Needs word-aligned sources, which is how
// both decoders allocate their pictures.
static void pack_line(const uint8_t *luma, const uint8_t *chroma, int width, uint8_t *out)
{
    int x = 0;
    if ((((uintptr_t)luma | (uintptr_t)chroma | (uintptr_t)out) & 3) == 0) {
        const uint32_t *l = (const uint32_t *)luma, *c = (const uint32_t *)chroma;
        uint32_t *o = (uint32_t *)out;
        for (; x + 8 <= width; x += 8, l += 2, c++, o += 3) {
            uint32_t a = l[0], b = l[1], uv = c[0];
            o[0] = (uv & 0xFF) | (a & 0xFFFF) << 8 | (uv & 0xFF00) << 16;
            o[1] = a >> 16 | (uv & 0xFF0000) | b << 24;
            o[2] = (b >> 8 & 0xFF) | (uv >> 24) << 8 | (b & 0xFFFF0000);
        }
    }
    for (; x < width; x += 2) {
        out[x * 3 / 2] = chroma[x / 2];
        out[x * 3 / 2 + 1] = luma[x];
        out[x * 3 / 2 + 2] = luma[x + 1];
    }
}

void yuv_pack(const uint8_t *y, int y_stride, const uint8_t *u, const uint8_t *v, int uv_stride,
              int width, int height, uint8_t *out)
{
    for (int line = 0; line < height; line++) {
        pack_line(y + line * y_stride, (line & 1 ? v : u) + line / 2 * uv_stride, width, out);
        out += width * 3 / 2;
    }
}
