// The parts of a DLNA media renderer that need no network: XML, times, track
// descriptions, discovery messages and the service descriptions.
#pragma once
#include "media.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DLNA_SERVER "ESP-IDF/5.5 UPnP/1.0 P4Cast/1.0"

// Text of the first element with this local name, namespace prefix ignored.
// Entities are decoded. False when there is no such element.
bool xml_text(const char *xml, const char *name, char *out, size_t size);
// Attribute of the first element with this local name.
bool xml_attribute(const char *xml, const char *name, const char *attribute, char *out, size_t size);
// Escapes for use in element text and attributes. Cuts at whole characters.
void xml_escape(const char *in, char *out, size_t size);

// "0:03:25.500"
bool time_parse(const char *text, uint32_t *ms);
void time_format(uint32_t ms, char out[16]);

// Reads the DIDL-Lite description that comes with a track. Works with an
// empty or broken one too: then the address decides.
void media_describe(const char *didl, const char *url, media_meta_t *out);

// Value of a header, without spaces around it. headers ends with an empty line.
bool header_value(const char *headers, const char *name, char *out, size_t size);

typedef struct {
    char uuid[37];
    char name[64];
    char address[22];           // address and DLNA_PORT
} dlna_self_t;

enum { DLNA_PORT = 49152, SSDP_TARGETS = 6 };
// The n-th thing this device announces, and its unique service name.
void ssdp_target(const dlna_self_t *self, int n, const char **type, char usn[128]);
// True when a search for st wants the n-th target.
bool ssdp_wants(const dlna_self_t *self, const char *st, int n);
int ssdp_response(const dlna_self_t *self, int n, char *out, size_t size);
int ssdp_notify(const dlna_self_t *self, int n, bool alive, char *out, size_t size);

typedef enum { SERVICE_TRANSPORT, SERVICE_RENDERING, SERVICE_CONNECTION, SERVICE_COUNT } service_t;
const char *service_type(service_t service);
const char *service_path(service_t service);        // "AVTransport", part of its addresses

int description_xml(const dlna_self_t *self, char *out, size_t size);
int service_xml(service_t service, char *out, size_t size);
bool service_has_action(service_t service, const char *action);

extern const char dlna_formats[];                   // what this renderer accepts
