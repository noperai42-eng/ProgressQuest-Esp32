#include "maze_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "imu_qmi8658.h"
#include "nvs.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "maze";
static const char *NVS_NS = "pocket_maze";

/* ============================================================================
 * KONSTANTEN & GEOMETRIE
 * ========================================================================== */

#define MAZE_IMG_SIZE       340
#define MAZE_HALF           170.0f
#define ARENA_R             158.0f
#define OUTER_WALL_R        167.0f
#define WALL_HALF           3.5f
#define BALL_R              7.0f
#define ITEM_PICK_R         14.0f
#define TRAP_HIT_R          11.0f /* BALL_R (7) + verzeihender Fallen-Kern (~4..7) */

#define MAZE_LEVEL_COUNT    6
#define MAZE_MAX_ARCS       8
#define MAZE_MAX_WALLS      8
#define MAZE_MAX_PILLARS    4
#define MAZE_MAX_ITEMS      10
#define MAZE_MAX_TRAPS      6
#define MAZE_MAX_HEARTS     3

#define IMU_DEADZONE_G      0.025f
#define IMU_MAX_TILT_G      0.70f
#define ACCEL_GAIN          2650.0f /* px/s^2 pro g */
#define VEL_DAMPING         2.4f    /* sanfte Rollreibung */
#define MAX_SPEED           470.0f  /* px/s */
#define RESTITUTION         0.42f
#define SUB_STEPS           4

#define BUMP_MIN_SPEED      55.0f
#define BUMP_COOLDOWN_MS    120u
#define ACTIVITY_PING_MS    2000u
#define DEG_TO_RAD          0.01745329252f
#define RAD_TO_DEG          57.2957795131f
#define TWO_PI_F            6.28318530718f

typedef enum {
    ITEM_COIN = 0,
    ITEM_POTION = 1
} MazeItemType;

typedef enum {
    TRAP_SPIKE = 0,
    TRAP_ABYSS = 1
} MazeTrapKind;

typedef enum {
    MAZE_ST_PLAY = 0,
    MAZE_ST_CLEAR = 1,
    MAZE_ST_VICTORY = 2,
    MAZE_ST_GAMEOVER = 3
} MazeState;

typedef struct {
    float r;
    float a0_deg;
    float sweep_deg; /* positiv im Uhrzeigersinn (0=rechts, 90=unten) */
} MazeArc;

typedef struct {
    float r0;
    float r1;
    float deg;
} MazeWall;

typedef struct {
    float x;
    float y;
    float r;
} MazePillar;

typedef struct {
    float x;
    float y;
    uint8_t type;
} MazeItem;

typedef struct {
    float x;
    float y;
    float r;
    uint8_t kind;
} MazeTrap;

typedef struct {
    const char *name_de;
    const char *name_en;
    uint16_t time_limit_s;
    float start_x;
    float start_y;
    float goal_x;
    float goal_y;
    uint8_t arc_n;
    uint8_t wall_n;
    uint8_t pillar_n;
    uint8_t item_n;
    uint8_t trap_n;
    MazeArc arcs[MAZE_MAX_ARCS];
    MazeWall walls[MAZE_MAX_WALLS];
    MazePillar pillars[MAZE_MAX_PILLARS];
    MazeItem items[MAZE_MAX_ITEMS];
    MazeTrap traps[MAZE_MAX_TRAPS];
} MazeLevel;

/* ============================================================================
 * 6 HANDGEFERTIGTE RPG-LEVEL (konzentrische Ringe, Engpaesse, Fallen-Kammern)
 * ========================================================================== */

