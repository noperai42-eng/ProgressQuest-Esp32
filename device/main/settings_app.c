#include "settings_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"

#include <stdint.h>
#include <stdio.h>

static const char *TAG = "settings";

static int s_active = 0;

static lv_obj_t *s_layer;
static lv_obj_t *s_title_lab;
static lv_obj_t *s_vol_val_lab;
static lv_obj_t *s_bright_val_lab;
static lv_obj_t *s_hint_lab;

/* Interaktive Buttons direkt auf Root-Screen (nur LV_EVENT_PRESSED) */
static lv_obj_t *s_lang_btn;
static lv_obj_t *s_music_btn;
static lv_obj_t *s_snd_btn;
static lv_obj_t *s_vol_down_btn;
static lv_obj_t *s_vol_up_btn;
static lv_obj_t *s_bright_down_btn;
static lv_obj_t *s_bright_up_btn;

static void render_settings(void) {
    if (!s_layer) {
        return;
    }

    lv_label_set_text(s_title_lab, app_tr("Einstellungen", "Settings"));

    app_set_btn_text(s_lang_btn, app_tr("Sprache: Deutsch", "Language: English"));
    app_style_btn(s_lang_btn, 0);

    int mus_on = app_audio_is_music_enabled();
    app_set_btn_text(s_music_btn, mus_on ? app_tr("Musik: AN", "Music: ON")
                                         : app_tr("Musik: AUS", "Music: OFF"));
    app_style_btn(s_music_btn, mus_on ? 0 : 3);

    int snd_on = app_audio_is_enabled();
    app_set_btn_text(s_snd_btn, snd_on ? app_tr("Ton: AN", "Sound: ON")
                                       : app_tr("Ton: AUS", "Sound: OFF"));
    app_style_btn(s_snd_btn, snd_on ? 0 : 3);

    int vol = app_audio_get_volume();
    char vbuf[28];
    if (snd_on) {
        snprintf(vbuf, sizeof(vbuf), app_tr("Lautst.: %d%%", "Vol: %d%%"), vol);
    } else {
        snprintf(vbuf, sizeof(vbuf), "%s", app_tr("Lautst.: AUS", "Vol: OFF"));
    }
    lv_label_set_text(s_vol_val_lab, vbuf);
    app_style_btn(s_vol_down_btn, (snd_on && vol > 0) ? 0 : 3);
    app_style_btn(s_vol_up_btn, (snd_on && vol >= 100) ? 3 : 0);

    int bright = app_host_get_brightness();
    char bbuf[28];
    snprintf(bbuf, sizeof(bbuf), app_tr("Licht: %d%%", "Bright: %d%%"), bright);
    lv_label_set_text(s_bright_val_lab, bbuf);
    app_style_btn(s_bright_down_btn, (bright <= 20) ? 3 : 0);
    app_style_btn(s_bright_up_btn, (bright >= 100) ? 3 : 0);

    lv_label_set_text(s_hint_lab, app_tr("Dim: 1 Min. | Sleep: 3 Min.", "Dim: 1m | Sleep: 3m"));
}

static void on_lang_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    (void)app_lang_toggle();
    app_host_refresh_lang();
    render_settings();
}

static void on_music_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    (void)app_audio_toggle_music();
    render_settings();
}

static void on_snd_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    (void)app_audio_toggle();
    render_settings();
}

static void on_vol_btn(lv_event_t *e) {
    if (!s_active) {
        return;
    }
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    (void)app_audio_volume_step(delta);
    render_settings();
}

static void on_bright_btn(lv_event_t *e) {
    if (!s_active) {
        return;
    }
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    (void)app_host_step_brightness(delta);
    render_settings();
}

static void set_controls_hidden(int hide) {
    app_set_hidden(s_lang_btn, hide);
    app_set_hidden(s_music_btn, hide);
    app_set_hidden(s_snd_btn, hide);
    app_set_hidden(s_vol_down_btn, hide);
    app_set_hidden(s_vol_up_btn, hide);
    app_set_hidden(s_bright_down_btn, hide);
    app_set_hidden(s_bright_up_btn, hide);
}

