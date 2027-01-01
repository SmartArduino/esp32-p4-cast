#include "jpeg_info.h"

#include <string.h>

static int two(const uint8_t *p, bool little) { return little ? p[1] << 8 | p[0] : p[0] << 8 | p[1]; }
static uint32_t four(const uint8_t *p, bool little)
{
    return little ? (uint32_t)two(p + 2, true) << 16 | (uint32_t)two(p, true) : (uint32_t)two(p, false) << 16 | (uint32_t)two(p + 2, false);
}

// The orientation tag of an EXIF block. Mirrored variants do not come from
// cameras and are taken as their unmirrored form.
static int exif_turns(const uint8_t *p, size_t length)
{
    static const uint8_t turns[9] = {0, 0, 0, 2, 2, 1, 1, 3, 3};
    if (length < 14 || memcmp(p, "Exif\0\0", 6)) return 0;
    p += 6;
    length -= 6;
    bool little = p[0] == 'I';
    uint32_t at = four(p + 4, little);
    if (at > length - 2 || length < 2) return 0;
    int entries = two(p + at, little);
    for (at += 2; entries-- && at + 12 <= length; at += 12) {
        if (two(p + at, little) != 0x0112) continue;
        int v = two(p + at + 8, little);
        return v <= 8 ? turns[v] : 0;
    }
    return 0;
}

bool jpeg_info(const uint8_t *data, size_t length, jpeg_info_t *out)
{
    memset(out, 0, sizeof(*out));
    if (length < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
    for (size_t at = 2; at + 4 <= length;) {
        if (data[at] != 0xFF) return false;
        uint8_t marker = data[at + 1];
        if (marker == 0xFF) {
            at++;
            continue;
        }
        size_t size = (size_t)two(data + at + 2, false);
        if (size < 2 || marker == 0xDA) return false;
        if (at + 2 + size > length) return false;
        const uint8_t *body = data + at + 4;
        if (marker == 0xE1 && !out->turns) out->turns = exif_turns(body, size - 2);
        // Start of frame, except for the Huffman and arithmetic tables in the same range.
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            if (size < 8) return false;
            out->height = two(body + 1, false);
            out->width = two(body + 3, false);
            out->progressive = marker != 0xC0 && marker != 0xC1;
            return out->width && out->height;
        }
        at += 2 + size;
    }
    return false;
}

bool jpeg_reduced(const jpeg_info_t *info, int screen_w, int screen_h, int *width, int *height)
{
    int w = info->turns & 1 ? info->height : info->width, h = info->turns & 1 ? info->width : info->height;
    // Scale in 1/1024: what fits on the screen, or an eighth if that is more.
    int scale = screen_w * 1024 / w, tall = screen_h * 1024 / h;
    if (tall < scale) scale = tall;
    if (scale >= 1024) return false;
    if (scale < 130) scale = 130;
    *width = (info->width * scale / 1024 + 7) & ~7;
    *height = (info->height * scale / 1024 + 7) & ~7;
    return *width < info->width && *height < info->height;
}
