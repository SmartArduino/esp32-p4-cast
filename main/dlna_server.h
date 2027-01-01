// DLNA media renderer: apps and PCs on the network can send music and photos.
#pragma once
#include "dlna_core.h"

// self fills in the current name and address. It returns false while there is
// no network. The address may change while this runs.
void dlna_start(bool (*self)(dlna_self_t *out));
