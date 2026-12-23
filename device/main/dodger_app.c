#include "dodger_app.h"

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

static const char *TAG = "dodger";
static const char *NVS_NS = "pocket_dodge";

#define DODGE_ARENA_R   150.0f
#define DODGE_CENTER_DY 8
#define DODGE_MAX_FOES  8
#define DODGE_MAX_HP    3

typedef enum {
    DDG_ST_PLAY = 0,
    DDG_ST_OVER = 1,
    DDG_ST_TOP5 = 2
} DodgeState;

typedef struct {
    int active;
    float x, y, vx, vy;
} Hazard;

static int s_active = 0;
static DodgeState s_state = DDG_ST_PLAY;
static int s_hp = DODGE_MAX_HP;
static uint32_t s_coins = 0;
static uint32_t s_elapsed_ms = 0;
static uint32_t s_best = 0;
static HsTable s_hs;
static int s_hs_submitted = 0;

static float s_px = 0.0f, s_py = 0.0f;
static float s_zero_x = 0.0f, s_zero_y = 0.0f;
static float s_grace_s = 0.0f;
static float s_spawn_s = 0.9f;
static float s_cx = 60.0f, s_cy = -40.0f;
static Hazard s_foes[DODGE_MAX_FOES];
static uint32_t s_last_tick_ms = 0;
static uint32_t s_last_hud_sec = UINT32_MAX;
static int s_imu_ok = 0;

static lv_obj_t *s_layer;
static lv_obj_t *s_hud_lab;
static lv_obj_t *s_hp_dot[DODGE_MAX_HP];
static lv_obj_t *s_player;
static lv_obj_t *s_coin;
static lv_obj_t *s_foe_obj[DODGE_MAX_FOES];
static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

static lv_obj_t *s_zero_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_overlay_btn;
static lv_timer_t *s_tm;

static uint32_t now_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static uint32_t calc_score(void) {
    return (s_elapsed_ms / 1000u) * 10u + s_coins * 15u;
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
        s_zero_x = -ay;
        s_zero_y = -ax;
    }
}

static void place_coin(void) {
    float ang = (float)(esp_random() % 360u) * 0.01745329f;
    float r = 24.0f + (float)(esp_random() % 102u);
    s_cx = r * cosf(ang);
    s_cy = r * sinf(ang);
    lv_obj_align(s_coin, LV_ALIGN_CENTER, (int)lroundf(s_cx), (int)lroundf(s_cy) + DODGE_CENTER_DY);
}

static void spawn_foe(void) {
    for (int i = 0; i < DODGE_MAX_FOES; i++) {
        if (!s_foes[i].active) {
            float ang = (float)(esp_random() % 360u) * 0.01745329f;
            s_foes[i].x = (DODGE_ARENA_R - 4.0f) * cosf(ang);
            s_foes[i].y = (DODGE_ARENA_R - 4.0f) * sinf(ang);
            float dx = s_px - s_foes[i].x;
            float dy = s_py - s_foes[i].y;
            float d = sqrtf(dx * dx + dy * dy);
            if (d < 1.0f) d = 1.0f;
            float spd = 85.0f + (float)(s_elapsed_ms / 1000u) * 3.5f;
            if (spd > 215.0f) spd = 215.0f;
            s_foes[i].vx = (dx / d) * spd;
            s_foes[i].vy = (dy / d) * spd;
            s_foes[i].active = 1;
            app_set_hidden(s_foe_obj[i], 0);
            return;
        }
    }
}

static void render_hud(void) {
    char buf[48];
    snprintf(buf, sizeof(buf), "%lus  |  %lug  |  %lu P",
             (unsigned long)(s_elapsed_ms / 1000u),
             (unsigned long)s_coins,
             (unsigned long)calc_score());
    lv_label_set_text(s_hud_lab, buf);
    for (int i = 0; i < DODGE_MAX_HP; i++) {
        lv_obj_set_style_bg_color(s_hp_dot[i],
                                  (i < s_hp) ? lv_color_make(240, 68, 76)
                                             : lv_color_make(54, 34, 40),
                                  0);
    }
    app_set_btn_text(s_zero_btn, app_tr("Null", "Zero"));
    app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    app_set_btn_text(s_top5_btn, "Top 5");
}

