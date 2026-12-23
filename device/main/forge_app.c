#include "forge_app.h"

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

static const char *TAG = "forge";
static const char *NVS_NS = "pocket_forge";

#define FORGE_MAX_LEVELS   15
#define FORGE_MAX_LIVES    3
#define FORGE_RING_D       306
#define FORGE_ARC_W        12
#define FORGE_CENTER_DY    8
#define DEG_TO_RAD         0.01745329252f
#define SHAKE_COOLDOWN_MS  360u

typedef enum {
    FORGE_ST_PLAY = 0,
    FORGE_ST_CLEAR = 1,
    FORGE_ST_VICTORY = 2,
    FORGE_ST_OVER = 3,
    FORGE_ST_TOP5 = 4
} ForgeState;

typedef struct {
    const char *de;
    const char *en;
    uint8_t strikes;
} ForgeItemDef;

static const ForgeItemDef k_forge_items[FORGE_MAX_LEVELS] = {
    {"Eisen-Dolch",           "Iron Dagger",         4},
    {"Kupfer-Messer",         "Copper Knife",        4},
    {"Jagd-Speer",            "Hunting Spear",       4},
    {"Stahl-Kurzschwert",     "Steel Shortsword",    5},
    {"Krieger-Axt",           "Warrior Axe",         5},
    {"Ritter-Langschwert",    "Knight Longsword",    5},
    {"Morgenstern",           "Morningstar",         5},
    {"Silber-Rapier",         "Silver Rapier",       6},
    {"Kriegs-Hammer",         "War Hammer",          6},
    {"Flammen-Hellebarde",    "Flame Halberd",       6},
    {"Drachen-Speer",         "Dragon Lance",        7},
    {"Runen-Streitaxt",       "Rune Battleaxe",      7},
    {"Sonnen-Klinge",         "Sunblade",            7},
    {"Sternen-Schwert",       "Starforged Sword",    8},
    {"Mythische Runenklinge", "Mythic Runeblade",    8},
};

static int s_active = 0;
static ForgeState s_state = FORGE_ST_PLAY;
static int s_lvl = 1;           /* 1..FORGE_MAX_LEVELS */
static int s_strike = 0;
static int s_lives = FORGE_MAX_LIVES;
static int s_hits_gold = 0;
static uint32_t s_item_score = 0;
static uint32_t s_score = 0;
static uint32_t s_best_score = 0;
static uint32_t s_best_lvl = 0;
static uint32_t s_forged_cnt = 0;
static HsTable s_hs;
static int s_hs_submitted = 0;

static float s_angle_deg = 270.0f;
static float s_speed_dps = 118.0f;
static float s_dir = 1.0f;
static float s_sweet_center = 90.0f;
static float s_sweet_width = 62.0f;
static float s_flash_s = 0.0f;
static int s_flash_kind = 0;
static float s_strike_elapsed_s = 0.0f;
static uint32_t s_last_tick_ms = 0;
static uint32_t s_last_shake_ms = 0;
static int s_imu_ok = 0;

static lv_obj_t *s_layer;
static lv_obj_t *s_hud_lvl_lab;
static lv_obj_t *s_ember_dot[FORGE_MAX_LIVES];
static lv_obj_t *s_hud_hit_lab;
static lv_obj_t *s_hud_score_lab;
static lv_obj_t *s_ring;
static lv_obj_t *s_sweet_arc;
static lv_obj_t *s_anvil_base;
static lv_obj_t *s_anvil_top;
static lv_obj_t *s_blade_obj;
static lv_obj_t *s_blade_hilt;
static lv_obj_t *s_item_lab;
static lv_obj_t *s_grade_lab;
static lv_obj_t *s_spark_wrap;
static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

static lv_obj_t *s_tap_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_overlay_btn;
static lv_timer_t *s_tm;

static uint32_t now_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static float norm_deg(float d) {
    while (d < 0.0f) d += 360.0f;
    while (d >= 360.0f) d -= 360.0f;
    return d;
}

static float angle_diff(float a, float b) {
    float d = fabsf(norm_deg(a) - norm_deg(b));
    return (d > 180.0f) ? (360.0f - d) : d;
}

static const ForgeItemDef *cur_item(void) {
    int idx = s_lvl - 1;
    if (idx < 0) idx = 0;
    if (idx >= FORGE_MAX_LEVELS) idx = FORGE_MAX_LEVELS - 1;
    return &k_forge_items[idx];
}

