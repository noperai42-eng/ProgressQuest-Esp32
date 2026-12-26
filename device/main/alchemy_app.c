#include "alchemy_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "highscores.h"
#include "imu_qmi8658.h"
#include "nvs.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

static const char *TAG = "alchemy";
static const char *NVS_NS = "pocket_alch";

#define ALCH_ROUNDS       5
#define ALCH_VIALS        3
#define ALCH_BOOM_MARGIN  4.2f
#define VIAL_H            166
#define VIAL_W            50

typedef enum {
    ALCH_ST_PLAY = 0,
    ALCH_ST_RESULT = 1,
    ALCH_ST_DONE = 2,
    ALCH_ST_TOP5 = 3
} AlchState;

static int s_active = 0;
static AlchState s_state = ALCH_ST_PLAY;
static int s_round = 1;
static int s_sel = 0;
static uint32_t s_score = 0;
static uint32_t s_best = 0;
static HsTable s_hs;
static int s_hs_submitted = 0;

static float s_fill[ALCH_VIALS];     /* 0..100 */
static float s_target[ALCH_VIALS];   /* 25..78 */
static float s_tol = 9.0f;           /* +- tolerance */
static float s_zero_y = 0.0f;
static float s_zero_x = 0.0f;
static uint32_t s_last_tick_ms = 0;
static uint32_t s_bubble_ms = 0;
static uint32_t s_round_ms = 0;
static float s_auto_brew_s = 0.0f;
static uint8_t s_vial_done_sfx[ALCH_VIALS];
static int s_imu_ok = 0;

static lv_obj_t *s_layer;
static lv_obj_t *s_hud_lab;
static lv_obj_t *s_vial_bg[ALCH_VIALS];
static lv_obj_t *s_vial_fill[ALCH_VIALS];
static lv_obj_t *s_vial_band[ALCH_VIALS];
static lv_obj_t *s_vial_boom[ALCH_VIALS];
static lv_obj_t *s_vial_ok[ALCH_VIALS];
static lv_obj_t *s_hint_lab;
static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

static lv_obj_t *s_tap_next_btn;
static lv_obj_t *s_sel_btn[ALCH_VIALS];
static lv_obj_t *s_zero_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_overlay_btn;
static lv_timer_t *s_tm;

static int vial_in_target(int i) {
    return fabsf(s_fill[i] - s_target[i]) <= s_tol;
}

static int vial_is_done(int i) {
    return s_fill[i] >= (s_target[i] - s_tol);
}

static int all_vials_done(void) {
    for (int i = 0; i < ALCH_VIALS; i++) {
        if (!vial_is_done(i)) return 0;
    }
    return 1;
}

static uint32_t now_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static void nvs_load(void) {
    s_best = 0;
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint32_t v = 0;
        if (nvs_get_u32(h, "best", &v) == ESP_OK) s_best = v;
        nvs_close(h);
    }
    hs_load(NVS_NS, &s_hs);
}

