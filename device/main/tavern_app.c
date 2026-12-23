#include "tavern_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "highscores.h"
#include "nvs.h"

#include <stdint.h>
#include <stdio.h>

static const char *TAG = "tavern";
static const char *NVS_NS = "pocket_tavern";

#define TAV_NIGHTS     15
#define TAV_MEAD_COST  8
#define TAV_FOOD_COST  10
#define TAV_BARD_COST  35

typedef enum {
    TAV_ST_PREP = 0,
    TAV_ST_BRAWL = 1,
    TAV_ST_REPORT = 2,
    TAV_ST_DONE = 3,
    TAV_ST_TOP5 = 4
} TavState;

static int s_active = 0;
static TavState s_state = TAV_ST_PREP;
static int s_night = 1;
static int32_t s_gold = 200;
static int32_t s_rep = 10;
static int s_mead = 10;
static int s_food = 8;
static int s_price_tier = 1; /* 0=Guenstig, 1=Fair, 2=Teuer */
static int s_bard = 0;
static uint32_t s_best = 0;
static HsTable s_hs;
static int s_hs_submitted = 0;

static char s_ev_t[48];
static char s_ev_b[192];

static lv_obj_t *s_layer;
static lv_obj_t *s_hdr_lab;
static lv_obj_t *s_stat_lab;
static lv_obj_t *s_price_lab;
static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

static lv_obj_t *s_buy_mead_btn;
static lv_obj_t *s_buy_food_btn;
static lv_obj_t *s_price_btn;
static lv_obj_t *s_bard_btn;
static lv_obj_t *s_open_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_overlay_btn;
static lv_obj_t *s_calm_btn;
static lv_obj_t *s_kick_btn;

static uint32_t rnd_u(uint32_t lo, uint32_t hi) {
    return lo + (esp_random() % (hi - lo + 1u));
}

