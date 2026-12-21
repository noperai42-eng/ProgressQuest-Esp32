#include "dice_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "art.h"
#include "esp_random.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DICE_TYPE_COUNT 7
#define DICE_MAX_COUNT 4
#define DICE_HIST_MAX 4

typedef struct {
    int count;
    int sides;
    int sum;
    int crit; /* +1 = Nat 20, -1 = Nat 1, 0 = normal */
} DiceHistEntry;

static const int k_die_sides[DICE_TYPE_COUNT] = {4, 6, 8, 10, 12, 20, 100};
static const char *const k_die_de[DICE_TYPE_COUNT] = {
    "W4", "W6", "W8", "W10", "W12", "W20", "W100"
};
static const char *const k_die_en[DICE_TYPE_COUNT] = {
    "d4", "d6", "d8", "d10", "d12", "d20", "d100"
};

static int s_active = 0;
static int s_die_idx = 5;  /* Standard: W20 / d20 */
static int s_count = 1;    /* Standard: 1 Wuerfel (1..4) */
static int s_anim_steps = 0;
static int s_fx_ticks = 0;

static int s_have_result = 0;
static int s_last_rolls[DICE_MAX_COUNT];
static int s_last_count = 1;
static int s_last_sides = 20;
static int s_last_sum = 0;
static int s_last_nat20 = 0;
static int s_last_nat1 = 0;

static DiceHistEntry s_hist[DICE_HIST_MAX];
static int s_hist_len = 0;

/* UI-Elemente */
static lv_obj_t *s_layer;
static lv_obj_t *s_bg;
static lv_obj_t *s_fx;
static lv_obj_t *s_title_chip;
static lv_obj_t *s_title_lab;
static lv_obj_t *s_res_box;
static lv_obj_t *s_res_tag;
static lv_obj_t *s_res_num;
static lv_obj_t *s_res_detail;
static lv_obj_t *s_hist_chip;
static lv_obj_t *s_hist_lab;

/* Touch-Buttons direkt auf dem Root-Screen */
static lv_obj_t *s_die_btn[DICE_TYPE_COUNT];
static lv_obj_t *s_cnt_btn[DICE_MAX_COUNT];
static lv_obj_t *s_roll_btn;

static char die_prefix(void) {
    return app_lang_is_en() ? 'd' : 'W';
}

static int roll_one(int sides) {
    return 1 + (int)(esp_random() % (uint32_t)sides);
}

static void push_history(int count, int sides, int sum, int crit) {
    int move = (s_hist_len < DICE_HIST_MAX) ? s_hist_len : (DICE_HIST_MAX - 1);
    for (int i = move; i > 0; i--) {
        s_hist[i] = s_hist[i - 1];
    }
    s_hist[0].count = count;
    s_hist[0].sides = sides;
    s_hist[0].sum = sum;
    s_hist[0].crit = crit;
    if (s_hist_len < DICE_HIST_MAX) {
        s_hist_len++;
    }
}

static void format_roll_breakdown(const int *rolls, int count, char *out, size_t n) {
    size_t pos = 0;
    pos += (size_t)snprintf(out + pos, n - pos, "[ ");
    for (int i = 0; i < count && pos < n; i++) {
        pos += (size_t)snprintf(out + pos, n - pos, "%s%d", (i > 0) ? " + " : "", rolls[i]);
    }
    if (pos < n) {
        snprintf(out + pos, n - pos, " ]");
    }
}

static void apply_result_card_style(int mode) {
    /* mode: 0=Normal, 1=Wuerfelt, 2=Nat20 Gold, 3=Nat1 Rot */
    lv_color_t bg = lv_color_make(12, 10, 16);
    lv_color_t bd = lv_color_make(190, 160, 96);
    lv_color_t num_c = lv_color_make(255, 246, 224);
    lv_color_t tag_c = lv_color_make(225, 206, 162);

    if (mode == 1) {
        bg = lv_color_make(22, 18, 28);
        bd = lv_color_make(235, 195, 110);
        num_c = lv_color_make(245, 226, 172);
    } else if (mode == 2) {
        bg = lv_color_make(48, 36, 12);
        bd = lv_color_make(255, 215, 70);
        num_c = lv_color_make(255, 220, 76);
        tag_c = lv_color_make(255, 228, 120);
    } else if (mode == 3) {
        bg = lv_color_make(50, 14, 16);
        bd = lv_color_make(245, 72, 72);
        num_c = lv_color_make(255, 92, 92);
        tag_c = lv_color_make(255, 140, 132);
    }

    lv_obj_set_style_bg_color(s_res_box, bg, 0);
    lv_obj_set_style_border_color(s_res_box, bd, 0);
    lv_obj_set_style_text_color(s_res_num, num_c, 0);
    lv_obj_set_style_text_color(s_res_tag, tag_c, 0);
}

