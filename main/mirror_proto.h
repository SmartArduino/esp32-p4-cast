// Wire format of the "LAN mirror" protocol, version 1: 20-byte headers, JSON
// handshake, H.264 access units. It was published with PureCast
// (docs/lan-mirror-protocol.md in github.com/bjzhou/PureCast). This is a new
// implementation of that description, no PureCast code is used.
//
// Two additions of this project, only used by senders that ask for them:
// codec "mjpeg", where every PKT_KEY is a whole JPEG picture, and PKT_SHOWN,
// which tells such a sender that its picture is on the screen.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    MIRROR_TCP_PORT = 7237,
    MIRROR_UDP_PORT = 7238,
    PKT_HEADER = 20,
    PKT_LIMIT = 4 * 1024 * 1024,
};
#define MIRROR_DISCOVER "MYCAST_DISCOVER_V1"

typedef enum {
    PKT_HELLO = 1,
    PKT_HELLO_ACK,
    PKT_CONFIG,         // SPS and PPS
    PKT_KEY,            // key frame
    PKT_FRAME,
    PKT_REQUEST_KEY,
    PKT_PING,
    PKT_PONG,
    PKT_STOP,
    PKT_SHOWN = 0x40,
} packet_type_t;

typedef struct {
    uint8_t type;
    uint32_t length;    // of the payload that follows
    uint64_t pts;       // microseconds for pictures, echoed for ping
} packet_t;

void packet_pack(const packet_t *p, uint8_t out[PKT_HEADER]);
// False when this is not a header of the protocol: the connection is lost.
bool packet_unpack(const uint8_t in[PKT_HEADER], packet_t *p);

typedef enum { CODEC_H264, CODEC_MJPEG, CODEC_OTHER } codec_t;

typedef struct {
    int version;
    char name[64];
    codec_t codec;
    int width, height, fps;
} hello_t;

bool hello_parse(const char *json, size_t length, hello_t *out);

typedef struct {
    char id[17];
    char name[64];
    char ip[16];
    int port;
    int short_edge;     // limit for the shorter side of the picture
    int fps;
} mirror_self_t;

// Both return the length of the JSON text, 0 when it does not fit.
size_t hello_ack_json(const mirror_self_t *self, const char *refusal, char *out, size_t size);
size_t discovery_json(const mirror_self_t *self, char *out, size_t size);
