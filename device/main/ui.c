#include "ui.h"

#include "app_audio.h"
#include "app_host.h"
#include "app_lang.h"
#include "art.h"
#include "bsp/display.h"
#include "dice_app.h"
#include "driver/gpio.h"
#include "dungeon_app.h"
#include "esp_log.h"
#include "highscores.h"
#include "alchemy_app.h"
#include "archery_app.h"
#include "caravan_app.h"
#include "dodger_app.h"
#include "forge_app.h"
#include "insult_duel_app.h"
#include "tavern_app.h"
#include "kaiser_app.h"
#include "lemmings_app.h"
#include "lockpick_app.h"
#include "lvgl.h"
#include "magic8_app.h"
#include "maze_app.h"
#include "nvs.h"
#include "pmic_axp2101.h"
#include "shufflepuck_app.h"
#include "tilt_pong_app.h"

#include <stdint.h>
#include <stdio.h>

static const char *TAG = "launcher";

/* Erweiterbare App-Liste: neue Apps einfach als Eintrag hier registrieren */
static const AppDesc *const k_apps[] = {
    &k_dungeon_app,
    &k_dice_app,
    &k_magic8_app,
    &k_maze_app,
    &k_lockpick_app,
    &k_kaiser_app,
    &k_shufflepuck_app,
    &k_insult_duel_app,
    &k_lemmings_app,
    &k_tilt_pong_app,
    &k_forge_app,
    &k_alchemy_app,
    &k_caravan_app,
    &k_tavern_app,
    &k_archery_app,
    &k_dodger_app,
};

#define APP_COUNT ((int)(sizeof(k_apps) / sizeof(k_apps[0])))

static const AppBgmTrack k_app_bgm[APP_COUNT] = {
    APP_BGM_DUNGEON,
    APP_BGM_DICE,
    APP_BGM_MAGIC8,
    APP_BGM_MAZE,
    APP_BGM_LOCKPICK,
    APP_BGM_KAISER,
    APP_BGM_PUCK,
    APP_BGM_DUEL,
    APP_BGM_GOBLINS,
    APP_BGM_TILTPONG,
    APP_BGM_FORGE,
    APP_BGM_ALCHEMY,
    APP_BGM_CARAVAN,
    APP_BGM_TAVERN,
    APP_BGM_ARCHERY,
    APP_BGM_DODGER,
};

static const char *const k_app_nvs[APP_COUNT] = {
    NULL,            /* dungeon */
    NULL,            /* dice */
    NULL,            /* magic8 */
    "pocket_maze",   /* maze */
    "pocket_lock",   /* lockpick */
    "pocket_kaiser", /* kaiser */
    "pocket_puck",   /* shufflepuck */
    "pocket_duel",   /* insult_duel */
    "pocket_goblin", /* lemmings */
    "pocket_tpong",  /* tilt_pong (Schild-Duell) */
    "pocket_forge",  /* forge */
    "pocket_alch",   /* alchemy */
    "pocket_carav",  /* caravan */
    "pocket_tavern", /* tavern */
    "pocket_arch",   /* archery */
    "pocket_dodge",  /* dodger */
};

static int app_has_nvs_data(int idx) {
    if (idx < 0 || idx >= APP_COUNT || !k_app_nvs[idx]) {
        return 0;
    }
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find("nvs", k_app_nvs[idx], NVS_TYPE_ANY, &it);
    if (err == ESP_OK && it != NULL) {
        nvs_release_iterator(it);
        return 1;
    }
    return 0;
}
#define CAROUSEL_SLOTS       3   /* 0=links, 1=mitte, 2=rechts */
#define CAROUSEL_CARD_W      248
#define CAROUSEL_CARD_H      136
#define CAROUSEL_CARD_Y      122
#define CAROUSEL_SPACING     272
#define CAROUSEL_SWIPE_PX    38
#define CAROUSEL_TAP_PX      20
#define CAROUSEL_ANIM_MS     125
#define CAROUSEL_SNAP_CAP_PX 140
#define BOOT_HOLD_TICKS 10 /* 10 * 80ms = ~800ms langes Druecken fuer Zurueck */

#define SCREEN_DIM_MS      60000u
#define SCREEN_OFF_MS      180000u
#define BRIGHTNESS_ACTIVE  100
#define BRIGHTNESS_DIM     20
#define BRIGHTNESS_OFF     0
#define BAT_POLL_TICKS     25 /* 25 * 80ms = 2.0s */

typedef enum {
    PWR_ON = 0,
    PWR_DIM = 1,
    PWR_OFF = 2
} ScreenPwrState;

static AppHostCtx s_ctx;
static int s_active_app = -1; /* -1 = Hauptmenue */
static int s_cur_app = 0;     /* Fokussierte App in der Mitte */
static int s_armed_app = -1;  /* -1 = neutral, == s_cur_app = gold/startbereit */
static int32_t s_carousel_x = 0;
static int s_dragging = 0;
static int32_t s_drag_start_x = 0;
static int32_t s_drag_start_y = 0;
static int32_t s_drag_max_move = 0;

/* Launcher-UI (Karussell in s_home_layer fuer sauberes rundes Clipping) */
static lv_obj_t *s_home_layer;
static lv_obj_t *s_home_bg;
static lv_obj_t *s_home_title_chip;
static lv_obj_t *s_home_sub_chip;
static lv_obj_t *s_home_sub_lab;
static lv_obj_t *s_card[CAROUSEL_SLOTS];
static lv_obj_t *s_card_idx_lab[CAROUSEL_SLOTS];
static lv_obj_t *s_card_title_lab[CAROUSEL_SLOTS];
static lv_obj_t *s_card_sub_lab[CAROUSEL_SLOTS];
static lv_obj_t *s_card_hint_lab[CAROUSEL_SLOTS];
static lv_obj_t *s_dots[APP_COUNT];
static lv_obj_t *s_carousel_hit;
static lv_obj_t *s_lang_btn;
static lv_obj_t *s_music_btn;
static lv_obj_t *s_snd_btn;
static lv_obj_t *s_vol_down_btn;
static lv_obj_t *s_vol_up_btn;
static lv_obj_t *s_reset_saves_btn;

/* Sicherheits-Modal fuer Spielstaende-Reset */
static int s_reset_modal_open = 0;
static lv_obj_t *s_reset_box;
static lv_obj_t *s_reset_title_lab;
static lv_obj_t *s_reset_body_lab;
static lv_obj_t *s_reset_yes_btn;
static lv_obj_t *s_reset_no_btn;

/* Globaler Zurueck-Button fuer aktive Apps */
static lv_obj_t *s_back_btn;

/* Globale Akku-Anzeige (Pill auf Root-Screen) */
static lv_obj_t *s_bat_pill;
static lv_obj_t *s_bat_body;
static lv_obj_t *s_bat_nub;
static lv_obj_t *s_bat_fill;
static lv_obj_t *s_bat_lab;
static int s_bat_poll_ticks = 0;

/* Display-Ruhezustand & Touch-Wake-Overlay */
static lv_obj_t *s_wake_overlay;
static ScreenPwrState s_pwr_state = PWR_ON;