static void render_history(void) {
    if (s_hist_len == 0) {
        lv_label_set_text(s_hist_lab,
                          app_tr("Verlauf: noch keine Wuerfe", "History: no rolls yet"));
        return;
    }
    char p = die_prefix();
    char buf[128];
    size_t pos = 0;
    for (int i = 0; i < s_hist_len && pos < sizeof(buf); i++) {
        const DiceHistEntry *h = &s_hist[i];
        const char *mark = (h->crit > 0) ? "!" : (h->crit < 0 ? "*" : "");
        if (h->count > 1) {
            pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, "%s%d%c%d:%d%s",
                                    (i > 0) ? "  " : "", h->count, p, h->sides, h->sum, mark);
        } else {
            pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, "%s%c%d:%d%s",
                                    (i > 0) ? "  " : "", p, h->sides, h->sum, mark);
        }
    }
    lv_label_set_text(s_hist_lab, buf);
}

static void render_selectors(void) {
    lv_label_set_text(s_title_lab, app_tr("WUERFEL-BEUTEL", "DICE BAG"));
    for (int i = 0; i < DICE_TYPE_COUNT; i++) {
        app_set_btn_text(s_die_btn[i], app_tr(k_die_de[i], k_die_en[i]));
        app_style_btn(s_die_btn[i], (i == s_die_idx) ? 1 : 0);
    }
    for (int i = 0; i < DICE_MAX_COUNT; i++) {
        app_style_btn(s_cnt_btn[i], (i + 1 == s_count) ? 1 : 0);
    }
    app_set_btn_text(s_roll_btn, app_tr("WUERFELN", "ROLL"));
    app_style_btn(s_roll_btn, s_anim_steps > 0 ? 0 : 1);
}

static void render_idle_or_result(void) {
    char tag[48];
    char num[16];
    char det[64];
    char p = die_prefix();

    if (!s_have_result) {
        apply_result_card_style(0);
        snprintf(tag, sizeof(tag),
                 app_tr("%d%c%d bereit", "%d%c%d ready"),
                 s_count, p, k_die_sides[s_die_idx]);
        lv_label_set_text(s_res_tag, tag);
        lv_label_set_text(s_res_num, "--");
        lv_label_set_text(s_res_detail,
                          app_tr("Tippe WUERFELN oder PWR", "Tap ROLL or press PWR"));
        return;
    }

    int mode = 0;
    if (s_last_sides == 20 && s_last_nat20 && s_last_nat1) {
        mode = 2;
        snprintf(tag, sizeof(tag), "%d%c20 - NAT 20 & NAT 1!", s_last_count, p);
    } else if (s_last_sides == 20 && s_last_nat20) {
        mode = 2;
        snprintf(tag, sizeof(tag),
                 app_tr("%d%c20 - NAT 20 KRIT!", "%d%c20 - NAT 20 CRIT!"),
                 s_last_count, p);
    } else if (s_last_sides == 20 && s_last_nat1) {
        mode = 3;
        snprintf(tag, sizeof(tag),
                 app_tr("%d%c20 - NAT 1 PATZER!", "%d%c20 - NAT 1 FUMBLE!"),
                 s_last_count, p);
    } else {
        snprintf(tag, sizeof(tag),
                 app_tr("%d%c%d Ergebnis", "%d%c%d Result"),
                 s_last_count, p, s_last_sides);
    }
    apply_result_card_style(mode);

    snprintf(num, sizeof(num), "%d", s_last_sum);
    lv_label_set_text(s_res_tag, tag);
    lv_label_set_text(s_res_num, num);

    if (s_last_count > 1) {
        format_roll_breakdown(s_last_rolls, s_last_count, det, sizeof(det));
        lv_label_set_text(s_res_detail, det);
    } else if (s_last_sides == 20 && s_last_nat20) {
        lv_label_set_text(s_res_detail,
                          app_tr("Kritischer Erfolg!", "Critical Success!"));
    } else if (s_last_sides == 20 && s_last_nat1) {
        lv_label_set_text(s_res_detail,
                          app_tr("Kritischer Fehlschlag!", "Critical Fumble!"));
    } else {
        snprintf(det, sizeof(det),
                 app_tr("Einzelwurf 1..%d", "Single roll 1..%d"), s_last_sides);
        lv_label_set_text(s_res_detail, det);
    }
}

