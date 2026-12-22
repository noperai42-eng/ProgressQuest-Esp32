#include "shufflepuck_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

static const char *TAG = "shufflepuck";
static const char *NVS_NS = "pocket_puck";

/* Tisch-Geometrie auf 466x466 (zentriert) */
#define TBL_W       280.0f
#define TBL_H       316.0f
#define TBL_L       93.0f
#define TBL_R       373.0f
#define TBL_T       74.0f
#define TBL_B       390.0f
#define TBL_MID_X   233.0f
#define TBL_MID_Y   232.0f

#define GOAL_W      108.0f
#define GOAL_L      (TBL_MID_X - GOAL_W * 0.5f)
#define GOAL_R      (TBL_MID_X + GOAL_W * 0.5f)

#define PUCK_R         12.0f
#define PAD_R          25.0f
#define TOUCH_OFFSET_Y 28.0f
#define WIN_GOALS      5
#define MAX_SPEED      9.5f
#define FRICTION       0.996f

static int s_active = 0;
static int s_game_over = 0;
static int s_pause_ticks = 0;
static int s_score_ai = 0;
static int s_score_you = 0;
static int s_cur_streak = 0;
static uint32_t s_wins = 0;
static uint32_t s_best_streak = 0;

/* Physik */
static float s_px = TBL_MID_X, s_py = TBL_MID_Y;
static float s_vx = 0.0f, s_vy = 0.0f;
static float s_you_x = TBL_MID_X, s_you_y = 342.0f;
static float s_you_tx = TBL_MID_X, s_you_ty = 342.0f;
static float s_you_vx = 0.0f, s_you_vy = 0.0f;
static float s_ai_x = TBL_MID_X, s_ai_y = 122.0f;
static float s_ai_vx = 0.0f, s_ai_vy = 0.0f;
static int s_touching = 0;
static int s_last_wall_cd = 0;
static int s_last_hit_cd = 0;

/* UI */
static lv_obj_t *s_layer;
static lv_obj_t *s_score_lab;
static lv_obj_t *s_puck_obj;
static lv_obj_t *s_you_obj;
static lv_obj_t *s_ai_obj;
static lv_obj_t *s_banner;
static lv_obj_t *s_banner_lab;
static lv_obj_t *s_touch_pad;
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

static void update_sprites(void) {
    lv_obj_set_pos(s_puck_obj, (int32_t)(s_px - PUCK_R), (int32_t)(s_py - PUCK_R));
    lv_obj_set_pos(s_you_obj, (int32_t)(s_you_x - PAD_R), (int32_t)(s_you_y - PAD_R));
    lv_obj_set_pos(s_ai_obj, (int32_t)(s_ai_x - PAD_R), (int32_t)(s_ai_y - PAD_R));
}

static void update_hud(void) {
    char buf[64];
    snprintf(buf, sizeof(buf),
             app_tr("KI %d : %d DU | Serie: %lu", "AI %d : %d YOU | Best: %lu"),
             s_score_ai, s_score_you, (unsigned long)s_best_streak);
    lv_label_set_text(s_score_lab, buf);
    app_set_btn_text(s_reset_btn, s_game_over ? app_tr("Nochmal", "Play Again")
                                              : app_tr("Neu", "Reset"));
}

static void serve_puck(int toward_you) {
    s_px = TBL_MID_X;
    s_py = TBL_MID_Y + (toward_you ? -18.0f : 18.0f);
    float ang = ((float)(esp_random() % 60u) - 30.0f) * 0.017453f;
    float spd = 3.1f;
    s_vx = sinf(ang) * spd;
    s_vy = cosf(ang) * (toward_you ? spd : -spd);
    s_pause_ticks = 22;
}

static void reset_match(void) {
    s_score_ai = 0;
    s_score_you = 0;
    s_game_over = 0;
    s_you_x = TBL_MID_X;
    s_you_y = 342.0f;
    s_you_tx = s_you_x;
    s_you_ty = s_you_y;
    s_ai_x = TBL_MID_X;
    s_ai_y = 122.0f;
    app_set_hidden(s_banner, 1);
    serve_puck((int)(esp_random() & 1u));
    update_sprites();
    update_hud();
}

