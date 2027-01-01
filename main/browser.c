// Serves the page in web/index.html and shows the pictures it sends: the
// screen of a computer, or photos from any phone.
//
// Browsers share a screen only from pages that came over HTTPS, so there is
// a second server with a certificate this board makes for itself.
#include "app.h"
#include "certificate.h"
#include "net.h"
#include "sys.h"
#include "video.h"

#include "bootloader_random.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    PICTURE_MAX = 2 * 1024 * 1024,
    SILENCE_MS = 6000,              // the page says something every second or two
};

extern const char page[] asm("_binary_index_html_start");

static const char *TAG = "browser";
static certificate_t own;

// ---- certificate

static int random_bytes(void *ctx, unsigned char *out, size_t size)
{
    (void)ctx;
    esp_fill_random(out, size);
    return 0;
}

void browser_prepare(void)
{
    nvs_handle_t nvs;
    if (nvs_open("tls", NVS_READWRITE, &nvs) != ESP_OK) return;
    own.key_length = sizeof(own.key);
    own.certificate_length = sizeof(own.certificate);
    if (nvs_get_blob(nvs, "key", own.key, &own.key_length) != ESP_OK ||
        nvs_get_blob(nvs, "crt", own.certificate, &own.certificate_length) != ESP_OK) {
        // The radio is not running yet, so the random numbers need this source.
        bootloader_random_enable();
        bool ok = certificate_make(&own, random_bytes);
        bootloader_random_disable();
        if (ok) {
            nvs_set_blob(nvs, "key", own.key, own.key_length);
            nvs_set_blob(nvs, "crt", own.certificate, own.certificate_length);
            nvs_commit(nvs);
            ESP_LOGI(TAG, "New certificate for this board");
        } else {
            ESP_LOGE(TAG, "No certificate, computers cannot share their screen");
        }
    }
    nvs_close(nvs);
}

// ---- one sender at a time

static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;      // never held while taking the stage
static uint32_t sender;             // number its page has chosen, 0: nobody
static bool photo;                  // stays until someone ends it
static uint32_t heard;

static void end_locked(void)
{
    if (!sender) return;
    sender = 0;
    video_end();
}

static void halt(void)
{
    pthread_mutex_lock(&guard);
    end_locked();
    pthread_mutex_unlock(&guard);
}

static void finish(uint32_t id)
{
    pthread_mutex_lock(&guard);
    if (sender == id) {
        end_locked();
        stage_release(SHOW_BROWSER);
    }
    pthread_mutex_unlock(&guard);
}

static void watch(void *arg)
{
    (void)arg;
    for (;; sys_sleep(500)) {
        pthread_mutex_lock(&guard);
        uint32_t lost = sender && !photo && sys_ms() - heard > SILENCE_MS ? sender : 0;
        pthread_mutex_unlock(&guard);
        if (lost) finish(lost);
    }
}

// ---- requests

static esp_err_t answer(httpd_req_t *req, const char *status, const char *text)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, text);
}

// Other web sites cannot set this header on a request to this board without
// asking it first, and it never agrees.
static bool from_page(httpd_req_t *req)
{
    return httpd_req_get_hdr_value_len(req, "X-P4-Cast") > 0;
}

static uint32_t query_number(httpd_req_t *req, const char *name)
{
    char query[128], value[16];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, name, value, sizeof(value)) != ESP_OK) return 0;
    return (uint32_t)strtoul(value, NULL, 10);
}

static esp_err_t on_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    return httpd_resp_sendstr(req, page);
}

static esp_err_t on_info(httpd_req_t *req)
{
    char name[sizeof(settings.name) * 2], text[256];
    size_t n = 0;
    for (const char *p = settings.name; *p && n + 2 < sizeof(name); p++) {
        if (*p == '"' || *p == '\\') name[n++] = '\\';
        if ((uint8_t)*p >= ' ') name[n++] = *p;
    }
    name[n] = '\0';
    snprintf(text, sizeof(text), "{\"name\":\"%s\",\"width\":%d,\"height\":%d,\"screen\":%s}", name, SCREEN_WIDTH, SCREEN_HEIGHT,
             own.certificate_length ? "true" : "false");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, text);
}