static void show_overlay(int show, const char *title, const char *body, const char *btn, int accent) {
    app_set_hidden(s_overlay_box, !show);
    app_set_hidden(s_overlay_btn, !show);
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

static void start_run(void) {
    s_state = DDG_ST_PLAY;
    s_hp = DODGE_MAX_HP;
    s_coins = 0;
    s_elapsed_ms = 0;
    s_hs_submitted = 0;
    s_px = 0.0f;
    s_py = 0.0f;
    s_grace_s = 0.8f;
    s_spawn_s = 0.9f;
    s_last_tick_ms = now_ms();
    s_last_hud_sec = UINT32_MAX;
    for (int i = 0; i < DODGE_MAX_FOES; i++) {
        s_foes[i].active = 0;
        app_set_hidden(s_foe_obj[i], 1);
    }
    app_set_hidden(s_player, 0);
    lv_obj_align(s_player, LV_ALIGN_CENTER, 0, DODGE_CENTER_DY);
    place_coin();
    show_overlay(0, "", "", "", 0);
    render_hud();
}

static void on_dodge_hs_done(const char *name4, void *ud) {
    (void)ud;
    if (!s_active) return;
    uint32_t sc = calc_score();
    hs_insert(&s_hs, name4, sc, (uint16_t)(s_elapsed_ms / 1000u));
    hs_save(NVS_NS, &s_hs);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = DDG_ST_OVER;
    show_overlay(1, app_tr("TOP 5 FLUCHT", "TOP 5 DODGER"), body,
                 app_tr("NOCHMAL", "AGAIN"), 1);
}

static void on_timer(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || s_state != DDG_ST_PLAY || app_host_is_screen_off()) {
        s_last_tick_ms = now_ms();
        return;
    }
    uint32_t now = now_ms();
    uint32_t dt_ms = now - s_last_tick_ms;
    s_last_tick_ms = now;
    if (dt_ms > 60u) dt_ms = 60u;
    float dt = (float)dt_ms / 1000.0f;

    s_elapsed_ms += dt_ms;
    if (s_grace_s > 0.0f) {
        s_grace_s -= dt;
        app_set_hidden(s_player, ((int)(s_grace_s * 14.0f) & 1) ? 1 : 0);
    } else {
        app_set_hidden(s_player, 0);
    }

    if (s_imu_ok) {
        float ax = 0.0f, ay = 0.0f, az = 1.0f;
        if (imu_qmi8658_read_accel(&ax, &ay, &az)) {
            float gx = -ay - s_zero_x;
            float gy = -ax - s_zero_y;
            if (fabsf(gx) < 0.03f) gx = 0.0f;
            if (fabsf(gy) < 0.03f) gy = 0.0f;
            if (fabsf(gx) > 0.08f || fabsf(gy) > 0.08f) app_host_notify_activity();
            s_px += gx * 360.0f * dt;
            s_py += gy * 360.0f * dt;
            float r = sqrtf(s_px * s_px + s_py * s_py);
            float max_r = DODGE_ARENA_R - 12.0f;
            if (r > max_r) {
                s_px *= max_r / r;
                s_py *= max_r / r;
            }
        }
    }
    lv_obj_align(s_player, LV_ALIGN_CENTER, (int)lroundf(s_px), (int)lroundf(s_py) + DODGE_CENTER_DY);

    /* Muenze einsammeln */
    float cdx = s_px - s_cx, cdy = s_py - s_cy;
    if (cdx * cdx + cdy * cdy <= 20.0f * 20.0f) {
        s_coins++;
        app_audio_play(APP_SFX_COINS);
        place_coin();
        render_hud();
    }

    /* Feuerbaelle spawnen & bewegen */
    s_spawn_s -= dt;
    if (s_spawn_s <= 0.0f) {
        spawn_foe();
        float interval = 1.15f - (float)(s_elapsed_ms / 1000u) * 0.015f;
        if (interval < 0.42f) interval = 0.42f;
        s_spawn_s = interval;
    }

    for (int i = 0; i < DODGE_MAX_FOES; i++) {
        if (!s_foes[i].active) continue;
        s_foes[i].x += s_foes[i].vx * dt;
        s_foes[i].y += s_foes[i].vy * dt;
        float r2 = s_foes[i].x * s_foes[i].x + s_foes[i].y * s_foes[i].y;
        if (r2 > (DODGE_ARENA_R + 18.0f) * (DODGE_ARENA_R + 18.0f)) {
            s_foes[i].active = 0;
            app_set_hidden(s_foe_obj[i], 1);
            continue;
        }
        lv_obj_align(s_foe_obj[i], LV_ALIGN_CENTER,
                     (int)lroundf(s_foes[i].x), (int)lroundf(s_foes[i].y) + DODGE_CENTER_DY);

        if (s_grace_s <= 0.0f) {
            float dx = s_px - s_foes[i].x, dy = s_py - s_foes[i].y;
            if (dx * dx + dy * dy <= 16.0f * 16.0f) {
                s_hp--;
                s_foes[i].active = 0;
                app_set_hidden(s_foe_obj[i], 1);
                s_grace_s = 1.0f;
                app_audio_play(APP_SFX_TRAP);
                render_hud();
                if (s_hp <= 0) {
                    uint32_t sc = calc_score();
                    if (sc > s_best) s_best = sc;
                    nvs_save();
                    s_state = DDG_ST_OVER;
                    app_audio_play(APP_SFX_GAME_OVER);
                    if (!s_hs_submitted && hs_qualifies(&s_hs, sc)) {
                        s_hs_submitted = 1;
                        char sub[64];
                        snprintf(sub, sizeof(sub), app_tr("Punkte: %lu", "Score: %lu"), (unsigned long)sc);
                        show_overlay(0, "", "", "", 0);
                        app_set_hidden(s_zero_btn, 1);
                        app_set_hidden(s_reset_btn, 1);
                        app_set_hidden(s_top5_btn, 1);
                        hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_dodge_hs_done, NULL);
                    } else {
                        char body[128];
                        snprintf(body, sizeof(body),
                                 app_tr("Zeit: %lus | Muenzen: %lu\nPunkte: %lu\nBestwert: %lu P",
                                        "Time: %lus | Coins: %lu\nScore: %lu\nBest: %lu pts"),
                                 (unsigned long)(s_elapsed_ms / 1000u),
                                 (unsigned long)s_coins,
                                 (unsigned long)sc,
                                 (unsigned long)s_best);
                        show_overlay(1, app_tr("GETROFFEN!", "DEFEATED!"), body,
                                     app_tr("NOCHMAL", "AGAIN"), 2);
                    }
                    return;
                }
            }
        }
    }

    uint32_t cur_sec = s_elapsed_ms / 1000u;
    if (cur_sec != s_last_hud_sec) {
        s_last_hud_sec = cur_sec;
        render_hud();
    }
}