static void collide_paddle(float pad_x, float pad_y, float pad_vx, float pad_vy) {
    float dx = s_px - pad_x;
    float dy = s_py - pad_y;
    float dist2 = dx * dx + dy * dy;
    float min_d = PUCK_R + PAD_R;
    if (dist2 >= min_d * min_d || dist2 < 0.001f) {
        return;
    }
    float dist = sqrtf(dist2);
    float nx = dx / dist;
    float ny = dy / dist;

    /* Ausseinander schieben */
    float overlap = min_d - dist;
    s_px += nx * (overlap + 0.5f);
    s_py += ny * (overlap + 0.5f);

    float rvx = s_vx - pad_vx;
    float rvy = s_vy - pad_vy;
    float vn = rvx * nx + rvy * ny;
    if (vn < 0.0f) {
        s_vx -= 1.85f * vn * nx;
        s_vy -= 1.85f * vn * ny;
    }
    s_vx += pad_vx * 0.65f;
    s_vy += pad_vy * 0.65f;

    float spd = sqrtf(s_vx * s_vx + s_vy * s_vy);
    if (spd < 4.5f) {
        s_vx = nx * 5.0f;
        s_vy = ny * 5.0f;
    } else if (spd > MAX_SPEED) {
        float sc = MAX_SPEED / spd;
        s_vx *= sc;
        s_vy *= sc;
    }

    if (s_last_hit_cd <= 0) {
        app_audio_play(APP_SFX_PUCK_HIT);
        s_last_hit_cd = 4;
    }
}

