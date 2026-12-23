#include "caravan_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "highscores.h"
#include "nvs.h"

#include <stdint.h>
#include <stdio.h>

static const char *TAG = "caravan";
static const char *NVS_NS = "pocket_carav";

#define CARAV_DAYS   20
#define CARAV_CITIES 5
#define CARAV_GOODS  4
#define CARAV_CAP    20

typedef enum {
    CRV_ST_MARKET = 0,
    CRV_ST_TRAVEL = 1,
    CRV_ST_EVENT = 2,
    CRV_ST_DONE = 3,
    CRV_ST_TOP5 = 4
} CrvState;

static const char *const k_city_de[CARAV_CITIES] = {
    "Goldhafen", "Eisenfels", "Nebelwald", "Sandkrone", "Runenburg"
};
static const char *const k_city_en[CARAV_CITIES] = {
    "Goldport", "Ironcrag", "Mistwood", "Sandcrown", "Runehold"
};
static const char *const k_good_de[CARAV_GOODS] = {
    "Gewuerz", "Eisen", "Trank", "Relikt"
};
static const char *const k_good_en[CARAV_GOODS] = {
    "Spices", "Iron", "Potion", "Relic"
};
static const uint16_t k_base_price[CARAV_GOODS] = {24, 42, 75, 130};
/* Stadt-Multiplikator in % (niedrig = guenstig kaufen, hoch = teuer verkaufen) */
static const uint8_t k_city_mod[CARAV_CITIES][CARAV_GOODS] = {
    {80,  110, 105, 115},
    {115, 72,  110, 105},
    {105, 115, 74,  110},
    {74,  105, 120, 120},
    {120, 115, 110, 72},
};

static int s_active = 0;
static CrvState s_state = CRV_ST_MARKET;
static int s_day = 1;
static int s_city = 0;
static int32_t s_gold = 300;
static uint32_t s_best = 0;
static uint16_t s_inv[CARAV_GOODS];
static uint16_t s_price[CARAV_GOODS];
static HsTable s_hs;
static int s_hs_submitted = 0;

static char s_ev_t[48];
static char s_ev_b[192];

static lv_obj_t *s_layer;
static lv_obj_t *s_hdr_lab;
static lv_obj_t *s_sub_lab;
static lv_obj_t *s_row_lab[CARAV_GOODS];
static lv_obj_t *s_overlay_box;
static lv_obj_t *s_overlay_title;
static lv_obj_t *s_overlay_body;

static lv_obj_t *s_sell_btn[CARAV_GOODS];
static lv_obj_t *s_buy_btn[CARAV_GOODS];
static lv_obj_t *s_city_btn[CARAV_CITIES];
static lv_obj_t *s_travel_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_reset_btn;
static lv_obj_t *s_overlay_btn;

static uint32_t rnd_u(uint32_t lo, uint32_t hi) {
    return lo + (esp_random() % (hi - lo + 1u));
}

static int cargo_used(void) {
    int n = 0;
    for (int i = 0; i < CARAV_GOODS; i++) n += (int)s_inv[i];
    return n;
}

static void roll_prices(int city) {
    for (int i = 0; i < CARAV_GOODS; i++) {
        uint32_t swing = rnd_u(78u, 128u);
        uint32_t p = (uint32_t)k_base_price[i] * (uint32_t)k_city_mod[city][i] * swing / 10000u;
        if (p < 8u) p = 8u;
        s_price[i] = (uint16_t)p;
    }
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
    for (int i = 0; i < CARAV_GOODS; i++) {
        app_set_hidden(s_sell_btn[i], 1);
        app_set_hidden(s_buy_btn[i], 1);
    }
    for (int i = 0; i < CARAV_CITIES; i++) app_set_hidden(s_city_btn[i], 1);
    app_set_hidden(s_travel_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_reset_btn, 1);
    app_set_hidden(s_overlay_btn, 1);
}