static const MazeLevel k_levels[MAZE_LEVEL_COUNT] = {
    /* Level 1: Vorhof der Runen — Einstieg ohne Fallen (2 Ringe) */
    {
        .name_de = "Vorhof der Runen",
        .name_en = "Rune Courtyard",
        .time_limit_s = 35,
        .start_x = 0.0f, .start_y = -134.0f,
        .goal_x = 0.0f, .goal_y = 0.0f,
        .arc_n = 2, .wall_n = 1, .pillar_n = 0, .item_n = 4, .trap_n = 0,
        .arcs = {
            {108.0f, 115.0f, 310.0f}, /* Tor unten bei 90 deg (50 deg breit) */
            {56.0f, 298.0f, 304.0f},  /* Tor oben bei 270 deg (56 deg breit) */
        },
        .walls = {
            {108.0f, 158.0f, 180.0f},
        },
        .items = {
            {134.0f, 0.0f, ITEM_COIN},
            {0.0f, 134.0f, ITEM_COIN},
            {-82.0f, 0.0f, ITEM_COIN},
            {82.0f, 0.0f, ITEM_COIN},
        },
    },

    /* Level 2: Halle der Klingen — 3 Ringe, 2 Stachelfallen */
    {
        .name_de = "Halle der Klingen",
        .name_en = "Hall of Blades",
        .time_limit_s = 45,
        .start_x = 0.0f, .start_y = -138.0f,
        .goal_x = 0.0f, .goal_y = 0.0f,
        .arc_n = 3, .wall_n = 2, .pillar_n = 0, .item_n = 5, .trap_n = 2,
        .arcs = {
            {118.0f, 24.0f, 312.0f},  /* Tor rechts bei 0 deg (48 deg) */
            {78.0f, 206.0f, 308.0f},  /* Tor links bei 180 deg (52 deg) */
            {40.0f, 122.0f, 296.0f},  /* Tor unten bei 90 deg (64 deg) */
        },
        .walls = {
            {118.0f, 158.0f, 180.0f},
            {78.0f, 118.0f, 90.0f},
        },
        .items = {
            {100.0f, -96.0f, ITEM_COIN},
            {-108.0f, -84.0f, ITEM_COIN},
            {0.0f, -98.0f, ITEM_COIN},
            {59.0f, 0.0f, ITEM_COIN},
            {-59.0f, 0.0f, ITEM_COIN},
        },
        .traps = {
            /* Sackgasse oben links neben der Muenze */
            {-134.0f, -38.0f, 8.0f, TRAP_SPIKE},
            /* Sackgasse unten links */
            {-126.0f, 64.0f, 8.0f, TRAP_SPIKE},
        },
    },

    /* Level 3: Schatzkammer — Bonus-Nische mit Heiltrank */
    {
        .name_de = "Schatzkammer",
        .name_en = "Vault Labyrinth",
        .time_limit_s = 50,
        .start_x = -138.0f, .start_y = 0.0f,
        .goal_x = 0.0f, .goal_y = 0.0f,
        .arc_n = 3, .wall_n = 3, .pillar_n = 0, .item_n = 7, .trap_n = 3,
        .arcs = {
            {118.0f, 112.0f, 316.0f}, /* Tor unten bei 90 deg (44 deg) */
            {78.0f, 296.0f, 308.0f},  /* Tor oben bei 270 deg (52 deg) */
            {40.0f, 32.0f, 296.0f},   /* Tor rechts bei 0 deg (64 deg) */
        },
        .walls = {
            {118.0f, 158.0f, 270.0f},
            {78.0f, 118.0f, 180.0f},
            {40.0f, 78.0f, 90.0f},
        },
        .items = {
            {-98.0f, -98.0f, ITEM_COIN},
            {98.0f, 98.0f, ITEM_COIN},
            {98.0f, -98.0f, ITEM_COIN},
            {0.0f, -98.0f, ITEM_COIN},
            {0.0f, 98.0f, ITEM_COIN},
            {-59.0f, 0.0f, ITEM_COIN},
            {138.0f, -14.0f, ITEM_POTION},
        },
        .traps = {
            {-34.0f, -134.0f, 6.5f, TRAP_SPIKE},
            {-130.0f, -48.0f, 6.5f, TRAP_SPIKE},
            {-92.0f, -32.0f, 6.0f, TRAP_SPIKE},
        },
    },

    /* Level 4: Abgrund-Spirale — Steinsaeulen & Abgruende */
    {
        .name_de = "Abgrund-Spirale",
        .name_en = "Abyss Spiral",
        .time_limit_s = 55,
        .start_x = 0.0f, .start_y = 138.0f,
        .goal_x = 0.0f, .goal_y = 0.0f,
        .arc_n = 3, .wall_n = 2, .pillar_n = 2, .item_n = 7, .trap_n = 4,
        .arcs = {
            {118.0f, 294.0f, 312.0f}, /* Tor oben bei 270 deg */
            {78.0f, 116.0f, 308.0f},  /* Tor unten bei 90 deg */
            {40.0f, 212.0f, 296.0f},  /* Tor links bei 180 deg */
        },
        .walls = {
            {118.0f, 158.0f, 0.0f},
            {78.0f, 118.0f, 225.0f},
        },
        .pillars = {
            {-147.0f, -18.0f, 5.5f}, /* am Aussenrand -> breiter Durchgang innen */
            {106.0f, -14.0f, 5.0f},  /* an der Wand -> breiter Durchgang */
        },
        .items = {
            {-136.0f, 22.0f, ITEM_COIN},
            {136.0f, -34.0f, ITEM_COIN},
            {70.0f, -68.0f, ITEM_COIN},
            {-70.0f, 68.0f, ITEM_COIN},
            {59.0f, 0.0f, ITEM_COIN},
            {0.0f, -59.0f, ITEM_COIN},
            {-124.0f, -68.0f, ITEM_POTION},
        },
        .traps = {
            {129.0f, 49.0f, 6.5f, TRAP_ABYSS},
            {-100.0f, -95.0f, 6.5f, TRAP_ABYSS},
            {99.0f, 96.0f, 6.5f, TRAP_ABYSS},
            {42.0f, -42.0f, 6.0f, TRAP_ABYSS},
        },
    },

    /* Level 5: Krypta des Waechters — 4 Ringe + Saeulen */
    {
        .name_de = "Krypta des Waechters",
        .name_en = "Warden's Crypt",
        .time_limit_s = 65,
        .start_x = 141.0f, .start_y = 0.0f,
        .goal_x = 0.0f, .goal_y = 0.0f,
        .arc_n = 4, .wall_n = 3, .pillar_n = 2, .item_n = 7, .trap_n = 5,
        .arcs = {
            {124.0f, 200.0f, 320.0f}, /* Tor links bei 180 deg (40 deg) */
            {90.0f, 22.0f, 316.0f},   /* Tor rechts bei 0 deg (44 deg) */
            {58.0f, 296.0f, 308.0f},  /* Tor oben bei 270 deg (52 deg) */
            {30.0f, 126.0f, 288.0f},  /* Tor unten bei 90 deg (72 deg) */
        },
        .walls = {
            {124.0f, 158.0f, 90.0f},
            {90.0f, 124.0f, 270.0f},
            {58.0f, 90.0f, 180.0f},
        },
        .pillars = {
            {0.0f, -150.0f, 5.0f},
            {-82.0f, 24.0f, 4.5f},
        },
        .items = {
            {100.0f, 100.0f, ITEM_COIN},
            {-100.0f, 100.0f, ITEM_COIN},
            {76.0f, -76.0f, ITEM_COIN},
            {-76.0f, -76.0f, ITEM_COIN},
            {0.0f, 74.0f, ITEM_COIN},
            {44.0f, 0.0f, ITEM_COIN},
            {-140.0f, -44.0f, ITEM_POTION},
        },
        .traps = {
            {36.0f, 136.0f, 6.0f, TRAP_SPIKE},
            {62.0f, 126.0f, 6.0f, TRAP_ABYSS},
            {-30.0f, -103.0f, 5.5f, TRAP_SPIKE},
            {-54.0f, -92.0f, 5.5f, TRAP_ABYSS},
            {-66.0f, 34.0f, 5.5f, TRAP_SPIKE},
        },
    },

    /* Level 6: Thronsaal des Lichts — Finale mit 8 Muenzen & 2 Traenken */
    {
        .name_de = "Thronsaal des Lichts",
        .name_en = "Sanctum of Light",
        .time_limit_s = 75,
        .start_x = 0.0f, .start_y = -141.0f,
        .goal_x = 0.0f, .goal_y = 0.0f,
        .arc_n = 4, .wall_n = 3, .pillar_n = 3, .item_n = 10, .trap_n = 6,
        .arcs = {
            {124.0f, 110.0f, 320.0f}, /* Tor unten bei 90 deg (40 deg) */
            {90.0f, 292.0f, 316.0f},  /* Tor oben bei 270 deg (44 deg) */
            {58.0f, 116.0f, 308.0f},  /* Tor unten bei 90 deg (52 deg) */
            {30.0f, 36.0f, 288.0f},   /* Tor rechts bei 0 deg (72 deg) */
        },
        .walls = {
            {124.0f, 158.0f, 180.0f},
            {90.0f, 124.0f, 0.0f},
            {58.0f, 90.0f, 210.0f},
        },
        .pillars = {
            {150.0f, 0.0f, 5.0f},
            {-114.0f, 16.0f, 4.5f},
            {0.0f, -82.0f, 4.5f},
        },
        .items = {
            {100.0f, -100.0f, ITEM_COIN},
            {100.0f, 100.0f, ITEM_COIN},
            {-100.0f, 100.0f, ITEM_COIN},
            {-100.0f, -100.0f, ITEM_COIN},
            {76.0f, -76.0f, ITEM_COIN},
            {76.0f, 76.0f, ITEM_COIN},
            {-44.0f, 20.0f, ITEM_COIN},
            {-44.0f, -20.0f, ITEM_COIN},
            {-140.0f, 40.0f, ITEM_POTION},
            {74.0f, 0.0f, ITEM_POTION},
        },
        .traps = {
            {-137.0f, -34.0f, 6.0f, TRAP_ABYSS},
            {-98.0f, -101.0f, 6.0f, TRAP_SPIKE},
            {104.0f, 26.0f, 5.5f, TRAP_ABYSS},
            {96.0f, 48.0f, 5.5f, TRAP_SPIKE},
            {-68.0f, 28.0f, 5.5f, TRAP_ABYSS},
            {-52.0f, 52.0f, 5.5f, TRAP_SPIKE},
        },
    },
};

/* ============================================================================
 * APP-ZUSTAND
 * ========================================================================== */

static int s_active = 0;
static int s_imu_ok = 0;
static MazeState s_state = MAZE_ST_PLAY;
static int s_lvl = 0;
static int s_hearts = MAZE_MAX_HEARTS;
static uint32_t s_run_gold = 0;
static uint32_t s_lvl_start_gold = 0;
static uint32_t s_run_score = 0;
static uint32_t s_lvl_start_score = 0;
static uint32_t s_best_score = 0;
static uint32_t s_best_ms = 0;
static uint32_t s_best_gold = 0;
static uint32_t s_total_gold = 0;
static uint32_t s_best_lvl = 0;
static uint32_t s_clears = 0;
static int s_new_record = 0;

static uint8_t s_item_taken[MAZE_MAX_ITEMS];

/* Kugel-Physik */
static float s_bx = 0.0f, s_by = 0.0f;
static float s_vx = 0.0f, s_vy = 0.0f;
static float s_fx = 0.0f, s_fy = 0.0f; /* Tiefpass-IMU */
static float s_zero_x = 0.0f, s_zero_y = 0.0f; /* Nullpunkt-Kalibrierung */
static float s_grace_s = 0.0f;
static float s_flash_s = 0.0f;
static int s_flash_kind = 0; /* 1=Gold, 2=Heilung, 3=Schaden */
static float s_pulse_t = 0.0f;

/* Render-Cache gegen unnoetige Dirty-Rects */
static int s_last_ball_px = -9999;
static int s_last_ball_py = -9999;
static int s_last_ball_mode = -1;
static int s_last_ball_hide = -1;
static uint32_t s_last_hud_sec = UINT32_MAX;
static int s_portal_div = 0;
static int s_last_portal_opa = -1;

/* Zeiten */
static uint32_t s_run_elapsed_ms = 0;
static uint32_t s_lvl_rem_ms = 0;
static uint32_t s_last_tick_ms = 0;
static uint32_t s_last_bump_ms = 0;
static uint32_t s_last_act_ms = 0;

/* Prozedurale Arena (PSRAM RGB565) */
static uint16_t *s_arena_buf = NULL;
static lv_image_dsc_t s_arena_dsc;

/* UI-Objekte */
static lv_obj_t *s_layer;
static lv_obj_t *s_arena_img;
static lv_obj_t *s_hud_chip;
static lv_obj_t *s_hud_lvl_lab;
static lv_obj_t *s_heart_obj[MAZE_MAX_HEARTS];
static lv_obj_t *s_hud_gold_lab;
static lv_obj_t *s_hud_time_lab;

