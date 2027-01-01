// Covers. They come from the network or with AirPlay, and may take longer
// than the song needs to start, so they have a task of their own.
#include "app.h"
#include "cover.h"
#include "fetch.h"
#include "photo.h"
#include "sys.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { COVER_MAX = 3 * 1024 * 1024 };

static SemaphoreHandle_t work, guard;
static volatile uint32_t number;            // of the newest request
static char address[sizeof(((media_meta_t *)0)->art)];
static uint8_t *data;                       // or the picture itself
static size_t data_length;
static uint16_t *cover;

static void show(const uint8_t *jpeg, size_t length, uint32_t mine)
{
    jpeg_info_t info;
    int w, h;
    if (!jpeg_info(jpeg, length, &info)) return;
    info.turns = 0;
    // The shorter side has to cover the square.
    int shorter = info.width < info.height ? info.width : info.height;
    int fit = COVER_SIZE * (info.width + info.height - shorter) / shorter;
    uint16_t *picture = photo_decode(jpeg, length, &info, fit, fit, &w, &h);
    if (!picture) return;
    status_t *s = status_lock();
    if (number == mine) {
        cover_fit(picture, w, h, cover, COVER_SIZE);
        s->cover = cover;
        s->cover_number = mine;
    }
    status_unlock();
    photo_free(picture);
}

static void task(void *arg)
{
    static char url[sizeof(address)];
    (void)arg;
    for (;;) {
        xSemaphoreTake(work, portMAX_DELAY);
        xSemaphoreTake(guard, portMAX_DELAY);
        uint32_t mine = number;
        uint8_t *jpeg = data;
        size_t length = data_length;
        data = NULL;
        memcpy(url, address, sizeof(url));
        address[0] = '\0';
        xSemaphoreGive(guard);
        if (!jpeg && url[0]) jpeg = fetch_all(url, COVER_MAX, &length, &number, mine);
        if (jpeg) show(jpeg, length, mine);
        free(jpeg);
    }
}

static void request(const char *url, uint8_t *jpeg, size_t length)
{
    xSemaphoreTake(guard, portMAX_DELAY);
    if (!++number) ++number;
    free(data);
    data = jpeg;
    data_length = length;
    snprintf(address, sizeof(address), "%s", url);
    xSemaphoreGive(guard);
    xSemaphoreGive(work);
}

void art_url(const char *url) { request(url, NULL, 0); }

void art_data(const uint8_t *jpeg, size_t length)
{
    uint8_t *copy = length && length <= COVER_MAX ? sys_alloc(length) : NULL;
    if (!copy) return;
    memcpy(copy, jpeg, length);
    request("", copy, length);
}

void art_clear(void)
{
    request("", NULL, 0);
    status_lock()->cover_number = 0;
    status_unlock();
}

void art_start(void)
{
    cover = sys_alloc(COVER_SIZE * COVER_SIZE * 2);
    work = xSemaphoreCreateBinary();
    guard = xSemaphoreCreateMutex();
    configASSERT(cover && work && guard);
    sys_thread("cover", 16384, 3, task, NULL);
}
