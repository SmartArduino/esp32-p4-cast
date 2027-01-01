#include "dlna_server.h"
#include "sys.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

enum {
    WORKERS = 3,
    HEAD_MAX = 2048,
    BODY_MAX = 32 * 1024,
    REPLY_MAX = 24 * 1024,
    URI_MAX = 2048,
    DIDL_MAX = 8 * 1024,
    SUBSCRIBERS = 8,
    LEASE_S = 1800,
    ANNOUNCE_MS = 600 * 1000,
};

static bool (*describe)(dlna_self_t *out);
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t accepting = PTHREAD_MUTEX_INITIALIZER;
static int listener = -1;

// What the control point has loaded. Under guard.
static char *uri, *didl;            // URI_MAX and DIDL_MAX bytes
static media_meta_t meta;

typedef struct {
    char sid[48];
    char path[192];
    struct sockaddr_in to;
    service_t service;
    uint32_t key, until;            // next event number, sys_ms() of the end
    bool used, fresh;               // fresh: has not had its first event
} subscriber_t;
static subscriber_t subscribers[SUBSCRIBERS];       // under guard

// ---- SOAP

typedef struct { char *text; size_t size, used; } buffer_t;

static void add(buffer_t *b, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = vsnprintf(b->text + b->used, b->size - b->used, format, args);
    va_end(args);
    if (n > 0) b->used += (size_t)n < b->size - b->used ? (size_t)n : b->size - b->used - 1;
}

// Escapes straight into the reply, the value can be long.
static void add_value(buffer_t *b, const char *name, const char *value)
{
    add(b, "<%s>", name);
    xml_escape(value, b->text + b->used, b->size - b->used);
    b->used += strlen(b->text + b->used);
    add(b, "</%s>", name);
}

static void add_number(buffer_t *b, const char *name, int value) { add(b, "<%s>%d</%s>", name, value, name); }

// Apps remember this and grey out the rest, so it does not follow the state.
#define ACTIONS "Play,Pause,Stop,Seek"

static const char *transport_state(const media_status_t *now)
{
    return !uri[0] ? "NO_MEDIA_PRESENT" : now->state == MEDIA_PLAYING ? "PLAYING" : now->state == MEDIA_PAUSED ? "PAUSED_PLAYBACK"
           : now->state == MEDIA_LOADING ? "TRANSITIONING" : "STOPPED";
}

enum {
    ERROR_ACTION = 401, ERROR_ARGUMENT = 402, ERROR_STATE = 701, ERROR_SEEK_MODE = 710, ERROR_SEEK_TARGET = 711,
    ERROR_FORMAT = 714, ERROR_INSTANCE = 718,
};

static const char *error_text(int code)
{
    switch (code) {
    case ERROR_ACTION: return "Invalid Action";
    case ERROR_ARGUMENT: return "Invalid Args";
    case ERROR_STATE: return "Transition not available";
    case ERROR_SEEK_MODE: return "Seek mode not supported";
    case ERROR_SEEK_TARGET: return "Illegal seek target";
    case ERROR_FORMAT: return "Illegal MIME-type";
    case ERROR_INSTANCE: return "Invalid InstanceID";
    default: return "Action Failed";
    }
}

