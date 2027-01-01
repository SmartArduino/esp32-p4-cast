#include "mirror_server.h"
#include "sys.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum { HELLO_MAX = 2048, HANDSHAKE_MS = 5000, SILENCE_MS = 15000, KEY_REQUEST_MS = 500 };

static bool (*describe)(mirror_self_t *out);
static mirror_sink_t sink;
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static bool running;                // a session thread exists
static volatile bool stopping;      // and has been told to finish

static bool reply(int fd, packet_type_t type, uint64_t pts, const void *payload, size_t length)
{
    uint8_t header[PKT_HEADER];
    packet_pack(&(packet_t){.type = (uint8_t)type, .length = (uint32_t)length, .pts = pts}, header);
    return net_send_all(fd, header, sizeof(header)) && (!length || net_send_all(fd, payload, length));
}

static bool waiting(int fd)
{
    uint8_t header[PKT_HEADER];
    return recv(fd, header, sizeof(header), MSG_PEEK | MSG_DONTWAIT) == sizeof(header);
}

// The socket wakes up several times a second, so that mirror_stop is noticed
// while the sender is quiet.
static bool receive(int fd, void *data, size_t length)
{
    uint8_t *p = data;
    uint32_t heard = sys_ms();
    while (length) {
        if (stopping) return false;
        ssize_t n = recv(fd, p, length, 0);
        if (n > 0) {
            p += n;
            length -= (size_t)n;
            heard = sys_ms();
        } else if (!n || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) || sys_ms() - heard > SILENCE_MS) {
            return false;
        }
    }
    return true;
}

static bool skip(int fd, size_t length)
{
    uint8_t bin[256];
    while (length) {
        size_t n = length < sizeof(bin) ? length : sizeof(bin);
        if (!receive(fd, bin, n)) return false;
        length -= n;
    }
    return true;
}

static void stream(int fd, codec_t codec)
{
    uint8_t *buffer = NULL, header[PKT_HEADER];
    size_t size = 0;
    uint32_t asked = sys_ms() - KEY_REQUEST_MS;
    packet_t p;
    while (receive(fd, header, sizeof(header)) && packet_unpack(header, &p)) {
        bool picture = p.type == PKT_KEY || p.type == PKT_FRAME;
        if (!picture && p.type != PKT_CONFIG) {
            if (!skip(fd, p.length)) break;
            if (p.type == PKT_STOP) break;
            if (p.type == PKT_PING && !reply(fd, PKT_PONG, p.pts, NULL, 0)) break;
            continue;
        }
        if (p.length > size) {
            // Grows in steps, a stream settles on one size quickly.
            size = (p.length + 65535) & ~(size_t)65535;
            free(buffer);
            buffer = sys_alloc(size);
            if (!buffer) break;
        }
        if (!receive(fd, buffer, p.length)) break;
        if (p.type == PKT_CONFIG) {
            sink.config(buffer, p.length);
            continue;
        }
        bool ok = sink.picture(buffer, p.length, p.type == PKT_KEY, waiting(fd));
        if (codec == CODEC_MJPEG) {
            if (!reply(fd, PKT_SHOWN, p.pts, NULL, 0)) break;
        } else if (!ok && sys_ms() - asked >= KEY_REQUEST_MS) {
            asked = sys_ms();
            if (!reply(fd, PKT_REQUEST_KEY, 0, NULL, 0)) break;
        }
    }
    free(buffer);
}

typedef struct { int fd; hello_t hello; mirror_self_t self; } session_t;

static void session(void *arg)
{
    session_t *s = arg;
    char ack[320];
    const char *refusal = sink.begin(&s->hello) ? NULL : "busy";
    size_t n = hello_ack_json(&s->self, refusal, ack, sizeof(ack));
    bool ok = reply(s->fd, PKT_HELLO_ACK, 0, ack, n);
    if (!refusal) {
        if (ok) stream(s->fd, s->hello.codec);
        sink.end();
    }
    reply(s->fd, PKT_STOP, 0, NULL, 0);
    close(s->fd);
    free(s);
    pthread_mutex_lock(&guard);
    running = false;
    pthread_mutex_unlock(&guard);
}

