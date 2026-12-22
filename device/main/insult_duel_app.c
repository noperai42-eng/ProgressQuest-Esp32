#include "insult_duel_app.h"

#include "app_audio.h"
#include "app_lang.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"

#include <stdint.h>
#include <stdio.h>

static const char *TAG = "insult_duel";
static const char *NVS_NS = "pocket_duel";

#define ENEMY_COUNT  3
#define WIN_HITS     3

typedef struct {
    const char *insult_de;
    const char *insult_en;
    const char *reply_de;
    const char *reply_en;
} QuipPair;

typedef struct {
    const char *de;
    const char *en;
} EnemyDef;

static const EnemyDef k_enemies[ENEMY_COUNT] = {
    {"Rostbart der Raufbold",   "Rustbeard the Brawler"},
    {"Kapitaen Klingenfluch",   "Captain Bladebane"},
    {"Baron von Stichwort",     "Baron von Quip"},
};

/* 12 eigene, rechtssichere Fantasy-/Piraten-Spruchpaare (ASCII-sicher) */
static const QuipPair k_quips[] = {
    {"Dein Schwert sieht aus wie ein Brotmesser!",
     "Your sword looks like a butter knife!",
     "Passend -- du bist ja gleich toast!",
     "Fitting -- you are about to be toast!"},
    {"Selbst ein Goblin kaempft eleganter als du!",
     "Even a goblin fights with more grace!",
     "Kein Wunder, ich trainiere mit deinen Ahnen.",
     "No wonder, I spar with your ancestors."},
    {"Nach diesem Kampf wirst du um Gnade winseln!",
     "After this duel you will beg for mercy!",
     "Nur darum, dass dein Mundwerk endlich ruht.",
     "Only for your endless bragging to stop."},
    {"Mein Holzbein hat mehr Schneid als deine Klinge!",
     "My peg leg has more edge than your blade!",
     "Dann pass auf, dass ich kein Kleinholz mache!",
     "Then mind I do not turn it into firewood!"},
    {"Du stolperst ja schon ueber deinen Schatten!",
     "You trip over your very own shadow!",
     "Und du rennst in die Sonne aus Angst davor!",
     "And you flee to the dark in fear of mine!"},
    {"Deine Ruestung klappert wie ein Suppentopf!",
     "Your armor clatters like a soup pot!",
     "Perfekt -- heute serviere ich dir Niederlage.",
     "Perfect -- today I serve you defeat."},
    {"Jeder Seemann lacht ueber deinen Ausfallschritt!",
     "Every sailor laughs at your clumsy lunge!",
     "Nicht mehr, sobald du ueber Bord gehst!",
     "They will stop once you fly overboard!"},
    {"Hast du das Fechten in einer Muehle gelernt?",
     "Did you learn swordplay inside a windmill?",
     "Ja -- darum puste ich dich gleich weg!",
     "Yes -- that is why I blow you away!"},
    {"Ein einziger Hauch und du liegst im Staub!",
     "One tiny puff and you hit the dust!",
     "Bei deinem Atem wuerde jeder umfallen!",
     "With that breath, anyone would faint!"},
    {"Dein Mut ist kleiner als eine Kupfermuenze!",
     "Your courage is smaller than a copper coin!",
     "Doch dein Verstand passt in ein Nadelohr!",
     "Yet your wit fits inside a needle eye!"},
    {"Niemand hier hat je einen schlechteren Duellanten erlebt!",
     "Nobody here has seen a worse duelist!",
     "Offenbar hast du noch nie in einen Spiegel geblickt.",
     "Clearly you have never looked in a mirror."},
    {"Heute endet deine Legende in dieser Taverne!",
     "Today your legend ends inside this tavern!",
     "Und deine wird nicht einmal aufgeschrieben!",
     "And yours was never worth writing down!"},
};

#define QUIP_COUNT ((int)(sizeof(k_quips) / sizeof(k_quips[0])))

static int s_active = 0;
static int s_enemy_idx = 0;
static int s_you_hits = 0;
static int s_enemy_hits = 0;
static int s_cur_quip = 0;
static int s_opt_quip[3] = {0, 1, 2};
static int s_correct_slot = 0;
static int s_phase = 0; /* 0=waehlen, 1=feedback, 2=duell_ende */
static int s_feedback_ticks = 0;
static int s_last_win = 0;
static int s_cur_streak = 0;
static uint32_t s_wins = 0;
static uint32_t s_best_streak = 0;

