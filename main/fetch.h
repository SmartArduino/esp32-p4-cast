// Downloads over HTTP and HTTPS.
#pragma once
#include "esp_http_client.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    esp_http_client_handle_t client;
    int64_t length;             // of what follows, -1 when not known
    bool partial;               // the server honoured the offset
    char mime[64];
} fetch_t;

bool fetch_open(fetch_t *f, const char *url, uint32_t offset);
int fetch_read(fetch_t *f, void *data, int size);       // 0 at the end, negative on errors
void fetch_close(fetch_t *f);
// The whole file in memory, released with free(). NULL when it is larger
// than limit, cannot be loaded or *counter is no longer number.
uint8_t *fetch_all(const char *url, size_t limit, size_t *length, const volatile uint32_t *counter, uint32_t number);
