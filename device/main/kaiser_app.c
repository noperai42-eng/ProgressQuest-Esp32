#include "kaiser_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "highscores.h"
#include "nvs.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "kaiser";
static const char *NVS_NS = "pocket_kaiser";

#define KAISER_SAVE_MAGIC   0x4B535231u
#define KAISER_SAVE_VER     2u
#define KAISER_RANK_COUNT   7
#define KAISER_START_YEAR   1700
#define KAISER_START_AGE    20u

#define GRAIN_STEP          100
#define LAND_STEP           10
#define SOLDIER_STEP        5
#define MILL_COST           350
#define MARKET_COST         420
#define SOLDIER_BATCH_COST  120
#define TAX_MIN             5
#define TAX_MAX             30

typedef enum {
    MODAL_NONE = 0,
    MODAL_EVENT = 1,
    MODAL_PROMO = 2,
    MODAL_VICTORY = 3,
    MODAL_GAMEOVER = 4,
    MODAL_RESET = 5,
    MODAL_TOP5 = 6
} KaiserModal;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t year;
    uint8_t rank;
    uint8_t tax;
    uint8_t won;
    uint8_t game_over;
    int32_t gold;
    int32_t grain;
    int32_t pop;
    int32_t land;
    uint16_t mills;
    uint16_t markets;
    uint16_t soldiers;
    uint16_t grain_price;
    uint16_t land_price;
    uint16_t age;
} KaiserSave;

typedef struct {
    const char *de;
    const char *en;
    int32_t req_land;
    int32_t req_pop;
    uint16_t req_mills;
    uint16_t req_markets;
    uint16_t req_soldiers;
    int32_t req_gold;
} RankDef;

static const RankDef k_ranks[KAISER_RANK_COUNT] = {
    {"Buerger", "Citizen", 0, 0, 0, 0, 0, 0},
    {"Ritter",  "Knight",  130, 120, 0, 0, 5, 0},
    {"Baron",   "Baron",   180, 180, 1, 0, 10, 0},
    {"Graf",    "Count",   250, 260, 2, 1, 15, 0},
    {"Herzog",  "Duke",    340, 360, 3, 2, 25, 0},
    {"Koenig",  "King",    460, 500, 4, 3, 40, 1500},
    {"Kaiser",  "Emperor", 620, 700, 5, 4, 60, 3000},
};

/* Spielzustand */
static int s_active = 0;
static int s_tab = 0; /* 0=Handel, 1=Reich, 2=Rang */
static KaiserModal s_modal = MODAL_NONE;
static KaiserSave s_g;

/* Dauerhafte Bestwerte (NVS) */
static uint8_t s_best_rank = 0;
static uint16_t s_best_years = 0; /* 0 = noch nie Kaiser */
static uint32_t s_best_gold = 0;
static HsTable s_hs;
static int s_hs_submitted = 0;

/* Aktueller Modal-Text */
static char s_modal_t[48];
static char s_modal_b[224];

/* UI-Objekte */
static lv_obj_t *s_layer;
static lv_obj_t *s_hdr_chip;
static lv_obj_t *s_hdr_lab;
static lv_obj_t *s_res_chip[4];
static lv_obj_t *s_res_lab[4];
static lv_obj_t *s_stat_chip;
static lv_obj_t *s_stat_lab;

/* Tab-Inhalt auf s_layer */
static lv_obj_t *s_trade_grain_lab;
static lv_obj_t *s_trade_land_lab;
static lv_obj_t *s_rank_card;
static lv_obj_t *s_rank_card_lab;

/* Modal-Overlay */
static lv_obj_t *s_modal_box;
static lv_obj_t *s_modal_title;
static lv_obj_t *s_modal_body;

/* Touch-Buttons direkt auf ctx->scr (nur LV_EVENT_PRESSED) */
static lv_obj_t *s_tab_btn[3];
static lv_obj_t *s_grain_sell_btn;
static lv_obj_t *s_grain_buy_btn;
static lv_obj_t *s_land_sell_btn;
static lv_obj_t *s_land_buy_btn;
static lv_obj_t *s_tax_dn_btn;
static lv_obj_t *s_tax_up_btn;
static lv_obj_t *s_mill_btn;
static lv_obj_t *s_mkt_btn;
static lv_obj_t *s_sol_btn;
static lv_obj_t *s_top5_btn;
static lv_obj_t *s_new_btn;
static lv_obj_t *s_next_btn;
static lv_obj_t *s_modal_ok_btn;
static lv_obj_t *s_modal_yes_btn;
static lv_obj_t *s_modal_no_btn;

/* ============================================================================
 * HILFSFUNKTIONEN & NVS
 * ========================================================================== */

static uint32_t rnd_range(uint32_t lo, uint32_t hi) {
    if (hi <= lo) {
        return lo;
    }
    return lo + (esp_random() % (hi - lo + 1u));
}

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

static void roll_prices(void) {
    s_g.grain_price = (uint16_t)rnd_range(12u, 28u); /* Gold pro 100 Korn */
    s_g.land_price = (uint16_t)rnd_range(45u, 90u);  /* Gold pro 10 Land */
}

static void nvs_save_game(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    s_g.magic = KAISER_SAVE_MAGIC;
    s_g.version = KAISER_SAVE_VER;
    (void)nvs_set_blob(h, "save", &s_g, sizeof(s_g));
    (void)nvs_set_u8(h, "best_rank", s_best_rank);
    (void)nvs_set_u16(h, "best_years", s_best_years);
    (void)nvs_set_u32(h, "best_gold", s_best_gold);
    (void)nvs_commit(h);
    nvs_close(h);
}

static void init_new_game(void) {
    memset(&s_g, 0, sizeof(s_g));
    s_g.magic = KAISER_SAVE_MAGIC;
    s_g.version = KAISER_SAVE_VER;
    s_g.year = KAISER_START_YEAR;
    s_g.age = KAISER_START_AGE;
    s_g.rank = 0;
    s_g.tax = 12;
    s_g.won = 0;
    s_g.game_over = 0;
    s_g.gold = 900;
    s_g.grain = 600;
    s_g.pop = 85;
    s_g.land = 100;
    s_g.mills = 0;
    s_g.markets = 0;
    s_g.soldiers = 5;
    roll_prices();
    s_modal = MODAL_NONE;
    s_tab = 0;
    s_hs_submitted = 0;
    if ((uint32_t)s_g.gold > s_best_gold) {
        s_best_gold = (uint32_t)s_g.gold;
    }
}

