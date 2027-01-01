// Headless LVGL test. main/ui.c and main/stage.c are the real ones, this
// file plays the rest of the board and writes the pictures in docs/.
#include "app.h"
#include "lvgl.h"
#include "net.h"
#include "screen.h"
#include "sys.h"

// In LVGL's private headers.
extern uint32_t (*const lv_text_encoded_next)(const char *text, uint32_t *at);

#include <png.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

settings_t settings = {.name = "P4 Cast 3A7C", .short_edge = 384, .volume = 60};

static uint16_t pixels[SCREEN_WIDTH * SCREEN_HEIGHT] __attribute__((aligned(64)));
static lv_point_t pointer;
static bool pressed;
static unsigned frames;
static uint32_t clock_ms = 1000;
static bool connected, front, ended;
static char network[33], password[65];
static int saved, pauses, toggles;
static media_status_t now = {.state = MEDIA_PLAYING, .position_ms = 83000, .duration_ms = 214000, .volume = 60};

static void check(bool ok, const char *why)
{
    if (ok) return;
    fprintf(stderr, "Preview failed: %s\n", why);
    exit(EXIT_FAILURE);
}

// ---- the board
void settings_changed(void) { saved++; }
void media_volume(int percent) { settings.volume = now.volume = percent; }
void media_pause(bool pause) { pauses++; now.state = pause ? MEDIA_PAUSED : MEDIA_PLAYING; }
void media_status(media_status_t *out) { *out = now; }
void airplay_status(media_status_t *out) { *out = now; }
void airplay_toggle(void) { toggles++; }
bool screen_busy(void) { return front; }
void screen_allow(bool on) { front = on; }
bool net_ready(void) { return true; }
bool net_connected(void) { return connected; }
const char *net_ip(void) { return connected ? "192.168.1.66" : ""; }
const char *net_ssid(void) { return network; }
bool net_scan_begin(void) { return true; }

int net_scan_result(net_ap_t *out, int max)
{
    static const net_ap_t list[] = {
        {"Studio-5G", -48, 149, true}, {"Studio", -51, 6, true}, {"客厅的路由器", -63, 44, true}, {"Printer setup", -70, 1, false},
    };
    check(max >= 4, "room for networks");
    memcpy(out, list, sizeof(list));
    return 4;
}

void net_join(const char *ssid, const char *secret)
{
    snprintf(network, sizeof(network), "%s", ssid);
    snprintf(password, sizeof(password), "%s", secret);
    connected = true;
}

uint32_t sys_ms(void) { return clock_ms; }
void sys_sleep(uint32_t ms) { usleep(ms * 1000); }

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
    pthread_t t;
    start_t *s = malloc(sizeof(*s));
    (void)name, (void)stack, (void)priority;
    *s = (start_t){fn, arg};
    check(!pthread_create(&t, NULL, run, s), "thread");
    pthread_join(t, NULL);
    return true;
}

static void on_ended(void) { ended = true; }

// ---- LVGL
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *buffer)
{
    (void)area, (void)buffer;
    ++frames;
    lv_display_flush_ready(display);
}

static void input(lv_indev_t *dev, lv_indev_data_t *data)
{
    (void)dev;
    data->point = pointer;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void advance(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        clock_ms += 10;
        lv_tick_inc(10);
        lv_timer_handler();
    }
}

static lv_obj_t *find_in(lv_obj_t *obj, const char *text)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(obj, &lv_label_class) && !strcmp(lv_label_get_text(obj), text)) return obj;
    for (uint32_t i = lv_obj_get_child_count(obj); i-- > 0;) {      // topmost first
        lv_obj_t *match = find_in(lv_obj_get_child(obj, (int32_t)i), text);
        if (match) return match;
    }
    return NULL;
}

static bool visible(const char *text) { return find_in(lv_screen_active(), text) != NULL; }

static void tap_at(int x, int y)
{
    pointer.x = x;
    pointer.y = y;
    pressed = true;
    advance(80);
    pressed = false;
    advance(260);
}