static int transport(const char *action, const char *body, buffer_t *out)
{
    media_status_t now;
    char text[32];
    media_status(&now);
    if (!strcmp(action, "SetAVTransportURI")) {
        media_meta_t next;
        char *next_uri = sys_alloc(URI_MAX), *next_didl = sys_alloc(DIDL_MAX);
        int error = ERROR_ARGUMENT;
        if (next_uri && next_didl && xml_text(body, "CurrentURI", next_uri, URI_MAX)) {
            xml_text(body, "CurrentURIMetaData", next_didl, DIDL_MAX);
            media_describe(next_didl, next_uri, &next);
            bool http = !strncasecmp(next_uri, "http://", 7) || !strncasecmp(next_uri, "https://", 8);
            error = !next_uri[0] || (http && next.kind != KIND_VIDEO) ? 0 : ERROR_FORMAT;
        }
        if (!error) {
            media_stop();
            pthread_mutex_lock(&guard);
            strcpy(uri, next_uri);
            strcpy(didl, next_didl);
            meta = next;
            pthread_mutex_unlock(&guard);
        } else if (error == ERROR_FORMAT) {
            media_refused(next.title);
        }
        free(next_uri);
        free(next_didl);
        return error;
    }
    if (!strcmp(action, "Play")) {
        if (!uri[0]) return ERROR_STATE;
        if (now.state == MEDIA_PAUSED) media_pause(false);
        else if (now.state == MEDIA_STOPPED) media_play(uri, &meta);
        return 0;
    }
    if (!strcmp(action, "Pause")) {
        if (now.state != MEDIA_PLAYING && now.state != MEDIA_PAUSED) return ERROR_STATE;
        media_pause(true);
        return 0;
    }
    if (!strcmp(action, "Stop")) {
        media_stop();
        return 0;
    }
    if (!strcmp(action, "Seek")) {
        uint32_t ms;
        xml_text(body, "Unit", text, sizeof(text));
        if (!strcmp(text, "TRACK_NR")) return 0;
        if (strcmp(text, "REL_TIME") && strcmp(text, "ABS_TIME")) return ERROR_SEEK_MODE;
        xml_text(body, "Target", text, sizeof(text));
        if (!time_parse(text, &ms)) return ERROR_SEEK_TARGET;
        return media_seek(ms) ? 0 : ERROR_SEEK_MODE;
    }
    if (!strcmp(action, "Next") || !strcmp(action, "Previous")) return ERROR_STATE;     // there is one track

    uint32_t duration = now.duration_ms ? now.duration_ms : meta.duration_ms;
    if (!strcmp(action, "GetTransportInfo")) {
        add_value(out, "CurrentTransportState", transport_state(&now));
        add_value(out, "CurrentTransportStatus", "OK");
        add_value(out, "CurrentSpeed", "1");
    } else if (!strcmp(action, "GetPositionInfo")) {
        add_number(out, "Track", uri[0] ? 1 : 0);
        time_format(duration, text);
        add_value(out, "TrackDuration", text);
        add_value(out, "TrackMetaData", didl);
        add_value(out, "TrackURI", uri);
        time_format(now.position_ms, text);
        add_value(out, "RelTime", text);
        add_value(out, "AbsTime", text);
        add_number(out, "RelCount", 2147483647);
        add_number(out, "AbsCount", 2147483647);
    } else if (!strcmp(action, "GetMediaInfo")) {
        add_number(out, "NrTracks", uri[0] ? 1 : 0);
        time_format(duration, text);
        add_value(out, "MediaDuration", text);
        add_value(out, "CurrentURI", uri);
        add_value(out, "CurrentURIMetaData", didl);
        add_value(out, "NextURI", "");
        add_value(out, "NextURIMetaData", "");
        add_value(out, "PlayMedium", uri[0] ? "NETWORK" : "NONE");
        add_value(out, "RecordMedium", "NOT_IMPLEMENTED");
        add_value(out, "WriteStatus", "NOT_IMPLEMENTED");
    } else if (!strcmp(action, "GetDeviceCapabilities")) {
        add_value(out, "PlayMedia", "NETWORK");
        add_value(out, "RecMedia", "NOT_IMPLEMENTED");
        add_value(out, "RecQualityModes", "NOT_IMPLEMENTED");
    } else if (!strcmp(action, "GetTransportSettings")) {
        add_value(out, "PlayMode", "NORMAL");
        add_value(out, "RecQualityMode", "NOT_IMPLEMENTED");
    } else if (!strcmp(action, "GetCurrentTransportActions")) {
        add_value(out, "Actions", uri[0] ? ACTIONS : "");
    }
    return 0;
}

