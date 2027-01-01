#include "dlna_core.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// ---- XML, as much as UPnP messages need

static bool name_char(char c) { return isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == ':'; }

// Finds the next start tag with this local name. Returns the position after
// the name.
static const char *find_element(const char *xml, const char *name)
{
    size_t length = strlen(name);
    for (const char *p = xml; (p = strchr(p, '<')); ) {
        p++;
        const char *start = p;
        while (name_char(*p)) p++;
        const char *local = start;
        for (const char *q = start; q < p; q++) {
            if (*q == ':') local = q + 1;
        }
        if ((size_t)(p - local) == length && !memcmp(local, name, length)) return p;
    }
    return NULL;
}

static size_t put_utf8(uint32_t c, char out[4])
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        out[0] = (char)(0xC0 | c >> 6);
        out[1] = (char)(0x80 | (c & 0x3F));
        return 2;
    }
    if (c < 0x10000) {
        out[0] = (char)(0xE0 | c >> 12);
        out[1] = (char)(0x80 | (c >> 6 & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (c >> 18 & 7));
    out[1] = (char)(0x80 | (c >> 12 & 0x3F));
    out[2] = (char)(0x80 | (c >> 6 & 0x3F));
    out[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

static void unescape(const char *in, size_t length, char *out, size_t size)
{
    static const struct { const char *entity; char c; } known[] = {
        {"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''},
    };
    const char *end = in + length;
    size_t n = 0;
    while (in < end) {
        char c[4] = {*in};
        size_t count = 1, used = 1;
        if (*in == '&') {
            for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
                size_t l = strlen(known[i].entity);
                if ((size_t)(end - in) >= l && !memcmp(in, known[i].entity, l)) {
                    c[0] = known[i].c;
                    used = l;
                }
            }
            if (end - in > 3 && in[1] == '#') {
                char *stop;
                bool hex = in[2] == 'x' || in[2] == 'X';
                unsigned long code = strtoul(in + (hex ? 3 : 2), &stop, hex ? 16 : 10);
                if (stop < end && *stop == ';' && code && code < 0x110000) {
                    count = put_utf8((uint32_t)code, c);
                    used = (size_t)(stop + 1 - in);
                }
            }
        }
        if (n + count >= size) break;
        memcpy(out + n, c, count);
        n += count;
        in += used;
    }
    // Do not end in the middle of a character.
    if (in < end) {
        while (n && ((unsigned char)out[n - 1] & 0xC0) == 0x80) n--;
        if (n && (unsigned char)out[n - 1] >= 0xC0) n--;
    }
    out[n] = '\0';
}

bool xml_text(const char *xml, const char *name, char *out, size_t size)
{
    out[0] = '\0';
    const char *p = find_element(xml, name);
    if (!p || !(p = strchr(p, '>'))) return false;
    if (p[-1] == '/') return true;
    p++;
    if (!strncmp(p, "<![CDATA[", 9)) {
        p += 9;
        const char *end = strstr(p, "]]>");
        if (!end) return false;
        size_t length = (size_t)(end - p) < size ? (size_t)(end - p) : size - 1;
        memcpy(out, p, length);
        out[length] = '\0';
        return true;
    }
    const char *end = strchr(p, '<');
    if (!end) return false;
    unescape(p, (size_t)(end - p), out, size);
    return true;
}

bool xml_attribute(const char *xml, const char *name, const char *attribute, char *out, size_t size)
{
    out[0] = '\0';
    const char *p = find_element(xml, name), *end = p ? strchr(p, '>') : NULL;
    size_t length = strlen(attribute);
    while (p && end && p < end) {
        while (p < end && !name_char(*p)) p++;
        const char *start = p;
        while (p < end && name_char(*p)) p++;
        bool match = (size_t)(p - start) == length && !memcmp(start, attribute, length);
        while (p < end && *p != '"' && *p != '\'') p++;
        if (p >= end) return false;
        char quote = *p++;
        const char *value = p;
        p = strchr(p, quote);
        if (!p) return false;
        if (match) {
            unescape(value, (size_t)(p - value), out, size);
            return true;
        }
        p++;
        if (p > end) end = strchr(p, '>');      // a '>' inside the value
    }
    return false;
}

void xml_escape(const char *in, char *out, size_t size)
{
    size_t n = 0;
    while (*in) {
        const char *entity = *in == '<' ? "&lt;" : *in == '>' ? "&gt;" : *in == '&' ? "&amp;" : *in == '"' ? "&quot;" : NULL;
        size_t used = 1;
        if (!entity) while (((unsigned char)in[used] & 0xC0) == 0x80) used++;
        size_t count = entity ? strlen(entity) : used;
        if (n + count >= size) break;
        memcpy(out + n, entity ? entity : in, count);
        n += count;
        in += used;
    }
    out[n] = '\0';
}

// ---- times and tracks

bool time_parse(const char *text, uint32_t *ms)
{
    unsigned h, m;
    float s;
    if (sscanf(text, "%u:%u:%f", &h, &m, &s) != 3 || h > 1000 || m > 59 || s < 0 || s >= 60) return false;
    *ms = (h * 3600 + m * 60) * 1000 + (uint32_t)(s * 1000 + 0.5f);
    return true;
}

void time_format(uint32_t ms, char out[16])
{
    unsigned s = ms / 1000;
    snprintf(out, 16, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
}

static media_kind_t kind_of(const char *upnp_class, const char *mime, const char *url)
{
    if (!strncasecmp(mime, "audio/", 6)) return KIND_AUDIO;
    if (!strncasecmp(mime, "image/", 6)) return KIND_IMAGE;
    if (!strncasecmp(mime, "video/", 6)) return KIND_VIDEO;
    if (!strcasecmp(mime, "application/ogg") || !strcasecmp(mime, "application/flac")) return KIND_AUDIO;
    if (strstr(upnp_class, "audioItem")) return KIND_AUDIO;
    if (strstr(upnp_class, "imageItem")) return KIND_IMAGE;
    if (strstr(upnp_class, "videoItem")) return KIND_VIDEO;

    size_t length = strcspn(url, "?#");
    const char *dot = NULL;
    for (size_t i = 0; i < length; i++) {
        if (url[i] == '.') dot = url + i + 1;
        if (url[i] == '/') dot = NULL;
    }
    if (!dot) return KIND_UNKNOWN;
    static const struct { const char *ending; media_kind_t kind; } endings[] = {
        {"mp3", KIND_AUDIO}, {"m4a", KIND_AUDIO}, {"aac", KIND_AUDIO}, {"flac", KIND_AUDIO}, {"wav", KIND_AUDIO},
        {"jpg", KIND_IMAGE}, {"jpeg", KIND_IMAGE}, {"png", KIND_IMAGE},
        {"mp4", KIND_VIDEO}, {"mkv", KIND_VIDEO}, {"m3u8", KIND_VIDEO}, {"flv", KIND_VIDEO}, {"ts", KIND_VIDEO},
    };
    size_t n = (size_t)(url + length - dot);
    for (size_t i = 0; i < sizeof(endings) / sizeof(endings[0]); i++) {
        if (n == strlen(endings[i].ending) && !strncasecmp(dot, endings[i].ending, n)) return endings[i].kind;
    }
    return KIND_UNKNOWN;
}

void media_describe(const char *didl, const char *url, media_meta_t *out)
{
    char upnp_class[64], info[160], duration[24];
    memset(out, 0, sizeof(*out));
    xml_text(didl, "title", out->title, sizeof(out->title));
    if (!xml_text(didl, "artist", out->artist, sizeof(out->artist)) || !out->artist[0]) {
        xml_text(didl, "creator", out->artist, sizeof(out->artist));
    }
    xml_text(didl, "albumArtURI", out->art, sizeof(out->art));
    xml_text(didl, "class", upnp_class, sizeof(upnp_class));
    // "http-get:*:audio/mpeg:DLNA.ORG_PN=MP3"
    if (xml_attribute(didl, "res", "protocolInfo", info, sizeof(info))) {
        char *mime = strchr(info, ':');
        mime = mime ? strchr(mime + 1, ':') : NULL;
        if (mime) snprintf(out->mime, sizeof(out->mime), "%.*s", (int)strcspn(mime + 1, ":;"), mime + 1);
    }
    if (xml_attribute(didl, "res", "duration", duration, sizeof(duration))) time_parse(duration, &out->duration_ms);
    out->kind = kind_of(upnp_class, out->mime, url);
    if (!out->title[0]) {
        // The file name, when it is all there is.
        size_t length = strcspn(url, "?#"), start = 0;
        for (size_t i = 0; i < length; i++) {
            if (url[i] == '/') start = i + 1;
        }
        size_t n = 0;
        for (size_t i = start; i < length && n + 1 < sizeof(out->title); i++) {
            unsigned code;
            if (url[i] == '%' && i + 2 < length && sscanf(url + i + 1, "%2x", &code) == 1 && code >= 32) {
                out->title[n++] = (char)code;
                i += 2;
            } else {
                out->title[n++] = url[i];
            }
        }
        out->title[n] = '\0';
    }
}

// ---- discovery

bool header_value(const char *headers, const char *name, char *out, size_t size)
{
    size_t length = strlen(name);
    out[0] = '\0';
    for (const char *line = strstr(headers, "\r\n"); line; line = strstr(line, "\r\n")) {
        line += 2;
        if (strncasecmp(line, name, length) || line[length] != ':') continue;
        const char *value = line + length + 1;
        while (*value == ' ' || *value == '\t') value++;
        size_t n = strcspn(value, "\r\n");
        while (n && (value[n - 1] == ' ' || value[n - 1] == '\t')) n--;
        snprintf(out, size, "%.*s", (int)n, value);
        return true;
    }
    return false;
}

static const char *const targets[SSDP_TARGETS] = {
    "upnp:rootdevice",
    NULL,       // the device itself, "uuid:..."
    "urn:schemas-upnp-org:device:MediaRenderer:1",
    "urn:schemas-upnp-org:service:AVTransport:1",
    "urn:schemas-upnp-org:service:RenderingControl:1",
    "urn:schemas-upnp-org:service:ConnectionManager:1",
};

void ssdp_target(const dlna_self_t *self, int n, const char **type, char usn[128])
{
    *type = targets[n];
    if (targets[n]) {
        snprintf(usn, 128, "uuid:%s::%s", self->uuid, targets[n]);
    } else {
        snprintf(usn, 128, "uuid:%s", self->uuid);
        *type = usn;
    }
}

bool ssdp_wants(const dlna_self_t *self, const char *st, int n)
{
    const char *type;
    char usn[128];
    ssdp_target(self, n, &type, usn);
    return !strcmp(st, "ssdp:all") || !strcmp(st, type);
}

int ssdp_response(const dlna_self_t *self, int n, char *out, size_t size)
{
    const char *type;
    char usn[128];
    ssdp_target(self, n, &type, usn);
    return snprintf(out, size,
                    "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\n"
                    "LOCATION: http://%s/description.xml\r\nSERVER: " DLNA_SERVER "\r\nST: %s\r\nUSN: %s\r\n"
                    "CONTENT-LENGTH: 0\r\n\r\n", self->address, type, usn);
}

int ssdp_notify(const dlna_self_t *self, int n, bool alive, char *out, size_t size)
{
    const char *type;
    char usn[128];
    ssdp_target(self, n, &type, usn);
    if (!alive) {
        return snprintf(out, size, "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nNT: %s\r\n"
                        "NTS: ssdp:byebye\r\nUSN: %s\r\n\r\n", type, usn);
    }
    return snprintf(out, size, "NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nCACHE-CONTROL: max-age=1800\r\n"
                    "LOCATION: http://%s/description.xml\r\nNT: %s\r\nNTS: ssdp:alive\r\n"
                    "SERVER: " DLNA_SERVER "\r\nUSN: %s\r\n\r\n", self->address, type, usn);
}

// ---- service descriptions

const char dlna_formats[] =
    "http-get:*:audio/mpeg:*,http-get:*:audio/mp3:*,http-get:*:audio/aac:*,http-get:*:audio/aacp:*,"
    "http-get:*:audio/mp4:*,http-get:*:audio/x-m4a:*,http-get:*:audio/flac:*,http-get:*:audio/x-flac:*,"
    "http-get:*:audio/wav:*,http-get:*:audio/x-wav:*,http-get:*:image/jpeg:*,http-get:*:image/jpg:*";

// Arguments are "+in" or "-out", each followed by the state variable it uses.
typedef struct { const char *name, *arguments; } action_t;
// Values are separated by "|", a range is "min..max". "!" marks the one that
// sends events.
typedef struct { const char *name, *type, *values; } variable_t;

#define INSTANCE "+InstanceID=A_ARG_TYPE_InstanceID "

static const action_t transport_actions[] = {
    {"SetAVTransportURI", INSTANCE "+CurrentURI=AVTransportURI +CurrentURIMetaData=AVTransportURIMetaData"},
    {"GetMediaInfo", INSTANCE "-NrTracks=NumberOfTracks -MediaDuration=CurrentMediaDuration -CurrentURI=AVTransportURI "
     "-CurrentURIMetaData=AVTransportURIMetaData -NextURI=NextAVTransportURI -NextURIMetaData=NextAVTransportURIMetaData "
     "-PlayMedium=PlaybackStorageMedium -RecordMedium=RecordStorageMedium -WriteStatus=RecordMediumWriteStatus"},
    {"GetTransportInfo", INSTANCE "-CurrentTransportState=TransportState -CurrentTransportStatus=TransportStatus "
     "-CurrentSpeed=TransportPlaySpeed"},
    {"GetPositionInfo", INSTANCE "-Track=CurrentTrack -TrackDuration=CurrentTrackDuration "
     "-TrackMetaData=CurrentTrackMetaData -TrackURI=CurrentTrackURI -RelTime=RelativeTimePosition "
     "-AbsTime=AbsoluteTimePosition -RelCount=RelativeCounterPosition -AbsCount=AbsoluteCounterPosition"},
    {"GetDeviceCapabilities", INSTANCE "-PlayMedia=PossiblePlaybackStorageMedia -RecMedia=PossibleRecordStorageMedia "
     "-RecQualityModes=PossibleRecordQualityModes"},
    {"GetTransportSettings", INSTANCE "-PlayMode=CurrentPlayMode -RecQualityMode=CurrentRecordQualityMode"},
    {"GetCurrentTransportActions", INSTANCE "-Actions=CurrentTransportActions"},
    {"Stop", INSTANCE},
    {"Play", INSTANCE "+Speed=TransportPlaySpeed"},
    {"Pause", INSTANCE},
    {"Seek", INSTANCE "+Unit=A_ARG_TYPE_SeekMode +Target=A_ARG_TYPE_SeekTarget"},
    {"Next", INSTANCE},
    {"Previous", INSTANCE},
    {0},
};
static const variable_t transport_variables[] = {
    {"TransportState", "string", "STOPPED|PLAYING|TRANSITIONING|PAUSED_PLAYBACK|NO_MEDIA_PRESENT"},
    {"TransportStatus", "string", "OK|ERROR_OCCURRED"},
    {"PlaybackStorageMedium", "string", "NETWORK|NONE"},
    {"RecordStorageMedium", "string", "NOT_IMPLEMENTED"},
    {"PossiblePlaybackStorageMedia", "string", NULL},
    {"PossibleRecordStorageMedia", "string", NULL},
    {"CurrentPlayMode", "string", "NORMAL"},
    {"TransportPlaySpeed", "string", "1"},
    {"RecordMediumWriteStatus", "string", "NOT_IMPLEMENTED"},
    {"CurrentRecordQualityMode", "string", "NOT_IMPLEMENTED"},
    {"PossibleRecordQualityModes", "string", NULL},
    {"NumberOfTracks", "ui4", "0..1"},
    {"CurrentTrack", "ui4", "0..1"},
    {"CurrentTrackDuration", "string", NULL},
    {"CurrentMediaDuration", "string", NULL},
    {"CurrentTrackMetaData", "string", NULL},
    {"CurrentTrackURI", "string", NULL},
    {"AVTransportURI", "string", NULL},
    {"AVTransportURIMetaData", "string", NULL},
    {"NextAVTransportURI", "string", NULL},
    {"NextAVTransportURIMetaData", "string", NULL},
    {"RelativeTimePosition", "string", NULL},
    {"AbsoluteTimePosition", "string", NULL},
    {"RelativeCounterPosition", "i4", NULL},
    {"AbsoluteCounterPosition", "i4", NULL},
    {"CurrentTransportActions", "string", NULL},
    {"!LastChange", "string", NULL},
    {"A_ARG_TYPE_SeekMode", "string", "REL_TIME|ABS_TIME|TRACK_NR"},
    {"A_ARG_TYPE_SeekTarget", "string", NULL},
    {"A_ARG_TYPE_InstanceID", "ui4", NULL},
    {0},
};
static const action_t rendering_actions[] = {
    {"ListPresets", INSTANCE "-CurrentPresetNameList=PresetNameList"},
    {"SelectPreset", INSTANCE "+PresetName=A_ARG_TYPE_PresetName"},
    {"GetMute", INSTANCE "+Channel=A_ARG_TYPE_Channel -CurrentMute=Mute"},
    {"SetMute", INSTANCE "+Channel=A_ARG_TYPE_Channel +DesiredMute=Mute"},
    {"GetVolume", INSTANCE "+Channel=A_ARG_TYPE_Channel -CurrentVolume=Volume"},
    {"SetVolume", INSTANCE "+Channel=A_ARG_TYPE_Channel +DesiredVolume=Volume"},
    {0},
};
static const variable_t rendering_variables[] = {
    {"PresetNameList", "string", NULL},
    {"!LastChange", "string", NULL},
    {"Mute", "boolean", NULL},
    {"Volume", "ui2", "0..100"},
    {"A_ARG_TYPE_Channel", "string", "Master"},
    {"A_ARG_TYPE_InstanceID", "ui4", NULL},
    {"A_ARG_TYPE_PresetName", "string", "FactoryDefaults"},
    {0},
};
static const action_t connection_actions[] = {
    {"GetProtocolInfo", "-Source=SourceProtocolInfo -Sink=SinkProtocolInfo"},
    {"GetCurrentConnectionIDs", "-ConnectionIDs=CurrentConnectionIDs"},
    {"GetCurrentConnectionInfo", "+ConnectionID=A_ARG_TYPE_ConnectionID -RcsID=A_ARG_TYPE_RcsID "
     "-AVTransportID=A_ARG_TYPE_AVTransportID -ProtocolInfo=A_ARG_TYPE_ProtocolInfo "
     "-PeerConnectionManager=A_ARG_TYPE_ConnectionManager -PeerConnectionID=A_ARG_TYPE_ConnectionID "
     "-Direction=A_ARG_TYPE_Direction -Status=A_ARG_TYPE_ConnectionStatus"},
    {0},
};
static const variable_t connection_variables[] = {
    {"!SourceProtocolInfo", "string", NULL},
    {"!SinkProtocolInfo", "string", NULL},
    {"!CurrentConnectionIDs", "string", NULL},
    {"A_ARG_TYPE_ConnectionStatus", "string", "OK|ContentFormatMismatch|InsufficientBandwidth|UnreliableChannel|Unknown"},
    {"A_ARG_TYPE_ConnectionManager", "string", NULL},
    {"A_ARG_TYPE_Direction", "string", "Input|Output"},
    {"A_ARG_TYPE_ProtocolInfo", "string", NULL},
    {"A_ARG_TYPE_ConnectionID", "i4", NULL},
    {"A_ARG_TYPE_AVTransportID", "i4", NULL},
    {"A_ARG_TYPE_RcsID", "i4", NULL},
    {0},
};

static const struct {
    const char *path;
    const action_t *actions;
    const variable_t *variables;
} services[SERVICE_COUNT] = {
    [SERVICE_TRANSPORT] = {"AVTransport", transport_actions, transport_variables},
    [SERVICE_RENDERING] = {"RenderingControl", rendering_actions, rendering_variables},
    [SERVICE_CONNECTION] = {"ConnectionManager", connection_actions, connection_variables},
};

const char *service_type(service_t service) { return targets[3 + service]; }
const char *service_path(service_t service) { return services[service].path; }

bool service_has_action(service_t service, const char *action)
{
    for (const action_t *a = services[service].actions; a->name; a++) {
        if (!strcmp(a->name, action)) return true;
    }
    return false;
}

typedef struct { char *out; size_t size; int length; } writer_t;

static void add(writer_t *w, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    size_t left = (size_t)w->length < w->size ? w->size - (size_t)w->length : 0;
    w->length += vsnprintf(left ? w->out + w->length : NULL, left, format, args);
    va_end(args);
}

int description_xml(const dlna_self_t *self, char *out, size_t size)
{
    char name[160];
    writer_t w = {out, size, 0};
    xml_escape(self->name, name, sizeof(name));
    add(&w, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<root xmlns=\"urn:schemas-upnp-org:device-1-0\" xmlns:dlna=\"urn:schemas-dlna-org:device-1-0\">"
        "<specVersion><major>1</major><minor>0</minor></specVersion><device>"
        "<deviceType>%s</deviceType><friendlyName>%s</friendlyName>"
        "<manufacturer>SmartArduino</manufacturer><manufacturerURL>https://pxa.doit.am</manufacturerURL>"
        "<modelDescription>ESP32-P4 cast receiver</modelDescription><modelName>P4 Cast</modelName>"
        "<modelNumber>1</modelNumber><modelURL>https://github.com/SmartArduino/esp32-p4-cast</modelURL>"
        "<UDN>uuid:%s</UDN><dlna:X_DLNADOC>DMR-1.50</dlna:X_DLNADOC><serviceList>", targets[2], name, self->uuid);
    for (int i = 0; i < SERVICE_COUNT; i++) {
        const char *path = services[i].path;
        add(&w, "<service><serviceType>%s</serviceType><serviceId>urn:upnp-org:serviceId:%s</serviceId>"
            "<SCPDURL>/%s/scpd.xml</SCPDURL><controlURL>/%s/control</controlURL><eventSubURL>/%s/event</eventSubURL></service>",
            targets[3 + i], path, path, path, path);
    }
    add(&w, "</serviceList></device></root>\n");
    return (size_t)w.length < size ? w.length : -1;
}

int service_xml(service_t service, char *out, size_t size)
{
    writer_t w = {out, size, 0};
    add(&w, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\">"
        "<specVersion><major>1</major><minor>0</minor></specVersion><actionList>");
    for (const action_t *a = services[service].actions; a->name; a++) {
        add(&w, "<action><name>%s</name><argumentList>", a->name);
        for (const char *p = a->arguments; *p; ) {
            int name = (int)strcspn(p + 1, "="), variable = (int)strcspn(p + name + 2, " ");
            add(&w, "<argument><name>%.*s</name><direction>%s</direction><relatedStateVariable>%.*s</relatedStateVariable></argument>",
                name, p + 1, *p == '+' ? "in" : "out", variable, p + name + 2);
            p += name + 2 + variable;
            while (*p == ' ') p++;
        }
        add(&w, "</argumentList></action>");
    }
    add(&w, "</actionList><serviceStateTable>");
    for (const variable_t *v = services[service].variables; v->name; v++) {
        bool events = v->name[0] == '!';
        add(&w, "<stateVariable sendEvents=\"%s\"><name>%s</name><dataType>%s</dataType>", events ? "yes" : "no",
            v->name + events, v->type);
        const char *dots = v->values ? strstr(v->values, "..") : NULL;
        if (dots) {
            add(&w, "<allowedValueRange><minimum>%.*s</minimum><maximum>%s</maximum><step>1</step></allowedValueRange>",
                (int)(dots - v->values), v->values, dots + 2);
        } else if (v->values) {
            add(&w, "<allowedValueList>");
            for (const char *p = v->values; *p; ) {
                int n = (int)strcspn(p, "|");
                add(&w, "<allowedValue>%.*s</allowedValue>", n, p);
                p += n;
                if (*p) p++;
            }
            add(&w, "</allowedValueList>");
        }
        add(&w, "</stateVariable>");
    }
    add(&w, "</serviceStateTable></scpd>\n");
    return (size_t)w.length < size ? w.length : -1;
}