/* Host-Timer & BOOT-Longpress-Erkennung */
static lv_timer_t *s_host_tm;
static int s_boot_hold_ticks = 0;
static int s_boot_hold_fired = 0;

/* ============================================================================
 * GEMEINSAME UI-HELFER (app_host.h)
 * ========================================================================== */

void app_set_hidden(lv_obj_t *o, int hide) {
    if (o) {
        lv_obj_set_hidden(o, hide ? true : false);
    }
}

void app_set_img(lv_obj_t *o, const lv_image_dsc_t *src, int show) {
    if (!o) {
        return;
    }
    if (src && show) {
        lv_image_set_src(o, src);
        lv_obj_set_hidden(o, false);
    } else {
        lv_obj_set_hidden(o, true);
    }
}

void app_set_btn_text(lv_obj_t *btn, const char *txt) {
    if (!btn) {
        return;
    }
    lv_obj_t *lab = lv_obj_get_child(btn, 0);
    if (lab) {
        lv_label_set_text(lab, txt);
    }
}

void app_style_btn(lv_obj_t *b, int accent) {
    /* accent: 0=Standard, 1=Gold/Aktiv, 2=Rot/Boss, 3=Deaktiviert */
    lv_color_t bg = lv_color_make(20, 16, 22);
    lv_color_t bd = lv_color_make(190, 160, 96);
    if (accent == 1) {
        bg = lv_color_make(94, 66, 32);
        bd = lv_color_make(255, 218, 128);
    } else if (accent == 2) {
        bg = lv_color_make(108, 28, 28);
        bd = lv_color_make(255, 130, 110);
    } else if (accent == 3) {
        bg = lv_color_make(24, 22, 26);
        bd = lv_color_make(84, 78, 72);
    }
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_border_color(b, bd, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_pad_all(b, 4, 0);
}

lv_obj_t *app_make_layer(lv_obj_t *parent) {
    lv_obj_t *layer = lv_obj_create(parent);
    lv_obj_set_size(layer, 466, 466);
    lv_obj_center(layer);
    lv_obj_set_style_bg_opa(layer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(layer, 0, 0);
    lv_obj_set_style_pad_all(layer, 0, 0);
    lv_obj_set_style_radius(layer, 0, 0);
    lv_obj_set_scrollable(layer, false);
    lv_obj_set_clickable(layer, false);
    lv_obj_set_hidden(layer, true);
    return layer;
}

lv_obj_t *app_make_chip(lv_obj_t *parent, int border) {
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_style_bg_color(c, lv_color_make(10, 8, 14), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_90, 0);
    lv_obj_set_style_radius(c, 12, 0);
    lv_obj_set_style_border_color(c, lv_color_make(190, 160, 96), 0);
    lv_obj_set_style_border_width(c, border ? 1 : 0, 0);
    lv_obj_set_style_pad_hor(c, 12, 0);
    lv_obj_set_style_pad_ver(c, 5, 0);
    lv_obj_set_scrollable(c, false);
    lv_obj_set_clickable(c, false);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    return c;
}

lv_obj_t *app_make_btn(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, void *ud) {
    lv_obj_t *b = lv_button_create(parent);
    app_style_btn(b, 0);
    lv_obj_set_clickable(b, true);
    lv_obj_set_scrollable(b, false);
    /* Immer LV_EVENT_PRESSED + grosszuegige Touch-Flaeche fuer rundes Display */
    lv_obj_set_ext_click_area(b, 14);
    lv_obj_t *lab = lv_label_create(b);
    lv_label_set_text(lab, txt);
    lv_obj_set_style_text_color(lab, lv_color_make(255, 244, 220), 0);
    lv_obj_set_style_text_font(lab, &lv_font_montserrat_16, 0);
    lv_obj_set_clickable(lab, false);
    lv_obj_center(lab);
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_PRESSED, ud);
    }
    return b;
}

/* ============================================================================
 * AKKU-UI & DISPLAY-ENERGIEZUSTAND
 * ========================================================================== */

static void update_battery_ui(void) {
    if (!s_bat_pill || !s_bat_lab || !s_bat_fill || !s_bat_body || !s_bat_nub) {
        return;
    }

    PmicBatteryInfo info = {0};
    if (!pmic_axp2101_ready() || !pmic_axp2101_read(&info)) {
        lv_color_t grey = lv_color_make(148, 142, 152);
        app_set_hidden(s_bat_fill, 1);
        lv_obj_set_style_border_color(s_bat_pill, grey, 0);
        lv_obj_set_style_border_color(s_bat_body, grey, 0);
        lv_obj_set_style_bg_color(s_bat_nub, grey, 0);
        lv_obj_set_style_text_color(s_bat_lab, grey, 0);
        lv_label_set_text(s_bat_lab, "--%");
        return;
    }

    if (!info.bat_present) {
        lv_color_t usb_col = lv_color_make(160, 200, 220);
        app_set_hidden(s_bat_fill, 1);
        lv_obj_set_style_border_color(s_bat_pill, usb_col, 0);
        lv_obj_set_style_border_color(s_bat_body, usb_col, 0);
        lv_obj_set_style_bg_color(s_bat_nub, usb_col, 0);
        lv_obj_set_style_text_color(s_bat_lab, usb_col, 0);
        lv_label_set_text(s_bat_lab, "USB");
        return;
    }

    int pct = info.percent;
    if (pct < 0) {
        pct = 0;
    } else if (pct > 100) {
        pct = 100;
    }

    int fill_w = (pct * 14 + 50) / 100;
    if (pct > 0 && fill_w < 1) {
        fill_w = 1;
    }
    if (fill_w > 14) {
        fill_w = 14;
    }

    lv_color_t fill_col;
    lv_color_t frame_col = lv_color_make(190, 160, 96);
    lv_color_t txt_col = lv_color_make(240, 232, 212);

    if (info.charging) {
        fill_col = lv_color_make(96, 224, 255);
        frame_col = fill_col;
        txt_col = fill_col;
    } else if (pct > 50) {
        fill_col = lv_color_make(96, 214, 118);
    } else if (pct > 20) {
        fill_col = lv_color_make(255, 196, 72);
    } else {
        fill_col = lv_color_make(240, 76, 76);
        frame_col = fill_col;
        txt_col = fill_col;
    }

    lv_obj_set_width(s_bat_fill, fill_w);
    lv_obj_set_style_bg_color(s_bat_fill, fill_col, 0);
    app_set_hidden(s_bat_fill, fill_w <= 0);
    lv_obj_set_style_border_color(s_bat_pill, frame_col, 0);
    lv_obj_set_style_border_color(s_bat_body, frame_col, 0);
    lv_obj_set_style_bg_color(s_bat_nub, frame_col, 0);
    lv_obj_set_style_text_color(s_bat_lab, txt_col, 0);

    char buf[12];
    if (info.charging && pct < 100) {
        snprintf(buf, sizeof(buf), "%d%%+", pct);
    } else {
        snprintf(buf, sizeof(buf), "%d%%", pct);
    }
    lv_label_set_text(s_bat_lab, buf);
}

