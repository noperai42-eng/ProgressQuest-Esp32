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
#include "kaiser_app.h"
#include "lockpick_app.h"
#include "lvgl.h"
#include "magic8_app.h"
#include "maze_app.h"
#include "pmic_axp2101.h"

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
};

#define APP_COUNT ((int)(sizeof(k_apps) / sizeof(k_apps[0])))
#define LAUNCHER_PAGE_SIZE 3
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
static int s_sel_app = 0;
static int s_page = 0;

/* Launcher-UI */
static lv_obj_t *s_home_layer;
static lv_obj_t *s_home_bg;
static lv_obj_t *s_home_title_chip;
static lv_obj_t *s_home_sub_chip;
static lv_obj_t *s_home_sub_lab;
static lv_obj_t *s_app_btn[LAUNCHER_PAGE_SIZE];
static lv_obj_t *s_app_title_lab[LAUNCHER_PAGE_SIZE];
static lv_obj_t *s_app_sub_lab[LAUNCHER_PAGE_SIZE];
static lv_obj_t *s_lang_btn;
static lv_obj_t *s_snd_btn;
static lv_obj_t *s_vol_down_btn;
static lv_obj_t *s_vol_up_btn;
static lv_obj_t *s_page_prev_btn;
static lv_obj_t *s_page_next_btn;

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
        }
        ESP_LOGI(TAG, "Display: ON (%d%%)", BRIGHTNESS_ACTIVE);
    } else if (next == PWR_DIM) {
        app_set_hidden(s_wake_overlay, 1);
        (void)bsp_display_brightness_set(BRIGHTNESS_DIM);
        ESP_LOGI(TAG, "Display: DIM (%d%%)", BRIGHTNESS_DIM);
    } else {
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
 * LAUNCHER-LOGIK & NAVIGATION
 * ========================================================================== */

static void render_launcher(void) {
    int in_home = (s_active_app < 0);
    app_set_hidden(s_home_layer, !in_home);
    app_set_hidden(s_lang_btn, !in_home);
    app_set_hidden(s_snd_btn, !in_home);
    app_set_hidden(s_vol_down_btn, !in_home);
    app_set_hidden(s_vol_up_btn, !in_home);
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

    int total_pages = (APP_COUNT + LAUNCHER_PAGE_SIZE - 1) / LAUNCHER_PAGE_SIZE;
    if (total_pages < 1) {
        total_pages = 1;
    }
    if (s_page < 0) {
        s_page = 0;
    }
    if (s_page >= total_pages) {
        s_page = total_pages - 1;
    }

    int base = s_page * LAUNCHER_PAGE_SIZE;
    int visible = APP_COUNT - base;
    if (visible > LAUNCHER_PAGE_SIZE) {
        visible = LAUNCHER_PAGE_SIZE;
    }

    int start_y = (visible <= 2) ? 136 : 104;
    int step_y = (visible <= 2) ? 88 : 76;

    for (int i = 0; i < LAUNCHER_PAGE_SIZE; i++) {
        int idx = base + i;
        int show = in_home && (idx < APP_COUNT);
        app_set_hidden(s_app_btn[i], !show);
        if (!show) {
            continue;
        }
        const AppDesc *app = k_apps[idx];
        lv_label_set_text(s_app_title_lab[i], app_tr(app->title_de, app->title_en));
        lv_label_set_text(s_app_sub_lab[i], app_tr(app->subtitle_de, app->subtitle_en));
        lv_obj_align(s_app_btn[i], LV_ALIGN_TOP_MID, 0, start_y + i * step_y);
        app_style_btn(s_app_btn[i], app->accent);
    }

    int show_pager = in_home && (total_pages > 1);
    app_set_hidden(s_page_prev_btn, !show_pager);
    app_set_hidden(s_page_next_btn, !show_pager);
    if (show_pager) {
        app_style_btn(s_page_prev_btn, s_page > 0 ? 0 : 3);
        app_style_btn(s_page_next_btn, (s_page + 1 < total_pages) ? 0 : 3);
    }

    if (s_pwr_state != PWR_OFF) {
        lv_obj_move_foreground(s_back_btn);
        lv_obj_move_foreground(s_bat_pill);
    }
}

static void launch_app(int idx) {
    if (idx < 0 || idx >= APP_COUNT) {
        return;
    }
    if (s_active_app >= 0 && s_active_app < APP_COUNT && k_apps[s_active_app]->leave) {
        k_apps[s_active_app]->leave();
    }
    s_sel_app = idx;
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
    s_active_app = -1;
    s_page = s_sel_app / LAUNCHER_PAGE_SIZE;
    render_launcher();
    ESP_LOGI(TAG, "Zurueck im Hauptmenue");
}

/* ============================================================================
 * TOUCH-CALLBACKS & HOST-TIMER
 * ========================================================================== */

static void on_app_btn(lv_event_t *e) {
    if (s_active_app >= 0) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    int slot = (int)(intptr_t)lv_event_get_user_data(e);
    int idx = s_page * LAUNCHER_PAGE_SIZE + slot;
    launch_app(idx);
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

static void on_page_btn(lv_event_t *e) {
    if (s_active_app >= 0) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int total_pages = (APP_COUNT + LAUNCHER_PAGE_SIZE - 1) / LAUNCHER_PAGE_SIZE;
    int next = s_page + delta;
    if (next >= 0 && next < total_pages) {
        s_page = next;
        s_sel_app = s_page * LAUNCHER_PAGE_SIZE;
        render_launcher();
    }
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

    /* App-Menue-Buttons direkt auf scr (fuer zuverlaessigen Touch ohne Clipping) */
    for (int i = 0; i < LAUNCHER_PAGE_SIZE; i++) {
        lv_obj_t *b = lv_button_create(scr);
        app_style_btn(b, 0);
        lv_obj_set_size(b, 276, 68);
        lv_obj_set_clickable(b, true);
        lv_obj_set_scrollable(b, false);
        lv_obj_set_ext_click_area(b, 10);
        lv_obj_add_event_cb(b, on_app_btn, LV_EVENT_PRESSED, (void *)(intptr_t)i);

        lv_obj_t *tl = lv_label_create(b);
        lv_obj_set_style_text_color(tl, lv_color_make(255, 238, 190), 0);
        lv_obj_set_style_text_font(tl, &lv_font_montserrat_20, 0);
        lv_obj_set_clickable(tl, false);
        lv_obj_align(tl, LV_ALIGN_TOP_MID, 0, 6);

        lv_obj_t *sl = lv_label_create(b);
        lv_obj_set_style_text_color(sl, lv_color_make(212, 200, 176), 0);
        lv_obj_set_style_text_font(sl, &lv_font_montserrat_14, 0);
        lv_obj_set_clickable(sl, false);
        lv_obj_align(sl, LV_ALIGN_BOTTOM_MID, 0, -6);

        s_app_btn[i] = b;
        s_app_title_lab[i] = tl;
        s_app_sub_lab[i] = sl;
    }

    /* Untere Launcher-Reihe 1: Seiten-Buttons & Sprache */
    s_lang_btn = app_make_btn(scr, "Sprache: DE", on_lang_btn, NULL);
    lv_obj_set_size(s_lang_btn, 130, 34);
    lv_obj_align(s_lang_btn, LV_ALIGN_TOP_MID, 0, 342);
    lv_obj_set_ext_click_area(s_lang_btn, 8);
    lv_obj_t *lang_lab = lv_obj_get_child(s_lang_btn, 0);
    if (lang_lab) {
        lv_obj_set_style_text_font(lang_lab, &lv_font_montserrat_14, 0);
    }

    s_page_prev_btn = app_make_btn(scr, "<", on_page_btn, (void *)(intptr_t)-1);
    lv_obj_set_size(s_page_prev_btn, 44, 34);
    lv_obj_align(s_page_prev_btn, LV_ALIGN_TOP_MID, -96, 342);
    app_set_hidden(s_page_prev_btn, 1);

    s_page_next_btn = app_make_btn(scr, ">", on_page_btn, (void *)(intptr_t)1);
    lv_obj_set_size(s_page_next_btn, 44, 34);
    lv_obj_align(s_page_next_btn, LV_ALIGN_TOP_MID, 96, 342);
    app_set_hidden(s_page_next_btn, 1);

    /* Untere Launcher-Reihe 2: Lautstaerke (- / Mute+Prozent / +) */
    s_vol_down_btn = app_make_btn(scr, "-", on_vol_btn, (void *)(intptr_t)-20);
    lv_obj_set_size(s_vol_down_btn, 46, 34);
    lv_obj_align(s_vol_down_btn, LV_ALIGN_TOP_MID, -80, 384);
    lv_obj_set_ext_click_area(s_vol_down_btn, 8);
    lv_obj_t *vd_lab = lv_obj_get_child(s_vol_down_btn, 0);
    if (vd_lab) {
        lv_obj_set_style_text_font(vd_lab, &lv_font_montserrat_20, 0);
    }

    s_snd_btn = app_make_btn(scr, "Ton: 60%", on_snd_btn, NULL);
    lv_obj_set_size(s_snd_btn, 102, 34);
    lv_obj_align(s_snd_btn, LV_ALIGN_TOP_MID, 0, 384);
    lv_obj_set_ext_click_area(s_snd_btn, 8);
    lv_obj_t *snd_lab = lv_obj_get_child(s_snd_btn, 0);
    if (snd_lab) {
        lv_obj_set_style_text_font(snd_lab, &lv_font_montserrat_14, 0);
    }

    s_vol_up_btn = app_make_btn(scr, "+", on_vol_btn, (void *)(intptr_t)20);
    lv_obj_set_size(s_vol_up_btn, 46, 34);
    lv_obj_align(s_vol_up_btn, LV_ALIGN_TOP_MID, 80, 384);
    lv_obj_set_ext_click_area(s_vol_up_btn, 8);
    lv_obj_t *vu_lab = lv_obj_get_child(s_vol_up_btn, 0);
    if (vu_lab) {
        lv_obj_set_style_text_font(vu_lab, &lv_font_montserrat_20, 0);
    }

    /* Alle registrierten Apps initialisieren (starten versteckt) */
    for (int i = 0; i < APP_COUNT; i++) {
        if (k_apps[i]->init) {
            k_apps[i]->init(&s_ctx);
        }
        if (k_apps[i]->leave) {
            k_apps[i]->leave();
        }
    }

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
    s_sel_app = 0;
    s_page = 0;
    update_battery_ui();
    render_launcher();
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
        /* Im Hauptmenue: BOOT (-1) waehlt naechste App, PWR (+1) startet */
        if (dir < 0 && APP_COUNT > 0) {
            s_sel_app = (s_sel_app + 1) % APP_COUNT;
            s_page = s_sel_app / LAUNCHER_PAGE_SIZE;
            render_launcher();
        } else if (dir > 0 && APP_COUNT > 0) {
            launch_app(s_sel_app);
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
