#include "audio_kind.h"

#include <string.h>
#include <strings.h>

audio_kind_t audio_kind(const uint8_t *p, size_t n, const char *mime)
{
    if (n >= 12) {
        if (!memcmp(p, "ID3", 3)) return strcasestr(mime, "aac") ? AUDIO_AAC : AUDIO_MP3;
        if (!memcmp(p, "fLaC", 4)) return AUDIO_FLAC;
        if (!memcmp(p, "RIFF", 4) && !memcmp(p + 8, "WAVE", 4)) return AUDIO_WAV;
        if (!memcmp(p + 4, "ftyp", 4)) return AUDIO_M4A;
        if (p[0] == 0xFF && (p[1] & 0xF6) == 0xF0) return AUDIO_AAC;
        if (p[0] == 0xFF && (p[1] & 0xE0) == 0xE0 && (p[1] & 0x06)) return AUDIO_MP3;
        if (p[0] == 0x47 && strcasestr(mime, "mp2t")) return AUDIO_TS;
    }
    static const struct { const char *mime; audio_kind_t kind; } names[] = {
        {"mpeg", AUDIO_MP3}, {"mp3", AUDIO_MP3}, {"aac", AUDIO_AAC}, {"flac", AUDIO_FLAC}, {"wav", AUDIO_WAV}, {"mp4", AUDIO_M4A}, {"m4a", AUDIO_M4A},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcasestr(mime, names[i].mime)) return names[i].kind;
    }
    return AUDIO_NONE;
}

uint32_t audio_tag_size(const uint8_t *p, size_t n)
{
    if (n < 10 || memcmp(p, "ID3", 3) || (p[6] | p[7] | p[8] | p[9]) & 0x80) return 0;
    return 10 + ((uint32_t)p[6] << 21 | (uint32_t)p[7] << 14 | (uint32_t)p[8] << 7 | p[9]);
}

bool audio_can_seek(audio_kind_t kind) { return kind == AUDIO_MP3 || kind == AUDIO_AAC; }

static int sample(const uint8_t *p, int bits)
{
    switch (bits) {
    case 8: return (p[0] - 128) * 256;
    case 24: return (int16_t)(p[1] | p[2] << 8);
    case 32: return (int16_t)(p[2] | p[3] << 8);
    default: return (int16_t)(p[0] | p[1] << 8);
    }
}

int audio_to_speaker(const void *in, size_t bytes, int bits, int channels, int *rate, int16_t *out)
{
    const uint8_t *p = in;
    int width = bits / 8, step = 1;
    if (width < 1 || width > 4 || channels < 1) return 0;
    while (*rate > 48000) {
        *rate /= 2;
        step *= 2;
    }
    int frames = (int)(bytes / (size_t)(width * channels)) / step;
    for (int i = 0; i < frames; i++) {
        int sum = 0;
        for (int j = 0; j < step; j++, p += width * channels) {
            sum += sample(p, bits) + sample(channels > 1 ? p + width : p, bits);
        }
        out[i * 2] = out[i * 2 + 1] = (int16_t)(sum / (2 * step));
    }
    return frames;
}