static void screen_set_state(ScreenPwrState next) {
    if (next == s_pwr_state) {
        return;
    }
    ScreenPwrState prev = s_pwr_state;
    s_pwr_state = next;

    if (next == PWR_ON) {
        app_set_hidden(s_wake_overlay, 1);
        (void)bsp_display_brightness_set(BRIGHTNESS_ACTIVE);
        s_boot_hold_ticks = 0;
        s_boot_hold_fired = 0;
        if (prev == PWR_OFF) {
            update_battery_ui();
            s_bat_poll_ticks = 0;
            app_audio_set_music(1);
        }
        app_audio_set_music_duck(100);
        ESP_LOGI(TAG, "Display: ON (%d%%)", BRIGHTNESS_ACTIVE);
    } else if (next == PWR_DIM) {
        app_set_hidden(s_wake_overlay, 1);
        (void)bsp_display_brightness_set(BRIGHTNESS_DIM);
        app_audio_set_music_duck(28);
        ESP_LOGI(TAG, "Display: DIM (%d%%)", BRIGHTNESS_DIM);
    } else {
        app_audio_set_music(0);
        app_set_hidden(s_wake_overlay, 0);
        if (s_wake_overlay) {
            lv_obj_move_foreground(s_wake_overlay);
        }
        (void)bsp_display_brightness_set(BRIGHTNESS_OFF);
        s_boot_hold_ticks = 0;
        s_boot_hold_fired = 0;
        ESP_LOGI(TAG, "Display: OFF");
    }
}

void app_host_notify_activity(void) {
    lv_display_t *disp = lv_display_get_default();
    if (disp) {
        lv_display_trigger_activity(disp);
    }
    if (s_pwr_state == PWR_DIM) {
        screen_set_state(PWR_ON);
    }
}

void app_host_wake_from_sleep(void) {
    lv_display_t *disp = lv_display_get_default();
    if (disp) {
        lv_display_trigger_activity(disp);
    }
    screen_set_state(PWR_ON);
}

int app_host_is_screen_off(void) {
    return (s_pwr_state == PWR_OFF) ? 1 : 0;
}

static void on_wake_overlay_press(lv_event_t *e) {
    (void)e;
    lv_display_t *disp = lv_display_get_default();
    if (disp) {
        lv_display_trigger_activity(disp);
    }
    screen_set_state(PWR_ON);
}

/* ============================================================================
 * LAUNCHER-KARUSSELL, LOGIK & NAVIGATION
 * ========================================================================== */

static int wrap_app_idx(int idx) {
    if (APP_COUNT <= 0) {
        return 0;
    }
    int r = idx % APP_COUNT;
    return (r < 0) ? (r + APP_COUNT) : r;
}

static void position_carousel_cards(void) {
    if (!s_card[0] || !s_card[1] || !s_card[2]) {
        return;
    }
    lv_obj_align(s_card[0], LV_ALIGN_TOP_MID, -CAROUSEL_SPACING + (int)s_carousel_x, CAROUSEL_CARD_Y);
    lv_obj_align(s_card[1], LV_ALIGN_TOP_MID, (int)s_carousel_x, CAROUSEL_CARD_Y);
    lv_obj_align(s_card[2], LV_ALIGN_TOP_MID, CAROUSEL_SPACING + (int)s_carousel_x, CAROUSEL_CARD_Y);
}

static void carousel_anim_exec(void *var, int32_t v) {
    *(int32_t *)var = v;
    position_carousel_cards();
}

static void animate_carousel_from(int32_t from_x, uint32_t dur_ms) {
    lv_anim_delete(&s_carousel_x, carousel_anim_exec);
    if (from_x > CAROUSEL_SNAP_CAP_PX) {
        from_x = CAROUSEL_SNAP_CAP_PX;
    } else if (from_x < -CAROUSEL_SNAP_CAP_PX) {
        from_x = -CAROUSEL_SNAP_CAP_PX;
    }
    s_carousel_x = from_x;
    position_carousel_cards();
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_carousel_x);
    lv_anim_set_values(&a, from_x, 0);
    lv_anim_set_duration(&a, dur_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, carousel_anim_exec);
    lv_anim_start(&a);
}

