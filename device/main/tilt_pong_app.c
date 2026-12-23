#include "tilt_pong_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "imu_qmi8658.h"
#include "nvs.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

static const char *TAG = "tilt_pong";
static const char *NVS_NS = "pocket_tpong";

#define TBL_W       280.0f
#define TBL_H       308.0f
#define TBL_L       93.0f
#define TBL_R       373.0f
#define TBL_T       74.0f
#define TBL_B       382.0f
#define TBL_MID_X   233.0f
#define TBL_MID_Y   228.0f

#define YOU_W       76.0f
#define AI_W        72.0f
#define PAD_H       14.0f
#define YOU_Y       358.0f
#define AI_Y        98.0f
#define BALL_R      9.0f

#define WIN_GOALS   5
#define MAX_SPEED   9.2f

static int s_active = 0;
static int s_game_over = 0;
static int s_pause_ticks = 0;
static int s_score_ai = 0;
static int s_score_you = 0;
static int s_cur_streak = 0;
static uint32_t s_wins = 0;
static uint32_t s_best_streak = 0;

/* IMU Kalibrierung */
static float s_zero_y = 0.0f;
static float s_filt_tilt = 0.0f;

/* Physik */
static float s_bx = TBL_MID_X, s_by = TBL_MID_Y;
static float s_vx = 0.0f, s_vy = 0.0f;
static float s_you_x = TBL_MID_X;
static float s_ai_x = TBL_MID_X;
static int s_wall_cd = 0;
static int s_hit_cd = 0;

/* UI */
static lv_obj_t *s_layer;
static lv_obj_t *s_score_lab;
static lv_obj_t *s_you_obj;
static lv_obj_t *s_ai_obj;
static lv_obj_t *s_ball_obj;
static lv_obj_t *s_banner;
static lv_obj_t *s_banner_lab;
static lv_obj_t *s_zero_btn;
static lv_obj_t *s_reset_btn;
static lv_timer_t *s_tm;

static float clampf(float v, float lo, float hi) {
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

static void nvs_load(void) {
    s_wins = 0;
    s_best_streak = 0;
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint32_t w = 0, b = 0;
        if (nvs_get_u32(h, "wins", &w) == ESP_OK) {
            s_wins = w;
        }
        if (nvs_get_u32(h, "best_streak", &b) == ESP_OK) {
            s_best_streak = b;
        }
        nvs_close(h);
    }
}