// POST /picture?id=N[&start=1][&photo=1][&turn=1], the body is a JPEG. Without start
// only the page that is showing already gets through.
static esp_err_t on_picture(httpd_req_t *req)
{
    uint32_t id = query_number(req, "id");
    bool first = query_number(req, "start"), still = query_number(req, "photo");
    if (!from_page(req) || !id) return answer(req, "403 Forbidden", "not from the page");
    if (!req->content_len || req->content_len > PICTURE_MAX) return answer(req, "413 Payload Too Large", "too large");
    uint8_t *data = sys_alloc(req->content_len);
    if (!data) return answer(req, "503 Service Unavailable", "no memory");
    for (size_t at = 0; at < req->content_len;) {
        int n = httpd_req_recv(req, (char *)data + at, req->content_len - at);
        if (n <= 0) {
            free(data);
            return ESP_FAIL;
        }
        at += (size_t)n;
    }
    if (first && !stage_take(SHOW_BROWSER, halt)) {
        free(data);
        return answer(req, "503 Service Unavailable", "busy");
    }
    pthread_mutex_lock(&guard);
    bool ours = first ? stage_current() == SHOW_BROWSER : sender == id, ok = false;
    if (ours) {
        if (first) {
            sender = id;
            video_begin(still ? "" : settings.english ? "a computer" : "电脑");
        }
        photo = still;
        ok = video_jpeg(data, req->content_len, query_number(req, "turn"));
        heard = sys_ms();
        if (!ok && first) {
            end_locked();
            stage_release(SHOW_BROWSER);
        }
    }
    pthread_mutex_unlock(&guard);
    free(data);
    if (!ours) return answer(req, "409 Conflict", "ended");
    return ok ? answer(req, "200 OK", "ok") : answer(req, "415 Unsupported Media Type", "not a picture");
}

// POST /alive?id=N: the screen has not changed, but the page is still there.
static esp_err_t on_alive(httpd_req_t *req)
{
    if (!from_page(req)) return answer(req, "403 Forbidden", "not from the page");
    uint32_t id = query_number(req, "id");
    pthread_mutex_lock(&guard);
    bool ours = id && sender == id;
    if (ours) heard = sys_ms();
    pthread_mutex_unlock(&guard);
    return ours ? answer(req, "200 OK", "ok") : answer(req, "409 Conflict", "ended");
}

static esp_err_t on_stop(httpd_req_t *req)
{
    uint32_t id = query_number(req, "id");
    if (!from_page(req) || !id) return answer(req, "403 Forbidden", "not from the page");
    finish(id);
    return answer(req, "200 OK", "ok");
}

static void add_pages(httpd_handle_t server)
{
    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = on_page},
        {.uri = "/info", .method = HTTP_GET, .handler = on_info},
        {.uri = "/picture", .method = HTTP_POST, .handler = on_picture},
        {.uri = "/alive", .method = HTTP_POST, .handler = on_alive},
        {.uri = "/stop", .method = HTTP_POST, .handler = on_stop},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) ESP_ERROR_CHECK(httpd_register_uri_handler(server, &uris[i]));
}

void browser_start(void)
{
    httpd_handle_t server;
    sys_thread("browser", 4096, 3, watch, NULL);
    httpd_config_t plain = HTTPD_DEFAULT_CONFIG();
    plain.stack_size = 10240;
    plain.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    plain.max_open_sockets = 4;
    plain.lru_purge_enable = true;
    if (httpd_start(&server, &plain) == ESP_OK) add_pages(server);
    else ESP_LOGE(TAG, "The web page could not start");

    if (!own.certificate_length) return;
    httpd_ssl_config_t secure = HTTPD_SSL_CONFIG_DEFAULT();
    secure.httpd.stack_size = 14336;
    secure.httpd.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    secure.servercert = own.certificate;
    secure.servercert_len = own.certificate_length;
    secure.prvtkey_pem = own.key;
    secure.prvtkey_len = own.key_length;
    if (httpd_ssl_start(&server, &secure) == ESP_OK) add_pages(server);
    else ESP_LOGE(TAG, "The secure web page could not start");
}