static void nvs_load_all(void) {
    s_best_rank = 0;
    s_best_years = 0;
    s_best_gold = 0;
    s_hs_submitted = 0;
    nvs_handle_t h = 0;
    int loaded = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t br = 0;
        uint16_t by = 0;
        uint32_t bg = 0;
        if (nvs_get_u8(h, "best_rank", &br) == ESP_OK && br < KAISER_RANK_COUNT) {
            s_best_rank = br;
        }
        if (nvs_get_u16(h, "best_years", &by) == ESP_OK) {
            s_best_years = by;
        }
        if (nvs_get_u32(h, "best_gold", &bg) == ESP_OK) {
            s_best_gold = bg;
        }

        KaiserSave tmp;
        size_t sz = sizeof(tmp);
        if (nvs_get_blob(h, "save", &tmp, &sz) == ESP_OK &&
            sz == sizeof(tmp) &&
            tmp.magic == KAISER_SAVE_MAGIC &&
            (tmp.version == KAISER_SAVE_VER || tmp.version == 1u) &&
            tmp.rank < KAISER_RANK_COUNT &&
            tmp.pop >= 0) {
            s_g = tmp;
            if (tmp.version == 1u) {
                uint16_t yrs = (s_g.year >= KAISER_START_YEAR)
                                   ? (uint16_t)(s_g.year - KAISER_START_YEAR)
                                   : 0u;
                s_g.age = (uint16_t)(KAISER_START_AGE + yrs);
                s_g.version = KAISER_SAVE_VER;
            }
            if (s_g.age < KAISER_START_AGE) {
                s_g.age = KAISER_START_AGE;
            }
            loaded = 1;
        }
        nvs_close(h);
    }
    if (!loaded) {
        init_new_game();
    }
    hs_load(NVS_NS, &s_hs);
}

static uint32_t calc_kaiser_score(void) {
    uint32_t sc = (uint32_t)s_g.rank * 1000u;
    if (s_g.gold > 0) {
        sc += (uint32_t)s_g.gold / 2u;
    }
    if (s_g.pop > 0) {
        sc += (uint32_t)s_g.pop * 2u;
    }
    if (s_g.land > 0) {
        sc += (uint32_t)s_g.land;
    }
    if (s_g.won) {
        sc += 2000u;
    }
    return sc;
}

static void render_ui(void);

static void on_kaiser_hs_done(const char *name4, void *ud) {
    (void)ud;
    if (!s_active) {
        return;
    }
    uint32_t sc = calc_kaiser_score();
    hs_insert(&s_hs, name4, sc, (uint16_t)s_g.rank);
    hs_save(NVS_NS, &s_hs);
    s_modal = MODAL_GAMEOVER;
    snprintf(s_modal_t, sizeof(s_modal_t), "%s", app_tr("TOP 5 RANGLISTE", "TOP 5 SCORES"));
    hs_format_lines(&s_hs, s_modal_b, sizeof(s_modal_b), " P");
    render_ui();
}

static void update_records(void) {
    if (s_g.rank > s_best_rank) {
        s_best_rank = s_g.rank;
    }
    if (s_g.gold > 0 && (uint32_t)s_g.gold > s_best_gold) {
        s_best_gold = (uint32_t)s_g.gold;
    }
}

/* ============================================================================
 * UI-RENDERING
 * ========================================================================== */

static void hide_all_buttons(void) {
    for (int i = 0; i < 3; i++) {
        app_set_hidden(s_tab_btn[i], 1);
    }
    app_set_hidden(s_grain_sell_btn, 1);
    app_set_hidden(s_grain_buy_btn, 1);
    app_set_hidden(s_land_sell_btn, 1);
    app_set_hidden(s_land_buy_btn, 1);
    app_set_hidden(s_tax_dn_btn, 1);
    app_set_hidden(s_tax_up_btn, 1);
    app_set_hidden(s_mill_btn, 1);
    app_set_hidden(s_mkt_btn, 1);
    app_set_hidden(s_sol_btn, 1);
    app_set_hidden(s_top5_btn, 1);
    app_set_hidden(s_new_btn, 1);
    app_set_hidden(s_next_btn, 1);
    app_set_hidden(s_modal_ok_btn, 1);
    app_set_hidden(s_modal_yes_btn, 1);
    app_set_hidden(s_modal_no_btn, 1);
}