static void render_ui(void) {
    if (!s_active) return;
    hide_all_btns();
    char buf[96];
    snprintf(buf, sizeof(buf), app_tr("Tag %d/%d | %ld g", "Day %d/%d | %ld g"),
             s_day, CARAV_DAYS, (long)s_gold);
    lv_label_set_text(s_hdr_lab, buf);
    snprintf(buf, sizeof(buf), "%s  |  %s %d/%d",
             app_tr(k_city_de[s_city], k_city_en[s_city]),
             app_tr("Last", "Bag"), cargo_used(), CARAV_CAP);
    lv_label_set_text(s_sub_lab, buf);

    int show_mkt = (s_state == CRV_ST_MARKET);
    int show_trv = (s_state == CRV_ST_TRAVEL);
    int show_ovl = (s_state == CRV_ST_EVENT || s_state == CRV_ST_DONE || s_state == CRV_ST_TOP5);

    for (int i = 0; i < CARAV_GOODS; i++) {
        app_set_hidden(s_row_lab[i], !show_mkt);
        app_set_hidden(s_sell_btn[i], !show_mkt);
        app_set_hidden(s_buy_btn[i], !show_mkt);
        if (show_mkt) {
            snprintf(buf, sizeof(buf), "%s\n%ug (%u)",
                     app_tr(k_good_de[i], k_good_en[i]),
                     (unsigned)s_price[i], (unsigned)s_inv[i]);
            lv_label_set_text(s_row_lab[i], buf);
            app_style_btn(s_sell_btn[i], (s_inv[i] > 0) ? 0 : 3);
            app_style_btn(s_buy_btn[i], (s_gold >= s_price[i] && cargo_used() < CARAV_CAP) ? 0 : 3);
        }
    }

    if (show_mkt) {
        app_set_hidden(s_travel_btn, 0);
        app_set_hidden(s_top5_btn, 0);
        app_set_hidden(s_reset_btn, 0);
        app_set_btn_text(s_travel_btn, app_tr("Reisen >", "Travel >"));
        app_style_btn(s_travel_btn, 1);
        app_set_btn_text(s_top5_btn, "Top 5");
        app_set_btn_text(s_reset_btn, app_tr("Neu", "Reset"));
    }

    if (show_trv) {
        for (int i = 0; i < CARAV_CITIES; i++) {
            app_set_hidden(s_city_btn[i], 0);
            app_set_btn_text(s_city_btn[i], app_tr(k_city_de[i], k_city_en[i]));
            app_style_btn(s_city_btn[i], (i == s_city) ? 3 : 0);
        }
        app_set_hidden(s_reset_btn, 0);
        app_set_btn_text(s_reset_btn, app_tr("Zurueck", "Back"));
    }

    app_set_hidden(s_overlay_box, !show_ovl);
    app_set_hidden(s_overlay_btn, !show_ovl);
    if (show_ovl) {
        lv_label_set_text(s_overlay_title, s_ev_t);
        lv_label_set_text(s_overlay_body, s_ev_b);
        app_set_btn_text(s_overlay_btn,
                         (s_state == CRV_ST_DONE) ? app_tr("NOCHMAL", "AGAIN")
                         : (s_state == CRV_ST_TOP5 ? app_tr("SCHLIESSEN", "CLOSE")
                                                   : app_tr("WEITER", "CONTINUE")));
        app_style_btn(s_overlay_btn, (s_state == CRV_ST_DONE) ? 1 : 0);
    }
}

static void start_run(void) {
    s_day = 1;
    s_city = 0;
    s_gold = 300;
    s_hs_submitted = 0;
    for (int i = 0; i < CARAV_GOODS; i++) s_inv[i] = 0;
    roll_prices(s_city);
    s_state = CRV_ST_MARKET;
    render_ui();
}

static void on_carav_hs_done(const char *name4, void *ud) {
    (void)ud;
    if (!s_active) return;
    hs_insert(&s_hs, name4, (uint32_t)s_gold, (uint16_t)CARAV_DAYS);
    hs_save(NVS_NS, &s_hs);
    snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("TOP 5 HAENDLER", "TOP 5 TRADERS"));
    hs_format_lines(&s_hs, s_ev_b, sizeof(s_ev_b), " g");
    s_state = CRV_ST_DONE;
    render_ui();
}