static lv_obj_t *s_portal_outer;
static lv_obj_t *s_portal_inner;
static lv_obj_t *s_trap_obj[MAZE_MAX_TRAPS];
static lv_obj_t *s_item_obj[MAZE_MAX_ITEMS];
static lv_obj_t *s_ball_wrap;
static lv_obj_t *s_ball_shadow;
static lv_obj_t *s_ball_glow;
static lv_obj_t *s_ball;
static lv_obj_t *s_ball_spec;

static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

/* Touch-Buttons auf Root-Screen (nur LV_EVENT_PRESSED) */
static lv_obj_t *s_zero_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_overlay_btn;

static lv_timer_t *s_maze_tm;

/* ============================================================================
 * HILFSFUNKTIONEN & NVS
 * ========================================================================== */

static uint32_t now_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((uint16_t)(r & 0xF8) << 8) |
                      ((uint16_t)(g & 0xFC) << 3) |
                      ((uint16_t)(b >> 3)));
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

static int angle_in_arc(float deg, float a0_deg, float sweep_deg) {
    float rel = norm_deg(deg - a0_deg);
    return rel <= sweep_deg;
}

static void format_time_ms(uint32_t ms, char *buf, size_t len) {
    uint32_t sec = ms / 1000u;
    uint32_t m = sec / 60u;
    uint32_t s = sec % 60u;
    snprintf(buf, len, "%lu:%02lu", (unsigned long)m, (unsigned long)s);
}

static void nvs_load_stats(void) {
    s_best_score = 0;
    s_best_ms = 0;
    s_best_gold = 0;
    s_total_gold = 0;
    s_best_lvl = 0;
    s_clears = 0;
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint32_t v = 0;
    if (nvs_get_u32(h, "best_score", &v) == ESP_OK) {
        s_best_score = v;
    }
    if (nvs_get_u32(h, "best_ms", &v) == ESP_OK) {
        s_best_ms = v;
    }
    if (nvs_get_u32(h, "best_gold", &v) == ESP_OK) {
        s_best_gold = v;
    }
    if (nvs_get_u32(h, "tot_gold", &v) == ESP_OK) {
        s_total_gold = v;
    }
    if (nvs_get_u32(h, "best_lvl", &v) == ESP_OK) {
        s_best_lvl = v;
    }
    if (nvs_get_u32(h, "clears", &v) == ESP_OK) {
        s_clears = v;
    }
    nvs_close(h);
}

static void nvs_save_stats(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_set_u32(h, "best_score", s_best_score);
    (void)nvs_set_u32(h, "best_ms", s_best_ms);
    (void)nvs_set_u32(h, "best_gold", s_best_gold);
    (void)nvs_set_u32(h, "tot_gold", s_total_gold);
    (void)nvs_set_u32(h, "best_lvl", s_best_lvl);
    (void)nvs_set_u32(h, "clears", s_clears);
    (void)nvs_commit(h);
    nvs_close(h);
}

/* ============================================================================
 * PROZEDURALER STEIN- & RUNEN-RENDERER (PSRAM RGB565)
 * ========================================================================== */

static float dist_to_segment(float px, float py, float ax, float ay, float bx, float by,
                             float *out_cx, float *out_cy) {
    float abx = bx - ax;
    float aby = by - ay;
    float len2 = abx * abx + aby * aby;
    float t = 0.0f;
    if (len2 > 1e-6f) {
        t = ((px - ax) * abx + (py - ay) * aby) / len2;
        t = clampf(t, 0.0f, 1.0f);
    }
    float cx = ax + abx * t;
    float cy = ay + aby * t;
    if (out_cx) {
        *out_cx = cx;
    }
    if (out_cy) {
        *out_cy = cy;
    }
    float dx = px - cx;
    float dy = py - cy;
    return sqrtf(dx * dx + dy * dy);
}

/* Vorberechnete Level-Geometrie fuer schnellen Pixel-Renderer */
typedef struct {
    float r;
    float a0_deg;
    float sweep_deg;
    float x0, y0;
    float x1, y1;
} PrecompArc;

typedef struct {
    float ax, ay, bx, by;
    float abx, aby, inv_len2;
} PrecompWall;

typedef struct {
    uint8_t arc_n;
    uint8_t wall_n;
    uint8_t pillar_n;
    PrecompArc arcs[MAZE_MAX_ARCS];
    PrecompWall walls[MAZE_MAX_WALLS];
    MazePillar pillars[MAZE_MAX_PILLARS];
} PrecompGeom;

static void build_precomp_geom(const MazeLevel *lv, PrecompGeom *g) {
    g->arc_n = lv->arc_n;
    for (int i = 0; i < lv->arc_n; i++) {
        const MazeArc *a = &lv->arcs[i];
        float r0 = a->a0_deg * DEG_TO_RAD;
        float r1 = (a->a0_deg + a->sweep_deg) * DEG_TO_RAD;
        g->arcs[i].r = a->r;
        g->arcs[i].a0_deg = a->a0_deg;
        g->arcs[i].sweep_deg = a->sweep_deg;
        g->arcs[i].x0 = a->r * cosf(r0);
        g->arcs[i].y0 = a->r * sinf(r0);
        g->arcs[i].x1 = a->r * cosf(r1);
        g->arcs[i].y1 = a->r * sinf(r1);
    }
    g->wall_n = lv->wall_n;
    for (int i = 0; i < lv->wall_n; i++) {
        const MazeWall *w = &lv->walls[i];
        float rad = w->deg * DEG_TO_RAD;
        float cs = cosf(rad);
        float sn = sinf(rad);
        float ax = w->r0 * cs, ay = w->r0 * sn;
        float bx = w->r1 * cs, by = w->r1 * sn;
        float abx = bx - ax, aby = by - ay;
        float len2 = abx * abx + aby * aby;
        g->walls[i].ax = ax;
        g->walls[i].ay = ay;
        g->walls[i].bx = bx;
        g->walls[i].by = by;
        g->walls[i].abx = abx;
        g->walls[i].aby = aby;
        g->walls[i].inv_len2 = (len2 > 1e-6f) ? (1.0f / len2) : 0.0f;
    }
    g->pillar_n = lv->pillar_n;
    for (int i = 0; i < lv->pillar_n; i++) {
        g->pillars[i] = lv->pillars[i];
    }
}

/* Liefert Abstand zum naechsten Wandpunkt (<= WALL_HALF = Stein)
 * und optional ob es eine Torpfosten-Endkappe ist. */
static float sample_wall_dist_fast(const PrecompGeom *g, float px, float py,
                                   float r, float ang, int *is_cap) {
    float best = 1e9f;
    int cap_hit = 0;

    for (int i = 0; i < g->arc_n; i++) {
        const PrecompArc *a = &g->arcs[i];
        float d;
        int cap = 0;
        if (angle_in_arc(ang, a->a0_deg, a->sweep_deg)) {
            d = fabsf(r - a->r);
        } else {
            float dx0 = px - a->x0, dy0 = py - a->y0;
            float dx1 = px - a->x1, dy1 = py - a->y1;
            float d0 = dx0 * dx0 + dy0 * dy0;
            float d1 = dx1 * dx1 + dy1 * dy1;
            d = sqrtf((d0 < d1) ? d0 : d1);
            cap = 1;
        }
        if (d < best) {
            best = d;
            cap_hit = cap;
        }
    }

    for (int i = 0; i < g->wall_n; i++) {
        const PrecompWall *w = &g->walls[i];
        float t = ((px - w->ax) * w->abx + (py - w->ay) * w->aby) * w->inv_len2;
        if (t < 0.0f) {
            t = 0.0f;
        } else if (t > 1.0f) {
            t = 1.0f;
        }
        float dx = px - (w->ax + w->abx * t);
        float dy = py - (w->ay + w->aby * t);
        float d = sqrtf(dx * dx + dy * dy);
        if (d < best) {
            best = d;
            cap_hit = 0;
        }
    }

    for (int i = 0; i < g->pillar_n; i++) {
        const MazePillar *p = &g->pillars[i];
        float dx = px - p->x;
        float dy = py - p->y;
        float d = sqrtf(dx * dx + dy * dy) - (p->r - WALL_HALF);
        if (d < best) {
            best = d;
            cap_hit = 0;
        }
    }

    if (is_cap) {
        *is_cap = cap_hit;
    }
    return best;
}