static uint32_t item_max_score(int lvl, uint8_t strikes) {
    return (uint32_t)strikes * (uint32_t)(120 + lvl * 15);
}

static const char *item_grade(uint32_t sc, uint32_t max_sc) {
    if (max_sc == 0u) max_sc = 1u;
    uint32_t pct = (sc * 100u) / max_sc;
    if (pct >= 92u) return app_tr("Legendaer!", "Legendary!");
    if (pct >= 78u) return app_tr("Meisterwerk", "Masterwork");
    if (pct >= 62u) return app_tr("Runenstahl", "Runesteel");
    if (pct >= 44u) return app_tr("Stahl", "Steel");
    if (pct >= 26u) return app_tr("Eisen", "Iron");
    return app_tr("Rostig", "Rusty");
}

static void nvs_load(void) {
    s_best_score = 0;
    s_best_lvl = 0;
    s_forged_cnt = 0;
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint32_t v = 0;
        if (nvs_get_u32(h, "best", &v) == ESP_OK) s_best_score = v;
        if (nvs_get_u32(h, "best_lvl", &v) == ESP_OK) s_best_lvl = v;
        if (nvs_get_u32(h, "count", &v) == ESP_OK) s_forged_cnt = v;
        nvs_close(h);
    }
    hs_load(NVS_NS, &s_hs);
}