static int rendering(const char *action, const char *body, buffer_t *out)
{
    media_status_t now;
    char text[16];
    media_status(&now);
    if (!strcmp(action, "GetVolume")) {
        add_number(out, "CurrentVolume", now.volume);
    } else if (!strcmp(action, "GetMute")) {
        add_number(out, "CurrentMute", now.muted);
    } else if (!strcmp(action, "ListPresets")) {
        add_value(out, "CurrentPresetNameList", "FactoryDefaults");
    } else if (!strcmp(action, "SetVolume")) {
        xml_text(body, "DesiredVolume", text, sizeof(text));
        int volume = atoi(text);
        if (!isdigit((unsigned char)text[0]) || volume > 100) return ERROR_ARGUMENT;
        media_volume(volume);
    } else if (!strcmp(action, "SetMute")) {
        xml_text(body, "DesiredMute", text, sizeof(text));
        media_mute(!strcmp(text, "1") || !strcasecmp(text, "true") || !strcasecmp(text, "yes"));
    }
    return 0;
}

static int connection(const char *action, buffer_t *out)
{
    if (!strcmp(action, "GetProtocolInfo")) {
        add_value(out, "Source", "");
        add_value(out, "Sink", dlna_formats);
    } else if (!strcmp(action, "GetCurrentConnectionIDs")) {
        add_value(out, "ConnectionIDs", "0");
    } else {
        add_number(out, "RcsID", 0);
        add_number(out, "AVTransportID", 0);
        add_value(out, "ProtocolInfo", "");
        add_value(out, "PeerConnectionManager", "");
        add_number(out, "PeerConnectionID", -1);
        add_value(out, "Direction", "Input");
        add_value(out, "Status", "OK");
    }
    return 0;
}

static void send_reply(int fd, const char *status, const char *extra, const char *body, size_t length)
{
    char head[384];
    int n = snprintf(head, sizeof(head), "HTTP/1.1 %s\r\nSERVER: " DLNA_SERVER "\r\nCONNECTION: close\r\n"
                     "CONTENT-TYPE: text/xml; charset=\"utf-8\"\r\n%sCONTENT-LENGTH: %u\r\n\r\n",
                     status, extra, (unsigned)length);
    if (net_send_all(fd, head, (size_t)n) && length) net_send_all(fd, body, length);
}

