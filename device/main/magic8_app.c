#include "magic8_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "imu_qmi8658.h"
#include "magic8_answers.h"
#include "magic8_art.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "magic8";

/* Geometrie & Tuning (aus Stonerrock/magic-8-ball magic8.h & assets_gen.h) */
#define M8_BALL_R           210.0f
#define M8_WINDOW_R         220.0f
#define M8_SPEC_X           (-68)
#define M8_SPEC_Y           (-80)
#define M8_TRI_IMG_DY       44
#define M8_LIGHT_X          (-0.5513f)
#define M8_LIGHT_Y          (-0.6515f)
#define M8_LIGHT_Z          (0.5212f)
#define M8_ROLL_RAD         (46.0f * 3.14159265f / 180.0f)

#define M8_SHAKE_G          0.90f
#define M8_SHAKE_HITS       3
#define M8_SHAKE_WINDOW_MS  1000u
#define M8_SHAKE_QUIET_MS   330u
#define M8_HARD_SHAKE_G     4.5f
#define M8_FACE_DOWN_Z      (-0.72f)
#define M8_FACE_DOWN_MS     450u
#define M8_FLIP_MIN_MS      700u
#define M8_FLIP_MAX_MS      6000u

#define M8_CHURN_MIN_MS     900u
#define M8_CHURN_MAX_MS     3000u
#define M8_RISE_MS          1250u
#define M8_SHOW_MS          18000u
#define M8_CARD_SHOW_MS     3000u
#define M8_PITY             40
#define M8_EGG_COOLDOWN     15

#define M8_N_BUB            10
#define M8_N_SPARK          10

typedef enum {
    M8_ST_BOOT = 0,
    M8_ST_IDLE,
    M8_ST_CHURN,
    M8_ST_RISE,
    M8_ST_SHOW,
    M8_ST_SINK
} M8State;

typedef enum {
    M8_SRC_SHAKE = 0,
    M8_SRC_TAP,
    M8_SRC_FLIP,
    M8_SRC_MODE
} M8Src;

typedef struct {
    lv_obj_t *o;
    int live;
    float x, y, vy, r, sway, ph;
    uint32_t born;
} M8Bubble;

typedef struct {
    lv_obj_t *o;
    float x, y;
    uint32_t start, life;
} M8Spark;

/* App-Zustand */
static int s_active = 0;
static M8State s_st = M8_ST_BOOT;
static M8Src s_src = M8_SRC_TAP;
static M8Mode s_mode = M8_MODE_ORACLE;

static uint32_t s_t0 = 0;
static uint32_t s_last_tick = 0;
static uint32_t s_last_bubble = 0;
static uint32_t s_swap_at = 0;
static int s_from_ball = 1;
static int s_swapped = 0;
static int s_card_pending = 0;

/* Antwort-State */
static int s_answer = 0;
static int s_rarity = M8_COMMON;
static int s_tri_idx = M8_TRI_BLUE;
static int s_has_pill = 0;
static uint32_t s_text_rgb = 0xFFFFFF;
static uint32_t s_glitch_until = 0;
static uint32_t s_next_glitch = 0;
static int s_ask_count = 0;
static int s_since_legendary = 0;
static int s_history[10];
static int s_hist_i = 0;
static uint32_t s_asks[3];
static int s_ask_i = 0;
static int s_egg_last[M8_EGG_COUNT] = {-1000, -1000, -1000};

/* Feder-Physik der 8-Scheibe */
static float s_dpx = 0.0f, s_dpy = -1.9f, s_dvx = 0.0f, s_dvy = 0.0f;
static int s_disc_away = 0;

/* Taumel-Wuerfel */
static int s_die_on = 0;
static uint32_t s_die_t0 = 0;
static float s_die_x0 = 0.0f, s_die_x = 0.0f, s_die_y = 0.0f;
static float s_die_opa = 0.0f, s_die_fps = 15.0f, s_die_frame = 0.0f;
static int s_die_shown = -1;
static float s_rise_die_x = 0.0f, s_rise_die_y = 0.0f, s_rise_die_opa = 0.0f;

/* IMU & Shake-Erkennung */
static int s_imu_ok = 0;
static float s_lx = 0.0f, s_ly = 0.0f, s_lz = 1.0f;
static float s_bx = 0.0f, s_by = 0.0f, s_bz = 1.0f;
static uint32_t s_last_sample = 0;
static uint32_t s_hits[8];
static int s_hit_i = 0;
static uint32_t s_last_hit = 0;
static int s_shaking = 0;
static float s_peak = 0.0f;
static uint32_t s_down_since = 0;
static int s_face_down = 0;

/* UI-Objekte */
static lv_obj_t *s_layer;
static lv_obj_t *s_window;
static lv_obj_t *s_sphere;
static lv_obj_t *s_disc8;
static lv_obj_t *s_spec;
static lv_obj_t *s_die;
static lv_obj_t *s_tri;
static lv_obj_t *s_ans_lab;
static lv_obj_t *s_pill_lab;
static lv_obj_t *s_hint_lab;

static M8Bubble s_bub[M8_N_BUB];
static M8Spark s_spark[M8_N_SPARK];

/* Touch-Buttons direkt auf dem Root-Screen */
static lv_obj_t *s_tap_btn;
static lv_obj_t *s_mode_btn;
static lv_obj_t *s_lang_btn;

/* Eigener 20ms-Timer fuer geschmeidige 50Hz-IMU & Animation (nur aktiv wenn App offen) */
static lv_timer_t *s_m8_tm;

/* ============================================================================
 * HILFSFUNKTIONEN
 * ========================================================================== */

static uint32_t now_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