static uint32_t calc_score(void) {
    int32_t s = s_gold + s_rep * 25;
    return (s > 0) ? (uint32_t)s : 0u;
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

static void hide_all_btns(void) {
    app_set_hidden(s_buy_mead_btn, 1);
    app_set_hidden(s_buy_food_btn, 1);
    app_set_hidden(s_price_btn, 1);
    app_set_hidden(s_bard_btn, 1);
    app_set_hidden(s_open_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
    app_set_hidden(s_calm_btn, 1);
    app_set_hidden(s_kick_btn, 1);
}

static void render_ui(void) {
    if (!s_active) return;
    hide_all_btns();
    char buf[96];
    snprintf(buf, sizeof(buf), app_tr("Nacht %d/%d | %ld g", "Night %d/%d | %ld g"),
             s_night, TAV_NIGHTS, (long)s_gold);
    lv_label_set_text(s_hdr_lab, buf);

    snprintf(buf, sizeof(buf), app_tr("Ruf: %ld | Met: %d | Essen: %d", "Rep: %ld | Mead: %d | Food: %d"),
             (long)s_rep, s_mead, s_food);
    lv_label_set_text(s_stat_lab, buf);

    static const char *const k_pr_de[3] = {"Guenstig", "Fair", "Teuer"};
    static const char *const k_pr_en[3] = {"Cheap", "Fair", "Pricey"};
    snprintf(buf, sizeof(buf), app_tr("Preise: %s", "Prices: %s"),
             app_tr(k_pr_de[s_price_tier], k_pr_en[s_price_tier]));
    lv_label_set_text(s_price_lab, buf);

    int in_prep = (s_state == TAV_ST_PREP);
    int in_ovl = (s_state != TAV_ST_PREP);

    app_set_hidden(s_stat_lab, !in_prep);
    app_set_hidden(s_price_lab, !in_prep);

    if (in_prep) {
        snprintf(buf, sizeof(buf), app_tr("+5 Met (%dg)", "+5 Mead (%dg)"), 5 * TAV_MEAD_COST);
        app_set_btn_text(s_buy_mead_btn, buf);
        app_style_btn(s_buy_mead_btn, (s_gold >= 5 * TAV_MEAD_COST) ? 0 : 3);

        snprintf(buf, sizeof(buf), app_tr("+5 Essen (%dg)", "+5 Food (%dg)"), 5 * TAV_FOOD_COST);
        app_set_btn_text(s_buy_food_btn, buf);
        app_style_btn(s_buy_food_btn, (s_gold >= 5 * TAV_FOOD_COST) ? 0 : 3);

        app_set_btn_text(s_price_btn, app_tr("Preise aendern", "Change Prices"));
        app_style_btn(s_price_btn, 0);

        snprintf(buf, sizeof(buf), s_bard ? app_tr("Barde: JA", "Bard: YES")
                                          : app_tr("Barde (%dg)", "Bard (%dg)"), TAV_BARD_COST);
        app_set_btn_text(s_bard_btn, buf);
        app_style_btn(s_bard_btn, s_bard ? 1 : ((s_gold >= TAV_BARD_COST) ? 0 : 3));

        app_set_btn_text(s_open_btn, app_tr("Nacht oeffnen >", "Open Night >"));
        app_style_btn(s_open_btn, 1);
        app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
        app_set_btn_text(s_top5_btn, "Top 5");

        app_set_hidden(s_buy_mead_btn, 0);
        app_set_hidden(s_buy_food_btn, 0);
        app_set_hidden(s_price_btn, 0);
        app_set_hidden(s_bard_btn, 0);
        app_set_hidden(s_open_btn, 0);
        app_set_hidden(s_reset_btn, 0);
        app_set_hidden(s_top5_btn, 0);
    }

    app_set_hidden(s_overlay_box, !in_ovl);
    if (in_ovl) {
        lv_label_set_text(s_overlay_title, s_ev_t);
        lv_label_set_text(s_overlay_body, s_ev_b);
        if (s_state == TAV_ST_BRAWL) {
            app_set_btn_text(s_calm_btn, app_tr("Schlichten", "Calm"));
            app_set_btn_text(s_kick_btn, app_tr("Rauswerfen", "Kick Out"));
            app_set_hidden(s_calm_btn, 0);
            app_set_hidden(s_kick_btn, 0);
        } else {
            app_set_btn_text(s_overlay_btn,
                             (s_state == TAV_ST_DONE) ? app_tr("NOCHMAL", "AGAIN")
                             : (s_state == TAV_ST_TOP5 ? app_tr("SCHLIESSEN", "CLOSE")
                                                       : app_tr("WEITER", "CONTINUE")));
            app_style_btn(s_overlay_btn, (s_state == TAV_ST_DONE) ? 1 : 0);
            app_set_hidden(s_overlay_btn, 0);
        }
    }
}

static void start_run(void) {
    s_night = 1;
    s_gold = 200;
    s_rep = 10;
    s_mead = 10;
    s_food = 8;
    s_price_tier = 1;
    s_bard = 0;
    s_hs_submitted = 0;
    s_state = TAV_ST_PREP;
    render_ui();
}

static void on_tav_hs_done(const char *name4, void *ud) {
    (void)ud;
    if (!s_active) return;
    uint32_t sc = calc_score();
    hs_insert(&s_hs, name4, sc, (uint16_t)TAV_NIGHTS);
    hs_save(NVS_NS, &s_hs);
    snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("TOP 5 WIRTE", "TOP 5 KEEPERS"));
    hs_format_lines(&s_hs, s_ev_b, sizeof(s_ev_b), " P");
    s_state = TAV_ST_DONE;
    render_ui();
}

static void finish_night(void) {
    uint32_t sc = calc_score();
    if (s_night >= TAV_NIGHTS) {
        if (sc > s_best) s_best = sc;
        nvs_save();
        app_audio_play(APP_SFX_LEVEL_UP);
        if (!s_hs_submitted && hs_qualifies(&s_hs, sc)) {
            s_hs_submitted = 1;
            s_state = TAV_ST_PREP;
            render_ui();
            hide_all_btns();
            char sub[64];
            snprintf(sub, sizeof(sub), app_tr("Punkte: %lu", "Score: %lu"), (unsigned long)sc);
            hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_tav_hs_done, NULL);
            return;
        }
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("15 NAECHTE UM!", "15 NIGHTS DONE!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("Gold: %ld | Ruf: %ld\nScore: %lu | Best: %lu",
                        "Gold: %ld | Rep: %ld\nScore: %lu | Best: %lu"),
                 (long)s_gold, (long)s_rep, (unsigned long)sc, (unsigned long)s_best);
        s_state = TAV_ST_DONE;
        render_ui();
        return;
    }
    s_night++;
    s_bard = 0;
    s_state = TAV_ST_PREP;
    render_ui();
}