static void tap(const char *text)
{
    lv_obj_t *label = find_in(lv_screen_active(), text);
    check(label != NULL, text);
    lv_area_t a;
    lv_obj_get_coords(label, &a);
    tap_at((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
}

// Every label has glyphs for all its characters and room for its text.
static void inspect(lv_obj_t *obj)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *text = lv_label_get_text(obj);
        const lv_font_t *font = lv_obj_get_style_text_font(obj, 0);
        for (uint32_t at = 0; text[at];) {
            uint32_t c = lv_text_encoded_next(text, &at);
            lv_font_glyph_dsc_t g;
            if (c < ' ') continue;
            if (!lv_font_get_glyph_dsc(font, &g, c, 0) || g.is_placeholder) {
                fprintf(stderr, "No glyph U+%04X in \"%s\"\n", (unsigned)c, text);
                exit(EXIT_FAILURE);
            }
        }
        lv_point_t size;
        lv_text_get_size(&size, text, font, 0, lv_obj_get_style_text_line_space(obj, 0), LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (lv_label_get_long_mode(obj) == LV_LABEL_LONG_DOT && size.x > lv_obj_get_width(obj)) printf("cut: \"%s\"\n", text);
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        if (a.x1 < 0 || a.x2 >= SCREEN_WIDTH) printf("outside: \"%s\" %d..%d\n", text, (int)a.x1, (int)a.x2);
        lv_obj_t *parent = lv_obj_get_parent(obj);
        if (lv_obj_has_flag(parent, LV_OBJ_FLAG_CLICKABLE) && lv_obj_get_width(obj) > lv_obj_get_width(parent)) printf("too wide: \"%s\"\n", text);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) inspect(lv_obj_get_child(obj, (int32_t)i));
}

static void save(const char *path)
{
    static uint8_t rgb[SCREEN_WIDTH * SCREEN_HEIGHT * 3];
    unsigned before = frames;
    inspect(lv_screen_active());
    lv_obj_invalidate(lv_screen_active());
    advance(60);
    check(frames > before, "screen did not redraw");
    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; ++i) {
        const uint16_t v = pixels[i];
        rgb[3 * i] = (uint8_t)((v >> 11) * 255 / 31);
        rgb[3 * i + 1] = (uint8_t)(((v >> 5) & 63) * 255 / 63);
        rgb[3 * i + 2] = (uint8_t)((v & 31) * 255 / 31);
    }
    png_image image = {.version = PNG_IMAGE_VERSION, .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT, .format = PNG_FORMAT_RGB};
    check(png_image_write_to_file(&image, path, 0, rgb, 0, NULL), image.message);
    png_image_free(&image);
    puts(path);
}

static void cover_sample(uint16_t *out)
{
    for (int y = 0; y < COVER_SIZE; y++) {
        for (int x = 0; x < COVER_SIZE; x++) {
            int dx = x - 190, dy = y - 100, sun = dx * dx + dy * dy < 46 * 46;
            int hill = y > 190 + ((x - 90) * (x - 90)) / 260, sea = y > 214;
            int r = sun ? 31 : hill ? 5 : sea ? 7 : 12 + y / 16, g = sun ? 44 : hill ? 18 : sea ? 26 : 16 + y / 9, b = sun ? 14 : hill ? 14 : sea ? 20 : 20 - y / 40;
            out[y * COVER_SIZE + x] = (uint16_t)(r << 11 | g << 5 | b);
        }
    }
}

