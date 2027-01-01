// Shared by the phone and the browser senders.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void video_begin(const char *name);
// One whole picture. turn: lay landscape ones on their side to fill the screen.
bool video_jpeg(const uint8_t *data, size_t length, bool turn);
void video_end(void);