static void nvs_save(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u32(h, "wins", s_wins);
        (void)nvs_set_u32(h, "best_streak", s_best_streak);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static void calibrate_zero(void) {
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    if (imu_qmi8658_ready() && imu_qmi8658_read_accel(&ax, &ay, &az)) {
        s_zero_y = ay;
        s_filt_tilt = 0.0f;
    }
}

static void update_sprites(void) {
    lv_obj_set_pos(s_you_obj, (int32_t)(s_you_x - YOU_W * 0.5f), (int32_t)(YOU_Y - PAD_H * 0.5f));
    lv_obj_set_pos(s_ai_obj, (int32_t)(s_ai_x - AI_W * 0.5f), (int32_t)(AI_Y - PAD_H * 0.5f));
    lv_obj_set_pos(s_ball_obj, (int32_t)(s_bx - BALL_R), (int32_t)(s_by - BALL_R));
}

static void update_hud(void) {
    char buf[64];
    snprintf(buf, sizeof(buf),
             app_tr("KI %d : %d DU | Serie: %lu", "AI %d : %d YOU | Best: %lu"),
             s_score_ai, s_score_you, (unsigned long)s_best_streak);
    lv_label_set_text(s_score_lab, buf);
    app_set_btn_text(s_zero_btn, app_tr("Null", "Zero"));
    app_set_btn_text(s_reset_btn, s_game_over ? app_tr("Nochmal", "Again")
                                              : app_tr("Neu", "Reset"));
}

static void serve_ball(int toward_you) {
    s_bx = TBL_MID_X;
    s_by = TBL_MID_Y;
    float ang = ((float)(esp_random() % 56u) - 28.0f) * 0.017453f;
    float spd = 3.8f;
    s_vx = sinf(ang) * spd;
    s_vy = cosf(ang) * (toward_you ? spd : -spd);
    s_pause_ticks = 22;
}

static void reset_match(void) {
    s_score_ai = 0;
    s_score_you = 0;
    s_game_over = 0;
    s_you_x = TBL_MID_X;
    s_ai_x = TBL_MID_X;
    s_filt_tilt = 0.0f;
    app_set_hidden(s_banner, 1);
    serve_ball((int)(esp_random() & 1u));
    update_sprites();
    update_hud();
}

static void pong_tick(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || s_game_over || app_host_is_screen_off()) {
        return;
    }
    if (s_wall_cd > 0) {
        s_wall_cd--;
    }
    if (s_hit_cd > 0) {
        s_hit_cd--;
    }

    /* IMU-Steuerung: bewährte Achse aus Catacomb Maze (-ay = links/rechts) */
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    if (imu_qmi8658_ready() && imu_qmi8658_read_accel(&ax, &ay, &az)) {
        float raw = -(ay - s_zero_y);
        if (fabsf(raw) < 0.025f) {
            raw = 0.0f;
        }
        s_filt_tilt += (raw - s_filt_tilt) * 0.35f;
        if (fabsf(s_filt_tilt) > 0.08f) {
            app_host_notify_activity();
        }
        s_you_x += s_filt_tilt * 22.0f;
        s_you_x = clampf(s_you_x, TBL_L + YOU_W * 0.5f, TBL_R - YOU_W * 0.5f);
    }

    /* KI oben */
    float ai_spd = 3.6f + (float)s_score_you * 0.25f;
    float target_x = (s_vy < 0.0f) ? s_bx : TBL_MID_X;
    float dx_ai = target_x - s_ai_x;
    if (fabsf(dx_ai) > ai_spd) {
        s_ai_x += (dx_ai > 0.0f) ? ai_spd : -ai_spd;
    } else {
        s_ai_x = target_x;
    }
    s_ai_x = clampf(s_ai_x, TBL_L + AI_W * 0.5f, TBL_R - AI_W * 0.5f);

    if (s_pause_ticks > 0) {
        s_pause_ticks--;
        update_sprites();
        return;
    }

    s_bx += s_vx;
    s_by += s_vy;

    /* Seitliche Banden */
    if (s_bx - BALL_R < TBL_L) {
        s_bx = TBL_L + BALL_R;
        s_vx = fabsf(s_vx);
        if (s_wall_cd <= 0) {
            app_audio_play(APP_SFX_WALL_BUMP);
            s_wall_cd = 5;
        }
    } else if (s_bx + BALL_R > TBL_R) {
        s_bx = TBL_R - BALL_R;
        s_vx = -fabsf(s_vx);
        if (s_wall_cd <= 0) {
            app_audio_play(APP_SFX_WALL_BUMP);
            s_wall_cd = 5;
        }
    }

    /* Spieler-Schlaeger (unten) */
    if (s_vy > 0.0f &&
        s_by + BALL_R >= YOU_Y - PAD_H * 0.5f &&
        s_by - BALL_R <= YOU_Y + PAD_H * 0.5f &&
        fabsf(s_bx - s_you_x) <= YOU_W * 0.5f + BALL_R) {
        float rel = clampf((s_bx - s_you_x) / (YOU_W * 0.5f), -1.0f, 1.0f);
        float spd = clampf(sqrtf(s_vx * s_vx + s_vy * s_vy) * 1.06f, 4.0f, MAX_SPEED);
        s_vx = rel * spd * 0.72f;
        s_vy = -sqrtf(spd * spd - s_vx * s_vx);
        if (s_vy > -2.6f) {
            s_vy = -2.6f;
        }
        s_by = YOU_Y - PAD_H * 0.5f - BALL_R - 0.5f;
        if (s_hit_cd <= 0) {
            app_audio_play(APP_SFX_PUCK_HIT);
            s_hit_cd = 5;
        }
    }

    /* KI-Schlaeger (oben) */
    if (s_vy < 0.0f &&
        s_by - BALL_R <= AI_Y + PAD_H * 0.5f &&
        s_by + BALL_R >= AI_Y - PAD_H * 0.5f &&
        fabsf(s_bx - s_ai_x) <= AI_W * 0.5f + BALL_R) {
        float rel = clampf((s_bx - s_ai_x) / (AI_W * 0.5f), -1.0f, 1.0f);
        float spd = clampf(sqrtf(s_vx * s_vx + s_vy * s_vy) * 1.04f, 4.0f, MAX_SPEED);
        s_vx = rel * spd * 0.68f;
        s_vy = sqrtf(spd * spd - s_vx * s_vx);
        if (s_vy < 2.6f) {
            s_vy = 2.6f;
        }
        s_by = AI_Y + PAD_H * 0.5f + BALL_R + 0.5f;
        if (s_hit_cd <= 0) {
            app_audio_play(APP_SFX_PUCK_HIT);
            s_hit_cd = 5;
        }
    }

    /* Tor fuer Spieler (oben) */
    if (s_by - BALL_R < TBL_T) {
        s_score_you++;
        app_audio_play(APP_SFX_PUCK_GOAL);
        if (s_score_you >= WIN_GOALS) {
            s_game_over = 1;
            s_wins++;
            s_cur_streak++;
            if ((uint32_t)s_cur_streak > s_best_streak) {
                s_best_streak = (uint32_t)s_cur_streak;
            }
            nvs_save();
            lv_label_set_text(s_banner_lab, app_tr("SIEG!", "VICTORY!"));
            lv_obj_set_style_border_color(s_banner, lv_color_make(255, 218, 96), 0);
            lv_obj_set_style_text_color(s_banner_lab, lv_color_make(255, 232, 132), 0);
            app_set_hidden(s_banner, 0);
            app_audio_play(APP_SFX_LEVEL_UP);
        } else {
            serve_ball(0);
        }
        update_hud();
        update_sprites();
        return;
    }

    /* Tor fuer KI (unten) */
    if (s_by + BALL_R > TBL_B) {
        s_score_ai++;
        app_audio_play(APP_SFX_KAISER_BAD);
        if (s_score_ai >= WIN_GOALS) {
            s_game_over = 1;
            s_cur_streak = 0;
            lv_label_set_text(s_banner_lab, app_tr("NIEDERLAGE", "DEFEAT"));
            lv_obj_set_style_border_color(s_banner, lv_color_make(235, 86, 86), 0);
            lv_obj_set_style_text_color(s_banner_lab, lv_color_make(255, 146, 136), 0);
            app_set_hidden(s_banner, 0);
            app_audio_play(APP_SFX_GAME_OVER);
        } else {
            serve_ball(1);
        }
        update_hud();
        update_sprites();
        return;
    }

    update_sprites();
}