static void physics_tick(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || s_game_over) {
        return;
    }
    if (s_last_wall_cd > 0) {
        s_last_wall_cd--;
    }
    if (s_last_hit_cd > 0) {
        s_last_hit_cd--;
    }

    /* Spieler-Schild sanft zum Finger ziehen */
    float old_yx = s_you_x;
    float old_yy = s_you_y;
    float ystep = s_touching ? 0.55f : 0.25f;
    s_you_x += (s_you_tx - s_you_x) * ystep;
    s_you_y += (s_you_ty - s_you_y) * ystep;
    s_you_x = clampf(s_you_x, TBL_L + PAD_R, TBL_R - PAD_R);
    s_you_y = clampf(s_you_y, TBL_MID_Y + PAD_R - 6.0f, TBL_B - PAD_R);
    s_you_vx = clampf(s_you_x - old_yx, -14.0f, 14.0f);
    s_you_vy = clampf(s_you_y - old_yy, -14.0f, 14.0f);

    /* Faire KI in der oberen Haelfte */
    float old_ax = s_ai_x;
    float old_ay = s_ai_y;
    float target_x = TBL_MID_X;
    float target_y = 114.0f;
    if (s_py < TBL_MID_Y + 40.0f) {
        target_x = clampf(s_px + s_vx * 4.0f, TBL_L + PAD_R + 4.0f, TBL_R - PAD_R - 4.0f);
        if (s_py < s_ai_y) {
            /* Seitlich ausweichen, um kein Eigentor zu schieben */
            target_x += (s_px < TBL_MID_X) ? 32.0f : -32.0f;
            target_y = 104.0f;
        } else {
            target_y = clampf(s_py - 28.0f, 102.0f, TBL_MID_Y - PAD_R - 14.0f);
        }
    }
    float ai_spd = 3.7f + (float)s_score_you * 0.25f;
    float adx = target_x - s_ai_x;
    float ady = target_y - s_ai_y;
    float adist = sqrtf(adx * adx + ady * ady);
    if (adist > ai_spd) {
        s_ai_x += (adx / adist) * ai_spd;
        s_ai_y += (ady / adist) * ai_spd;
    } else {
        s_ai_x = target_x;
        s_ai_y = target_y;
    }
    s_ai_x = clampf(s_ai_x, TBL_L + PAD_R, TBL_R - PAD_R);
    s_ai_y = clampf(s_ai_y, TBL_T + PAD_R, TBL_MID_Y - PAD_R);
    s_ai_vx = s_ai_x - old_ax;
    s_ai_vy = s_ai_y - old_ay;

    if (s_pause_ticks > 0) {
        s_pause_ticks--;
        update_sprites();
        return;
    }

    s_px += s_vx;
    s_py += s_vy;
    s_vx *= FRICTION;
    s_vy *= FRICTION;

    /* Kollision mit Schlaegern */
    collide_paddle(s_you_x, s_you_y, s_you_vx, s_you_vy);
    collide_paddle(s_ai_x, s_ai_y, s_ai_vx, s_ai_vy);

    /* Linke / Rechte Bande */
    if (s_px - PUCK_R < TBL_L) {
        s_px = TBL_L + PUCK_R;
        s_vx = fabsf(s_vx) * 0.94f;
        if (s_last_wall_cd <= 0) {
            app_audio_play(APP_SFX_WALL_BUMP);
            s_last_wall_cd = 5;
        }
    } else if (s_px + PUCK_R > TBL_R) {
        s_px = TBL_R - PUCK_R;
        s_vx = -fabsf(s_vx) * 0.94f;
        if (s_last_wall_cd <= 0) {
            app_audio_play(APP_SFX_WALL_BUMP);
            s_last_wall_cd = 5;
        }
    }

    int in_goal_x = (s_px > GOAL_L && s_px < GOAL_R) ? 1 : 0;

    /* Oben (Tor fuer Spieler oder Bande) */
    if (s_py - PUCK_R < TBL_T) {
        if (in_goal_x) {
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
                serve_puck(0);
            }
            update_hud();
            update_sprites();
            return;
        }
        s_py = TBL_T + PUCK_R;
        s_vy = fabsf(s_vy) * 0.94f;
        if (s_last_wall_cd <= 0) {
            app_audio_play(APP_SFX_WALL_BUMP);
            s_last_wall_cd = 5;
        }
    }

    /* Unten (Tor fuer KI oder Bande) */
    if (s_py + PUCK_R > TBL_B) {
        if (in_goal_x) {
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
                serve_puck(1);
            }
            update_hud();
            update_sprites();
            return;
        }
        s_py = TBL_B - PUCK_R;
        s_vy = -fabsf(s_vy) * 0.94f;
        if (s_last_wall_cd <= 0) {
            app_audio_play(APP_SFX_WALL_BUMP);
            s_last_wall_cd = 5;
        }
    }

    /* Puck-Stillstand in der KI-Ecke leicht loesen */
    float spd = sqrtf(s_vx * s_vx + s_vy * s_vy);
    if (spd < 0.35f && s_py < TBL_MID_Y) {
        s_vy += 0.25f;
    }

    update_sprites();
}

static void on_touch_pad(lv_event_t *e) {
    if (!s_active || s_game_over) {
        return;
    }
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        s_touching = 0;
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t pt = {0, 0};
    lv_indev_get_point(indev, &pt);
    s_touching = 1;
    s_you_tx = clampf((float)pt.x, TBL_L + PAD_R, TBL_R - PAD_R);
    s_you_ty = clampf((float)pt.y - TOUCH_OFFSET_Y, TBL_MID_Y + PAD_R - 6.0f, TBL_B - PAD_R);
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    reset_match();
}