static void render_rolling_frame(void) {
    int sides = k_die_sides[s_die_idx];
    int preview[DICE_MAX_COUNT];
    int sum = 0;
    for (int i = 0; i < s_count; i++) {
        preview[i] = roll_one(sides);
        sum += preview[i];
    }

    char tag[48];
    char num[16];
    char det[64];
    apply_result_card_style(1);
    snprintf(tag, sizeof(tag),
             app_tr("Wuerfelt %d%c%d...", "Rolling %d%c%d..."),
             s_count, die_prefix(), sides);
    snprintf(num, sizeof(num), "%d", sum);
    lv_label_set_text(s_res_tag, tag);
    lv_label_set_text(s_res_num, num);
    if (s_count > 1) {
        format_roll_breakdown(preview, s_count, det, sizeof(det));
        lv_label_set_text(s_res_detail, det);
    } else {
        lv_label_set_text(s_res_detail, "...");
    }
}

static void finish_roll(void) {
    int sides = k_die_sides[s_die_idx];
    int sum = 0;
    int nat20 = 0;
    int nat1 = 0;

    for (int i = 0; i < s_count; i++) {
        int v = roll_one(sides);
        s_last_rolls[i] = v;
        sum += v;
        if (sides == 20 && v == 20) {
            nat20 = 1;
        }
        if (sides == 20 && v == 1) {
            nat1 = 1;
        }
    }

    s_have_result = 1;
    s_last_count = s_count;
    s_last_sides = sides;
    s_last_sum = sum;
    s_last_nat20 = nat20;
    s_last_nat1 = nat1;

    int crit = nat20 ? 1 : (nat1 ? -1 : 0);
    push_history(s_count, sides, sum, crit);

    if (nat20) {
        app_audio_play(APP_SFX_NAT20);
        if (s_fx && tami_art_fx_spark()) {
            lv_image_set_src(s_fx, tami_art_fx_spark());
            lv_obj_align(s_fx, LV_ALIGN_CENTER, 0, 18);
            lv_obj_set_style_opa(s_fx, LV_OPA_COVER, 0);
            lv_obj_set_hidden(s_fx, false);
            s_fx_ticks = 6;
        }
    } else if (nat1) {
        app_audio_play(APP_SFX_NAT1);
    }

    render_selectors();
    render_idle_or_result();
    render_history();
}

static void start_roll(void) {
    s_anim_steps = 6;
    app_audio_play(APP_SFX_DICE_ROLL);
    render_selectors();
    render_rolling_frame();
}

static void hide_all_buttons(void) {
    for (int i = 0; i < DICE_TYPE_COUNT; i++) {
        app_set_hidden(s_die_btn[i], 1);
    }
    for (int i = 0; i < DICE_MAX_COUNT; i++) {
        app_set_hidden(s_cnt_btn[i], 1);
    }
    app_set_hidden(s_roll_btn, 1);
}

static void show_all_buttons(void) {
    for (int i = 0; i < DICE_TYPE_COUNT; i++) {
        app_set_hidden(s_die_btn[i], 0);
    }
    for (int i = 0; i < DICE_MAX_COUNT; i++) {
        app_set_hidden(s_cnt_btn[i], 0);
    }
    app_set_hidden(s_roll_btn, 0);
}

/* ============================================================================
 * TOUCH-CALLBACKS (alle ueber LV_EVENT_PRESSED)
 * ========================================================================== */