static void on_zero(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    calibrate_zero();
    app_audio_play(APP_SFX_CLICK);
}

static void on_reset(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    start_run();
}

static void on_top5(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != DDG_ST_PLAY) return;
    app_audio_play(APP_SFX_CLICK);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = DDG_ST_TOP5;
    show_overlay(1, app_tr("TOP 5 FLUCHT", "TOP 5 DODGER"), body,
                 app_tr("SCHLIESSEN", "CLOSE"), 0);
}

static void on_overlay(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    if (s_state == DDG_ST_TOP5) {
        s_state = DDG_ST_PLAY;
        s_last_tick_ms = now_ms();
        show_overlay(0, "", "", "", 0);
    } else start_run();
}

static void dodger_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(14, 10, 20), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *arena = lv_obj_create(s_layer);
    lv_obj_remove_style_all(arena);
    lv_obj_set_size(arena, (int)(DODGE_ARENA_R * 2.0f) + 12, (int)(DODGE_ARENA_R * 2.0f) + 12);
    lv_obj_set_style_radius(arena, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(arena, lv_color_make(22, 16, 30), 0);
    lv_obj_set_style_bg_opa(arena, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(arena, lv_color_make(188, 128, 72), 0);
    lv_obj_set_style_border_width(arena, 3, 0);
    lv_obj_align(arena, LV_ALIGN_CENTER, 0, DODGE_CENTER_DY);
    lv_obj_set_clickable(arena, false);

    lv_obj_t *hc = app_make_chip(s_layer, 1);
    lv_obj_set_size(hc, 250, 24);
    lv_obj_set_style_pad_all(hc, 0, 0);
    lv_obj_align(hc, LV_ALIGN_TOP_MID, 0, 48);
    s_hud_lab = lv_label_create(hc);
    lv_obj_set_style_text_font(s_hud_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_align(s_hud_lab, LV_ALIGN_LEFT_MID, 54, 0);

    for (int i = 0; i < DODGE_MAX_HP; i++) {
        lv_obj_t *h = lv_obj_create(hc);
        lv_obj_remove_style_all(h);
        lv_obj_set_size(h, 10, 10);
        lv_obj_set_style_radius(h, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(h, lv_color_make(240, 68, 76), 0);
        lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
        lv_obj_align(h, LV_ALIGN_LEFT_MID, 10 + i * 13, 0);
        lv_obj_set_clickable(h, false);
        s_hp_dot[i] = h;
    }

    s_coin = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_coin);
    lv_obj_set_size(s_coin, 16, 16);
    lv_obj_set_style_radius(s_coin, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_coin, lv_color_make(252, 204, 58), 0);
    lv_obj_set_style_bg_opa(s_coin, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_coin, lv_color_make(255, 244, 184), 0);
    lv_obj_set_style_border_width(s_coin, 2, 0);
    lv_obj_set_clickable(s_coin, false);

    for (int i = 0; i < DODGE_MAX_FOES; i++) {
        lv_obj_t *f = lv_obj_create(s_layer);
        lv_obj_remove_style_all(f);
        lv_obj_set_size(f, 18, 18);
        lv_obj_set_style_radius(f, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(f, lv_color_make(246, 92, 34), 0);
        lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(f, lv_color_make(255, 224, 92), 0);
        lv_obj_set_style_border_width(f, 2, 0);
        lv_obj_set_clickable(f, false);
        app_set_hidden(f, 1);
        s_foe_obj[i] = f;
    }

    s_player = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_player);
    lv_obj_set_size(s_player, 20, 20);
    lv_obj_set_style_radius(s_player, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_player, lv_color_make(102, 228, 255), 0);
    lv_obj_set_style_bg_opa(s_player, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_player, lv_color_white(), 0);
    lv_obj_set_style_border_width(s_player, 2, 0);
    lv_obj_set_clickable(s_player, false);

    s_zero_btn = app_make_btn(ctx->scr, "Null", on_zero, NULL);
    lv_obj_set_size(s_zero_btn, 76, 32);
    lv_obj_align(s_zero_btn, LV_ALIGN_TOP_MID, -84, 404);
    lv_obj_set_ext_click_area(s_zero_btn, 10);
    app_set_hidden(s_zero_btn, 1);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset, NULL);
    lv_obj_set_size(s_reset_btn, 76, 32);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, 0, 404);
    lv_obj_set_ext_click_area(s_reset_btn, 10);
    app_set_hidden(s_reset_btn, 1);

    s_top5_btn = app_make_btn(ctx->scr, "Top 5", on_top5, NULL);
    lv_obj_set_size(s_top5_btn, 76, 32);
    lv_obj_align(s_top5_btn, LV_ALIGN_TOP_MID, 84, 404);
    lv_obj_set_ext_click_area(s_top5_btn, 10);
    app_set_hidden(s_top5_btn, 1);

    s_overlay_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_overlay_box, 294, 164);
    lv_obj_align(s_overlay_box, LV_ALIGN_TOP_MID, 0, 154);
    lv_obj_set_style_bg_color(s_overlay_box, lv_color_make(14, 10, 20), 0);
    lv_obj_set_style_bg_opa(s_overlay_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_overlay_box, 16, 0);
    lv_obj_set_style_border_color(s_overlay_box, lv_color_make(244, 146, 86), 0);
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
    lv_obj_set_style_text_color(s_overlay_body, lv_color_make(242, 232, 212), 0);
    lv_obj_set_style_text_font(s_overlay_body, &lv_font_montserrat_14, 0);
    lv_obj_align(s_overlay_body, LV_ALIGN_TOP_MID, 0, 40);

    s_overlay_btn = app_make_btn(ctx->scr, "NOCHMAL", on_overlay, NULL);
    lv_obj_set_size(s_overlay_btn, 196, 44);
    lv_obj_align(s_overlay_btn, LV_ALIGN_TOP_MID, 0, 298);
    lv_obj_set_ext_click_area(s_overlay_btn, 12);
    app_set_hidden(s_overlay_btn, 1);
}

