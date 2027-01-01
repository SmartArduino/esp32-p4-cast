#include "app.h"
#include "board.h"
#include "dlna_server.h"
#include "net.h"
#include "screen.h"
#include "sys.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "mdns.h"
#include "mirror_proto.h"
#include "nvs_flash.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "cast";
static uint8_t mac[6];

static bool dlna_self(dlna_self_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!net_connected()) return false;
    snprintf(out->uuid, sizeof(out->uuid), "5034c457-0000-1000-8000-%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(out->name, sizeof(out->name), "%s", settings.name);
    snprintf(out->address, sizeof(out->address), "%s:%d", net_ip(), DLNA_PORT);
    return true;
}

// Lists this board for apps that look for mirror receivers, and again under
// its new name when that changes.
static void announce(void)
{
    static char announced[sizeof(settings.name)];
    static int edge;
    if (!strcmp(announced, settings.name) && edge == settings.short_edge) return;
    bool first = !announced[0];
    snprintf(announced, sizeof(announced), "%s", settings.name);
    edge = settings.short_edge;
    char id[13], width[8];
    snprintf(id, sizeof(id), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(width, sizeof(width), "%d", edge);
    mdns_txt_item_t text[] = {
        {"ver", "1"}, {"name", announced}, {"id", id}, {"maxW", width}, {"maxH", width}, {"maxFps", "30"}, {"codecs", "h264"}, {"audio", "bt"},
    };
    mdns_instance_name_set(announced);
    if (first) {
        mdns_service_add(announced, "_mycasting", "_tcp", MIRROR_TCP_PORT, text, sizeof(text) / sizeof(text[0]));
        mdns_service_add(announced, "_http", "_tcp", 80, NULL, 0);
    } else {
        mdns_service_instance_name_set("_mycasting", "_tcp", announced);
        mdns_service_instance_name_set("_http", "_tcp", announced);
        mdns_service_txt_set("_mycasting", "_tcp", text, sizeof(text) / sizeof(text[0]));
    }
}

void app_main(void)
{
    char name[sizeof(settings.name)];
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    esp_efuse_mac_get_default(mac);
    snprintf(name, sizeof(name), "P4 Cast %02X%02X", mac[4], mac[5]);
    settings_load(name);
    ESP_ERROR_CHECK(board_init());
    board_audio_volume(settings.volume);
    screen_init();
    board_lock(0);
    ui_start();
    board_unlock();
    browser_prepare();

    bool online = net_start();
    art_start();
    player_start();
    if (online) {
        video_start();
        dlna_start(dlna_self);
        browser_start();
        if (mdns_init() == ESP_OK) {
            mdns_hostname_set("p4-cast");
            airplay_start();
        } else {
            online = false;
        }
    }
    ESP_LOGI(TAG, "\"%s\" started, free heap %u, PSRAM %u", settings.name, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    for (;; sys_sleep(1000)) {
        settings_store_if_changed();
        if (online) announce();
    }
}
