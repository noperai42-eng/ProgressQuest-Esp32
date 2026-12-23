#include "lockpick_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "highscores.h"
#include "nvs.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

static const char *TAG = "lockpick";
static const char *NVS_NS = "pocket_lock";

#define LOCK_MAX_PINS       5
#define LOCK_MAX_PICKS      3
#define LOCK_MAX_LEVELS     25
#define LOCK_CENTER_DY      7
#define LOCK_ARC_W          10
#define LOCK_HIT_TOL_DEG    3.5f
#define DEG_TO_RAD          0.01745329252f

typedef enum {
    LOCK_ST_PLAY = 0,
    LOCK_ST_OPEN = 1,
    LOCK_ST_GAMEOVER = 2,
    LOCK_ST_TOP5 = 3,
    LOCK_ST_VICTORY = 4
} LockState;

static const int k_ring_diam[LOCK_MAX_PINS] = {300, 250, 200, 150, 100};

/* App-Zustand */
static int s_active = 0;
static LockState s_state = LOCK_ST_PLAY;
static int s_chest = 1;
static int s_pin_total = 3;
static int s_pin_idx = 0;
static int s_picks = LOCK_MAX_PICKS;
static uint32_t s_gold = 0;
static uint32_t s_best_gold = 0;
static uint32_t s_best_lvl = 0;
static uint32_t s_tot_locks = 0;
static uint32_t s_chest_elapsed_ms = 0;
static HsTable s_hs;
static int s_hs_submitted = 0;
static int s_new_record = 0;

static float s_angle_deg = 0.0f;
static float s_speed_dps = 120.0f;
static float s_dir = 1.0f;
static float s_sweet_center = 180.0f;
static float s_sweet_width = 54.0f;
static float s_pause_s = 0.0f;
static float s_flash_s = 0.0f;
static int s_flash_kind = 0; /* 0=none, 1=gold(hit), 2=red(break), 3=green(open) */
static int s_last_flash_mode = -1;
static int s_last_mx = -9999;
static int s_last_my = -9999;
static uint32_t s_last_tick_ms = 0;

/* UI-Objekte */
static lv_obj_t *s_layer;
static lv_obj_t *s_hud_chip;
static lv_obj_t *s_hud_lvl_lab;
static lv_obj_t *s_pick_bar[LOCK_MAX_PICKS];
static lv_obj_t *s_hud_gold_lab;
static lv_obj_t *s_hud_best_lab;

static lv_obj_t *s_bezel;
static lv_obj_t *s_ring[LOCK_MAX_PINS];
static lv_obj_t *s_sweet_arc;
static lv_obj_t *s_marker_wrap;
static lv_obj_t *s_marker_glow;
static lv_obj_t *s_marker_core;
static lv_obj_t *s_core;
static lv_obj_t *s_key_head;
static lv_obj_t *s_key_slot;

static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

/* Touch-Buttons direkt auf Root-Screen (nur LV_EVENT_PRESSED) */
static lv_obj_t *s_tap_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_overlay_btn;

static lv_timer_t *s_tm;

/* ============================================================================
 * HILFSFUNKTIONEN & NVS
 * ========================================================================== */

static uint32_t now_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static float norm_deg(float d) {
    while (d < 0.0f) {
        d += 360.0f;
    }
    while (d >= 360.0f) {
        d -= 360.0f;
    }
    return d;
}

static float angle_diff(float a, float b) {
    float d = fabsf(norm_deg(a) - norm_deg(b));
    return (d > 180.0f) ? (360.0f - d) : d;
}

static void nvs_load_stats(void) {
    s_best_gold = 0;
    s_best_lvl = 0;
    s_tot_locks = 0;
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        hs_load(NVS_NS, &s_hs);
        return;
    }
    uint32_t v = 0;
    if (nvs_get_u32(h, "best_gold", &v) == ESP_OK) {
        s_best_gold = v;
    }
    if (nvs_get_u32(h, "best_lvl", &v) == ESP_OK) {
        s_best_lvl = v;
    }
    if (nvs_get_u32(h, "tot_locks", &v) == ESP_OK) {
        s_tot_locks = v;
    }
    nvs_close(h);
    hs_load(NVS_NS, &s_hs);
}