static void nvs_save(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u32(h, "best", s_best_score);
        (void)nvs_set_u32(h, "best_lvl", s_best_lvl);
        (void)nvs_set_u32(h, "count", s_forged_cnt);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static void update_blade_visual(void) {
    const ForgeItemDef *it = cur_item();
    uint32_t max_sc = item_max_score(s_lvl, it->strikes);
    uint32_t pct = (max_sc > 0u) ? ((s_item_score * 100u) / max_sc) : 0u;
    lv_color_t col;
    if (pct >= 90u) col = lv_color_make(120, 236, 255);
    else if (pct >= 72u) col = lv_color_make(255, 224, 102);
    else if (pct >= 48u) col = lv_color_make(255, 148, 62);
    else if (pct >= 24u) col = lv_color_make(220, 96, 46);
    else col = lv_color_make(128, 120, 128);
    lv_obj_set_style_bg_color(s_blade_obj, col, 0);
    lv_label_set_text(s_item_lab, app_tr(it->de, it->en));
    lv_label_set_text(s_grade_lab, item_grade(s_item_score, max_sc));
}

static void render_hud(void) {
    const ForgeItemDef *it = cur_item();
    char buf[32];
    snprintf(buf, sizeof(buf), "L%d/%d", s_lvl, FORGE_MAX_LEVELS);
    lv_label_set_text(s_hud_lvl_lab, buf);

    for (int i = 0; i < FORGE_MAX_LIVES; i++) {
        if (i < s_lives) {
            lv_obj_set_style_bg_color(s_ember_dot[i], lv_color_make(255, 134, 48), 0);
            lv_obj_set_style_border_color(s_ember_dot[i], lv_color_make(255, 224, 128), 0);
        } else {
            lv_obj_set_style_bg_color(s_ember_dot[i], lv_color_make(48, 28, 26), 0);
            lv_obj_set_style_border_color(s_ember_dot[i], lv_color_make(96, 62, 58), 0);
        }
    }

    int cur_hit = (s_strike < (int)it->strikes) ? (s_strike + 1) : (int)it->strikes;
    snprintf(buf, sizeof(buf), "%d/%d", cur_hit, (int)it->strikes);
    lv_label_set_text(s_hud_hit_lab, buf);

    snprintf(buf, sizeof(buf), "%lu P", (unsigned long)s_score);
    lv_label_set_text(s_hud_score_lab, buf);

    app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    app_set_btn_text(s_top5_btn, "Top 5");
}

static void update_spark(void) {
    if (s_state != FORGE_ST_PLAY) {
        app_set_hidden(s_spark_wrap, 1);
        return;
    }
    app_set_hidden(s_spark_wrap, 0);
    float r = (float)FORGE_RING_D * 0.5f - (float)FORGE_ARC_W * 0.5f;
    float rad = s_angle_deg * DEG_TO_RAD;
    lv_obj_align(s_spark_wrap, LV_ALIGN_CENTER,
                 (int)lroundf(r * cosf(rad)),
                 (int)lroundf(r * sinf(rad)) + FORGE_CENTER_DY);
}

static void show_overlay(int show, const char *title, const char *body, const char *btn, int accent) {
    app_set_hidden(s_overlay_box, !show);
    app_set_hidden(s_overlay_btn, !show);
    app_set_hidden(s_tap_btn, show);
    app_set_hidden(s_reset_btn, show);
    app_set_hidden(s_top5_btn, show);
    if (show) {
        lv_label_set_text(s_overlay_title, title);
        lv_label_set_text(s_overlay_body, body);
        app_set_btn_text(s_overlay_btn, btn);
        app_style_btn(s_overlay_btn, accent);
    }
}

static void setup_strike(int idx) {
    s_strike = idx;
    s_strike_elapsed_s = 0.0f;

    int spd = 118 + (s_lvl - 1) * 14 + idx * 12;
    if (spd < 118) spd = 118;
    else if (spd > 348) spd = 348;
    s_speed_dps = (float)spd;
    s_dir = (idx & 1) ? -1.0f : 1.0f;

    int w = 62 - ((s_lvl - 1) * 24) / 10 - idx * 2;
    if (w < 22) w = 22;
    else if (w > 62) w = 62;
    s_sweet_width = (float)w;

    s_sweet_center = norm_deg(s_angle_deg + s_dir * (96.0f + (float)(esp_random() % 168u)));

    uint32_t start = (uint32_t)lroundf(norm_deg(s_sweet_center - s_sweet_width * 0.5f));
    uint32_t sweep = (uint32_t)lroundf(s_sweet_width);
    lv_arc_set_rotation(s_sweet_arc, start);
    lv_arc_set_bg_angles(s_sweet_arc, 0, sweep);
    app_set_hidden(s_sweet_arc, 0);
    update_spark();
    update_blade_visual();
    render_hud();
}

static void start_level(int lvl) {
    s_lvl = (lvl < 1) ? 1 : ((lvl > FORGE_MAX_LEVELS) ? FORGE_MAX_LEVELS : lvl);
    s_lives = FORGE_MAX_LIVES;
    s_item_score = 0;
    s_hits_gold = 0;
    s_angle_deg = 270.0f;
    s_flash_s = 0.0f;
    s_state = FORGE_ST_PLAY;
    s_last_tick_ms = now_ms();
    show_overlay(0, "", "", "", 0);
    setup_strike(0);
}

static void start_run(void) {
    s_score = 0;
    s_hs_submitted = 0;
    start_level(1);
}

static void on_forge_hs_done(const char *name4, void *ud) {
    int won = (int)(intptr_t)ud;
    if (!s_active) return;
    hs_insert(&s_hs, name4, s_score, (uint16_t)s_lvl);
    hs_save(NVS_NS, &s_hs);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = won ? FORGE_ST_VICTORY : FORGE_ST_OVER;
    show_overlay(1,
                 won ? app_tr("MEISTER-SCHMIED!", "MASTER SMITH!")
                     : app_tr("TOP 5 SCHMIEDE", "TOP 5 SMITHS"),
                 body, app_tr("NEUER RUN", "NEW RUN"), won ? 1 : 2);
}

static void do_strike(void) {
    if (!s_active || s_state != FORGE_ST_PLAY) return;
    app_host_notify_activity();

    const ForgeItemDef *it = cur_item();
    float diff = angle_diff(s_angle_deg, s_sweet_center);
    float half = s_sweet_width * 0.5f;
    uint32_t pts = 0;
    int missed = 0;

    if (diff <= half * 0.45f) {
        pts = (uint32_t)(120 + s_lvl * 15);
        s_hits_gold++;
        s_flash_kind = 1;
        app_audio_play(APP_SFX_ANVIL);
    } else if (diff <= half + 4.0f) {
        pts = (uint32_t)(75 + s_lvl * 10);
        s_flash_kind = 1;
        app_audio_play(APP_SFX_ANVIL);
    } else if (diff <= half + 16.0f) {
        pts = (uint32_t)(30 + s_lvl * 4);
        s_flash_kind = 2;
        app_audio_play(APP_SFX_WALL_BUMP);
    } else {
        missed = 1;
        s_lives--;
        s_flash_kind = 3;
        app_audio_play(APP_SFX_LOCK_BREAK);
    }

    if (pts > 0u && s_strike_elapsed_s < 2.0f) {
        uint32_t spb = (uint32_t)((2.0f - s_strike_elapsed_s) * 17.5f);
        if (spb > 35u) spb = 35u;
        pts += spb;
    }

    s_item_score += pts;
    s_score += pts;
    s_flash_s = 0.28f;

    if (missed && s_lives <= 0) {
        s_lives = 0;
        if (s_score > s_best_score) s_best_score = s_score;
        if ((uint32_t)s_lvl > s_best_lvl) s_best_lvl = (uint32_t)s_lvl;
        nvs_save();
        app_set_hidden(s_sweet_arc, 1);
        app_set_hidden(s_spark_wrap, 1);
        s_state = FORGE_ST_OVER;
        render_hud();
        app_audio_play(APP_SFX_GAME_OVER);

        if (!s_hs_submitted && hs_qualifies(&s_hs, s_score)) {
            s_hs_submitted = 1;
            char sub[64];
            snprintf(sub, sizeof(sub), "L%d | %lu P", s_lvl, (unsigned long)s_score);
            show_overlay(0, "", "", "", 0);
            app_set_hidden(s_tap_btn, 1);
            app_set_hidden(s_reset_btn, 1);
            app_set_hidden(s_top5_btn, 1);
            hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub,
                           on_forge_hs_done, (void *)(intptr_t)0);
        } else {
            char body[144];
            snprintf(body, sizeof(body),
                     app_tr("%s (L%d/%d)\nPunkte: %lu P\nBest: L%lu | %lu P",
                            "%s (L%d/%d)\nScore: %lu pts\nBest: L%lu | %lu pts"),
                     app_tr(it->de, it->en), s_lvl, FORGE_MAX_LEVELS,
                     (unsigned long)s_score,
                     (unsigned long)s_best_lvl, (unsigned long)s_best_score);
            show_overlay(1, app_tr("KLINGE ZERBROCHEN!", "BLADE SHATTERED!"),
                         body, app_tr("NEUER RUN", "NEW RUN"), 2);
        }
        return;
    }

    if (s_strike + 1 >= (int)it->strikes) {
        uint32_t clear_bonus = (uint32_t)(s_lvl * 35 + s_lives * 25);
        int all_done = (s_lvl >= FORGE_MAX_LEVELS) ? 1 : 0;
        if (all_done) clear_bonus += 500u;
        s_score += clear_bonus;
        s_forged_cnt++;
        if (s_score > s_best_score) s_best_score = s_score;
        if ((uint32_t)s_lvl > s_best_lvl) s_best_lvl = (uint32_t)s_lvl;
        nvs_save();

        uint32_t max_sc = item_max_score(s_lvl, it->strikes);
        const char *grd = item_grade(s_item_score, max_sc);
        update_blade_visual();
        render_hud();
        app_set_hidden(s_sweet_arc, 1);
        app_set_hidden(s_spark_wrap, 1);
        app_audio_play(all_done ? APP_SFX_LEVEL_UP : APP_SFX_LOCK_OPEN);

        if (all_done) {
            s_state = FORGE_ST_VICTORY;
            if (!s_hs_submitted && hs_qualifies(&s_hs, s_score)) {
                s_hs_submitted = 1;
                char sub[64];
                snprintf(sub, sizeof(sub), app_tr("Score: %lu P", "Score: %lu pts"), (unsigned long)s_score);
                show_overlay(0, "", "", "", 0);
                app_set_hidden(s_tap_btn, 1);
                app_set_hidden(s_reset_btn, 1);
                app_set_hidden(s_top5_btn, 1);
                hs_picker_open(app_tr("MEISTER-SCHMIED!", "MASTER SMITH!"), sub,
                               on_forge_hs_done, (void *)(intptr_t)1);
            } else {
                char body[160];
                snprintf(body, sizeof(body),
                         app_tr("Alle %d Waffen geschmiedet!\n%s\nGesamt: %lu P (+500)",
                                "All %d weapons forged!\n%s\nTotal: %lu pts (+500)"),
                         FORGE_MAX_LEVELS, grd, (unsigned long)s_score);
                show_overlay(1, app_tr("MEISTER-SCHMIED!", "MASTER SMITH!"),
                             body, app_tr("NEUER RUN", "NEW RUN"), 1);
            }
        } else {
            s_state = FORGE_ST_CLEAR;
            char body[160];
            snprintf(body, sizeof(body),
                     app_tr("%s\nWertung: %s\nBonus: +%lu | Gesamt: %lu P",
                            "%s\nGrade: %s\nBonus: +%lu | Total: %lu pts"),
                     app_tr(it->de, it->en), grd,
                     (unsigned long)clear_bonus, (unsigned long)s_score);
            show_overlay(1, app_tr("GESCHMIEDET!", "FORGED!"),
                         body, app_tr("WEITER", "NEXT"), 1);
        }
    } else if (!missed) {
        setup_strike(s_strike + 1);
    } else {
        /* Nach einem Fehlschlag mit verbleibender Glut gleichen Schlag weiterversuchen */
        s_strike_elapsed_s = 0.0f;
        render_hud();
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

    if (s_flash_s > 0.0f) {
        s_flash_s -= dt;
        if (s_flash_s <= 0.0f) {
            lv_obj_set_style_border_color(s_anvil_top, lv_color_make(176, 152, 118), 0);
        } else if (s_flash_kind == 1) {
            lv_obj_set_style_border_color(s_anvil_top, lv_color_make(255, 224, 96), 0);
        } else if (s_flash_kind == 3) {
            lv_obj_set_style_border_color(s_anvil_top, lv_color_make(240, 72, 72), 0);
        }
    }

    if (s_state != FORGE_ST_PLAY) return;

    s_strike_elapsed_s += dt;
    s_angle_deg = norm_deg(s_angle_deg + s_dir * s_speed_dps * dt);
    update_spark();

    /* Optionaler Hammerschlag per kurzem Schuetteln/Klopfen */
    if (s_imu_ok && (now - s_last_shake_ms) >= SHAKE_COOLDOWN_MS) {
        float ax = 0.0f, ay = 0.0f, az = 1.0f;
        if (imu_qmi8658_read_accel(&ax, &ay, &az)) {
            float mag = sqrtf(ax * ax + ay * ay + az * az);
            if (fabsf(mag - 1.0f) > 1.25f) {
                s_last_shake_ms = now;
                do_strike();
            }
        }
    }
}

static void on_tap_btn(lv_event_t *e) {
    (void)e;
    do_strike();
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != FORGE_ST_PLAY) return;
    app_audio_play(APP_SFX_CLICK);
    start_run();
}