static void render_launcher(void) {
    int in_home = (s_active_app < 0);
    s_cur_app = wrap_app_idx(s_cur_app);
    int show_home_ctrl = in_home && !s_reset_modal_open;
    int has_save = app_has_nvs_data(s_cur_app);
    app_set_hidden(s_home_layer, !in_home);
    app_set_hidden(s_carousel_hit, !show_home_ctrl);
    app_set_hidden(s_lang_btn, !show_home_ctrl);
    app_set_hidden(s_music_btn, !show_home_ctrl);
    app_set_hidden(s_snd_btn, !show_home_ctrl);
    app_set_hidden(s_vol_down_btn, !show_home_ctrl);
    app_set_hidden(s_vol_up_btn, !show_home_ctrl);
    app_set_hidden(s_reset_saves_btn, !(show_home_ctrl && has_save));
    app_set_hidden(s_reset_box, !(in_home && s_reset_modal_open));
    app_set_hidden(s_reset_yes_btn, !(in_home && s_reset_modal_open));
    app_set_hidden(s_reset_no_btn, !(in_home && s_reset_modal_open));
    app_set_hidden(s_back_btn, in_home);

    if (in_home) {
        lv_obj_align(s_bat_pill, LV_ALIGN_TOP_MID, 0, 12);
    } else {
        lv_obj_set_size(s_back_btn, 74, 24);
        lv_obj_align(s_back_btn, LV_ALIGN_TOP_MID, -36, 20);
        lv_obj_align(s_bat_pill, LV_ALIGN_TOP_MID, 40, 20);
    }

    /* Alle Texte an die globale Sprache anpassen */
    lv_label_set_text(s_home_sub_lab, app_tr("Hauptmenue", "Main Menu"));
    app_set_btn_text(s_back_btn, app_tr("< Menue", "< Menu"));
    app_set_btn_text(s_lang_btn, app_tr("Sprache: DE", "Lang: EN"));
    app_style_btn(s_lang_btn, 0);

    int mus_on = app_audio_is_music_enabled();
    app_set_btn_text(s_music_btn, mus_on ? app_tr("Musik: AN", "Music: ON")
                                         : app_tr("Musik: AUS", "Music: OFF"));
    app_style_btn(s_music_btn, mus_on ? 0 : 3);

    int snd_on = app_audio_is_enabled();
    int vol = app_audio_get_volume();
    char sbuf[24];
    if (snd_on) {
        snprintf(sbuf, sizeof(sbuf), app_tr("Ton: %d%%", "Vol: %d%%"), vol);
    } else {
        snprintf(sbuf, sizeof(sbuf), "%s", app_tr("Ton: AUS", "Vol: OFF"));
    }
    app_set_btn_text(s_snd_btn, sbuf);
    app_style_btn(s_snd_btn, snd_on ? 0 : 3);
    app_style_btn(s_vol_down_btn, (snd_on && vol > 0) ? 0 : 3);
    app_style_btn(s_vol_up_btn, (snd_on && vol >= 100) ? 3 : 0);
    app_set_btn_text(s_reset_saves_btn, app_tr("Reset", "Reset"));
    app_style_btn(s_reset_saves_btn, 0);

    if (in_home && s_reset_modal_open) {
        const AppDesc *cur_app = k_apps[s_cur_app];
        char rbuf[128];
        lv_label_set_text(s_reset_title_lab, app_tr("Spielstand loeschen?", "Reset game data?"));
        snprintf(rbuf, sizeof(rbuf),
                 app_tr("Highscore & Spielstand von\n%s loeschen?",
                        "Erase high score & save for\n%s?"),
                 app_tr(cur_app->title_de, cur_app->title_en));
        lv_label_set_text(s_reset_body_lab, rbuf);
        app_set_btn_text(s_reset_yes_btn, app_tr("Ja", "Yes"));
        app_set_btn_text(s_reset_no_btn, app_tr("Nein", "No"));
        lv_obj_move_foreground(s_reset_box);
        lv_obj_move_foreground(s_reset_yes_btn);
        lv_obj_move_foreground(s_reset_no_btn);
    }

    if (in_home) {
        s_cur_app = wrap_app_idx(s_cur_app);
        int indices[CAROUSEL_SLOTS] = {
            wrap_app_idx(s_cur_app - 1),
            s_cur_app,
            wrap_app_idx(s_cur_app + 1),
        };
        int armed = (s_armed_app == s_cur_app) ? 1 : 0;

        for (int slot = 0; slot < CAROUSEL_SLOTS; slot++) {
            const AppDesc *app = k_apps[indices[slot]];
            lv_label_set_text(s_card_title_lab[slot], app_tr(app->title_de, app->title_en));
            lv_label_set_text(s_card_sub_lab[slot], app_tr(app->subtitle_de, app->subtitle_en));

            if (slot == 1) {
                char idxbuf[24];
                snprintf(idxbuf, sizeof(idxbuf), "%d / %d", s_cur_app + 1, APP_COUNT);
                lv_label_set_text(s_card_idx_lab[slot], idxbuf);
                lv_label_set_text(s_card_hint_lab[slot],
                                  armed ? app_tr(">> Nochmal = START <<", ">> Tap again = START <<")
                                        : app_tr("Tippen = Auswaehlen", "Tap = Select"));

                if (armed) {
                    lv_obj_set_style_bg_color(s_card[slot], lv_color_make(96, 68, 26), 0);
                    lv_obj_set_style_bg_opa(s_card[slot], LV_OPA_COVER, 0);
                    lv_obj_set_style_border_color(s_card[slot], lv_color_make(255, 218, 108), 0);
                    lv_obj_set_style_border_width(s_card[slot], 3, 0);
                    lv_obj_set_style_text_color(s_card_idx_lab[slot], lv_color_make(255, 232, 160), 0);
                    lv_obj_set_style_text_color(s_card_title_lab[slot], lv_color_make(255, 246, 200), 0);
                    lv_obj_set_style_text_color(s_card_sub_lab[slot], lv_color_make(244, 226, 178), 0);
                    lv_obj_set_style_text_color(s_card_hint_lab[slot], lv_color_make(255, 222, 118), 0);
                } else {
                    lv_obj_set_style_bg_color(s_card[slot], lv_color_make(22, 18, 28), 0);
                    lv_obj_set_style_bg_opa(s_card[slot], LV_OPA_COVER, 0);
                    lv_obj_set_style_border_color(s_card[slot], lv_color_make(176, 148, 92), 0);
                    lv_obj_set_style_border_width(s_card[slot], 2, 0);
                    lv_obj_set_style_text_color(s_card_idx_lab[slot], lv_color_make(184, 166, 134), 0);
                    lv_obj_set_style_text_color(s_card_title_lab[slot], lv_color_make(250, 238, 206), 0);
                    lv_obj_set_style_text_color(s_card_sub_lab[slot], lv_color_make(208, 196, 174), 0);
                    lv_obj_set_style_text_color(s_card_hint_lab[slot], lv_color_make(172, 158, 132), 0);
                }
            }
        }

        position_carousel_cards();

        /* Seiten-Indikator-Punkte neu positionieren und faerben */
        int step_dot = (APP_COUNT > 12) ? 12 : ((APP_COUNT > 9) ? 14 : ((APP_COUNT > 7) ? 16 : 18));
        int act_w = (APP_COUNT > 12) ? 14 : 18;
        int act_h = (APP_COUNT > 12) ? 7 : 8;
        int inact_sz = (APP_COUNT > 12) ? 6 : 8;
        int total_w = (APP_COUNT - 1) * step_dot + act_w;
        int start_x = -total_w / 2 + act_w / 2;
        for (int i = 0; i < APP_COUNT; i++) {
            int active = (i == s_cur_app);
            if (active) {
                lv_obj_set_size(s_dots[i], act_w, act_h);
                lv_obj_set_style_bg_color(s_dots[i],
                                          armed ? lv_color_make(255, 218, 108)
                                                : lv_color_make(224, 186, 104),
                                          0);
            } else {
                lv_obj_set_size(s_dots[i], inact_sz, inact_sz);
                lv_obj_set_style_bg_color(s_dots[i], lv_color_make(92, 80, 68), 0);
            }
            lv_obj_align(s_dots[i], LV_ALIGN_TOP_MID, start_x + i * step_dot, 276);
        }
    }

    if (s_pwr_state != PWR_OFF) {
        lv_obj_move_foreground(s_back_btn);
        lv_obj_move_foreground(s_bat_pill);
    }
}

static void step_carousel(int delta, int arm_target) {
    if (APP_COUNT <= 1) {
        return;
    }
    s_cur_app = wrap_app_idx(s_cur_app + delta);
    s_armed_app = arm_target ? s_cur_app : -1;
    render_launcher();
    animate_carousel_from((delta > 0) ? CAROUSEL_SPACING : -CAROUSEL_SPACING, CAROUSEL_ANIM_MS);
}

static void launch_app(int idx) {
    if (idx < 0 || idx >= APP_COUNT) {
        return;
    }
    lv_anim_delete(&s_carousel_x, carousel_anim_exec);
    s_carousel_x = 0;
    s_dragging = 0;
    s_armed_app = -1;
    s_reset_modal_open = 0;
    app_audio_set_music_track(k_app_bgm[idx]);
    app_audio_set_music(1);

    if (s_active_app >= 0 && s_active_app < APP_COUNT && k_apps[s_active_app]->leave) {
        k_apps[s_active_app]->leave();
    }
    s_cur_app = idx;
    s_active_app = idx;
    render_launcher();
    if (k_apps[idx]->enter) {
        k_apps[idx]->enter();
    }
    if (s_pwr_state != PWR_OFF) {
        lv_obj_move_foreground(s_back_btn);
        lv_obj_move_foreground(s_bat_pill);
    }
    ESP_LOGI(TAG, "App gestartet: %s", k_apps[idx]->id);
}