static void nvs_save_stats(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_set_u32(h, "best_gold", s_best_gold);
    (void)nvs_set_u32(h, "best_lvl", s_best_lvl);
    (void)nvs_set_u32(h, "tot_locks", s_tot_locks);
    (void)nvs_commit(h);
    nvs_close(h);
}

/* ============================================================================
 * DARSTELLUNG & SPIELLOGIK
 * ========================================================================== */

static void render_hud(void) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%s%d/%d", app_tr("T", "C"), s_chest, LOCK_MAX_LEVELS);
    lv_label_set_text(s_hud_lvl_lab, buf);

    for (int i = 0; i < LOCK_MAX_PICKS; i++) {
        if (i < s_picks) {
            lv_obj_set_style_bg_color(s_pick_bar[i], lv_color_make(242, 208, 120), 0);
            lv_obj_set_style_border_color(s_pick_bar[i], lv_color_make(255, 240, 190), 0);
        } else {
            lv_obj_set_style_bg_color(s_pick_bar[i], lv_color_make(44, 34, 38), 0);
            lv_obj_set_style_border_color(s_pick_bar[i], lv_color_make(96, 68, 72), 0);
        }
    }

    snprintf(buf, sizeof(buf), "%lug", (unsigned long)s_gold);
    lv_label_set_text(s_hud_gold_lab, buf);

    snprintf(buf, sizeof(buf), "%lus", (unsigned long)(s_chest_elapsed_ms / 1000u));
    lv_label_set_text(s_hud_best_lab, buf);

    app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    app_style_btn(s_reset_btn, 0);
    app_set_btn_text(s_top5_btn, "Top 5");
    app_style_btn(s_top5_btn, 0);
}

static void render_rings(void) {
    for (int i = 0; i < LOCK_MAX_PINS; i++) {
        int show = (i < s_pin_total);
        app_set_hidden(s_ring[i], !show);
        if (!show) {
            continue;
        }
        lv_color_t col;
        if (i < s_pin_idx || s_state == LOCK_ST_OPEN) {
            col = lv_color_make(76, 212, 130); /* eingerastet */
        } else if (i == s_pin_idx && s_state == LOCK_ST_PLAY) {
            col = lv_color_make(70, 62, 84);   /* aktiver Ring */
        } else {
            col = lv_color_make(42, 35, 50);   /* gesperrt */
        }
        lv_obj_set_style_arc_color(s_ring[i], col, LV_PART_MAIN);
    }

    if (s_state == LOCK_ST_PLAY && s_pin_idx < s_pin_total) {
        int d = k_ring_diam[s_pin_idx];
        lv_obj_set_size(s_sweet_arc, d, d);
        lv_obj_align(s_sweet_arc, LV_ALIGN_CENTER, 0, LOCK_CENTER_DY);
        uint32_t start = (uint32_t)lroundf(norm_deg(s_sweet_center - s_sweet_width * 0.5f));
        uint32_t sweep = (uint32_t)lroundf(s_sweet_width);
        if (sweep < 18u) {
            sweep = 18u;
        }
        lv_arc_set_rotation(s_sweet_arc, start);
        lv_arc_set_bg_angles(s_sweet_arc, 0, sweep);
        app_set_hidden(s_sweet_arc, 0);
    } else {
        app_set_hidden(s_sweet_arc, 1);
    }
}

static void update_marker(int force) {
    if (s_state != LOCK_ST_PLAY || s_pin_idx >= s_pin_total) {
        app_set_hidden(s_marker_wrap, 1);
        return;
    }
    app_set_hidden(s_marker_wrap, 0);
    float r = (float)k_ring_diam[s_pin_idx] * 0.5f - (float)LOCK_ARC_W * 0.5f;
    float rad = s_angle_deg * DEG_TO_RAD;
    int mx = (int)lroundf(r * cosf(rad));
    int my = (int)lroundf(r * sinf(rad)) + LOCK_CENTER_DY;
    if (force || mx != s_last_mx || my != s_last_my) {
        s_last_mx = mx;
        s_last_my = my;
        lv_obj_align(s_marker_wrap, LV_ALIGN_CENTER, mx, my);
    }
}