/* UI */
static lv_obj_t *s_layer;
static lv_obj_t *s_enemy_lab;
static lv_obj_t *s_you_lab;
static lv_obj_t *s_clash_lab;
static lv_obj_t *s_foe_lab;
static lv_obj_t *s_insult_box;
static lv_obj_t *s_insult_lab;
static lv_obj_t *s_fb_lab;
static lv_obj_t *s_rec_lab;
static lv_obj_t *s_opt_btn[3];
static lv_obj_t *s_opt_lab[3];
static lv_obj_t *s_next_btn;

static void nvs_load(void) {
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

static void roll_round(void) {
    int prev = s_cur_quip;
    do {
        s_cur_quip = (int)(esp_random() % (uint32_t)QUIP_COUNT);
    } while (s_cur_quip == prev && QUIP_COUNT > 1);

    int w1 = s_cur_quip;
    int w2 = s_cur_quip;
    while (w1 == s_cur_quip) {
        w1 = (int)(esp_random() % (uint32_t)QUIP_COUNT);
    }
    while (w2 == s_cur_quip || w2 == w1) {
        w2 = (int)(esp_random() % (uint32_t)QUIP_COUNT);
    }

    int q[3] = {s_cur_quip, w1, w2};
    /* Fisher-Yates */
    for (int i = 2; i > 0; i--) {
        int j = (int)(esp_random() % (uint32_t)(i + 1));
        int tmp = q[i];
        q[i] = q[j];
        q[j] = tmp;
    }
    for (int i = 0; i < 3; i++) {
        s_opt_quip[i] = q[i];
        if (q[i] == s_cur_quip) {
            s_correct_slot = i;
        }
    }
    s_phase = 0;
}

static void render_duel(void) {
    if (!s_active) {
        return;
    }
    char buf[96];
    snprintf(buf, sizeof(buf), "%d/%d %s", s_enemy_idx + 1, ENEMY_COUNT,
             app_tr(k_enemies[s_enemy_idx].de, k_enemies[s_enemy_idx].en));
    lv_label_set_text(s_enemy_lab, buf);

    snprintf(buf, sizeof(buf), app_tr("DU %d/%d", "YOU %d/%d"), s_you_hits, WIN_HITS);
    lv_label_set_text(s_you_lab, buf);
    snprintf(buf, sizeof(buf), app_tr("FEIND %d/%d", "FOE %d/%d"), s_enemy_hits, WIN_HITS);
    lv_label_set_text(s_foe_lab, buf);

    snprintf(buf, sizeof(buf), app_tr("Siege: %lu | Serie: %lu", "Wins: %lu | Best: %lu"),
             (unsigned long)s_wins, (unsigned long)s_best_streak);
    lv_label_set_text(s_rec_lab, buf);

    if (s_phase == 2) {
        for (int i = 0; i < 3; i++) {
            app_set_hidden(s_opt_btn[i], 1);
        }
        app_set_hidden(s_next_btn, 0);
        if (s_last_win) {
            if (s_enemy_idx + 1 < ENEMY_COUNT) {
                lv_label_set_text(s_insult_lab,
                                  app_tr("Gegner bezwungen!\nBereit fuer die naechste Runde?",
                                         "Opponent defeated!\nReady for the next challenger?"));
                app_set_btn_text(s_next_btn, app_tr("Naechster Gegner >", "Next Challenger >"));
            } else {
                lv_label_set_text(s_insult_lab,
                                  app_tr("CHAMPION DER TAVERNE!\nAlle 3 Duellanten besiegt!",
                                         "TAVERN CHAMPION!\nAll 3 duelists defeated!"));
                app_set_btn_text(s_next_btn, app_tr("Neues Turnier", "New Tournament"));
            }
            lv_obj_set_style_border_color(s_insult_box, lv_color_make(255, 218, 102), 0);
            app_style_btn(s_next_btn, 1);
        } else {
            lv_label_set_text(s_insult_lab,
                              app_tr("Ausgekontert!\nDeine Klinge muss ruhen.",
                                     "Outwitted!\nYour blade falls silent."));
            lv_obj_set_style_border_color(s_insult_box, lv_color_make(235, 86, 86), 0);
            app_set_btn_text(s_next_btn, app_tr("Nochmal", "Try Again"));
            app_style_btn(s_next_btn, 2);
        }
        lv_label_set_text(s_clash_lab, s_last_win ? "WIN!" : "KO!");
        return;
    }

    app_set_hidden(s_next_btn, 1);
    lv_obj_set_style_border_color(s_insult_box, lv_color_make(196, 158, 92), 0);
    lv_label_set_text(s_insult_lab,
                      app_tr(k_quips[s_cur_quip].insult_de, k_quips[s_cur_quip].insult_en));

    for (int i = 0; i < 3; i++) {
        app_set_hidden(s_opt_btn[i], 0);
        lv_label_set_text(s_opt_lab[i],
                          app_tr(k_quips[s_opt_quip[i]].reply_de, k_quips[s_opt_quip[i]].reply_en));
        if (s_phase == 1) {
            if (i == s_correct_slot) {
                app_style_btn(s_opt_btn[i], 1);
            } else {
                app_style_btn(s_opt_btn[i], 3);
            }
        } else {
            app_style_btn(s_opt_btn[i], 0);
        }
    }
    if (s_phase == 0) {
        lv_label_set_text(s_clash_lab, "><");
        lv_label_set_text(s_fb_lab, app_tr("Waehle den besten Konter!", "Pick the sharpest comeback!"));
        lv_obj_set_style_text_color(s_fb_lab, lv_color_make(212, 198, 174), 0);
    }
}

static void on_opt_btn(lv_event_t *e) {
    if (!s_active || s_phase != 0) {
        return;
    }
    int slot = (int)(intptr_t)lv_event_get_user_data(e);
    if (slot == s_correct_slot) {
        s_you_hits++;
        app_audio_play(APP_SFX_SWORD_CLANG);
        lv_label_set_text(s_clash_lab, "CLANG!");
        lv_label_set_text(s_fb_lab, app_tr("TREFFER! Stark gekontert!", "HIT! Sharp comeback!"));
        lv_obj_set_style_text_color(s_fb_lab, lv_color_make(122, 232, 138), 0);
    } else {
        s_enemy_hits++;
        app_audio_play(APP_SFX_HIT);
        lv_label_set_text(s_clash_lab, "AUTSCH");
        lv_label_set_text(s_fb_lab, app_tr("DANEBEN! Gegentreffer!", "MISS! Enemy strikes!"));
        lv_obj_set_style_text_color(s_fb_lab, lv_color_make(245, 118, 108), 0);
    }
    s_phase = 1;
    s_feedback_ticks = 12; /* ~960ms bei 80ms Tick */
    render_duel();
}

static void on_next_btn(lv_event_t *e) {
    (void)e;
    if (!s_active || s_phase != 2) {
        return;
    }
    app_audio_play(APP_SFX_CLICK);
    if (s_last_win && s_enemy_idx + 1 < ENEMY_COUNT) {
        s_enemy_idx++;
    } else {
        s_enemy_idx = 0;
    }
    s_you_hits = 0;
    s_enemy_hits = 0;
    roll_round();
    render_duel();
}

static void duel_tick(void) {
    if (!s_active || s_phase != 1) {
        return;
    }
    if (s_feedback_ticks > 0) {
        s_feedback_ticks--;
        return;
    }
    if (s_you_hits >= WIN_HITS) {
        s_last_win = 1;
        s_phase = 2;
        s_wins++;
        s_cur_streak++;
        if ((uint32_t)s_cur_streak > s_best_streak) {
            s_best_streak = (uint32_t)s_cur_streak;
        }
        nvs_save();
        app_audio_play(APP_SFX_LEVEL_UP);
    } else if (s_enemy_hits >= WIN_HITS) {
        s_last_win = 0;
        s_phase = 2;
        s_cur_streak = 0;
        app_audio_play(APP_SFX_GAME_OVER);
    } else {
        roll_round();
    }
    render_duel();
}

static void duel_init(const AppHostCtx *ctx) {
    s_active = 0;
    nvs_load();

    s_layer = app_make_layer(ctx->disc);
    lv_obj_set_style_bg_color(s_layer, lv_color_make(16, 12, 18), 0);
    lv_obj_set_style_bg_opa(s_layer, LV_OPA_COVER, 0);

    lv_obj_t *echip = app_make_chip(s_layer, 1);
    lv_obj_set_size(echip, 250, 24);
    lv_obj_set_style_pad_all(echip, 0, 0);
    lv_obj_align(echip, LV_ALIGN_TOP_MID, 0, 46);
    s_enemy_lab = lv_label_create(echip);
    lv_obj_set_style_text_font(s_enemy_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_enemy_lab, lv_color_make(255, 224, 138), 0);
    lv_obj_center(s_enemy_lab);

    s_you_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_you_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_you_lab, lv_color_make(118, 228, 134), 0);
    lv_obj_align(s_you_lab, LV_ALIGN_TOP_MID, -94, 78);

    s_clash_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_clash_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_clash_lab, lv_color_make(255, 218, 112), 0);
    lv_obj_align(s_clash_lab, LV_ALIGN_TOP_MID, 0, 78);

    s_foe_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_foe_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_foe_lab, lv_color_make(244, 112, 108), 0);
    lv_obj_align(s_foe_lab, LV_ALIGN_TOP_MID, 94, 78);

    /* Spruch-Karte */
    s_insult_box = lv_obj_create(s_layer);
    lv_obj_set_size(s_insult_box, 324, 80);
    lv_obj_align(s_insult_box, LV_ALIGN_TOP_MID, 0, 104);
    lv_obj_set_style_bg_color(s_insult_box, lv_color_make(28, 20, 26), 0);
    lv_obj_set_style_bg_opa(s_insult_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_insult_box, 14, 0);
    lv_obj_set_style_border_color(s_insult_box, lv_color_make(196, 158, 92), 0);
    lv_obj_set_style_border_width(s_insult_box, 2, 0);
    lv_obj_set_scrollable(s_insult_box, false);
    lv_obj_set_clickable(s_insult_box, false);

    s_insult_lab = lv_label_create(s_insult_box);
    lv_obj_set_width(s_insult_lab, 296);
    lv_label_set_long_mode(s_insult_lab, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_insult_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s_insult_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_insult_lab, lv_color_make(252, 240, 214), 0);
    lv_obj_center(s_insult_lab);

    s_fb_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_fb_lab, &lv_font_montserrat_14, 0);
    lv_obj_align(s_fb_lab, LV_ALIGN_TOP_MID, 0, 360);

    s_rec_lab = lv_label_create(s_layer);
    lv_obj_set_style_text_font(s_rec_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_rec_lab, lv_color_make(182, 168, 142), 0);
    lv_obj_align(s_rec_lab, LV_ALIGN_TOP_MID, 0, 398);

    /* 3 grosse Antwort-Buttons direkt auf ctx->scr */
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = app_make_btn(ctx->scr, "", on_opt_btn, (void *)(intptr_t)i);
        lv_obj_set_size(b, 304, 46);
        lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 194 + i * 54);
        lv_obj_set_ext_click_area(b, 6);
        lv_obj_t *lab = lv_obj_get_child(b, 0);
        if (lab) {
            lv_obj_set_width(lab, 282);
            lv_label_set_long_mode(lab, LV_LABEL_LONG_WRAP);
            lv_obj_set_style_text_align(lab, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(lab, &lv_font_montserrat_14, 0);
        }
        s_opt_btn[i] = b;
        s_opt_lab[i] = lab;
        app_set_hidden(b, 1);
    }

    s_next_btn = app_make_btn(ctx->scr, "Weiter >", on_next_btn, NULL);
    lv_obj_set_size(s_next_btn, 210, 44);
    lv_obj_align(s_next_btn, LV_ALIGN_TOP_MID, 0, 240);
    app_set_hidden(s_next_btn, 1);
}

static void duel_enter(void) {
    s_active = 1;
    s_enemy_idx = 0;
    s_you_hits = 0;
    s_enemy_hits = 0;
    roll_round();
    app_set_hidden(s_layer, 0);
    render_duel();
    ESP_LOGI(TAG, "Schwert-Spott aktiv (Siege=%lu, Serie=%lu)",
             (unsigned long)s_wins, (unsigned long)s_best_streak);
}

static void duel_leave(void) {
    s_active = 0;
    app_set_hidden(s_layer, 1);
    for (int i = 0; i < 3; i++) {
        app_set_hidden(s_opt_btn[i], 1);
    }
    app_set_hidden(s_next_btn, 1);
}

static void duel_side_key(int dir) {
    if (s_active && s_phase == 2 && dir > 0) {
        on_next_btn(NULL);
    }
}

const AppDesc k_insult_duel_app = {
    .id = "insult_duel",
    .title_de = "Schwert-Spott",
    .title_en = "Sword Quip",
    .subtitle_de = "Beleidigungs-Duell",
    .subtitle_en = "Insult Duel",
    .accent = 0,
    .init = duel_init,
    .enter = duel_enter,
    .leave = duel_leave,
    .on_side_key = duel_side_key,
    .tick = duel_tick,
};
