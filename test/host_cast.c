// The cast receiver without a board: the real network code with a stand-in
// for the decoder and the player. Prints one line per thing that happens.
// The address to answer on is the first argument.
#include "dlna_server.h"
#include "mirror_server.h"
#include "sys.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *ip;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static media_status_t player = {.volume = 50};
static uint32_t started;
static bool want_key;

#define SAY(...) do { printf(__VA_ARGS__); putchar('\n'); fflush(stdout); } while (0)

static bool mirror_self(mirror_self_t *out)
{
    memset(out, 0, sizeof(*out));
    strcpy(out->id, "c0ffee01");
    strcpy(out->name, "P4 投屏");
    strcpy(out->ip, ip);
    out->port = MIRROR_TCP_PORT;
    out->short_edge = 400;
    out->fps = 30;
    return true;
}

static bool dlna_self(dlna_self_t *out)
{
    memset(out, 0, sizeof(*out));
    strcpy(out->uuid, "4d696e69-0000-4000-8000-a1b2c3d4e5f6");
    strcpy(out->name, "P4 投屏");
    snprintf(out->address, sizeof(out->address), "%s:%d", ip, DLNA_PORT);
    return true;
}

static unsigned sum(const uint8_t *data, size_t length)
{
    unsigned a = 1, b = 0;
    while (length--) {
        a = (a + *data++) % 65521;
        b = (b + a) % 65521;
    }
    return b << 16 | a;
}

static bool begin(const hello_t *h)
{
    SAY("begin %s %d %dx%d@%d", h->name, h->codec, h->width, h->height, h->fps);
    want_key = true;
    return strcmp(h->name, "unwanted");
}

static void config(const uint8_t *data, size_t length) { SAY("config %zu %08x", length, sum(data, length)); }

static bool picture(const uint8_t *data, size_t length, bool key, bool behind)
{
    (void)behind;
    if (key) want_key = false;
    SAY("%s %zu %08x", key ? "key" : "frame", length, sum(data, length));
    return !want_key;
}

static void end(void) { SAY("end"); }

void media_refused(const char *title) { SAY("refused %s", title); }

void media_play(const char *url, const media_meta_t *m)
{
    pthread_mutex_lock(&lock);
    player.state = MEDIA_PLAYING;
    player.duration_ms = m->duration_ms;
    started = sys_ms();
    pthread_mutex_unlock(&lock);
    SAY("play %d %s | %s | %s", m->kind, url, m->title, m->artist);
}

void media_pause(bool pause)
{
    player.state = pause ? MEDIA_PAUSED : MEDIA_PLAYING;
    SAY("pause %d", pause);
}

void media_stop(void)
{
    if (player.state != MEDIA_STOPPED) SAY("stop");
    player.state = MEDIA_STOPPED;
}

bool media_seek(uint32_t ms)
{
    SAY("seek %u", ms);
    return ms < 100000;
}

void media_volume(int percent) { player.volume = percent; SAY("volume %d", percent); }
void media_mute(bool muted) { player.muted = muted; SAY("mute %d", muted); }

void media_status(media_status_t *out)
{
    pthread_mutex_lock(&lock);
    player.position_ms = player.state == MEDIA_PLAYING ? sys_ms() - started : 0;
    *out = player;
    pthread_mutex_unlock(&lock);
}

int main(int argc, char **argv)
{
    static const mirror_sink_t sink = {begin, config, picture, end};
    ip = argc > 1 ? argv[1] : "127.0.0.1";
    mirror_start(mirror_self, &sink);
    dlna_start(dlna_self);
    SAY("ready");
    while (getchar() != EOF) { }        // the test closes our input when it is done
    return 0;
}