static void update_core_flash(void) {
    int mode = (s_flash_s > 0.0f) ? s_flash_kind : 0;
    if (mode == s_last_flash_mode) {
        return;
    }
    s_last_flash_mode = mode;
    if (mode == 1) {
        lv_obj_set_style_border_color(s_core, lv_color_make(255, 220, 96), 0);
        lv_obj_set_style_bg_color(s_core, lv_color_make(58, 44, 18), 0);
    } else if (mode == 2) {
        lv_obj_set_style_border_color(s_core, lv_color_make(246, 78, 78), 0);
        lv_obj_set_style_bg_color(s_core, lv_color_make(68, 20, 24), 0);
    } else if (mode == 3) {
        lv_obj_set_style_border_color(s_core, lv_color_make(92, 232, 146), 0);
        lv_obj_set_style_bg_color(s_core, lv_color_make(22, 56, 36), 0);
    } else {
        lv_obj_set_style_border_color(s_core, lv_color_make(174, 142, 82), 0);
        lv_obj_set_style_bg_color(s_core, lv_color_make(26, 20, 34), 0);
    }
}

static void show_overlay(int show, const char *title, const char *body, const char *btn_txt, int accent) {
    app_set_hidden(s_overlay_box, !show);
    app_set_hidden(s_overlay_btn, !show);
    app_set_hidden(s_tap_btn, show);
    app_set_hidden(s_reset_btn, show);
    app_set_hidden(s_top5_btn, show);
    if (show) {
        lv_label_set_text(s_overlay_title, title);
        lv_label_set_text(s_overlay_body, body);
        app_set_btn_text(s_overlay_btn, btn_txt);
        app_style_btn(s_overlay_btn, accent);
    }
}

static void setup_pin(int pin) {
    s_pin_idx = pin;

    int spd = 114 + (s_chest - 1) * 9 + pin * 14;
    if (spd < 114) {
        spd = 114;
    } else if (spd > 350) {
        spd = 350;
    }
    s_speed_dps = (float)spd;
    s_dir = (pin & 1) ? -1.0f : 1.0f;

    int w = 56 - ((s_chest - 1) * 14) / 10 - pin * 2;
    if (w < 22) {
        w = 22;
    } else if (w > 56) {
        w = 56;
    }
    s_sweet_width = (float)w;

    /* Sweet-Spot mindestens 90 Grad entfernt vom aktuellen Marker platzieren */
    float offset = 95.0f + (float)(esp_random() % 171u);
    s_sweet_center = norm_deg(s_angle_deg + s_dir * offset);

    render_rings();
    update_marker(1);
}

static void start_chest(int chest) {
    s_chest = (chest < 1) ? 1 : ((chest > LOCK_MAX_LEVELS) ? LOCK_MAX_LEVELS : chest);
    if (s_chest <= 4) {
        s_pin_total = 3;
    } else if (s_chest <= 12) {
        s_pin_total = 4;
    } else {
        s_pin_total = 5;
    }

    s_picks = LOCK_MAX_PICKS;
    s_angle_deg = 270.0f; /* oben starten */
    s_pause_s = 0.0f;
    s_flash_s = 0.0f;
    s_chest_elapsed_ms = 0;
    s_state = LOCK_ST_PLAY;
    s_last_flash_mode = -1;
    s_last_tick_ms = now_ms();

    show_overlay(0, "", "", "", 0);
    setup_pin(0);
    update_core_flash();
    render_hud();
}

static void start_new_run(void) {
    s_gold = 0;
    s_new_record = 0;
    s_hs_submitted = 0;
    start_chest(1);
}

static void show_top5_overlay(void) {
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " g");
    s_state = LOCK_ST_TOP5;
    show_overlay(1, app_tr("TOP 5 RANGLISTE", "TOP 5 SCORES"), body,
                 app_tr("SCHLIESSEN", "CLOSE"), 0);
}

