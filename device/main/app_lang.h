#pragma once

typedef enum {
    APP_LANG_DE = 0,
    APP_LANG_EN = 1
} AppLang;

/* Laedt die gespeicherte Sprache aus NVS (Standard: Deutsch). */
void app_lang_init(void);

AppLang app_lang_get(void);
int app_lang_is_en(void);

/* Setzt die Sprache und speichert sie dauerhaft in NVS. */
void app_lang_set(AppLang lang);
AppLang app_lang_toggle(void);

/* Waehlt je nach aktiver Sprache den deutschen oder englischen Text. */
static inline const char *app_tr(const char *de, const char *en) {
    return app_lang_is_en() ? en : de;
}
