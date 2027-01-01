// The touch screen: how to cast, what is playing, Wi-Fi and settings.
#include "app.h"
#include "font_cn.h"
#include "net.h"
#include "screen.h"
#include "sys.h"

#include <stdio.h>
#include <string.h>

enum {
    INK = 0xF2F5FB, SOFT = 0xA0AAC0, GROUND = 0x0A0E17, CARD = 0x171E2E, LINE = 0x2A3550,
    BLUE = 0x4F7DF9, GREEN = 0x2FBF95, AMBER = 0xE0A03C, RED = 0xD94A50, VIOLET = 0x9A6BF2, GREY = 0x5B6680,
    MAX_APS = 24,
};

static lv_obj_t *home, *wifi_icon, *wifi_name, *title, *online_part, *offline_part, *qr, *address, *offline_text;
static lv_obj_t *music, *cover, *cover_note, *song, *artist, *source, *progress, *elapsed, *total, *play_icon, *music_volume;
static lv_obj_t *casting, *casting_text;
static lv_obj_t *notice, *notice_text;
static lv_obj_t *sheet, *wifi_list, *wifi_state, *entry, *entry_title;
static lv_image_dsc_t cover_image;
static net_ap_t aps[MAX_APS];
static int chosen;
static bool scanning, rebuild;
static uint32_t cover_shown, notice_shown;
static char qr_address[32];

static const char *T(const char *chinese, const char *english) { return settings.english ? english : chinese; }

static void build(void);