static void render_ui(void) {
    if (!s_active) {
        return;
    }

    char buf[160];
    const RankDef *rk = &k_ranks[s_g.rank];

    /* Kopfzeile: Jahr, Alter & Rang */
    snprintf(buf, sizeof(buf), app_tr("%u (%uJ) %s", "%u (%uy) %s"),
             (unsigned)s_g.year, (unsigned)s_g.age, app_tr(rk->de, rk->en));
    lv_label_set_text(s_hdr_lab, buf);
    if (s_g.rank >= 6) {
        lv_obj_set_style_border_color(s_hdr_chip, lv_color_make(255, 218, 96), 0);
        lv_obj_set_style_text_color(s_hdr_lab, lv_color_make(255, 232, 132), 0);
    } else if (s_g.rank >= 4) {
        lv_obj_set_style_border_color(s_hdr_chip, lv_color_make(224, 184, 102), 0);
        lv_obj_set_style_text_color(s_hdr_lab, lv_color_make(255, 224, 148), 0);
    } else {
        lv_obj_set_style_border_color(s_hdr_chip, lv_color_make(176, 146, 92), 0);
        lv_obj_set_style_text_color(s_hdr_lab, lv_color_make(244, 232, 206), 0);
    }

    /* 2x2 Ressourcen */
    snprintf(buf, sizeof(buf), "Gold: %ld", (long)s_g.gold);
    lv_label_set_text(s_res_lab[0], buf);
    snprintf(buf, sizeof(buf), "%s: %ld", app_tr("Korn", "Grain"), (long)s_g.grain);
    lv_label_set_text(s_res_lab[1], buf);
    snprintf(buf, sizeof(buf), "%s: %ld", app_tr("Volk", "Pop"), (long)s_g.pop);
    lv_label_set_text(s_res_lab[2], buf);
    snprintf(buf, sizeof(buf), "Land: %ld", (long)s_g.land);
    lv_label_set_text(s_res_lab[3], buf);

    /* Statuszeile */
    snprintf(buf, sizeof(buf),
             app_tr("St:%u%%  Mu:%u  Ma:%u  Heer:%u", "Tax:%u%%  Mi:%u  Mk:%u  Army:%u"),
             (unsigned)s_g.tax, (unsigned)s_g.mills,
             (unsigned)s_g.markets, (unsigned)s_g.soldiers);
    lv_label_set_text(s_stat_lab, buf);

    /* Tabs */
    int in_modal = (s_modal != MODAL_NONE);
    app_set_btn_text(s_tab_btn[0], app_tr("Handel", "Trade"));
    app_set_btn_text(s_tab_btn[1], app_tr("Reich", "Realm"));
    app_set_btn_text(s_tab_btn[2], app_tr("Rang", "Rank"));
    for (int i = 0; i < 3; i++) {
        app_style_btn(s_tab_btn[i], (i == s_tab) ? 1 : 0);
        app_set_hidden(s_tab_btn[i], in_modal);
    }

    /* Tab-Inhalte */
    int t0 = (!in_modal && s_tab == 0);
    int t1 = (!in_modal && s_tab == 1);
    int t2 = (!in_modal && s_tab == 2);

    app_set_hidden(s_trade_grain_lab, !t0);
    app_set_hidden(s_trade_land_lab, !t0);
    app_set_hidden(s_grain_sell_btn, !t0);
    app_set_hidden(s_grain_buy_btn, !t0);
    app_set_hidden(s_land_sell_btn, !t0);
    app_set_hidden(s_land_buy_btn, !t0);

    if (t0) {
        snprintf(buf, sizeof(buf),
                 app_tr("Korn-Preis: %u g / 100", "Grain price: %u g / 100"),
                 (unsigned)s_g.grain_price);
        lv_label_set_text(s_trade_grain_lab, buf);
        snprintf(buf, sizeof(buf),
                 app_tr("Land-Preis: %u g / 10", "Land price: %u g / 10"),
                 (unsigned)s_g.land_price);
        lv_label_set_text(s_trade_land_lab, buf);

        app_set_btn_text(s_grain_sell_btn, "-100 Korn");
        if (app_lang_is_en()) {
            app_set_btn_text(s_grain_sell_btn, "-100 Grain");
            app_set_btn_text(s_grain_buy_btn, "+100 Grain");
        } else {
            app_set_btn_text(s_grain_buy_btn, "+100 Korn");
        }
        app_set_btn_text(s_land_sell_btn, "-10 Land");
        app_set_btn_text(s_land_buy_btn, "+10 Land");

        app_style_btn(s_grain_sell_btn, s_g.grain >= GRAIN_STEP ? 0 : 3);
        app_style_btn(s_grain_buy_btn, s_g.gold >= s_g.grain_price ? 0 : 3);
        app_style_btn(s_land_sell_btn, s_g.land >= 30 ? 0 : 3);
        app_style_btn(s_land_buy_btn, s_g.gold >= s_g.land_price ? 0 : 3);
    }

    app_set_hidden(s_tax_dn_btn, !t1);
    app_set_hidden(s_tax_up_btn, !t1);
    app_set_hidden(s_mill_btn, !t1);
    app_set_hidden(s_mkt_btn, !t1);
    app_set_hidden(s_sol_btn, !t1);

    if (t1) {
        snprintf(buf, sizeof(buf), app_tr("Steuer -1%%", "Tax -1%%"));
        app_set_btn_text(s_tax_dn_btn, buf);
        snprintf(buf, sizeof(buf), app_tr("Steuer +1%%", "Tax +1%%"));
        app_set_btn_text(s_tax_up_btn, buf);
        app_style_btn(s_tax_dn_btn, s_g.tax > TAX_MIN ? 0 : 3);
        app_style_btn(s_tax_up_btn, s_g.tax < TAX_MAX ? 0 : 3);

        snprintf(buf, sizeof(buf), app_tr("Muehle (%dg)", "Mill (%dg)"), MILL_COST);
        app_set_btn_text(s_mill_btn, buf);
        app_style_btn(s_mill_btn, s_g.gold >= MILL_COST ? 0 : 3);

        snprintf(buf, sizeof(buf), app_tr("Markt (%dg)", "Market (%dg)"), MARKET_COST);
        app_set_btn_text(s_mkt_btn, buf);
        app_style_btn(s_mkt_btn, s_g.gold >= MARKET_COST ? 0 : 3);

        snprintf(buf, sizeof(buf), app_tr("+%d Soldaten (%dg)", "+%d Soldiers (%dg)"),
                 SOLDIER_STEP, SOLDIER_BATCH_COST);
        app_set_btn_text(s_sol_btn, buf);
        app_style_btn(s_sol_btn, s_g.gold >= SOLDIER_BATCH_COST ? 0 : 3);
    }

    app_set_hidden(s_rank_card, !t2);
    app_set_hidden(s_top5_btn, !t2);
    if (t2) {
        const RankDef *best_rk = &k_ranks[s_best_rank];
        if (s_g.rank + 1 < KAISER_RANK_COUNT) {
            const RankDef *nx = &k_ranks[s_g.rank + 1];
            snprintf(buf, sizeof(buf),
                     app_tr("Ziel: %s\nLand %ld | Volk %ld | Heer %u\nMuehlen %u | Maerkte %u | %ldg\nBest: %s (%lu g)",
                            "Next: %s\nLand %ld | Pop %ld | Army %u\nMills %u | Markets %u | %ldg\nBest: %s (%lu g)"),
                     app_tr(nx->de, nx->en),
                     (long)nx->req_land, (long)nx->req_pop, (unsigned)nx->req_soldiers,
                     (unsigned)nx->req_mills, (unsigned)nx->req_markets, (long)nx->req_gold,
                     app_tr(best_rk->de, best_rk->en), (unsigned long)s_best_gold);
        } else {
            snprintf(buf, sizeof(buf),
                     app_tr("Du bist KAISER!\nBest-Titel: %s\nRekord: %u Jahre\nBest-Gold: %lu g",
                            "You are EMPEROR!\nBest Rank: %s\nRecord: %u years\nBest Gold: %lu g"),
                     app_tr(best_rk->de, best_rk->en),
                     (unsigned)s_best_years, (unsigned long)s_best_gold);
        }
        lv_label_set_text(s_rank_card_lab, buf);
        app_set_btn_text(s_top5_btn, "Top 5");
        app_style_btn(s_top5_btn, 0);
    }

    /* Untere Leiste: Reset + Naechstes-Jahr auf allen Tabs sichtbar */
    app_set_hidden(s_new_btn, in_modal);
    app_set_hidden(s_next_btn, in_modal);
    if (!in_modal) {
        app_set_btn_text(s_new_btn, app_tr("Neu", "Reset"));
        app_style_btn(s_new_btn, 2);
        if (s_g.game_over) {
            app_set_btn_text(s_next_btn, app_tr("Neues Spiel", "New Game"));
            app_style_btn(s_next_btn, 2);
        } else {
            app_set_btn_text(s_next_btn, app_tr("Naechstes Jahr >", "Next Year >"));
            app_style_btn(s_next_btn, 1);
        }
    }

    /* Modal */
    app_set_hidden(s_modal_box, !in_modal);
    app_set_hidden(s_modal_ok_btn, !(in_modal && s_modal != MODAL_RESET));
    app_set_hidden(s_modal_yes_btn, !(in_modal && s_modal == MODAL_RESET));
    app_set_hidden(s_modal_no_btn, !(in_modal && s_modal == MODAL_RESET));

    if (in_modal) {
        lv_label_set_text(s_modal_title, s_modal_t);
        lv_label_set_text(s_modal_body, s_modal_b);
        if (s_modal == MODAL_RESET) {
            lv_obj_set_style_border_color(s_modal_box, lv_color_make(240, 130, 110), 0);
            app_set_btn_text(s_modal_yes_btn, app_tr("Ja", "Yes"));
            app_set_btn_text(s_modal_no_btn, app_tr("Nein", "No"));
        } else if (s_modal == MODAL_GAMEOVER) {
            lv_obj_set_style_border_color(s_modal_box, lv_color_make(235, 82, 82), 0);
            app_set_btn_text(s_modal_ok_btn, app_tr("NEUES SPIEL", "NEW GAME"));
            app_style_btn(s_modal_ok_btn, 2);
        } else if (s_modal == MODAL_PROMO || s_modal == MODAL_VICTORY) {
            lv_obj_set_style_border_color(s_modal_box, lv_color_make(255, 222, 102), 0);
            app_set_btn_text(s_modal_ok_btn, app_tr("WEITER", "CONTINUE"));
            app_style_btn(s_modal_ok_btn, 1);
        } else {
            lv_obj_set_style_border_color(s_modal_box, lv_color_make(204, 174, 106), 0);
            app_set_btn_text(s_modal_ok_btn, app_tr("WEITER", "CONTINUE"));
            app_style_btn(s_modal_ok_btn, 0);
        }
    }
}

