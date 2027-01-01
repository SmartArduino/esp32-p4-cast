// Recognises audio files and finds the place for a jump.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { AUDIO_NONE, AUDIO_MP3, AUDIO_AAC, AUDIO_FLAC, AUDIO_WAV, AUDIO_M4A, AUDIO_TS } audio_kind_t;

// head: the first bytes of the file, 12 are enough. mime decides when they
// say nothing.
audio_kind_t audio_kind(const uint8_t *head, size_t length, const char *mime);
// Size of the tag in front of the sound, 0 without one. Needs 10 bytes.
uint32_t audio_tag_size(const uint8_t *head, size_t length);
// MP3 and AAC can be entered anywhere.
bool audio_can_seek(audio_kind_t kind);

// 16-bit stereo, both channels mixed for the one speaker, from what a
// decoder puts out. Rates above 48 kHz are halved until they fit, *rate
// tells the result. Returns the number of frames in out.
int audio_to_speaker(const void *in, size_t bytes, int bits, int channels, int *rate, int16_t *out);
