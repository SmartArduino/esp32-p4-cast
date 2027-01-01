// AirPlay 1 speaker: glue between the receiver in components/raop and the
// board's speaker and screen.
#include "app.h"
#include "board.h"
#include "net.h"
#include "sys.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "raop.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum {
    PIPE = 64 * 1024,               // a third of a second, the receiver keeps the rest
    RTP_BUFFER = 1800 * 1024,       // about 10 s of packets for the receiver to reorder
    RATE = RAOP_SAMPLE_RATE,
};

static const char *TAG = "airplay";
static struct raop_ctx_s *raop;
static StreamBufferHandle_t pipe_;
static uint8_t *rtp_buffer;
static volatile bool session, playing, sounding;
static volatile uint32_t elapsed_ms, played, duration_ms;

static void halt(void)
{
    session = false;
    if (raop) raop_abort(raop);
    while (sounding) vTaskDelay(pdMS_TO_TICKS(10));
}

static bool on_command(raop_event_t event, ...)
{
    va_list args;
    va_start(args, event);
    switch (event) {
    case RAOP_SETUP: {
        uint8_t **buffer = va_arg(args, uint8_t **);
        size_t *size = va_arg(args, size_t *);
        if (!rtp_buffer) rtp_buffer = heap_caps_malloc(RTP_BUFFER, MALLOC_CAP_SPIRAM);
        *buffer = rtp_buffer;
        *size = rtp_buffer ? RTP_BUFFER : 0;
        elapsed_ms = played = duration_ms = 0;
        playing = false;
        session = true;
        ESP_LOGI(TAG, "Session started");
        break;
    }
    case RAOP_STREAM:
    case RAOP_PLAY:
    case RAOP_RESUME:
        playing = true;
        break;
    case RAOP_FLUSH:
    case RAOP_PAUSE:
        playing = false;
        break;
    case RAOP_STALLED:
    case RAOP_STOP:
        ESP_LOGI(TAG, "Session ended%s", event == RAOP_STALLED ? " (stalled)" : "");
        session = false;
        if (event == RAOP_STALLED) raop_abort(raop);
        break;
    case RAOP_VOLUME: {
        float v = (float)va_arg(args, double);          // 0..1
        media_volume((int)(v * 100 + 0.5f));
        break;
    }
    case RAOP_METADATA: {
        const char *artist = va_arg(args, char *), *album = va_arg(args, char *), *title = va_arg(args, char *);
        (void)album;
        status_t *s = status_lock();
        snprintf(s->title, sizeof(s->title), "%s", title ? title : "");
        snprintf(s->artist, sizeof(s->artist), "%s", artist ? artist : "");
        status_unlock();
        break;
    }
    case RAOP_ARTWORK: {
        const uint8_t *body = va_arg(args, uint8_t *);
        int length = va_arg(args, int);
        if (length > 0) art_data(body, (size_t)length);
        break;
    }
    case RAOP_PROGRESS: {
        int elapsed = va_arg(args, int), duration = va_arg(args, int);
        elapsed_ms = elapsed > 0 ? (uint32_t)elapsed : 0;
        duration_ms = duration > 0 ? (uint32_t)duration : 0;
        played = 0;
        break;
    }
    default:
        break;
    }
    va_end(args);
    return true;
}

static void on_data(const u8_t *data, size_t length, u32_t playtime)
{
    (void)playtime;
    // Blocking here is what paces the receiver to the speaker.
    xStreamBufferSend(pipe_, data, length, pdMS_TO_TICKS(200));
}

// Moves the sound to the speaker. Like with any speaker, whoever starts
// sending takes over, and this is where that happens.
static void speaker(void *arg)
{
    static int16_t pcm[512 * 2];
    (void)arg;
    for (;;) {
        size_t n = xStreamBufferReceive(pipe_, pcm, sizeof(pcm), pdMS_TO_TICKS(50));
        // Frames are four bytes, never leave one half read.
        while (n % 4) {
            size_t more = xStreamBufferReceive(pipe_, (uint8_t *)pcm + n, 4 - n % 4, pdMS_TO_TICKS(20));
            if (!more) break;
            n += more;
        }
        if (session && !sounding) {
            if (!stage_take(SHOW_AIRPLAY, halt)) continue;
            status_t *s = status_lock();
            s->device[0] = s->title[0] = s->artist[0] = '\0';
            status_unlock();
            art_clear();
            board_audio_volume(settings.volume);
            sounding = board_audio_open(RATE) == ESP_OK;
            if (!sounding) {
                status_notice("声音输出失败", "No sound output");
                halt();
                stage_release(SHOW_AIRPLAY);
            }
        }
        if (!session && sounding) {
            board_audio_close();
            stage_release(SHOW_AIRPLAY);
            sounding = false;
        }
        if (!sounding || !n || !playing) continue;
        for (size_t i = 0; i < n / 4; i++) pcm[i * 2] = pcm[i * 2 + 1] = (int16_t)((pcm[i * 2] + pcm[i * 2 + 1]) / 2);
        board_audio_write(pcm, (int)(n / 4));
        played += (uint32_t)(n / 4);
    }
}

void airplay_toggle(void)
{
    if (raop && session) raop_cmd(raop, RAOP_TOGGLE, NULL);
}

void airplay_status(media_status_t *out)
{
    *out = (media_status_t){
        .state = !session ? MEDIA_STOPPED : playing ? MEDIA_PLAYING : MEDIA_PAUSED,
        .position_ms = elapsed_ms + (uint32_t)((uint64_t)played * 1000 / RATE),
        .duration_ms = duration_ms,
        .volume = settings.volume,
    };
}

// Starts the receiver when an address arrives, and again when the address
// or the name changes.
static void keeper(void *arg)
{
    static char name[sizeof(settings.name)];
    uint32_t bound = 0;
    (void)arg;
    for (;; vTaskDelay(pdMS_TO_TICKS(2000))) {
        esp_netif_ip_info_t ip = {0};
        esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if (net_connected() && netif) esp_netif_get_ip_info(netif, &ip);
        if (!ip.ip.addr || (ip.ip.addr == bound && !strcmp(name, settings.name)) || session) continue;
        if (raop) {
            struct raop_ctx_s *old = raop;
            raop = NULL;
            raop_delete(old);
        }
        uint8_t mac[6] = {0};
        esp_wifi_get_mac(WIFI_IF_STA, mac);
        snprintf(name, sizeof(name), "%s", settings.name);
        raop = raop_create(ip.ip.addr, name, mac, 0, on_command, on_data);
        bound = raop ? ip.ip.addr : 0;
        ESP_LOGI(TAG, "\"%s\" %s", name, raop ? "is on the network" : "could not start");
    }
}

void airplay_start(void)
{
    static StaticStreamBuffer_t control;
    uint8_t *storage = heap_caps_malloc(PIPE + 1, MALLOC_CAP_SPIRAM);
    configASSERT(storage);
    pipe_ = xStreamBufferCreateStatic(PIPE, 4, storage, &control);
    xTaskCreatePinnedToCore(speaker, "airplay_out", 4096, NULL, 7, NULL, 1);
    xTaskCreate(keeper, "airplay", 4096, NULL, 4, NULL);
}