void app_host_refresh_lang(void) {
    app_set_btn_text(s_back_btn, app_tr("< Menue", "< Menu"));
}

void app_host_return_home(void) {
    if (s_active_app < 0) {
        return;
    }
    if (s_active_app < APP_COUNT && k_apps[s_active_app]->leave) {
        k_apps[s_active_app]->leave();
    }
    hs_picker_close();
    s_active_app = -1;
    s_armed_app = -1;
    s_reset_modal_open = 0;
    s_carousel_x = 0;
    s_dragging = 0;
    render_launcher();
    if (s_pwr_state != PWR_OFF) {
        app_audio_set_music_track(APP_BGM_MENU);
        app_audio_set_music(1);
    }
    ESP_LOGI(TAG, "Zurueck im Hauptmenue");
}

/* ============================================================================
 * TOUCH-CALLBACKS & HOST-TIMER
 * ========================================================================== */

static void on_carousel_touch(lv_event_t *e) {
    if (s_active_app >= 0) {
        return;
    }
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    lv_point_t pt = {0, 0};
    if (indev) {
        lv_indev_get_point(indev, &pt);
    }

    if (code == LV_EVENT_PRESSED) {
        lv_anim_delete(&s_carousel_x, carousel_anim_exec);
        s_dragging = 1;
        s_drag_start_x = pt.x;
        s_drag_start_y = pt.y;
        s_drag_max_move = 0;
        return;
    }

    if (code == LV_EVENT_PRESSING) {
        if (!s_dragging) {
            return;
        }
        int32_t dx = pt.x - s_drag_start_x;
        int32_t dy = pt.y - s_drag_start_y;
        int32_t adx = (dx < 0) ? -dx : dx;
        int32_t ady = (dy < 0) ? -dy : dy;
        int32_t mv = (adx > ady) ? adx : ady;
        if (mv > s_drag_max_move) {
            s_drag_max_move = mv;
        }
        if (dx > 220) {
            dx = 220;
        } else if (dx < -220) {
            dx = -220;
        }
        s_carousel_x = dx;
        position_carousel_cards();
        return;
    }

    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!s_dragging) {
            return;
        }
        s_dragging = 0;

        if (s_carousel_x <= -CAROUSEL_SWIPE_PX) {
            int32_t start_off = s_carousel_x + CAROUSEL_SPACING;
            s_cur_app = wrap_app_idx(s_cur_app + 1);
            s_armed_app = -1;
            app_audio_play(APP_SFX_CLICK);
            render_launcher();
            animate_carousel_from(start_off, CAROUSEL_ANIM_MS);
            return;
        }

        if (s_carousel_x >= CAROUSEL_SWIPE_PX) {
            int32_t start_off = s_carousel_x - CAROUSEL_SPACING;
            s_cur_app = wrap_app_idx(s_cur_app - 1);
            s_armed_app = -1;
            app_audio_play(APP_SFX_CLICK);
            render_launcher();
            animate_carousel_from(start_off, CAROUSEL_ANIM_MS);
            return;
        }

        if (s_drag_max_move < CAROUSEL_TAP_PX) {
            s_carousel_x = 0;
            position_carousel_cards();

            if (s_drag_start_x < 104) {
                app_audio_play(APP_SFX_CLICK);
                step_carousel(-1, 1);
                return;
            }
            if (s_drag_start_x > 362) {
                app_audio_play(APP_SFX_CLICK);
                step_carousel(1, 1);
                return;
            }

            /* Zweistufiges Starten auf mittlerer Kachel */
            if (s_armed_app != s_cur_app) {
                s_armed_app = s_cur_app;
                app_audio_play(APP_SFX_CLICK);
                render_launcher();
            } else {
                s_armed_app = -1;
                app_audio_play(APP_SFX_CLICK);
                launch_app(s_cur_app);
            }
            return;
        }

        /* Abgebrochener Mini-Swipe: sanft zurueck zur Mitte */
        animate_carousel_from(s_carousel_x, 120);
    }
}

static void on_lang_btn(lv_event_t *e) {
    (void)e;
    if (s_active_app >= 0) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    (void)app_lang_toggle();
    render_launcher();
}

static void on_snd_btn(lv_event_t *e) {
    (void)e;
    if (s_active_app >= 0) {
        return;
    }
    (void)app_audio_toggle();
    render_launcher();
}

static void on_vol_btn(lv_event_t *e) {
    if (s_active_app >= 0) {
        return;
    }
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    (void)app_audio_volume_step(delta);
    render_launcher();
}

static void on_music_btn(lv_event_t *e) {
    (void)e;
    if (s_active_app >= 0 || s_reset_modal_open) {
        return;
    }
    (void)app_audio_toggle_music();
    render_launcher();
}