static void on_lock_hs_done(const char *name4, void *ud) {
    int won = (int)(intptr_t)ud;
    if (!s_active) {
        return;
    }
    hs_insert(&s_hs, name4, s_gold, (uint16_t)s_chest);
    hs_save(NVS_NS, &s_hs);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " g");
    s_state = won ? LOCK_ST_VICTORY : LOCK_ST_GAMEOVER;
    show_overlay(1,
                 won ? app_tr("MEISTER-DIEB!", "MASTER THIEF!")
                     : app_tr("VERRIEGELT!", "LOCK JAMMED!"),
                 body, app_tr("NEUER RUN", "NEW RUN"), won ? 1 : 2);
}

static void try_pick(void) {
    if (!s_active || s_state != LOCK_ST_PLAY || s_pause_s > 0.0f) {
        return;
    }
    app_host_notify_activity();

    float diff = angle_diff(s_angle_deg, s_sweet_center);
    float half_ok = s_sweet_width * 0.5f + LOCK_HIT_TOL_DEG;

    if (diff <= half_ok) {
        /* Treffer! */
        s_flash_kind = 1;
        s_flash_s = 0.22f;
        if (s_pin_idx + 1 >= s_pin_total) {
            /* Schloss komplett geknackt! */
            uint32_t base_r = (uint32_t)(10 * s_chest + 5 * s_picks);
            uint32_t par_ms = (uint32_t)s_pin_total * 5200u;
            uint32_t max_tb = 20u + (uint32_t)s_chest * 2u;
            uint32_t time_bonus = (s_chest_elapsed_ms < par_ms)
                                      ? (((par_ms - s_chest_elapsed_ms) * max_tb) / par_ms)
                                      : 0u;
            uint32_t reward = base_r + time_bonus;
            int all_done = (s_chest >= LOCK_MAX_LEVELS) ? 1 : 0;
            if (all_done) {
                reward += 250u;
            }
            s_gold += reward;
            s_tot_locks++;
            s_new_record = 0;
            if (s_gold > s_best_gold) {
                s_best_gold = s_gold;
                s_new_record = 1;
            }
            if ((uint32_t)s_chest > s_best_lvl) {
                s_best_lvl = (uint32_t)s_chest;
            }
            nvs_save_stats();

            s_flash_kind = 3;
            s_flash_s = 0.45f;
            render_rings();
            update_marker(1);
            update_core_flash();
            render_hud();
            app_audio_play(all_done ? APP_SFX_LEVEL_UP : APP_SFX_LOCK_OPEN);

            if (all_done) {
                s_state = LOCK_ST_VICTORY;
                if (!s_hs_submitted && hs_qualifies(&s_hs, s_gold)) {
                    s_hs_submitted = 1;
                    char sub[64];
                    snprintf(sub, sizeof(sub), app_tr("Score: %lu g", "Score: %lu g"), (unsigned long)s_gold);
                    show_overlay(0, "", "", "", 0);
                    app_set_hidden(s_tap_btn, 1);
                    app_set_hidden(s_reset_btn, 1);
                    app_set_hidden(s_top5_btn, 1);
                    hs_picker_open(app_tr("MEISTER-DIEB!", "MASTER THIEF!"), sub,
                                   on_lock_hs_done, (void *)(intptr_t)1);
                } else {
                    char body[144];
                    snprintf(body, sizeof(body),
                             app_tr("Alle %d Truhen geknackt!\nBonus: +250 g\nGesamt: %lu g",
                                    "All %d chests unlocked!\nBonus: +250 g\nTotal: %lu g"),
                             LOCK_MAX_LEVELS, (unsigned long)s_gold);
                    show_overlay(1, app_tr("MEISTER-DIEB!", "MASTER THIEF!"), body,
                                 app_tr("NEUER RUN", "NEW RUN"), 1);
                }
            } else {
                s_state = LOCK_ST_OPEN;
                char body[144];
                snprintf(body, sizeof(body),
                         app_tr("Truhe %d/%d geknackt! (%lus)\n+%lu (Basis %lu + Zeit +%lu)\nGesamt: %lu g%s",
                                "Chest %d/%d open! (%lus)\n+%lu (Base %lu + Time +%lu)\nTotal: %lu g%s"),
                         s_chest, LOCK_MAX_LEVELS, (unsigned long)(s_chest_elapsed_ms / 1000u),
                         (unsigned long)reward, (unsigned long)base_r, (unsigned long)time_bonus,
                         (unsigned long)s_gold,
                         s_new_record ? app_tr("\nNEUER REKORD!", "\nNEW RECORD!") : "");
                show_overlay(1, app_tr("GEKNACKT!", "UNLOCKED!"), body,
                             app_tr("WEITER", "NEXT"), 1);
            }
        } else {
            app_audio_play(APP_SFX_LOCK_PIN);
            setup_pin(s_pin_idx + 1);
            update_core_flash();
        }
    } else {
        /* Daneben — Dietrich bricht */
        s_picks--;
        s_flash_kind = 2;
        s_flash_s = 0.35f;
        s_pause_s = 0.35f;
        update_core_flash();
        render_hud();

        if (s_picks <= 0) {
            s_picks = 0;
            s_state = LOCK_ST_GAMEOVER;
            app_audio_play(APP_SFX_LOCK_BREAK);
            app_audio_play(APP_SFX_GAME_OVER);
            render_rings();
            update_marker(1);

            if (!s_hs_submitted && hs_qualifies(&s_hs, s_gold)) {
                s_hs_submitted = 1;
                char sub[64];
                snprintf(sub, sizeof(sub), app_tr("Score: %lu g", "Score: %lu g"), (unsigned long)s_gold);
                show_overlay(0, "", "", "", 0);
                app_set_hidden(s_tap_btn, 1);
                app_set_hidden(s_reset_btn, 1);
                app_set_hidden(s_top5_btn, 1);
                hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_lock_hs_done, NULL);
            } else {
                char body[112];
                snprintf(body, sizeof(body),
                         app_tr("Truhe %d  |  Gold: %lu\nBestwert: %lu g  (T%lu)",
                                "Chest %d  |  Gold: %lu\nBest: %lu g  (C%lu)"),
                         s_chest, (unsigned long)s_gold,
                         (unsigned long)s_best_gold, (unsigned long)s_best_lvl);
                show_overlay(1, app_tr("VERRIEGELT!", "LOCK JAMMED!"), body,
                             app_tr("NEUER RUN", "NEW RUN"), 2);
            }
        } else {
            app_audio_play(APP_SFX_LOCK_BREAK);
        }
    }
}