static void on_die_pick(lv_event_t *e) {
    if (!s_active) {
        return;
    }
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx >= 0 && idx < DICE_TYPE_COUNT) {
        app_audio_play(APP_SFX_CLICK);
        s_die_idx = idx;
        if (s_anim_steps == 0) {
            render_selectors();
            if (!s_have_result) {
                render_idle_or_result();
            }
        }
    }
}

static void on_cnt_pick(lv_event_t *e) {
    if (!s_active) {
        return;
    }
    int cnt = (int)(intptr_t)lv_event_get_user_data(e);
    if (cnt >= 1 && cnt <= DICE_MAX_COUNT) {
        app_audio_play(APP_SFX_CLICK);
        s_count = cnt;
        if (s_anim_steps == 0) {
            render_selectors();
            if (!s_have_result) {
                render_idle_or_result();
            }
        }
    }
}

static void on_roll_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    start_roll();
}

/* ============================================================================
 * APP-LIFECYCLE (AppDesc)
 * ========================================================================== */

static void dice_app_init(const AppHostCtx *ctx) {
    s_active = 0;
    s_die_idx = 5;
    s_count = 1;
    s_anim_steps = 0;
    s_fx_ticks = 0;
    s_have_result = 0;
    s_hist_len = 0;

    s_layer = app_make_layer(ctx->disc);

    s_bg = lv_image_create(s_layer);
    lv_obj_center(s_bg);
    lv_obj_set_clickable(s_bg, false);
    app_set_img(s_bg, tami_art_portal_void(), 1);

    s_title_chip = app_make_chip(s_layer, 0);
    lv_obj_align(s_title_chip, LV_ALIGN_TOP_MID, 0, 46);
    s_title_lab = lv_label_create(s_title_chip);
    lv_obj_set_style_text_color(s_title_lab, lv_color_make(255, 232, 168), 0);
    lv_obj_set_style_text_font(s_title_lab, &lv_font_montserrat_16, 0);
    lv_obj_center(s_title_lab);

    s_res_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_res_box, 320, 108);
    lv_obj_align(s_res_box, LV_ALIGN_TOP_MID, 0, 198);
    lv_obj_set_style_bg_opa(s_res_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_res_box, 16, 0);
    lv_obj_set_style_border_width(s_res_box, 2, 0);
    lv_obj_set_style_pad_all(s_res_box, 6, 0);
    lv_obj_set_scrollable(s_res_box, false);
    lv_obj_set_clickable(s_res_box, false);

    s_res_tag = lv_label_create(s_res_box);
    lv_obj_set_style_text_font(s_res_tag, &lv_font_montserrat_14, 0);
    lv_obj_align(s_res_tag, LV_ALIGN_TOP_MID, 0, 0);

    s_res_num = lv_label_create(s_res_box);
    lv_obj_set_style_text_font(s_res_num, &lv_font_montserrat_32, 0);
    lv_obj_align(s_res_num, LV_ALIGN_CENTER, 0, 2);

    s_res_detail = lv_label_create(s_res_box);
    lv_obj_set_style_text_color(s_res_detail, lv_color_make(220, 210, 190), 0);
    lv_obj_set_style_text_font(s_res_detail, &lv_font_montserrat_14, 0);
    lv_obj_align(s_res_detail, LV_ALIGN_BOTTOM_MID, 0, 0);

    s_fx = lv_image_create(s_layer);
    lv_obj_set_clickable(s_fx, false);
    lv_obj_set_hidden(s_fx, true);

    s_hist_chip = app_make_chip(s_layer, 0);
    lv_obj_set_width(s_hist_chip, 326);
    lv_obj_align(s_hist_chip, LV_ALIGN_TOP_MID, 0, 312);
    s_hist_lab = lv_label_create(s_hist_chip);
    lv_obj_set_width(s_hist_lab, 304);
    lv_label_set_long_mode(s_hist_lab, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(s_hist_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_hist_lab, lv_color_make(210, 198, 174), 0);
    lv_obj_set_style_text_font(s_hist_lab, &lv_font_montserrat_14, 0);
    lv_obj_center(s_hist_lab);

    static const int dx[DICE_TYPE_COUNT] = {-108, -36, 36, 108, -86, 0, 86};
    static const int dy[DICE_TYPE_COUNT] = {80, 80, 80, 80, 120, 120, 120};
    static const int dw[DICE_TYPE_COUNT] = {66, 66, 66, 66, 78, 78, 78};
    for (int i = 0; i < DICE_TYPE_COUNT; i++) {
        s_die_btn[i] = app_make_btn(ctx->scr, k_die_de[i], on_die_pick, (void *)(intptr_t)i);
        lv_obj_set_size(s_die_btn[i], dw[i], 34);
        lv_obj_align(s_die_btn[i], LV_ALIGN_TOP_MID, dx[i], dy[i]);
        lv_obj_set_ext_click_area(s_die_btn[i], 4);
        lv_obj_t *lab = lv_obj_get_child(s_die_btn[i], 0);
        if (lab) {
            lv_obj_set_style_text_font(lab, &lv_font_montserrat_14, 0);
        }
    }

    static const int cx[DICE_MAX_COUNT] = {-96, -32, 32, 96};
    static const char *const clab[DICE_MAX_COUNT] = {"1x", "2x", "3x", "4x"};
    for (int i = 0; i < DICE_MAX_COUNT; i++) {
        s_cnt_btn[i] = app_make_btn(ctx->scr, clab[i], on_cnt_pick, (void *)(intptr_t)(i + 1));
        lv_obj_set_size(s_cnt_btn[i], 58, 30);
        lv_obj_align(s_cnt_btn[i], LV_ALIGN_TOP_MID, cx[i], 160);
        lv_obj_set_ext_click_area(s_cnt_btn[i], 4);
        lv_obj_t *lab = lv_obj_get_child(s_cnt_btn[i], 0);
        if (lab) {
            lv_obj_set_style_text_font(lab, &lv_font_montserrat_14, 0);
        }
    }

    s_roll_btn = app_make_btn(ctx->scr, "WUERFELN", on_roll_btn, NULL);
    lv_obj_set_size(s_roll_btn, 214, 56);
    lv_obj_align(s_roll_btn, LV_ALIGN_TOP_MID, 0, 350);
    lv_obj_set_ext_click_area(s_roll_btn, 16);
    lv_obj_t *rlab = lv_obj_get_child(s_roll_btn, 0);
    if (rlab) {
        lv_obj_set_style_text_font(rlab, &lv_font_montserrat_20, 0);
    }

    hide_all_buttons();
}