static void control(int fd, service_t service, const char *head, const char *body)
{
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;     // one action at a time
    char action[128], instance[8];
    char *name = NULL;
    if (header_value(head, "SOAPACTION", action, sizeof(action))) {
        name = strchr(action, '#');
        if (name) {
            *name++ = '\0';
            name[strcspn(name, "\"")] = '\0';
            if (strcmp(action + (action[0] == '"'), service_type(service))) name = NULL;
        }
    }
    buffer_t out = {.text = sys_alloc(REPLY_MAX), .size = REPLY_MAX};
    if (!out.text) {
        send_reply(fd, "503 Service Unavailable", "", "", 0);
        return;
    }
    add(&out, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>");
    size_t start = out.used;
    int error = ERROR_ACTION;
    if (name && service_has_action(service, name)) {
        add(&out, "<u:%sResponse xmlns:u=\"%s\">", name, service_type(service));
        if (service != SERVICE_CONNECTION && xml_text(body, "InstanceID", instance, sizeof(instance)) && atoi(instance)) {
            error = ERROR_INSTANCE;
        } else {
            pthread_mutex_lock(&one);
            error = service == SERVICE_TRANSPORT ? transport(name, body, &out)
                    : service == SERVICE_RENDERING ? rendering(name, body, &out) : connection(name, &out);
            pthread_mutex_unlock(&one);
        }
        add(&out, "</u:%sResponse>", name);
    }
    if (error) {
        out.used = start;
        add(&out, "<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail>"
            "<UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>%d</errorCode>"
            "<errorDescription>%s</errorDescription></UPnPError></detail></s:Fault>", error, error_text(error));
    }
    add(&out, "</s:Body></s:Envelope>\n");
    send_reply(fd, error ? "500 Internal Server Error" : "200 OK", "EXT:\r\n", out.text, out.used);
    free(out.text);
}

// ---- events

// "<http://192.168.1.7:5000/events>". Events only go back to the machine that
// asked for them, otherwise a subscription could aim requests at others.
static bool callback_parse(const char *header, const struct sockaddr_in *peer, subscriber_t *s)
{
    char host[16];
    unsigned port = 80;
    int used = 0;
    const char *p = strcasestr(header, "<http://");
    if (!p || sscanf(p + 8, "%15[0-9.]%n", host, &used) != 1) return false;
    p += 8 + used;
    if (*p == ':') {
        if (sscanf(p, ":%5u%n", &port, &used) != 1 || !port || port > 65535) return false;
        p += used;
    }
    size_t n = strcspn(p, "> \r\n");
    if (n >= sizeof(s->path)) return false;
    memcpy(s->path, n ? p : "/", n ? n : 1);
    s->path[n ? n : 1] = '\0';
    s->to = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    return inet_pton(AF_INET, host, &s->to.sin_addr) == 1 && s->to.sin_addr.s_addr == peer->sin_addr.s_addr;
}

static void subscribe(int fd, service_t service, const char *head, const struct sockaddr_in *peer)
{
    char callback[256], sid[48], extra[96];
    bool renew = header_value(head, "SID", sid, sizeof(sid)), ok = false, full = false;
    subscriber_t s = {.service = service, .used = true, .fresh = true};
    if (!renew) {
        ok = header_value(head, "CALLBACK", callback, sizeof(callback)) && callback_parse(callback, peer, &s);
        snprintf(sid, sizeof(sid), "uuid:%08x-%04x-4%03x-8%03x-%08x%04x", (unsigned)sys_random(), (unsigned)sys_random() & 0xFFFF,
                 (unsigned)sys_random() & 0xFFF, (unsigned)sys_random() & 0xFFF, (unsigned)sys_random(), (unsigned)sys_random() & 0xFFFF);
        memcpy(s.sid, sid, sizeof(sid));
    }
    pthread_mutex_lock(&guard);
    for (int i = 0; renew && i < SUBSCRIBERS; i++) {
        if (!subscribers[i].used || strcmp(subscribers[i].sid, sid)) continue;
        subscribers[i].until = sys_ms() + LEASE_S * 1000;
        ok = true;
    }
    if (!renew && ok) {
        full = true;
        for (int i = 0; full && i < SUBSCRIBERS; i++) {
            if (subscribers[i].used) continue;
            s.until = sys_ms() + LEASE_S * 1000;
            subscribers[i] = s;
            full = false;
        }
    }
    pthread_mutex_unlock(&guard);
    snprintf(extra, sizeof(extra), "SID: %s\r\nTIMEOUT: Second-%d\r\n", sid, LEASE_S);
    if (ok && !full) send_reply(fd, "200 OK", extra, "", 0);
    else send_reply(fd, full ? "503 Service Unavailable" : "412 Precondition Failed", "", "", 0);
}

static void unsubscribe(int fd, const char *head)
{
    char sid[48];
    bool found = false;
    header_value(head, "SID", sid, sizeof(sid));
    pthread_mutex_lock(&guard);
    for (int i = 0; i < SUBSCRIBERS; i++) {
        if (subscribers[i].used && !strcmp(subscribers[i].sid, sid)) {
            subscribers[i].used = false;
            found = true;
        }
    }
    pthread_mutex_unlock(&guard);
    send_reply(fd, found ? "200 OK" : "412 Precondition Failed", "", "", 0);
}

static bool deliver(const subscriber_t *s, const char *body, size_t length)
{
    char head[512], ip[16], answer[16];
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    net_timeouts(fd, 2000, 2000);
    bool ok = false;
    if (!connect(fd, (const struct sockaddr *)&s->to, sizeof(s->to))) {
        inet_ntop(AF_INET, &s->to.sin_addr, ip, sizeof(ip));
        int n = snprintf(head, sizeof(head), "NOTIFY %s HTTP/1.1\r\nHOST: %s:%u\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\n"
                         "NT: upnp:event\r\nNTS: upnp:propchange\r\nSID: %s\r\nSEQ: %u\r\nCONNECTION: close\r\n"
                         "CONTENT-LENGTH: %u\r\n\r\n", s->path, ip, ntohs(s->to.sin_port), s->sid, (unsigned)s->key, (unsigned)length);
        ok = net_send_all(fd, head, (size_t)n) && net_send_all(fd, body, length) && recv(fd, answer, sizeof(answer), 0) > 0;
    }
    close(fd);
    return ok;
}

// The properties of a service as an event message.
static void event_body(service_t service, const media_status_t *now, buffer_t *out)
{
    add(out, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<e:propertyset xmlns:e=\"urn:schemas-upnp-org:event-1-0\">");
    if (service == SERVICE_CONNECTION) {
        add(out, "<e:property><SourceProtocolInfo></SourceProtocolInfo></e:property><e:property>");
        add_value(out, "SinkProtocolInfo", dlna_formats);
        add(out, "</e:property><e:property><CurrentConnectionIDs>0</CurrentConnectionIDs></e:property></e:propertyset>\n");
        return;
    }
    buffer_t change = {.text = sys_alloc(6144), .size = 6144};
    if (!change.text) return;
    if (service == SERVICE_RENDERING) {
        add(&change, "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/RCS/\"><InstanceID val=\"0\">"
            "<Volume channel=\"Master\" val=\"%d\"/><Mute channel=\"Master\" val=\"%d\"/></InstanceID></Event>", now->volume, now->muted);
    } else {
        char time[16], *escaped = sys_alloc(4096);
        if (escaped) {
            time_format(now->duration_ms ? now->duration_ms : meta.duration_ms, time);
            xml_escape(uri, escaped, 4096);
            add(&change, "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/AVT/\"><InstanceID val=\"0\">"
                "<TransportState val=\"%s\"/><TransportStatus val=\"OK\"/><CurrentTrackDuration val=\"%s\"/>"
                "<CurrentMediaDuration val=\"%s\"/><CurrentTransportActions val=\"%s\"/><AVTransportURI val=\"%s\"/><CurrentTrackURI val=\"%s\"/></InstanceID></Event>",
                transport_state(now), time, time, uri[0] ? ACTIONS : "", escaped, escaped);
        }
        free(escaped);
    }
    add(out, "<e:property>");
    add_value(out, "LastChange", change.text);
    add(out, "</e:property></e:propertyset>\n");
    free(change.text);
}

static void event_thread(void *arg)
{
    media_status_t last = {0};
    char *last_uri = calloc(1, URI_MAX);
    buffer_t body = {.text = sys_alloc(REPLY_MAX), .size = REPLY_MAX};
    (void)arg;
    for (; last_uri && body.text; sys_sleep(300)) {
        media_status_t now;
        media_status(&now);
        bool changed[SERVICE_COUNT] = {
            [SERVICE_TRANSPORT] = now.state != last.state || now.duration_ms != last.duration_ms || strcmp(uri, last_uri),
            [SERVICE_RENDERING] = now.volume != last.volume || now.muted != last.muted,
        };
        last = now;
        pthread_mutex_lock(&guard);
        strcpy(last_uri, uri);
        pthread_mutex_unlock(&guard);
        for (int i = 0; i < SUBSCRIBERS; i++) {
            pthread_mutex_lock(&guard);
            subscriber_t *s = &subscribers[i], copy;
            if (s->used && (int32_t)(s->until - sys_ms()) < 0) s->used = false;
            bool due = s->used && (s->fresh || changed[s->service]);
            if (due) {
                copy = *s;
                s->fresh = false;
                s->key = s->key == UINT32_MAX ? 1 : s->key + 1;
                body.used = 0;
                event_body(s->service, &now, &body);
            }
            pthread_mutex_unlock(&guard);
            if (!due) continue;
            // The first event must not overtake the answer to SUBSCRIBE.
            if (copy.fresh) sys_sleep(100);
            if (deliver(&copy, body.text, body.used)) continue;
            pthread_mutex_lock(&guard);
            if (!strcmp(s->sid, copy.sid)) s->used = false;     // nobody there any more
            pthread_mutex_unlock(&guard);
        }
    }
}

// ---- HTTP

static void serve(int fd, const struct sockaddr_in *peer)
{
    char head[HEAD_MAX + 1], text[24], method[16], path[64];
    size_t used = 0;
    char *end = NULL;
    while (!end && used < HEAD_MAX) {
        ssize_t n = recv(fd, head + used, HEAD_MAX - used, 0);
        if (n <= 0) return;
        used += (size_t)n;
        head[used] = '\0';
        end = strstr(head, "\r\n\r\n");
    }
    if (!end || sscanf(head, "%15s %63s", method, path) != 2) return;
    size_t body_length = header_value(head, "CONTENT-LENGTH", text, sizeof(text)) ? strtoul(text, NULL, 10) : 0;
    if (body_length > BODY_MAX) {
        send_reply(fd, "413 Payload Too Large", "", "", 0);
        return;
    }
    char *body = sys_alloc(body_length + 1);
    if (!body) return;
    size_t have = used - (size_t)(end + 4 - head);
    if (have > body_length) have = body_length;
    memcpy(body, end + 4, have);
    end[2] = '\0';
    if (have < body_length && header_value(head, "EXPECT", text, sizeof(text))) net_send_all(fd, "HTTP/1.1 100 Continue\r\n\r\n", 25);
    bool complete = net_recv_all(fd, body + have, body_length - have);
    body[body_length] = '\0';

    bool get = !strcmp(method, "GET"), only_head = !strcmp(method, "HEAD"), known = false;
    if (complete && (get || only_head)) {
        char *page = sys_alloc(REPLY_MAX);
        dlna_self_t self;
        int n = -1;
        if (page && !strcmp(path, "/description.xml") && describe(&self)) n = description_xml(&self, page, REPLY_MAX);
        for (int i = 0; page && i < SERVICE_COUNT; i++) {
            char wanted[64];
            snprintf(wanted, sizeof(wanted), "/%s/scpd.xml", service_path(i));
            if (!strcmp(path, wanted)) n = service_xml(i, page, REPLY_MAX);
        }
        known = n >= 0;
        if (known) send_reply(fd, "200 OK", "", page, only_head ? 0 : (size_t)n);
        free(page);
    }
    for (int i = 0; complete && !known && i < SERVICE_COUNT; i++) {
        size_t n = strlen(service_path(i));
        if (path[0] != '/' || strncmp(path + 1, service_path(i), n)) continue;
        const char *rest = path + 1 + n;
        known = true;
        if (!strcmp(rest, "/control") && !strcmp(method, "POST")) control(fd, i, head, body);
        else if (!strcmp(rest, "/event") && !strcmp(method, "SUBSCRIBE")) subscribe(fd, i, head, peer);
        else if (!strcmp(rest, "/event") && !strcmp(method, "UNSUBSCRIBE")) unsubscribe(fd, head);
        else known = false;
    }
    if (complete && !known) send_reply(fd, "404 Not Found", "", "", 0);
    free(body);
}

static void http_thread(void *arg)
{
    (void)arg;
    for (;;) {
        struct sockaddr_in peer;
        socklen_t length = sizeof(peer);
        pthread_mutex_lock(&accepting);
        int fd = accept(listener, (struct sockaddr *)&peer, &length);
        pthread_mutex_unlock(&accepting);
        if (fd < 0) {
            sys_sleep(200);
            continue;
        }
        net_timeouts(fd, 3000, 3000);
        serve(fd, &peer);
        shutdown(fd, SHUT_WR);
        close(fd);
    }
}

// ---- SSDP

static int ssdp_open(const char *ip)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0), on = 1;
    uint8_t ttl = 2;
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(1900), .sin_addr.s_addr = htonl(INADDR_ANY)};
    struct ip_mreq group;
    if (fd < 0) return -1;
    inet_pton(AF_INET, "239.255.255.250", &group.imr_multiaddr);
    inet_pton(AF_INET, ip, &group.imr_interface);
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &group.imr_interface, sizeof(group.imr_interface));
    net_timeouts(fd, 1000, 1000);
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) || setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &group, sizeof(group))) {
        close(fd);
        return -1;
    }
    return fd;
}

