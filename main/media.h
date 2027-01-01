// What the DLNA service can do with the player. player.c implements this on
// the board, test/host_cast.c stands in for it on a PC.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { KIND_UNKNOWN, KIND_AUDIO, KIND_IMAGE, KIND_VIDEO } media_kind_t;

typedef struct {
    char title[128], artist[96], mime[64];
    char art[512];              // address of the cover, may be empty
    uint32_t duration_ms;       // 0 when the sender does not say
    media_kind_t kind;
} media_meta_t;

typedef enum { MEDIA_STOPPED, MEDIA_LOADING, MEDIA_PLAYING, MEDIA_PAUSED } media_state_t;

typedef struct {
    media_state_t state;
    uint32_t position_ms, duration_ms;
    int volume;                 // 0..100
    bool muted;
} media_status_t;

// None of these wait for the network.
void media_refused(const char *title);     // a video was sent, say so on the screen
void media_play(const char *url, const media_meta_t *meta);
void media_pause(bool pause);
void media_stop(void);
bool media_seek(uint32_t position_ms);      // false when this file cannot seek
void media_volume(int percent);
void media_mute(bool muted);
void media_status(media_status_t *out);