static void open_night(void) {
    int guests = 4 + (int)(s_rep / 4) + (int)rnd_u(0u, 4u);
    if (s_price_tier == 0) guests += 3;
    else if (s_price_tier == 2) guests -= 2;
    if (s_bard) guests += 4;
    if (guests < 2) guests = 2;

    int served_m = (guests < s_mead) ? guests : s_mead;
    int food_want = (guests + 1) / 2;
    int served_f = (food_want < s_food) ? food_want : s_food;
    s_mead -= served_m;
    s_food -= served_f;

    int m_price = (s_price_tier == 0) ? 10 : ((s_price_tier == 1) ? 14 : 19);
    int f_price = (s_price_tier == 0) ? 12 : ((s_price_tier == 1) ? 17 : 23);
    int32_t earn = served_m * m_price + served_f * f_price;
    s_gold += earn;

    int32_t rep_d = 0;
    if (s_bard) rep_d += 2;
    if (served_m < guests) rep_d -= 1;
    if (s_price_tier == 0) rep_d += 1;
    else if (s_price_tier == 2) rep_d -= 1;
    s_rep += rep_d;
    if (s_rep < 1) s_rep = 1;

    int roll = (int)rnd_u(0u, 99u);
    if (roll < 26) {
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Schlaegerei!", "Bar Brawl!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("Einnahmen: +%ld g\nBetrunkene raufen!\nWie schlichtest du?",
                        "Earned: +%ld g\nPatrons are brawling!\nHow do you act?"),
                 (long)earn);
        app_audio_play(APP_SFX_KAISER_BAD);
        s_state = TAV_ST_BRAWL;
        render_ui();
        return;
    } else if (roll < 44) {
        int32_t tip = (int32_t)rnd_u(25u, 65u);
        s_gold += tip;
        s_rep += 2;
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Adelsbesuch!", "Noble Visit!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("Gaeste: %d | +%ld g\nTrinkgeld: +%ld g (+2 Ruf)",
                        "Guests: %d | +%ld g\nNoble tip: +%ld g (+2 Rep)"),
                 guests, (long)earn, (long)tip);
        app_audio_play(APP_SFX_COINS);
    } else {
        snprintf(s_ev_t, sizeof(s_ev_t), app_tr("Nacht %d", "Night %d"), s_night);
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("Gaeste: %d\nEinnahmen: +%ld g\nRuf: %+ld",
                        "Guests: %d\nEarned: +%ld g\nRep: %+ld"),
                 guests, (long)earn, (long)rep_d);
        app_audio_play(APP_SFX_COINS);
    }
    s_state = TAV_ST_REPORT;
    render_ui();
}

static void on_buy_mead(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != TAV_ST_PREP) return;
    if (s_gold >= 5 * TAV_MEAD_COST) {
        s_gold -= 5 * TAV_MEAD_COST;
        s_mead += 5;
        app_audio_play(APP_SFX_COINS);
        render_ui();
    }
}

static void on_buy_food(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != TAV_ST_PREP) return;
    if (s_gold >= 5 * TAV_FOOD_COST) {
        s_gold -= 5 * TAV_FOOD_COST;
        s_food += 5;
        app_audio_play(APP_SFX_COINS);
        render_ui();
    }
}

static void on_price_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != TAV_ST_PREP) return;
    s_price_tier = (s_price_tier + 1) % 3;
    app_audio_play(APP_SFX_CLICK);
    render_ui();
}