static void announce(int fd, const dlna_self_t *self, bool alive)
{
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(1900)};
    char text[640];
    inet_pton(AF_INET, "239.255.255.250", &to.sin_addr);
    for (int i = 0; i < SSDP_TARGETS; i++) {
        int n = ssdp_notify(self, i, alive, text, sizeof(text));
        sendto(fd, text, (size_t)n, 0, (struct sockaddr *)&to, sizeof(to));
        sys_sleep(20);
    }
}

static void ssdp_thread(void *arg)
{
    dlna_self_t self, bound = {0};
    int fd = -1;
    uint32_t announced = 0, rounds = 0;
    char text[1024], value[128];
    (void)arg;
    for (;;) {
        if (!describe(&self)) {
            if (fd >= 0) close(fd);
            fd = -1;
            sys_sleep(1000);
            continue;
        }
        if (fd < 0 || memcmp(&self, &bound, sizeof(self))) {
            char ip[16];
            if (fd >= 0) close(fd);
            snprintf(ip, sizeof(ip), "%.*s", (int)strcspn(self.address, ":"), self.address);
            fd = ssdp_open(ip);
            if (fd < 0) {
                sys_sleep(2000);
                continue;
            }
            bound = self;
            announce(fd, &self, false);         // forget what was known under this name before
            rounds = 0;
        }
        // Three times at the start, as single datagrams get lost.
        if (rounds < 3 || sys_ms() - announced > ANNOUNCE_MS) {
            announce(fd, &self, true);
            announced = sys_ms();
            if (rounds < 3) rounds++;
        }
        struct sockaddr_in from;
        socklen_t length = sizeof(from);
        ssize_t n = recvfrom(fd, text, sizeof(text) - 1, 0, (struct sockaddr *)&from, &length);
        if (n <= 0) continue;
        text[n] = '\0';
        if (strncmp(text, "M-SEARCH ", 9) || !header_value(text, "MAN", value, sizeof(value)) || !strstr(value, "ssdp:discover") ||
            !header_value(text, "ST", value, sizeof(value))) continue;
        sys_sleep(sys_random() % 80);
        for (int i = 0; i < SSDP_TARGETS; i++) {
            if (!ssdp_wants(&self, value, i)) continue;
            int size = ssdp_response(&self, i, text, sizeof(text));
            sendto(fd, text, (size_t)size, 0, (struct sockaddr *)&from, length);
        }
    }
}

static void start_thread(void *arg)
{
    (void)arg;
    while ((listener = net_listen(DLNA_PORT)) < 0) sys_sleep(2000);
    for (int i = 0; i < WORKERS; i++) sys_thread("dlna", 10240, 5, http_thread, NULL);
    sys_thread("dlna_event", 6144, 4, event_thread, NULL);
    ssdp_thread(NULL);
}

void dlna_start(bool (*self)(dlna_self_t *out))
{
    describe = self;
    uri = sys_alloc(URI_MAX);
    didl = sys_alloc(DIDL_MAX);
    if (!uri || !didl) return;
    uri[0] = didl[0] = '\0';
    sys_thread("dlna_ssdp", 8192, 4, start_thread, NULL);
}