/* ============================================================================
 * TIMER & TOUCH-CALLBACKS
 * ========================================================================== */

static void on_lock_timer(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || app_host_is_screen_off()) {
        s_last_tick_ms = now_ms();
        return;
    }

    uint32_t now = now_ms();
    uint32_t dt_ms = now - s_last_tick_ms;
    s_last_tick_ms = now;
    if (dt_ms > 60u) {
        dt_ms = 60u;
    }
    float dt = (float)dt_ms / 1000.0f;

    if (s_flash_s > 0.0f) {
        s_flash_s -= dt;
        if (s_flash_s < 0.0f) {
            s_flash_s = 0.0f;
        }
        update_core_flash();
    }

    if (s_state != LOCK_ST_PLAY) {
        return;
    }

    uint32_t prev_sec = s_chest_elapsed_ms / 1000u;
    s_chest_elapsed_ms += dt_ms;
    if ((s_chest_elapsed_ms / 1000u) != prev_sec) {
        render_hud();
    }

    if (s_pause_s > 0.0f) {
        s_pause_s -= dt;
        if (s_pause_s < 0.0f) {
            s_pause_s = 0.0f;
        }
        return;
    }

    s_angle_deg = norm_deg(s_angle_deg + s_dir * s_speed_dps * dt);
    update_marker(0);
}

static void on_tap_lock(lv_event_t *e) {
    (void)e;
    try_pick();
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != LOCK_ST_PLAY) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    start_new_run();
}

