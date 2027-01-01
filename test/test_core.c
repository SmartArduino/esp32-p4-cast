// Checks of the parts that need no board: wire formats, H.264 headers, picture
// placement and the DLNA texts. Run with test/run.sh core.
#include "audio_kind.h"
#include "cover.h"
#include "dlna_core.h"
#include "fit.h"
#include "h264_info.h"
#include "jpeg_info.h"
#include "mirror_proto.h"
#include "yuv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define SAME(a, b) do { checks++; if (strcmp(a, b)) { fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, a, b); exit(1); } } while (0)

static void test_mirror(void)
{
    packet_t in = {.type = PKT_FRAME, .length = 0x012345, .pts = 0x1122334455667788}, out;
    uint8_t h[PKT_HEADER];
    packet_pack(&in, h);
    static const uint8_t expected[] = {'M', 'C', 'S', 'T', 5, 0, 0, 0, 0, 1, 0x23, 0x45, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
    CHECK(!memcmp(h, expected, sizeof(expected)));
    CHECK(packet_unpack(h, &out) && out.type == in.type && out.length == in.length && out.pts == in.pts);
    h[8] = 0xFF;
    CHECK(!packet_unpack(h, &out));
    h[8] = 0;
    h[0] = 'm';
    CHECK(!packet_unpack(h, &out));

    hello_t hello;
    const char *text = "{\"ver\":1,\"clientName\":\"小米 \\\"15\\\"\",\"codec\":\"h264\",\"width\":400,\"height\":888,\"fps\":30,\"rotation\":0}";
    CHECK(hello_parse(text, strlen(text), &hello));
    SAME(hello.name, "小米 \"15\"");
    CHECK(hello.version == 1 && hello.codec == CODEC_H264 && hello.width == 400 && hello.height == 888 && hello.fps == 30);
    CHECK(hello_parse("{\"ver\":1,\"codec\":\"hevc\"}", 24, &hello) && hello.codec == CODEC_OTHER && !hello.name[0]);
    CHECK(!hello_parse("[1]", 3, &hello) && !hello_parse("{\"ver\":", 7, &hello) && !hello_parse("", 0, &hello));

    mirror_self_t self = {.id = "a1b2", .name = "P4 \"客厅\"", .ip = "10.0.0.9", .port = 7237, .short_edge = 400, .fps = 30};
    char json[400];
    CHECK(hello_ack_json(&self, NULL, json, sizeof(json)));
    SAME(json, "{\"ver\":1,\"accepted\":true,\"maxW\":400,\"maxH\":400,\"maxFps\":30,\"syncDelayMs\":0}");
    CHECK(hello_ack_json(&self, "codec", json, sizeof(json)) && strstr(json, "\"accepted\":false,\"reason\":\"codec\""));
    CHECK(discovery_json(&self, json, sizeof(json)));
    CHECK(strstr(json, "\"name\":\"P4 \\\"客厅\\\"\"") && strstr(json, "\"ip\":\"10.0.0.9\",\"port\":7237"));
    CHECK(!discovery_json(&self, json, 40));
}

static uint8_t *slurp(const char *name, size_t *length)
{
    char path[256];
    snprintf(path, sizeof(path), "test/fixtures/%s", name);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    fseek(f, 0, SEEK_END);
    *length = (size_t)ftell(f);
    rewind(f);
    uint8_t *data = malloc(*length);
    CHECK(fread(data, 1, *length, f) == *length);
    fclose(f);
    return data;
}

static void test_h264(void)
{
    static const struct { const char *name; int profile; bool simple; int coded_w, coded_h, w, h; } files[] = {
        {"phone_base.h264", 66, true, 400, 864, 400, 864},
        {"phone_high.h264", 100, false, 400, 880, 400, 866},
        {"wide_main.h264", 77, false, 720, 400, 712, 400},
    };
    for (int i = 0; i < 3; i++) {
        size_t length, pos = 0, n;
        const uint8_t *nal;
        h264_info_t info;
        uint8_t *data = slurp(files[i].name, &length);
        CHECK(h264_info(data, length, &info));
        CHECK(info.profile == files[i].profile && info.simple == files[i].simple);
        CHECK(info.coded_width == files[i].coded_w && info.coded_height == files[i].coded_h);
        CHECK(info.width == files[i].w && info.height == files[i].h && !info.crop_x && !info.crop_y && !info.full_range);
        int key = 0, other = 0, type;
        while ((type = h264_next_nal(data, length, &pos, &nal, &n)) >= 0) {
            key += type == 5;
            other += type == 1;
        }
        CHECK(key == 1 && other == 14);
        // Any cut or damaged header is refused or read, never a crash.
        for (size_t cut = 0; cut < 60; cut++) {
            uint8_t *part = malloc(cut ? cut : 1);
            memcpy(part, data, cut);
            h264_info(part, cut, &info);
            free(part);
            uint8_t byte = data[cut];
            for (int b = 0; b < 8; b++) {
                data[cut] = byte ^ (uint8_t)(1 << b);
                h264_info(data, 80, &info);
            }
            data[cut] = byte;
        }
        free(data);
    }
    h264_info_t info;
    CHECK(!h264_info((const uint8_t *)"\0\0\1\x65\x88", 5, &info));
}

static void check_fit(int w, int h, int sw, int sh, bool turn, const fit_t *f)
{
    int used_w = f->turned ? f->out_h : f->out_w, used_h = f->turned ? f->out_w : f->out_h;
    CHECK(f->in_x >= 0 && f->in_y >= 0 && f->in_x + f->in_w <= w && f->in_y + f->in_h <= h);
    CHECK(f->out_x >= 0 && f->out_y >= 0 && f->out_x + f->out_w <= sw && f->out_y + f->out_h <= sh);
    CHECK(!((f->in_x | f->in_y | f->in_w | f->in_h | f->out_x | f->out_y | f->out_w | f->out_h) & 1));
    CHECK(f->in_w * f->sixteenths == used_w * 16 && f->in_h * f->sixteenths == used_h * 16);
    CHECK(!f->turned || turn);
}

static void test_fit(void)
{
    fit_t f;
    // A 20:9 phone at 400 pixels: shown 1:1, ten lines too many are cut.
    CHECK(fit_picture(400, 864, 480, 854, true, &f));
    check_fit(400, 864, 480, 854, true, &f);
    CHECK(f.sixteenths == 16 && f.out_w == 400 && f.out_h >= 852 && f.out_x == 40 && !f.turned);
    // The same phone held sideways fills the screen the long way.
    CHECK(fit_picture(864, 400, 480, 854, true, &f));
    check_fit(864, 400, 480, 854, true, &f);
    CHECK(f.turned && f.out_w == 400 && f.out_h >= 852);
    CHECK(fit_picture(864, 400, 480, 854, false, &f) && !f.turned && f.out_w <= 480);
    // A full HD screen from a PC script, and the browser's own size.
    CHECK(fit_picture(1920, 1080, 480, 854, true, &f));
    check_fit(1920, 1080, 480, 854, true, &f);
    CHECK(f.sixteenths == 7 && f.out_w > 460);
    CHECK(fit_picture(848, 480, 480, 854, true, &f) && f.sixteenths == 16 && f.out_w == 480 && f.out_h == 848);
    for (int w = 16; w < 2000; w += 37) {
        for (int h = 16; h < 2000; h += 41) {
            if (!fit_picture(w, h, 480, 854, w & 1, &f)) continue;
            check_fit(w, h, 480, 854, w & 1, &f);
        }
    }
    CHECK(!fit_picture(8, 400, 480, 854, true, &f));
}

static void test_yuv(void)
{
    enum { W = 52, H = 6, STRIDE = 64 };
    static uint8_t y[STRIDE * H] __attribute__((aligned(4))), u[STRIDE / 2 * H / 2] __attribute__((aligned(4))),
        v[STRIDE / 2 * H / 2] __attribute__((aligned(4))), out[W * H * 3 / 2 + 1] __attribute__((aligned(4)));
    for (size_t i = 0; i < sizeof(y); i++) y[i] = (uint8_t)(i * 7 + 3);
    for (size_t i = 0; i < sizeof(u); i++) u[i] = (uint8_t)(i * 11 + 5), v[i] = (uint8_t)(i * 13 + 9);
    for (int shift = 0; shift < 2; shift++) {       // the quick way and the plain one
        memset(out, 0xA5, sizeof(out));
        yuv_pack(y + shift, STRIDE, u, v, STRIDE / 2, W, H, out);
        CHECK(out[W * H * 3 / 2] == 0xA5);
        for (int line = 0; line < H; line++) {
            for (int x = 0; x < W; x += 2) {
                const uint8_t *p = out + (line * W + x) * 3 / 2;
                CHECK(p[0] == (line & 1 ? v : u)[line / 2 * (STRIDE / 2) + x / 2]);
                CHECK(p[1] == y[shift + line * STRIDE + x] && p[2] == y[shift + line * STRIDE + x + 1]);
            }
        }
    }
}

static void test_dlna(void)
{
    char out[256];
    const char *xml = "<?xml version='1.0'?><s:Body><u:SetAVTransportURI xmlns:u=\"x>y\"><InstanceID>0</InstanceID>"
                      "<CurrentURI>http://a/b?x=1&amp;y=2</CurrentURI><Empty/><CurrentURIMetaData>&lt;DIDL a=&quot;1&quot;&gt;"
                      "&#20320;&#x597D;</CurrentURIMetaData></u:SetAVTransportURI></s:Body>";
    CHECK(xml_text(xml, "CurrentURI", out, sizeof(out)));
    SAME(out, "http://a/b?x=1&y=2");
    CHECK(xml_text(xml, "CurrentURIMetaData", out, sizeof(out)));
    SAME(out, "<DIDL a=\"1\">你好");
    CHECK(xml_text(xml, "CurrentURIMetaData", out, 15));
    SAME(out, "<DIDL a=\"1\">");
    CHECK(xml_text(xml, "Empty", out, sizeof(out)) && !out[0]);
    CHECK(!xml_text(xml, "Current", out, sizeof(out)) && !xml_text("<a", "a", out, sizeof(out)) && !xml_text("<a>", "a", out, sizeof(out)));
    CHECK(xml_attribute(xml, "SetAVTransportURI", "u", out, sizeof(out)) == false);
    CHECK(xml_attribute(xml, "SetAVTransportURI", "xmlns:u", out, sizeof(out)));
    SAME(out, "x>y");
    xml_escape("<a & \"b\">你", out, sizeof(out));
    SAME(out, "&lt;a &amp; &quot;b&quot;&gt;你");
    xml_escape("ab你好", out, 6);
    SAME(out, "ab你");

    uint32_t ms;
    CHECK(time_parse("0:03:25.500", &ms) && ms == 205500);
    CHECK(time_parse("01:00:00", &ms) && ms == 3600000);
    CHECK(!time_parse("NOT_IMPLEMENTED", &ms) && !time_parse("0:61:00", &ms) && !time_parse("", &ms));
    time_format(3725999, out);
    SAME(out, "1:02:05");

    media_meta_t m;
    media_describe("<DIDL-Lite xmlns:dc=\"d\" xmlns:upnp=\"u\"><item id=\"1\"><dc:title>夜曲 &amp; 风</dc:title><upnp:artist>某人</upnp:artist>"
                   "<upnp:albumArtURI>http://1.2.3.4/c.jpg</upnp:albumArtURI><upnp:class>object.item.audioItem.musicTrack</upnp:class>"
                   "<res duration=\"0:04:01.000\" protocolInfo=\"http-get:*:audio/flac:DLNA.ORG_OP=01\">http://1.2.3.4/1</res></item></DIDL-Lite>",
                   "http://1.2.3.4/1", &m);
    SAME(m.title, "夜曲 & 风");
    SAME(m.artist, "某人");
    SAME(m.art, "http://1.2.3.4/c.jpg");
    SAME(m.mime, "audio/flac");
    CHECK(m.kind == KIND_AUDIO && m.duration_ms == 241000);
    media_describe("", "http://h/Music/%E5%A4%9C%E6%9B%B2.MP3?token=a/b.jpg", &m);
    SAME(m.title, "夜曲.MP3");
    CHECK(m.kind == KIND_AUDIO);
    media_describe("<a><upnp:class>object.item.videoItem</upnp:class></a>", "http://h/x", &m);
    CHECK(m.kind == KIND_VIDEO);
    media_describe("", "http://h/live.m3u8", &m);
    CHECK(m.kind == KIND_VIDEO);
    media_describe("", "http://h.com", &m);
    CHECK(m.kind == KIND_UNKNOWN);
    media_describe("", "http://h/p.JPG", &m);
    CHECK(m.kind == KIND_IMAGE);

    const char *head = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nST:  ssdp:all \r\nMAN: \"ssdp:discover\"\r\n\r\n";
    CHECK(header_value(head, "st", out, sizeof(out)));
    SAME(out, "ssdp:all");
    CHECK(!header_value(head, "M", out, sizeof(out)) && !header_value(head, "MX", out, sizeof(out)));

    dlna_self_t self = {.uuid = "4d696e69-0000-4000-8000-a1b2c3d4e5f6", .name = "P4 <Cast>", .address = "192.168.1.5:49152"};
    CHECK(ssdp_wants(&self, "urn:schemas-upnp-org:device:MediaRenderer:1", 2) && !ssdp_wants(&self, "urn:x", 2));
    CHECK(ssdp_wants(&self, "uuid:4d696e69-0000-4000-8000-a1b2c3d4e5f6", 1));
    char big[24 * 1024], text[640];
    int n = ssdp_response(&self, 0, text, sizeof(text));
    CHECK(n > 0 && n < (int)sizeof(text) && strstr(text, "USN: uuid:4d696e69-0000-4000-8000-a1b2c3d4e5f6::upnp:rootdevice\r\n"));
    CHECK(description_xml(&self, big, sizeof(big)) > 0 && strstr(big, "P4 &lt;Cast&gt;") && description_xml(&self, big, 500) < 0);
    for (int i = 0; i < SERVICE_COUNT; i++) CHECK(service_xml(i, big, sizeof(big)) > 0);
    CHECK(service_has_action(SERVICE_TRANSPORT, "Play") && !service_has_action(SERVICE_RENDERING, "Play"));
}

static size_t jpeg_sample(uint8_t *out, int w, int h, int orientation, bool little, bool progressive)
{
    size_t n = 0;
    out[n++] = 0xFF, out[n++] = 0xD8;
    if (orientation) {
        static const uint8_t be[] = {0xFF, 0xE1, 0, 34, 'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0, 42, 0, 0, 0, 8, 0, 1, 1, 0x12, 0, 3, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0};
        static const uint8_t le[] = {0xFF, 0xE1, 0, 34, 'E', 'x', 'i', 'f', 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0, 0x12, 1, 3, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        memcpy(out + n, little ? le : be, sizeof(be));
        out[n + (little ? 28 : 29)] = (uint8_t)orientation;
        n += sizeof(be);
    }
    const uint8_t rest[] = {0xFF, 0xC4, 0, 3, 9, 0xFF, progressive ? 0xC2 : 0xC0, 0, 11, 8, (uint8_t)(h >> 8), (uint8_t)h, (uint8_t)(w >> 8), (uint8_t)w, 1, 1, 0x11, 0};
    memcpy(out + n, rest, sizeof(rest));
    return n + sizeof(rest);
}

static void test_jpeg(void)
{
    static const int turns[9] = {0, 0, 0, 2, 2, 1, 1, 3, 3};
    uint8_t file[128];
    jpeg_info_t i;
    int w, h;
    for (int o = 0; o < 9; o++) {
        size_t n = jpeg_sample(file, 4032, 3024, o, o & 1, false);
        CHECK(jpeg_info(file, n, &i) && i.width == 4032 && i.height == 3024 && !i.progressive && i.turns == turns[o]);
        // Cut anywhere, it must not read on.
        for (size_t cut = 0; cut < n; cut++) {
            uint8_t *copy = malloc(cut ? cut : 1);
            memcpy(copy, file, cut);
            jpeg_info_t part;
            bool ok = jpeg_info(copy, cut, &part);
            CHECK(!ok || (part.width == 4032 && part.height == 3024));
            free(copy);
        }
    }
    CHECK(jpeg_info(file, jpeg_sample(file, 800, 600, 0, false, true), &i) && i.progressive);
    CHECK(!jpeg_info((const uint8_t *)"\x89PNG\r\n\x1a\n....", 12, &i));

    // Decoded as small as possible, but never smaller than it is shown.
    for (int s = 0; s < 4; s++) {
        static const int sizes[4][2] = {{4032, 3024}, {3024, 4032}, {6000, 4000}, {1000, 4000}};
        i = (jpeg_info_t){.width = sizes[s][0], .height = sizes[s][1], .turns = s & 1};
        CHECK(jpeg_reduced(&i, 480, 854, &w, &h));
        int up_w = i.turns & 1 ? h : w, up_h = i.turns & 1 ? w : h;
        CHECK(w % 8 == 0 && h % 8 == 0 && w * 8 >= i.width && h * 8 >= i.height && (up_w >= 480 || up_h >= 854));
        CHECK(w * 100 / h - i.width * 100 / i.height <= 3 && i.width * 100 / i.height - w * 100 / h <= 3);
        fit_t f;
        CHECK(fit_picture(up_w, up_h, 480, 854, false, &f));
    }
    i = (jpeg_info_t){.width = 400, .height = 300};
    CHECK(!jpeg_reduced(&i, 480, 854, &w, &h));
}

static void test_audio(void)
{
    static const uint8_t id3[] = {'I', 'D', '3', 4, 0, 0, 0, 1, 2, 3, 0, 0}, mp3[12] = {0xFF, 0xFB, 0x90}, aac[12] = {0xFF, 0xF1, 0x50};
    CHECK(audio_kind(id3, 12, "") == AUDIO_MP3 && audio_kind(id3, 12, "audio/aac") == AUDIO_AAC);
    CHECK(audio_kind(mp3, 12, "") == AUDIO_MP3 && audio_kind(aac, 12, "audio/mpeg") == AUDIO_AAC);
    CHECK(audio_kind((const uint8_t *)"fLaC........", 12, "") == AUDIO_FLAC);
    CHECK(audio_kind((const uint8_t *)"RIFF....WAVE", 12, "") == AUDIO_WAV);
    CHECK(audio_kind((const uint8_t *)"....ftypM4A ", 12, "audio/mpeg") == AUDIO_M4A);
    CHECK(audio_kind((const uint8_t *)"<!DOCTYPE ht", 12, "text/html") == AUDIO_NONE);
    CHECK(audio_kind((const uint8_t *)"............", 12, "audio/mpeg") == AUDIO_MP3 && audio_kind(NULL, 0, "") == AUDIO_NONE);
    CHECK(audio_tag_size(id3, 12) == 10 + (1 << 14 | 2 << 7 | 3) && !audio_tag_size(mp3, 12) && !audio_tag_size(id3, 9));

    int16_t out[16];
    int rate = 44100;
    const int16_t stereo[] = {100, 300, -32768, -32768, 32767, 32767};
    CHECK(audio_to_speaker(stereo, sizeof(stereo), 16, 2, &rate, out) == 3 && rate == 44100);
    CHECK(out[0] == 200 && out[1] == 200 && out[2] == -32768 && out[4] == 32767);
    const int16_t mono[] = {5, -7};
    CHECK(audio_to_speaker(mono, sizeof(mono), 16, 1, &rate, out) == 2 && out[0] == 5 && out[1] == 5 && out[2] == -7 && out[3] == -7);
    const uint8_t deep[] = {0xFF, 0x34, 0x12, 0xFF, 0x34, 0x12, 0, 0, 0x80, 0, 0, 0x80};
    CHECK(audio_to_speaker(deep, sizeof(deep), 24, 2, &rate, out) == 2 && out[0] == 0x1234 && out[2] == -32768);
    rate = 96000;
    const int16_t fast[] = {10, 10, 20, 20, 30, 30, 50, 50};
    CHECK(audio_to_speaker(fast, sizeof(fast), 16, 2, &rate, out) == 2 && rate == 48000 && out[0] == 15 && out[2] == 40);
    CHECK(!audio_to_speaker(fast, sizeof(fast), 16, 0, &rate, out));
}

static void test_cover(void)
{
    static uint16_t in[90 * 60], out[30 * 30];
    for (int y = 0; y < 60; y++) {
        for (int x = 0; x < 90; x++) in[y * 90 + x] = x < 15 || x >= 75 ? 0xF800 : 0x07E0;      // red edges
    }
    cover_fit(in, 90, 60, out, 30);
    for (int i = 0; i < 30 * 30; i++) CHECK(out[i] == 0x07E0);
}

int main(void)
{
    test_mirror();
    test_h264();
    test_fit();
    test_yuv();
    test_dlna();
    test_jpeg();
    test_audio();
    test_cover();
    printf("core: %d checks passed\n", checks);
    return 0;
}