static void on_bard_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != TAV_ST_PREP) return;
    if (!s_bard && s_gold >= TAV_BARD_COST) {
        s_gold -= TAV_BARD_COST;
        s_bard = 1;
        app_audio_play(APP_SFX_POTION);
        render_ui();
    }
}

static void on_open_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != TAV_ST_PREP) return;
    open_night();
}

static void on_brawl_choice(lv_event_t *e) {
    if (!s_active || s_state != TAV_ST_BRAWL) return;
    int calm = (int)(intptr_t)lv_event_get_user_data(e);
    if (calm) {
        int32_t fee = (s_gold >= 20) ? 20 : s_gold;
        s_gold -= fee;
        s_rep += 2;
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Befriedet!", "Calmed!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("Gratis-Met verteilt:\n-%ld g | +2 Ruf", "Free round served:\n-%ld g | +2 Rep"),
                 (long)fee);
        app_audio_play(APP_SFX_CLICK);
    } else {
        if ((int)rnd_u(0u, 1u) == 0) {
            s_rep += 1;
            snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Ruhe!", "Order Restored!"));
            snprintf(s_ev_b, sizeof(s_ev_b), "%s", app_tr("Respekt steigt: +1 Ruf", "Respect rises: +1 Rep"));
            app_audio_play(APP_SFX_BLOCK);
        } else {
            int32_t dmg = (s_gold >= 30) ? 30 : s_gold;
            s_gold -= dmg;
            s_rep = (s_rep > 2) ? (s_rep - 2) : 1;
            snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Bruch!", "Tables Smashed!"));
            snprintf(s_ev_b, sizeof(s_ev_b),
                     app_tr("Schaden: -%ld g | -2 Ruf", "Damage: -%ld g | -2 Rep"), (long)dmg);
            app_audio_play(APP_SFX_HIT);
        }
    }
    s_state = TAV_ST_REPORT;
    render_ui();
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != TAV_ST_PREP) return;
    app_audio_play(APP_SFX_CLICK);
    start_run();
}

static void on_top5_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != TAV_ST_PREP) return;
    app_audio_play(APP_SFX_CLICK);
    snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("TOP 5 WIRTE", "TOP 5 KEEPERS"));
    hs_format_lines(&s_hs, s_ev_b, sizeof(s_ev_b), " P");
    s_state = TAV_ST_TOP5;
    render_ui();
}

static void on_overlay_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    if (s_state == TAV_ST_REPORT) finish_night();
    else if (s_state == TAV_ST_TOP5) {
        s_state = TAV_ST_PREP;
        render_ui();
    } else start_run();
}