/* ============================================================================
 * RUNDEN-SIMULATION & EREIGNISSE
 * ========================================================================== */

static int check_promotion(void) {
    if (s_g.rank + 1 >= KAISER_RANK_COUNT) {
        return 0;
    }
    const RankDef *nx = &k_ranks[s_g.rank + 1];
    if (s_g.land >= nx->req_land &&
        s_g.pop >= nx->req_pop &&
        s_g.mills >= nx->req_mills &&
        s_g.markets >= nx->req_markets &&
        s_g.soldiers >= nx->req_soldiers &&
        s_g.gold >= nx->req_gold) {
        s_g.rank++;
        return 1;
    }
    return 0;
}

static uint32_t death_chance_permille(uint16_t age) {
    if (age < 21u) {
        return 0u;
    }
    if (age <= 30u) {
        return 15u;
    }
    if (age <= 40u) {
        return 25u;
    }
    if (age <= 45u) {
        return 45u;
    }
    if (age <= 50u) {
        return 85u;
    }
    if (age <= 55u) {
        return 150u;
    }
    if (age <= 60u) {
        return 260u;
    }
    if (age <= 64u) {
        return 450u;
    }
    return 1000u;
}

static void advance_year(void) {
    if (s_g.game_over) {
        init_new_game();
        nvs_save_game();
        render_ui();
        return;
    }

    s_g.year++;
    s_g.age++;

    /* Ernte */
    int32_t weather = (int32_t)rnd_range(80u, 125u); /* % */
    int32_t mill_bonus = 100 + (int32_t)s_g.mills * 20;
    int32_t harvest = (s_g.land * 4 * weather * mill_bonus) / 10000;

    /* Verbrauch & Bevoelkerung */
    int32_t need = s_g.pop * 3 + (int32_t)s_g.soldiers * 4;
    s_g.grain += harvest;
    int32_t pop_delta = 0;
    int famine = 0;
    if (s_g.grain >= need) {
        s_g.grain -= need;
        int32_t tax_mod = 24 - (int32_t)s_g.tax;
        pop_delta = (s_g.pop * tax_mod) / 100;
        if (s_g.tax <= 15 && pop_delta < 2) {
            pop_delta = 2;
        }
    } else {
        int32_t deficit = need - s_g.grain;
        s_g.grain = 0;
        pop_delta = -(deficit / 6 + 3);
        famine = 1;
    }

    /* Finanzen */
    int32_t tax_income = (s_g.pop * (int32_t)s_g.tax) / 4;
    int32_t mkt_income = (int32_t)s_g.markets * (int32_t)rnd_range(75u, 120u);
    int32_t upkeep = (int32_t)s_g.soldiers * 8;
    int32_t gold_delta = tax_income + mkt_income - upkeep;
    s_g.gold += gold_delta;
    if (s_g.gold < 0) {
        s_g.gold = 0;
        if (s_g.soldiers > 0) {
            s_g.soldiers = (s_g.soldiers > 2) ? (uint16_t)(s_g.soldiers - 2) : 0;
        }
    }

    /* Zufallsereignis */
    const char *ev_de = "Ruhiges Jahr.";
    const char *ev_en = "Quiet year.";
    int bad_ev = famine ? 1 : 0;
    int good_ev = 0;
    int roll = (int)rnd_range(0u, 99u);

    if (s_g.tax >= 22 && roll < 32) {
        int32_t loss = clamp_i32(s_g.pop / 8, 3, 25);
        pop_delta -= loss;
        ev_de = "Steuerprotest! Buerger fliehen.";
        ev_en = "Tax revolt! Citizens flee.";
        bad_ev = 1;
    } else if (roll < 13) {
        int32_t loss = s_g.grain / 4;
        s_g.grain -= loss;
        ev_de = "Rattenplage frisst 25% Korn!";
        ev_en = "Rat plague eats 25% grain!";
        bad_ev = 1;
    } else if (roll < 25) {
        int32_t loss = harvest / 3;
        s_g.grain = clamp_i32(s_g.grain - loss, 0, 999999);
        ev_de = "Missernte durch Duerre!";
        ev_en = "Crop failure from drought!";
        bad_ev = 1;
    } else if (roll < 38) {
        int32_t raid = (int32_t)rnd_range(8u, 22u) + (int32_t)s_g.rank * 6;
        if (s_g.soldiers >= raid) {
            ev_de = "Ueberfall abgewehrt!";
            ev_en = "Bandit raid repelled!";
            good_ev = 1;
        } else {
            int32_t stolen = clamp_i32(s_g.gold / 5, 40, 400);
            s_g.gold = clamp_i32(s_g.gold - stolen, 0, 999999);
            ev_de = "Raeuber pluendern Gold!";
            ev_en = "Bandits plunder gold!";
            bad_ev = 1;
        }
    } else if (roll < 52) {
        int32_t bonus = 120 + (int32_t)s_g.markets * 60;
        s_g.gold += bonus;
        ev_de = "Guter Handel! Bonus-Gold.";
        ev_en = "Booming trade! Bonus gold.";
        good_ev = 1;
    } else if (roll < 64) {
        int32_t bonus = s_g.land * 2;
        s_g.grain += bonus;
        ev_de = "Rekordernte! Volle Speicher.";
        ev_en = "Bumper harvest! Full stores.";
        good_ev = 1;
    } else if (roll < 74) {
        int32_t newcomers = (int32_t)rnd_range(6u, 16u);
        pop_delta += newcomers;
        ev_de = "Siedler stroemen ins Reich.";
        ev_en = "Settlers arrive in your realm.";
        good_ev = 1;
    }

    s_g.pop = clamp_i32(s_g.pop + pop_delta, 0, 99999);
    s_g.grain = clamp_i32(s_g.grain, 0, 999999);
    s_g.gold = clamp_i32(s_g.gold, 0, 999999);

    roll_prices();
    update_records();

    if (s_g.pop <= 0) {
        s_g.game_over = 1;
        app_audio_play(APP_SFX_GAME_OVER);
        nvs_save_game();
        uint32_t sc = calc_kaiser_score();
        if (!s_hs_submitted && hs_qualifies(&s_hs, sc)) {
            s_hs_submitted = 1;
            s_modal = MODAL_NONE;
            render_ui();
            char sub[64];
            snprintf(sub, sizeof(sub), app_tr("Punkte: %lu", "Score: %lu"), (unsigned long)sc);
            hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_kaiser_hs_done, NULL);
            return;
        }
        s_modal = MODAL_GAMEOVER;
        snprintf(s_modal_t, sizeof(s_modal_t), "%s", app_tr("REICH GEFALLEN", "REALM FALLEN"));
        snprintf(s_modal_b, sizeof(s_modal_b),
                 app_tr("Jahr %u: Dein Volk ist verhungert.\nBest-Titel: %s",
                        "Year %u: Your people perished.\nBest Rank: %s"),
                 (unsigned)s_g.year, app_tr(k_ranks[s_best_rank].de, k_ranks[s_best_rank].en));
        render_ui();
        return;
    }

    uint32_t chance = death_chance_permille(s_g.age);
    if (famine && chance > 0u && chance < 1000u) {
        chance += 10u;
    }
    if (chance > 0u && rnd_range(0u, 999u) < chance) {
        const char *cause = "";
        if (s_g.age < 45u) {
            switch (esp_random() % 4u) {
            case 0:
                cause = app_tr("Fieber rafft dich dahin!", "Struck down by fever!");
                break;
            case 1:
                cause = app_tr("Toedlicher Jagdunfall!", "Fatal hunting accident!");
                break;
            case 2:
                cause = app_tr("Gift im Kelch! Verrat!", "Poison in your goblet!");
                break;
            default:
                cause = app_tr("Die Pest trifft den Hof!", "Plague strikes the court!");
                break;
            }
        } else {
            switch (esp_random() % 3u) {
            case 0:
                cause = app_tr("Altersschwaeche beendet dein Reich.", "Old age ends your reign.");
                break;
            case 1:
                cause = app_tr("Ein schweres Leiden rafft dich hin.", "A grave illness claims you.");
                break;
            default:
                cause = app_tr("Dein Herz versagt auf dem Thron.", "Your heart fails on the throne.");
                break;
            }
        }
        s_g.game_over = 1;
        app_audio_play(s_g.won ? APP_SFX_KAISER_FANFARE : APP_SFX_GAME_OVER);
        nvs_save_game();
        uint32_t sc = calc_kaiser_score();
        if (!s_hs_submitted && hs_qualifies(&s_hs, sc)) {
            s_hs_submitted = 1;
            s_modal = MODAL_NONE;
            render_ui();
            char sub[64];
            snprintf(sub, sizeof(sub), app_tr("Punkte: %lu", "Score: %lu"), (unsigned long)sc);
            hs_picker_open(app_tr("NEUE TOP 5!", "NEW TOP 5!"), sub, on_kaiser_hs_done, NULL);
            return;
        }
        s_modal = MODAL_GAMEOVER;
        snprintf(s_modal_t, sizeof(s_modal_t), "%s",
                 s_g.won ? app_tr("KAISER VERSTORBEN", "EMPEROR PASSED")
                         : app_tr("HERRSCHER TOT", "RULER DIED"));
        snprintf(s_modal_b, sizeof(s_modal_b),
                 app_tr("%s\nAlter: %u | Titel: %s\nBest: %s (%lu g)",
                        "%s\nAge: %u | Rank: %s\nBest: %s (%lu g)"),
                 cause, (unsigned)s_g.age,
                 app_tr(k_ranks[s_g.rank].de, k_ranks[s_g.rank].en),
                 app_tr(k_ranks[s_best_rank].de, k_ranks[s_best_rank].en),
                 (unsigned long)s_best_gold);
        render_ui();
        return;
    }

    int promoted = check_promotion();
    update_records();

    if (promoted && s_g.rank == KAISER_RANK_COUNT - 1 && !s_g.won) {
        s_g.won = 1;
        uint16_t yrs = (uint16_t)(s_g.year - KAISER_START_YEAR);
        if (s_best_years == 0 || yrs < s_best_years) {
            s_best_years = yrs;
        }
        s_modal = MODAL_VICTORY;
        snprintf(s_modal_t, sizeof(s_modal_t), "%s", app_tr("KAISER!", "EMPEROR!"));
        snprintf(s_modal_b, sizeof(s_modal_b),
                 app_tr("Jahr %u (%u J.): Kroenung!\nGold: %ld | Volk: %ld\nWeiterspielen moeglich.",
                        "Year %u (%u y): Crowned!\nGold: %ld | Pop: %ld\nYou may keep playing."),
                 (unsigned)s_g.year, (unsigned)yrs, (long)s_g.gold, (long)s_g.pop);
        app_audio_play(APP_SFX_KAISER_FANFARE);
    } else if (promoted) {
        s_modal = MODAL_PROMO;
        snprintf(s_modal_t, sizeof(s_modal_t), "%s", app_tr("AUFSTIEG!", "PROMOTED!"));
        snprintf(s_modal_b, sizeof(s_modal_b),
                 app_tr("Neuer Titel: %s\nErnte +%ld | Volk %+ld\n%s",
                        "New Rank: %s\nHarvest +%ld | Pop %+ld\n%s"),
                 app_tr(k_ranks[s_g.rank].de, k_ranks[s_g.rank].en),
                 (long)harvest, (long)pop_delta, app_tr(ev_de, ev_en));
        app_audio_play(APP_SFX_KAISER_FANFARE);
    } else {
        s_modal = MODAL_EVENT;
        snprintf(s_modal_t, sizeof(s_modal_t), app_tr("Jahr %u", "Year %u"), (unsigned)s_g.year);
        snprintf(s_modal_b, sizeof(s_modal_b),
                 app_tr("%s\nErnte: +%ld | Gold: %+ld\nVolk: %+ld%s",
                        "%s\nHarvest: +%ld | Gold: %+ld\nPop: %+ld%s"),
                 app_tr(ev_de, ev_en),
                 (long)harvest, (long)gold_delta, (long)pop_delta,
                 famine ? app_tr("\nHUNGERNOT!", "\nFAMINE!") : "");
        if (bad_ev) {
            app_audio_play(APP_SFX_KAISER_BAD);
        } else if (good_ev) {
            app_audio_play(APP_SFX_COINS);
        } else {
            app_audio_play(APP_SFX_CLICK);
        }
    }

    nvs_save_game();
    render_ui();
}

