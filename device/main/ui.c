#include "ui.h"

#include "art.h"
#include "dungeon.h"
#include "esp_log.h"
#include "lvgl.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>

static const char *TAG = "dungeon_d20";

/* ============================================================================
 * UI-OBJEKTE & ANIMATIONSZUSTAND
 * ========================================================================== */

static DungeonState s_g;

static lv_obj_t *s_disc;
static lv_obj_t *s_field_img;
static lv_obj_t *s_portal_ring;
static lv_obj_t *s_hp_arc;

static lv_obj_t *s_fig;
static lv_obj_t *s_wep;
static lv_obj_t *s_helm;
static lv_obj_t *s_shield;
static lv_obj_t *s_enemy;
static lv_obj_t *s_fire;
static lv_obj_t *s_fx;

static lv_obj_t *s_title_chip;
static lv_obj_t *s_title_lab;
static lv_obj_t *s_sub_chip;
static lv_obj_t *s_sub_lab;

static lv_obj_t *s_enemy_chip;
static lv_obj_t *s_enemy_lab;
static lv_obj_t *s_enemy_bar;

static lv_obj_t *s_dice_chip;
static lv_obj_t *s_dice_lab;

static lv_obj_t *s_event_box;
static lv_obj_t *s_event_title;
static lv_obj_t *s_event_body;

/* Buttons (direkt auf aktivem Screen fuer sauberen Touch ohne Clipping) */
static lv_obj_t *s_race_btn[4];
static lv_obj_t *s_cls_btn[4];
static lv_obj_t *s_start_btn;

static lv_obj_t *s_path_btn[3];
static lv_obj_t *s_act_btn[4];
static lv_obj_t *s_continue_btn;

static lv_timer_t *s_anim_tm;
static float s_anim_t = 0.0f;
static int s_hero_lunge = 0;
static int s_enemy_lunge = 0;
static int s_fx_ticks = 0;
static int s_fx_on_hero = 0;

/* Vorwaertsdeklarationen */
static void render_ui(void);

/* ============================================================================
 * HILFSFUNKTIONEN FUER LVGL-WIDGETS & FX
 * ========================================================================== */

static void set_hidden(lv_obj_t *o, int hide) {
    if (o) {
        lv_obj_set_hidden(o, hide ? true : false);
    }
}

static void set_img(lv_obj_t *o, const lv_image_dsc_t *src, int show) {
    if (!o) {
        return;
    }
    if (src && show) {
        lv_image_set_src(o, src);
        lv_obj_set_hidden(o, false);
    } else {
        lv_obj_set_hidden(o, true);
    }
}

static void set_btn_text(lv_obj_t *btn, const char *txt) {
    if (!btn) {
        return;
    }
    lv_obj_t *lab = lv_obj_get_child(btn, 0);
    if (lab) {
        lv_label_set_text(lab, txt);
    }
}