static void nvs_save(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u32(h, "best", s_best);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static void calibrate_zero(void) {
    float ax = 0.0f, ay = 0.0f, az = 1.0f;
    if (s_imu_ok && imu_qmi8658_read_accel(&ax, &ay, &az)) {
        s_zero_x = ax;
        s_zero_y = ay;
    }
}

static void show_overlay(int show, const char *title, const char *body, const char *btn, int accent) {
    app_set_hidden(s_overlay_box, !show);
    app_set_hidden(s_overlay_btn, !show);
    app_set_hidden(s_tap_next_btn, show);
    for (int i = 0; i < ALCH_VIALS; i++) app_set_hidden(s_sel_btn[i], show);
    app_set_hidden(s_zero_btn, show);
    app_set_hidden(s_reset_btn, show);
    app_set_hidden(s_top5_btn, show);
    if (show) {
        lv_label_set_text(s_overlay_title, title);
        lv_label_set_text(s_overlay_body, body);
        app_set_btn_text(s_overlay_btn, btn);
        app_style_btn(s_overlay_btn, accent);
    }
}

static void render_all(void) {
    char buf[64];
    snprintf(buf, sizeof(buf), app_tr("Trank %d/%d | %lu P", "Brew %d/%d | %lu pts"),
             s_round, ALCH_ROUNDS, (unsigned long)s_score);
    lv_label_set_text(s_hud_lab, buf);

    static const char *const k_de[ALCH_VIALS] = {"Nachtgift", "Saeure", "Merkur"};
    static const char *const k_en[ALCH_VIALS] = {"Venom", "Acid", "Mercury"};
    static const char *const k_full_de[ALCH_VIALS] = {
        "Nachtschatten-Gift", "Drachensaeure", "Quecksilber"
    };
    static const char *const k_full_en[ALCH_VIALS] = {
        "Nightshade Venom", "Dragon Acid", "Quicksilver"
    };

    snprintf(buf, sizeof(buf), "%s · %s",
             app_tr(k_full_de[s_sel], k_full_en[s_sel]),
             app_tr("Kippen", "Tilt"));
    lv_label_set_text(s_hint_lab, buf);

    for (int i = 0; i < ALCH_VIALS; i++) {
        int fh = (int)lroundf((clampf(s_fill[i], 0.0f, 100.0f) * (float)(VIAL_H - 6)) / 100.0f);
        lv_obj_set_height(s_vial_fill[i], (fh > 0) ? fh : 0);
        lv_obj_align(s_vial_fill[i], LV_ALIGN_BOTTOM_MID, 0, -2);
        app_set_hidden(s_vial_fill[i], fh <= 0);

        int band_h = (int)lroundf((s_tol * 2.0f * (float)(VIAL_H - 6)) / 100.0f);
        if (band_h < 10) band_h = 10;
        int band_y = -(int)lroundf(((s_target[i] - s_tol) * (float)(VIAL_H - 6)) / 100.0f) - 2;
        lv_obj_set_height(s_vial_band[i], band_h);
        lv_obj_align(s_vial_band[i], LV_ALIGN_BOTTOM_MID, 0, band_y);

        float boom_lvl = clampf(s_target[i] + s_tol + ALCH_BOOM_MARGIN, 0.0f, 98.0f);
        int boom_y = -(int)lroundf((boom_lvl * (float)(VIAL_H - 6)) / 100.0f) - 2;
        lv_obj_align(s_vial_boom[i], LV_ALIGN_BOTTOM_MID, 0, boom_y);

        int in_tgt = vial_in_target(i);
        int is_done = vial_is_done(i);

        lv_color_t bd_col;
        if (i == s_sel) {
            bd_col = lv_color_make(255, 218, 96);
        } else if (in_tgt) {
            bd_col = lv_color_make(76, 218, 122);
        } else if (is_done) {
            bd_col = lv_color_make(214, 152, 42);
        } else {
            bd_col = lv_color_make(120, 108, 128);
        }
        lv_obj_set_style_border_color(s_vial_bg[i], bd_col, 0);
        lv_obj_set_style_border_width(s_vial_bg[i], (i == s_sel || in_tgt) ? 3 : 2, 0);

        app_set_hidden(s_vial_ok[i], !is_done);
        if (is_done) {
            lv_obj_set_style_bg_color(s_vial_ok[i],
                                      in_tgt ? lv_color_make(42, 188, 96)
                                             : lv_color_make(214, 152, 42),
                                      0);
        }

        app_set_btn_text(s_sel_btn[i], app_tr(k_de[i], k_en[i]));
        app_style_btn(s_sel_btn[i], (i == s_sel) ? 1 : 0);
    }

    app_set_btn_text(s_zero_btn, app_tr("Null", "Zero"));
    app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    app_set_btn_text(s_top5_btn, "Top 5");
}

static void start_round(int r) {
    s_round = r;
    s_sel = 0;
    s_tol = clampf(8.2f - (float)(r - 1) * 1.05f, 3.8f, 8.2f);
    for (int i = 0; i < ALCH_VIALS; i++) {
        s_fill[i] = 0.0f;
        s_target[i] = 28.0f + (float)(esp_random() % 48u);
        s_vial_done_sfx[i] = 0;
    }
    s_auto_brew_s = 0.0f;
    s_round_ms = 0;
    s_last_tick_ms = now_ms();
    s_state = ALCH_ST_PLAY;
    show_overlay(0, "", "", "", 0);
    render_all();
}

static void start_run(void) {
    s_score = 0;
    s_hs_submitted = 0;
    start_round(1);
}

static void on_alch_hs_done(const char *name4, void *ud) {
    (void)ud;
    if (!s_active) return;
    hs_insert(&s_hs, name4, s_score, (uint16_t)ALCH_ROUNDS);
    hs_save(NVS_NS, &s_hs);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = ALCH_ST_DONE;
    show_overlay(1, app_tr("TOP 5 ALCHEMIE", "TOP 5 ALCHEMY"), body,
                 app_tr("NOCHMAL", "AGAIN"), 1);
}

static void finish_potion(int exploded) {
    uint32_t pts = 0;
    const char *title;
    if (exploded) {
        title = app_tr("EXPLOSION!", "BOOM!");
        app_audio_play(APP_SFX_KAISER_BAD);
    } else {
        int perfect = 0;
        for (int i = 0; i < ALCH_VIALS; i++) {
            float d = fabsf(s_fill[i] - s_target[i]);
            if (d <= s_tol) {
                pts += 100u;
                perfect++;
            } else if (d <= s_tol * 2.0f) {
                pts += 55u;
            } else {
                pts += 15u;
            }
        }
        if (perfect == ALCH_VIALS) {
            pts += 80u;
            if (s_round_ms < 14000u) {
                pts += (14000u - s_round_ms) / 300u;
            }
            title = app_tr("MEISTER-ELIXIER!", "MASTER ELIXIR!");
            app_audio_play(APP_SFX_LOCK_OPEN);
        } else {
            title = app_tr("TRANK GEBRAUT", "POTION BREWED");
            app_audio_play(APP_SFX_POTION);
        }
    }
    s_score += pts;

    if (s_round >= ALCH_ROUNDS) {
        if (s_score > s_best) s_best = s_score;
        nvs_save();
        s_state = ALCH_ST_DONE;
        if (!s_hs_submitted && hs_qualifies(&s_hs, s_score)) {
            s_hs_submitted = 1;
            char sub[64];
            snprintf(sub, sizeof(sub), app_tr("Punkte: %lu", "Score: %lu"), (unsigned long)s_score);
            show_overlay(0, "", "", "", 0);
            app_set_hidden(s_tap_next_btn, 1);
            for (int i = 0; i < ALCH_VIALS; i++) app_set_hidden(s_sel_btn[i], 1);
            app_set_hidden(s_zero_btn, 1);
            app_set_hidden(s_reset_btn, 1);
            app_set_hidden(s_top5_btn, 1);
            hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_alch_hs_done, NULL);
        } else {
            char body[144];
            snprintf(body, sizeof(body),
                     app_tr("%s (+%lu P)\nGesamt: %lu P\nBestwert: %lu P",
                            "%s (+%lu pts)\nTotal: %lu pts\nBest: %lu pts"),
                     title, (unsigned long)pts, (unsigned long)s_score, (unsigned long)s_best);
            show_overlay(1, app_tr("FERTIG!", "DONE!"), body, app_tr("NOCHMAL", "AGAIN"), 1);
        }
    } else {
        s_state = ALCH_ST_RESULT;
        char body[128];
        snprintf(body, sizeof(body),
                 app_tr("Runde %d/%d\n+%lu Punkte\nGesamt: %lu P",
                        "Round %d/%d\n+%lu points\nTotal: %lu pts"),
                 s_round, ALCH_ROUNDS, (unsigned long)pts, (unsigned long)s_score);
        show_overlay(1, title, body, app_tr("WEITER", "NEXT"), exploded ? 2 : 1);
    }
    render_all();
    /* render_all doesn't hide buttons, keep overlay state intact */
    if (s_state != ALCH_ST_PLAY) {
        app_set_hidden(s_tap_next_btn, 1);
        for (int i = 0; i < ALCH_VIALS; i++) app_set_hidden(s_sel_btn[i], 1);
        app_set_hidden(s_zero_btn, 1);
        app_set_hidden(s_reset_btn, 1);
        app_set_hidden(s_top5_btn, 1);
    }
}