static void do_travel(int target) {
    if (target == s_city || target < 0 || target >= CARAV_CITIES) return;
    s_city = target;
    s_day++;
    roll_prices(s_city);

    if (s_day >= CARAV_DAYS) {
        /* Endabrechnung: Restwaren verkaufen */
        for (int i = 0; i < CARAV_GOODS; i++) {
            s_gold += (int32_t)s_inv[i] * (int32_t)s_price[i];
            s_inv[i] = 0;
        }
        if ((uint32_t)s_gold > s_best) s_best = (uint32_t)s_gold;
        nvs_save();
        app_audio_play(APP_SFX_LEVEL_UP);
        if (!s_hs_submitted && hs_qualifies(&s_hs, (uint32_t)s_gold)) {
            s_hs_submitted = 1;
            s_state = CRV_ST_MARKET;
            render_ui();
            hide_all_btns();
            char sub[64];
            snprintf(sub, sizeof(sub), "%ld g", (long)s_gold);
            hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_carav_hs_done, NULL);
            return;
        }
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("REISE BEENDET!", "JOURNEY DONE!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("End-Gold: %ld g\nBestwert: %lu g", "Final Gold: %ld g\nBest: %lu g"),
                 (long)s_gold, (unsigned long)s_best);
        s_state = CRV_ST_DONE;
        render_ui();
        return;
    }

    int roll = (int)rnd_u(0u, 99u);
    if (roll < 18) {
        int32_t loss = (s_gold > 80) ? (int32_t)rnd_u(20u, 65u) : 10;
        if (loss > s_gold) loss = s_gold;
        s_gold -= loss;
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Banditen!", "Bandits!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("Wegzoll erzwungen:\n-%ld g", "Toll demanded:\n-%ld g"), (long)loss);
        app_audio_play(APP_SFX_KAISER_BAD);
        s_state = CRV_ST_EVENT;
    } else if (roll < 34) {
        int32_t bonus = (int32_t)rnd_u(35u, 95u);
        s_gold += bonus;
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Gluecksfund!", "Lucky Find!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("Verlorene Boerse gefunden:\n+%ld g", "Found lost pouch:\n+%ld g"), (long)bonus);
        app_audio_play(APP_SFX_COINS);
        s_state = CRV_ST_EVENT;
    } else if (roll < 48) {
        int g = (int)rnd_u(0u, CARAV_GOODS - 1u);
        s_price[g] = (uint16_t)(s_price[g] / 2u + 5u);
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Preissturz!", "Price Crash!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("%s ist hier spottbillig!", "%s is super cheap here!"),
                 app_tr(k_good_de[g], k_good_en[g]));
        app_audio_play(APP_SFX_CLICK);
        s_state = CRV_ST_EVENT;
    } else if (roll < 62) {
        int g = (int)rnd_u(0u, CARAV_GOODS - 1u);
        s_price[g] = (uint16_t)(s_price[g] * 3u / 2u);
        snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("Mangel!", "Shortage!"));
        snprintf(s_ev_b, sizeof(s_ev_b),
                 app_tr("%s erzielt Hoechstpreise!", "%s sells for top gold!"),
                 app_tr(k_good_de[g], k_good_en[g]));
        app_audio_play(APP_SFX_COINS);
        s_state = CRV_ST_EVENT;
    } else {
        app_audio_play(APP_SFX_CLICK);
        s_state = CRV_ST_MARKET;
    }
    render_ui();
}

static void on_trade(lv_event_t *e) {
    if (!s_active || s_state != CRV_ST_MARKET) return;
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    int g = code & 0x3;
    int buy = (code & 0x4) ? 1 : 0;
    if (buy) {
        if (s_gold >= s_price[g] && cargo_used() < CARAV_CAP) {
            s_gold -= s_price[g];
            s_inv[g]++;
            app_audio_play(APP_SFX_COINS);
        }
    } else {
        if (s_inv[g] > 0) {
            s_inv[g]--;
            s_gold += s_price[g];
            app_audio_play(APP_SFX_COINS);
        }
    }
    render_ui();
}

static void on_city_btn(lv_event_t *e) {
    if (!s_active || s_state != CRV_ST_TRAVEL) return;
    int c = (int)(intptr_t)lv_event_get_user_data(e);
    do_travel(c);
}

static void on_travel_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != CRV_ST_MARKET) return;
    app_audio_play(APP_SFX_CLICK);
    s_state = CRV_ST_TRAVEL;
    render_ui();
}

static void on_top5_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_state != CRV_ST_MARKET) return;
    app_audio_play(APP_SFX_CLICK);
    snprintf(s_ev_t, sizeof(s_ev_t), "%s", app_tr("TOP 5 HAENDLER", "TOP 5 TRADERS"));
    hs_format_lines(&s_hs, s_ev_b, sizeof(s_ev_b), " g");
    s_state = CRV_ST_TOP5;
    render_ui();
}

static void on_reset_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    if (s_state == CRV_ST_TRAVEL) {
        s_state = CRV_ST_MARKET;
        render_ui();
    } else {
        start_run();
    }
}

static void on_overlay_btn(lv_event_t *e) {
    (void)e;
    if (!s_active) return;
    app_audio_play(APP_SFX_CLICK);
    if (s_state == CRV_ST_DONE) start_run();
    else {
        s_state = CRV_ST_MARKET;
        render_ui();
    }
}