static void on_zero_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    calibrate_zero();
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    reset_match();
}

static void tpong_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(14, 12, 22), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *sc = app_make_chip(s_layer, 1);
    lv_obj_set_size(sc, 236, 24);
    lv_obj_set_style_pad_all(sc, 0, 0);
    lv_obj_align(sc, LV_ALIGN_TOP_MID, 0, 46);
    s_score_lab = lv_label_create(sc);
    lv_obj_set_style_text_font(s_score_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_score_lab, lv_color_make(250, 234, 194), 0);
    lv_obj_center(s_score_lab);

    /* Spielfeld */
    lv_obj_t *tbl = lv_obj_create(s_layer);
    lv_obj_set_size(tbl, (int32_t)TBL_W, (int32_t)TBL_H);
    lv_obj_align(tbl, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_T);
    lv_obj_set_style_bg_color(tbl, lv_color_make(24, 20, 34), 0);
    lv_obj_set_style_bg_opa(tbl, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(tbl, 18, 0);
    lv_obj_set_style_border_color(tbl, lv_color_make(190, 152, 86), 0);
    lv_obj_set_style_border_width(tbl, 2, 0);
    lv_obj_set_style_pad_all(tbl, 0, 0);
    lv_obj_set_scrollable(tbl, false);
    lv_obj_set_clickable(tbl, false);

    lv_obj_t *midline = lv_obj_create(s_layer);
    lv_obj_remove_style_all(midline);
    lv_obj_set_size(midline, (int32_t)TBL_W - 8, 2);
    lv_obj_align(midline, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_MID_Y - 1);
    lv_obj_set_style_bg_color(midline, lv_color_make(124, 102, 72), 0);
    lv_obj_set_style_bg_opa(midline, LV_OPA_COVER, 0);
    lv_obj_set_clickable(midline, false);

    lv_obj_t *midring = lv_obj_create(s_layer);
    lv_obj_remove_style_all(midring);
    lv_obj_set_size(midring, 64, 64);
    lv_obj_set_pos(midring, (int32_t)(TBL_MID_X - 32.0f), (int32_t)(TBL_MID_Y - 32.0f));
    lv_obj_set_style_radius(midring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(midring, lv_color_make(124, 102, 72), 0);
    lv_obj_set_style_border_width(midring, 2, 0);
    lv_obj_set_clickable(midring, false);

    /* Tor-Leisten */
    lv_obj_t *gt = lv_obj_create(s_layer);
    lv_obj_remove_style_all(gt);
    lv_obj_set_size(gt, 240, 4);
    lv_obj_align(gt, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_T - 1);
    lv_obj_set_style_bg_color(gt, lv_color_make(230, 78, 78), 0);
    lv_obj_set_style_bg_opa(gt, LV_OPA_COVER, 0);
    lv_obj_set_clickable(gt, false);

    lv_obj_t *gb = lv_obj_create(s_layer);
    lv_obj_remove_style_all(gb);
    lv_obj_set_size(gb, 240, 4);
    lv_obj_align(gb, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_B - 3);
    lv_obj_set_style_bg_color(gb, lv_color_make(98, 224, 142), 0);
    lv_obj_set_style_bg_opa(gb, LV_OPA_COVER, 0);
    lv_obj_set_clickable(gb, false);

    /* KI-Schlaeger (oben) */
    s_ai_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_ai_obj);
    lv_obj_set_size(s_ai_obj, (int32_t)AI_W, (int32_t)PAD_H);
    lv_obj_set_style_radius(s_ai_obj, 7, 0);
    lv_obj_set_style_bg_color(s_ai_obj, lv_color_make(166, 44, 48), 0);
    lv_obj_set_style_bg_opa(s_ai_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_ai_obj, lv_color_make(244, 182, 162), 0);
    lv_obj_set_style_border_width(s_ai_obj, 2, 0);
    lv_obj_set_clickable(s_ai_obj, false);

    /* Spieler-Schlaeger (unten) */
    s_you_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_you_obj);
    lv_obj_set_size(s_you_obj, (int32_t)YOU_W, (int32_t)PAD_H);
    lv_obj_set_style_radius(s_you_obj, 7, 0);
    lv_obj_set_style_bg_color(s_you_obj, lv_color_make(124, 88, 30), 0);
    lv_obj_set_style_bg_opa(s_you_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_you_obj, lv_color_make(255, 222, 118), 0);
    lv_obj_set_style_border_width(s_you_obj, 2, 0);
    lv_obj_set_clickable(s_you_obj, false);

    /* Kristall-Ball */
    s_ball_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_ball_obj);
    lv_obj_set_size(s_ball_obj, (int32_t)(BALL_R * 2.0f), (int32_t)(BALL_R * 2.0f));
    lv_obj_set_style_radius(s_ball_obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ball_obj, lv_color_make(102, 238, 152), 0);
    lv_obj_set_style_bg_opa(s_ball_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_ball_obj, lv_color_make(255, 240, 174), 0);
    lv_obj_set_style_border_width(s_ball_obj, 2, 0);
    lv_obj_set_clickable(s_ball_obj, false);

    /* Banner */
    s_banner = lv_obj_create(s_layer);
    lv_obj_set_size(s_banner, 206, 54);
    lv_obj_align(s_banner, LV_ALIGN_CENTER, 0, -4);
    lv_obj_set_style_bg_color(s_banner, lv_color_make(18, 14, 24), 0);
    lv_obj_set_style_bg_opa(s_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_banner, 14, 0);
    lv_obj_set_style_border_width(s_banner, 2, 0);
    lv_obj_set_scrollable(s_banner, false);
    lv_obj_set_clickable(s_banner, false);
    s_banner_lab = lv_label_create(s_banner);
    lv_obj_set_style_text_font(s_banner_lab, &lv_font_montserrat_20, 0);
    lv_obj_center(s_banner_lab);
    app_set_hidden(s_banner, 1);

    /* Buttons direkt auf ctx->scr */
    s_zero_btn = app_make_btn(ctx->scr, "Null", on_zero_btn, NULL);
    lv_obj_set_size(s_zero_btn, 96, 32);
    lv_obj_align(s_zero_btn, LV_ALIGN_TOP_MID, -56, 396);
    lv_obj_set_ext_click_area(s_zero_btn, 6);
    lv_obj_t *zlab = lv_obj_get_child(s_zero_btn, 0);
    if (zlab) {
        lv_obj_set_style_text_font(zlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_zero_btn, 1);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 96, 32);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, 56, 396);
    lv_obj_set_ext_click_area(s_reset_btn, 6);
    lv_obj_t *rlab = lv_obj_get_child(s_reset_btn, 0);
    if (rlab) {
        lv_obj_set_style_text_font(rlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_reset_btn, 1);

    s_tm = lv_timer_create(pong_tick, 20, NULL);
    lv_timer_pause(s_tm);
}