/* ============================================================================
 * TOUCH-CALLBACKS (immer LV_EVENT_PRESSED)
 * ========================================================================== */

static void on_tab_btn(lv_event_t *e) {
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    s_tab = (int)(intptr_t)lv_event_get_user_data(e);
    render_ui();
}

static void on_grain_trade(lv_event_t *e) {
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    int buy = (int)(intptr_t)lv_event_get_user_data(e);
    if (buy) {
        if (s_g.gold >= s_g.grain_price) {
            s_g.gold -= s_g.grain_price;
            s_g.grain += GRAIN_STEP;
            app_audio_play(APP_SFX_COINS);
        }
    } else {
        if (s_g.grain >= GRAIN_STEP) {
            s_g.grain -= GRAIN_STEP;
            s_g.gold += s_g.grain_price;
            app_audio_play(APP_SFX_COINS);
        }
    }
    update_records();
    render_ui();
}

static void on_land_trade(lv_event_t *e) {
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    int buy = (int)(intptr_t)lv_event_get_user_data(e);
    if (buy) {
        if (s_g.gold >= s_g.land_price) {
            s_g.gold -= s_g.land_price;
            s_g.land += LAND_STEP;
            app_audio_play(APP_SFX_COINS);
        }
    } else {
        if (s_g.land >= 30) {
            s_g.land -= LAND_STEP;
            s_g.gold += s_g.land_price;
            app_audio_play(APP_SFX_COINS);
        }
    }
    update_records();
    render_ui();
}