static void show(lv_obj_t *obj, bool visible)
{
    if (visible == !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
    if (visible) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_pos(obj, x, y);
    lv_label_set_text(obj, text);
    return obj;
}

// One line, cut with dots.
static lv_obj_t *line(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int y, int w, const char *text)
{
    lv_obj_t *obj = label(parent, font, color, x, y, text);
    lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
    lv_obj_set_size(obj, w, lv_font_get_line_height(font));
    return obj;
}

static lv_obj_t *wide(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int y, int w, const char *text)
{
    lv_obj_t *obj = label(parent, font, color, 0, 0, text);
    lv_obj_set_width(obj, w);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(obj, 6, 0);
    return obj;
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, const lv_font_t *font, const char *text,
                        lv_event_cb_t cb, void *arg)
{
    lv_obj_t *obj = box(parent, x, y, w, h, color, h < 60 ? h / 2 : 20);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(obj, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, arg);
    lv_obj_center(label(obj, font, INK, 0, 0, text));
    return obj;
}

static lv_obj_t *slider(lv_obj_t *parent, int x, int y, int w, lv_event_cb_t cb)
{
    lv_obj_t *s = lv_slider_create(parent);
    lv_obj_set_pos(s, x, y);
    lv_obj_set_size(s, w, 10);
    lv_slider_set_range(s, 0, 100);
    lv_slider_set_value(s, settings.volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s, lv_color_hex(LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, lv_color_hex(BLUE), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, lv_color_hex(INK), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 9, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 22);
    lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return s;
}

static void format_time(char out[16], uint32_t ms)
{
    unsigned s = ms / 1000;
    if (s >= 3600) snprintf(out, 16, "%u:%02u:%02u", s / 3600 % 100, s / 60 % 60, s % 60);
    else snprintf(out, 16, "%u:%02u", s / 60, s % 60);
}

// ---- taps

static void on_volume(lv_event_t *e) { media_volume(lv_slider_get_value(lv_event_get_target(e))); }
static void on_end(lv_event_t *e) { (void)e; stage_end(); }
static void on_back(lv_event_t *e) { (void)e; screen_allow(true); }

static void on_play(lv_event_t *e)
{
    (void)e;
    if (stage_current() == SHOW_AIRPLAY) {
        airplay_toggle();
        return;
    }
    media_status_t now;
    media_status(&now);
    media_pause(now.state != MEDIA_PAUSED);
}

static void on_turn(lv_event_t *e)
{
    (void)e;
    settings.flipped = !settings.flipped;
    settings_changed();
    screen_allow(true);
}

// ---- sheets cover the page: Wi-Fi, settings, and the keyboard

static void close_sheet(lv_event_t *e)
{
    (void)e;
    if (sheet) lv_obj_delete_async(sheet);
    sheet = wifi_list = wifi_state = entry = NULL;
    scanning = false;
}

static void open_sheet(const char *heading)
{
    if (sheet) close_sheet(NULL);
    sheet = box(lv_screen_active(), 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, GROUND, 0);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);      // do not let taps fall through
    line(sheet, &font_cn_28, INK, 24, 20, 360, heading);
    button(sheet, 404, 10, 56, 56, CARD, &lv_font_montserrat_20, LV_SYMBOL_CLOSE, close_sheet, NULL);
}

static void open_keyboard(const char *heading, const char *text, int limit, const char *done, lv_event_cb_t cb)
{
    open_sheet(heading);
    entry = lv_textarea_create(sheet);
    lv_textarea_set_one_line(entry, true);
    lv_textarea_set_max_length(entry, (uint32_t)limit);
    lv_textarea_set_text(entry, text);
    lv_obj_set_pos(entry, 16, 96);
    lv_obj_set_width(entry, 448);
    lv_obj_set_style_text_font(entry, &lv_font_montserrat_28, 0);
    lv_obj_set_style_bg_color(entry, lv_color_hex(CARD), 0);
    lv_obj_set_style_text_color(entry, lv_color_hex(INK), 0);
    lv_obj_set_style_border_color(entry, lv_color_hex(LINE), 0);
    entry_title = wide(sheet, &font_cn_20, AMBER, 268, 440, "");
    button(sheet, 284, 184, 180, 64, BLUE, &font_cn_28, done, cb, NULL);
    lv_obj_t *keyboard = lv_keyboard_create(sheet);
    lv_obj_set_size(keyboard, SCREEN_WIDTH, 360);
    lv_obj_set_style_text_font(keyboard, &lv_font_montserrat_20, 0);
    lv_keyboard_set_textarea(keyboard, entry);
    lv_obj_add_event_cb(keyboard, cb, LV_EVENT_READY, NULL);
}

static void on_join(lv_event_t *e)
{
    (void)e;
    const char *password = aps[chosen].secure ? lv_textarea_get_text(entry) : "";
    if (aps[chosen].secure && strlen(password) < 8) {
        lv_label_set_text(entry_title, T("密码至少 8 位", "At least 8 characters"));
        return;
    }
    net_join(aps[chosen].ssid, password);
    close_sheet(NULL);
}

static void on_network(lv_event_t *e)
{
    chosen = (int)(intptr_t)lv_event_get_user_data(e);
    if (aps[chosen].secure) open_keyboard(aps[chosen].ssid, "", 63, T("连接", "Join"), on_join);
    else on_join(NULL);
}

static void on_wifi(lv_event_t *e)
{
    (void)e;
    open_sheet("Wi-Fi");
    wifi_state = line(sheet, &font_cn_20, SOFT, 24, 76, 432, "");
    wifi_list = box(sheet, 16, 116, 448, 722, GROUND, 0);
    lv_obj_add_flag(wifi_list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(wifi_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(wifi_list, LV_SCROLLBAR_MODE_OFF);
    label(wifi_list, &font_cn_20, SOFT, 8, 12, net_ready() ? T("正在搜索 2.4G 和 5G 网络…", "Looking for 2.4 and 5 GHz networks…")
                                                           : T("无线模块没有启动", "The wireless module did not start"));
    scanning = net_ready() && net_scan_begin();
}

static void refresh_wifi(void)
{
    char text[96];
    if (!wifi_list) return;
    if (net_connected()) snprintf(text, sizeof(text), "%s  %s", net_ssid(), net_ip());
    else if (net_ssid()[0]) snprintf(text, sizeof(text), T("正在连接 %s…", "Connecting to %s…"), net_ssid());
    else snprintf(text, sizeof(text), "%s", T("还没有选择网络", "No network chosen yet"));
    set_text(wifi_state, text);
    int count = scanning ? net_scan_result(aps, MAX_APS) : -1;
    if (count < 0) return;
    scanning = false;
    lv_obj_clean(wifi_list);
    for (int i = 0; i < count; i++) {
        lv_obj_t *row = box(wifi_list, 0, i * 76, 448, 66, CARD, 14);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(row, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, on_network, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        line(row, &font_cn_20, INK, 20, 20, 290, aps[i].ssid);
        label(row, &font_cn_20, aps[i].channel > 14 ? GREEN : SOFT, 320, 20, aps[i].channel > 14 ? "5G" : "2.4G");
        label(row, &lv_font_montserrat_20, aps[i].rssi > -65 ? INK : GREY, 396, 22, aps[i].secure ? LV_SYMBOL_WIFI : LV_SYMBOL_EYE_OPEN);
    }
    if (!count) label(wifi_list, &font_cn_20, SOFT, 8, 12, T("没有找到网络", "No networks found"));
}

static void on_settings(lv_event_t *e);

static void on_named(lv_event_t *e)
{
    (void)e;
    const char *name = lv_textarea_get_text(entry);
    while (*name == ' ') name++;
    if (!*name) return;
    snprintf(settings.name, sizeof(settings.name), "%s", name);
    settings_changed();
    rebuild = true;
}

static void on_name(lv_event_t *e)
{
    (void)e;
    open_keyboard(T("这块屏的名字", "Name of this screen"), settings.name, (int)sizeof(settings.name) - 1, T("确定", "OK"), on_named);
}

static void on_edge(lv_event_t *e)
{
    settings.short_edge = (int)(intptr_t)lv_event_get_user_data(e);
    settings_changed();
    on_settings(NULL);
}

static void on_flip(lv_event_t *e)
{
    settings.flipped = lv_event_get_user_data(e) != NULL;
    settings_changed();
    on_settings(NULL);
}

static void on_language(lv_event_t *e)
{
    settings.english = lv_event_get_user_data(e) != NULL;
    settings_changed();
    rebuild = true;
}

static void option(int x, int y, int w, const char *text, bool on, lv_event_cb_t cb, intptr_t value)
{
    button(sheet, x, y, w, 56, on ? BLUE : CARD, &font_cn_20, text, cb, (void *)value);
}

static void on_settings(lv_event_t *e)
{
    (void)e;
    open_sheet(T("设置", "Settings"));
    label(sheet, &font_cn_20, SOFT, 24, 92, T("这块屏的名字", "Name of this screen"));
    lv_obj_t *name = button(sheet, 24, 124, 432, 64, CARD, &font_cn_28, settings.name, on_name, NULL);
    lv_obj_align(lv_obj_get_child(name, 0), LV_ALIGN_LEFT_MID, 20, 0);
    lv_obj_align(label(name, &lv_font_montserrat_20, SOFT, 0, 0, LV_SYMBOL_EDIT), LV_ALIGN_RIGHT_MID, -20, 0);

    label(sheet, &font_cn_20, SOFT, 24, 216, T("请手机发多大的画面（短边）", "Picture size asked from phones (short side)"));
    option(24, 248, 136, T("320 流畅", "320 fast"), settings.short_edge == 320, on_edge, 320);
    option(172, 248, 136, T("384 推荐", "384 best"), settings.short_edge == 384, on_edge, 384);
    option(320, 248, 136, T("480 清晰", "480 sharp"), settings.short_edge == 480, on_edge, 480);

    label(sheet, &font_cn_20, SOFT, 24, 332, T("横屏画面朝哪边", "Landscape pictures"));
    option(24, 364, 210, T("顶边在右", "Top on the right"), !settings.flipped, on_flip, 0);
    option(246, 364, 210, T("顶边在左", "Top on the left"), settings.flipped, on_flip, 1);

    label(sheet, &font_cn_20, SOFT, 24, 448, T("音量", "Volume"));
    slider(sheet, 40, 494, 400, on_volume);

    label(sheet, &font_cn_20, SOFT, 24, 540, T("语言", "Language"));
    option(24, 572, 210, "中文", !settings.english, on_language, 0);
    option(246, 572, 210, "English", settings.english, on_language, 1);

    button(sheet, 24, 664, 432, 64, CARD, &font_cn_20, T("选择 Wi-Fi 网络", "Choose a Wi-Fi network"), on_wifi, NULL);
    wide(sheet, &font_cn_20, GREY, 762, 440, T("开源项目  github.com/SmartArduino\nesp32-p4-cast", "Open source at github.com/SmartArduino\nesp32-p4-cast"));
}

// ---- pages

static void way(int y, uint32_t color, const char *symbol, const char *heading, const char *text)
{
    lv_obj_t *row = box(home, 16, y, 448, 92, CARD, 18);
    lv_obj_t *chip = box(row, 16, 18, 56, 56, color, 16);
    lv_obj_center(label(chip, &lv_font_montserrat_28, INK, 0, 0, symbol));
    line(row, &font_cn_20, INK, 88, 16, 346, heading);
    line(row, &font_cn_20, SOFT, 88, 50, 350, text);
}

static void build_home(lv_obj_t *screen)
{
    home = box(screen, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, GROUND, 0);
    lv_obj_t *wifi = box(home, 8, 8, 380, 56, GROUND, 28);
    lv_obj_add_flag(wifi, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(wifi, on_wifi, LV_EVENT_CLICKED, NULL);
    wifi_icon = label(wifi, &lv_font_montserrat_28, GREY, 12, 12, LV_SYMBOL_WIFI);
    wifi_name = line(wifi, &font_cn_20, SOFT, 60, 15, 300, "");
    button(home, 408, 8, 56, 56, CARD, &lv_font_montserrat_28, LV_SYMBOL_SETTINGS, on_settings, NULL);

    title = wide(home, &font_cn_28, INK, 84, 448, settings.name);
    online_part = box(home, 0, 132, SCREEN_WIDTH, 280, GROUND, 0);
    lv_obj_t *card = box(online_part, (SCREEN_WIDTH - 216) / 2, 0, 216, 216, 0xFFFFFF, 16);
    qr = lv_qrcode_create(card);
    lv_qrcode_set_size(qr, 184);
    lv_qrcode_set_dark_color(qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(qr, lv_color_hex(0xFFFFFF));
    lv_obj_center(qr);
    address = wide(online_part, &lv_font_montserrat_28, GREEN, 232, 460, "");
    qr_address[0] = '\0';

    offline_part = box(home, 0, 132, SCREEN_WIDTH, 280, GROUND, 0);
    lv_obj_align(label(offline_part, &lv_font_montserrat_48, GREY, 0, 0, LV_SYMBOL_WIFI), LV_ALIGN_TOP_MID, 0, 20);
    offline_text = wide(offline_part, &font_cn_20, SOFT, 92, 420, "");
    button(offline_part, 120, 168, 240, 72, BLUE, &font_cn_28, T("选择网络", "Choose network"), on_wifi, NULL);

    way(426, GREEN, LV_SYMBOL_CALL, T("安卓手机的屏幕", "Android phone screen"), T("装 PureCast Sender，选上面的名字", "With the PureCast Sender app"));
    way(530, BLUE, LV_SYMBOL_KEYBOARD, T("电脑的屏幕", "Computer screen"), T("浏览器打开上面的地址就能共享", "Open the address in a browser"));
    way(634, VIOLET, LV_SYMBOL_AUDIO, T("音乐", "Music"), T("iPhone 隔空播放，或带 DLNA 的 App", "AirPlay, or any app with DLNA"));
    way(738, AMBER, LV_SYMBOL_IMAGE, T("照片", "Photos"), T("手机扫上面的码，挑一张就显示", "Scan the code and pick one"));
}

static void build_music(lv_obj_t *screen)
{
    music = box(screen, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, GROUND, 0);
    source = wide(music, &font_cn_20, SOFT, 24, 400, "");
    lv_obj_t *frame = box(music, (SCREEN_WIDTH - COVER_SIZE) / 2, 76, COVER_SIZE, COVER_SIZE, CARD, 20);
    lv_obj_set_style_clip_corner(frame, true, 0);
    cover_note = label(frame, &lv_font_montserrat_48, GREY, 0, 0, LV_SYMBOL_AUDIO);
    lv_obj_center(cover_note);
    cover = lv_image_create(frame);
    song = line(music, &font_cn_28, INK, 24, 386, 432, "");
    artist = line(music, &font_cn_20, SOFT, 24, 430, 432, "");
    lv_obj_set_style_text_align(song, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(artist, LV_TEXT_ALIGN_CENTER, 0);
    progress = lv_bar_create(music);
    lv_obj_set_pos(progress, 32, 488);
    lv_obj_set_size(progress, 416, 6);
    lv_bar_set_range(progress, 0, 1000);
    lv_obj_set_style_bg_color(progress, lv_color_hex(LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(progress, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(progress, lv_color_hex(BLUE), LV_PART_INDICATOR);
    elapsed = label(music, &lv_font_montserrat_20, SOFT, 32, 506, "");
    total = label(music, &lv_font_montserrat_20, SOFT, 0, 0, "");
    lv_obj_align(total, LV_ALIGN_TOP_RIGHT, -32, 506);
    lv_obj_t *play = button(music, 184, 558, 112, 112, BLUE, &lv_font_montserrat_48, LV_SYMBOL_PAUSE, on_play, NULL);
    lv_obj_set_style_radius(play, LV_RADIUS_CIRCLE, 0);
    play_icon = lv_obj_get_child(play, 0);
    label(music, &lv_font_montserrat_28, SOFT, 36, 704, LV_SYMBOL_VOLUME_MID);
    music_volume = slider(music, 92, 714, 340, on_volume);
    button(music, 150, 768, 180, 64, CARD, &font_cn_28, T("结束", "End"), on_end, NULL);
    cover_shown = 0;
}

static void build_casting(lv_obj_t *screen)
{
    casting = box(screen, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, GROUND, 0);
    lv_obj_align(label(casting, &lv_font_montserrat_48, BLUE, 0, 0, LV_SYMBOL_IMAGE), LV_ALIGN_TOP_MID, 0, 170);
    casting_text = wide(casting, &font_cn_28, INK, 250, 430, "");
    button(casting, 60, 400, 360, 88, BLUE, &font_cn_28, T("回到画面", "Back to the picture"), on_back, NULL);
    button(casting, 60, 508, 360, 88, CARD, &font_cn_28, T("横屏画面掉个头", "Turn landscape around"), on_turn, NULL);
    button(casting, 60, 616, 360, 88, RED, &font_cn_28, T("结束投屏", "End"), on_end, NULL);
}

// ---- kept up to date by a timer

static void refresh_home(void)
{
    char text[96];
    bool up = net_connected();
    lv_obj_set_style_text_color(wifi_icon, lv_color_hex(up ? GREEN : GREY), 0);
    set_text(wifi_name, net_ssid()[0] ? net_ssid() : T("选择 Wi-Fi", "Choose Wi-Fi"));
    show(online_part, up);
    show(offline_part, !up);
    if (up) {
        snprintf(text, sizeof(text), "http://%s", net_ip());
        if (strcmp(text, qr_address)) {
            snprintf(qr_address, sizeof(qr_address), "%.31s", text);
            lv_qrcode_update(qr, text, (uint32_t)strlen(text));
            lv_label_set_text(address, net_ip());
        }
    } else {
        if (!net_ready()) snprintf(text, sizeof(text), "%s", T("无线模块没有启动", "The wireless module did not start"));
        else if (net_ssid()[0]) snprintf(text, sizeof(text), T("正在连接 %s…", "Connecting to %s…"), net_ssid());
        else snprintf(text, sizeof(text), "%s", T("先连上手机所在的 Wi-Fi", "Join the Wi-Fi your phone uses"));
        set_text(offline_text, text);
    }
}

static void refresh_music(show_t who, const status_t *s)
{
    char text[16];
    media_status_t now;
    if (who == SHOW_AIRPLAY) airplay_status(&now);
    else media_status(&now);
    set_text(source, who == SHOW_AIRPLAY ? T("隔空播放", "AirPlay") : "DLNA");
    set_text(song, s->title[0] ? s->title : T("正在播放", "Playing"));
    set_text(artist, s->artist);
    if (s->cover_number != cover_shown) {
        cover_shown = s->cover_number;
        if (cover_shown) {
            cover_image = (lv_image_dsc_t){
                .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = COVER_SIZE, .h = COVER_SIZE, .stride = COVER_SIZE * 2},
                .data_size = COVER_SIZE * COVER_SIZE * 2,
                .data = (const uint8_t *)s->cover,
            };
            lv_image_set_src(cover, &cover_image);
            lv_obj_invalidate(cover);
        }
        show(cover, cover_shown != 0);
        show(cover_note, !cover_shown);
    }
    format_time(text, now.position_ms);
    set_text(elapsed, text);
    format_time(text, now.duration_ms);
    set_text(total, now.duration_ms ? text : "");
    int32_t at = now.duration_ms ? (int32_t)((uint64_t)now.position_ms * 1000 / now.duration_ms) : 0;
    if (lv_bar_get_value(progress) != at) lv_bar_set_value(progress, at, LV_ANIM_OFF);
    set_text(play_icon, now.state == MEDIA_PAUSED ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    if (!lv_slider_is_dragged(music_volume) && lv_slider_get_value(music_volume) != now.volume) {
        lv_slider_set_value(music_volume, now.volume, LV_ANIM_OFF);
    }
}

static void refresh(lv_timer_t *timer)
{
    static status_t s;
    (void)timer;
    if (rebuild) {
        rebuild = false;
        build();
    }
    if (screen_busy()) return;
    status_t *shared = status_lock();
    s = *shared;
    status_unlock();
    show_t who = stage_current();
    bool picture = who == SHOW_MIRROR || who == SHOW_BROWSER || (who == SHOW_MEDIA && s.picture);
    bool sound = !picture && (who == SHOW_MEDIA || who == SHOW_AIRPLAY);
    show(casting, picture);
    show(music, sound);
    show(home, !picture && !sound);
    if (picture) {
        char text[128];
        if (s.device[0]) snprintf(text, sizeof(text), T("正在显示 %s 的画面", "Showing %s"), s.device);
        else snprintf(text, sizeof(text), "%s", T("正在显示照片", "Showing a photo"));
        set_text(casting_text, text);
    } else if (sound) {
        refresh_music(who, &s);
    } else {
        refresh_home();
    }
    refresh_wifi();

    bool news = s.notice_ms && sys_ms() - s.notice_ms < 5000;
    if (news && notice_shown != s.notice_ms) {
        notice_shown = s.notice_ms;
        lv_label_set_text(notice_text, s.notice);
        lv_obj_move_foreground(notice);
    }
    show(notice, news);
}

static void build(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    sheet = wifi_list = wifi_state = entry = NULL;
    scanning = false;
    lv_obj_set_style_bg_color(screen, lv_color_hex(GROUND), 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    build_home(screen);
    build_music(screen);
    build_casting(screen);
    show(music, false);
    show(casting, false);
    notice = box(screen, 24, 740, 432, 84, 0x3A2F14, 18);
    lv_obj_set_style_border_color(notice, lv_color_hex(AMBER), 0);
    lv_obj_set_style_border_width(notice, 2, 0);
    notice_text = wide(notice, &font_cn_20, INK, 0, 400, "");
    lv_obj_center(notice_text);
    show(notice, false);
}

void ui_start(void)
{
    build();
    lv_timer_create(refresh, 100, NULL);
}