static void on_top5_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != FORGE_ST_PLAY) return;
    app_audio_play(APP_SFX_CLICK);
    char body[192];
    hs_format_lines(&s_hs, body, sizeof(body), " P");
    s_state = FORGE_ST_TOP5;
    show_overlay(1, app_tr("TOP 5 SCHMIEDE", "TOP 5 SMITHS"), body,
                 app_tr("SCHLIESSEN", "CLOSE"), 0);
}

static void on_overlay_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    if (s_state == FORGE_ST_CLEAR) {
        start_level(s_lvl + 1);
    } else if (s_state == FORGE_ST_TOP5) {
        s_state = FORGE_ST_PLAY;
        show_overlay(0, "", "", "", 0);
        app_set_hidden(s_sweet_arc, 0);
        update_spark();
    } else {
        start_run();
    }
}

static void forge_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(20, 11, 10), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *hud = app_make_chip(s_layer, 1);
    lv_obj_set_size(hud, 272, 24);
    lv_obj_set_style_pad_all(hud, 0, 0);
    lv_obj_align(hud, LV_ALIGN_TOP_MID, 0, 48);

    s_hud_lvl_lab = lv_label_create(hud);
    lv_obj_set_style_text_font(s_hud_lvl_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_lvl_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_align(s_hud_lvl_lab, LV_ALIGN_LEFT_MID, 10, 0);

    for (int i = 0; i < FORGE_MAX_LIVES; i++) {
        lv_obj_t *d = lv_obj_create(hud);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 10, 10);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_make(255, 134, 48), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(d, lv_color_make(255, 224, 128), 0);
        lv_obj_set_style_border_width(d, 1, 0);
        lv_obj_align(d, LV_ALIGN_LEFT_MID, 72 + i * 14, 0);
        lv_obj_set_clickable(d, false);
        s_ember_dot[i] = d;
    }

    s_hud_hit_lab = lv_label_create(hud);
    lv_obj_set_style_text_font(s_hud_hit_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_hit_lab, lv_color_make(224, 212, 194), 0);
    lv_obj_align(s_hud_hit_lab, LV_ALIGN_LEFT_MID, 122, 0);

    s_hud_score_lab = lv_label_create(hud);
    lv_obj_set_style_text_font(s_hud_score_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_score_lab, lv_color_make(255, 212, 86), 0);
    lv_obj_align(s_hud_score_lab, LV_ALIGN_RIGHT_MID, -10, 0);

    s_ring = lv_arc_create(s_layer);
    lv_obj_set_size(s_ring, FORGE_RING_D, FORGE_RING_D);
    lv_obj_align(s_ring, LV_ALIGN_CENTER, 0, FORGE_CENTER_DY);
    lv_arc_set_bg_angles(s_ring, 0, 360);
    lv_arc_set_value(s_ring, 0);
    lv_obj_remove_style(s_ring, NULL, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_ring, 0, 0);
    lv_obj_set_style_arc_width(s_ring, FORGE_ARC_W, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_ring, lv_color_make(62, 34, 28), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_ring, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_clickable(s_ring, false);

    s_sweet_arc = lv_arc_create(s_layer);
    lv_obj_set_size(s_sweet_arc, FORGE_RING_D, FORGE_RING_D);
    lv_obj_align(s_sweet_arc, LV_ALIGN_CENTER, 0, FORGE_CENTER_DY);
    lv_arc_set_bg_angles(s_sweet_arc, 0, 50);
    lv_arc_set_value(s_sweet_arc, 0);
    lv_obj_remove_style(s_sweet_arc, NULL, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_sweet_arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_sweet_arc, 0, 0);
    lv_obj_set_style_arc_width(s_sweet_arc, FORGE_ARC_W + 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_sweet_arc, lv_color_make(255, 198, 56), LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_sweet_arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(s_sweet_arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_clickable(s_sweet_arc, false);

    /* Amboss & gluehende Klinge in der Mitte */
    s_anvil_base = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_anvil_base);
    lv_obj_set_size(s_anvil_base, 92, 26);
    lv_obj_align(s_anvil_base, LV_ALIGN_CENTER, 0, FORGE_CENTER_DY + 20);
    lv_obj_set_style_bg_color(s_anvil_base, lv_color_make(48, 44, 52), 0);
    lv_obj_set_style_bg_opa(s_anvil_base, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_anvil_base, 6, 0);
    lv_obj_set_clickable(s_anvil_base, false);

    s_anvil_top = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_anvil_top);
    lv_obj_set_size(s_anvil_top, 144, 24);
    lv_obj_align(s_anvil_top, LV_ALIGN_CENTER, 0, FORGE_CENTER_DY);
    lv_obj_set_style_bg_color(s_anvil_top, lv_color_make(76, 70, 82), 0);
    lv_obj_set_style_bg_opa(s_anvil_top, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_anvil_top, 8, 0);
    lv_obj_set_style_border_color(s_anvil_top, lv_color_make(176, 152, 118), 0);
    lv_obj_set_style_border_width(s_anvil_top, 2, 0);
    lv_obj_set_clickable(s_anvil_top, false);

    s_blade_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_blade_obj);
    lv_obj_set_size(s_blade_obj, 128, 12);
    lv_obj_align(s_blade_obj, LV_ALIGN_CENTER, 12, FORGE_CENTER_DY - 18);
    lv_obj_set_style_bg_color(s_blade_obj, lv_color_make(140, 130, 132), 0);
    lv_obj_set_style_bg_opa(s_blade_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_blade_obj, 5, 0);
    lv_obj_set_clickable(s_blade_obj, false);

    s_blade_hilt = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_blade_hilt);
    lv_obj_set_size(s_blade_hilt, 14, 30);
    lv_obj_align(s_blade_hilt, LV_ALIGN_CENTER, -52, FORGE_CENTER_DY - 18);
    lv_obj_set_style_bg_color(s_blade_hilt, lv_color_make(198, 160, 74), 0);
    lv_obj_set_style_bg_opa(s_blade_hilt, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_blade_hilt, 3, 0);
    lv_obj_set_clickable(s_blade_hilt, false);

    s_item_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_item_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_item_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_align(s_item_lab, LV_ALIGN_CENTER, 0, FORGE_CENTER_DY + 52);

    s_grade_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_grade_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_grade_lab, lv_color_make(224, 210, 190), 0);
    lv_obj_align(s_grade_lab, LV_ALIGN_CENTER, 0, FORGE_CENTER_DY + 74);

    s_spark_wrap = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_spark_wrap);
    lv_obj_set_size(s_spark_wrap, 24, 24);
    lv_obj_set_style_radius(s_spark_wrap, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_spark_wrap, lv_color_make(255, 240, 180), 0);
    lv_obj_set_style_bg_opa(s_spark_wrap, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_spark_wrap, lv_color_make(255, 118, 42), 0);
    lv_obj_set_style_border_width(s_spark_wrap, 3, 0);
    lv_obj_set_clickable(s_spark_wrap, false);

    s_overlay_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_overlay_box, 294, 168);
    lv_obj_align(s_overlay_box, LV_ALIGN_TOP_MID, 0, 152);
    lv_obj_set_style_bg_color(s_overlay_box, lv_color_make(16, 10, 14), 0);
    lv_obj_set_style_bg_opa(s_overlay_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_overlay_box, 16, 0);
    lv_obj_set_style_border_color(s_overlay_box, lv_color_make(244, 188, 86), 0);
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

    s_tap_btn = lv_button_create(ctx->scr);
    lv_obj_remove_style_all(s_tap_btn);
    lv_obj_set_size(s_tap_btn, 466, 350);
    lv_obj_align(s_tap_btn, LV_ALIGN_TOP_MID, 0, 52);
    lv_obj_set_clickable(s_tap_btn, true);
    lv_obj_set_scrollable(s_tap_btn, false);
    lv_obj_add_event_cb(s_tap_btn, on_tap_btn, LV_EVENT_PRESSED, NULL);
    app_set_hidden(s_tap_btn, 1);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 104, 34);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, -58, 406);
    lv_obj_set_ext_click_area(s_reset_btn, 14);
    app_set_hidden(s_reset_btn, 1);

    s_top5_btn = app_make_btn(ctx->scr, "Top 5", on_top5_btn, NULL);
    lv_obj_set_size(s_top5_btn, 104, 34);
    lv_obj_align(s_top5_btn, LV_ALIGN_TOP_MID, 58, 406);
    lv_obj_set_ext_click_area(s_top5_btn, 14);
    app_set_hidden(s_top5_btn, 1);

    s_overlay_btn = app_make_btn(ctx->scr, "NOCHMAL", on_overlay_btn, NULL);
    lv_obj_set_size(s_overlay_btn, 196, 44);
    lv_obj_align(s_overlay_btn, LV_ALIGN_TOP_MID, 0, 298);
    lv_obj_set_ext_click_area(s_overlay_btn, 12);
    app_set_hidden(s_overlay_btn, 1);
}

