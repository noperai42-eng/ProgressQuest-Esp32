#include "archery_app.h"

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

static const char *TAG = "archery";
static const char *NVS_NS = "pocket_arch";

#define ARCH_ARROWS     5
#define ARCH_CENTER_DY  6
#define ARCH_R_MAX      154.0f

typedef enum {
    ARCH_ST_AIM = 0,
    ARCH_ST_DONE = 1,
    ARCH_ST_TOP5 = 2
} ArchState;

static int s_active = 0;
static ArchState s_state = ARCH_ST_AIM;
static int s_arrow = 0;
static uint32_t s_score = 0;
static uint32_t s_best = 0;
static int s_bull_streak = 0;
static int s_last_pts = 0;
static HsTable s_hs;
static int s_hs_submitted = 0;

static float s_ax = 0.0f, s_ay = 0.0f;
static float s_vx = 0.0f, s_vy = 0.0f;
static float s_zero_x = 0.0f, s_zero_y = 0.0f;
static float s_wind_x = 0.0f, s_wind_y = 0.0f;
static float s_sway_t = 0.0f;
static float s_aim_time = 0.0f;
static uint32_t s_last_tick_ms = 0;
static int s_imu_ok = 0;

static lv_obj_t *s_layer;
static lv_obj_t *s_hud_lab;
static lv_obj_t *s_wind_lab;
static lv_obj_t *s_cross;
static lv_obj_t *s_hit_dot[ARCH_ARROWS];
static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

static lv_obj_t *s_fire_btn;
static lv_obj_t *s_zero_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_overlay_btn;
static lv_timer_t *s_tm;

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
        s_zero_x = -ay;
        s_zero_y = -ax;
    }
}

static void roll_wind(void) {
    s_wind_x = ((float)(int)(esp_random() % 125u) - 62.0f); /* px drift */
    if (fabsf(s_wind_x) < 10.0f) {
        s_wind_x = (s_wind_x >= 0.0f) ? 14.0f : -14.0f;
    }
    s_wind_y = ((float)(int)(esp_random() % 69u) - 34.0f);
}

static void render_hud(void) {
    char buf[64];
    snprintf(buf, sizeof(buf), app_tr("Pfeil %d/%d | %lu P", "Arrow %d/%d | %lu pts"),
             (s_arrow < ARCH_ARROWS) ? (s_arrow + 1) : ARCH_ARROWS,
             ARCH_ARROWS, (unsigned long)s_score);
    lv_label_set_text(s_hud_lab, buf);

    const char *hdir = (s_wind_x > 10.0f) ? "->" : ((s_wind_x < -10.0f) ? "<-" : "--");
    const char *vdir = (s_wind_y < -8.0f) ? "^" : ((s_wind_y > 8.0f) ? "v" : "-");
    float mag = sqrtf(s_wind_x * s_wind_x + s_wind_y * s_wind_y) * 0.1f;
    snprintf(buf, sizeof(buf), "Wind: %s %s %.1f", hdir, vdir, mag);
    lv_label_set_text(s_wind_lab, buf);

    app_set_btn_text(s_zero_btn, app_tr("Null", "Zero"));
    app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    app_set_btn_text(s_top5_btn, "Top 5");
}

static void show_overlay(int show, const char *title, const char *body, const char *btn, int accent) {
    app_set_hidden(s_overlay_box, !show);
    app_set_hidden(s_overlay_btn, !show);
    app_set_hidden(s_fire_btn, show);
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
    s_state = ARCH_ST_AIM;
    s_arrow = 0;
    s_score = 0;
    s_bull_streak = 0;
    s_last_pts = 0;
    s_hs_submitted = 0;
    s_ax = 0.0f;
    s_ay = 0.0f;
    s_vx = 0.0f;
    s_vy = 0.0f;
    s_aim_time = 0.0f;
    s_last_tick_ms = now_ms();
    for (int i = 0; i < ARCH_ARROWS; i++) app_set_hidden(s_hit_dot[i], 1);
    app_set_hidden(s_cross, 0);
    roll_wind();
    show_overlay(0, "", "", "", 0);
    render_hud();
}

static void on_arch_hs_done(const char *name4, void *ud) {
    (void)ud;
    if (!s_active) return;
    hs_insert(&s_hs, name4, s_score, (uint16_t)ARCH_ARROWS);
    hs_save(NVS_NS, &s_hs);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = ARCH_ST_DONE;
    show_overlay(1, app_tr("TOP 5 SCHUETZEN", "TOP 5 ARCHERS"), body,
                 app_tr("NOCHMAL", "AGAIN"), 1);
}

