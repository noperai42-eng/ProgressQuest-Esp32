#include "lemmings_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "nvs.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "lemmings";
static const char *NVS_NS = "pocket_goblin";

#define GRID_W       14
#define GRID_H       8
#define TILE_SZ      22
#define FIELD_W      (GRID_W * TILE_SZ) /* 308 */
#define FIELD_H      (GRID_H * TILE_SZ) /* 176 */
#define FIELD_X      79
#define FIELD_Y      104

#define LEVEL_COUNT  3
#define MAX_GOBLINS  6

enum {
    T_EMPTY = 0,
    T_STONE = 1,
    T_DIRT  = 2,
    T_BRDG  = 3,
    T_LAVA  = 4
};

enum {
    TOOL_BRIDGE = 0,
    TOOL_DIG    = 1,
    TOOL_STOP   = 2,
    TOOL_GLIDE  = 3
};

typedef struct {
    const char *name_de;
    const char *name_en;
    int start_x, start_y;
    int exit_x, exit_y;
    int goal;
    int tools[4];
    const char *rows[GRID_H];
} GoblinLevel;

/* '.'=Empty '#'=Stone 'D'=Dirt '='=Bridge '~'=Lava */
static const GoblinLevel k_levels[LEVEL_COUNT] = {
    {
        "Die Schlucht", "The Chasm",
        1, 2, 12, 2, 4,
        {2, 0, 1, 0},
        {
            "..............",
            "..............",
            "..............",
            "#####...######",
            "..............",
            "..............",
            "..............",
            "~~~~~###~~~~~~",
        }
    },
    {
        "Tiefer Schacht", "Deep Shaft",
        1, 1, 11, 5, 4,
        {1, 2, 2, 6},
        {
            ".............#",
            ".............#",
            "#####DD######.",
            ".............#",
            ".............#",
            ".............#",
            "##############",
            "##############",
        }
    },
    {
        "Katakomben", "Catacombs",
        1, 1, 12, 5, 4,
        {2, 3, 2, 6},
        {
            "..............",
            "..........D...",
            "#######..##D##",
            "..............",
            "..............",
            "..............",
            "~~~~~~########",
            "~~~~~~########",
        }
    }
};

typedef struct {
    float x, y;       /* Mittelpunkt in Feld-Koordinaten (px) */
    int dir;          /* +1 rechts, -1 links */
    int alive;
    int saved;
    int stopper;
    int glider;
    int fall_px;
    int active;
    lv_obj_t *obj;
    lv_obj_t *chute;
} Goblin;

static int s_active = 0;
static int s_lvl = 0;
static int s_tool = TOOL_BRIDGE;
static uint8_t s_grid[GRID_H][GRID_W];
static int s_tools_left[4];
static Goblin s_gobs[MAX_GOBLINS];
static int s_spawn_cnt = 0;
static int s_spawn_cd = 0;
static int s_saved = 0;
static int s_dead = 0;
static int s_done = 0;
static uint8_t s_solved_mask = 0;
static uint32_t s_total_saved = 0;

/* UI */
static lv_obj_t *s_layer;
static lv_obj_t *s_hdr_lab;
static lv_obj_t *s_hint_lab;
static lv_obj_t *s_rec_lab;
static lv_obj_t *s_tile_obj[GRID_H][GRID_W];
static lv_obj_t *s_portal_obj;
static lv_obj_t *s_chest_obj;
static lv_obj_t *s_field_hit;
static lv_obj_t *s_tool_btn[4];
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_next_lvl_btn;
static lv_timer_t *s_tm;

static void nvs_load(void) {
    s_solved_mask = 0;
    s_total_saved = 0;
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t m = 0;
        uint32_t ts = 0;
        if (nvs_get_u8(h, "solved_mask", &m) == ESP_OK) {
            s_solved_mask = m;
        }
        if (nvs_get_u32(h, "total_saved", &ts) == ESP_OK) {
            s_total_saved = ts;
        }
        nvs_close(h);
    }
}