static void forge_enter(void) {
    s_active = 1;
    nvs_load();
    s_imu_ok = imu_qmi8658_init() ? 1 : 0;
    s_last_shake_ms = now_ms();
    app_set_hidden(s_layer, 0);
    start_run();
    if (!s_tm) s_tm = lv_timer_create(on_timer, 20, NULL);
    else lv_timer_resume(s_tm);
    ESP_LOGI(TAG, "Runen-Schmiede aktiv (Best=%lu, BestLvl=%lu)",
             (unsigned long)s_best_score, (unsigned long)s_best_lvl);
}

static void forge_leave(void) {
    s_active = 0;
    hs_picker_close();
    if (s_tm) lv_timer_pause(s_tm);
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_tap_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
}

static void forge_side_key(int dir) {
    if (!s_active) return;
    if (dir > 0) {
        if (s_state == FORGE_ST_PLAY) do_strike();
        else if (s_state == FORGE_ST_CLEAR) start_level(s_lvl + 1);
        else start_run();
    } else if (dir < 0 && s_state == FORGE_ST_PLAY) {
        app_audio_play(APP_SFX_CLICK);
        start_run();
    }
}

const AppDesc k_forge_app = {
    .id = "forge",
    .title_de = "Runen-Schmiede",
    .title_en = "Rune Forge",
    .subtitle_de = "15 Schmiede-Stufen",
    .subtitle_en = "15-Level Forging",
    .accent = 0,
    .init = forge_init,
    .enter = forge_enter,
    .leave = forge_leave,
    .on_side_key = forge_side_key,
    .tick = NULL,
};
