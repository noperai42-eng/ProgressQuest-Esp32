#include "app_lang.h"

#include "esp_log.h"
#include "nvs.h"

#include <stdint.h>

static const char *TAG = "app_lang";
static const char *NVS_NS = "pocket_cfg";
static const char *NVS_KEY = "lang";

static AppLang s_lang = APP_LANG_DE;

void app_lang_init(void) {
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err == ESP_OK) {
        uint8_t val = 0;
        if (nvs_get_u8(h, NVS_KEY, &val) == ESP_OK && val <= (uint8_t)APP_LANG_EN) {
            s_lang = (AppLang)val;
        }
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Sprache geladen: %s", (s_lang == APP_LANG_EN) ? "EN" : "DE");
}

AppLang app_lang_get(void) {
    return s_lang;
}

int app_lang_is_en(void) {
    return s_lang == APP_LANG_EN;
}

void app_lang_set(AppLang lang) {
    AppLang next = (lang == APP_LANG_EN) ? APP_LANG_EN : APP_LANG_DE;
    s_lang = next;

    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        (void)nvs_set_u8(h, NVS_KEY, (uint8_t)s_lang);
        (void)nvs_commit(h);
        nvs_close(h);
    } else {
        ESP_LOGW(TAG, "NVS-Speichern fehlgeschlagen (%d)", (int)err);
    }
    ESP_LOGI(TAG, "Sprache gesetzt: %s", (s_lang == APP_LANG_EN) ? "EN" : "DE");
}

AppLang app_lang_toggle(void) {
    app_lang_set((s_lang == APP_LANG_DE) ? APP_LANG_EN : APP_LANG_DE);
    return s_lang;
}