static uint16_t stone_shade(int x, int y, float px, float py, float d_wall, int is_cap) {
    uint32_t h = (uint32_t)(x * 374761393u + y * 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    int grain = (int)((h >> 24) & 0x0F) - 8;

    /* 3D-Bevel-Licht von oben links */
    float norm_d = clampf(d_wall / WALL_HALF, 0.0f, 1.0f);
    int base_r = 86, base_g = 80, base_b = 98;
    if (is_cap && d_wall < WALL_HALF * 0.52f) {
        /* Antike Gold-Niete an jedem Torpfosten */
        base_r = 212;
        base_g = 176;
        base_b = 96;
    } else if (norm_d > 0.72f) {
        /* Dunkle Stein-Fuge am Rand */
        base_r = 40;
        base_g = 36;
        base_b = 50;
    } else {
        /* Leichte Richtungsbeleuchtung */
        int bevel = (int)((-px - py) * 0.06f);
        bevel = (bevel < -12) ? -12 : ((bevel > 14) ? 14 : bevel);
        base_r += bevel + (int)((1.0f - norm_d) * 26.0f);
        base_g += bevel + (int)((1.0f - norm_d) * 22.0f);
        base_b += bevel + (int)((1.0f - norm_d) * 24.0f);
    }

    int r = base_r + grain / 2;
    int g = base_g + grain / 2;
    int b = base_b + grain / 2;
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return rgb565((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static void render_level_bg(const MazeLevel *lv) {
    if (!s_arena_buf || !lv) {
        return;
    }

    const uint16_t col_black = rgb565(12, 10, 16);
    const uint16_t col_rim = rgb565(132, 108, 66);
    PrecompGeom geom;
    build_precomp_geom(lv, &geom);

    for (int y = 0; y < MAZE_IMG_SIZE; y++) {
        float py = (float)y - MAZE_HALF + 0.5f;
        uint16_t *row = s_arena_buf + (size_t)y * MAZE_IMG_SIZE;
        for (int x = 0; x < MAZE_IMG_SIZE; x++) {
            float px = (float)x - MAZE_HALF + 0.5f;
            float r = sqrtf(px * px + py * py);

            if (r > OUTER_WALL_R + 2.0f) {
                row[x] = col_black;
                continue;
            }

            /* Aeusserer Steinring (ARENA_R .. OUTER_WALL_R) */
            if (r >= ARENA_R) {
                float d_ring = fabsf(r - (ARENA_R + OUTER_WALL_R) * 0.5f);
                if (fabsf(r - ARENA_R) < 1.2f) {
                    row[x] = col_rim;
                } else {
                    row[x] = stone_shade(x, y, px, py, d_ring * 0.85f, 0);
                }
                continue;
            }

            float ang = norm_deg(atan2f(py, px) * RAD_TO_DEG);
            int is_cap = 0;
            float d_wall = sample_wall_dist_fast(&geom, px, py, r, ang, &is_cap);
            if (d_wall <= WALL_HALF) {
                row[x] = stone_shade(x, y, px, py, d_wall, is_cap);
                continue;
            }

            /* Dunkler Katakomben-Boden mit Vignette & Stein-Grain */
            uint32_t h = (uint32_t)(x * 374761393u + y * 668265263u);
            h = (h ^ (h >> 13)) * 1274126177u;
            int grain = (int)((h >> 25) & 0x07) - 3;

            float vig = 1.0f - (r / ARENA_R) * 0.36f;
            int fr = (int)(30.0f * vig) + grain;
            int fg = (int)(26.0f * vig) + grain;
            int fb = (int)(40.0f * vig) + grain;

            /* Dezente Runen-Ringe & 8 Kompass-Markierungen */
            if (fabsf(r - 138.0f) < 0.8f || fabsf(r - 102.0f) < 0.7f ||
                fabsf(r - 66.0f) < 0.7f || fabsf(r - 30.0f) < 0.8f) {
                fr += 14;
                fg += 10;
                fb += 4;
            }
            if (r > 130.0f && r < 146.0f) {
                float mod = fmodf(ang + 22.5f, 45.0f) - 22.5f;
                if (fabsf(mod) < 1.1f) {
                    fr += 18;
                    fg += 13;
                    fb += 4;
                }
            }

            /* Weicher Schlagschatten (+3, +4) nur in Wandnaehe berechnen */
            if (d_wall < WALL_HALF + 8.5f) {
                float sx = px - 3.0f, sy = py - 4.0f;
                float sr = sqrtf(sx * sx + sy * sy);
                float sang = norm_deg(atan2f(sy, sx) * RAD_TO_DEG);
                float d_sh = sample_wall_dist_fast(&geom, sx, sy, sr, sang, NULL);
                if (d_sh <= WALL_HALF + 2.5f) {
                    fr = (fr * 5) / 10;
                    fg = (fg * 5) / 10;
                    fb = (fb * 5) / 10;
                }
            }

            if (fr < 8) fr = 8;
            if (fr > 255) fr = 255;
            if (fg < 7) fg = 7;
            if (fg > 255) fg = 255;
            if (fb < 12) fb = 12;
            if (fb > 255) fb = 255;
            row[x] = rgb565((uint8_t)fr, (uint8_t)fg, (uint8_t)fb);
        }
    }

    memset(&s_arena_dsc, 0, sizeof(s_arena_dsc));
    s_arena_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_arena_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_arena_dsc.header.w = MAZE_IMG_SIZE;
    s_arena_dsc.header.h = MAZE_IMG_SIZE;
    s_arena_dsc.header.stride = MAZE_IMG_SIZE * 2u;
    s_arena_dsc.data_size = MAZE_IMG_SIZE * MAZE_IMG_SIZE * 2u;
    s_arena_dsc.data = (const uint8_t *)s_arena_buf;

    lv_image_set_src(s_arena_img, &s_arena_dsc);
    lv_obj_invalidate(s_arena_img);
}

/* ============================================================================
 * UI-DARSTELLUNG & LEVEL-STEUERUNG
 * ========================================================================== */

static void place_arena_obj(lv_obj_t *o, float ax, float ay) {
    if (!o) {
        return;
    }
    int px = (int)lroundf(ax);
    int py = (int)lroundf(ay + 9.0f); /* Arena-Zentrum bei y=242 vs Screen-Mitte y=233 */
    lv_obj_align(o, LV_ALIGN_CENTER, px, py);
}

static void render_hud(void) {
    char buf[32];
    snprintf(buf, sizeof(buf), "L%d/%d", s_lvl + 1, MAZE_LEVEL_COUNT);
    lv_label_set_text(s_hud_lvl_lab, buf);

    for (int i = 0; i < MAZE_MAX_HEARTS; i++) {
        if (i < s_hearts) {
            lv_obj_set_style_bg_color(s_heart_obj[i], lv_color_make(235, 62, 74), 0);
            lv_obj_set_style_border_color(s_heart_obj[i], lv_color_make(255, 168, 174), 0);
        } else {
            lv_obj_set_style_bg_color(s_heart_obj[i], lv_color_make(46, 30, 34), 0);
            lv_obj_set_style_border_color(s_heart_obj[i], lv_color_make(96, 70, 74), 0);
        }
    }

    snprintf(buf, sizeof(buf), "%luP", (unsigned long)s_run_score);
    lv_label_set_text(s_hud_gold_lab, buf);

    uint32_t rem_sec = (s_lvl_rem_ms + 999u) / 1000u;
    format_time_ms(rem_sec * 1000u, buf, sizeof(buf));
    lv_label_set_text(s_hud_time_lab, buf);
    lv_obj_set_style_text_color(s_hud_time_lab,
                                (rem_sec <= 10u) ? lv_color_make(255, 92, 84)
                                                 : lv_color_make(216, 208, 192),
                                0);
    s_last_hud_sec = rem_sec;

    app_set_btn_text(s_zero_btn, app_tr("Null", "Zero"));
    app_style_btn(s_zero_btn, 0);
    app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    app_style_btn(s_reset_btn, 0);
}

static void update_ball_visual(void) {
    int mode = (s_flash_s > 0.0f) ? s_flash_kind : 0;
    if (mode != s_last_ball_mode) {
        s_last_ball_mode = mode;
        if (mode == 1) {
            lv_obj_set_style_bg_color(s_ball_glow, lv_color_make(255, 214, 72), 0);
            lv_obj_set_style_bg_color(s_ball, lv_color_make(255, 238, 138), 0);
        } else if (mode == 2) {
            lv_obj_set_style_bg_color(s_ball_glow, lv_color_make(76, 235, 136), 0);
            lv_obj_set_style_bg_color(s_ball, lv_color_make(160, 255, 198), 0);
        } else if (mode == 3) {
            lv_obj_set_style_bg_color(s_ball_glow, lv_color_make(255, 76, 76), 0);
            lv_obj_set_style_bg_color(s_ball, lv_color_make(255, 150, 150), 0);
        } else {
            lv_obj_set_style_bg_color(s_ball_glow, lv_color_make(72, 196, 255), 0);
            lv_obj_set_style_bg_color(s_ball, lv_color_make(148, 232, 255), 0);
        }
    }

    int blink_hide = (s_grace_s > 0.0f && ((int)(s_grace_s * 14.0f) & 1));
    if (blink_hide != s_last_ball_hide) {
        s_last_ball_hide = blink_hide;
        app_set_hidden(s_ball, blink_hide);
        app_set_hidden(s_ball_glow, blink_hide);
        app_set_hidden(s_ball_spec, blink_hide);
    }

    int px = (int)lroundf(s_bx);
    int py = (int)lroundf(s_by + 9.0f);
    if (px != s_last_ball_px || py != s_last_ball_py) {
        s_last_ball_px = px;
        s_last_ball_py = py;
        lv_obj_align(s_ball_wrap, LV_ALIGN_CENTER, px, py);
    }
}

static void render_level_entities(const MazeLevel *lv) {
    /* Portal */
    place_arena_obj(s_portal_outer, lv->goal_x, lv->goal_y);
    place_arena_obj(s_portal_inner, lv->goal_x, lv->goal_y);
    app_set_hidden(s_portal_outer, 0);
    app_set_hidden(s_portal_inner, 0);

    /* Fallen */
    for (int i = 0; i < MAZE_MAX_TRAPS; i++) {
        if (i < lv->trap_n) {
            const MazeTrap *t = &lv->traps[i];
            int sz = (int)lroundf(t->r * 2.0f);
            lv_obj_set_size(s_trap_obj[i], sz, sz);
            if (t->kind == TRAP_ABYSS) {
                lv_obj_set_style_bg_color(s_trap_obj[i], lv_color_make(6, 4, 10), 0);
                lv_obj_set_style_border_color(s_trap_obj[i], lv_color_make(128, 72, 180), 0);
                lv_obj_set_style_border_width(s_trap_obj[i], 2, 0);
            } else {
                lv_obj_set_style_bg_color(s_trap_obj[i], lv_color_make(62, 18, 22), 0);
                lv_obj_set_style_border_color(s_trap_obj[i], lv_color_make(226, 86, 72), 0);
                lv_obj_set_style_border_width(s_trap_obj[i], 2, 0);
            }
            place_arena_obj(s_trap_obj[i], t->x, t->y);
            app_set_hidden(s_trap_obj[i], 0);
        } else {
            app_set_hidden(s_trap_obj[i], 1);
        }
    }

    /* Goldmuenzen & Heiltraenke */
    for (int i = 0; i < MAZE_MAX_ITEMS; i++) {
        if (i < lv->item_n && !s_item_taken[i]) {
            const MazeItem *it = &lv->items[i];
            if (it->type == ITEM_POTION) {
                lv_obj_set_size(s_item_obj[i], 15, 15);
                lv_obj_set_style_bg_color(s_item_obj[i], lv_color_make(228, 56, 82), 0);
                lv_obj_set_style_border_color(s_item_obj[i], lv_color_make(255, 210, 214), 0);
            } else {
                lv_obj_set_size(s_item_obj[i], 13, 13);
                lv_obj_set_style_bg_color(s_item_obj[i], lv_color_make(246, 198, 56), 0);
                lv_obj_set_style_border_color(s_item_obj[i], lv_color_make(255, 240, 168), 0);
            }
            place_arena_obj(s_item_obj[i], it->x, it->y);
            app_set_hidden(s_item_obj[i], 0);
        } else {
            app_set_hidden(s_item_obj[i], 1);
        }
    }
}

static void show_overlay(int show, const char *title, const char *body, const char *btn_txt, int accent) {
    app_set_hidden(s_overlay_box, !show);
    app_set_hidden(s_overlay_btn, !show);
    app_set_hidden(s_zero_btn, show);
    app_set_hidden(s_reset_btn, show);
    if (show) {
        lv_label_set_text(s_overlay_title, title);
        lv_label_set_text(s_overlay_body, body);
        app_set_btn_text(s_overlay_btn, btn_txt);
        app_style_btn(s_overlay_btn, accent);
    }
}

static void load_level(int idx, int keep_gold) {
    if (idx < 0) idx = 0;
    if (idx >= MAZE_LEVEL_COUNT) idx = MAZE_LEVEL_COUNT - 1;
    s_lvl = idx;
    const MazeLevel *lv = &k_levels[s_lvl];

    memset(s_item_taken, 0, sizeof(s_item_taken));
    if (keep_gold) {
        s_lvl_start_gold = s_run_gold;
        s_lvl_start_score = s_run_score;
    } else {
        s_run_gold = s_lvl_start_gold;
        s_run_score = s_lvl_start_score;
    }

    s_lvl_rem_ms = (uint32_t)lv->time_limit_s * 1000u;
    s_bx = lv->start_x;
    s_by = lv->start_y;
    s_vx = 0.0f;
    s_vy = 0.0f;
    s_grace_s = 0.45f;
    s_flash_s = 0.0f;
    s_last_ball_px = -9999;
    s_last_ball_py = -9999;
    s_last_ball_mode = -1;
    s_last_ball_hide = -1;
    s_state = MAZE_ST_PLAY;

    render_level_bg(lv);
    render_level_entities(lv);
    update_ball_visual();
    show_overlay(0, "", "", "", 0);
    render_hud();
}

static void start_new_run(void) {
    s_hearts = MAZE_MAX_HEARTS;
    s_run_gold = 0;
    s_lvl_start_gold = 0;
    s_run_score = 0;
    s_lvl_start_score = 0;
    s_run_elapsed_ms = 0;
    s_new_record = 0;
    s_last_tick_ms = now_ms();
    load_level(0, 1);
}

/* ============================================================================
 * PHYSIK & KOLLISIONS-AUFLOESUNG
 * ========================================================================== */

static void apply_bounce(float nx, float ny, uint32_t now) {
    float vn = s_vx * nx + s_vy * ny;
    if (vn < 0.0f) {
        float impact = -vn;
        s_vx -= (1.0f + RESTITUTION) * vn * nx;
        s_vy -= (1.0f + RESTITUTION) * vn * ny;
        if (impact > BUMP_MIN_SPEED && (now - s_last_bump_ms) >= BUMP_COOLDOWN_MS) {
            s_last_bump_ms = now;
            app_audio_play(APP_SFX_WALL_BUMP);
        }
    }
}

static void resolve_circle_point(float cx, float cy, float min_d, uint32_t now) {
    float dx = s_bx - cx;
    float dy = s_by - cy;
    float d = sqrtf(dx * dx + dy * dy);
    if (d < min_d) {
        float nx = 0.0f, ny = -1.0f;
        if (d > 1e-4f) {
            nx = dx / d;
            ny = dy / d;
        }
        s_bx = cx + nx * min_d;
        s_by = cy + ny * min_d;
        apply_bounce(nx, ny, now);
    }
}

static void resolve_walls(const MazeLevel *lv, uint32_t now) {
    /* Aeusserer Arena-Rand */
    float r = sqrtf(s_bx * s_bx + s_by * s_by);
    float max_r = ARENA_R - BALL_R;
    if (r > max_r && r > 1e-4f) {
        float nx = -s_bx / r;
        float ny = -s_by / r;
        s_bx = s_bx * (max_r / r);
        s_by = s_by * (max_r / r);
        apply_bounce(nx, ny, now);
    }

    const float min_wall_d = BALL_R + WALL_HALF;

    /* Konzentrische Bogenwaende + Torpfosten-Endkappen */
    for (int i = 0; i < lv->arc_n; i++) {
        const MazeArc *a = &lv->arcs[i];
        r = sqrtf(s_bx * s_bx + s_by * s_by);
        float ang = norm_deg(atan2f(s_by, s_bx) * RAD_TO_DEG);
        if (angle_in_arc(ang, a->a0_deg, a->sweep_deg)) {
            float diff = r - a->r;
            if (fabsf(diff) < min_wall_d && r > 1e-4f) {
                float sgn = (diff >= 0.0f) ? 1.0f : -1.0f;
                float nr = a->r + sgn * min_wall_d;
                float nx = sgn * (s_bx / r);
                float ny = sgn * (s_by / r);
                s_bx = (s_bx / r) * nr;
                s_by = (s_by / r) * nr;
                apply_bounce(nx, ny, now);
            }
        } else {
            float a0 = a->a0_deg * DEG_TO_RAD;
            float a1 = (a->a0_deg + a->sweep_deg) * DEG_TO_RAD;
            resolve_circle_point(a->r * cosf(a0), a->r * sinf(a0), min_wall_d, now);
            resolve_circle_point(a->r * cosf(a1), a->r * sinf(a1), min_wall_d, now);
        }
    }

    /* Radiale Waende */
    for (int i = 0; i < lv->wall_n; i++) {
        const MazeWall *w = &lv->walls[i];
        float rad = w->deg * DEG_TO_RAD;
        float cs = cosf(rad);
        float sn = sinf(rad);
        float cx = 0.0f, cy = 0.0f;
        float d = dist_to_segment(s_bx, s_by, w->r0 * cs, w->r0 * sn,
                                  w->r1 * cs, w->r1 * sn, &cx, &cy);
        if (d < min_wall_d) {
            resolve_circle_point(cx, cy, min_wall_d, now);
        }
    }

    /* Steinsaeulen */
    for (int i = 0; i < lv->pillar_n; i++) {
        const MazePillar *p = &lv->pillars[i];
        resolve_circle_point(p->x, p->y, BALL_R + p->r, now);
    }
}

static void check_triggers(const MazeLevel *lv) {
    /* Items */
    for (int i = 0; i < lv->item_n; i++) {
        if (s_item_taken[i]) {
            continue;
        }
        const MazeItem *it = &lv->items[i];
        float dx = s_bx - it->x;
        float dy = s_by - it->y;
        if (dx * dx + dy * dy <= ITEM_PICK_R * ITEM_PICK_R) {
            s_item_taken[i] = 1;
            app_set_hidden(s_item_obj[i], 1);
            if (it->type == ITEM_POTION) {
                if (s_hearts < MAZE_MAX_HEARTS) {
                    s_hearts++;
                } else {
                    s_run_gold += 5;
                    s_run_score += 50u;
                }
                s_flash_kind = 2;
                s_flash_s = 0.25f;
                app_audio_play(APP_SFX_POTION);
            } else {
                s_run_gold++;
                s_run_score += 25u;
                s_flash_kind = 1;
                s_flash_s = 0.20f;
                app_audio_play(APP_SFX_COINS);
            }
            render_hud();
        }
    }

    /* Fallen */
    if (s_grace_s <= 0.0f) {
        for (int i = 0; i < lv->trap_n; i++) {
            const MazeTrap *t = &lv->traps[i];
            float hit_r = t->r + (BALL_R - 4.0f); /* leicht verzeihend */
            float dx = s_bx - t->x;
            float dy = s_by - t->y;
            if (dx * dx + dy * dy <= hit_r * hit_r) {
                s_hearts--;
                s_flash_kind = 3;
                s_flash_s = 0.35f;
                app_audio_play(APP_SFX_TRAP);
                if (s_hearts <= 0) {
                    s_hearts = 0;
                    s_state = MAZE_ST_GAMEOVER;
                    if ((uint32_t)(s_lvl + 1) > s_best_lvl) {
                        s_best_lvl = (uint32_t)(s_lvl + 1);
                    }
                    if (s_run_gold > s_best_gold) {
                        s_best_gold = s_run_gold;
                    }
                    if (s_run_score > s_best_score) {
                        s_best_score = s_run_score;
                    }
                    if (s_best_lvl > 0 || s_run_gold > 0 || s_best_score > 0) {
                        nvs_save_stats();
                    }
                    render_hud();
                    app_audio_play(APP_SFX_GAME_OVER);
                    char body[144];
                    snprintf(body, sizeof(body),
                             app_tr("Level %d/%d  |  Score: %lu P\nGold: %lu  |  Best: %lu P",
                                    "Level %d/%d  |  Score: %lu pts\nGold: %lu  |  Best: %lu pts"),
                             s_lvl + 1, MAZE_LEVEL_COUNT, (unsigned long)s_run_score,
                             (unsigned long)s_run_gold, (unsigned long)s_best_score);
                    show_overlay(1, app_tr("GEFALLEN!", "FALLEN!"), body,
                                 app_tr("NEUER RUN", "NEW RUN"), 2);
                } else {
                    /* Kugel zum Level-Start zuruecksetzen */
                    s_bx = lv->start_x;
                    s_by = lv->start_y;
                    s_vx = 0.0f;
                    s_vy = 0.0f;
                    s_grace_s = 0.75f;
                    render_hud();
                }
                return;
            }
        }
    }

    /* Ziel-Portal */
    {
        float dx = s_bx - lv->goal_x;
        float dy = s_by - lv->goal_y;
        if (dx * dx + dy * dy <= 16.0f * 16.0f) {
            app_audio_play(APP_SFX_PORTAL);
            char body[144];
            char tbuf[16];
            char bbuf[16];
            format_time_ms(s_run_elapsed_ms, tbuf, sizeof(tbuf));

            uint32_t rem_sec = (s_lvl_rem_ms + 999u) / 1000u;
            uint32_t lvl_bonus = (uint32_t)(s_lvl + 1) * 100u;
            uint32_t time_bonus = rem_sec * 10u;
            s_run_score += lvl_bonus + time_bonus;
            s_new_record = (s_run_score > s_best_score) ? 1 : 0;
            if (s_new_record) {
                s_best_score = s_run_score;
            }
            if (s_run_gold > s_best_gold) {
                s_best_gold = s_run_gold;
            }

            if (s_lvl + 1 < MAZE_LEVEL_COUNT) {
                s_state = MAZE_ST_CLEAR;
                if ((uint32_t)(s_lvl + 1) > s_best_lvl) {
                    s_best_lvl = (uint32_t)(s_lvl + 1);
                }
                nvs_save_stats();
                snprintf(body, sizeof(body),
                         app_tr("Level +%lu | Zeit +%lu (%lus)\nScore: %lu P (Best: %lu P)%s",
                                "Level +%lu | Time +%lu (%lus)\nScore: %lu pts (Best: %lu)%s"),
                         (unsigned long)lvl_bonus, (unsigned long)time_bonus,
                         (unsigned long)rem_sec,
                         (unsigned long)s_run_score, (unsigned long)s_best_score,
                         s_new_record ? app_tr("\nNEUER REKORD!", "\nNEW RECORD!") : "");
                show_overlay(1, app_tr("PORTAL ERREICHT!", "PORTAL REACHED!"), body,
                             app_tr("WEITER", "NEXT"), 1);
            } else {
                s_state = MAZE_ST_VICTORY;
                s_best_lvl = MAZE_LEVEL_COUNT;
                s_clears++;
                s_total_gold += s_run_gold;
                if (s_best_ms == 0 || s_run_elapsed_ms < s_best_ms) {
                    s_best_ms = s_run_elapsed_ms;
                }
                nvs_save_stats();
                format_time_ms(s_best_ms, bbuf, sizeof(bbuf));
                snprintf(body, sizeof(body),
                         app_tr("Level +%lu | Zeit +%lu (%lus)\nScore: %lu P (Best: %lu P)%s\nZeit: %s | Siege: %lu",
                                "Level +%lu | Time +%lu (%lus)\nScore: %lu pts (Best: %lu)%s\nTime: %s | Clears: %lu"),
                         (unsigned long)lvl_bonus, (unsigned long)time_bonus,
                         (unsigned long)rem_sec,
                         (unsigned long)s_run_score, (unsigned long)s_best_score,
                         s_new_record ? app_tr("\nNEUER REKORD!", "\nNEW RECORD!") : "",
                         tbuf, (unsigned long)s_clears);
                show_overlay(1, app_tr("SIEG!", "VICTORY!"), body,
                             app_tr("NEUER RUN", "NEW RUN"), 1);
            }
            render_hud();
        }
    }
}

/* ============================================================================
 * 50-HZ-TIMER & CALLBACKS
 * ========================================================================== */

static void on_maze_timer(lv_timer_t *tm) {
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
    s_pulse_t += dt;

    /* Portal nur sanft mit ~10 Hz pulsieren (Muenzen statisch fuer maximale FPS) */
    s_portal_div++;
    if (s_portal_div >= 5) {
        s_portal_div = 0;
        float p = 0.5f + 0.5f * sinf(s_pulse_t * 4.2f);
        int opa = (140 + (int)(p * 110.0f)) & ~7;
        if (opa != s_last_portal_opa) {
            s_last_portal_opa = opa;
            lv_obj_set_style_opa(s_portal_outer, (lv_opa_t)opa, 0);
        }
    }

    if (s_state != MAZE_ST_PLAY) {
        return;
    }

    const MazeLevel *lv = &k_levels[s_lvl];
    s_run_elapsed_ms += dt_ms;
    if (dt_ms >= s_lvl_rem_ms) {
        s_lvl_rem_ms = 0;
        s_state = MAZE_ST_GAMEOVER;
        if ((uint32_t)(s_lvl + 1) > s_best_lvl) {
            s_best_lvl = (uint32_t)(s_lvl + 1);
        }
        if (s_run_gold > s_best_gold) {
            s_best_gold = s_run_gold;
        }
        if (s_run_score > s_best_score) {
            s_best_score = s_run_score;
        }
        nvs_save_stats();
        render_hud();
        app_audio_play(APP_SFX_GAME_OVER);
        char body[144];
        snprintf(body, sizeof(body),
                 app_tr("Level %d/%d  |  Score: %lu P\nGold: %lu  |  Best: %lu P",
                        "Level %d/%d  |  Score: %lu pts\nGold: %lu  |  Best: %lu pts"),
                 s_lvl + 1, MAZE_LEVEL_COUNT, (unsigned long)s_run_score,
                 (unsigned long)s_run_gold, (unsigned long)s_best_score);
        show_overlay(1, app_tr("ZEIT ABGELAUFEN!", "TIME'S UP!"), body,
                     app_tr("NEUER RUN", "NEW RUN"), 2);
        return;
    }
    s_lvl_rem_ms -= dt_ms;
    if (s_grace_s > 0.0f) {
        s_grace_s -= dt;
        if (s_grace_s < 0.0f) s_grace_s = 0.0f;
    }
    if (s_flash_s > 0.0f) {
        s_flash_s -= dt;
        if (s_flash_s < 0.0f) s_flash_s = 0.0f;
    }

    /* IMU auslesen & sehr schneller Tiefpass */
    float ax = 0.0f, ay = 0.0f, az = 1.0f;
    if (s_imu_ok && imu_qmi8658_read_accel(&ax, &ay, &az)) {
        float a = dt / (0.020f + dt);
        s_fx += (ax - s_fx) * a;
        s_fy += (ay - s_fy) * a;
    }

    /* Verifiziertes Mapping Waveshare 1.75" AMOLED:
     * links/rechts = -ay (-s_fy), oben/unten = -ax (-s_fx) */
    float raw_gx = -s_fy;
    float raw_gy = -s_fx;
    float gx = raw_gx - s_zero_x;
    float gy = raw_gy - s_zero_y;
    float gmag = sqrtf(gx * gx + gy * gy);
    if (gmag < IMU_DEADZONE_G) {
        gx = 0.0f;
        gy = 0.0f;
        gmag = 0.0f;
    } else {
        float eff = clampf(gmag - IMU_DEADZONE_G, 0.0f, IMU_MAX_TILT_G);
        float scale = eff / gmag;
        gx *= scale;
        gy *= scale;
    }

    /* Physik mit Sub-Stepping */
    float sdt = dt / (float)SUB_STEPS;
    float damp = expf(-VEL_DAMPING * sdt);
    for (int s = 0; s < SUB_STEPS; s++) {
        s_vx = (s_vx + gx * ACCEL_GAIN * sdt) * damp;
        s_vy = (s_vy + gy * ACCEL_GAIN * sdt) * damp;

        float spd = sqrtf(s_vx * s_vx + s_vy * s_vy);
        if (spd > MAX_SPEED) {
            float k = MAX_SPEED / spd;
            s_vx *= k;
            s_vy *= k;
        }

        s_bx += s_vx * sdt;
        s_by += s_vy * sdt;
        resolve_walls(lv, now);
    }

    check_triggers(lv);
    update_ball_visual();

    /* Aktivitaet melden, damit das Display beim Spielen nicht abdunkelt */
    float spd_now = sqrtf(s_vx * s_vx + s_vy * s_vy);
    if ((spd_now > 18.0f || gmag > 0.12f) && (now - s_last_act_ms) >= ACTIVITY_PING_MS) {
        s_last_act_ms = now;
        app_host_notify_activity();
    }

    /* Countdown-Text nur einmal pro Sekunde aktualisieren */
    uint32_t rem_sec = (s_lvl_rem_ms + 999u) / 1000u;
    if (rem_sec != s_last_hud_sec) {
        s_last_hud_sec = rem_sec;
        char tbuf[16];
        format_time_ms(rem_sec * 1000u, tbuf, sizeof(tbuf));
        lv_label_set_text(s_hud_time_lab, tbuf);
        lv_obj_set_style_text_color(s_hud_time_lab,
                                    (rem_sec <= 10u) ? lv_color_make(255, 92, 84)
                                                     : lv_color_make(216, 208, 192),
                                    0);
    }
}

static void on_zero_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != MAZE_ST_PLAY) {
        return;
    }
    s_zero_x = clampf(-s_fy, -0.45f, 0.45f);
    s_zero_y = clampf(-s_fx, -0.45f, 0.45f);
    s_vx = 0.0f;
    s_vy = 0.0f;
    s_flash_kind = 2;
    s_flash_s = 0.22f;
    app_audio_play(APP_SFX_CLICK);
    ESP_LOGI(TAG, "Nullpunkt gesetzt: zero=(%.3f, %.3f)", s_zero_x, s_zero_y);
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != MAZE_ST_PLAY) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    load_level(s_lvl, 0);
}

static void on_overlay_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    if (s_state == MAZE_ST_CLEAR) {
        load_level(s_lvl + 1, 1);
    } else if (s_state == MAZE_ST_VICTORY || s_state == MAZE_ST_GAMEOVER) {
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

static void maze_app_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load_stats();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(12, 10, 16), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    s_arena_img = lv_image_create(s_layer);
    lv_obj_align(s_arena_img, LV_ALIGN_TOP_MID, 0, 72);
    lv_obj_set_clickable(s_arena_img, false);

    /* Kompaktes oberes HUD unterhalb von < Menue & Akku-Pill */
    s_hud_chip = app_make_chip(s_layer, 1);
    lv_obj_set_size(s_hud_chip, 252, 24);
    lv_obj_set_style_pad_all(s_hud_chip, 0, 0);
    lv_obj_align(s_hud_chip, LV_ALIGN_TOP_MID, 0, 48);

    s_hud_lvl_lab = lv_label_create(s_hud_chip);
    lv_obj_set_style_text_font(s_hud_lvl_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_lvl_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_align(s_hud_lvl_lab, LV_ALIGN_LEFT_MID, 10, 0);

    for (int i = 0; i < MAZE_MAX_HEARTS; i++) {
        s_heart_obj[i] = make_circle(s_hud_chip, 10, lv_color_make(235, 62, 74),
                                     lv_color_make(255, 168, 174), 1);
        lv_obj_align(s_heart_obj[i], LV_ALIGN_LEFT_MID, 54 + i * 14, 0);
    }

    s_hud_gold_lab = lv_label_create(s_hud_chip);
    lv_obj_set_style_text_font(s_hud_gold_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_gold_lab, lv_color_make(255, 212, 86), 0);
    lv_obj_align(s_hud_gold_lab, LV_ALIGN_LEFT_MID, 104, 0);

    s_hud_time_lab = lv_label_create(s_hud_chip);
    lv_obj_set_style_text_font(s_hud_time_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hud_time_lab, lv_color_make(216, 208, 192), 0);
    lv_obj_align(s_hud_time_lab, LV_ALIGN_RIGHT_MID, -10, 0);

    /* Ziel-Portal */
    s_portal_outer = make_circle(s_layer, 30, lv_color_make(198, 128, 22),
                                 lv_color_make(255, 220, 106), 2);
    s_portal_inner = make_circle(s_layer, 16, lv_color_make(255, 236, 148),
                                 lv_color_make(255, 250, 218), 1);

    /* Fallen */
    for (int i = 0; i < MAZE_MAX_TRAPS; i++) {
        s_trap_obj[i] = make_circle(s_layer, 16, lv_color_make(62, 18, 22),
                                    lv_color_make(226, 86, 72), 2);
        app_set_hidden(s_trap_obj[i], 1);
    }

    /* Items */
    for (int i = 0; i < MAZE_MAX_ITEMS; i++) {
        s_item_obj[i] = make_circle(s_layer, 13, lv_color_make(246, 198, 56),
                                    lv_color_make(255, 240, 168), 1);
        app_set_hidden(s_item_obj[i], 1);
    }

    /* Leuchtende Helden-/Kristallkugel in einem gemeinsamen 24x24 Container */
    s_ball_wrap = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_ball_wrap);
    lv_obj_set_size(s_ball_wrap, 24, 24);
    lv_obj_set_clickable(s_ball_wrap, false);
    lv_obj_set_scrollable(s_ball_wrap, false);

    s_ball_shadow = make_circle(s_ball_wrap, 15, lv_color_make(6, 5, 10),
                                lv_color_make(6, 5, 10), 0);
    lv_obj_set_style_bg_opa(s_ball_shadow, LV_OPA_60, 0);
    lv_obj_align(s_ball_shadow, LV_ALIGN_CENTER, 2, 3);

    s_ball_glow = make_circle(s_ball_wrap, 22, lv_color_make(72, 196, 255),
                              lv_color_make(72, 196, 255), 0);
    lv_obj_set_style_bg_opa(s_ball_glow, LV_OPA_40, 0);
    lv_obj_center(s_ball_glow);

    s_ball = make_circle(s_ball_wrap, (int)(BALL_R * 2.0f), lv_color_make(148, 232, 255),
                         lv_color_make(230, 250, 255), 1);
    lv_obj_center(s_ball);

    s_ball_spec = make_circle(s_ball_wrap, 5, lv_color_white(), lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_ball_spec, LV_OPA_80, 0);
    lv_obj_align(s_ball_spec, LV_ALIGN_CENTER, -2, -2);

    /* Overlay fuer Level-Clear / Sieg / Game-Over */
    s_overlay_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_overlay_box, 290, 166);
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
    lv_obj_set_width(s_overlay_body, 262);
    lv_label_set_long_mode(s_overlay_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_overlay_body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_overlay_body, lv_color_make(238, 228, 208), 0);
    lv_obj_set_style_text_font(s_overlay_body, &lv_font_montserrat_14, 0);
    lv_obj_align(s_overlay_body, LV_ALIGN_TOP_MID, 0, 38);

    /* Touch-Buttons direkt auf Root-Screen */
    s_zero_btn = app_make_btn(ctx->scr, "Null", on_zero_btn, NULL);
    lv_obj_set_size(s_zero_btn, 104, 38);
    lv_obj_align(s_zero_btn, LV_ALIGN_TOP_MID, -58, 404);
    lv_obj_set_style_radius(s_zero_btn, 14, 0);
    lv_obj_set_style_border_width(s_zero_btn, 1, 0);
    lv_obj_set_ext_click_area(s_zero_btn, 16);
    lv_obj_t *zlab = lv_obj_get_child(s_zero_btn, 0);
    if (zlab) {
        lv_obj_set_style_text_font(zlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_zero_btn, 1);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 104, 38);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, 58, 404);
    lv_obj_set_style_radius(s_reset_btn, 14, 0);
    lv_obj_set_style_border_width(s_reset_btn, 1, 0);
    lv_obj_set_ext_click_area(s_reset_btn, 16);
    lv_obj_t *rlab = lv_obj_get_child(s_reset_btn, 0);
    if (rlab) {
        lv_obj_set_style_text_font(rlab, &lv_font_montserrat_14, 0);
    }
    app_set_hidden(s_reset_btn, 1);

    s_overlay_btn = app_make_btn(ctx->scr, "WEITER", on_overlay_btn, NULL);
    lv_obj_set_size(s_overlay_btn, 204, 48);
    lv_obj_align(s_overlay_btn, LV_ALIGN_TOP_MID, 0, 298);
    lv_obj_set_ext_click_area(s_overlay_btn, 16);
    app_set_hidden(s_overlay_btn, 1);
}