static void dice_app_enter(void) {
    s_active = 1;
    app_set_hidden(s_layer, 0);
    show_all_buttons();
    render_selectors();
    render_idle_or_result();
    render_history();
}

static void dice_app_leave(void) {
    s_active = 0;
    s_anim_steps = 0;
    s_fx_ticks = 0;
    app_set_hidden(s_fx, 1);
    app_set_hidden(s_layer, 1);
    hide_all_buttons();
}

static void dice_app_side_key(int dir) {
    if (!s_active) {
        return;
    }
    if (dir > 0) {
        start_roll();
    } else if (dir < 0 && s_anim_steps == 0) {
        s_die_idx = (s_die_idx + 1) % DICE_TYPE_COUNT;
        render_selectors();
        if (!s_have_result) {
            render_idle_or_result();
        }
    }
}

static void dice_app_tick(void) {
    if (!s_active) {
        return;
    }
    if (s_anim_steps > 0) {
        s_anim_steps--;
        if (s_anim_steps > 0) {
            render_rolling_frame();
        } else {
            finish_roll();
        }
    }
    if (s_fx_ticks > 0) {
        lv_obj_set_style_opa(s_fx, (lv_opa_t)(s_fx_ticks * 42), 0);
        s_fx_ticks--;
        if (s_fx_ticks == 0) {
            lv_obj_set_hidden(s_fx, true);
        }
    }
}

const AppDesc k_dice_app = {
    .id = "dice",
    .title_de = "Wuerfel-Beutel",
    .title_en = "Dice Bag",
    .subtitle_de = "W4 bis W100 + Verlauf",
    .subtitle_en = "d4 to d100 + History",
    .accent = 0,
    .init = dice_app_init,
    .enter = dice_app_enter,
    .leave = dice_app_leave,
    .on_side_key = dice_app_side_key,
    .tick = dice_app_tick,
};
