#include "fetch.h"
#include "sys.h"

#include "esp_crt_bundle.h"
#include "esp_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "fetch";

static esp_err_t on_event(esp_http_client_event_t *e)
{
    fetch_t *f = e->user_data;
    if (e->event_id == HTTP_EVENT_ON_HEADER && !strcasecmp(e->header_key, "Content-Type")) {
        snprintf(f->mime, sizeof(f->mime), "%s", e->header_value);
    }
    return ESP_OK;
}

void fetch_close(fetch_t *f)
{
    if (!f->client) return;
    esp_http_client_close(f->client);
    esp_http_client_cleanup(f->client);
    f->client = NULL;
}

bool fetch_open(fetch_t *f, const char *url, uint32_t offset)
{
    char range[32];
    memset(f, 0, sizeof(*f));
    const esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 8000,
        .buffer_size = 4096,
        .buffer_size_tx = 3072,
        .event_handler = on_event,
        .user_data = f,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "P4Cast/1.0",
    };
    f->client = esp_http_client_init(&cfg);
    if (!f->client) return false;
    if (offset) {
        snprintf(range, sizeof(range), "bytes=%u-", (unsigned)offset);
        esp_http_client_set_header(f->client, "Range", range);
    }
    for (int hops = 0; hops < 6; hops++) {
        if (esp_http_client_open(f->client, 0) != ESP_OK) break;
        f->length = esp_http_client_fetch_headers(f->client);
        int status = esp_http_client_get_status_code(f->client);
        if (status == 200 || status == 206) {
            f->partial = status == 206;
            if (f->length <= 0) f->length = -1;
            return true;
        }
        if (status < 301 || status > 308 || esp_http_client_set_redirection(f->client) != ESP_OK) {
            ESP_LOGW(TAG, "HTTP %d", status);
            break;
        }
        esp_http_client_close(f->client);
    }
    fetch_close(f);
    return false;
}

int fetch_read(fetch_t *f, void *data, int size)
{
    return esp_http_client_read(f->client, data, size);
}

uint8_t *fetch_all(const char *url, size_t limit, size_t *length, const volatile uint32_t *counter, uint32_t number)
{
    fetch_t f;
    if (!fetch_open(&f, url, 0)) return NULL;
    size_t size = f.length > 0 ? (size_t)f.length : 512 * 1024, used = 0;
    uint8_t *data = size <= limit ? sys_alloc(size) : NULL;
    bool ok = false;
    while (data && *counter == number) {
        if (used == size) {
            if (f.length > 0) {
                ok = true;
                break;
            }
            uint8_t *more = size * 2 <= limit ? sys_alloc(size * 2) : NULL;
            if (!more) break;
            memcpy(more, data, used);
            free(data);
            data = more;
            size *= 2;
        }
        int n = fetch_read(&f, data + used, (int)(size - used < 32768 ? size - used : 32768));
        if (n <= 0) {
            ok = !n && used && f.length < 0;
            break;
        }
        used += (size_t)n;
    }
    fetch_close(&f);
    if (ok) {
        *length = used;
        return data;
    }
    free(data);
    return NULL;
}