static void maze_app_enter(void) {
    if (!s_arena_buf) {
        size_t sz = (size_t)MAZE_IMG_SIZE * MAZE_IMG_SIZE * 2u;
        s_arena_buf = (uint16_t *)heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_arena_buf) {
            s_arena_buf = (uint16_t *)heap_caps_malloc(sz, MALLOC_CAP_8BIT);
        }
        if (!s_arena_buf) {
            ESP_LOGE(TAG, "Arena-Puffer Allokation fehlgeschlagen");
            app_host_return_home();
            return;
        }
    }

    s_imu_ok = imu_qmi8658_init() ? 1 : 0;
    s_fx = 0.0f;
    s_fy = 0.0f;
    s_zero_x = 0.0f;
    s_zero_y = 0.0f;
    s_pulse_t = 0.0f;
    s_last_tick_ms = now_ms();
    s_last_bump_ms = 0;
    s_last_act_ms = s_last_tick_ms;
    s_portal_div = 0;
    s_last_portal_opa = -1;
    s_last_hud_sec = UINT32_MAX;
    s_active = 1;
    nvs_load_stats();

    app_set_hidden(s_layer, 0);
    start_new_run();

    if (!s_maze_tm) {
        s_maze_tm = lv_timer_create(on_maze_timer, 20, NULL);
    } else {
        lv_timer_resume(s_maze_tm);
    }
    ESP_LOGI(TAG, "Tilt-Maze aktiv (IMU=%s, Best=%lums, BestGold=%lu)",
             s_imu_ok ? "OK" : "FEHLER", (unsigned long)s_best_ms, (unsigned long)s_best_gold);
}

