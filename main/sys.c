#include "sys.h"

#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

typedef struct { void (*fn)(void *); void *arg; } start_t;

static void run(void *p)
{
    start_t s = *(start_t *)p;
    free(p);
    s.fn(s.arg);
    vTaskDeleteWithCaps(NULL);
}

static bool start(const char *name, size_t stack, int priority, void (*fn)(void *), void *arg, BaseType_t core, uint32_t memory)
{
    start_t *s = malloc(sizeof(*s));
    if (!s) return false;
    *s = (start_t){fn, arg};
    if (xTaskCreatePinnedToCoreWithCaps(run, name, stack, s, (UBaseType_t)priority, NULL, core, memory | MALLOC_CAP_8BIT) == pdPASS) return true;
    ESP_LOGE("sys", "no memory for the %s thread", name);
    free(s);
    return false;
}

// Stacks in PSRAM: none of these threads writes to flash.
bool sys_thread(const char *name, size_t stack, int priority, void (*fn)(void *), void *arg)
{
    return start(name, stack, priority, fn, arg, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
}

bool sys_thread_fast(const char *name, size_t stack, int priority, void (*fn)(void *), void *arg)
{
    return start(name, stack, priority, fn, arg, 1, MALLOC_CAP_INTERNAL) ||
           start(name, stack, priority, fn, arg, 1, MALLOC_CAP_SPIRAM);
}

void sys_sleep(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
uint32_t sys_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
uint32_t sys_random(void) { return esp_random(); }
void *sys_alloc(size_t size) { return heap_caps_aligned_alloc(128, size, MALLOC_CAP_SPIRAM); }

#else
#include <pthread.h>
#include <time.h>

typedef struct { void (*fn)(void *); void *arg; } start_t;

static void *run(void *p)
{
    start_t s = *(start_t *)p;
    free(p);
    s.fn(s.arg);
    return NULL;
}

bool sys_thread(const char *name, size_t stack, int priority, void (*fn)(void *), void *arg)
{
    pthread_t thread;
    start_t *s = malloc(sizeof(*s));
    (void)name, (void)stack, (void)priority;
    if (!s) return false;
    *s = (start_t){fn, arg};
    if (pthread_create(&thread, NULL, run, s)) {
        free(s);
        return false;
    }
    pthread_detach(thread);
    return true;
}

bool sys_thread_fast(const char *name, size_t stack, int priority, void (*fn)(void *), void *arg)
{
    return sys_thread(name, stack, priority, fn, arg);
}

void sys_sleep(uint32_t ms) { usleep(ms * 1000); }

uint32_t sys_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

uint32_t sys_random(void) { return (uint32_t)random(); }
void *sys_alloc(size_t size) { return malloc(size); }
#endif

bool net_send_all(int fd, const void *data, size_t length)
{
    const char *p = data;
    while (length) {
        ssize_t n = send(fd, p, length, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        length -= (size_t)n;
    }
    return true;
}

bool net_recv_all(int fd, void *data, size_t length)
{
    char *p = data;
    while (length) {
        ssize_t n = recv(fd, p, length, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        length -= (size_t)n;
    }
    return true;
}

void net_timeouts(int fd, uint32_t receive_ms, uint32_t send_ms)
{
    struct timeval r = {(time_t)(receive_ms / 1000), (suseconds_t)(receive_ms % 1000 * 1000)};
    struct timeval s = {(time_t)(send_ms / 1000), (suseconds_t)(send_ms % 1000 * 1000)};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &r, sizeof(r));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &s, sizeof(s));
}

int net_listen(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0), on = 1;
    if (fd < 0) return -1;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) || listen(fd, 4)) {
        close(fd);
        return -1;
    }
    return fd;
}