static void settings_init(const AppHostCtx *ctx) {
    s_active = 0;

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(14, 12, 20), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *hdr = app_make_chip(s_layer, 1);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 52);
    s_title_lab = lv_label_create(hdr);
    lv_obj_set_style_text_font(s_title_lab, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_title_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_center(s_title_lab);

    /* Sprache */
    s_lang_btn = app_make_btn(ctx->scr, "Sprache: Deutsch", on_lang_btn, NULL);
    lv_obj_set_size(s_lang_btn, 264, 44);
    lv_obj_align(s_lang_btn, LV_ALIGN_TOP_MID, 0, 98);
    lv_obj_set_ext_click_area(s_lang_btn, 6);
    app_set_hidden(s_lang_btn, 1);

    /* Musik & Ton (nebeneinander) */
    s_music_btn = app_make_btn(ctx->scr, "Musik: AN", on_music_btn, NULL);
    lv_obj_set_size(s_music_btn, 134, 44);
    lv_obj_align(s_music_btn, LV_ALIGN_TOP_MID, -71, 154);
    lv_obj_set_ext_click_area(s_music_btn, 3);
    app_set_hidden(s_music_btn, 1);

    s_snd_btn = app_make_btn(ctx->scr, "Ton: AN", on_snd_btn, NULL);
    lv_obj_set_size(s_snd_btn, 134, 44);
    lv_obj_align(s_snd_btn, LV_ALIGN_TOP_MID, 71, 154);
    lv_obj_set_ext_click_area(s_snd_btn, 3);
    app_set_hidden(s_snd_btn, 1);

    /* Lautstaerke */
    s_vol_down_btn = app_make_btn(ctx->scr, "-", on_vol_btn, (void *)(intptr_t)-20);
    lv_obj_set_size(s_vol_down_btn, 54, 44);
    lv_obj_align(s_vol_down_btn, LV_ALIGN_TOP_MID, -106, 214);
    lv_obj_set_ext_click_area(s_vol_down_btn, 6);
    {
        lv_obj_t *lab = lv_obj_get_child(s_vol_down_btn, 0);
        if (lab) lv_obj_set_style_text_font(lab, &lv_font_montserrat_20, 0);
    }
    app_set_hidden(s_vol_down_btn, 1);

    lv_obj_t *vol_chip = app_make_chip(s_layer, 1);
    lv_obj_set_size(vol_chip, 146, 44);
    lv_obj_set_style_pad_all(vol_chip, 0, 0);
    lv_obj_align(vol_chip, LV_ALIGN_TOP_MID, 0, 214);
    s_vol_val_lab = lv_label_create(vol_chip);
    lv_obj_set_style_text_font(s_vol_val_lab, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_vol_val_lab, lv_color_make(248, 238, 214), 0);
    lv_obj_center(s_vol_val_lab);

    s_vol_up_btn = app_make_btn(ctx->scr, "+", on_vol_btn, (void *)(intptr_t)20);
    lv_obj_set_size(s_vol_up_btn, 54, 44);
    lv_obj_align(s_vol_up_btn, LV_ALIGN_TOP_MID, 106, 214);
    lv_obj_set_ext_click_area(s_vol_up_btn, 6);
    {
        lv_obj_t *lab = lv_obj_get_child(s_vol_up_btn, 0);
        if (lab) lv_obj_set_style_text_font(lab, &lv_font_montserrat_20, 0);
    }
    app_set_hidden(s_vol_up_btn, 1);

    /* Display-Helligkeit */
    s_bright_down_btn = app_make_btn(ctx->scr, "-", on_bright_btn, (void *)(intptr_t)-20);
    lv_obj_set_size(s_bright_down_btn, 54, 44);
    lv_obj_align(s_bright_down_btn, LV_ALIGN_TOP_MID, -106, 274);
    lv_obj_set_ext_click_area(s_bright_down_btn, 6);
    {
        lv_obj_t *lab = lv_obj_get_child(s_bright_down_btn, 0);
        if (lab) lv_obj_set_style_text_font(lab, &lv_font_montserrat_20, 0);
    }
    app_set_hidden(s_bright_down_btn, 1);

    lv_obj_t *br_chip = app_make_chip(s_layer, 1);
    lv_obj_set_size(br_chip, 146, 44);
    lv_obj_set_style_pad_all(br_chip, 0, 0);
    lv_obj_align(br_chip, LV_ALIGN_TOP_MID, 0, 274);
    s_bright_val_lab = lv_label_create(br_chip);
    lv_obj_set_style_text_font(s_bright_val_lab, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_bright_val_lab, lv_color_make(248, 238, 214), 0);
    lv_obj_center(s_bright_val_lab);

    s_bright_up_btn = app_make_btn(ctx->scr, "+", on_bright_btn, (void *)(intptr_t)20);
    lv_obj_set_size(s_bright_up_btn, 54, 44);
    lv_obj_align(s_bright_up_btn, LV_ALIGN_TOP_MID, 106, 274);
    lv_obj_set_ext_click_area(s_bright_up_btn, 6);
    {
        lv_obj_t *lab = lv_obj_get_child(s_bright_up_btn, 0);
        if (lab) lv_obj_set_style_text_font(lab, &lv_font_montserrat_20, 0);
    }
    app_set_hidden(s_bright_up_btn, 1);

    /* Status-Hinweis */
    lv_obj_t *hint_chip = app_make_chip(s_layer, 0);
    lv_obj_align(hint_chip, LV_ALIGN_TOP_MID, 0, 336);
    s_hint_lab = lv_label_create(hint_chip);
    lv_obj_set_style_text_font(s_hint_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hint_lab, lv_color_make(198, 186, 162), 0);
    lv_obj_center(s_hint_lab);
}

static void settings_enter(void) {
    s_active = 1;
    app_set_hidden(s_layer, 0);
    set_controls_hidden(0);
    render_settings();
    ESP_LOGI(TAG, "Einstellungen aktiv (Vol=%d%%, Licht=%d%%, Sprache=%s)",
             app_audio_get_volume(), app_host_get_brightness(),
             app_lang_is_en() ? "EN" : "DE");
}

static void settings_leave(void) {
    s_active = 0;
    app_set_hidden(s_layer, 1);
    set_controls_hidden(1);
}

const AppDesc k_settings_app = {
    .id = "settings",
    .title_de = "Einstellungen",
    .title_en = "Settings",
    .subtitle_de = "Sprache, Ton & Licht",
    .subtitle_en = "Lang, Audio & Display",
    .accent = 0,
    .init = settings_init,
    .enter = settings_enter,
    .leave = settings_leave,
    .on_side_key = NULL,
    .tick = NULL,
};