static void on_tax_step(lv_event_t *e) {
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    int next = (int)s_g.tax + delta;
    if (next < TAX_MIN) {
        next = TAX_MIN;
    }
    if (next > TAX_MAX) {
        next = TAX_MAX;
    }
    if (next != (int)s_g.tax) {
        s_g.tax = (uint8_t)next;
        app_audio_play(APP_SFX_CLICK);
        render_ui();
    }
}

static void on_build(lv_event_t *e) {
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    int kind = (int)(intptr_t)lv_event_get_user_data(e);
    if (kind == 0 && s_g.gold >= MILL_COST) {
        s_g.gold -= MILL_COST;
        s_g.mills++;
        app_audio_play(APP_SFX_COINS);
    } else if (kind == 1 && s_g.gold >= MARKET_COST) {
        s_g.gold -= MARKET_COST;
        s_g.markets++;
        app_audio_play(APP_SFX_COINS);
    } else if (kind == 2 && s_g.gold >= SOLDIER_BATCH_COST) {
        s_g.gold -= SOLDIER_BATCH_COST;
        s_g.soldiers += SOLDIER_STEP;
        app_audio_play(APP_SFX_COINS);
    }
    render_ui();
}

static void on_top5_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    s_modal = MODAL_TOP5;
    snprintf(s_modal_t, sizeof(s_modal_t), "%s", app_tr("TOP 5 RANGLISTE", "TOP 5 SCORES"));
    hs_format_lines(&s_hs, s_modal_b, sizeof(s_modal_b), " P");
    render_ui();
}

static void on_new_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    s_modal = MODAL_RESET;
    snprintf(s_modal_t, sizeof(s_modal_t), "%s", app_tr("Neu starten?", "Restart game?"));
    snprintf(s_modal_b, sizeof(s_modal_b), "%s",
             app_tr("Laufende Partie wirklich neu starten?\nBestwerte bleiben erhalten.",
                    "Really restart current game?\nHigh scores stay saved."));
    render_ui();
}