int main(void)
{
    static uint16_t cover[COVER_SIZE * COVER_SIZE];
    lv_init();
    lv_display_t *display = lv_display_create(SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);
    lv_indev_t *dev = lv_indev_create();
    lv_indev_set_type(dev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(dev, input);

    // First start: join a network
    ui_start();
    advance(200);
    check(visible("先连上手机所在的 Wi-Fi") && !visible("192.168.1.66"), "offline page");
    save("docs/offline.png");
    tap("选择网络");
    advance(200);
    check(visible("客厅的路由器") && visible("5G"), "network list");
    save("docs/wifi.png");
    tap("Studio-5G");
    check(visible("连接"), "password sheet");
    save("docs/password.png");
    tap("连接");
    check(visible("密码至少 8 位") && !connected, "short password is refused");
    lv_obj_t *field = NULL;
    lv_obj_t *sheet = lv_obj_get_parent(find_in(lv_screen_active(), "密码至少 8 位"));
    for (uint32_t i = 0; i < lv_obj_get_child_count(sheet); i++) {
        if (lv_obj_check_type(lv_obj_get_child(sheet, (int32_t)i), &lv_textarea_class)) field = lv_obj_get_child(sheet, (int32_t)i);
    }
    lv_textarea_set_text(field, "test-password");
    tap("连接");
    check(connected && !strcmp(network, "Studio-5G") && !strcmp(password, "test-password"), "joined");
    advance(200);
    check(visible("192.168.1.66") && visible("P4 Cast 3A7C") && !visible("选择网络"), "home page");
    save("docs/home.png");

    // A phone mirrors. The picture is in front, so the page below may not change.
    check(stage_take(SHOW_MIRROR, on_ended), "stage");
    status_t *s = status_lock();
    snprintf(s->device, sizeof(s->device), "Pixel 8");
    s->picture = true;
    status_unlock();
    front = true;
    advance(300);
    check(!visible("结束投屏"), "nothing changes behind a picture");
    front = false;                              // tapped
    advance(200);
    check(visible("正在显示 Pixel 8 的画面") && visible("结束投屏"), "casting page");
    save("docs/casting.png");
    tap("横屏画面掉个头");
    check(settings.flipped && front && saved == 1, "turned around");
    front = false;
    tap("结束投屏");
    check(ended && stage_current() == SHOW_IDLE, "ended");
    advance(200);
    check(visible("192.168.1.66"), "home again");

    // Music
    ended = false;
    check(stage_take(SHOW_AIRPLAY, on_ended), "stage");
    cover_sample(cover);
    s = status_lock();
    s->picture = false;
    snprintf(s->title, sizeof(s->title), "海边的下午");
    snprintf(s->artist, sizeof(s->artist), "示例乐队");
    s->cover = cover;
    s->cover_number = 7;
    status_unlock();
    advance(200);
    check(visible("海边的下午") && visible("1:23") && visible("3:34") && visible("隔空播放"), "music page");
    save("docs/music.png");
    tap(LV_SYMBOL_PAUSE);
    check(toggles == 1 && !pauses, "AirPlay is paused on the phone");
    check(stage_take(SHOW_MEDIA, on_ended) && ended, "DLNA takes over");
    advance(200);
    check(visible("DLNA"), "DLNA page");
    tap(LV_SYMBOL_PAUSE);
    check(pauses == 1 && now.state == MEDIA_PAUSED, "paused");
    advance(200);
    tap(LV_SYMBOL_PLAY);
    check(pauses == 2 && now.state == MEDIA_PLAYING, "plays on");
    status_notice("不支持投视频，可以用手机镜像代替", "Videos cannot be cast, mirror the phone instead");
    advance(200);
    check(visible("不支持投视频，可以用手机镜像代替"), "notice");
    advance(6000);
    check(!visible("不支持投视频，可以用手机镜像代替"), "notice goes away");
    tap("结束");
    check(stage_current() == SHOW_IDLE, "music ended");
    advance(200);

    // Settings
    tap(LV_SYMBOL_SETTINGS);
    check(visible("320 流畅"), "settings");
    save("docs/settings.png");
    tap("480 清晰");
    check(settings.short_edge == 480, "picture size");
    tap("顶边在右");
    check(!settings.flipped, "direction");
    tap("P4 Cast 3A7C");
    check(visible("确定"), "name sheet");
    tap("确定");
    advance(200);
    check(visible("192.168.1.66"), "named");
    tap(LV_SYMBOL_SETTINGS);
    tap("English");
    advance(300);
    check(settings.english && visible("Android phone screen"), "English");
    save("docs/home-en.png");
    tap(LV_SYMBOL_SETTINGS);
    save("docs/settings-en.png");
    tap(LV_SYMBOL_CLOSE);
    check(stage_take(SHOW_BROWSER, on_ended), "stage");
    s = status_lock();
    s->device[0] = '\0';
    status_unlock();
    advance(200);
    check(visible("Showing a photo"), "photo");
    inspect(lv_screen_active());
    puts("preview: all checks passed");
    return 0;
}