static void shoot_arrow(void) {
    if (!s_active || s_state != ARCH_ST_AIM || s_arrow >= ARCH_ARROWS) return;
    app_host_notify_activity();
    app_audio_play(APP_SFX_BOW_SHOT);

    float lx = clampf(s_ax + s_wind_x, -165.0f, 165.0f);
    float ly = clampf(s_ay + s_wind_y, -165.0f, 165.0f);
    lv_obj_align(s_hit_dot[s_arrow], LV_ALIGN_CENTER, (int)lroundf(lx), (int)lroundf(ly) + ARCH_CENTER_DY);
    app_set_hidden(s_hit_dot[s_arrow], 0);

    float dist = sqrtf(lx * lx + ly * ly);
    int pts = 0;
    if (dist <= 22.0f) {
        pts = 10;
        s_bull_streak++;
        if (s_bull_streak >= 2) pts += 5;
        app_audio_play(APP_SFX_NAT20);
    } else {
        s_bull_streak = 0;
        if (dist <= 52.0f) pts = 8;
        else if (dist <= 86.0f) pts = 6;
        else if (dist <= 120.0f) pts = 4;
        else if (dist <= 156.0f) pts = 2;
        app_audio_play(APP_SFX_ARROW_HIT);
    }
    s_last_pts = pts;
    s_score += (uint32_t)pts;
    s_arrow++;
    s_aim_time = 0.0f;

    if (s_arrow >= ARCH_ARROWS) {
        app_set_hidden(s_cross, 1);
        if (s_score > s_best) s_best = s_score;
        nvs_save();
        s_state = ARCH_ST_DONE;
        render_hud();
        if (!s_hs_submitted && hs_qualifies(&s_hs, s_score)) {
            s_hs_submitted = 1;
            char sub[64];
            snprintf(sub, sizeof(sub), app_tr("Punkte: %lu", "Score: %lu"), (unsigned long)s_score);
            show_overlay(0, "", "", "", 0);
            app_set_hidden(s_fire_btn, 1);
            app_set_hidden(s_zero_btn, 1);
            app_set_hidden(s_reset_btn, 1);
            app_set_hidden(s_top5_btn, 1);
            hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_arch_hs_done, NULL);
        } else {
            char body[144];
            snprintf(body, sizeof(body),
                     app_tr("Letzter Schuss: %d P\nGesamt: %lu P\nBestwert: %lu P",
                            "Last shot: %d pts\nTotal: %lu pts\nBest: %lu pts"),
                     s_last_pts, (unsigned long)s_score, (unsigned long)s_best);
            show_overlay(1, app_tr("RUNDE FERTIG!", "ROUND DONE!"), body,
                         app_tr("NOCHMAL", "AGAIN"), 1);
        }
    } else {
        roll_wind();
        render_hud();
    }
}

static void on_timer(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || s_state != ARCH_ST_AIM || app_host_is_screen_off()) {
        s_last_tick_ms = now_ms();
        return;
    }
    uint32_t now = now_ms();
    uint32_t dt_ms = now - s_last_tick_ms;
    s_last_tick_ms = now;
    if (dt_ms > 60u) dt_ms = 60u;
    float dt = (float)dt_ms / 1000.0f;
    s_sway_t += dt;
    s_aim_time += dt;

    float tx = 0.0f, ty = 0.0f;
    if (s_imu_ok) {
        float ax = 0.0f, ay = 0.0f, az = 1.0f;
        if (imu_qmi8658_read_accel(&ax, &ay, &az)) {
            tx = (-ay - s_zero_x) * 420.0f;
            ty = (-ax - s_zero_y) * 420.0f;
        }
    }
    float fatigue = 1.0f + clampf((s_aim_time - 2.0f) * 0.16f, 0.0f, 0.85f);
    tx += (sinf(s_sway_t * 2.3f) * 16.0f + sinf(s_sway_t * 5.7f + 0.9f) * 7.5f) * fatigue
          + s_wind_x * 0.14f * sinf(s_sway_t * 3.1f);
    ty += (cosf(s_sway_t * 1.9f) * 14.0f + cosf(s_sway_t * 4.9f + 1.7f) * 6.5f) * fatigue
          + s_wind_y * 0.14f * cosf(s_sway_t * 2.7f);

    float gx = clampf(tx, -ARCH_R_MAX, ARCH_R_MAX);
    float gy = clampf(ty, -ARCH_R_MAX, ARCH_R_MAX);
    float damp = expf(-5.8f * dt);
    s_vx = (s_vx + (gx - s_ax) * 26.0f * dt) * damp;
    s_vy = (s_vy + (gy - s_ay) * 26.0f * dt) * damp;
    s_ax = clampf(s_ax + s_vx * dt, -ARCH_R_MAX, ARCH_R_MAX);
    s_ay = clampf(s_ay + s_vy * dt, -ARCH_R_MAX, ARCH_R_MAX);
    lv_obj_align(s_cross, LV_ALIGN_CENTER, (int)lroundf(s_ax), (int)lroundf(s_ay) + ARCH_CENTER_DY);
}

static void on_fire(lv_event_t *e) {
    (void)e;
    shoot_arrow();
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
    if (!s_active || s_state != ARCH_ST_AIM) return;
    app_audio_play(APP_SFX_CLICK);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = ARCH_ST_TOP5;
    show_overlay(1, app_tr("TOP 5 SCHUETZEN", "TOP 5 ARCHERS"), body,
                 app_tr("SCHLIESSEN", "CLOSE"), 0);
}