static void puck_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(14, 10, 12), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    /* Score-Chip */
    lv_obj_t *sc_chip = app_make_chip(s_layer, 1);
    lv_obj_set_size(sc_chip, 236, 24);
    lv_obj_set_style_pad_all(sc_chip, 0, 0);
    lv_obj_align(sc_chip, LV_ALIGN_TOP_MID, 0, 46);
    s_score_lab = lv_label_create(sc_chip);
    lv_obj_set_style_text_font(s_score_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_score_lab, lv_color_make(250, 234, 194), 0);
    lv_obj_center(s_score_lab);

    /* Holztisch */
    lv_obj_t *tbl = lv_obj_create(s_layer);
    lv_obj_set_size(tbl, (int32_t)TBL_W, (int32_t)TBL_H);
    lv_obj_align(tbl, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_T);
    lv_obj_set_style_bg_color(tbl, lv_color_make(44, 28, 18), 0);
    lv_obj_set_style_bg_opa(tbl, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(tbl, 26, 0);
    lv_obj_set_style_border_color(tbl, lv_color_make(190, 152, 86), 0);
    lv_obj_set_style_border_width(tbl, 2, 0);
    lv_obj_set_style_pad_all(tbl, 0, 0);
    lv_obj_set_scrollable(tbl, false);
    lv_obj_set_clickable(tbl, false);

    /* Runen-Mittellinie & Mittelkreis */
    lv_obj_t *midline = lv_obj_create(s_layer);
    lv_obj_remove_style_all(midline);
    lv_obj_set_size(midline, (int32_t)TBL_W - 8, 2);
    lv_obj_align(midline, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_MID_Y - 1);
    lv_obj_set_style_bg_color(midline, lv_color_make(156, 122, 68), 0);
    lv_obj_set_style_bg_opa(midline, LV_OPA_COVER, 0);
    lv_obj_set_clickable(midline, false);

    lv_obj_t *midring = lv_obj_create(s_layer);
    lv_obj_remove_style_all(midring);
    lv_obj_set_size(midring, 72, 72);
    lv_obj_set_pos(midring, (int32_t)(TBL_MID_X - 36.0f), (int32_t)(TBL_MID_Y - 36.0f));
    lv_obj_set_style_radius(midring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(midring, lv_color_make(156, 122, 68), 0);
    lv_obj_set_style_border_width(midring, 2, 0);
    lv_obj_set_clickable(midring, false);

    /* Tore (oben rot, unten gold-cyan) */
    lv_obj_t *g_top = lv_obj_create(s_layer);
    lv_obj_remove_style_all(g_top);
    lv_obj_set_size(g_top, (int32_t)GOAL_W, 6);
    lv_obj_align(g_top, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_T - 2);
    lv_obj_set_style_bg_color(g_top, lv_color_make(230, 74, 74), 0);
    lv_obj_set_style_bg_opa(g_top, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_top, 3, 0);
    lv_obj_set_clickable(g_top, false);

    lv_obj_t *g_bot = lv_obj_create(s_layer);
    lv_obj_remove_style_all(g_bot);
    lv_obj_set_size(g_bot, (int32_t)GOAL_W, 6);
    lv_obj_align(g_bot, LV_ALIGN_TOP_MID, 0, (int32_t)TBL_B - 4);
    lv_obj_set_style_bg_color(g_bot, lv_color_make(92, 224, 240), 0);
    lv_obj_set_style_bg_opa(g_bot, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_bot, 3, 0);
    lv_obj_set_clickable(g_bot, false);

    /* KI-Schild (oben) */
    s_ai_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_ai_obj);
    lv_obj_set_size(s_ai_obj, (int32_t)(PAD_R * 2.0f), (int32_t)(PAD_R * 2.0f));
    lv_obj_set_style_radius(s_ai_obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ai_obj, lv_color_make(124, 34, 38), 0);
    lv_obj_set_style_bg_opa(s_ai_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_ai_obj, lv_color_make(232, 178, 152), 0);
    lv_obj_set_style_border_width(s_ai_obj, 3, 0);
    lv_obj_set_clickable(s_ai_obj, false);

    /* Spieler-Schild (unten) */
    s_you_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_you_obj);
    lv_obj_set_size(s_you_obj, (int32_t)(PAD_R * 2.0f), (int32_t)(PAD_R * 2.0f));
    lv_obj_set_style_radius(s_you_obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_you_obj, lv_color_make(102, 72, 26), 0);
    lv_obj_set_style_bg_opa(s_you_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_you_obj, lv_color_make(255, 218, 112), 0);
    lv_obj_set_style_border_width(s_you_obj, 3, 0);
    lv_obj_set_clickable(s_you_obj, false);

    /* Gluehender Runen-Puck */
    s_puck_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_puck_obj);
    lv_obj_set_size(s_puck_obj, (int32_t)(PUCK_R * 2.0f), (int32_t)(PUCK_R * 2.0f));
    lv_obj_set_style_radius(s_puck_obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_puck_obj, lv_color_make(96, 232, 255), 0);
    lv_obj_set_style_bg_opa(s_puck_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_puck_obj, lv_color_make(255, 234, 150), 0);
    lv_obj_set_style_border_width(s_puck_obj, 2, 0);
    lv_obj_set_clickable(s_puck_obj, false);

    /* Sieg-/Niederlage-Banner */
    s_banner = lv_obj_create(s_layer);
    lv_obj_set_size(s_banner, 210, 56);
    lv_obj_align(s_banner, LV_ALIGN_CENTER, 0, -4);
    lv_obj_set_style_bg_color(s_banner, lv_color_make(18, 12, 16), 0);
    lv_obj_set_style_bg_opa(s_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_banner, 14, 0);
    lv_obj_set_style_border_width(s_banner, 2, 0);
    lv_obj_set_scrollable(s_banner, false);
    lv_obj_set_clickable(s_banner, false);
    s_banner_lab = lv_label_create(s_banner);
    lv_obj_set_style_text_font(s_banner_lab, &lv_font_montserrat_20, 0);
    lv_obj_center(s_banner_lab);
    app_set_hidden(s_banner, 1);

    /* Touch-Pad direkt auf ctx->scr (untere Haelfte, Schild liegt 28px ueber Finger) */
    s_touch_pad = lv_obj_create(ctx->scr);
    lv_obj_remove_style_all(s_touch_pad);
    lv_obj_set_size(s_touch_pad, 320, 200);
    lv_obj_align(s_touch_pad, LV_ALIGN_TOP_MID, 0, 200);
    lv_obj_set_clickable(s_touch_pad, true);
    lv_obj_set_scrollable(s_touch_pad, false);
    lv_obj_add_event_cb(s_touch_pad, on_touch_pad, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_touch_pad, on_touch_pad, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_touch_pad, on_touch_pad, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_touch_pad, on_touch_pad, LV_EVENT_PRESS_LOST, NULL);
    app_set_hidden(s_touch_pad, 1);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 128, 32);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, 0, 402);
    lv_obj_set_ext_click_area(s_reset_btn, 8);
    lv_obj_t *rlab = lv_obj_get_child(s_reset_btn, 0);
    if (rlab) {
        lv_obj_set_style_text_font(rlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_reset_btn, 1);

    s_tm = lv_timer_create(physics_tick, 20, NULL);
    lv_timer_pause(s_tm);
}