static void on_timer(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || app_host_is_screen_off()) {
        s_last_tick_ms = now_ms();
        return;
    }
    uint32_t now = now_ms();
    uint32_t dt_ms = now - s_last_tick_ms;
    s_last_tick_ms = now;
    if (dt_ms > 60u) dt_ms = 60u;
    float dt = (float)dt_ms / 1000.0f;

    if (s_state != ALCH_ST_PLAY) return;

    s_round_ms += dt_ms;
    int tilted = 0;
    if (s_imu_ok) {
        float ax = 0.0f, ay = 0.0f, az = 1.0f;
        if (imu_qmi8658_read_accel(&ax, &ay, &az)) {
            float tx = fabsf(ax - s_zero_x);
            float ty = fabsf(ay - s_zero_y);
            float tilt = (tx > ty) ? tx : ty;
            if (tilt > 0.11f) {
                tilted = 1;
                s_auto_brew_s = 0.0f;
                app_host_notify_activity();
                float rate = (tilt - 0.11f) * 125.0f;
                if (rate > 88.0f) rate = 88.0f;
                s_fill[s_sel] += rate * dt;
                if ((now - s_bubble_ms) > 170u) {
                    s_bubble_ms = now;
                    app_audio_play(APP_SFX_BUBBLE);
                }
                float boom_lvl = clampf(s_target[s_sel] + s_tol + ALCH_BOOM_MARGIN, 0.0f, 98.0f);
                if (s_fill[s_sel] >= boom_lvl) {
                    s_fill[s_sel] = boom_lvl;
                    finish_potion(1);
                    return;
                }
                if (!s_vial_done_sfx[s_sel] && vial_is_done(s_sel)) {
                    s_vial_done_sfx[s_sel] = 1;
                    app_audio_play(APP_SFX_LOCK_PIN);
                }
                render_all();
            }
        }
    }

    if (!tilted && all_vials_done()) {
        s_auto_brew_s += dt;
        if (s_auto_brew_s >= 0.45f) {
            finish_potion(0);
            return;
        }
    } else if (!all_vials_done()) {
        s_auto_brew_s = 0.0f;
    }
}