static void tavern_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(24, 15, 10), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *hc = app_make_chip(s_layer, 1);
    lv_obj_set_size(hc, 240, 24);
    lv_obj_set_style_pad_all(hc, 0, 0);
    lv_obj_align(hc, LV_ALIGN_TOP_MID, 0, 48);
    s_hdr_lab = lv_label_create(hc);
    lv_obj_set_style_text_font(s_hdr_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hdr_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_center(s_hdr_lab);

    s_stat_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_stat_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_stat_lab, lv_color_make(244, 228, 198), 0);
    lv_obj_align(s_stat_lab, LV_ALIGN_TOP_MID, 0, 88);

    s_price_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_price_lab, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_price_lab, lv_color_make(255, 212, 118), 0);
    lv_obj_align(s_price_lab, LV_ALIGN_TOP_MID, 0, 118);

    s_buy_mead_btn = app_make_btn(ctx->scr, "+5 Met", on_buy_mead, NULL);
    lv_obj_set_size(s_buy_mead_btn, 142, 42);
    lv_obj_align(s_buy_mead_btn, LV_ALIGN_TOP_MID, -76, 158);
    lv_obj_set_ext_click_area(s_buy_mead_btn, 6);

    s_buy_food_btn = app_make_btn(ctx->scr, "+5 Essen", on_buy_food, NULL);
    lv_obj_set_size(s_buy_food_btn, 142, 42);
    lv_obj_align(s_buy_food_btn, LV_ALIGN_TOP_MID, 76, 158);
    lv_obj_set_ext_click_area(s_buy_food_btn, 6);

    s_price_btn = app_make_btn(ctx->scr, "Preise", on_price_btn, NULL);
    lv_obj_set_size(s_price_btn, 142, 42);
    lv_obj_align(s_price_btn, LV_ALIGN_TOP_MID, -76, 214);
    lv_obj_set_ext_click_area(s_price_btn, 6);

    s_bard_btn = app_make_btn(ctx->scr, "Barde", on_bard_btn, NULL);
    lv_obj_set_size(s_bard_btn, 142, 42);
    lv_obj_align(s_bard_btn, LV_ALIGN_TOP_MID, 76, 214);
    lv_obj_set_ext_click_area(s_bard_btn, 6);

    s_open_btn = app_make_btn(ctx->scr, "Nacht oeffnen >", on_open_btn, NULL);
    lv_obj_set_size(s_open_btn, 214, 44);
    lv_obj_align(s_open_btn, LV_ALIGN_TOP_MID, 0, 286);
    lv_obj_set_ext_click_area(s_open_btn, 10);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 92, 34);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, -56, 362);
    lv_obj_set_ext_click_area(s_reset_btn, 10);

    s_top5_btn = app_make_btn(ctx->scr, "Top 5", on_top5_btn, NULL);
    lv_obj_set_size(s_top5_btn, 92, 34);
    lv_obj_align(s_top5_btn, LV_ALIGN_TOP_MID, 56, 362);
    lv_obj_set_ext_click_area(s_top5_btn, 10);

    s_overlay_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_overlay_box, 294, 174);
    lv_obj_align(s_overlay_box, LV_ALIGN_TOP_MID, 0, 148);
    lv_obj_set_style_bg_color(s_overlay_box, lv_color_make(22, 14, 10), 0);
    lv_obj_set_style_bg_opa(s_overlay_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_overlay_box, 16, 0);
    lv_obj_set_style_border_color(s_overlay_box, lv_color_make(228, 186, 102), 0);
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

    s_overlay_btn = app_make_btn(ctx->scr, "WEITER", on_overlay_btn, NULL);
    lv_obj_set_size(s_overlay_btn, 196, 44);
    lv_obj_align(s_overlay_btn, LV_ALIGN_TOP_MID, 0, 294);
    lv_obj_set_ext_click_area(s_overlay_btn, 12);

    s_calm_btn = app_make_btn(ctx->scr, "Schlichten", on_brawl_choice, (void *)(intptr_t)1);
    lv_obj_set_size(s_calm_btn, 128, 42);
    lv_obj_align(s_calm_btn, LV_ALIGN_TOP_MID, -68, 294);
    lv_obj_set_ext_click_area(s_calm_btn, 8);

    s_kick_btn = app_make_btn(ctx->scr, "Rauswerfen", on_brawl_choice, (void *)(intptr_t)0);
    app_style_btn(s_kick_btn, 2);
    lv_obj_set_size(s_kick_btn, 128, 42);
    lv_obj_align(s_kick_btn, LV_ALIGN_TOP_MID, 68, 294);
    lv_obj_set_ext_click_area(s_kick_btn, 8);

    hide_all_btns();
}

static void tavern_enter(void) {
    s_active = 1;
    nvs_load();
    app_set_hidden(s_layer, 0);
    start_run();
    ESP_LOGI(TAG, "Tavernen-Wirt aktiv (Best=%lu)", (unsigned long)s_best);
}

static void tavern_leave(void) {
    s_active = 0;
    hs_picker_close();
    app_set_hidden(s_layer, 1);
    hide_all_btns();
}

const AppDesc k_tavern_app = {
    .id = "tavern",
    .title_de = "Tavernen-Wirt",
    .title_en = "Tavern Keeper",
    .subtitle_de = "15 Naechte Gasthaus",
    .subtitle_en = "15-Night Inn Sim",
    .accent = 0,
    .init = tavern_init,
    .enter = tavern_enter,
    .leave = tavern_leave,
    .on_side_key = NULL,
    .tick = NULL,
};
