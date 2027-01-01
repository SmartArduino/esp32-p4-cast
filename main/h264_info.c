#include "h264_info.h"

#include <string.h>

typedef struct {
    const uint8_t *data;
    size_t bits, pos;
    bool error;
} bits_t;

static unsigned bit(bits_t *b)
{
    if (b->pos >= b->bits) {
        b->error = true;
        return 0;
    }
    unsigned v = b->data[b->pos / 8] >> (7 - b->pos % 8) & 1;
    b->pos++;
    return v;
}

static uint32_t bits(bits_t *b, int count)
{
    uint32_t v = 0;
    while (count--) v = v << 1 | bit(b);
    return v;
}

// Exp-Golomb code
static uint32_t ue(bits_t *b)
{
    int zeros = 0;
    while (!bit(b)) {
        if (b->error || ++zeros > 31) {
            b->error = true;
            return 0;
        }
    }
    return ((1u << zeros) | bits(b, zeros)) - 1;
}

static int32_t se(bits_t *b)
{
    uint32_t v = ue(b);
    return v & 1 ? (int32_t)(v / 2 + 1) : -(int32_t)(v / 2);
}

static void skip_scaling_list(bits_t *b, int size)
{
    int last = 8, next = 8;
    for (int i = 0; i < size && !b->error; i++) {
        if (next) next = (last + se(b) + 256) % 256;
        if (next) last = next;
    }
}

int h264_next_nal(const uint8_t *data, size_t length, size_t *pos, const uint8_t **nal, size_t *nal_length)
{
    size_t i = *pos;
    while (i + 3 < length && !(data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1)) i++;
    if (i + 3 >= length) return -1;
    size_t start = i + 3, end = start;
    while (end + 2 < length && !(data[end] == 0 && data[end + 1] == 0 && data[end + 2] <= 1)) end++;
    if (end + 2 >= length) end = length;
    *nal = data + start;
    *nal_length = end - start;
    *pos = end;
    return data[start] & 0x1F;
}

static bool parse(const uint8_t *nal, size_t length, h264_info_t *out)
{
    // Undo the emulation prevention: 00 00 03 stands for 00 00.
    uint8_t rbsp[256];
    size_t n = 0;
    for (size_t i = 1, zeros = 0; i < length && n < sizeof(rbsp); i++) {
        if (zeros >= 2 && nal[i] == 3) {
            zeros = 0;
            continue;
        }
        zeros = nal[i] ? 0 : zeros + 1;
        rbsp[n++] = nal[i];
    }
    bits_t b = {.data = rbsp, .bits = n * 8};
    memset(out, 0, sizeof(*out));
    out->profile = (int)bits(&b, 8);
    unsigned constraints = bits(&b, 8);
    bits(&b, 8);                                // level
    ue(&b);                                     // id
    out->simple = out->profile == 66 || (out->profile == 77 && constraints & 0x80);
    if (out->profile == 100 || out->profile == 110 || out->profile == 122 || out->profile == 244 ||
        out->profile == 44 || out->profile == 83 || out->profile == 86 || out->profile == 118 || out->profile == 128) {
        if (ue(&b) != 1) return false;          // 4:2:0 only
        if (ue(&b) || ue(&b)) return false;     // 8 bits only
        bit(&b);
        if (bit(&b)) {
            for (int i = 0; i < 8; i++) {
                if (bit(&b)) skip_scaling_list(&b, i < 6 ? 16 : 64);
            }
        }
    }
    ue(&b);                                     // frame number length
    uint32_t order = ue(&b);
    if (order == 0) {
        ue(&b);
    } else if (order == 1) {
        bit(&b);
        se(&b);
        se(&b);
        for (uint32_t i = ue(&b); i && !b.error; i--) se(&b);
    }
    ue(&b);                                     // reference frames
    bit(&b);
    uint32_t mbs_wide = ue(&b) + 1, mbs_high = ue(&b) + 1;
    if (!bit(&b)) return false;                 // interlaced
    bit(&b);
    uint32_t left = 0, right = 0, top = 0, bottom = 0;
    if (bit(&b)) {
        left = ue(&b) * 2;
        right = ue(&b) * 2;
        top = ue(&b) * 2;
        bottom = ue(&b) * 2;
    }
    if (b.error || mbs_wide > 256 || mbs_high > 256 || left + right >= mbs_wide * 16 || top + bottom >= mbs_high * 16) {
        return false;
    }
    out->coded_width = (int)mbs_wide * 16;
    out->coded_height = (int)mbs_high * 16;
    out->crop_x = (int)left;
    out->crop_y = (int)top;
    out->width = out->coded_width - (int)(left + right);
    out->height = out->coded_height - (int)(top + bottom);

    if (bit(&b)) {                              // colour description, all optional
        if (bit(&b) && bits(&b, 8) == 255) bits(&b, 32);
        if (bit(&b)) bit(&b);
        if (bit(&b)) {
            bits(&b, 3);
            out->full_range = bit(&b);
            if (bit(&b)) {
                bits(&b, 16);
                out->bt709 = bits(&b, 8) == 1;
            }
        }
    }
    return true;
}

bool h264_info(const uint8_t *data, size_t length, h264_info_t *out)
{
    const uint8_t *nal;
    size_t pos = 0, nal_length;
    for (int type; (type = h264_next_nal(data, length, &pos, &nal, &nal_length)) >= 0;) {
        if (type == 7) return parse(nal, nal_length, out);
    }
    return false;
}