static void on_tap_next(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != ALCH_ST_PLAY) return;
    app_host_notify_activity();
    if (all_vials_done()) {
        finish_potion(0);
        return;
    }
    for (int step = 1; step <= ALCH_VIALS; step++) {
        int cand = (s_sel + step) % ALCH_VIALS;
        if (!vial_is_done(cand)) {
            s_sel = cand;
            break;
        }
    }
    app_audio_play(APP_SFX_CLICK);
    render_all();
}

static void on_sel_btn(lv_event_t *e) {
    if (!s_active || s_state != ALCH_ST_PLAY) return;
    s_sel = (int)(intptr_t)lv_event_get_user_data(e);
    app_audio_play(APP_SFX_CLICK);
    render_all();
}

static void on_zero_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != ALCH_ST_PLAY) return;
    calibrate_zero();
    app_audio_play(APP_SFX_CLICK);
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != ALCH_ST_PLAY) return;
    app_audio_play(APP_SFX_CLICK);
    start_run();
}

static void on_top5_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != ALCH_ST_PLAY) return;
    app_audio_play(APP_SFX_CLICK);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = ALCH_ST_TOP5;
    show_overlay(1, app_tr("TOP 5 ALCHEMIE", "TOP 5 ALCHEMY"), body,
                 app_tr("SCHLIESSEN", "CLOSE"), 0);
}

static void on_overlay_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    if (s_state == ALCH_ST_RESULT) {
        start_round(s_round + 1);
    } else if (s_state == ALCH_ST_TOP5) {
        s_state = ALCH_ST_PLAY;
        show_overlay(0, "", "", "", 0);
        render_all();
    } else {
        start_run();
    }
}