void mirror_stop(void)
{
    pthread_mutex_lock(&guard);
    while (running) {
        stopping = true;            // every time: another caller may have cleared it
        pthread_mutex_unlock(&guard);
        sys_sleep(10);
        pthread_mutex_lock(&guard);
    }
    stopping = false;
    pthread_mutex_unlock(&guard);
}

// Reads the greeting. A connection that says nothing useful never disturbs
// the one that is running.
static bool greet(int fd, session_t *s)
{
    uint8_t header[PKT_HEADER];
    char text[HELLO_MAX];
    packet_t p;
    if (!net_recv_all(fd, header, sizeof(header)) || !packet_unpack(header, &p) || p.type != PKT_HELLO ||
        p.length >= sizeof(text) || !net_recv_all(fd, text, p.length)) return false;
    if (!hello_parse(text, p.length, &s->hello) || !describe(&s->self)) return false;
    const char *refusal = s->hello.version != 1 ? "version" : s->hello.codec == CODEC_OTHER ? "codec" : NULL;
    if (!refusal) return true;
    size_t n = hello_ack_json(&s->self, refusal, text, sizeof(text));
    reply(fd, PKT_HELLO_ACK, 0, text, n);
    return false;
}

static void accept_thread(void *arg)
{
    (void)arg;
    int listener;
    while ((listener = net_listen(MIRROR_TCP_PORT)) < 0) sys_sleep(2000);
    for (;;) {
        struct sockaddr_in from;
        socklen_t length = sizeof(from);
        int fd = accept(listener, (struct sockaddr *)&from, &length), on = 1;
        if (fd < 0) {
            sys_sleep(200);
            continue;
        }
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
        net_timeouts(fd, HANDSHAKE_MS, 3000);
        session_t *s = calloc(1, sizeof(*s));
        if (!s || !greet(fd, s)) {
            free(s);
            close(fd);
            continue;
        }
        if (!s->hello.name[0]) inet_ntop(AF_INET, &from.sin_addr, s->hello.name, sizeof(s->hello.name));
        net_timeouts(fd, 250, 3000);
        s->fd = fd;
        mirror_stop();
        pthread_mutex_lock(&guard);
        running = true;
        pthread_mutex_unlock(&guard);
        if (!sys_thread_fast("mirror", 24576, 6, session, s)) {
            pthread_mutex_lock(&guard);
            running = false;
            pthread_mutex_unlock(&guard);
            free(s);
            close(fd);
        }
    }
}

static void discovery_thread(void *arg)
{
    (void)arg;
    char text[512];
    int fd = -1;
    for (;;) {
        if (fd < 0) {
            int on = 1;
            struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(MIRROR_UDP_PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
            fd = socket(AF_INET, SOCK_DGRAM, 0);
            if (fd >= 0) setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
            if (fd < 0 || bind(fd, (struct sockaddr *)&a, sizeof(a))) {
                if (fd >= 0) close(fd);
                fd = -1;
                sys_sleep(2000);
                continue;
            }
        }
        struct sockaddr_in from;
        socklen_t length = sizeof(from);
        ssize_t n = recvfrom(fd, text, sizeof(text) - 1, 0, (struct sockaddr *)&from, &length);
        if (n < 0) {
            close(fd);
            fd = -1;
            sys_sleep(200);
            continue;
        }
        while (n && (text[n - 1] == '\n' || text[n - 1] == '\r' || text[n - 1] == ' ')) n--;
        text[n] = '\0';
        mirror_self_t self;
        if (strcmp(text, MIRROR_DISCOVER) || !describe(&self)) continue;
        size_t size = discovery_json(&self, text, sizeof(text));
        if (size) sendto(fd, text, size, 0, (struct sockaddr *)&from, length);
    }
}

void mirror_start(bool (*self)(mirror_self_t *out), const mirror_sink_t *to)
{
    describe = self;
    sink = *to;
    sys_thread("mirror_tcp", 8192, 5, accept_thread, NULL);
    sys_thread("mirror_udp", 4096, 4, discovery_thread, NULL);
}