static void maze_app_leave(void) {
    s_active = 0;
    if (s_maze_tm) {
        lv_timer_pause(s_maze_tm);
    }
    app_set_hidden(s_layer, 1);
    app_set_hidden(s_zero_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
    app_set_hidden(s_overlay_box, 1);

    if (s_arena_buf) {
        lv_image_set_src(s_arena_img, NULL);
        free(s_arena_buf);
        s_arena_buf = NULL;
    }
}

static void maze_app_side_key(int dir) {
    if (!s_active) {
        return;
    }
    if (dir > 0) {
        if (s_state == MAZE_ST_CLEAR) {
            app_audio_play(APP_SFX_CLICK);
            load_level(s_lvl + 1, 1);
        } else if (s_state == MAZE_ST_VICTORY || s_state == MAZE_ST_GAMEOVER) {
            app_audio_play(APP_SFX_CLICK);
            start_new_run();
        } else {
            app_audio_play(APP_SFX_CLICK);
            load_level(s_lvl, 0);
        }
    } else if (dir < 0 && s_state == MAZE_ST_PLAY) {
        app_audio_play(APP_SFX_CLICK);
        load_level(s_lvl, 0);
    }
}

const AppDesc k_maze_app = {
    .id = "maze",
    .title_de = "Katakomben-Labyrinth",
    .title_en = "Catacomb Maze",
    .subtitle_de = "Neigungs-Labyrinth",
    .subtitle_en = "Catacomb Tilt Maze",
    .accent = 0,
    .init = maze_app_init,
    .enter = maze_app_enter,
    .leave = maze_app_leave,
    .on_side_key = maze_app_side_key,
    .tick = NULL,
};