static void on_top5_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != LOCK_ST_PLAY) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    show_top5_overlay();
}

static void on_overlay_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    if (s_state == LOCK_ST_OPEN) {
        start_chest(s_chest + 1);
    } else if (s_state == LOCK_ST_TOP5) {
        s_state = LOCK_ST_PLAY;
        show_overlay(0, "", "", "", 0);
        render_rings();
        update_marker(1);
        render_hud();
    } else if (s_state == LOCK_ST_GAMEOVER || s_state == LOCK_ST_VICTORY) {
        start_new_run();
    }
}

/* ============================================================================
 * APP-LIFECYCLE (AppDesc)
 * ========================================================================== */

static lv_obj_t *make_circle(lv_obj_t *parent, int sz, lv_color_t bg, lv_color_t bd, int bw) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, sz, sz);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(o, bd, 0);
    lv_obj_set_style_border_width(o, bw, 0);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

static lv_obj_t *make_ring_arc(lv_obj_t *parent, int diam, int width, lv_color_t col) {
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, diam, diam);
    lv_obj_align(a, LV_ALIGN_CENTER, 0, LOCK_CENTER_DY);
    lv_arc_set_bg_angles(a, 0, 360);
    lv_arc_set_range(a, 0, 100);
    lv_arc_set_value(a, 0);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(a, 0, 0);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, col, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, 0, LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_clickable(a, false);
    return a;
}