static void alchemy_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(12, 16, 22), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *hud = app_make_chip(s_layer, 1);
    lv_obj_set_size(hud, 240, 24);
    lv_obj_set_style_pad_all(hud, 0, 0);
    lv_obj_align(hud, LV_ALIGN_TOP_MID, 0, 48);
    s_hud_lab = lv_label_create(hud);
    lv_obj_set_style_text_font(s_hud_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_lab, lv_color_make(198, 244, 212), 0);
    lv_obj_center(s_hud_lab);

    s_hint_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_hint_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hint_lab, lv_color_make(192, 206, 218), 0);
    lv_obj_align(s_hint_lab, LV_ALIGN_TOP_MID, 0, 78);

    static const lv_color_t k_col[ALCH_VIALS] = {
        {.red = 74,  .green = 224, .blue = 96},   /* Nachtschatten-Gift (Gruen) */
        {.red = 236, .green = 68,  .blue = 72},   /* Drachensaeure (Rot) */
        {.red = 146, .green = 116, .blue = 252},  /* Quecksilber (Violett/Blau) */
    };
    const int ox[ALCH_VIALS] = {-96, 0, 96};
    const int b_ox[ALCH_VIALS] = {-100, 0, 100};
    for (int i = 0; i < ALCH_VIALS; i++) {
        lv_obj_t *v = lv_obj_create(s_layer);
        lv_obj_set_size(v, VIAL_W, VIAL_H);
        lv_obj_align(v, LV_ALIGN_TOP_MID, ox[i], 112);
        lv_obj_set_style_bg_color(v, lv_color_make(22, 24, 34), 0);
        lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(v, 10, 0);
        lv_obj_set_style_border_width(v, 2, 0);
        lv_obj_set_style_pad_all(v, 0, 0);
        lv_obj_set_scrollable(v, false);
        lv_obj_set_clickable(v, false);
        s_vial_bg[i] = v;

        lv_obj_t *f = lv_obj_create(v);
        lv_obj_remove_style_all(f);
        lv_obj_set_size(f, VIAL_W - 8, 10);
        lv_obj_set_style_bg_color(f, k_col[i], 0);
        lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(f, 6, 0);
        lv_obj_set_clickable(f, false);
        s_vial_fill[i] = f;

        lv_obj_t *b = lv_obj_create(v);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, VIAL_W - 4, 16);
        lv_obj_set_style_bg_color(b, lv_color_make(255, 218, 96), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_30, 0);
        lv_obj_set_style_border_color(b, lv_color_make(255, 224, 102), 0);
        lv_obj_set_style_border_width(b, 2, 0);
        lv_obj_set_clickable(b, false);
        s_vial_band[i] = b;

        lv_obj_t *boom = lv_obj_create(v);
        lv_obj_remove_style_all(boom);
        lv_obj_set_size(boom, VIAL_W - 4, 3);
        lv_obj_set_style_bg_color(boom, lv_color_make(245, 68, 68), 0);
        lv_obj_set_style_bg_opa(boom, LV_OPA_COVER, 0);
        lv_obj_set_clickable(boom, false);
        s_vial_boom[i] = boom;

        /* Abgehakt-Badge oben am Reagenzglas */
        lv_obj_t *ok = lv_obj_create(s_layer);
        lv_obj_remove_style_all(ok);
        lv_obj_set_size(ok, 24, 24);
        lv_obj_set_style_radius(ok, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(ok, lv_color_make(42, 188, 96), 0);
        lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(ok, lv_color_white(), 0);
        lv_obj_set_style_border_width(ok, 2, 0);
        lv_obj_align(ok, LV_ALIGN_TOP_MID, ox[i], 99);
        lv_obj_set_clickable(ok, false);
        lv_obj_set_scrollable(ok, false);
        lv_obj_t *ok_lab = lv_label_create(ok);
        lv_label_set_text(ok_lab, LV_SYMBOL_OK);
        lv_obj_set_style_text_font(ok_lab, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(ok_lab, lv_color_white(), 0);
        lv_obj_center(ok_lab);
        app_set_hidden(ok, 1);
        s_vial_ok[i] = ok;

        s_sel_btn[i] = app_make_btn(ctx->scr, "Nachtgift", on_sel_btn, (void *)(intptr_t)i);
        lv_obj_set_size(s_sel_btn[i], 94, 34);
        lv_obj_align(s_sel_btn[i], LV_ALIGN_TOP_MID, b_ox[i], 282);
        lv_obj_set_ext_click_area(s_sel_btn[i], 2);
        lv_obj_t *sl = lv_obj_get_child(s_sel_btn[i], 0);
        if (sl) lv_obj_set_style_text_font(sl, &lv_font_montserrat_14, 0);
        app_set_hidden(s_sel_btn[i], 1);
    }

    /* Unsichtbare Tipp-Flaeche ueber den Flaeschchen (y=50..278): wechselt zur naechsten Zutat */
    s_tap_next_btn = lv_button_create(ctx->scr);
    lv_obj_remove_style_all(s_tap_next_btn);
    lv_obj_set_size(s_tap_next_btn, 466, 228);
    lv_obj_align(s_tap_next_btn, LV_ALIGN_TOP_MID, 0, 50);
    lv_obj_set_clickable(s_tap_next_btn, true);
    lv_obj_set_scrollable(s_tap_next_btn, false);
    lv_obj_add_event_cb(s_tap_next_btn, on_tap_next, LV_EVENT_PRESSED, NULL);
    app_set_hidden(s_tap_next_btn, 1);

    s_zero_btn = app_make_btn(ctx->scr, "Null", on_zero_btn, NULL);
    lv_obj_set_size(s_zero_btn, 84, 36);
    lv_obj_align(s_zero_btn, LV_ALIGN_TOP_MID, -96, 344);
    lv_obj_set_ext_click_area(s_zero_btn, 6);
    app_set_hidden(s_zero_btn, 1);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 84, 36);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, 0, 344);
    lv_obj_set_ext_click_area(s_reset_btn, 6);
    app_set_hidden(s_reset_btn, 1);

    s_top5_btn = app_make_btn(ctx->scr, "Top 5", on_top5_btn, NULL);
    lv_obj_set_size(s_top5_btn, 84, 36);
    lv_obj_align(s_top5_btn, LV_ALIGN_TOP_MID, 96, 344);
    lv_obj_set_ext_click_area(s_top5_btn, 6);
    app_set_hidden(s_top5_btn, 1);

    s_overlay_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_overlay_box, 294, 164);
    lv_obj_align(s_overlay_box, LV_ALIGN_TOP_MID, 0, 154);
    lv_obj_set_style_bg_color(s_overlay_box, lv_color_make(12, 16, 22), 0);
    lv_obj_set_style_bg_opa(s_overlay_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_overlay_box, 16, 0);
    lv_obj_set_style_border_color(s_overlay_box, lv_color_make(120, 228, 168), 0);
    lv_obj_set_style_border_width(s_overlay_box, 2, 0);
    lv_obj_set_scrollable(s_overlay_box, false);
    lv_obj_set_clickable(s_overlay_box, false);
    app_set_hidden(s_overlay_box, 1);

    s_overlay_title = lv_label_create(s_overlay_box);
    lv_obj_set_style_text_color(s_overlay_title, lv_color_make(255, 224, 130), 0);
    lv_obj_set_style_text_font(s_overlay_title, &lv_font_montserrat_20, 0);
    lv_obj_align(s_overlay_title, LV_ALIGN_TOP_MID, 0, 6);

    s_overlay_body = lv_label_create(s_overlay_box);
    lv_obj_set_width(s_overlay_body, 266);
    lv_label_set_long_mode(s_overlay_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_overlay_body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_overlay_body, lv_color_make(238, 232, 220), 0);
    lv_obj_set_style_text_font(s_overlay_body, &lv_font_montserrat_14, 0);
    lv_obj_align(s_overlay_body, LV_ALIGN_TOP_MID, 0, 40);

    s_overlay_btn = app_make_btn(ctx->scr, "WEITER", on_overlay_btn, NULL);
    lv_obj_set_size(s_overlay_btn, 196, 44);
    lv_obj_align(s_overlay_btn, LV_ALIGN_TOP_MID, 0, 298);
    lv_obj_set_ext_click_area(s_overlay_btn, 12);
    app_set_hidden(s_overlay_btn, 1);
}