static void tpong_enter(void) {
    s_active = 1;
    nvs_load();
    (void)imu_qmi8658_init();
    calibrate_zero();
    app_set_hidden(s_layer, 0);
    app_set_hidden(s_zero_btn, 0);
    app_set_hidden(s_reset_btn, 0);
    reset_match();
    if (s_tm) {
        lv_timer_resume(s_tm);
    }
    ESP_LOGI(TAG, "Schild-Duell aktiv (Siege=%lu, Serie=%lu, IMU=%d)",
             (unsigned long)s_wins, (unsigned long)s_best_streak,
             imu_qmi8658_ready() ? 1 : 0);
}

static void tpong_leave(void) {
    s_active = 0;
    if (s_tm) {
        lv_timer_pause(s_tm);
    }
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_zero_btn, 1);
    app_set_hidden(s_reset_btn, 1);
}

static void tpong_side_key(int dir) {
    if (!s_active) {
        return;
    }
    if (dir < 0) {
        calibrate_zero();
    } else if (dir > 0 && s_game_over) {
        reset_match();
    }
}

const AppDesc k_tilt_pong_app = {
    .id = "tilt_pong",
    .title_de = "Schild-Duell",
    .title_en = "Shield Duel",
    .subtitle_de = "IMU-Schildkampf",
    .subtitle_en = "IMU Shield Pong",
    .accent = 0,
    .init = tpong_init,
    .enter = tpong_enter,
    .leave = tpong_leave,
    .on_side_key = tpong_side_key,
    .tick = NULL,
};