static void puck_enter(void) {
    s_active = 1;
    s_touching = 0;
    nvs_load();
    app_set_hidden(s_layer, 0);
    app_set_hidden(s_touch_pad, 0);
    app_set_hidden(s_reset_btn, 0);
    reset_match();
    if (s_tm) {
        lv_timer_resume(s_tm);
    }
    ESP_LOGI(TAG, "Tavernen-Puck aktiv (Siege=%lu, Serie=%lu)",
             (unsigned long)s_wins, (unsigned long)s_best_streak);
}

static void puck_leave(void) {
    s_active = 0;
    s_touching = 0;
    if (s_tm) {
        lv_timer_pause(s_tm);
    }
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_touch_pad, 1);
    app_set_hidden(s_reset_btn, 1);
}

static void puck_side_key(int dir) {
    if (s_active && dir > 0 && s_game_over) {
        reset_match();
    }
}

const AppDesc k_shufflepuck_app = {
    .id = "shufflepuck",
    .title_de = "Tavernen-Puck",
    .title_en = "Tavern Puck",
    .subtitle_de = "Runen-Airhockey",
    .subtitle_en = "Rune Air-Hockey",
    .accent = 0,
    .init = puck_init,
    .enter = puck_enter,
    .leave = puck_leave,
    .on_side_key = puck_side_key,
    .tick = NULL,
};