static void on_next_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_modal != MODAL_NONE) {
        return;
    }
    advance_year();
}

static void on_modal_ok(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    if (s_modal == MODAL_GAMEOVER) {
        init_new_game();
        nvs_save_game();
    } else {
        s_modal = MODAL_NONE;
    }
    render_ui();
}

static void on_modal_yes(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    init_new_game();
    nvs_save_game();
    render_ui();
}

static void on_modal_no(lv_event_t *e) {
    (void)e;
    if (!s_active) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    s_modal = MODAL_NONE;
    render_ui();
}

/* ============================================================================
 * APP-LIFECYCLE (AppDesc)
 * ========================================================================== */

static lv_obj_t *make_res_pill(lv_obj_t *parent, int ox, int oy, lv_color_t dot_col,
                               lv_obj_t **out_lab) {
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_size(c, 144, 30);
    lv_obj_align(c, LV_ALIGN_TOP_MID, ox, oy);
    lv_obj_set_style_bg_color(c, lv_color_make(24, 19, 26), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 10, 0);
    lv_obj_set_style_border_color(c, lv_color_make(128, 104, 68), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_set_scrollable(c, false);
    lv_obj_set_clickable(c, false);

    lv_obj_t *dot = lv_obj_create(c);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 10, 10);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, dot_col, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_align(dot, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_set_clickable(dot, false);

    lv_obj_t *lab = lv_label_create(c);
    lv_obj_set_style_text_font(lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lab, lv_color_make(244, 234, 212), 0);
    lv_obj_align(lab, LV_ALIGN_LEFT_MID, 26, 0);
    *out_lab = lab;
    return c;
}

static lv_obj_t *make_sm_btn(lv_obj_t *parent, const char *txt, int w, int h,
                             int ox, int oy, lv_event_cb_t cb, void *ud) {
    lv_obj_t *b = app_make_btn(parent, txt, cb, ud);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_TOP_MID, ox, oy);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_t *lab = lv_obj_get_child(b, 0);
    if (lab) {
        lv_obj_set_style_text_font(lab, &lv_font_montserrat_14, 0);
    }
    return b;
}

