#include "app.h"
#include "sys.h"

#include <pthread.h>
#include <stdio.h>

static pthread_mutex_t taking = PTHREAD_MUTEX_INITIALIZER;     // held while someone is being ended
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static show_t current;
static void (*end_current)(void);

static pthread_mutex_t status_guard = PTHREAD_MUTEX_INITIALIZER;
static status_t status;

bool stage_take(show_t who, void (*leave)(void))
{
    // Not for ever: whoever is taking over may be waiting for the caller.
    for (int ms = 0; pthread_mutex_trylock(&taking); ms += 10) {
        if (ms > 3000) return false;
        sys_sleep(10);
    }
    pthread_mutex_lock(&guard);
    void (*end)(void) = current != who ? end_current : NULL;
    current = who;
    end_current = leave;
    pthread_mutex_unlock(&guard);
    if (end) end();
    pthread_mutex_unlock(&taking);
    return true;
}

void stage_release(show_t who)
{
    pthread_mutex_lock(&guard);
    if (current == who) {
        current = SHOW_IDLE;
        end_current = NULL;
    }
    pthread_mutex_unlock(&guard);
}

show_t stage_current(void) { return current; }
static void end_task(void *arg)
{
    (void)arg;
    stage_take(SHOW_IDLE, NULL);
}

void stage_end(void) { sys_thread("end", 6144, 5, end_task, NULL); }

status_t *status_lock(void)
{
    pthread_mutex_lock(&status_guard);
    return &status;
}

void status_unlock(void)
{
    status.revision++;
    pthread_mutex_unlock(&status_guard);
}

void status_notice(const char *zh, const char *en)
{
    status_t *s = status_lock();
    snprintf(s->notice, sizeof(s->notice), "%s", settings.english ? en : zh);
    s->notice_ms = sys_ms();
    status_unlock();
}