static float ease_out(float t) {
    t = clampf(t, 0.0f, 1.0f);
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

static float ease_in(float t) {
    t = clampf(t, 0.0f, 1.0f);
    return t * t * t;
}

static float ease_in_out(float t) {
    t = clampf(t, 0.0f, 1.0f);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - powf(-2.0f * t + 2.0f, 3.0f) / 2.0f;
}

static float phase_f(uint32_t now, uint32_t start, uint32_t dur) {
    int32_t dt = (int32_t)(now - start);
    if (dt <= 0) {
        return 0.0f;
    }
    if (dt >= (int32_t)dur) {
        return 1.0f;
    }
    return (float)dt / (float)dur;
}

static uint32_t rnd_u32(uint32_t n) {
    return n ? (esp_random() % n) : 0u;
}

static float rnd_f(float a, float b) {
    return a + (b - a) * (float)(esp_random() >> 8) / 16777216.0f;
}

static void set_obj_alpha(lv_obj_t *o, float af) {
    if (!o) {
        return;
    }
    int a = (int)lroundf(clampf(af, 0.0f, 255.0f));
    if (a <= 2) {
        lv_obj_set_hidden(o, true);
    } else {
        lv_obj_set_style_opa(o, (lv_opa_t)a, 0);
        lv_obj_set_hidden(o, false);
    }
}

static const char *mode_btn_text(M8Mode m) {
    if (m == M8_MODE_CLASSIC) {
        return app_tr("KLASSIK", "CLASSIC");
    }
    if (m == M8_MODE_ROAST) {
        return "ROAST";
    }
    return app_tr("ORAKEL", "ORACLE");
}

static const char *answer_text(const M8Answer *a) {
    return app_lang_is_en() ? a->en : a->de;
}

static void update_controls(void) {
    app_set_btn_text(s_mode_btn, mode_btn_text(s_mode));
    app_style_btn(s_mode_btn, (s_mode == M8_MODE_ROAST) ? 2 : (s_mode == M8_MODE_ORACLE ? 1 : 0));

    app_set_btn_text(s_lang_btn, app_tr("DE", "EN"));
    app_style_btn(s_lang_btn, 0);

    if (s_hint_lab) {
        if (s_imu_ok) {
            lv_label_set_text(s_hint_lab, app_tr("Schuetteln oder Tippen", "Shake or Tap"));
        } else {
            lv_label_set_text(s_hint_lab, app_tr("Tippen zum Fragen", "Tap to Ask"));
        }
    }
}

static void apply_disc_look(void) {
    const lv_image_dsc_t *d = magic8_art_disc(s_mode == M8_MODE_ROAST);
    if (d && s_disc8) {
        lv_image_set_src(s_disc8, d);
        lv_obj_invalidate(s_disc8);
    }
}

/* ============================================================================
 * ANTWORT-AUSWAHL & VISUALISIERUNG
 * ========================================================================== */

static int is_recent(int idx) {
    for (int i = 0; i < 10; i++) {
        if (s_history[i] == idx) {
            return 1;
        }
    }
    return 0;
}

static int remember_answer(int idx) {
    s_history[s_hist_i++ % 10] = idx;
    if (s_mode == M8_MODE_ORACLE) {
        s_since_legendary = (k_m8_answers[idx].rarity == M8_LEGENDARY) ? 0 : (s_since_legendary + 1);
    }
    return idx;
}

static int pick_matching(int rarity, int check_mode, int mode_val, int check_tag, int tag_val) {
    int cand[M8_ANSWER_COUNT];
    int n = 0;
    for (int i = 0; i < M8_ANSWER_COUNT; i++) {
        const M8Answer *a = &k_m8_answers[i];
        if (a->rarity == rarity &&
            (!check_mode || a->mode == mode_val) &&
            (!check_tag || a->tag == tag_val) &&
            !is_recent(i)) {
            cand[n++] = i;
        }
    }
    if (n == 0) {
        for (int i = 0; i < M8_ANSWER_COUNT; i++) {
            const M8Answer *a = &k_m8_answers[i];
            if (a->rarity == rarity &&
                (!check_mode || a->mode == mode_val) &&
                (!check_tag || a->tag == tag_val)) {
                cand[n++] = i;
            }
        }
    }
    return n ? cand[rnd_u32((uint32_t)n)] : -1;
}

static int pick_answer(uint32_t now) {
    if (s_card_pending) {
        s_card_pending = 0;
        for (int i = 0; i < M8_ANSWER_COUNT; i++) {
            if (k_m8_answers[i].rarity == M8_CARD && k_m8_answers[i].tag == (uint8_t)s_mode) {
                return i;
            }
        }
    }

    s_ask_count++;

    /* Easter Eggs (nicht im Classic-Modus) */
    if (s_mode != M8_MODE_CLASSIC) {
        int spam = s_asks[0] && s_asks[1] && s_asks[2] &&
                   (now - s_asks[0] < 25000u) &&
                   (now - s_asks[1] < 25000u) &&
                   (now - s_asks[2] < 25000u);
        int egg = -1;
        if (s_src == M8_SRC_SHAKE && s_peak > M8_HARD_SHAKE_G && rnd_u32(100) < 30) {
            egg = M8_EGG_HARD;
        } else if (spam && rnd_u32(100) < 35) {
            egg = M8_EGG_SPAM;
        }
        if (egg >= 0 && (s_ask_count - s_egg_last[egg]) >= M8_EGG_COOLDOWN) {
            int pick = pick_matching(M8_SECRET, 1, (int)s_mode, 1, egg);
            if (pick >= 0) {
                s_egg_last[egg] = s_ask_count;
                if (egg == M8_EGG_SPAM) {
                    s_asks[0] = s_asks[1] = s_asks[2] = 0;
                }
                return remember_answer(pick);
            }
        }
    }

    int rarity = M8_COMMON;
    if (s_mode == M8_MODE_CLASSIC) {
        rarity = M8_CLASSIC;
    } else if (s_mode == M8_MODE_ROAST) {
        rarity = M8_ROAST;
    } else {
        uint32_t r = rnd_u32(1000);
        if (s_since_legendary >= M8_PITY || r < 30) {
            rarity = M8_LEGENDARY;
        } else if (r < 60) {
            rarity = M8_GLITCH;
        } else if (r < 220) {
            rarity = M8_RARE;
        } else {
            rarity = M8_COMMON;
        }
    }

    int pick = pick_matching(rarity, 0, 0, 0, 0);
    return remember_answer(pick >= 0 ? pick : 0);
}

static void apply_answer_texts(void) {
    const M8Answer *a = &k_m8_answers[s_answer];
    const char *txt = answer_text(a);
    lv_label_set_text(s_ans_lab, txt);
    /* Lange 3-Zeiler bekommen Montserrat 16, kompakte Antworten Montserrat 20 */
    int lines = 1;
    int max_len = 0, cur_len = 0;
    for (const char *p = txt; *p; p++) {
        if (*p == '\n') {
            lines++;
            if (cur_len > max_len) {
                max_len = cur_len;
            }
            cur_len = 0;
        } else {
            cur_len++;
        }
    }
    if (cur_len > max_len) {
        max_len = cur_len;
    }
    lv_obj_set_style_text_font(s_ans_lab,
                               (lines >= 3 || max_len > 11) ? &lv_font_montserrat_16
                                                            : &lv_font_montserrat_20,
                               0);

    const char *pill = NULL;
    uint32_t pill_rgb = 0xFFFFFF;
    switch (s_rarity) {
    case M8_RARE:
        pill = app_tr("SELTEN", "RARE");
        pill_rgb = 0xC9A2FF;
        break;
    case M8_LEGENDARY:
        pill = app_tr("LEGENDAER", "LEGENDARY");
        pill_rgb = 0xFFD86B;
        break;
    case M8_GLITCH:
        pill = "GLITCH";
        pill_rgb = 0x4DF3FF;
        break;
    case M8_SECRET:
        pill = app_tr("GEHEIM", "SECRET");
        pill_rgb = 0x6DFFB0;
        break;
    case M8_ROAST:
    case M8_RICKROLLED:
        pill = app_tr("GEROESTET", "ROASTED");
        pill_rgb = 0xFF9A6B;
        break;
    case M8_CARD:
        if (!app_lang_is_en()) {
            pill = (a->tag == M8_MODE_CLASSIC) ? "MODUS 2/3" :
                   (a->tag == M8_MODE_ROAST)   ? "MODUS 3/3" : "MODUS 1/3";
        } else {
            pill = (a->tag == M8_MODE_CLASSIC) ? "MODE 2/3" :
                   (a->tag == M8_MODE_ROAST)   ? "MODE 3/3" : "MODE 1/3";
        }
        pill_rgb = 0xFFFFFF;
        break;
    case M8_SKILL:
        pill = app_tr("DIAGNOSE", "DIAGNOSIS");
        pill_rgb = 0x8CFF6E;
        break;
    default:
        break;
    }
    s_has_pill = (pill != NULL);
    if (pill) {
        lv_label_set_text(s_pill_lab, pill);
        lv_obj_set_style_text_color(s_pill_lab, lv_color_hex(pill_rgb), 0);
        lv_obj_set_style_border_color(s_pill_lab, lv_color_hex(pill_rgb), 0);
    }
}

static void place_answer(uint32_t now, int dx, int dy) {
    dx += (int)lroundf(clampf(-(s_lx - s_bx) * 2.0f, -1.0f, 1.0f) * 8.0f);
    dy += (int)lroundf(clampf(-(s_ly - s_by) * 2.0f, -1.0f, 1.0f) * 8.0f);

    int jx = 0;
    if (now < s_glitch_until) {
        if (rnd_u32(100) < 40) {
            jx = (int)rnd_u32(19) - 9;
        }
        static const uint32_t k_glitch_rgb[4] = {0xFFFFFF, 0x4DF3FF, 0xFF4DD8, 0xFFFFFF};
        lv_obj_set_style_text_color(s_ans_lab, lv_color_hex(k_glitch_rgb[rnd_u32(4)]), 0);
    } else {
        lv_obj_set_style_text_color(s_ans_lab, lv_color_hex(s_text_rgb), 0);
    }

    lv_obj_align(s_tri, LV_ALIGN_CENTER, dx + jx, M8_TRI_IMG_DY + dy);
    lv_obj_align(s_ans_lab, LV_ALIGN_CENTER, dx - jx, (int)k_m8_answers[s_answer].dy + dy);
    lv_obj_align(s_pill_lab, LV_ALIGN_CENTER, dx, -126 + dy);
}

/* ============================================================================
 * BLASEN, FUNKEN, WUERFEL & KUGEL-PHYSIK
 * ========================================================================== */

static void spawn_bubble(uint32_t now, int small) {
    for (int i = 0; i < M8_N_BUB; i++) {
        M8Bubble *b = &s_bub[i];
        if (b->live) {
            continue;
        }
        b->live = 1;
        b->r = small ? rnd_f(2.5f, 5.0f) : rnd_f(3.0f, 8.5f);
        b->x = rnd_f(-115.0f, 115.0f);
        b->y = rnd_f(145.0f, 180.0f);
        b->vy = -(80.0f + b->r * 18.0f + rnd_f(0.0f, 65.0f));
        b->sway = rnd_f(3.0f, 12.0f);
        b->ph = rnd_f(0.0f, 6.283f);
        b->born = now;
        int d = ((int)lroundf(b->r * 2.0f)) | 1;
        lv_obj_set_size(b->o, d, d);
        return;
    }
}

static void update_bubbles(uint32_t now, float dt) {
    int win_vis = !lv_obj_is_hidden(s_window);
    for (int i = 0; i < M8_N_BUB; i++) {
        M8Bubble *b = &s_bub[i];
        if (!b->live) {
            continue;
        }
        b->y += b->vy * dt;
        float age = (float)(now - b->born) / 1000.0f;
        float x = b->x + b->sway * sinf(b->ph + age * 5.0f);
        float d = sqrtf(x * x + b->y * b->y);
        float a = clampf(age / 0.15f, 0.0f, 1.0f) *
                  clampf((b->y + 185.0f) / 70.0f, 0.0f, 1.0f) *
                  clampf((M8_WINDOW_R - 8.0f - b->r - d) / 12.0f, 0.0f, 1.0f);
        if (b->y < -185.0f || !win_vis) {
            b->live = 0;
            set_obj_alpha(b->o, 0.0f);
            continue;
        }
        lv_obj_align(b->o, LV_ALIGN_CENTER, (int)lroundf(x), (int)lroundf(b->y));
        set_obj_alpha(b->o, 255.0f * a);
    }
}

static int in_triangle(float x, float y, float pad) {
    const float h = 294.4f, side = 340.0f;
    if (y < -h / 3.0f - pad || y > 2.0f * h / 3.0f + pad) {
        return 0;
    }
    float half = side / 2.0f * (1.0f - (y + h / 3.0f) / h) + pad;
    return fabsf(x) < half;
}

static void update_sparks(uint32_t now) {
    int on = (s_rarity == M8_LEGENDARY) && (s_st == M8_ST_SHOW || s_st == M8_ST_RISE);
    for (int i = 0; i < M8_N_SPARK; i++) {
        M8Spark *s = &s_spark[i];
        if (!on) {
            set_obj_alpha(s->o, 0.0f);
            continue;
        }
        if (s->life == 0 || (int32_t)(now - s->start) > (int32_t)s->life) {
            if (s->life != 0) {
                s->start = now + rnd_u32(700);
            }
            s->life = 700u + rnd_u32(900);
            for (int tries = 0; tries < 12; tries++) {
                float ang = rnd_f(0.0f, 6.283f);
                float rad = rnd_f(80.0f, 195.0f);
                s->x = rad * cosf(ang);
                s->y = rad * sinf(ang);
                if (!in_triangle(s->x, s->y, 14.0f)) {
                    break;
                }
            }
            int sz = 4 + (int)rnd_u32(3) * 2;
            lv_obj_set_size(s->o, sz, sz);
        }
        if ((int32_t)(now - s->start) < 0) {
            set_obj_alpha(s->o, 0.0f);
            continue;
        }
        float p = (float)(now - s->start) / (float)s->life;
        float tw = sinf(p * 3.14159265f);
        lv_obj_align(s->o, LV_ALIGN_CENTER, (int)lroundf(s->x), (int)lroundf(s->y));
        set_obj_alpha(s->o, 255.0f * tw * tw);
    }
}

static void update_die(float dt) {
    if (s_die_opa <= 2.0f) {
        set_obj_alpha(s_die, 0.0f);
        return;
    }
    s_die_frame += s_die_fps * dt;
    while (s_die_frame >= (float)M8_DIE_FRAMES) {
        s_die_frame -= (float)M8_DIE_FRAMES;
    }
    int f = (int)s_die_frame;
    if (f != s_die_shown) {
        s_die_shown = f;
        const lv_image_dsc_t *d = magic8_art_die(f);
        if (d) {
            lv_image_set_src(s_die, d);
        }
    }
    lv_obj_align(s_die, LV_ALIGN_CENTER, (int)lroundf(s_die_x), (int)lroundf(s_die_y));
    set_obj_alpha(s_die, s_die_opa);
}

static void update_disc(float dt) {
    /* Niemals lv_image_set_scale / lv_image_set_rotation auf RGB565A8 im runden Clip!
     * Stattdessen Feder-Daempfer-Position + Lambert-Abdunklung + Rand-Fade. */
    float tx, ty;
    if (s_disc_away) {
        tx = 0.0f;
        ty = 2.4f;
    } else {
        tx = clampf(-(s_lx - s_bx) * 2.6f, -1.5f, 1.5f);
        ty = clampf(-(s_ly - s_by) * 2.6f, -1.5f, 1.5f);
        float m = sqrtf(tx * tx + ty * ty);
        if (m > 1.0f) {
            tx /= m;
            ty /= m;
        }
    }

    float k = s_disc_away ? 110.0f : 55.0f;
    float c = s_disc_away ? 16.0f : 8.5f;
    s_dvx += (k * (tx - s_dpx) - c * s_dvx) * dt;
    s_dvy += (k * (ty - s_dpy) - c * s_dvy) * dt;
    s_dpx += s_dvx * dt;
    s_dpy += s_dvy * dt;

    float m = sqrtf(s_dpx * s_dpx + s_dpy * s_dpy);
    float th = fminf(m * M8_ROLL_RAD, 85.0f * 3.14159265f / 180.0f);
    float cphi = (m > 1e-4f) ? (s_dpx / m) : 1.0f;
    float sphi = (m > 1e-4f) ? (s_dpy / m) : 0.0f;
    float off = M8_BALL_R * sinf(th);
    int nx = (int)lroundf(off * cphi);
    int ny = (int)lroundf(off * sphi);

    if (!lv_obj_is_hidden(s_sphere)) {
        lv_obj_align(s_disc8, LV_ALIGN_CENTER, nx, ny);
        float f = cosf(th);
        float ndl = sinf(th) * (cphi * M8_LIGHT_X + sphi * M8_LIGHT_Y) + f * M8_LIGHT_Z;
        float lit = clampf(ndl / M8_LIGHT_Z, 0.0f, 1.0f);
        int shade = (int)lroundf((1.0f - (0.4f + 0.6f * lit)) * 220.0f) & ~3;
        lv_obj_set_style_image_recolor_opa(s_disc8, (lv_opa_t)shade, 0);
        float edge = clampf((80.0f - th * 180.0f / 3.14159265f) / 22.0f, 0.0f, 1.0f);
        set_obj_alpha(s_disc8, 255.0f * edge);
    } else {
        set_obj_alpha(s_disc8, 0.0f);
    }
}

/* ============================================================================
 * ZUSTANDS-UEBERGAENGE
 * ========================================================================== */

static void show_ball(void) {
    apply_disc_look();
    set_obj_alpha(s_tri, 0.0f);
    set_obj_alpha(s_ans_lab, 0.0f);
    set_obj_alpha(s_pill_lab, 0.0f);
    s_die_opa = 0.0f;
    set_obj_alpha(s_die, 0.0f);
    set_obj_alpha(s_window, 0.0f);
    set_obj_alpha(s_sphere, 255.0f);
    set_obj_alpha(s_spec, 255.0f);
    set_obj_alpha(s_hint_lab, 200.0f);
}

static void enter_idle(uint32_t now) {
    show_ball();
    s_disc_away = 0;
    s_st = M8_ST_IDLE;
    s_t0 = now;
}

static void start_rise(uint32_t now) {
    set_obj_alpha(s_tri, 0.0f);
    set_obj_alpha(s_ans_lab, 0.0f);
    set_obj_alpha(s_pill_lab, 0.0f);

    s_answer = pick_answer(now);
    const M8Answer *a = &k_m8_answers[s_answer];
    s_rarity = a->rarity;

    int roasty = (s_rarity == M8_ROAST) || (s_rarity == M8_RICKROLLED) ||
                 (s_rarity == M8_SECRET && a->mode == M8_MODE_ROAST) ||
                 (s_rarity == M8_CARD && a->tag == M8_MODE_ROAST);
    if (s_rarity == M8_SKILL) {
        s_tri_idx = M8_TRI_SKILL;
    } else if (s_rarity == M8_LEGENDARY) {
        s_tri_idx = M8_TRI_GOLD;
    } else if (roasty) {
        s_tri_idx = M8_TRI_RED;
    } else if (s_rarity == M8_RARE || s_rarity == M8_SECRET ||
               (s_rarity == M8_CARD && a->tag == M8_MODE_ORACLE)) {
        s_tri_idx = M8_TRI_PURPLE;
    } else {
        s_tri_idx = M8_TRI_BLUE;
    }

    const lv_image_dsc_t *tri_dsc = magic8_art_tri(s_tri_idx);
    if (tri_dsc) {
        lv_image_set_src(s_tri, tri_dsc);
        lv_obj_invalidate(s_tri);
    }

    s_text_rgb = (s_rarity == M8_LEGENDARY) ? 0x2B1A00 :
                 (s_rarity == M8_SKILL)     ? 0x8CFF6E : 0xFFFFFF;
    lv_obj_set_style_text_color(s_ans_lab, lv_color_hex(s_text_rgb), 0);
    apply_answer_texts();

    s_glitch_until = (s_rarity == M8_GLITCH) ? (now + 2200u) : 0u;
    s_next_glitch = now + 4000u;
    for (int i = 0; i < M8_N_SPARK; i++) {
        s_spark[i].life = 0;
        s_spark[i].start = now + 600u + rnd_u32(900);
    }

    s_rise_die_x = s_die_x;
    s_rise_die_y = s_die_y;
    s_rise_die_opa = s_die_opa;
    s_st = M8_ST_RISE;
    s_t0 = now;
    app_audio_play((s_rarity == M8_LEGENDARY) ? APP_SFX_M8_LEGENDARY : APP_SFX_M8_REVEAL);
}

static void start_sink(uint32_t now) {
    s_swapped = 0;
    s_st = M8_ST_SINK;
    s_t0 = now;
}

static void trigger_ask(M8Src src) {
    if (!s_active || s_st == M8_ST_CHURN || s_st == M8_ST_RISE) {
        return;
    }
    app_host_notify_activity();
    uint32_t now = now_ms();
    s_src = src;
    if (src != M8_SRC_MODE) {
        s_asks[s_ask_i++ % 3] = now;
    }
    s_from_ball = !lv_obj_is_hidden(s_sphere);
    s_swapped = 0;
    s_die_on = 0;
    s_disc_away = 1;
    set_obj_alpha(s_hint_lab, 0.0f);
    s_st = M8_ST_CHURN;
    s_t0 = now;
}

static void cycle_mode(void) {
    if (!s_active || s_st == M8_ST_CHURN || s_st == M8_ST_RISE) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    s_mode = (M8Mode)(((int)s_mode + 1) % M8_MODE_COUNT);
    update_controls();
    s_card_pending = 1;
    trigger_ask(M8_SRC_MODE);
}

static void toggle_lang(void) {
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    (void)app_lang_toggle();
    app_host_refresh_lang();
    update_controls();
    if (s_st == M8_ST_SHOW || s_st == M8_ST_RISE) {
        apply_answer_texts();
    }
}

/* ============================================================================
 * IMU-POLLING & 50Hz-STEP
 * ========================================================================== */

static void poll_imu(uint32_t now) {
    if (!s_imu_ok) {
        return;
    }
    float x = 0.0f, y = 0.0f, z = 1.0f;
    if (!imu_qmi8658_read_accel(&x, &y, &z)) {
        return;
    }

    float dt = s_last_sample ? (float)(now - s_last_sample) / 1000.0f : 0.02f;
    dt = clampf(dt, 0.004f, 0.1f);
    s_last_sample = now;

    float mag = sqrtf(x * x + y * y + z * z);
    if (mag < 0.25f) {
        return;
    }

    float a = dt / (0.10f + dt);
    s_lx += (x - s_lx) * a;
    s_ly += (y - s_ly) * a;
    s_lz += (z - s_lz) * a;
    float b = dt / (1.5f + dt);
    s_bx += (x - s_bx) * b;
    s_by += (y - s_by) * b;
    s_bz += (z - s_bz) * b;

    if (fabsf(mag - 1.0f) > M8_SHAKE_G && (now - s_last_hit) > 80u) {
        s_hits[s_hit_i++ % 8] = now;
        s_last_hit = now;
        int n = 0;
        for (int i = 0; i < 8; i++) {
            if (s_hits[i] && (now - s_hits[i]) < M8_SHAKE_WINDOW_MS) {
                n++;
            }
        }
        if (n >= M8_SHAKE_HITS && !s_shaking) {
            s_shaking = 1;
            s_peak = 0.0f;
            trigger_ask(M8_SRC_SHAKE);
        }
    }
    if (s_shaking) {
        if (mag > s_peak) {
            s_peak = mag;
        }
        if ((now - s_last_hit) > M8_SHAKE_QUIET_MS) {
            s_shaking = 0;
        }
    }

    /* Face-Down-Flip */
    int calm = !s_shaking && ((now - s_last_hit) > 400u);
    if (z < M8_FACE_DOWN_Z && calm) {
        if (!s_down_since) {
            s_down_since = now;
        }
        if (!s_face_down && (now - s_down_since) > M8_FACE_DOWN_MS) {
            s_face_down = 1;
        }
    } else if (z > -0.1f) {
        if (s_face_down) {
            s_face_down = 0;
            uint32_t held = now - s_down_since;
            if (held >= M8_FLIP_MIN_MS && held <= M8_FLIP_MAX_MS) {
                trigger_ask(M8_SRC_FLIP);
            }
        }
        s_down_since = 0;
    }
}

static void on_m8_timer(lv_timer_t *tm) {
    (void)tm;
    if (!s_active || app_host_is_screen_off()) {
        return;
    }

    uint32_t now = now_ms();
    poll_imu(now);

    float dt = clampf((float)(now - s_last_tick) / 1000.0f, 0.001f, 0.1f);
    s_last_tick = now;

    update_disc(dt);

    switch (s_st) {
    case M8_ST_BOOT:
        if ((now - s_t0) > 850u) {
            enter_idle(now);
        }
        break;
    case M8_ST_IDLE:
        break;
    case M8_ST_CHURN: {
        uint32_t el = now - s_t0;
        if (s_from_ball) {
            if (!s_swapped && el > 260u) {
                set_obj_alpha(s_sphere, 0.0f);
                set_obj_alpha(s_spec, 0.0f);
                set_obj_alpha(s_disc8, 0.0f);
                set_obj_alpha(s_window, 255.0f);
                s_swapped = 1;
                s_swap_at = now;
            }
        } else {
            float q = phase_f(now, s_t0, 350u);
            set_obj_alpha(s_tri, 255.0f * (1.0f - q) * (1.0f - q));
            place_answer(now, 0, (int)lroundf(48.0f * ease_in(q)));
            set_obj_alpha(s_ans_lab, 255.0f * (1.0f - phase_f(now, s_t0, 160u)));
            if (s_has_pill) {
                set_obj_alpha(s_pill_lab, 255.0f * (1.0f - phase_f(now, s_t0, 160u)));
            }
        }

        int win_up = !s_from_ball || s_swapped;
        if (win_up) {
            if (!s_die_on) {
                s_die_on = 1;
                s_die_t0 = now;
                s_die_x0 = rnd_f(-35.0f, 35.0f);
            }
            float fade = ease_out(phase_f(now, s_die_t0, 420u));
            s_die_y = lerpf(110.0f, 58.0f, ease_out(phase_f(now, s_die_t0, 1500u)));
            s_die_x = s_die_x0 + 16.0f * sinf((float)(now - s_die_t0) * 0.0021f);
            s_die_opa = 140.0f * fade;
            s_die_fps = s_shaking ? 30.0f : 16.0f;
            if ((now - s_last_bubble) > (80u + rnd_u32(70))) {
                spawn_bubble(now, 0);
                s_last_bubble = now;
            }
        }

        int still = !s_shaking && ((now - s_last_hit) > M8_SHAKE_QUIET_MS);
        uint32_t min_ms = (s_src == M8_SRC_SHAKE) ? M8_CHURN_MIN_MS :
                          (s_src == M8_SRC_MODE)  ? 500u : 800u;
        int settled = s_die_on && ((now - s_die_t0) > 420u);
        if (((el > min_ms && still) || el > M8_CHURN_MAX_MS) && settled) {
            start_rise(now);
        }
        break;
    }
    case M8_ST_RISE: {
        uint32_t el = now - s_t0;
        float pd = ease_in_out(phase_f(now, s_t0, 500u));
        s_die_x = lerpf(s_rise_die_x, 0.0f, pd);
        s_die_y = lerpf(s_rise_die_y, -8.0f, pd);
        s_die_fps = lerpf(16.0f, 4.0f, pd);
        s_die_opa = lerpf(s_rise_die_opa, 215.0f, pd) *
                    (1.0f - ease_in_out(phase_f(now, s_t0 + 360u, 380u)));

        float pf = phase_f(now, s_t0 + 320u, 620u);
        float face = 255.0f * ease_in_out(pf);
        set_obj_alpha(s_tri, face);
        set_obj_alpha(s_ans_lab, face);
        place_answer(now, 0, (int)lroundf(26.0f * (1.0f - ease_out(pf))));
        if (s_has_pill) {
            set_obj_alpha(s_pill_lab, 255.0f * ease_in_out(phase_f(now, s_t0 + 860u, 320u)));
        }
        if (el >= M8_RISE_MS) {
            s_die_opa = 0.0f;
            s_st = M8_ST_SHOW;
            s_t0 = now;
        }
        break;
    }
    case M8_ST_SHOW: {
        float bob = 4.0f * sinf((float)(now - s_t0) * 6.283185f / 3400.0f);
        place_answer(now, 0, (int)lroundf(bob));
        if ((now - s_last_bubble) > (1500u + rnd_u32(1500))) {
            spawn_bubble(now, 1);
            s_last_bubble = now;
        }
        if (s_rarity == M8_GLITCH && now > s_next_glitch) {
            s_glitch_until = now + 220u;
            s_next_glitch = now + 3000u + rnd_u32(3000);
        }
        uint32_t dur = (s_rarity == M8_CARD) ? M8_CARD_SHOW_MS : M8_SHOW_MS;
        if ((now - s_t0) > dur) {
            start_sink(now);
        }
        break;
    }
    case M8_ST_SINK: {
        uint32_t el = now - s_t0;
        if (!s_swapped) {
            float p = phase_f(now, s_t0, 420u);
            set_obj_alpha(s_tri, 255.0f * (1.0f - p) * (1.0f - p));
            place_answer(now, 0, (int)lroundf(30.0f * ease_in(p)));
            set_obj_alpha(s_ans_lab, 255.0f * (1.0f - phase_f(now, s_t0, 220u)));
            if (s_has_pill) {
                set_obj_alpha(s_pill_lab, 255.0f * (1.0f - phase_f(now, s_t0, 220u)));
            }
            if (el > 420u) {
                show_ball();
                s_disc_away = 0;
                s_dpx = 0.0f;
                s_dpy = -1.9f;
                s_dvx = 0.0f;
                s_dvy = 0.0f;
                s_swapped = 1;
                s_swap_at = now;
            }
        } else if ((now - s_swap_at) > 650u) {
            enter_idle(now);
        }
        break;
    }
    }

    update_die(dt);
    update_bubbles(now, dt);
    update_sparks(now);
}

/* ============================================================================
 * TOUCH-CALLBACKS (immer LV_EVENT_PRESSED)
 * ========================================================================== */

static void on_tap_ball(lv_event_t *e) {
    (void)e;
    trigger_ask(M8_SRC_TAP);
}

static void on_mode_btn(lv_event_t *e) {
    (void)e;
    cycle_mode();
}

static void on_lang_btn(lv_event_t *e) {
    (void)e;
    toggle_lang();
}

/* ============================================================================
 * APP-LIFECYCLE (AppDesc)
 * ========================================================================== */

static void magic8_app_init(const AppHostCtx *ctx) {
    s_active = 0;
    for (int i = 0; i < 10; i++) {
        s_history[i] = -1;
    }

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    s_window = lv_image_create(s_layer);
    lv_obj_center(s_window);
    lv_obj_set_clickable(s_window, false);
    lv_obj_set_hidden(s_window, true);

    s_sphere = lv_image_create(s_layer);
    lv_obj_center(s_sphere);
    lv_obj_set_clickable(s_sphere, false);

    s_disc8 = lv_image_create(s_layer);
    lv_obj_center(s_disc8);
    lv_obj_set_clickable(s_disc8, false);
    lv_obj_set_style_image_recolor(s_disc8, lv_color_black(), 0);

    s_spec = lv_image_create(s_layer);
    lv_obj_align(s_spec, LV_ALIGN_CENTER, M8_SPEC_X, M8_SPEC_Y);
    lv_obj_set_clickable(s_spec, false);

    s_die = lv_image_create(s_layer);
    lv_obj_center(s_die);
    lv_obj_set_clickable(s_die, false);
    lv_obj_set_hidden(s_die, true);

    /* Blasen hinter dem Antwort-Dreieck */
    for (int i = 0; i < M8_N_BUB; i++) {
        lv_obj_t *o = lv_obj_create(s_layer);
        lv_obj_remove_style_all(o);
        lv_obj_set_clickable(o, false);
        lv_obj_set_scrollable(o, false);
        lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(0x7E95FF), 0);
        lv_obj_set_style_bg_opa(o, 38, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(0xC2CEFF), 0);
        lv_obj_set_style_border_width(o, 1, 0);
        lv_obj_set_style_border_opa(o, 175, 0);
        lv_obj_set_hidden(o, true);
        s_bub[i].o = o;
        s_bub[i].live = 0;
    }

    s_tri = lv_image_create(s_layer);
    lv_obj_align(s_tri, LV_ALIGN_CENTER, 0, M8_TRI_IMG_DY);
    lv_obj_set_clickable(s_tri, false);
    lv_obj_set_hidden(s_tri, true);

    s_ans_lab = lv_label_create(s_layer);
    lv_obj_set_width(s_ans_lab, 240);
    lv_label_set_long_mode(s_ans_lab, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_ans_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_ans_lab, lv_color_white(), 0);
    lv_obj_set_style_text_font(s_ans_lab, &lv_font_montserrat_20, 0);
    lv_obj_set_clickable(s_ans_lab, false);
    lv_obj_set_hidden(s_ans_lab, true);

    s_pill_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_pill_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_pill_lab, lv_color_white(), 0);
    lv_obj_set_style_bg_color(s_pill_lab, lv_color_make(10, 10, 18), 0);
    lv_obj_set_style_bg_opa(s_pill_lab, LV_OPA_70, 0);
    lv_obj_set_style_border_width(s_pill_lab, 1, 0);
    lv_obj_set_style_border_color(s_pill_lab, lv_color_white(), 0);
    lv_obj_set_style_radius(s_pill_lab, 12, 0);
    lv_obj_set_style_pad_hor(s_pill_lab, 10, 0);
    lv_obj_set_style_pad_ver(s_pill_lab, 2, 0);
    lv_obj_set_clickable(s_pill_lab, false);
    lv_obj_set_hidden(s_pill_lab, true);

    s_hint_lab = lv_label_create(s_layer);
    lv_obj_align(s_hint_lab, LV_ALIGN_TOP_MID, 0, 374);
    lv_obj_set_style_text_font(s_hint_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hint_lab, lv_color_make(185, 196, 224), 0);
    lv_obj_set_clickable(s_hint_lab, false);

    /* Goldene Funken ueber dem Dreieck bei LEGENDARY */
    for (int i = 0; i < M8_N_SPARK; i++) {
        lv_obj_t *o = lv_obj_create(s_layer);
        lv_obj_remove_style_all(o);
        lv_obj_set_clickable(o, false);
        lv_obj_set_scrollable(o, false);
        lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(0xFFF1B8), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_hidden(o, true);
        s_spark[i].o = o;
        s_spark[i].life = 0;
    }

    /* Unsichtbare zentrale Touch-Flaeche zum Fragen (LV_EVENT_PRESSED) */
    s_tap_btn = lv_button_create(ctx->scr);
    lv_obj_remove_style_all(s_tap_btn);
    lv_obj_set_size(s_tap_btn, 356, 332);
    lv_obj_align(s_tap_btn, LV_ALIGN_TOP_MID, 0, 52);
    lv_obj_set_clickable(s_tap_btn, true);
    lv_obj_set_scrollable(s_tap_btn, false);
    lv_obj_add_event_cb(s_tap_btn, on_tap_ball, LV_EVENT_PRESSED, NULL);
    lv_obj_set_hidden(s_tap_btn, true);

    /* Untere Pill-Buttons: Modus (Orakel/Klassik/Roast) & Sprache (DE/EN) */
    s_mode_btn = app_make_btn(ctx->scr, "ORAKEL", on_mode_btn, NULL);
    lv_obj_set_size(s_mode_btn, 108, 32);
    lv_obj_align(s_mode_btn, LV_ALIGN_TOP_MID, -58, 402);
    lv_obj_set_ext_click_area(s_mode_btn, 8);
    lv_obj_t *mlab = lv_obj_get_child(s_mode_btn, 0);
    if (mlab) {
        lv_obj_set_style_text_font(mlab, &lv_font_montserrat_14, 0);
    }
    lv_obj_set_hidden(s_mode_btn, true);

    s_lang_btn = app_make_btn(ctx->scr, "DE", on_lang_btn, NULL);
    lv_obj_set_size(s_lang_btn, 82, 32);
    lv_obj_align(s_lang_btn, LV_ALIGN_TOP_MID, 54, 402);
    lv_obj_set_ext_click_area(s_lang_btn, 8);
    lv_obj_t *llab = lv_obj_get_child(s_lang_btn, 0);
    if (llab) {
        lv_obj_set_style_text_font(llab, &lv_font_montserrat_14, 0);
    }
    lv_obj_set_hidden(s_lang_btn, true);
}