static void caravan_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(22, 16, 12), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *hc = app_make_chip(s_layer, 1);
    lv_obj_set_size(hc, 240, 24);
    lv_obj_set_style_pad_all(hc, 0, 0);
    lv_obj_align(hc, LV_ALIGN_TOP_MID, 0, 48);
    s_hdr_lab = lv_label_create(hc);
    lv_obj_set_style_text_font(s_hdr_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_hdr_lab, lv_color_make(255, 224, 132), 0);
    lv_obj_center(s_hdr_lab);

    s_sub_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_sub_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_sub_lab, lv_color_make(224, 206, 178), 0);
    lv_obj_align(s_sub_lab, LV_ALIGN_TOP_MID, 0, 78);

    for (int i = 0; i < CARAV_GOODS; i++) {
        int y = 110 + i * 50;
        s_row_lab[i] = lv_label_create(s_layer);
        lv_obj_set_style_text_font(s_row_lab[i], &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(s_row_lab[i], lv_color_make(248, 236, 208), 0);
        lv_obj_align(s_row_lab[i], LV_ALIGN_TOP_MID, -76, y);

        s_sell_btn[i] = app_make_btn(ctx->scr, "-1", on_trade, (void *)(intptr_t)(i));
        lv_obj_set_size(s_sell_btn[i], 64, 38);
        lv_obj_align(s_sell_btn[i], LV_ALIGN_TOP_MID, 28, y + 2);
        lv_obj_set_ext_click_area(s_sell_btn[i], 6);

        s_buy_btn[i] = app_make_btn(ctx->scr, "+1", on_trade, (void *)(intptr_t)(i | 0x4));
        lv_obj_set_size(s_buy_btn[i], 64, 38);
        lv_obj_align(s_buy_btn[i], LV_ALIGN_TOP_MID, 102, y + 2);
        lv_obj_set_ext_click_area(s_buy_btn[i], 6);
    }

    for (int i = 0; i < CARAV_CITIES; i++) {
        s_city_btn[i] = app_make_btn(ctx->scr, "City", on_city_btn, (void *)(intptr_t)i);
        lv_obj_set_size(s_city_btn[i], 196, 36);
        lv_obj_align(s_city_btn[i], LV_ALIGN_TOP_MID, 0, 114 + i * 44);
        lv_obj_set_ext_click_area(s_city_btn[i], 6);
    }

    s_travel_btn = app_make_btn(ctx->scr, "Reisen >", on_travel_btn, NULL);
    lv_obj_set_size(s_travel_btn, 184, 40);
    lv_obj_align(s_travel_btn, LV_ALIGN_TOP_MID, 0, 326);
    lv_obj_set_ext_click_area(s_travel_btn, 8);

    s_reset_btn = app_make_btn(ctx->scr, "Neu", on_reset_btn, NULL);
    lv_obj_set_size(s_reset_btn, 92, 32);
    lv_obj_align(s_reset_btn, LV_ALIGN_TOP_MID, -56, 382);
    lv_obj_set_ext_click_area(s_reset_btn, 10);

    s_top5_btn = app_make_btn(ctx->scr, "Top 5", on_top5_btn, NULL);
    lv_obj_set_size(s_top5_btn, 92, 32);
    lv_obj_align(s_top5_btn, LV_ALIGN_TOP_MID, 56, 382);
    lv_obj_set_ext_click_area(s_top5_btn, 10);

    s_overlay_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_overlay_box, 294, 164);
    lv_obj_align(s_overlay_box, LV_ALIGN_TOP_MID, 0, 154);
    lv_obj_set_style_bg_color(s_overlay_box, lv_color_make(22, 16, 12), 0);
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
    lv_obj_align(s_overlay_btn, LV_ALIGN_TOP_MID, 0, 298);
    lv_obj_set_ext_click_area(s_overlay_btn, 12);

    hide_all_btns();
}

static void caravan_enter(void) {
    s_active = 1;
    nvs_load();
    app_set_hidden(s_layer, 0);
    start_run();
    ESP_LOGI(TAG, "Karawanen-Haendler aktiv (Best=%lug)", (unsigned long)s_best);
}

static void caravan_leave(void) {
    s_active = 0;
    hs_picker_close();
    app_set_hidden(s_layer, 1);
    hide_all_btns();
}

const AppDesc k_caravan_app = {
    .id = "caravan",
    .title_de = "Karawanen-Haendler",
    .title_en = "Trade Caravan",
    .subtitle_de = "20 Tage Handel",
    .subtitle_en = "20-Day Trading",
    .accent = 0,
    .init = caravan_init,
    .enter = caravan_enter,
    .leave = caravan_leave,
    .on_side_key = NULL,
    .tick = NULL,
};
