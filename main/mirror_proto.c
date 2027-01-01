#include "mirror_proto.h"

#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put(uint8_t *p, uint64_t v, int bytes)
{
    while (bytes--) {
        p[bytes] = (uint8_t)v;
        v >>= 8;
    }
}

static uint64_t get(const uint8_t *p, int bytes)
{
    uint64_t v = 0;
    while (bytes--) v = v << 8 | *p++;
    return v;
}

void packet_pack(const packet_t *p, uint8_t out[PKT_HEADER])
{
    memcpy(out, "MCST", 4);
    put(out + 4, (uint64_t)p->type << 24, 4);   // flags and padding are zero
    put(out + 8, p->length, 4);
    put(out + 12, p->pts, 8);
}

bool packet_unpack(const uint8_t in[PKT_HEADER], packet_t *p)
{
    if (memcmp(in, "MCST", 4)) return false;
    p->type = in[4];
    p->length = (uint32_t)get(in + 8, 4);
    p->pts = get(in + 12, 8);
    return p->length <= PKT_LIMIT;
}

static int number(const cJSON *object, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    return cJSON_IsNumber(item) ? item->valueint : 0;
}

bool hello_parse(const char *json, size_t length, hello_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_ParseWithLength(json, length);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }
    out->version = number(root, "ver");
    out->width = number(root, "width");
    out->height = number(root, "height");
    out->fps = number(root, "fps");
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "clientName");
    if (cJSON_IsString(name)) snprintf(out->name, sizeof(out->name), "%s", name->valuestring);
    const cJSON *codec = cJSON_GetObjectItemCaseSensitive(root, "codec");
    const char *c = cJSON_IsString(codec) ? codec->valuestring : "h264";
    out->codec = !strcmp(c, "h264") ? CODEC_H264 : !strcmp(c, "mjpeg") ? CODEC_MJPEG : CODEC_OTHER;
    cJSON_Delete(root);
    return true;
}

static size_t print(cJSON *root, char *out, size_t size)
{
    bool ok = root && cJSON_PrintPreallocated(root, out, (int)size, false);
    cJSON_Delete(root);
    return ok ? strlen(out) : 0;
}

// A phone scales its picture so that the shorter side fits the smaller of maxW
// and maxH, whichever way it is held. The longer side is not limited.
static void limits(cJSON *root, const mirror_self_t *self)
{
    cJSON_AddNumberToObject(root, "maxW", self->short_edge);
    cJSON_AddNumberToObject(root, "maxH", self->short_edge);
    cJSON_AddNumberToObject(root, "maxFps", self->fps);
}

size_t hello_ack_json(const mirror_self_t *self, const char *refusal, char *out, size_t size)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "ver", 1);
    cJSON_AddBoolToObject(root, "accepted", !refusal);
    if (refusal) cJSON_AddStringToObject(root, "reason", refusal);
    limits(root, self);
    cJSON_AddNumberToObject(root, "syncDelayMs", 0);
    return print(root, out, size);
}

size_t discovery_json(const mirror_self_t *self, char *out, size_t size)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "ver", 1);
    cJSON_AddStringToObject(root, "id", self->id);
    cJSON_AddStringToObject(root, "name", self->name);
    cJSON_AddStringToObject(root, "ip", self->ip);
    cJSON_AddNumberToObject(root, "port", self->port);
    limits(root, self);
    cJSON_AddStringToObject(root, "codecs", "h264");
    cJSON_AddStringToObject(root, "audio", "bt");
    return print(root, out, size);
}