static void style_btn(lv_obj_t *b, int accent) {
    /* accent: 0=Standard, 1=Gold/Aktiv, 2=Rot/Boss, 3=Deaktiviert */
    lv_color_t bg = lv_color_make(20, 16, 22);
    lv_color_t bd = lv_color_make(190, 160, 96);
    if (accent == 1) {
        bg = lv_color_make(94, 66, 32);
        bd = lv_color_make(255, 218, 128);
    } else if (accent == 2) {
        bg = lv_color_make(108, 28, 28);
        bd = lv_color_make(255, 130, 110);
    } else if (accent == 3) {
        bg = lv_color_make(24, 22, 26);
        bd = lv_color_make(84, 78, 72);
    }
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_border_color(b, bd, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_pad_all(b, 4, 0);
}

static lv_obj_t *make_chip(lv_obj_t *parent, int border) {
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_style_bg_color(c, lv_color_make(10, 8, 14), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_90, 0);
    lv_obj_set_style_radius(c, 12, 0);
    lv_obj_set_style_border_color(c, lv_color_make(190, 160, 96), 0);
    lv_obj_set_style_border_width(c, border ? 1 : 0, 0);
    lv_obj_set_style_pad_hor(c, 12, 0);
    lv_obj_set_style_pad_ver(c, 5, 0);
    lv_obj_set_scrollable(c, false);
    lv_obj_set_clickable(c, false);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    return c;
}

static lv_obj_t *make_btn(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, void *ud) {
    lv_obj_t *b = lv_button_create(parent);
    style_btn(b, 0);
    lv_obj_set_clickable(b, true);
    lv_obj_set_scrollable(b, false);
    /* Grosszuegige Touch-Flaeche + LV_EVENT_PRESSED statt CLICKED fuer rundes Display */
    lv_obj_set_ext_click_area(b, 16);
    lv_obj_t *lab = lv_label_create(b);
    lv_label_set_text(lab, txt);
    lv_obj_set_style_text_color(lab, lv_color_make(255, 244, 220), 0);
    lv_obj_set_style_text_font(lab, &lv_font_montserrat_16, 0);
    lv_obj_set_clickable(lab, false);
    lv_obj_center(lab);
    lv_obj_add_event_cb(b, cb, LV_EVENT_PRESSED, ud);
    return b;
}

static const lv_image_dsc_t *fx_image(DungeonFx fx) {
    switch (fx) {
    case DUNGEON_FX_SLASH:
        return tami_art_fx_slash();
    case DUNGEON_FX_SPARK:
        return tami_art_fx_spark();
    case DUNGEON_FX_DUST:
        return tami_art_fx_dust();
    case DUNGEON_FX_COINS:
        return tami_art_fx_coins();
    default:
        return NULL;
    }
}

static void apply_feedback(const DungeonFeedback *fb) {
    if (!fb) {
        return;
    }
    if (fb->hero_lunge) {
        s_hero_lunge = 5;
    }
    if (fb->enemy_lunge) {
        s_enemy_lunge = 5;
    }
    const lv_image_dsc_t *img = fx_image(fb->fx);
    if (s_fx && img) {
        lv_image_set_src(s_fx, img);
        lv_obj_set_hidden(s_fx, false);
        lv_obj_set_style_opa(s_fx, LV_OPA_COVER, 0);
        s_fx_ticks = 6; /* ~480ms sichtbar */
        s_fx_on_hero = fb->fx_on_hero;
    }
}

/* ============================================================================
 * TOUCH-CALLBACKS (alle ueber LV_EVENT_PRESSED)
 * ========================================================================== */

static void on_race_pick(lv_event_t *e) {
    dungeon_select_race(&s_g, (int)(intptr_t)lv_event_get_user_data(e));
    render_ui();
}

static void on_cls_pick(lv_event_t *e) {
    dungeon_select_class(&s_g, (int)(intptr_t)lv_event_get_user_data(e));
    render_ui();
}

static void on_start_btn(lv_event_t *e) {
    (void)e;
    dungeon_start_run(&s_g);
    render_ui();
}

static void on_path_btn(lv_event_t *e) {
    DungeonFeedback fb;
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    dungeon_choose_path(&s_g, idx, &fb);
    apply_feedback(&fb);
    render_ui();
}

static void on_combat_btn(lv_event_t *e) {
    if (s_g.screen != DUNGEON_SCR_COMBAT) {
        return;
    }
    DungeonFeedback fb;
    int act = (int)(intptr_t)lv_event_get_user_data(e);
    if (act == 0) {
        dungeon_combat_attack(&s_g, 0, &fb);
    } else if (act == 1) {
        dungeon_combat_block(&s_g, &fb);
    } else if (act == 2) {
        dungeon_combat_attack(&s_g, 1, &fb);
    } else if (act == 3) {
        dungeon_combat_potion(&s_g, &fb);
    } else {
        return;
    }
    apply_feedback(&fb);
    render_ui();
}

static void on_continue_btn(lv_event_t *e) {
    (void)e;
    dungeon_continue(&s_g);
    render_ui();
}

/* ============================================================================
 * RENDERING & ANIMATION
 * ========================================================================== */

static void apply_hero_gear_art(void) {
    int in_create = (s_g.screen == DUNGEON_SCR_CREATE);
    const lv_image_dsc_t *fig = tami_art_figure(
        in_create ? dungeon_race_value(s_g.pick_race) : s_g.race,
        in_create ? 0 : s_g.armor_tier);
    set_img(s_fig, fig, fig != NULL);

    if (in_create || s_g.screen == DUNGEON_SCR_DEAD) {
        set_img(s_wep, NULL, 0);
        set_img(s_helm, NULL, 0);
        set_img(s_shield, NULL, 0);
        return;
    }

    const lv_image_dsc_t *w = NULL;
    if (s_g.weapon_tier == 0) {
        w = tami_art_weapon(TAMI_LOOK_STICK);
    } else if (s_g.weapon_tier == 1) {
        w = tami_art_weapon(TAMI_LOOK_HATCHET);
    } else if (s_g.weapon_tier == 2) {
        w = tami_art_weapon(TAMI_LOOK_SPEAR);
    } else if (s_g.weapon_tier >= 3) {
        w = tami_art_weapon(TAMI_LOOK_BLADE);
    }
    set_img(s_wep, w, w != NULL);

    const lv_image_dsc_t *h = NULL;
    if (s_g.helm_tier == 1) {
        h = tami_art_helm(TAMI_LOOK_CAP);
    } else if (s_g.helm_tier == 2) {
        h = tami_art_helm(TAMI_LOOK_COIF);
    } else if (s_g.helm_tier >= 3) {
        h = tami_art_helm(TAMI_LOOK_HELM);
    }
    set_img(s_helm, h, h != NULL);

    const lv_image_dsc_t *sh = NULL;
    if (s_g.shield_tier == 1) {
        sh = tami_art_shield(TAMI_LOOK_SHIELD);
    } else if (s_g.shield_tier >= 2) {
        sh = tami_art_shield(TAMI_LOOK_SHIELD_TOWER);
    }
    set_img(s_shield, sh, sh != NULL);
}

static void position_sprites(int bob, int advance_anim) {
    /* Niemals lv_image_set_rotation / lv_image_set_scale auf RGB565A8 im runden Clip! */
    int fx = (s_g.screen == DUNGEON_SCR_COMBAT) ? -72 : 0;
    int fy = (s_g.screen == DUNGEON_SCR_CREATE) ? -48 :
             (s_g.screen == DUNGEON_SCR_COMBAT ? -14 : -26);
    if (s_hero_lunge > 0) {
        fx += s_hero_lunge * 6;
        if (advance_anim) {
            s_hero_lunge--;
        }
    }
    lv_obj_align(s_fig, LV_ALIGN_CENTER, fx, fy + bob);

    if (s_g.screen != DUNGEON_SCR_CREATE && s_g.screen != DUNGEON_SCR_DEAD) {
        int sdx = (s_g.shield_tier >= 2) ? -44 : -40;
        int wdx = (s_g.weapon_tier == 0) ? 32 : (s_g.weapon_tier == 1 ? 36 : 34);
        int wdy = (s_g.weapon_tier == 0) ? 22 :
                  (s_g.weapon_tier == 1) ? 25 :
                  (s_g.weapon_tier == 2) ? 21 : 28;
        int hdy = (s_g.helm_tier == 1) ? -63 : (s_g.helm_tier == 2 ? -44 : -53);
        lv_obj_align(s_shield, LV_ALIGN_CENTER, fx + sdx, fy + bob + 11);
        lv_obj_align(s_wep, LV_ALIGN_CENTER, fx + wdx, fy + bob + wdy);
        lv_obj_align(s_helm, LV_ALIGN_CENTER, fx, fy + bob + hdy);
    }

    if (s_g.screen == DUNGEON_SCR_COMBAT) {
        int ex = 88;
        int ey = -4 - bob;
        if (s_enemy_lunge > 0) {
            ex -= s_enemy_lunge * 6;
            if (advance_anim) {
                s_enemy_lunge--;
            }
        }
        lv_obj_align(s_enemy, LV_ALIGN_CENTER, ex, ey);
    }

    if (s_g.screen == DUNGEON_SCR_EVENT && s_g.event_is_camp) {
        lv_obj_align(s_fire, LV_ALIGN_CENTER, 76, 10);
        int fopa = 210 + (int)(sinf(s_anim_t * 7.0f) * 40.0f);
        lv_obj_set_style_opa(s_fire, (lv_opa_t)fopa, 0);
    }

    if (s_fx_ticks > 0) {
        lv_obj_align(s_fx, LV_ALIGN_CENTER, s_fx_on_hero ? -68 : 82, -10);
        lv_obj_set_style_opa(s_fx, (lv_opa_t)(s_fx_ticks * 42), 0);
        if (advance_anim) {
            s_fx_ticks--;
            if (s_fx_ticks == 0) {
                lv_obj_set_hidden(s_fx, true);
            }
        }
    }
}

static void render_ui(void) {
    char buf[128];
    DungeonScreen scr = s_g.screen;

    for (int i = 0; i < 4; i++) {
        set_hidden(s_race_btn[i], scr != DUNGEON_SCR_CREATE);
        set_hidden(s_cls_btn[i], scr != DUNGEON_SCR_CREATE);
        set_hidden(s_act_btn[i], scr != DUNGEON_SCR_COMBAT);
    }
    set_hidden(s_start_btn, scr != DUNGEON_SCR_CREATE);
    for (int i = 0; i < 3; i++) {
        set_hidden(s_path_btn[i], 1);
    }
    set_hidden(s_continue_btn, scr != DUNGEON_SCR_EVENT && scr != DUNGEON_SCR_DEAD);
    set_hidden(s_enemy_chip, scr != DUNGEON_SCR_COMBAT);
    set_hidden(s_enemy_bar, scr != DUNGEON_SCR_COMBAT);
    set_hidden(s_dice_chip, scr != DUNGEON_SCR_COMBAT && scr != DUNGEON_SCR_PATH);
    set_hidden(s_event_box, scr != DUNGEON_SCR_EVENT && scr != DUNGEON_SCR_DEAD);
    set_hidden(s_hp_arc, scr == DUNGEON_SCR_CREATE);

    /* Hintergrund & Portal-Ring */
    if (scr == DUNGEON_SCR_CREATE || scr == DUNGEON_SCR_DEAD) {
        set_img(s_field_img, tami_art_portal_void(), 1);
        set_img(s_portal_ring, tami_art_portal_ring(), 0);
    } else {
        set_img(s_field_img, tami_art_field(dungeon_current_biome(&s_g)), 1);
        set_img(s_portal_ring, tami_art_portal_ring(), 1);
    }

    apply_hero_gear_art();

    /* HP-Bogen aussen am runden Display */
    if (scr != DUNGEON_SCR_CREATE) {
        int pct = (s_g.hp_max > 0) ? (s_g.hp * 100) / s_g.hp_max : 0;
        lv_arc_set_value(s_hp_arc, pct);
        lv_color_t hc = (pct > 50) ? lv_color_make(96, 210, 110) :
                        (pct > 25) ? lv_color_make(240, 180, 60) :
                                     lv_color_make(230, 70, 70);
        lv_obj_set_style_arc_color(s_hp_arc, hc, LV_PART_INDICATOR);
    }

    /* Gegner & Lagerfeuer Sprites */
    if (scr == DUNGEON_SCR_COMBAT) {
        const lv_image_dsc_t *mob = tami_art_mob(s_g.enemy_fam);
        if (!mob) {
            mob = tami_art_enemy();
        }
        set_img(s_enemy, mob, 1);
        set_img(s_fire, NULL, 0);
    } else if (scr == DUNGEON_SCR_EVENT && s_g.event_is_camp) {
        set_img(s_enemy, NULL, 0);
        set_img(s_fire, tami_art_campfire(), 1);
    } else {
        set_img(s_enemy, NULL, 0);
        set_img(s_fire, NULL, 0);
    }

    /* Screen-spezifische Texte & Buttons */
    if (scr == DUNGEON_SCR_CREATE) {
        int hp = 0, ac = 0, atk = 0;
        dungeon_preview_stats(s_g.pick_race, s_g.pick_cls, &hp, &ac, &atk);
        lv_label_set_text(s_title_lab, "DUNGEON D20");
        snprintf(buf, sizeof(buf), "%s %s | HP %d AC %d +%d",
                 dungeon_race_name(s_g.pick_race), dungeon_cls_name(s_g.pick_cls), hp, ac, atk);
        lv_label_set_text(s_sub_lab, buf);
        for (int i = 0; i < 4; i++) {
            style_btn(s_race_btn[i], i == s_g.pick_race ? 1 : 0);
            style_btn(s_cls_btn[i], i == s_g.pick_cls ? 1 : 0);
        }
        style_btn(s_start_btn, 1);
    } else {
        snprintf(buf, sizeof(buf), "Ebene %d  Raum %d/5  Lv %d", s_g.depth, s_g.room, s_g.level);
        lv_label_set_text(s_title_lab, buf);
        snprintf(buf, sizeof(buf), "HP %d/%d  AC %d  G %d",
                 s_g.hp, s_g.hp_max, dungeon_player_ac(&s_g), s_g.gold);
        lv_label_set_text(s_sub_lab, buf);
    }

    if (scr == DUNGEON_SCR_PATH) {
        lv_label_set_text(s_dice_lab, s_g.banner);
        for (int i = 0; i < s_g.choice_count; i++) {
            DungeonRoomType rt = s_g.choices[i];
            set_btn_text(s_path_btn[i], dungeon_room_label(rt));
            style_btn(s_path_btn[i],
                      (rt == DUNGEON_ROOM_BOSS) ? 2 : (rt == DUNGEON_ROOM_CAMP ? 1 : 0));
            set_hidden(s_path_btn[i], 0);
            if (s_g.choice_count == 1) {
                lv_obj_set_size(s_path_btn[0], 210, 54);
                lv_obj_align(s_path_btn[0], LV_ALIGN_TOP_MID, 0, 316);
            } else if (i == 0) {
                lv_obj_set_size(s_path_btn[0], 144, 48);
                lv_obj_align(s_path_btn[0], LV_ALIGN_TOP_MID, -78, 296);
            } else if (i == 1) {
                lv_obj_set_size(s_path_btn[1], 144, 48);
                lv_obj_align(s_path_btn[1], LV_ALIGN_TOP_MID, 78, 296);
            } else {
                lv_obj_set_size(s_path_btn[2], 184, 46);
                lv_obj_align(s_path_btn[2], LV_ALIGN_TOP_MID, 0, 354);
            }
        }
    } else if (scr == DUNGEON_SCR_COMBAT) {
        snprintf(buf, sizeof(buf), "%s %d/%d\n%s",
                 s_g.enemy_name, s_g.enemy_hp, s_g.enemy_hp_max, dungeon_intent_label(&s_g));
        lv_label_set_text(s_enemy_lab, buf);
        int epct = (s_g.enemy_hp_max > 0) ? (s_g.enemy_hp * 100) / s_g.enemy_hp_max : 0;
        lv_bar_set_value(s_enemy_bar, epct, LV_ANIM_OFF);

        lv_label_set_text(s_dice_lab, s_g.banner);

        set_btn_text(s_act_btn[0], "Angriff");
        style_btn(s_act_btn[0], 1);

        set_btn_text(s_act_btn[1], "Blocken");
        style_btn(s_act_btn[1], 0);

        if (s_g.spec_cd > 0) {
            snprintf(buf, sizeof(buf), "Spezial (%d)", s_g.spec_cd);
            style_btn(s_act_btn[2], 3);
        } else {
            snprintf(buf, sizeof(buf), "%s", dungeon_spec_name(dungeon_cls_index(s_g.cls)));
            style_btn(s_act_btn[2], 2);
        }
        set_btn_text(s_act_btn[2], buf);

        snprintf(buf, sizeof(buf), "Trank (%d)", s_g.potions);
        set_btn_text(s_act_btn[3], buf);
        style_btn(s_act_btn[3], s_g.potions > 0 ? 0 : 3);
    } else if (scr == DUNGEON_SCR_EVENT || scr == DUNGEON_SCR_DEAD) {
        lv_label_set_text(s_event_title, s_g.event_title);
        lv_label_set_text(s_event_body, s_g.event_body);
        set_btn_text(s_continue_btn, (scr == DUNGEON_SCR_DEAD) ? "NEUER RUN" : "WEITER");
        style_btn(s_continue_btn, (scr == DUNGEON_SCR_DEAD) ? 2 : 1);
    }

    position_sprites((int)(sinf(s_anim_t * 2.4f) * 3.0f), 0);
}

static void on_anim_timer(lv_timer_t *tm) {
    (void)tm;
    s_anim_t += 0.10f;
    int bob = (int)(sinf(s_anim_t * 2.4f) * 3.0f);
    position_sprites(bob, 1);
}

/* ============================================================================
 * OEFFENTLICHE UI-API (kompatibel zur bestehenden main.c)
 * ========================================================================== */

void tami_ui_init(TamiAdventurer *adv, TamiRng *rng, int64_t *now) {
    (void)adv;
    (void)rng;
    (void)now;

    dungeon_init(&s_g);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* Runde 466x466 Spielflaeche */
    s_disc = lv_obj_create(scr);
    lv_obj_set_size(s_disc, 466, 466);
    lv_obj_center(s_disc);
    lv_obj_set_style_radius(s_disc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_disc, true, 0);
    lv_obj_set_style_border_width(s_disc, 0, 0);
    lv_obj_set_style_pad_all(s_disc, 0, 0);
    lv_obj_set_style_bg_color(s_disc, lv_color_make(14, 12, 18), 0);
    lv_obj_set_scrollable(s_disc, false);
    lv_obj_set_clickable(s_disc, false);

    s_field_img = lv_image_create(s_disc);
    lv_obj_center(s_field_img);
    lv_obj_set_clickable(s_field_img, false);

    s_portal_ring = lv_image_create(s_disc);
    lv_obj_center(s_portal_ring);
    lv_obj_set_clickable(s_portal_ring, false);

    /* Aeusserer HP-Ring */
    s_hp_arc = lv_arc_create(s_disc);
    lv_obj_set_size(s_hp_arc, 452, 452);
    lv_obj_center(s_hp_arc);
    lv_arc_set_rotation(s_hp_arc, 270);
    lv_arc_set_bg_angles(s_hp_arc, 0, 360);
    lv_arc_set_range(s_hp_arc, 0, 100);
    lv_arc_set_value(s_hp_arc, 100);
    lv_obj_set_clickable(s_hp_arc, false);
    lv_obj_remove_style(s_hp_arc, NULL, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s_hp_arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(s_hp_arc, 0, 0);
    lv_obj_set_style_arc_width(s_hp_arc, 7, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_hp_arc, lv_color_make(36, 28, 30), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_hp_arc, 7, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_hp_arc, lv_color_make(96, 210, 110), LV_PART_INDICATOR);

    /* Sprites: Held, Ausruestung, Gegner, Lagerfeuer, FX */
    s_fig = lv_image_create(s_disc);
    lv_obj_set_clickable(s_fig, false);
    s_shield = lv_image_create(s_disc);
    lv_obj_set_clickable(s_shield, false);
    s_wep = lv_image_create(s_disc);
    lv_obj_set_clickable(s_wep, false);
    s_helm = lv_image_create(s_disc);
    lv_obj_set_clickable(s_helm, false);
    s_enemy = lv_image_create(s_disc);
    lv_obj_set_clickable(s_enemy, false);
    s_fire = lv_image_create(s_disc);
    lv_obj_set_clickable(s_fire, false);
    s_fx = lv_image_create(s_disc);
    lv_obj_set_clickable(s_fx, false);
    lv_obj_set_hidden(s_fx, true);

    /* Obere HUD-Chips */
    s_title_chip = make_chip(s_disc, 0);
    lv_obj_align(s_title_chip, LV_ALIGN_TOP_MID, 0, 26);
    s_title_lab = lv_label_create(s_title_chip);
    lv_obj_set_style_text_color(s_title_lab, lv_color_make(255, 236, 176), 0);
    lv_obj_set_style_text_font(s_title_lab, &lv_font_montserrat_16, 0);
    lv_obj_center(s_title_lab);

    s_sub_chip = make_chip(s_disc, 0);
    lv_obj_align(s_sub_chip, LV_ALIGN_TOP_MID, 0, 58);
    s_sub_lab = lv_label_create(s_sub_chip);
    lv_obj_set_style_text_color(s_sub_lab, lv_color_make(235, 224, 198), 0);
    lv_obj_set_style_text_font(s_sub_lab, &lv_font_montserrat_14, 0);
    lv_obj_center(s_sub_lab);

    /* Gegner-Info & HP-Balken im Kampf */
    s_enemy_chip = make_chip(s_disc, 1);
    lv_obj_align(s_enemy_chip, LV_ALIGN_TOP_MID, 72, 92);
    s_enemy_lab = lv_label_create(s_enemy_chip);
    lv_obj_set_style_text_color(s_enemy_lab, lv_color_make(255, 210, 190), 0);
    lv_obj_set_style_text_font(s_enemy_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(s_enemy_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_enemy_lab);

    s_enemy_bar = lv_bar_create(s_disc);
    lv_obj_set_size(s_enemy_bar, 128, 10);
    lv_bar_set_range(s_enemy_bar, 0, 100);
    lv_obj_align(s_enemy_bar, LV_ALIGN_TOP_MID, 72, 144);
    lv_obj_set_clickable(s_enemy_bar, false);
    lv_obj_set_style_bg_color(s_enemy_bar, lv_color_make(40, 16, 18), 0);
    lv_obj_set_style_bg_color(s_enemy_bar, lv_color_make(220, 64, 64), LV_PART_INDICATOR);

    /* W20-Wurf / Kampflog-Banner */
    s_dice_chip = make_chip(s_disc, 1);
    lv_obj_set_width(s_dice_chip, 336);
    lv_obj_align(s_dice_chip, LV_ALIGN_TOP_MID, 0, 232);
    s_dice_lab = lv_label_create(s_dice_chip);
    lv_obj_set_width(s_dice_lab, 312);
    lv_label_set_long_mode(s_dice_lab, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_dice_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_dice_lab, lv_color_make(255, 240, 196), 0);
    lv_obj_set_style_text_font(s_dice_lab, &lv_font_montserrat_14, 0);
    lv_obj_center(s_dice_lab);

    /* Event- & Game-Over-Karte */
    s_event_box = lv_obj_create(s_disc);
    lv_obj_set_size(s_event_box, 324, 152);
    lv_obj_align(s_event_box, LV_ALIGN_TOP_MID, 0, 194);
    lv_obj_set_style_bg_color(s_event_box, lv_color_make(12, 10, 16), 0);
    lv_obj_set_style_bg_opa(s_event_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_event_box, 16, 0);
    lv_obj_set_style_border_color(s_event_box, lv_color_make(210, 176, 104), 0);
    lv_obj_set_style_border_width(s_event_box, 2, 0);
    lv_obj_set_scrollable(s_event_box, false);
    lv_obj_set_clickable(s_event_box, false);

    s_event_title = lv_label_create(s_event_box);
    lv_obj_set_style_text_color(s_event_title, lv_color_make(255, 224, 130), 0);
    lv_obj_set_style_text_font(s_event_title, &lv_font_montserrat_20, 0);
    lv_obj_align(s_event_title, LV_ALIGN_TOP_MID, 0, 2);

    s_event_body = lv_label_create(s_event_box);
    lv_obj_set_width(s_event_body, 296);
    lv_label_set_long_mode(s_event_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_event_body, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_event_body, lv_color_make(240, 232, 212), 0);
    lv_obj_set_style_text_font(s_event_body, &lv_font_montserrat_14, 0);
    lv_obj_align(s_event_body, LV_ALIGN_TOP_MID, 0, 34);

    /* Buttons fuer Charakterwahl */
    static const int rx[4] = {-64, 64, -64, 64};
    static const int ry[4] = {216, 216, 260, 260};
    for (int i = 0; i < 4; i++) {
        s_race_btn[i] = make_btn(scr, dungeon_race_name(i), on_race_pick, (void *)(intptr_t)i);
        lv_obj_set_size(s_race_btn[i], 118, 38);
        lv_obj_align(s_race_btn[i], LV_ALIGN_TOP_MID, rx[i], ry[i]);
    }
    static const int cy[4] = {308, 308, 352, 352};
    for (int i = 0; i < 4; i++) {
        s_cls_btn[i] = make_btn(scr, dungeon_cls_name(i), on_cls_pick, (void *)(intptr_t)i);
        lv_obj_set_size(s_cls_btn[i], 118, 38);
        lv_obj_align(s_cls_btn[i], LV_ALIGN_TOP_MID, rx[i], cy[i]);
    }
    s_start_btn = make_btn(scr, "START", on_start_btn, NULL);
    lv_obj_set_size(s_start_btn, 160, 42);
    lv_obj_align(s_start_btn, LV_ALIGN_TOP_MID, 0, 400);

    /* Buttons fuer Weg-Auswahl */
    for (int i = 0; i < 3; i++) {
        s_path_btn[i] = make_btn(scr, "Weg", on_path_btn, (void *)(intptr_t)i);
        lv_obj_set_hidden(s_path_btn[i], true);
    }

    /* Buttons fuer Kampf (2x2 grosses Grid unten) */
    static const int ax[4] = {-76, 76, -76, 76};
    static const int ay[4] = {292, 292, 348, 348};
    for (int i = 0; i < 4; i++) {
        s_act_btn[i] = make_btn(scr, "Akt", on_combat_btn, (void *)(intptr_t)i);
        lv_obj_set_size(s_act_btn[i], 144, 48);
        lv_obj_align(s_act_btn[i], LV_ALIGN_TOP_MID, ax[i], ay[i]);
        lv_obj_set_hidden(s_act_btn[i], true);
    }

    /* Weiter / Neuer Run Button */
    s_continue_btn = make_btn(scr, "WEITER", on_continue_btn, NULL);
    lv_obj_set_size(s_continue_btn, 186, 48);
    lv_obj_align(s_continue_btn, LV_ALIGN_TOP_MID, 0, 362);
    lv_obj_set_hidden(s_continue_btn, true);

    s_anim_tm = lv_timer_create(on_anim_timer, 80, NULL);
    render_ui();
    ESP_LOGI(TAG, "Dungeon D20 bereit");
}

/* Seitentasten: PWR (+1) = Start / Weg 1 / Angriff / Weiter, BOOT (-1) = Weg 2 / Blocken */
void tami_ui_side_key(int dir) {
    DungeonFeedback fb;
    if (s_g.screen == DUNGEON_SCR_CREATE && dir > 0) {
        dungeon_start_run(&s_g);
        render_ui();
    } else if (s_g.screen == DUNGEON_SCR_PATH) {
        int pick = (dir > 0) ? 0 : 1;
        if (pick < s_g.choice_count) {
            dungeon_choose_path(&s_g, pick, &fb);
            apply_feedback(&fb);
            render_ui();
        }
    } else if (s_g.screen == DUNGEON_SCR_COMBAT) {
        if (dir > 0) {
            dungeon_combat_attack(&s_g, 0, &fb);
        } else {
            dungeon_combat_block(&s_g, &fb);
        }
        apply_feedback(&fb);
        render_ui();
    } else if ((s_g.screen == DUNGEON_SCR_EVENT || s_g.screen == DUNGEON_SCR_DEAD) && dir > 0) {
        dungeon_continue(&s_g);
        render_ui();
    }
}

/* Kompatibilitaets-Stubs fuer main.c (klemmen die alte Idle-Sim ab) */
int tami_ui_hatched(void) { return 0; }
int tami_ui_menu_open(void) { return 0; }
void tami_ui_refresh(const TamiAdventurer *adv) { (void)adv; }
void tami_ui_on_report(const TamiReport *r) { (void)r; }
void tami_ui_do_hatch(TamiPeople p, TamiCalling c) { (void)p; (void)c; }
void tami_ui_resume(void) {}
void tami_ui_show_roster(void) {}
void tami_ui_unhatch(void) {}