static void magic8_app_enter(void) {
    if (magic8_art_load() != 0) {
        ESP_LOGE(TAG, "Konnte Magic-8-Ball-Assets nicht laden");
        app_host_return_home();
        return;
    }

    s_imu_ok = imu_qmi8658_init() ? 1 : 0;

    lv_image_set_src(s_window, magic8_art_window());
    lv_image_set_src(s_sphere, magic8_art_sphere());
    lv_image_set_src(s_spec, magic8_art_spec());
    lv_image_set_src(s_die, magic8_art_die(0));
    lv_image_set_src(s_tri, magic8_art_tri(M8_TRI_BLUE));
    apply_disc_look();

    uint32_t now = now_ms();
    s_active = 1;
    s_dpx = 0.0f;
    s_dpy = -1.9f;
    s_dvx = 0.0f;
    s_dvy = 0.0f;
    s_disc_away = 0;
    s_die_on = 0;
    s_die_opa = 0.0f;
    s_die_shown = -1;
    s_shaking = 0;
    s_face_down = 0;
    s_down_since = 0;
    s_last_sample = 0;
    memset(s_hits, 0, sizeof(s_hits));

    for (int i = 0; i < M8_N_BUB; i++) {
        s_bub[i].live = 0;
        set_obj_alpha(s_bub[i].o, 0.0f);
    }
    for (int i = 0; i < M8_N_SPARK; i++) {
        s_spark[i].life = 0;
        set_obj_alpha(s_spark[i].o, 0.0f);
    }

    show_ball();
    update_controls();
    s_st = M8_ST_BOOT;
    s_t0 = now;
    s_last_tick = now;

    app_set_hidden(s_layer, 0);
    app_set_hidden(s_tap_btn, 0);
    app_set_hidden(s_mode_btn, 0);
    app_set_hidden(s_lang_btn, 0);

    if (!s_m8_tm) {
        s_m8_tm = lv_timer_create(on_m8_timer, 20, NULL);
    }
    ESP_LOGI(TAG, "Magic 8-Ball aktiv (IMU=%s, %d Antworten)", s_imu_ok ? "OK" : "AUS", M8_ANSWER_COUNT);
}