static void erase_app_save(int idx) {
    if (idx < 0 || idx >= APP_COUNT || !k_app_nvs[idx]) {
        return;
    }
    const char *ns = k_app_nvs[idx];
    nvs_handle_t h = 0;
    if (nvs_open(ns, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_erase_all(h);
        (void)nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Spielstand geloescht: %s (%s)", k_apps[idx]->id, ns);
}

static void on_reset_saves_btn(lv_event_t *e) {
    (void)e;
    if (s_active_app >= 0 || s_reset_modal_open || !app_has_nvs_data(s_cur_app)) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    s_reset_modal_open = 1;
    render_launcher();
}

static void on_reset_yes_btn(lv_event_t *e) {
    (void)e;
    if (s_active_app >= 0 || !s_reset_modal_open) {
        return;
    }
    erase_app_save(s_cur_app);
    s_reset_modal_open = 0;
    app_audio_play(APP_SFX_CLICK);
    render_launcher();
}

static void on_reset_no_btn(lv_event_t *e) {
    (void)e;
    if (s_active_app >= 0 || !s_reset_modal_open) {
        return;
    }
    s_reset_modal_open = 0;
    app_audio_play(APP_SFX_CLICK);
    render_launcher();
}

static void on_back_btn(lv_event_t *e) {
    (void)e;
    app_audio_play(APP_SFX_CLICK);
    app_host_return_home();
}

static void on_host_timer(lv_timer_t *tm) {
    (void)tm;

    if (s_pwr_state == PWR_OFF) {
        return;
    }

    lv_display_t *disp = lv_display_get_default();
    uint32_t inactive = disp ? lv_display_get_inactive_time(disp) : 0u;

    if (s_pwr_state == PWR_DIM) {
        if (inactive < SCREEN_DIM_MS) {
            screen_set_state(PWR_ON);
        } else if (inactive >= SCREEN_OFF_MS) {
            screen_set_state(PWR_OFF);
            return;
        }
    } else {
        if (inactive >= SCREEN_OFF_MS) {
            screen_set_state(PWR_OFF);
            return;
        } else if (inactive >= SCREEN_DIM_MS) {
            screen_set_state(PWR_DIM);
        }
    }

    /* Langes Druecken der BOOT-Taste (GPIO0, active low) -> zurueck ins Hauptmenue */
    int boot_down = (gpio_get_level(GPIO_NUM_0) == 0);
    if (boot_down) {
        app_host_notify_activity();
        if (s_boot_hold_ticks < BOOT_HOLD_TICKS) {
            s_boot_hold_ticks++;
        }
        if (!s_boot_hold_fired && s_active_app >= 0 && s_boot_hold_ticks >= BOOT_HOLD_TICKS) {
            s_boot_hold_fired = 1;
            app_host_return_home();
            return;
        }
    } else {
        s_boot_hold_ticks = 0;
        s_boot_hold_fired = 0;
    }

    s_bat_poll_ticks++;
    if (s_bat_poll_ticks >= BAT_POLL_TICKS) {
        s_bat_poll_ticks = 0;
        update_battery_ui();
    }

    if (s_active_app >= 0 && s_active_app < APP_COUNT && k_apps[s_active_app]->tick) {
        k_apps[s_active_app]->tick();
    }
}

/* ============================================================================
 * OEFFENTLICHE UI-API (kompatibel zur bestehenden main.c)
 * ========================================================================== */

void tami_ui_init(TamiAdventurer *adv, TamiRng *rng, int64_t *now) {
    (void)adv;
    (void)rng;
    (void)now;

    app_lang_init();
    app_audio_init();
    (void)pmic_axp2101_init();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* Gemeinsamer runder 466x466 Clip-Container */
    lv_obj_t *disc = lv_obj_create(scr);
    lv_obj_set_size(disc, 466, 466);
    lv_obj_center(disc);
    lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(disc, true, 0);
    lv_obj_set_style_border_width(disc, 0, 0);
    lv_obj_set_style_pad_all(disc, 0, 0);
    lv_obj_set_style_bg_color(disc, lv_color_make(14, 12, 18), 0);
    lv_obj_set_scrollable(disc, false);
    lv_obj_set_clickable(disc, false);

    s_ctx.scr = scr;
    s_ctx.disc = disc;

    /* Launcher-Hintergrund & Header */
    s_home_layer = app_make_layer(disc);
    s_home_bg = lv_image_create(s_home_layer);
    lv_obj_center(s_home_bg);
    lv_obj_set_clickable(s_home_bg, false);
    app_set_img(s_home_bg, tami_art_portal_void(), 1);

    s_home_title_chip = app_make_chip(s_home_layer, 1);
    lv_obj_align(s_home_title_chip, LV_ALIGN_TOP_MID, 0, 38);
    lv_obj_t *tlab = lv_label_create(s_home_title_chip);
    lv_label_set_text(tlab, "POCKET D20");
    lv_obj_set_style_text_color(tlab, lv_color_make(255, 224, 132), 0);
    lv_obj_set_style_text_font(tlab, &lv_font_montserrat_20, 0);
    lv_obj_center(tlab);

    s_home_sub_chip = app_make_chip(s_home_layer, 0);
    lv_obj_align(s_home_sub_chip, LV_ALIGN_TOP_MID, 0, 76);
    s_home_sub_lab = lv_label_create(s_home_sub_chip);
    lv_obj_set_style_text_color(s_home_sub_lab, lv_color_make(235, 224, 198), 0);
    lv_obj_set_style_text_font(s_home_sub_lab, &lv_font_montserrat_14, 0);
    lv_obj_center(s_home_sub_lab);

    /* Karussell-Karten in s_home_layer: einheitliche Groesse (kein Groessensprung/Tearing) */
    for (int i = 0; i < CAROUSEL_SLOTS; i++) {
        int is_mid = (i == 1);
        lv_obj_t *c = lv_obj_create(s_home_layer);
        lv_obj_set_size(c, CAROUSEL_CARD_W, CAROUSEL_CARD_H);
        lv_obj_set_style_radius(c, 18, 0);
        lv_obj_set_style_pad_all(c, 0, 0);
        lv_obj_set_scrollable(c, false);
        lv_obj_set_clickable(c, false);

        if (is_mid) {
            lv_obj_set_style_bg_color(c, lv_color_make(22, 18, 28), 0);
            lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(c, lv_color_make(176, 148, 92), 0);
            lv_obj_set_style_border_width(c, 2, 0);

            lv_obj_t *il = lv_label_create(c);
            lv_obj_set_style_text_font(il, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_color(il, lv_color_make(184, 166, 134), 0);
            lv_obj_align(il, LV_ALIGN_TOP_MID, 0, 10);
            s_card_idx_lab[i] = il;

            lv_obj_t *tl = lv_label_create(c);
            lv_obj_set_style_text_font(tl, &lv_font_montserrat_20, 0);
            lv_obj_set_style_text_color(tl, lv_color_make(250, 238, 206), 0);
            lv_obj_align(tl, LV_ALIGN_CENTER, 0, -10);
            s_card_title_lab[i] = tl;

            lv_obj_t *sl = lv_label_create(c);
            lv_obj_set_style_text_font(sl, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_color(sl, lv_color_make(208, 196, 174), 0);
            lv_obj_align(sl, LV_ALIGN_CENTER, 0, 16);
            s_card_sub_lab[i] = sl;

            lv_obj_t *hl = lv_label_create(c);
            lv_obj_set_style_text_font(hl, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_color(hl, lv_color_make(172, 158, 132), 0);
            lv_obj_align(hl, LV_ALIGN_BOTTOM_MID, 0, -10);
            s_card_hint_lab[i] = hl;
        } else {
            lv_obj_set_style_bg_color(c, lv_color_make(16, 13, 20), 0);
            lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
            lv_obj_set_style_border_color(c, lv_color_make(96, 80, 54), 0);
            lv_obj_set_style_border_width(c, 2, 0);

            s_card_idx_lab[i] = NULL;
            s_card_hint_lab[i] = NULL;

            lv_obj_t *tl = lv_label_create(c);
            lv_obj_set_style_text_font(tl, &lv_font_montserrat_20, 0);
            lv_obj_set_style_text_color(tl, lv_color_make(198, 184, 156), 0);
            lv_obj_set_width(tl, 224);
            lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_align(tl, LV_ALIGN_CENTER, 0, -10);
            s_card_title_lab[i] = tl;

            lv_obj_t *sl = lv_label_create(c);
            lv_obj_set_style_text_font(sl, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_color(sl, lv_color_make(154, 142, 122), 0);
            lv_obj_set_width(sl, 224);
            lv_obj_set_style_text_align(sl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_align(sl, LV_ALIGN_CENTER, 0, 16);
            s_card_sub_lab[i] = sl;
        }
        s_card[i] = c;
    }

    /* Seiten-Indikator-Punkte unter dem Karussell */
    for (int i = 0; i < APP_COUNT; i++) {
        lv_obj_t *d = lv_obj_create(s_home_layer);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 8, 8);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_make(92, 80, 68), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_clickable(d, false);
        s_dots[i] = d;
    }

    /* Transparenter Swipe-/Tap-Bereich direkt auf scr (nur Karussell-Zone) */
    s_carousel_hit = lv_obj_create(scr);
    lv_obj_remove_style_all(s_carousel_hit);
    lv_obj_set_size(s_carousel_hit, 466, 182);
    lv_obj_align(s_carousel_hit, LV_ALIGN_TOP_MID, 0, 112);
    lv_obj_set_clickable(s_carousel_hit, true);
    lv_obj_set_scrollable(s_carousel_hit, false);
    lv_obj_add_event_cb(s_carousel_hit, on_carousel_touch, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_carousel_hit, on_carousel_touch, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_carousel_hit, on_carousel_touch, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_carousel_hit, on_carousel_touch, LV_EVENT_PRESS_LOST, NULL);

    /* Untere Launcher-Reihe 1: Sprache & Musik-Toggle (Navigation rein per Swipe!) */
    s_lang_btn = app_make_btn(scr, "Sprache: DE", on_lang_btn, NULL);
    lv_obj_set_size(s_lang_btn, 118, 32);
    lv_obj_align(s_lang_btn, LV_ALIGN_TOP_MID, -63, 298);
    lv_obj_set_ext_click_area(s_lang_btn, 6);
    lv_obj_t *lang_lab = lv_obj_get_child(s_lang_btn, 0);
    if (lang_lab) {
        lv_obj_set_style_text_font(lang_lab, &lv_font_montserrat_14, 0);
    }

    s_music_btn = app_make_btn(scr, "Musik: AN", on_music_btn, NULL);
    lv_obj_set_size(s_music_btn, 118, 32);
    lv_obj_align(s_music_btn, LV_ALIGN_TOP_MID, 63, 298);
    lv_obj_set_ext_click_area(s_music_btn, 6);
    lv_obj_t *mus_lab = lv_obj_get_child(s_music_btn, 0);
    if (mus_lab) {
        lv_obj_set_style_text_font(mus_lab, &lv_font_montserrat_14, 0);
    }

    /* Untere Launcher-Reihe 2: Lautstaerke (- / Mute+Prozent / +) */
    s_vol_down_btn = app_make_btn(scr, "-", on_vol_btn, (void *)(intptr_t)-20);
    lv_obj_set_size(s_vol_down_btn, 46, 32);
    lv_obj_align(s_vol_down_btn, LV_ALIGN_TOP_MID, -80, 336);
    lv_obj_set_ext_click_area(s_vol_down_btn, 6);
    lv_obj_t *vd_lab = lv_obj_get_child(s_vol_down_btn, 0);
    if (vd_lab) {
        lv_obj_set_style_text_font(vd_lab, &lv_font_montserrat_20, 0);
    }

    s_snd_btn = app_make_btn(scr, "Ton: 60%", on_snd_btn, NULL);
    lv_obj_set_size(s_snd_btn, 102, 32);
    lv_obj_align(s_snd_btn, LV_ALIGN_TOP_MID, 0, 336);
    lv_obj_set_ext_click_area(s_snd_btn, 6);
    lv_obj_t *snd_lab = lv_obj_get_child(s_snd_btn, 0);
    if (snd_lab) {
        lv_obj_set_style_text_font(snd_lab, &lv_font_montserrat_14, 0);
    }

    s_vol_up_btn = app_make_btn(scr, "+", on_vol_btn, (void *)(intptr_t)20);
    lv_obj_set_size(s_vol_up_btn, 46, 32);
    lv_obj_align(s_vol_up_btn, LV_ALIGN_TOP_MID, 80, 336);
    lv_obj_set_ext_click_area(s_vol_up_btn, 6);
    lv_obj_t *vu_lab = lv_obj_get_child(s_vol_up_btn, 0);
    if (vu_lab) {
        lv_obj_set_style_text_font(vu_lab, &lv_font_montserrat_20, 0);
    }

    /* Untere Launcher-Reihe 3: Spielstaende zuruecksetzen */
    s_reset_saves_btn = app_make_btn(scr, "Reset", on_reset_saves_btn, NULL);
    lv_obj_set_size(s_reset_saves_btn, 118, 28);
    lv_obj_align(s_reset_saves_btn, LV_ALIGN_TOP_MID, 0, 376);
    lv_obj_set_style_radius(s_reset_saves_btn, 14, 0);
    lv_obj_set_style_border_width(s_reset_saves_btn, 1, 0);
    lv_obj_set_ext_click_area(s_reset_saves_btn, 6);
    lv_obj_t *rslab = lv_obj_get_child(s_reset_saves_btn, 0);
    if (rslab) {
        lv_obj_set_style_text_font(rslab, &lv_font_montserrat_14, 0);
    }

    /* Sicherheits-Modal fuer Reset */
    s_reset_box = lv_obj_create(scr);
    lv_obj_set_size(s_reset_box, 290, 164);
    lv_obj_align(s_reset_box, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_reset_box, lv_color_make(20, 14, 22), 0);
    lv_obj_set_style_bg_opa(s_reset_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_reset_box, 16, 0);
    lv_obj_set_style_border_color(s_reset_box, lv_color_make(240, 130, 110), 0);
    lv_obj_set_style_border_width(s_reset_box, 2, 0);
    lv_obj_set_scrollable(s_reset_box, false);
    lv_obj_set_clickable(s_reset_box, true);
    app_set_hidden(s_reset_box, 1);

    s_reset_title_lab = lv_label_create(s_reset_box);
    lv_obj_set_style_text_font(s_reset_title_lab, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_reset_title_lab, lv_color_make(255, 196, 150), 0);
    lv_obj_align(s_reset_title_lab, LV_ALIGN_TOP_MID, 0, 6);

    s_reset_body_lab = lv_label_create(s_reset_box);
    lv_obj_set_width(s_reset_body_lab, 260);
    lv_label_set_long_mode(s_reset_body_lab, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_reset_body_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_reset_body_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_reset_body_lab, lv_color_make(240, 230, 212), 0);
    lv_obj_align(s_reset_body_lab, LV_ALIGN_TOP_MID, 0, 38);

    s_reset_yes_btn = app_make_btn(scr, "Ja", on_reset_yes_btn, NULL);
    app_style_btn(s_reset_yes_btn, 2);
    lv_obj_set_size(s_reset_yes_btn, 108, 38);
    lv_obj_align(s_reset_yes_btn, LV_ALIGN_CENTER, -62, 46);
    app_set_hidden(s_reset_yes_btn, 1);

    s_reset_no_btn = app_make_btn(scr, "Nein", on_reset_no_btn, NULL);
    lv_obj_set_size(s_reset_no_btn, 108, 38);
    lv_obj_align(s_reset_no_btn, LV_ALIGN_CENTER, 62, 46);
    app_set_hidden(s_reset_no_btn, 1);

    /* Alle registrierten Apps initialisieren (starten versteckt) */
    for (int i = 0; i < APP_COUNT; i++) {
        if (k_apps[i]->init) {
            k_apps[i]->init(&s_ctx);
        }
        if (k_apps[i]->leave) {
            k_apps[i]->leave();
        }
    }

    /* Gemeinsames Top-5-Namensrad ueber allen App-Objekten */
    hs_picker_init(&s_ctx);

    /* Globaler kleiner Zurueck-Button oben mittig */
    s_back_btn = app_make_btn(scr, "< Menue", on_back_btn, NULL);
    lv_obj_set_size(s_back_btn, 74, 24);
    lv_obj_align(s_back_btn, LV_ALIGN_TOP_MID, -36, 20);
    lv_obj_set_style_radius(s_back_btn, 13, 0);
    lv_obj_set_style_border_width(s_back_btn, 1, 0);
    lv_obj_t *blab = lv_obj_get_child(s_back_btn, 0);
    if (blab) {
        lv_obj_set_style_text_font(blab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_back_btn, 1);

    /* Globale Akku-Anzeige (Pill auf Root-Screen) */
    s_bat_pill = lv_obj_create(scr);
    lv_obj_set_size(s_bat_pill, 74, 24);
    lv_obj_align(s_bat_pill, LV_ALIGN_TOP_MID, 0, 12);
    lv_obj_set_style_bg_color(s_bat_pill, lv_color_make(10, 8, 14), 0);
    lv_obj_set_style_bg_opa(s_bat_pill, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_bat_pill, 12, 0);
    lv_obj_set_style_border_color(s_bat_pill, lv_color_make(190, 160, 96), 0);
    lv_obj_set_style_border_width(s_bat_pill, 1, 0);
    lv_obj_set_style_pad_all(s_bat_pill, 0, 0);
    lv_obj_set_scrollable(s_bat_pill, false);
    lv_obj_set_clickable(s_bat_pill, false);

    s_bat_body = lv_obj_create(s_bat_pill);
    lv_obj_set_size(s_bat_body, 18, 10);
    lv_obj_align(s_bat_body, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_set_style_bg_opa(s_bat_body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(s_bat_body, 2, 0);
    lv_obj_set_style_border_color(s_bat_body, lv_color_make(190, 160, 96), 0);
    lv_obj_set_style_border_width(s_bat_body, 1, 0);
    lv_obj_set_style_pad_all(s_bat_body, 0, 0);
    lv_obj_set_scrollable(s_bat_body, false);
    lv_obj_set_clickable(s_bat_body, false);

    s_bat_nub = lv_obj_create(s_bat_pill);
    lv_obj_set_size(s_bat_nub, 2, 4);
    lv_obj_align(s_bat_nub, LV_ALIGN_LEFT_MID, 24, 0);
    lv_obj_set_style_bg_color(s_bat_nub, lv_color_make(190, 160, 96), 0);
    lv_obj_set_style_bg_opa(s_bat_nub, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_bat_nub, 1, 0);
    lv_obj_set_style_border_width(s_bat_nub, 0, 0);
    lv_obj_set_style_pad_all(s_bat_nub, 0, 0);
    lv_obj_set_scrollable(s_bat_nub, false);
    lv_obj_set_clickable(s_bat_nub, false);

    s_bat_fill = lv_obj_create(s_bat_pill);
    lv_obj_set_size(s_bat_fill, 14, 6);
    lv_obj_align(s_bat_fill, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_set_style_bg_color(s_bat_fill, lv_color_make(96, 214, 118), 0);
    lv_obj_set_style_bg_opa(s_bat_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_bat_fill, 1, 0);
    lv_obj_set_style_border_width(s_bat_fill, 0, 0);
    lv_obj_set_style_pad_all(s_bat_fill, 0, 0);
    lv_obj_set_scrollable(s_bat_fill, false);
    lv_obj_set_clickable(s_bat_fill, false);

    s_bat_lab = lv_label_create(s_bat_pill);
    lv_obj_align(s_bat_lab, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_set_style_text_color(s_bat_lab, lv_color_make(240, 232, 212), 0);
    lv_obj_set_style_text_font(s_bat_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_clickable(s_bat_lab, false);
    lv_label_set_text(s_bat_lab, "--%");

    /* Vollflaechiges Touch-Wake-Overlay (ueber allen Buttons, nur sichtbar wenn OFF) */
    s_wake_overlay = lv_obj_create(scr);
    lv_obj_set_size(s_wake_overlay, 466, 466);
    lv_obj_center(s_wake_overlay);
    lv_obj_set_style_bg_color(s_wake_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_wake_overlay, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_wake_overlay, 0, 0);
    lv_obj_set_style_radius(s_wake_overlay, 0, 0);
    lv_obj_set_style_pad_all(s_wake_overlay, 0, 0);
    lv_obj_set_scrollable(s_wake_overlay, false);
    lv_obj_set_clickable(s_wake_overlay, true);
    lv_obj_add_event_cb(s_wake_overlay, on_wake_overlay_press, LV_EVENT_PRESSED, NULL);
    app_set_hidden(s_wake_overlay, 1);

    s_pwr_state = PWR_ON;
    s_bat_poll_ticks = 0;
    s_active_app = -1;
    s_cur_app = 0;
    s_armed_app = -1;
    s_carousel_x = 0;
    s_dragging = 0;
    update_battery_ui();
    render_launcher();
    app_audio_set_music(1);
    (void)bsp_display_brightness_set(BRIGHTNESS_ACTIVE);
    {
        lv_display_t *disp = lv_display_get_default();
        if (disp) {
            lv_display_trigger_activity(disp);
        }
    }

    s_host_tm = lv_timer_create(on_host_timer, 80, NULL);
    ESP_LOGI(TAG, "Launcher bereit (%d Apps, Sprache=%s)", APP_COUNT,
             app_lang_is_en() ? "EN" : "DE");
}

void tami_ui_side_key(int dir) {
    if (s_pwr_state == PWR_OFF) {
        lv_display_t *disp = lv_display_get_default();
        if (disp) {
            lv_display_trigger_activity(disp);
        }
        screen_set_state(PWR_ON);
        return;
    }
    app_host_notify_activity();

    if (s_active_app < 0) {
        /* Im Hauptmenue: BOOT (-1) blaettert weiter, PWR (+1) startet */
        if (dir < 0 && APP_COUNT > 0) {
            app_audio_play(APP_SFX_CLICK);
            step_carousel(1, 0);
        } else if (dir > 0 && APP_COUNT > 0) {
            app_audio_play(APP_SFX_CLICK);
            launch_app(s_cur_app);
        }
        return;
    }

    if (s_active_app < APP_COUNT && k_apps[s_active_app]->on_side_key) {
        k_apps[s_active_app]->on_side_key(dir);
    }
}

/* Kompatibilitaets-Stubs fuer main.c (klemmen die alte Idle-Sim ab) */
int tami_ui_hatched(void) { return 0; }
int tami_ui_menu_open(void) { return 0; }
void tami_ui_refresh(const TamiAdventurer *adv) { (void)adv; }
void tami_ui_on_report(const TamiReport *r) { (void)r; }
void tami_ui_do_hatch(TamiPeople p, TamiCalling c) { (void)p; (void)c; }
void tami_ui_resume(void) {}
void tami_ui_show_roster(void) {}
void tami_ui_unhatch(void) {}