static void on_overlay(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    if (s_state == ARCH_ST_TOP5) {
        s_state = ARCH_ST_AIM;
        show_overlay(0, "", "", "", 0);
    } else start_run();
}

static lv_obj_t *make_ring(lv_obj_t *p, int d, lv_color_t bg, lv_color_t bd) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, d, d);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(o, bd, 0);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_align(o, LV_ALIGN_CENTER, 0, ARCH_CENTER_DY);
    lv_obj_set_clickable(o, false);
    return o;
}

static void archery_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(12, 20, 14), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    make_ring(s_layer, 312, lv_color_make(228, 224, 212), lv_color_make(60, 56, 48));
    make_ring(s_layer, 248, lv_color_make(30, 30, 36), lv_color_make(180, 180, 180));
    make_ring(s_layer, 184, lv_color_make(46, 118, 210), lv_color_make(180, 210, 245));
    make_ring(s_layer, 120, lv_color_make(212, 48, 52), lv_color_make(250, 186, 180));
    make_ring(s_layer, 46,  lv_color_make(250, 206, 54), lv_color_make(255, 244, 178));

    lv_obj_t *hc = app_make_chip(s_layer, 1);
    lv_obj_set_size(hc, 230, 24);
    lv_obj_set_style_pad_all(hc, 0, 0);
    lv_obj_align(hc, LV_ALIGN_TOP_MID, 0, 48);
    s_hud_lab = lv_label_create(hc);
    lv_obj_set_style_text_font(s_hud_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_center(s_hud_lab);

    lv_obj_t *wc = app_make_chip(s_layer, 0);
    lv_obj_set_size(wc, 172, 22);
    lv_obj_set_style_pad_all(wc, 0, 0);
    lv_obj_align(wc, LV_ALIGN_TOP_MID, 0, 76);
    s_wind_lab = lv_label_create(wc);
    lv_obj_set_style_text_font(s_wind_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_wind_lab, lv_color_make(174, 226, 255), 0);
    lv_obj_center(s_wind_lab);

    for (int i = 0; i < ARCH_ARROWS; i++) {
        lv_obj_t *d = lv_obj_create(s_layer);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 10, 10);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_make(244, 244, 244), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(d, lv_color_black(), 0);
        lv_obj_set_style_border_width(d, 2, 0);
        lv_obj_set_clickable(d, false);
        app_set_hidden(d, 1);
        s_hit_dot[i] = d;
    }

    s_cross = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_cross);
    lv_obj_set_size(s_cross, 26, 26);
    lv_obj_set_style_radius(s_cross, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_cross, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(s_cross, lv_color_make(96, 255, 168), 0);
    lv_obj_set_style_border_width(s_cross, 3, 0);
    lv_obj_set_clickable(s_cross, false);

    s_fire_btn = lv_button_create(ctx->scr);
    lv_obj_remove_style_all(s_fire_btn);
    lv_obj_set_size(s_fire_btn, 466, 338);
    lv_obj_align(s_fire_btn, LV_ALIGN_TOP_MID, 0, 58);
    lv_obj_set_clickable(s_fire_btn, true);
    lv_obj_add_event_cb(s_fire_btn, on_fire, LV_EVENT_PRESSED, NULL);
    app_set_hidden(s_fire_btn, 1);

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
    lv_obj_set_style_bg_color(s_overlay_box, lv_color_make(12, 20, 14), 0);
    lv_obj_set_style_bg_opa(s_overlay_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_overlay_box, 16, 0);
    lv_obj_set_style_border_color(s_overlay_box, lv_color_make(244, 198, 76), 0);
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

static void archery_enter(void) {
    s_active = 1;
    nvs_load();
    s_imu_ok = imu_qmi8658_init() ? 1 : 0;
    calibrate_zero();
    app_set_hidden(s_layer, 0);
    start_run();
    if (!s_tm) s_tm = lv_timer_create(on_timer, 20, NULL);
    else lv_timer_resume(s_tm);
    ESP_LOGI(TAG, "Bogen-Turnier aktiv (Best=%lu)", (unsigned long)s_best);
}

static void archery_leave(void) {
    s_active = 0;
    hs_picker_close();
    if (s_tm) lv_timer_pause(s_tm);
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_fire_btn, 1);
    app_set_hidden(s_zero_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
}

static void archery_side_key(int dir) {
    if (!s_active) return;
    if (dir > 0) {
        if (s_state == ARCH_ST_AIM) shoot_arrow();
        else start_run();
    } else if (dir < 0) {
        calibrate_zero();
    }
}

const AppDesc k_archery_app = {
    .id = "archery",
    .title_de = "Bogen-Turnier",
    .title_en = "Archery Duel",
    .subtitle_de = "Zielscheibe & Wind",
    .subtitle_en = "Target & Wind",
    .accent = 0,
    .init = archery_init,
    .enter = archery_enter,
    .leave = archery_leave,
    .on_side_key = archery_side_key,
    .tick = NULL,
};