static void dodger_enter(void) {
    s_active = 1;
    nvs_load();
    s_imu_ok = imu_qmi8658_init() ? 1 : 0;
    calibrate_zero();
    app_set_hidden(s_layer, 0);
    start_run();
    if (!s_tm) s_tm = lv_timer_create(on_timer, 20, NULL);
    else lv_timer_resume(s_tm);
    ESP_LOGI(TAG, "Katakomben-Flucht aktiv (Best=%lu)", (unsigned long)s_best);
}

static void dodger_leave(void) {
    s_active = 0;
    hs_picker_close();
    if (s_tm) lv_timer_pause(s_tm);
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_zero_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
}

static void dodger_side_key(int dir) {
    if (!s_active) return;
    if (dir < 0) calibrate_zero();
    else if (dir > 0 && s_state != DDG_ST_PLAY) start_run();
}

const AppDesc k_dodger_app = {
    .id = "dodger",
    .title_de = "Katakomben-Flucht",
    .title_en = "Rune Dodger",
    .subtitle_de = "Feuerball-Arena",
    .subtitle_en = "Fireball Survival",
    .accent = 0,
    .init = dodger_init,
    .enter = dodger_enter,
    .leave = dodger_leave,
    .on_side_key = dodger_side_key,
    .tick = NULL,
};