static void lockpick_app_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load_stats();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(12, 10, 16), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    /* Aeusserer Tresor-/Truhen-Rahmen */
    s_bezel = make_circle(s_layer, 326, lv_color_make(21, 17, 28),
                          lv_color_make(138, 111, 62), 3);
    lv_obj_align(s_bezel, LV_ALIGN_CENTER, 0, LOCK_CENTER_DY);

    /* 5 konzentrische Schloss-Ringe */
    for (int i = 0; i < LOCK_MAX_PINS; i++) {
        s_ring[i] = make_ring_arc(s_layer, k_ring_diam[i], LOCK_ARC_W,
                                  lv_color_make(42, 35, 50));
    }

    /* Goldener Sweet-Spot-Bogen */
    s_sweet_arc = make_ring_arc(s_layer, k_ring_diam[0], LOCK_ARC_W + 2,
                                lv_color_make(246, 194, 68));
    lv_obj_set_style_arc_rounded(s_sweet_arc, true, LV_PART_MAIN);

    /* Zentrales Schuesselloch-Medaillon */
    s_core = make_circle(s_layer, 66, lv_color_make(26, 20, 34),
                         lv_color_make(174, 142, 82), 3);
    lv_obj_align(s_core, LV_ALIGN_CENTER, 0, LOCK_CENTER_DY);

    s_key_head = make_circle(s_core, 18, lv_color_make(8, 6, 12),
                             lv_color_make(8, 6, 12), 0);
    lv_obj_align(s_key_head, LV_ALIGN_CENTER, 0, -6);

    s_key_slot = lv_obj_create(s_core);
    lv_obj_remove_style_all(s_key_slot);
    lv_obj_set_size(s_key_slot, 8, 20);
    lv_obj_set_style_bg_color(s_key_slot, lv_color_make(8, 6, 12), 0);
    lv_obj_set_style_bg_opa(s_key_slot, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_key_slot, 2, 0);
    lv_obj_align(s_key_slot, LV_ALIGN_CENTER, 0, 8);
    lv_obj_set_clickable(s_key_slot, false);
    lv_obj_set_scrollable(s_key_slot, false);

    /* Rotierender Marker-Container (ein einzelnes Dirty-Rect pro Frame) */
    s_marker_wrap = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_marker_wrap);
    lv_obj_set_size(s_marker_wrap, 22, 22);
    lv_obj_set_clickable(s_marker_wrap, false);
    lv_obj_set_scrollable(s_marker_wrap, false);

    s_marker_glow = make_circle(s_marker_wrap, 22, lv_color_make(255, 224, 120),
                                lv_color_make(255, 224, 120), 0);
    lv_obj_set_style_bg_opa(s_marker_glow, LV_OPA_40, 0);
    lv_obj_center(s_marker_glow);

    s_marker_core = make_circle(s_marker_wrap, 14, lv_color_make(238, 249, 255),
                                lv_color_make(255, 216, 107), 2);
    lv_obj_center(s_marker_core);

    /* Kompaktes oberes HUD unterhalb von < Menue & Akku-Pill */
    s_hud_chip = app_make_chip(s_layer, 1);
    lv_obj_set_size(s_hud_chip, 256, 24);
    lv_obj_set_style_pad_all(s_hud_chip, 0, 0);
    lv_obj_align(s_hud_chip, LV_ALIGN_TOP_MID, 0, 48);

    s_hud_lvl_lab = lv_label_create(s_hud_chip);
    lv_obj_set_style_text_font(s_hud_lvl_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_lvl_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_align(s_hud_lvl_lab, LV_ALIGN_LEFT_MID, 10, 0);

    for (int i = 0; i < LOCK_MAX_PICKS; i++) {
        lv_obj_t *bar = lv_obj_create(s_hud_chip);
        lv_obj_remove_style_all(bar);
        lv_obj_set_size(bar, 5, 14);
        lv_obj_set_style_radius(bar, 2, 0);
        lv_obj_set_style_bg_color(bar, lv_color_make(242, 208, 120), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(bar, lv_color_make(255, 240, 190), 0);
        lv_obj_set_style_border_width(bar, 1, 0);
        lv_obj_set_clickable(bar, false);
        lv_obj_set_scrollable(bar, false);
        lv_obj_align(bar, LV_ALIGN_LEFT_MID, 66 + i * 10, 0);
        s_pick_bar[i] = bar;
    }

    s_hud_gold_lab = lv_label_create(s_hud_chip);
    lv_obj_set_style_text_font(s_hud_gold_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_gold_lab, lv_color_make(255, 212, 86), 0);
    lv_obj_align(s_hud_gold_lab, LV_ALIGN_LEFT_MID, 106, 0);

    s_hud_best_lab = lv_label_create(s_hud_chip);
    lv_obj_set_style_text_font(s_hud_best_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_best_lab, lv_color_make(216, 208, 192), 0);
    lv_obj_align(s_hud_best_lab, LV_ALIGN_RIGHT_MID, -10, 0);

    /* Overlay fuer Truhe offen / Game Over */
    s_overlay_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_overlay_box, 296, 164);
    lv_obj_align(s_overlay_box, LV_ALIGN_TOP_MID, 0, 154);
    lv_obj_set_style_bg_color(s_overlay_box, lv_color_make(12, 10, 18), 0);
    lv_obj_set_style_bg_opa(s_overlay_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_overlay_box, 16, 0);
    lv_obj_set_style_border_color(s_overlay_box, lv_color_make(224, 186, 102), 0);
    lv_obj_set_style_border_width(s_overlay_box, 2, 0);
    lv_obj_set_scrollable(s_overlay_box, false);
    lv_obj_set_clickable(s_overlay_box, false);
    app_set_hidden(s_overlay_box, 1);

    s_overlay_title = lv_label_create(s_overlay_box);
    lv_obj_set_style_text_color(s_overlay_title, lv_color_make(255, 224, 130), 0);
    lv_obj_set_style_text_font(s_overlay_title, &lv_font_montserrat_20, 0);
    lv_obj_align(s_overlay_title, LV_ALIGN_TOP_MID, 0, 4);

    s_overlay_body = lv_label_create(s_overlay_box);
    lv_obj_set_width(s_overlay_body, 268);
    lv_label_set_long_mode(s_overlay_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_overlay_body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_overlay_body, lv_color_make(238, 228, 208), 0);
    lv_obj_set_style_text_font(s_overlay_body, &lv_font_montserrat_14, 0);
    lv_obj_align(s_overlay_body, LV_ALIGN_TOP_MID, 0, 38);

    /* Vollbreite Touch-Flaeche zum Einrasten inkl. linkem/rechtem Rand (LV_EVENT_PRESSED) */
    s_tap_btn = lv_button_create(ctx->scr);
    lv_obj_remove_style_all(s_tap_btn);
    lv_obj_set_size(s_tap_btn, 466, 352);
    lv_obj_align(s_tap_btn, LV_ALIGN_TOP_MID, 0, 50);
    lv_obj_set_clickable(s_tap_btn, true);
    lv_obj_set_scrollable(s_tap_btn, false);
    lv_obj_add_event_cb(s_tap_btn, on_tap_lock, LV_EVENT_PRESSED, NULL);
    app_set_hidden(s_tap_btn, 1);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 104, 36);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, -58, 406);
    lv_obj_set_style_radius(s_reset_btn, 14, 0);
    lv_obj_set_style_border_width(s_reset_btn, 1, 0);
    lv_obj_set_ext_click_area(s_reset_btn, 16);
    lv_obj_t *rlab = lv_obj_get_child(s_reset_btn, 0);
    if (rlab) {
        lv_obj_set_style_text_font(rlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_reset_btn, 1);

    s_top5_btn = app_make_btn(ctx->scr, "Top 5", on_top5_btn, NULL);
    lv_obj_set_size(s_top5_btn, 104, 36);
    lv_obj_align(s_top5_btn, LV_ALIGN_TOP_MID, 58, 406);
    lv_obj_set_style_radius(s_top5_btn, 14, 0);
    lv_obj_set_style_border_width(s_top5_btn, 1, 0);
    lv_obj_set_ext_click_area(s_top5_btn, 16);
    lv_obj_t *tlab = lv_obj_get_child(s_top5_btn, 0);
    if (tlab) {
        lv_obj_set_style_text_font(tlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_top5_btn, 1);

    s_overlay_btn = app_make_btn(ctx->scr, "WEITER", on_overlay_btn, NULL);
    lv_obj_set_size(s_overlay_btn, 196, 46);
    lv_obj_align(s_overlay_btn, LV_ALIGN_TOP_MID, 0, 298);
    lv_obj_set_ext_click_area(s_overlay_btn, 14);
    app_set_hidden(s_overlay_btn, 1);
}

static void lockpick_app_enter(void) {
    s_active = 1;
    nvs_load_stats();
    app_set_hidden(s_layer, 0);
    start_new_run();

    if (!s_tm) {
        s_tm = lv_timer_create(on_lock_timer, 20, NULL);
    } else {
        lv_timer_resume(s_tm);
    }
    ESP_LOGI(TAG, "Lockpick-Ring aktiv (Best=%lug, BestLvl=%lu, Total=%lu)",
             (unsigned long)s_best_gold, (unsigned long)s_best_lvl, (unsigned long)s_tot_locks);
}

static void lockpick_app_leave(void) {
    s_active = 0;
    hs_picker_close();
    if (s_tm) {
        lv_timer_pause(s_tm);
    }
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_tap_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
    app_set_hidden(s_overlay_box, 1);
}

static void lockpick_app_side_key(int dir) {
    if (!s_active) {
        return;
    }
    if (dir > 0) {
        if (s_state == LOCK_ST_PLAY) {
            try_pick();
        } else if (s_state == LOCK_ST_OPEN) {
            app_audio_play(APP_SFX_CLICK);
            start_chest(s_chest + 1);
        } else if (s_state == LOCK_ST_GAMEOVER || s_state == LOCK_ST_VICTORY) {
            app_audio_play(APP_SFX_CLICK);
            start_new_run();
        }
    } else if (dir < 0 && s_state == LOCK_ST_PLAY) {
        app_audio_play(APP_SFX_CLICK);
        start_new_run();
    }
}

const AppDesc k_lockpick_app = {
    .id = "lockpick",
    .title_de = "Schlossknacker",
    .title_en = "Lockpick Ring",
    .subtitle_de = "Lockpick-Ring",
    .subtitle_en = "Pick the Chest",
    .accent = 0,
    .init = lockpick_app_init,
    .enter = lockpick_app_enter,
    .leave = lockpick_app_leave,
    .on_side_key = lockpick_app_side_key,
    .tick = NULL,
};
