// Plays what a DLNA app points to: music from the network through the
// speaker, photos on the screen.
#include "app.h"
#include "audio_kind.h"
#include "board.h"
#include "fetch.h"
#include "photo.h"
#include "screen.h"
#include "sys.h"

#include "esp_audio_dec_default.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    URL_MAX = 2048,
    PIPE = 1024 * 1024,             // music waiting to be decoded, half a minute of MP3
    START = 48 * 1024,              // and how much of it there has to be before the sound starts
    CHUNK = 4096,
    PHOTO_MAX = 16 * 1024 * 1024,
    BLOCK = 1024,                   // frames handed to the speaker at once
};

typedef struct {
    char url[URL_MAX];
    media_meta_t meta;
    uint32_t start_ms;
} job_t;

static const char *TAG = "player";
static SemaphoreHandle_t guard, work, idle;
static job_t job;                   // under guard
static volatile uint32_t wanted;    // number of the job that should run, a new one ends the last
static volatile bool paused, muted;
static volatile media_state_t state;
static volatile uint32_t position, duration;
static volatile bool can_seek;
static bool running;                // under guard
static int coming;                  // under guard, calls of media_play that have not put in their job yet
static StreamBufferHandle_t pipe_;

// Ends a job from the inside, unless another one has ended it already.
static void finish(uint32_t mine)
{
    __atomic_compare_exchange_n(&wanted, &mine, mine + 1, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

// ---- pictures

static void play_photo(const job_t *j, uint32_t mine)
{
    size_t length;
    jpeg_info_t info;
    int w, h;
    uint8_t *data = fetch_all(j->url, PHOTO_MAX, &length, &wanted, mine);
    if (wanted != mine) {
        free(data);
        return;
    }
    if (!data) {
        status_notice("照片下载失败", "Could not download the photo");
        return;
    }
    bool known = jpeg_info(data, length, &info);
    uint16_t *picture = known ? photo_decode(data, length, &info, SCREEN_WIDTH, SCREEN_HEIGHT, &w, &h) : NULL;
    free(data);
    if (!picture) {
        if (known && info.progressive) status_notice("不支持渐进式 JPEG 照片", "Progressive JPEG photos are not supported");
        else status_notice("这张照片打不开，只支持 JPEG", "Cannot open this photo, only JPEG works");
        return;
    }
    status_t *s = status_lock();
    s->picture = true;
    status_unlock();
    screen_allow(true);
    screen_show(&(picture_t){.pixels = picture, .buffer_w = w, .buffer_h = h, .width = w & ~1, .height = h & ~1, .turns = info.turns});
    state = MEDIA_PLAYING;
    while (wanted == mine) vTaskDelay(pdMS_TO_TICKS(50));
    s = status_lock();
    s->picture = false;
    status_unlock();
    screen_end();
    photo_free(picture);
}

// ---- music

typedef struct {
    const job_t *job;
    uint32_t number;
    SemaphoreHandle_t opened, closed;
    fetch_t source;
    audio_kind_t kind;
    uint32_t offset, tag;
    int64_t total;                  // size of the whole file, -1 when not known
    uint32_t duration;
    bool ok, jumped;
    volatile bool finished;
} music_t;

// Fills the pipe. Opens the file once more when it has to start further in.
static void loader(void *arg)
{
    music_t *m = arg;
    uint8_t head[CHUNK];
    int n = 0;
    m->total = -1;
    if (fetch_open(&m->source, m->job->url, 0)) {
        while (n < CHUNK) {
            int got = fetch_read(&m->source, head + n, CHUNK - n);
            if (got <= 0) break;
            n += got;
        }
        m->kind = audio_kind(head, (size_t)n, m->source.mime[0] ? m->source.mime : m->job->meta.mime);
        m->total = m->source.length;
        m->tag = audio_tag_size(head, (size_t)n);
        m->ok = m->kind != AUDIO_NONE && n > 0;
        if (m->ok && m->job->start_ms && audio_can_seek(m->kind) && m->total > m->tag && m->duration > m->job->start_ms) {
            m->offset = m->tag + (uint32_t)((m->total - m->tag) * m->job->start_ms / m->duration);
            fetch_close(&m->source);
            m->jumped = fetch_open(&m->source, m->job->url, m->offset) && m->source.partial;
            n = 0;
            if (!m->jumped) {
                fetch_close(&m->source);
                m->ok = fetch_open(&m->source, m->job->url, 0);
            }
        }
    }
    xSemaphoreGive(m->opened);
    while (m->ok && wanted == m->number) {
        for (int sent = 0; sent < n && wanted == m->number;) {
            sent += (int)xStreamBufferSend(pipe_, head + sent, (size_t)(n - sent), pdMS_TO_TICKS(100));
        }
        n = fetch_read(&m->source, head, CHUNK);
        if (n <= 0) break;
    }
    fetch_close(&m->source);
    m->finished = true;
    xSemaphoreGive(m->closed);          // m is gone from here on
}

static esp_audio_simple_dec_handle_t open_decoder(audio_kind_t kind)
{
    static const esp_audio_simple_dec_type_t types[] = {
        [AUDIO_MP3] = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3, [AUDIO_AAC] = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC,
        [AUDIO_FLAC] = ESP_AUDIO_SIMPLE_DEC_TYPE_FLAC, [AUDIO_WAV] = ESP_AUDIO_SIMPLE_DEC_TYPE_WAV,
        [AUDIO_M4A] = ESP_AUDIO_SIMPLE_DEC_TYPE_M4A, [AUDIO_TS] = ESP_AUDIO_SIMPLE_DEC_TYPE_TS,
    };
    esp_audio_simple_dec_cfg_t cfg = {.dec_type = types[kind]};
    esp_audio_simple_dec_handle_t decoder = NULL;
    return esp_audio_simple_dec_open(&cfg, &decoder) == ESP_AUDIO_ERR_OK ? decoder : NULL;
}

// One decoded piece. Opens the speaker again when the rate changes.
static bool speak(const uint8_t *data, size_t length, const esp_audio_simple_dec_info_t *info, int *rate)
{
    static int16_t pcm[BLOCK * 2];
    size_t block = BLOCK * info->channel * info->bits_per_sample / 8;
    for (size_t at = 0; at < length; at += block) {
        int now = (int)info->sample_rate;
        int n = audio_to_speaker(data + at, length - at < block ? length - at : block, info->bits_per_sample, info->channel, &now, pcm);
        if (now != *rate) {
            if (board_audio_open(now) != ESP_OK) return false;
            *rate = now;
        }
        board_audio_write(pcm, n);
    }
    return true;
}

static void sound(music_t *m, esp_audio_simple_dec_handle_t decoder)
{
    static uint8_t in[CHUNK];
    static const int16_t silence[256 * 2];
    size_t have = 0, out_size = 16 * 1024;
    uint8_t *out = heap_caps_malloc(out_size, MALLOC_CAP_SPIRAM);
    uint64_t played_us = m->jumped ? (uint64_t)m->job->start_ms * 1000 : 0;
    int rate = 0, errors = 0;
    while (out && wanted == m->number) {
        if (paused) {
            if (rate) board_audio_write(silence, 256);
            else vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (have < sizeof(in)) have += xStreamBufferReceive(pipe_, in + have, sizeof(in) - have, have ? 0 : pdMS_TO_TICKS(40));
        bool last = m->finished && xStreamBufferIsEmpty(pipe_);
        if (!have) {
            if (last) break;
            state = MEDIA_LOADING;          // the network is too slow
            if (rate) board_audio_write(silence, 256);
            continue;
        }
        state = MEDIA_PLAYING;
        esp_audio_simple_dec_raw_t raw = {.buffer = in, .len = (uint32_t)have, .eos = last};
        bool held = false;
        while (raw.len && wanted == m->number && !(held = paused)) {
            esp_audio_simple_dec_out_t frame = {.buffer = out, .len = (uint32_t)out_size};
            esp_audio_err_t err = esp_audio_simple_dec_process(decoder, &raw, &frame);
            if (err == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                uint8_t *more = heap_caps_realloc(out, frame.needed_size, MALLOC_CAP_SPIRAM);
                if (!more) finish(m->number);
                else out = more, out_size = frame.needed_size;
                continue;
            }
            if (err != ESP_AUDIO_ERR_OK && ++errors > 50) {
                status_notice("这个音频文件播放不了", "Cannot play this audio file");
                finish(m->number);          // not what it says it is
                break;
            }
            esp_audio_simple_dec_info_t info;
            if (frame.decoded_size && esp_audio_simple_dec_get_info(decoder, &info) == ESP_AUDIO_ERR_OK && info.sample_rate) {
                if (!speak(out, frame.decoded_size, &info, &rate)) {
                    status_notice("声音输出失败", "No sound output");
                    finish(m->number);
                    break;
                }
                // The file's own bit rate tells how long it is, when the app did not.
                if (!duration && m->total > 0 && info.bitrate > 8000) {
                    duration = (uint32_t)((m->total - m->tag) * 8000 / info.bitrate);
                }
                size_t frames = frame.decoded_size / (info.channel * info.bits_per_sample / 8);
                played_us += (uint64_t)frames * 1000000 / info.sample_rate;
                position = (uint32_t)(played_us / 1000);
                errors = 0;
            }
            if (!raw.consumed && !frame.decoded_size) break;       // wants more at once
            raw.buffer += raw.consumed;
            raw.len -= raw.consumed;
        }
        if (raw.len == have && !held) {
            if (last) break;
            if (have == sizeof(in)) raw.len = 0;                    // and will never get it
        }
        memmove(in, raw.buffer, raw.len);
        have = raw.len;
    }
    free(out);
    // Let the last samples out before the output is closed.
    for (int i = 0; rate && i < 12 && wanted == m->number; i++) board_audio_write(silence, 256);
}

static void play_music(const job_t *j, uint32_t mine)
{
    music_t *m = heap_caps_calloc(1, sizeof(*m), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!m) return;
    m->job = j;
    m->number = mine;
    m->duration = duration;
    m->opened = xSemaphoreCreateBinary();
    m->closed = xSemaphoreCreateBinary();
    xStreamBufferReset(pipe_);
    if (m->opened && m->closed && sys_thread("loader", 16384, 5, loader, m)) {
        xSemaphoreTake(m->opened, portMAX_DELAY);
        esp_audio_simple_dec_handle_t decoder = m->ok ? open_decoder(m->kind) : NULL;
        can_seek = decoder && audio_can_seek(m->kind) && m->total > 0;
        ESP_LOGI(TAG, "%s, kind %d, %lld bytes", m->source.mime, m->kind, m->total);
        if (decoder) {
            while (wanted == mine && !m->finished && xStreamBufferBytesAvailable(pipe_) < START) vTaskDelay(pdMS_TO_TICKS(10));
            board_audio_volume(muted ? 0 : settings.volume);
            sound(m, decoder);
            esp_audio_simple_dec_close(decoder);
        } else if (wanted == mine) {
            if (m->total < 0 && !m->ok) status_notice("音乐下载失败", "Could not download the music");
            else status_notice("不支持这种音频格式", "This audio format is not supported");
        }
        finish(mine);                       // for the loader
        xSemaphoreTake(m->closed, portMAX_DELAY);
        board_audio_close();
    }
    if (m->opened) vSemaphoreDelete(m->opened);
    if (m->closed) vSemaphoreDelete(m->closed);
    free(m);
}

static void task(void *arg)
{
    job_t *mine = sys_alloc(sizeof(job_t));
    (void)arg;
    configASSERT(mine);
    for (;;) {
        xSemaphoreTake(work, portMAX_DELAY);
        xSemaphoreTake(guard, portMAX_DELAY);
        uint32_t number = wanted;
        bool go = job.url[0];
        *mine = job;
        job.url[0] = '\0';
        running = go;
        xSemaphoreGive(guard);
        if (go) {
            if (mine->meta.kind == KIND_IMAGE) play_photo(mine, number);
            else play_music(mine, number);
        }
        xSemaphoreTake(guard, portMAX_DELAY);
        running = false;
        bool next = job.url[0];
        if (!next) {
            state = MEDIA_STOPPED;
            position = 0;
            paused = can_seek = false;
            if (!coming) stage_release(SHOW_MEDIA);
        }
        xSemaphoreGive(guard);
        if (!next) xSemaphoreGive(idle);
    }
}

// ---- what the DLNA service and the screen call

static char last_url[URL_MAX];      // under guard

static void start(const char *url, const media_meta_t *meta, uint32_t from)
{
    xSemaphoreTake(guard, portMAX_DELAY);
    if (url) {
        snprintf(last_url, sizeof(last_url), "%s", url);
        job.meta = *meta;
        duration = meta->duration_ms;
        coming--;
    }
    memcpy(job.url, last_url, sizeof(job.url));
    job.start_ms = from;
    paused = false;
    state = MEDIA_LOADING;
    position = from;
    __atomic_add_fetch(&wanted, 1, __ATOMIC_SEQ_CST);
    xSemaphoreGive(guard);
    xSemaphoreGive(work);
}

void media_play(const char *url, const media_meta_t *meta)
{
    xSemaphoreTake(guard, portMAX_DELAY);
    coming++;
    xSemaphoreGive(guard);
    if (!stage_take(SHOW_MEDIA, player_halt)) {
        xSemaphoreTake(guard, portMAX_DELAY);
        coming--;
        xSemaphoreGive(guard);
        return;
    }
    status_t *s = status_lock();
    s->device[0] = '\0';
    snprintf(s->title, sizeof(s->title), "%s", meta->title);
    snprintf(s->artist, sizeof(s->artist), "%s", meta->artist);
    status_unlock();
    art_clear();
    if (meta->kind != KIND_IMAGE && meta->art[0]) art_url(meta->art);
    start(url, meta, 0);
}

void media_pause(bool pause)
{
    if (state == MEDIA_STOPPED) return;
    paused = pause;
    state = pause ? MEDIA_PAUSED : MEDIA_PLAYING;
}

void media_stop(void) { if (stage_current() == SHOW_MEDIA) player_halt(); }

bool media_seek(uint32_t ms)
{
    if (!can_seek || !duration || ms >= duration) return false;
    start(NULL, NULL, ms);
    return true;
}

void media_volume(int percent)
{
    settings.volume = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    muted = false;
    board_audio_volume(settings.volume);
    settings_changed();
}

void media_mute(bool on)
{
    muted = on;
    board_audio_volume(on ? 0 : settings.volume);
}

void media_status(media_status_t *out)
{
    *out = (media_status_t){.state = state, .position_ms = position, .duration_ms = duration, .volume = settings.volume, .muted = muted};
    if (paused && state != MEDIA_STOPPED) out->state = MEDIA_PAUSED;
}

void media_refused(const char *title)
{
    (void)title;
    status_notice("不支持投视频，可以用手机镜像代替", "Videos cannot be cast, mirror the phone instead");
}

// Ends whatever plays and waits for it.
void player_halt(void)
{
    xSemaphoreTake(idle, 0);
    xSemaphoreTake(guard, portMAX_DELAY);
    bool busy = running || job.url[0];
    job.url[0] = '\0';
    __atomic_add_fetch(&wanted, 1, __ATOMIC_SEQ_CST);
    xSemaphoreGive(guard);
    xSemaphoreGive(work);
    if (busy) xSemaphoreTake(idle, pdMS_TO_TICKS(12000));
}

void player_start(void)
{
    static StaticStreamBuffer_t control;
    uint8_t *storage = sys_alloc(PIPE + 1);
    guard = xSemaphoreCreateMutex();
    work = xSemaphoreCreateBinary();
    idle = xSemaphoreCreateBinary();
    configASSERT(storage && guard && work && idle);
    pipe_ = xStreamBufferCreateStatic(PIPE, 1, storage, &control);
    esp_audio_dec_register_default();
    esp_audio_simple_dec_register_default();
    xTaskCreatePinnedToCore(task, "player", 12288, NULL, 7, NULL, 1);
}