static void nvs_save(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u8(h, "solved_mask", s_solved_mask);
        (void)nvs_set_u32(h, "total_saved", s_total_saved);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static void paint_tile(int r, int c) {
    lv_obj_t *o = s_tile_obj[r][c];
    uint8_t t = s_grid[r][c];
    if (t == T_EMPTY) {
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(o, 0, 0);
    } else if (t == T_STONE) {
        lv_obj_set_style_bg_color(o, lv_color_make(78, 76, 86), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(o, lv_color_make(108, 104, 118), 0);
        lv_obj_set_style_border_width(o, 1, 0);
    } else if (t == T_DIRT) {
        lv_obj_set_style_bg_color(o, lv_color_make(124, 78, 42), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(o, lv_color_make(166, 112, 62), 0);
        lv_obj_set_style_border_width(o, 1, 0);
    } else if (t == T_BRDG) {
        lv_obj_set_style_bg_color(o, lv_color_make(212, 168, 76), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(o, lv_color_make(250, 224, 134), 0);
        lv_obj_set_style_border_width(o, 1, 0);
    } else {
        lv_obj_set_style_bg_color(o, lv_color_make(218, 68, 36), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(o, lv_color_make(255, 164, 72), 0);
        lv_obj_set_style_border_width(o, 1, 0);
    }
}

static int is_solid(int r, int c) {
    if (c < 0 || c >= GRID_W) {
        return 1;
    }
    if (r < 0) {
        return 0;
    }
    if (r >= GRID_H) {
        return 0;
    }
    uint8_t t = s_grid[r][c];
    return (t == T_STONE || t == T_DIRT || t == T_BRDG) ? 1 : 0;
}

static void render_hud(void) {
    if (!s_active) {
        return;
    }
    const GoblinLevel *lv = &k_levels[s_lvl];
    char buf[80];
    snprintf(buf, sizeof(buf), app_tr("Lvl %d/%d | %d/%d gerettet", "Lvl %d/%d | %d/%d saved"),
             s_lvl + 1, LEVEL_COUNT, s_saved, lv->goal);
    lv_label_set_text(s_hdr_lab, buf);

    if (s_done == 1) {
        lv_label_set_text(s_hint_lab, app_tr("GESCHAFFT! Truhe erreicht!", "CLEARED! Chest reached!"));
        lv_obj_set_style_text_color(s_hint_lab, lv_color_make(122, 232, 138), 0);
    } else if (s_done == 2) {
        lv_label_set_text(s_hint_lab, app_tr("Zu wenige gerettet!", "Not enough saved!"));
        lv_obj_set_style_text_color(s_hint_lab, lv_color_make(244, 118, 108), 0);
    } else {
        lv_label_set_text(s_hint_lab,
                          app_tr("Werkzeug + Goblin tippen", "Pick tool + tap goblin"));
        lv_obj_set_style_text_color(s_hint_lab, lv_color_make(220, 206, 180), 0);
    }

    const char *tn_de[4] = {"Bruecke", "Graben", "Stopper", "Schirm"};
    const char *tn_en[4] = {"Bridge", "Dig", "Stop", "Glider"};
    for (int i = 0; i < 4; i++) {
        snprintf(buf, sizeof(buf), "%s\n%d", app_tr(tn_de[i], tn_en[i]), s_tools_left[i]);
        app_set_btn_text(s_tool_btn[i], buf);
        if (s_tools_left[i] <= 0) {
            app_style_btn(s_tool_btn[i], 3);
        } else if (s_tool == i) {
            app_style_btn(s_tool_btn[i], 1);
        } else {
            app_style_btn(s_tool_btn[i], 0);
        }
    }

    app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    app_set_btn_text(s_next_lvl_btn, app_tr("Lvl >", "Next >"));

    int solved_cnt = 0;
    for (int i = 0; i < LEVEL_COUNT; i++) {
        if (s_solved_mask & (1u << i)) {
            solved_cnt++;
        }
    }
    snprintf(buf, sizeof(buf), app_tr("Geloest: %d/%d | Gesamt: %lu", "Solved: %d/%d | Total: %lu"),
             solved_cnt, LEVEL_COUNT, (unsigned long)s_total_saved);
    lv_label_set_text(s_rec_lab, buf);
}

static void load_level(int idx) {
    if (idx < 0 || idx >= LEVEL_COUNT) {
        idx = 0;
    }
    s_lvl = idx;
    const GoblinLevel *lv = &k_levels[s_lvl];

    for (int r = 0; r < GRID_H; r++) {
        for (int c = 0; c < GRID_W; c++) {
            char ch = lv->rows[r][c];
            uint8_t t = T_EMPTY;
            if (ch == '#') {
                t = T_STONE;
            } else if (ch == 'D') {
                t = T_DIRT;
            } else if (ch == '=') {
                t = T_BRDG;
            } else if (ch == '~') {
                t = T_LAVA;
            }
            s_grid[r][c] = t;
            paint_tile(r, c);
        }
    }

    for (int i = 0; i < 4; i++) {
        s_tools_left[i] = lv->tools[i];
    }
    if (s_tools_left[s_tool] <= 0) {
        for (int i = 0; i < 4; i++) {
            if (s_tools_left[i] > 0) {
                s_tool = i;
                break;
            }
        }
    }

    lv_obj_set_pos(s_portal_obj,
                   FIELD_X + lv->start_x * TILE_SZ + 2,
                   FIELD_Y + lv->start_y * TILE_SZ + 1);
    lv_obj_set_pos(s_chest_obj,
                   FIELD_X + lv->exit_x * TILE_SZ + 2,
                   FIELD_Y + lv->exit_y * TILE_SZ + 4);

    for (int i = 0; i < MAX_GOBLINS; i++) {
        s_gobs[i].active = 0;
        s_gobs[i].alive = 0;
        s_gobs[i].saved = 0;
        s_gobs[i].stopper = 0;
        s_gobs[i].glider = 0;
        s_gobs[i].fall_px = 0;
        app_set_hidden(s_gobs[i].obj, 1);
        app_set_hidden(s_gobs[i].chute, 1);
    }
    s_spawn_cnt = 0;
    s_spawn_cd = 6;
    s_saved = 0;
    s_dead = 0;
    s_done = 0;
    render_hud();
}

static void sim_tick(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || s_done) {
        return;
    }
    const GoblinLevel *lv = &k_levels[s_lvl];

    if (s_spawn_cnt < MAX_GOBLINS) {
        s_spawn_cd--;
        if (s_spawn_cd <= 0) {
            Goblin *g = &s_gobs[s_spawn_cnt++];
            g->active = 1;
            g->alive = 1;
            g->saved = 0;
            g->stopper = 0;
            g->glider = 0;
            g->fall_px = 0;
            g->dir = 1;
            g->x = (float)(lv->start_x * TILE_SZ + TILE_SZ / 2);
            g->y = (float)(lv->start_y * TILE_SZ + TILE_SZ - 10);
            lv_obj_set_style_bg_color(g->obj, lv_color_make(98, 232, 108), 0);
            lv_obj_set_style_border_color(g->obj, lv_color_make(255, 244, 196), 0);
            app_set_hidden(g->obj, 0);
            app_set_hidden(g->chute, 1);
            s_spawn_cd = 42;
        }
    }

    int ex_cx = lv->exit_x * TILE_SZ + TILE_SZ / 2;
    int ex_cy = lv->exit_y * TILE_SZ + TILE_SZ / 2;

    for (int i = 0; i < MAX_GOBLINS; i++) {
        Goblin *g = &s_gobs[i];
        if (!g->active || !g->alive) {
            continue;
        }

        /* Truhe erreicht? */
        float edx = g->x - (float)ex_cx;
        float edy = g->y - (float)ex_cy;
        if (edx * edx + edy * edy < 15.0f * 15.0f) {
            g->alive = 0;
            g->saved = 1;
            app_set_hidden(g->obj, 1);
            app_set_hidden(g->chute, 1);
            s_saved++;
            s_total_saved++;
            app_audio_play(APP_SFX_GOBLIN_SAVE);
            render_hud();
            continue;
        }

        int foot_c = (int)(g->x / TILE_SZ);
        int foot_r = (int)((g->y + 10.0f) / TILE_SZ);

        /* Lava / aus dem Bild gefallen */
        if (foot_r >= GRID_H ||
            (foot_r >= 0 && foot_c >= 0 && foot_c < GRID_W && s_grid[foot_r][foot_c] == T_LAVA)) {
            g->alive = 0;
            app_set_hidden(g->obj, 1);
            app_set_hidden(g->chute, 1);
            s_dead++;
            app_audio_play(APP_SFX_TRAP);
            continue;
        }

        /* Schwerkraft */
        if (!is_solid(foot_r, foot_c)) {
            float fspd = g->glider ? 1.0f : 2.6f;
            g->y += fspd;
            if (!g->glider) {
                g->fall_px += 3;
            } else {
                g->fall_px = 0;
            }
            if (g->stopper) {
                g->stopper = 0;
                lv_obj_set_style_bg_color(g->obj, lv_color_make(98, 232, 108), 0);
            }
        } else {
            if (g->fall_px > 56 && !g->glider) {
                g->alive = 0;
                app_set_hidden(g->obj, 1);
                app_set_hidden(g->chute, 1);
                s_dead++;
                app_audio_play(APP_SFX_TRAP);
                continue;
            }
            g->fall_px = 0;
            g->y = (float)(foot_r * TILE_SZ - 10);

            if (!g->stopper) {
                float nx = g->x + (float)g->dir * 0.72f;
                int front_c = (int)((nx + (float)g->dir * 7.0f) / TILE_SZ);
                int body_r = (int)(g->y / TILE_SZ);

                int hit_stopper = 0;
                for (int j = 0; j < MAX_GOBLINS; j++) {
                    if (j == i || !s_gobs[j].active || !s_gobs[j].alive || !s_gobs[j].stopper) {
                        continue;
                    }
                    float sdx = nx - s_gobs[j].x;
                    float sdy = g->y - s_gobs[j].y;
                    if (sdx * sdx + sdy * sdy < 16.0f * 16.0f) {
                        hit_stopper = 1;
                        break;
                    }
                }

                if (hit_stopper || is_solid(body_r, front_c)) {
                    g->dir = -g->dir;
                } else {
                    g->x = nx;
                }
            }
        }

        lv_obj_set_pos(g->obj, FIELD_X + (int32_t)g->x - 8, FIELD_Y + (int32_t)g->y - 10);
        if (g->glider) {
            lv_obj_set_pos(g->chute, FIELD_X + (int32_t)g->x - 10, FIELD_Y + (int32_t)g->y - 19);
            app_set_hidden(g->chute, 0);
        }
    }

    if (s_saved >= lv->goal && (s_saved + s_dead) >= MAX_GOBLINS) {
        s_done = 1;
        s_solved_mask |= (uint8_t)(1u << s_lvl);
        nvs_save();
        app_audio_play(APP_SFX_LEVEL_UP);
        render_hud();
    } else if (s_dead > (MAX_GOBLINS - lv->goal)) {
        s_done = 2;
        app_audio_play(APP_SFX_GAME_OVER);
        render_hud();
    }
}

static void on_field_tap(lv_event_t *e) {
    (void)e;
    if (!s_active || s_done || s_tools_left[s_tool] <= 0) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t pt = {0, 0};
    lv_indev_get_point(indev, &pt);
    float fx = (float)(pt.x - FIELD_X);
    float fy = (float)(pt.y - FIELD_Y);

    int best = -1;
    float best_d2 = 46.0f * 46.0f;
    for (int i = 0; i < MAX_GOBLINS; i++) {
        if (!s_gobs[i].active || !s_gobs[i].alive) {
            continue;
        }
        float dx = s_gobs[i].x - fx;
        float dy = s_gobs[i].y - fy;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    if (best < 0) {
        return;
    }

    Goblin *g = &s_gobs[best];
    int c = (int)(g->x / TILE_SZ);
    int r = (int)(g->y / TILE_SZ);
    int floor_r = (int)((g->y + 10.0f) / TILE_SZ);
    int applied = 0;

    if (s_tool == TOOL_BRIDGE) {
        /* Smart-Bruecke: sucht naechste Luecke bis 4 Felder voraus und baut bis zu 3 Planken */
        int gap_c = -1;
        for (int k = 1; k <= 4; k++) {
            int tc = c + g->dir * k;
            if (tc >= 0 && tc < GRID_W && floor_r >= 0 && floor_r < GRID_H &&
                s_grid[floor_r][tc] == T_EMPTY) {
                gap_c = tc;
                break;
            }
        }
        if (gap_c >= 0) {
            int placed = 0;
            for (int k = 0; k < 3; k++) {
                int tc = gap_c + g->dir * k;
                if (tc >= 0 && tc < GRID_W && floor_r >= 0 && floor_r < GRID_H &&
                    s_grid[floor_r][tc] == T_EMPTY) {
                    s_grid[floor_r][tc] = T_BRDG;
                    paint_tile(floor_r, tc);
                    placed++;
                }
            }
            applied = (placed > 0) ? 1 : 0;
        }
    } else if (s_tool == TOOL_DIG) {
        /* Smart-Graben: prueft voraus, darunter sowie +/-1..2 Nachbarspalten */
        const int cand_dc[5] = {g->dir, 0, g->dir * 2, -g->dir, g->dir};
        const int cand_r[5] = {r, floor_r, floor_r, floor_r, floor_r};
        for (int k = 0; k < 5; k++) {
            int tc = c + cand_dc[k];
            int tr = cand_r[k];
            if (tc >= 0 && tc < GRID_W && tr >= 0 && tr < GRID_H &&
                s_grid[tr][tc] == T_DIRT) {
                s_grid[tr][tc] = T_EMPTY;
                paint_tile(tr, tc);
                applied = 1;
                break;
            }
        }
    } else if (s_tool == TOOL_STOP) {
        if (!g->stopper) {
            g->stopper = 1;
            lv_obj_set_style_bg_color(g->obj, lv_color_make(240, 84, 78), 0);
            applied = 1;
        }
    } else if (s_tool == TOOL_GLIDE) {
        if (!g->glider) {
            g->glider = 1;
            applied = 1;
        }
    }

    if (applied) {
        s_tools_left[s_tool]--;
        app_audio_play(APP_SFX_GOBLIN_BUILD);
        render_hud();
    }
}

static void on_tool_btn(lv_event_t *e) {
    if (!s_active) {
        return;
    }
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    app_audio_play(APP_SFX_CLICK);
    s_tool = t;
    render_hud();
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    load_level(s_lvl);
}

static void on_next_lvl_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    load_level((s_lvl + 1) % LEVEL_COUNT);
}

static void gob_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(14, 14, 22), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *hchip = app_make_chip(s_layer, 1);
    lv_obj_set_size(hchip, 240, 24);
    lv_obj_set_style_pad_all(hchip, 0, 0);
    lv_obj_align(hchip, LV_ALIGN_TOP_MID, 0, 48);
    s_hdr_lab = lv_label_create(hchip);
    lv_obj_set_style_text_font(s_hdr_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hdr_lab, lv_color_make(250, 232, 188), 0);
    lv_obj_center(s_hdr_lab);

    s_hint_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_hint_lab, &lv_font_montserrat_14, 0);
    lv_obj_align(s_hint_lab, LV_ALIGN_TOP_MID, 0, 78);

    /* Spielfeld-Rahmen */
    lv_obj_t *frame = lv_obj_create(s_layer);
    lv_obj_set_size(frame, FIELD_W + 4, FIELD_H + 4);
    lv_obj_set_pos(frame, FIELD_X - 2, FIELD_Y - 2);
    lv_obj_set_style_bg_color(frame, lv_color_make(22, 20, 32), 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(frame, lv_color_make(166, 138, 86), 0);
    lv_obj_set_style_border_width(frame, 2, 0);
    lv_obj_set_style_radius(frame, 6, 0);
    lv_obj_set_style_pad_all(frame, 0, 0);
    lv_obj_set_scrollable(frame, false);
    lv_obj_set_clickable(frame, false);

    for (int r = 0; r < GRID_H; r++) {
        for (int c = 0; c < GRID_W; c++) {
            lv_obj_t *t = lv_obj_create(s_layer);
            lv_obj_remove_style_all(t);
            lv_obj_set_size(t, TILE_SZ, TILE_SZ);
            lv_obj_set_pos(t, FIELD_X + c * TILE_SZ, FIELD_Y + r * TILE_SZ);
            lv_obj_set_clickable(t, false);
            s_tile_obj[r][c] = t;
        }
    }

    /* Portal (violett/gold) & Schatztruhe (gold) */
    s_portal_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_portal_obj);
    lv_obj_set_size(s_portal_obj, 18, 20);
    lv_obj_set_style_radius(s_portal_obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_portal_obj, lv_color_make(136, 72, 212), 0);
    lv_obj_set_style_bg_opa(s_portal_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_portal_obj, lv_color_make(255, 224, 128), 0);
    lv_obj_set_style_border_width(s_portal_obj, 2, 0);
    lv_obj_set_clickable(s_portal_obj, false);

    s_chest_obj = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_chest_obj);
    lv_obj_set_size(s_chest_obj, 18, 16);
    lv_obj_set_style_radius(s_chest_obj, 4, 0);
    lv_obj_set_style_bg_color(s_chest_obj, lv_color_make(232, 178, 52), 0);
    lv_obj_set_style_bg_opa(s_chest_obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_chest_obj, lv_color_make(255, 244, 180), 0);
    lv_obj_set_style_border_width(s_chest_obj, 2, 0);
    lv_obj_set_clickable(s_chest_obj, false);

    /* Goblins + Schirm (groesser & kontrastreicher fuer 1.75") */
    for (int i = 0; i < MAX_GOBLINS; i++) {
        lv_obj_t *o = lv_obj_create(s_layer);
        lv_obj_remove_style_all(o);
        lv_obj_set_size(o, 16, 20);
        lv_obj_set_style_radius(o, 6, 0);
        lv_obj_set_style_bg_color(o, lv_color_make(98, 232, 108), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(o, lv_color_make(255, 244, 196), 0);
        lv_obj_set_style_border_width(o, 2, 0);
        lv_obj_set_clickable(o, false);
        app_set_hidden(o, 1);
        s_gobs[i].obj = o;

        lv_obj_t *ch = lv_obj_create(s_layer);
        lv_obj_remove_style_all(ch);
        lv_obj_set_size(ch, 20, 8);
        lv_obj_set_style_radius(ch, 4, 0);
        lv_obj_set_style_bg_color(ch, lv_color_make(255, 218, 96), 0);
        lv_obj_set_style_bg_opa(ch, LV_OPA_COVER, 0);
        lv_obj_set_clickable(ch, false);
        app_set_hidden(ch, 1);
        s_gobs[i].chute = ch;
    }

    s_rec_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_rec_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_rec_lab, lv_color_make(188, 174, 148), 0);
    lv_obj_align(s_rec_lab, LV_ALIGN_TOP_MID, 0, 392);

    /* Touch-Feld direkt auf ctx->scr */
    s_field_hit = lv_obj_create(ctx->scr);
    lv_obj_remove_style_all(s_field_hit);
    lv_obj_set_size(s_field_hit, FIELD_W, FIELD_H);
    lv_obj_set_pos(s_field_hit, FIELD_X, FIELD_Y);
    lv_obj_set_clickable(s_field_hit, true);
    lv_obj_set_scrollable(s_field_hit, false);
    lv_obj_add_event_cb(s_field_hit, on_field_tap, LV_EVENT_PRESSED, NULL);
    app_set_hidden(s_field_hit, 1);

    /* 4 grosse Werkzeug-Buttons */
    const int tx[4] = {-120, -40, 40, 120};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = app_make_btn(ctx->scr, "", on_tool_btn, (void *)(intptr_t)i);
        lv_obj_set_size(b, 74, 44);
        lv_obj_align(b, LV_ALIGN_TOP_MID, tx[i], 292);
        lv_obj_set_ext_click_area(b, 4);
        lv_obj_t *lab = lv_obj_get_child(b, 0);
        if (lab) {
            lv_obj_set_style_text_align(lab, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(lab, &lv_font_montserrat_14, 0);
        }
        s_tool_btn[i] = b;
        app_set_hidden(b, 1);
    }

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 96, 34);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, -58, 348);
    lv_obj_set_ext_click_area(s_reset_btn, 6);
    lv_obj_t *rlab = lv_obj_get_child(s_reset_btn, 0);
    if (rlab) {
        lv_obj_set_style_text_font(rlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_reset_btn, 1);

    s_next_lvl_btn = app_make_btn(ctx->scr, "Lvl >", on_next_lvl_btn, NULL);
    lv_obj_set_size(s_next_lvl_btn, 96, 34);
    lv_obj_align(s_next_lvl_btn, LV_ALIGN_TOP_MID, 58, 348);
    lv_obj_set_ext_click_area(s_next_lvl_btn, 6);
    lv_obj_t *nlab = lv_obj_get_child(s_next_lvl_btn, 0);
    if (nlab) {
        lv_obj_set_style_text_font(nlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_next_lvl_btn, 1);

    s_tm = lv_timer_create(sim_tick, 50, NULL);
    lv_timer_pause(s_tm);
}

static void gob_enter(void) {
    s_active = 1;
    nvs_load();
    app_set_hidden(s_layer, 0);
    app_set_hidden(s_field_hit, 0);
    for (int i = 0; i < 4; i++) {
        app_set_hidden(s_tool_btn[i], 0);
    }
    app_set_hidden(s_reset_btn, 0);
    app_set_hidden(s_next_lvl_btn, 0);
    load_level(s_lvl);
    if (s_tm) {
        lv_timer_resume(s_tm);
    }
    ESP_LOGI(TAG, "Mini-Goblins aktiv (Mask=0x%02X, Gesamt=%lu)",
             (unsigned)s_solved_mask, (unsigned long)s_total_saved);
}

static void gob_leave(void) {
    s_active = 0;
    if (s_tm) {
        lv_timer_pause(s_tm);
    }
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_field_hit, 1);
    for (int i = 0; i < 4; i++) {
        app_set_hidden(s_tool_btn[i], 1);
    }
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_next_lvl_btn, 1);
}

static void gob_side_key(int dir) {
    if (!s_active) {
        return;
    }
    if (dir > 0) {
        load_level(s_lvl);
    } else if (dir < 0) {
        s_tool = (s_tool + 1) % 4;
        render_hud();
    }
}

const AppDesc k_lemmings_app = {
    .id = "lemmings",
    .title_de = "Mini-Goblins",
    .title_en = "Mini Goblins",
    .subtitle_de = "Portal-Puzzle",
    .subtitle_en = "Portal Puzzle",
    .accent = 0,
    .init = gob_init,
    .enter = gob_enter,
    .leave = gob_leave,
    .on_side_key = gob_side_key,
    .tick = NULL,
};
