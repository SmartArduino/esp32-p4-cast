// A self-signed certificate for the web server, in DER.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CERTIFICATE_MAX = 1024, CERTIFICATE_KEY_MAX = 256 };

typedef struct {
    uint8_t key[CERTIFICATE_KEY_MAX], certificate[CERTIFICATE_MAX];
    size_t key_length, certificate_length;
} certificate_t;

// random has to be good enough for keys. Needs about 8 KB of stack.
bool certificate_make(certificate_t *out, int (*random)(void *, unsigned char *, size_t));
