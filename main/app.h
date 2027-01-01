// What the parts of the receiver share: settings, whose turn it is on the
// screen and speaker, and what the user interface shows.
#pragma once
#include "media.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SCREEN_WIDTH = 480, SCREEN_HEIGHT = 854, COVER_SIZE = 280 };

typedef struct {
    char name[33];          // what phones and apps list
    bool english;
    bool flipped;           // landscape pictures: which long side is up
    int short_edge;         // what phones are asked for: 320, 384 or 480
    int volume;             // 0..100
} settings_t;

extern settings_t settings;
void settings_load(const char *default_name);
// Notes that settings changed. They are written by the main task, as other
// tasks may have stacks that cannot be used while flash is written.
void settings_changed(void);
void settings_store_if_changed(void);

// One thing at a time uses the screen and the speaker. Who comes last wins.
typedef enum { SHOW_IDLE, SHOW_MIRROR, SHOW_BROWSER, SHOW_MEDIA, SHOW_AIRPLAY } show_t;
// Ends whatever else is running and returns when it has let go. leave ends
// the caller later and must wait until the caller is done. False: someone
// else is just taking over.
bool stage_take(show_t who, void (*leave)(void));
void stage_release(show_t who);
show_t stage_current(void);
void stage_end(void);       // the stop button, does not wait

// Everything the screen says. Filled in by the parts, read by the UI timer.
typedef struct {
    uint32_t revision;
    char device[64];        // who is casting
    char title[128], artist[96];
    bool picture;           // something to look at, no player page
    char notice[128];       // shown for a few seconds
    uint32_t notice_ms;     // when it came up
    uint32_t cover_number;  // bumped with every new cover, 0: none
    uint16_t *cover;        // COVER_SIZE squared, RGB565
} status_t;

status_t *status_lock(void);
void status_unlock(void);
void status_notice(const char *zh, const char *en);

void ui_start(void);

// Covers, decoded in the background and put into status_t.
void art_start(void);
void art_url(const char *url);
void art_data(const uint8_t *jpeg, size_t length);
void art_clear(void);

void player_start(void);
void player_halt(void);
void airplay_start(void);               // needs the network and mDNS
void airplay_toggle(void);
void airplay_status(media_status_t *out);
void browser_prepare(void);             // the certificate, writes to flash
void browser_start(void);
void video_start(void);