static void magic8_app_leave(void) {
    s_active = 0;
    if (s_m8_tm) {
        lv_timer_delete(s_m8_tm);
        s_m8_tm = NULL;
    }

    app_set_hidden(s_layer, 1);
    app_set_hidden(s_tap_btn, 1);
    app_set_hidden(s_mode_btn, 1);
    app_set_hidden(s_lang_btn, 1);

    /* Alle LVGL-Referenzen vor dem Freigeben der PSRAM-Puffer loesen */
    lv_image_set_src(s_window, NULL);
    lv_image_set_src(s_sphere, NULL);
    lv_image_set_src(s_disc8, NULL);
    lv_image_set_src(s_spec, NULL);
    lv_image_set_src(s_die, NULL);
    lv_image_set_src(s_tri, NULL);

    magic8_art_unload();
}

static void magic8_app_side_key(int dir) {
    if (!s_active) {
        return;
    }
    if (dir > 0) {
        trigger_ask(M8_SRC_TAP);
    } else if (dir < 0) {
        cycle_mode();
    }
}

const AppDesc k_magic8_app = {
    .id = "magic8",
    .title_de = "Magic 8-Ball",
    .title_en = "Magic 8-Ball",
    .subtitle_de = "Schuetteln & Fragen",
    .subtitle_en = "Shake & Ask",
    .accent = 0,
    .init = magic8_app_init,
    .enter = magic8_app_enter,
    .leave = magic8_app_leave,
    .on_side_key = magic8_app_side_key,
    .tick = NULL, /* Eigener 20ms-Timer fuer 50Hz-IMU & Fluessigkeits-Physik */
};