static void kaiser_app_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load_all();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(16, 12, 18), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    /* Dezenter Pergament-Innenrahmen */
    lv_obj_t *frame = lv_obj_create(s_layer);
    lv_obj_set_size(frame, 444, 444);
    lv_obj_center(frame);
    lv_obj_set_style_radius(frame, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(frame, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(frame, lv_color_make(110, 88, 54), 0);
    lv_obj_set_style_border_width(frame, 2, 0);
    lv_obj_set_clickable(frame, false);
    lv_obj_set_scrollable(frame, false);

    /* Header: Jahr & Rang */
    s_hdr_chip = app_make_chip(s_layer, 1);
    lv_obj_set_size(s_hdr_chip, 244, 24);
    lv_obj_set_style_pad_all(s_hdr_chip, 0, 0);
    lv_obj_align(s_hdr_chip, LV_ALIGN_TOP_MID, 0, 48);
    s_hdr_lab = lv_label_create(s_hdr_chip);
    lv_obj_set_style_text_font(s_hdr_lab, &lv_font_montserrat_16, 0);
    lv_obj_center(s_hdr_lab);

    /* 2x2 Ressourcen-Karten mit farbigen Kennpunkten */
    s_res_chip[0] = make_res_pill(s_layer, -75, 78, lv_color_make(248, 204, 66), &s_res_lab[0]);
    s_res_chip[1] = make_res_pill(s_layer, 75, 78, lv_color_make(216, 178, 92), &s_res_lab[1]);
    s_res_chip[2] = make_res_pill(s_layer, -75, 112, lv_color_make(112, 198, 244), &s_res_lab[2]);
    s_res_chip[3] = make_res_pill(s_layer, 75, 112, lv_color_make(102, 204, 118), &s_res_lab[3]);

    /* Schmale Statuszeile */
    s_stat_chip = app_make_chip(s_layer, 0);
    lv_obj_set_size(s_stat_chip, 304, 24);
    lv_obj_set_style_pad_all(s_stat_chip, 0, 0);
    lv_obj_align(s_stat_chip, LV_ALIGN_TOP_MID, 0, 148);
    s_stat_lab = lv_label_create(s_stat_chip);
    lv_obj_set_style_text_font(s_stat_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_stat_lab, lv_color_make(220, 206, 180), 0);
    lv_obj_center(s_stat_lab);

    /* Tab 0 Preis-Labels */
    s_trade_grain_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_trade_grain_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_trade_grain_lab, lv_color_make(240, 214, 134), 0);
    lv_obj_align(s_trade_grain_lab, LV_ALIGN_TOP_MID, 0, 224);

    s_trade_land_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_trade_land_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_trade_land_lab, lv_color_make(146, 222, 152), 0);
    lv_obj_align(s_trade_land_lab, LV_ALIGN_TOP_MID, 0, 298);

    /* Tab 2 Rang-Karte */
    s_rank_card = lv_obj_create(s_layer);
    lv_obj_set_size(s_rank_card, 296, 92);
    lv_obj_align(s_rank_card, LV_ALIGN_TOP_MID, 0, 222);
    lv_obj_set_style_bg_color(s_rank_card, lv_color_make(24, 19, 26), 0);
    lv_obj_set_style_bg_opa(s_rank_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_rank_card, 12, 0);
    lv_obj_set_style_border_color(s_rank_card, lv_color_make(184, 152, 92), 0);
    lv_obj_set_style_border_width(s_rank_card, 1, 0);
    lv_obj_set_scrollable(s_rank_card, false);
    lv_obj_set_clickable(s_rank_card, false);

    s_rank_card_lab = lv_label_create(s_rank_card);
    lv_obj_set_width(s_rank_card_lab, 274);
    lv_label_set_long_mode(s_rank_card_lab, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_rank_card_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_rank_card_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_rank_card_lab, lv_color_make(244, 232, 206), 0);
    lv_obj_center(s_rank_card_lab);

    /* Modal-Overlay */
    s_modal_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_modal_box, 300, 188);
    lv_obj_align(s_modal_box, LV_ALIGN_TOP_MID, 0, 138);
    lv_obj_set_style_bg_color(s_modal_box, lv_color_make(18, 13, 20), 0);
    lv_obj_set_style_bg_opa(s_modal_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_modal_box, 16, 0);
    lv_obj_set_style_border_color(s_modal_box, lv_color_make(204, 174, 106), 0);
    lv_obj_set_style_border_width(s_modal_box, 2, 0);
    lv_obj_set_scrollable(s_modal_box, false);
    lv_obj_set_clickable(s_modal_box, false);
    app_set_hidden(s_modal_box, 1);

    s_modal_title = lv_label_create(s_modal_box);
    lv_obj_set_style_text_font(s_modal_title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_modal_title, lv_color_make(255, 224, 130), 0);
    lv_obj_align(s_modal_title, LV_ALIGN_TOP_MID, 0, 6);

    s_modal_body = lv_label_create(s_modal_box);
    lv_obj_set_width(s_modal_body, 272);
    lv_label_set_long_mode(s_modal_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_modal_body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_modal_body, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_modal_body, lv_color_make(242, 232, 212), 0);
    lv_obj_align(s_modal_body, LV_ALIGN_TOP_MID, 0, 42);

    /* Touch-Buttons direkt auf Root-Screen */
    s_tab_btn[0] = make_sm_btn(ctx->scr, "Handel", 98, 32, -104, 180, on_tab_btn, (void *)(intptr_t)0);
    s_tab_btn[1] = make_sm_btn(ctx->scr, "Reich", 98, 32, 0, 180, on_tab_btn, (void *)(intptr_t)1);
    s_tab_btn[2] = make_sm_btn(ctx->scr, "Rang", 98, 32, 104, 180, on_tab_btn, (void *)(intptr_t)2);

    s_grain_sell_btn = make_sm_btn(ctx->scr, "-100 Korn", 132, 42, -72, 246, on_grain_trade, (void *)(intptr_t)0);
    s_grain_buy_btn = make_sm_btn(ctx->scr, "+100 Korn", 132, 42, 72, 246, on_grain_trade, (void *)(intptr_t)1);
    s_land_sell_btn = make_sm_btn(ctx->scr, "-10 Land", 132, 42, -72, 320, on_land_trade, (void *)(intptr_t)0);
    s_land_buy_btn = make_sm_btn(ctx->scr, "+10 Land", 132, 42, 72, 320, on_land_trade, (void *)(intptr_t)1);

    s_tax_dn_btn = make_sm_btn(ctx->scr, "Steuer -1%", 142, 40, -76, 228, on_tax_step, (void *)(intptr_t)-1);
    s_tax_up_btn = make_sm_btn(ctx->scr, "Steuer +1%", 142, 40, 76, 228, on_tax_step, (void *)(intptr_t)1);
    s_mill_btn = make_sm_btn(ctx->scr, "Muehle", 142, 40, -76, 276, on_build, (void *)(intptr_t)0);
    s_mkt_btn = make_sm_btn(ctx->scr, "Markt", 142, 40, 76, 276, on_build, (void *)(intptr_t)1);
    s_sol_btn = make_sm_btn(ctx->scr, "+5 Soldaten", 218, 40, 0, 324, on_build, (void *)(intptr_t)2);

    s_top5_btn = make_sm_btn(ctx->scr, "Top 5", 132, 36, 0, 324, on_top5_btn, NULL);

    s_new_btn = make_sm_btn(ctx->scr, "Neu", 76, 40, -96, 380, on_new_btn, NULL);
    lv_obj_set_ext_click_area(s_new_btn, 10);

    s_next_btn = app_make_btn(ctx->scr, "Naechstes Jahr >", on_next_btn, NULL);
    lv_obj_set_size(s_next_btn, 164, 40);
    lv_obj_align(s_next_btn, LV_ALIGN_TOP_MID, 30, 380);
    lv_obj_set_ext_click_area(s_next_btn, 10);
    lv_obj_t *nxlab = lv_obj_get_child(s_next_btn, 0);
    if (nxlab) {
        lv_obj_set_style_text_font(nxlab, &lv_font_montserrat_14, 0);
    }

    s_modal_ok_btn = make_sm_btn(ctx->scr, "WEITER", 168, 40, 0, 276, on_modal_ok, NULL);
    s_modal_yes_btn = make_sm_btn(ctx->scr, "Ja", 112, 40, -64, 276, on_modal_yes, NULL);
    s_modal_no_btn = make_sm_btn(ctx->scr, "Nein", 112, 40, 64, 276, on_modal_no, NULL);

    hide_all_buttons();
}

static void kaiser_app_enter(void) {
    s_active = 1;
    nvs_load_all();
    app_set_hidden(s_layer, 0);
    render_ui();
    ESP_LOGI(TAG, "Pocket Kaiser aktiv (Jahr=%u, Alter=%u, Rang=%u, Best=%u, BestGold=%lu)",
             (unsigned)s_g.year, (unsigned)s_g.age, (unsigned)s_g.rank, (unsigned)s_best_rank,
             (unsigned long)s_best_gold);
}

static void kaiser_app_leave(void) {
    s_active = 0;
    s_modal = MODAL_NONE;
    hs_picker_close();
    nvs_save_game();
    app_set_hidden(s_layer, 1);
    hide_all_buttons();
}

static void kaiser_app_side_key(int dir) {
    if (!s_active) {
        return;
    }
    if (s_modal != MODAL_NONE) {
        if (dir > 0 && s_modal != MODAL_RESET) {
            on_modal_ok(NULL);
        } else if (dir < 0 && s_modal == MODAL_RESET) {
            on_modal_no(NULL);
        }
        return;
    }
    if (dir > 0) {
        advance_year();
    } else if (dir < 0) {
        app_audio_play(APP_SFX_CLICK);
        s_tab = (s_tab + 1) % 3;
        render_ui();
    }
}

const AppDesc k_kaiser_app = {
    .id = "kaiser",
    .title_de = "Pocket Kaiser",
    .title_en = "Pocket Kaiser",
    .subtitle_de = "Reichsverwaltung",
    .subtitle_en = "Kingdom Strategy",
    .accent = 0,
    .init = kaiser_app_init,
    .enter = kaiser_app_enter,
    .leave = kaiser_app_leave,
    .on_side_key = kaiser_app_side_key,
    .tick = NULL,
};
