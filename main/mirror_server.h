// Waits for phones and PCs that want to show their screen.
#pragma once
#include "mirror_proto.h"

typedef struct {
    // False refuses the sender. Called again for every new sender, the one
    // before it has ended by then.
    bool (*begin)(const hello_t *hello);
    void (*config)(const uint8_t *data, size_t length);
    // behind: the next picture has already arrived. False: the picture could
    // not be used, the sender is asked for a key frame.
    bool (*picture)(const uint8_t *data, size_t length, bool key, bool behind);
    void (*end)(void);
} mirror_sink_t;

// self fills in the current name, address and limits. It returns false while
// there is no network.
void mirror_start(bool (*self)(mirror_self_t *out), const mirror_sink_t *sink);
void mirror_stop(void);         // ends the current sender, returns when it is gone
