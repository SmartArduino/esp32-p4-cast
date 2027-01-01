#include "app.h"

#include "nvs.h"

#include <stdio.h>

settings_t settings;
static volatile bool changed;

static int number(nvs_handle_t nvs, const char *key, int fallback)
{
    uint16_t v;
    return nvs && nvs_get_u16(nvs, key, &v) == ESP_OK ? v : fallback;
}

void settings_load(const char *default_name)
{
    nvs_handle_t nvs = 0;
    size_t size = sizeof(settings.name);
    if (nvs_open("cast", NVS_READONLY, &nvs) != ESP_OK) nvs = 0;
    if (!nvs || nvs_get_str(nvs, "name", settings.name, &size) != ESP_OK || !settings.name[0]) {
        snprintf(settings.name, sizeof(settings.name), "%s", default_name);
    }
    settings.english = number(nvs, "english", 0);
    settings.flipped = number(nvs, "flipped", 0);
    settings.short_edge = number(nvs, "edge", 384);
    if (settings.short_edge < 160 || settings.short_edge > 480) settings.short_edge = 384;
    settings.volume = number(nvs, "volume", 50);
    if (settings.volume > 100) settings.volume = 50;
    if (nvs) nvs_close(nvs);
}

void settings_changed(void) { changed = true; }

void settings_store_if_changed(void)
{
    nvs_handle_t nvs;
    if (!changed || nvs_open("cast", NVS_READWRITE, &nvs) != ESP_OK) return;
    changed = false;
    nvs_set_str(nvs, "name", settings.name);
    nvs_set_u16(nvs, "english", settings.english);
    nvs_set_u16(nvs, "flipped", settings.flipped);
    nvs_set_u16(nvs, "edge", (uint16_t)settings.short_edge);
    nvs_set_u16(nvs, "volume", (uint16_t)settings.volume);
    nvs_commit(nvs);
    nvs_close(nvs);
}