static void alchemy_enter(void) {
    s_active = 1;
    nvs_load();
    s_imu_ok = imu_qmi8658_init() ? 1 : 0;
    calibrate_zero();
    app_set_hidden(s_layer, 0);
    start_run();
    if (!s_tm) s_tm = lv_timer_create(on_timer, 25, NULL);
    else lv_timer_resume(s_tm);
    ESP_LOGI(TAG, "Alchemie-Kessel aktiv (Best=%lu)", (unsigned long)s_best);
}

static void alchemy_leave(void) {
    s_active = 0;
    hs_picker_close();
    if (s_tm) lv_timer_pause(s_tm);
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_tap_next_btn, 1);
    for (int i = 0; i < ALCH_VIALS; i++) app_set_hidden(s_sel_btn[i], 1);
    app_set_hidden(s_zero_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
}

static void alchemy_side_key(int dir) {
    if (!s_active) return;
    if (dir > 0) {
        if (s_state == ALCH_ST_PLAY) on_tap_next(NULL);
        else on_overlay_btn(NULL);
    } else if (dir < 0 && s_state == ALCH_ST_PLAY) {
        on_tap_next(NULL);
    }
}

const AppDesc k_alchemy_app = {
    .id = "alchemy",
    .title_de = "Alchemie-Kessel",
    .title_en = "Alchemy Cauldron",
    .subtitle_de = "Trank-Braukunst",
    .subtitle_en = "Potion Brewing",
    .accent = 0,
    .init = alchemy_init,
    .enter = alchemy_enter,
    .leave = alchemy_leave,
    .on_side_key = alchemy_side_key,
    .tick = NULL,
};
