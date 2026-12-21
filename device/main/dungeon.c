#include "dungeon.h"

#include "esp_random.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    uint8_t mob_family; /* Index 0..13 fuer tami_art_mob() */
    int base_hp;
    int base_ac;
    int base_dmg;
    int is_boss;
} MonsterDef;

/* 14 Monster-Familien passend zu main/embed/mob_*.img */
static const MonsterDef k_mobs[] = {
    {"Gnoll",        0,  16, 11, 5, 0},
    {"Keiler",       1,  18, 10, 6, 0},
    {"Nachtmotte",   3,  14, 12, 5, 0},
    {"Speerwache",   4,  20, 12, 6, 0},
    {"Schattenrabe", 5,  15, 13, 5, 0},
    {"Sumpfaal",     6,  19, 11, 6, 0},
    {"Ascheratte",   7,  14, 11, 4, 0},
    {"Wolf",         8,  17, 12, 6, 0},
    {"Riesenspinne", 9,  21, 12, 7, 0},
    {"Bandit",       11, 20, 12, 7, 0},
};

static const MonsterDef k_bosses[] = {
    {"Oger-Koenig",  10, 42, 13, 10, 1},
    {"Gruft-Wight",  2,  46, 14, 11, 1},
    {"Sumpf-Hexe",   13, 44, 13, 12, 1},
    {"Uralter Wyrm", 12, 54, 15, 13, 1},
};

static const char *const k_race_names[4] = {
    "Mensch", "Ork", "Elf", "Untoter"
};

static const TamiPeople k_race_vals[4] = {
    TAMI_PEOPLE_HUMAN, TAMI_PEOPLE_ORC, TAMI_PEOPLE_ELF, TAMI_PEOPLE_UNDEAD
};

static const char *const k_cls_names[4] = {
    "Krieger", "Jaeger", "Magier", "Schurke"
};

static const TamiCalling k_cls_vals[4] = {
    TAMI_CALL_WARRIOR, TAMI_CALL_RANGER, TAMI_CALL_MAGE, TAMI_CALL_ROGUE
};

static const char *const k_spec_names[4] = {
    "Schildstoss", "Meisterschuss", "Feuerball", "Doppelschlag"
};

static int rng_range(int lo, int hi) {
    if (hi <= lo) {
        return lo;
    }
    return lo + (int)(esp_random() % (uint32_t)(hi - lo + 1));
}

static int roll_d20(void) {
    return rng_range(1, 20);
}

static void clear_feedback(DungeonFeedback *fb) {
    if (fb) {
        memset(fb, 0, sizeof(*fb));
    }
}

static void set_fx(DungeonFeedback *fb, DungeonFx fx, int on_hero) {
    if (fb) {
        fb->fx = fx;
        fb->fx_on_hero = on_hero;
    }
}

static void apply_starting_loadout(DungeonState *g, int race_idx, int cls_idx) {
    g->race = dungeon_race_value(race_idx);
    g->cls = dungeon_cls_value(cls_idx);
    g->armor_tier = 0;
    g->weapon_tier = 0;
    g->helm_tier = 0;
    g->shield_tier = 0;

    switch (g->cls) {
    case TAMI_CALL_WARRIOR:
        g->hp_max = 32;
        g->base_ac = 13;
        g->atk_bonus = 4;
        g->dmg_min = 6;
        g->dmg_max = 9;
        g->potions = 2;
        g->weapon_tier = 1;
        g->shield_tier = 1; /* Startet mit Rundschild */
        break;
    case TAMI_CALL_RANGER:
        g->hp_max = 26;
        g->base_ac = 13;
        g->atk_bonus = 5;
        g->dmg_min = 5;
        g->dmg_max = 8;
        g->potions = 2;
        g->weapon_tier = 1;
        break;
    case TAMI_CALL_MAGE:
        g->hp_max = 23;
        g->base_ac = 11;
        g->atk_bonus = 4;
        g->dmg_min = 6;
        g->dmg_max = 10;
        g->potions = 3;
        g->weapon_tier = 0; /* Zauberstab */
        break;
    default: /* TAMI_CALL_ROGUE */
        g->hp_max = 25;
        g->base_ac = 14;
        g->atk_bonus = 5;
        g->dmg_min = 5;
        g->dmg_max = 8;
        g->potions = 2;
        g->weapon_tier = 1;
        break;
    }

    if (g->race == TAMI_PEOPLE_HUMAN) {
        g->hp_max += 3;
        g->atk_bonus += 1;
    } else if (g->race == TAMI_PEOPLE_ORC) {
        g->hp_max += 2;
    } else if (g->race == TAMI_PEOPLE_ELF) {
        g->base_ac += 1;
        g->potions += 1;
    }
}

int dungeon_player_ac(const DungeonState *g) {
    int ac = g->base_ac;
    if (g->armor_tier == 1) {
        ac += 1;
    } else if (g->armor_tier == 2) {
        ac += 2;
    } else if (g->armor_tier >= 3) {
        ac += 4;
    }
    if (g->helm_tier >= 3) {
        ac += 1;
    }
    if (g->shield_tier == 1) {
        ac += 1;
    } else if (g->shield_tier >= 2) {
        ac += 2;
    }
    if (g->player_blocking) {
        ac += 5;
    }
    return ac;
}

int dungeon_player_dmg_bonus(const DungeonState *g) {
    int b = 0;
    if (g->weapon_tier == 1) {
        b += 2;
    } else if (g->weapon_tier == 2) {
        b += 4;
    } else if (g->weapon_tier >= 3) {
        b += 7;
    }
    if (g->race == TAMI_PEOPLE_ORC) {
        b += 2;
    }
    return b;
}

void dungeon_preview_stats(int race_idx, int cls_idx, int *out_hp, int *out_ac, int *out_atk) {
    DungeonState tmp;
    memset(&tmp, 0, sizeof(tmp));
    apply_starting_loadout(&tmp, race_idx, cls_idx);
    if (out_hp) {
        *out_hp = tmp.hp_max;
    }
    if (out_ac) {
        *out_ac = dungeon_player_ac(&tmp);
    }
    if (out_atk) {
        *out_atk = tmp.atk_bonus;
    }
}

TamiField dungeon_current_biome(const DungeonState *g) {
    int count = TAMI_FIELD_COUNT > 0 ? TAMI_FIELD_COUNT : 1;
    int d = g->depth > 0 ? g->depth - 1 : 0;
    return (TamiField)(d % count);
}

int dungeon_cls_index(TamiCalling c) {
    for (int i = 0; i < 4; i++) {
        if (k_cls_vals[i] == c) {
            return i;
        }
    }
    return 0;
}

const char *dungeon_race_name(int idx) {
    if (idx < 0 || idx >= 4) {
        idx = 0;
    }
    return k_race_names[idx];
}

const char *dungeon_cls_name(int idx) {
    if (idx < 0 || idx >= 4) {
        idx = 0;
    }
    return k_cls_names[idx];
}

const char *dungeon_spec_name(int idx) {
    if (idx < 0 || idx >= 4) {
        idx = 0;
    }
    return k_spec_names[idx];
}

TamiPeople dungeon_race_value(int idx) {
    if (idx < 0 || idx >= 4) {
        idx = 0;
    }
    return k_race_vals[idx];
}

TamiCalling dungeon_cls_value(int idx) {
    if (idx < 0 || idx >= 4) {
        idx = 0;
    }
    return k_cls_vals[idx];
}

const char *dungeon_room_label(DungeonRoomType rt) {
    switch (rt) {
    case DUNGEON_ROOM_BOSS:
        return "BOSS-KAMPF!";
    case DUNGEON_ROOM_FIGHT:
        return "Kampf";
    case DUNGEON_ROOM_TREASURE:
        return "Schatztruhe";
    case DUNGEON_ROOM_CAMP:
    default:
        return "Lagerfeuer";
    }
}

const char *dungeon_intent_label(const DungeonState *g) {
    if (g->enemy_stunned) {
        return "Betaeubt!";
    }
    if (g->intent == DUNGEON_INTENT_HEAVY) {
        return "Schwerer Hieb!";
    }
    if (g->intent == DUNGEON_INTENT_GUARD) {
        return "Heilt sich";
    }
    return "Greift an";
}

static void generate_paths(DungeonState *g) {
    if (g->room >= 5) {
        g->choices[0] = DUNGEON_ROOM_BOSS;
        g->choice_count = 1;
        return;
    }

    /* Immer mindestens ein Kampf + eine zufaellige Alternative */
    g->choices[0] = DUNGEON_ROOM_FIGHT;
    int r = rng_range(1, 100);
    if (r <= 45) {
        g->choices[1] = DUNGEON_ROOM_TREASURE;
    } else if (r <= 80) {
        g->choices[1] = DUNGEON_ROOM_CAMP;
    } else {
        g->choices[1] = DUNGEON_ROOM_FIGHT;
    }

    if (g->room >= 2 && rng_range(0, 1) == 1) {
        g->choices[2] = (g->choices[1] == DUNGEON_ROOM_CAMP)
                            ? DUNGEON_ROOM_TREASURE
                            : DUNGEON_ROOM_CAMP;
        g->choice_count = 3;
    } else {
        g->choice_count = 2;
    }
}

static void roll_enemy_intent(DungeonState *g) {
    int r = rng_range(1, 100);
    if (r <= 60) {
        g->intent = DUNGEON_INTENT_ATTACK;
    } else if (r <= 85) {
        g->intent = DUNGEON_INTENT_HEAVY;
    } else {
        g->intent = DUNGEON_INTENT_GUARD;
    }
}

static void start_combat(DungeonState *g, int is_boss) {
    const MonsterDef *m;
    if (is_boss) {
        int idx = (g->depth - 1) % (int)(sizeof(k_bosses) / sizeof(k_bosses[0]));
        m = &k_bosses[idx];
    } else {
        int idx = rng_range(0, (int)(sizeof(k_mobs) / sizeof(k_mobs[0])) - 1);
        m = &k_mobs[idx];
    }

    snprintf(g->enemy_name, sizeof(g->enemy_name), "%s", m->name);
    g->enemy_fam = m->mob_family;
    g->enemy_boss = is_boss;

    int scale = g->depth - 1;
    g->enemy_hp_max = m->base_hp + scale * (is_boss ? 14 : 6) + (g->room - 1) * 2;
    g->enemy_hp = g->enemy_hp_max;
    g->enemy_ac = m->base_ac + (scale / 2);
    g->enemy_dmg = m->base_dmg + scale * 2;
    g->enemy_stunned = 0;
    g->player_blocking = 0;
    g->spec_cd = 0;
    roll_enemy_intent(g);

    snprintf(g->banner, sizeof(g->banner), "%s erscheint! (AC %d)", g->enemy_name, g->enemy_ac);
    g->screen = DUNGEON_SCR_COMBAT;
}

static void grant_loot_text(DungeonState *g, char *out, size_t n, int guaranteed_gear) {
    int roll = rng_range(1, 100);
    if (guaranteed_gear || roll <= 55) {
        int cat = rng_range(0, 3);
        for (int tries = 0; tries < 4; tries++) {
            int c = (cat + tries) % 4;
            if (c == 0 && g->weapon_tier < 3) {
                g->weapon_tier++;
                const char *wn = (g->weapon_tier == 1) ? "Streitbeil" :
                                 (g->weapon_tier == 2) ? "Stahlspeer" : "Runenklinge";
                snprintf(out, n, "Neue Waffe: %s!", wn);
                return;
            }
            if (c == 1 && g->armor_tier < 3) {
                g->armor_tier++;
                const char *an = (g->armor_tier == 1) ? "Lederruestung" :
                                 (g->armor_tier == 2) ? "Kettenhemd" : "Plattenpanzer";
                snprintf(out, n, "Neue Ruestung: %s!", an);
                return;
            }
            if (c == 2 && g->helm_tier < 3) {
                g->helm_tier++;
                g->hp_max += 4;
                g->hp += 4;
                const char *hn = (g->helm_tier == 1) ? "Lederkappe" :
                                 (g->helm_tier == 2) ? "Kettenhaube" : "Eisenhelm";
                snprintf(out, n, "Neuer Helm: %s (+4 HP)!", hn);
                return;
            }
            if (c == 3 && g->shield_tier < 2) {
                g->shield_tier++;
                if (g->shield_tier == 1) {
                    snprintf(out, n, "Gefunden: Rundschild (+1 AC)!");
                } else {
                    snprintf(out, n, "Gefunden: Turmschild (+2 AC)!");
                }
                return;
            }
        }
    }

    if (rng_range(0, 1) == 0) {
        g->potions++;
        snprintf(out, n, "Gefunden: 1x Heiltrank!");
    } else {
        int gold = rng_range(10, 22) + g->depth * 5;
        g->gold += gold;
        snprintf(out, n, "Beute: +%d Gold!", gold);
    }
}

static void advance_room(DungeonState *g) {
    if (g->room >= 5) {
        g->depth++;
        g->room = 1;
    } else {
        g->room++;
    }
    generate_paths(g);
    snprintf(g->banner, sizeof(g->banner), "Ebene %d - Raum %d/5", g->depth, g->room);
    g->screen = DUNGEON_SCR_PATH;
}

static void on_enemy_defeated(DungeonState *g, DungeonFeedback *fb) {
    g->kills++;
    int xp_gain = (g->enemy_boss ? 35 : 14) + g->depth * 4;
    int gold_gain = (g->enemy_boss ? 25 : 8) + rng_range(2, 8);
    g->xp += xp_gain;
    g->gold += gold_gain;

    if (g->race == TAMI_PEOPLE_UNDEAD) {
        g->hp += 3;
        if (g->hp > g->hp_max) {
            g->hp = g->hp_max;
        }
    }

    int leveled = 0;
    while (g->xp >= g->xp_need) {
        g->xp -= g->xp_need;
        g->level++;
        g->xp_need = 30 + (g->level - 1) * 18;
        g->hp_max += 5;
        g->hp += 9;
        if (g->hp > g->hp_max) {
            g->hp = g->hp_max;
        }
        g->atk_bonus += 1;
        leveled = 1;
    }

    char loot[64] = "";
    char extra[96] = "";
    grant_loot_text(g, loot, sizeof(loot), g->enemy_boss);
    if (leveled) {
        snprintf(extra, sizeof(extra), "\nLEVEL UP! Lv %d (+5 HP, +1 ATK)", g->level);
    }

    snprintf(g->event_title, sizeof(g->event_title), "%s",
             g->enemy_boss ? "BOSS BESIEGT!" : "SIEG!");
    snprintf(g->event_body, sizeof(g->event_body),
             "%s bezwungen!\n+%d XP   +%d Gold\n%s%s",
             g->enemy_name, xp_gain, gold_gain, loot, extra);
    g->event_is_camp = 0;
    set_fx(fb, DUNGEON_FX_COINS, 0);
    g->screen = DUNGEON_SCR_EVENT;
}

static void enemy_turn(DungeonState *g, const char *player_msg, DungeonFeedback *fb) {
    if (g->enemy_hp <= 0) {
        on_enemy_defeated(g, fb);
        return;
    }

    char emsg[80] = "";
    if (g->enemy_stunned) {
        g->enemy_stunned = 0;
        snprintf(emsg, sizeof(emsg), "%s ist betaeubt!", g->enemy_name);
    } else if (g->intent == DUNGEON_INTENT_GUARD) {
        int heal = 3 + g->depth;
        g->enemy_hp += heal;
        if (g->enemy_hp > g->enemy_hp_max) {
            g->enemy_hp = g->enemy_hp_max;
        }
        snprintf(emsg, sizeof(emsg), "%s regeneriert +%d HP", g->enemy_name, heal);
    } else {
        int d20 = roll_d20();
        int e_atk = 3 + g->depth;
        int target_ac = dungeon_player_ac(g);
        if (fb) {
            fb->enemy_lunge = 1;
        }

        if (d20 == 1 || (d20 < 20 && (d20 + e_atk) < target_ac)) {
            snprintf(emsg, sizeof(emsg), "Gegner W20:%d -> Abgewehrt!", d20);
            set_fx(fb, DUNGEON_FX_DUST, 1);
        } else {
            int dmg = g->enemy_dmg + rng_range(-1, 2);
            if (g->intent == DUNGEON_INTENT_HEAVY) {
                dmg = (dmg * 3) / 2;
            }
            if (d20 == 20) {
                dmg = (dmg * 3) / 2;
            }
            if (g->player_blocking) {
                dmg = (dmg + 1) / 2;
            }
            if (dmg < 1) {
                dmg = 1;
            }
            g->hp -= dmg;
            snprintf(emsg, sizeof(emsg), "Gegner W20:%d -> -%d HP!", d20, dmg);
            set_fx(fb, DUNGEON_FX_SLASH, 1);
        }
    }

    g->player_blocking = 0;
    if (g->spec_cd > 0) {
        g->spec_cd--;
    }
    roll_enemy_intent(g);

    if (g->hp <= 0) {
        g->hp = 0;
        snprintf(g->event_title, sizeof(g->event_title), "GEFALLEN...");
        snprintf(g->event_body, sizeof(g->event_body),
                 "Besiegt von: %s\nEbene %d  Raum %d\nLevel %d  Kills %d  Gold %d",
                 g->enemy_name, g->depth, g->room, g->level, g->kills, g->gold);
        g->screen = DUNGEON_SCR_DEAD;
        return;
    }

    snprintf(g->banner, sizeof(g->banner), "%s\n%s", player_msg, emsg);
}

void dungeon_init(DungeonState *g) {
    memset(g, 0, sizeof(*g));
    g->screen = DUNGEON_SCR_CREATE;
    g->pick_race = 0;
    g->pick_cls = 0;
}

void dungeon_select_race(DungeonState *g, int idx) {
    if (idx >= 0 && idx < 4) {
        g->pick_race = idx;
    }
}

void dungeon_select_class(DungeonState *g, int idx) {
    if (idx >= 0 && idx < 4) {
        g->pick_cls = idx;
    }
}

void dungeon_start_run(DungeonState *g) {
    int pr = g->pick_race;
    int pc = g->pick_cls;
    memset(g, 0, sizeof(*g));
    g->pick_race = pr;
    g->pick_cls = pc;

    g->level = 1;
    g->xp = 0;
    g->xp_need = 30;
    g->depth = 1;
    g->room = 1;

    apply_starting_loadout(g, pr, pc);
    g->hp = g->hp_max;

    snprintf(g->banner, sizeof(g->banner), "Waehle deinen Weg in Ebene 1!");
    generate_paths(g);
    g->screen = DUNGEON_SCR_PATH;
}

void dungeon_choose_path(DungeonState *g, int idx, DungeonFeedback *fb) {
    clear_feedback(fb);
    if (g->screen != DUNGEON_SCR_PATH || idx < 0 || idx >= g->choice_count) {
        return;
    }

    DungeonRoomType rt = g->choices[idx];
    if (rt == DUNGEON_ROOM_FIGHT) {
        start_combat(g, 0);
    } else if (rt == DUNGEON_ROOM_BOSS) {
        start_combat(g, 1);
    } else if (rt == DUNGEON_ROOM_CAMP) {
        int heal = (g->hp_max + 1) / 2;
        g->hp += heal;
        if (g->hp > g->hp_max) {
            g->hp = g->hp_max;
        }
        snprintf(g->event_title, sizeof(g->event_title), "LAGERFEUER");
        snprintf(g->event_body, sizeof(g->event_body),
                 "Kurze Rast am Feuer.\nDu erholst dich um +%d HP!\n(HP: %d/%d)",
                 heal, g->hp, g->hp_max);
        g->event_is_camp = 1;
        g->screen = DUNGEON_SCR_EVENT;
    } else { /* DUNGEON_ROOM_TREASURE */
        int d20 = roll_d20();
        g->event_is_camp = 0;
        if (d20 <= 4) {
            int dmg = 3 + g->depth;
            g->hp -= dmg;
            if (g->hp < 1) {
                g->hp = 1; /* Falle toetet nicht direkt */
            }
            g->gold += 10;
            snprintf(g->event_title, sizeof(g->event_title), "FALLE! (W20: %d)", d20);
            snprintf(g->event_body, sizeof(g->event_body),
                     "Giftpfeil aus der Truhe!\nDu verlierst -%d HP,\nfindest aber 10 Gold.",
                     dmg);
            set_fx(fb, DUNGEON_FX_DUST, 1);
        } else {
            char loot[64];
            grant_loot_text(g, loot, sizeof(loot), d20 >= 15);
            snprintf(g->event_title, sizeof(g->event_title), "SCHATZ! (W20: %d)", d20);
            snprintf(g->event_body, sizeof(g->event_body), "Truhe geknackt!\n%s", loot);
            set_fx(fb, DUNGEON_FX_COINS, 0);
        }
        g->screen = DUNGEON_SCR_EVENT;
    }
}

void dungeon_combat_attack(DungeonState *g, int use_special, DungeonFeedback *fb) {
    clear_feedback(fb);
    if (g->screen != DUNGEON_SCR_COMBAT) {
        return;
    }
    if (use_special && g->spec_cd > 0) {
        snprintf(g->banner, sizeof(g->banner), "Spezial noch %d Runden Cooldown!", g->spec_cd);
        return;
    }

    char pmsg[80] = "";
    if (fb) {
        fb->hero_lunge = 1;
    }

    if (use_special && g->cls == TAMI_CALL_MAGE) {
        /* Magier: Feuerball trifft immer */
        int dmg = rng_range(g->dmg_min, g->dmg_max) + dungeon_player_dmg_bonus(g) + 5 + g->level;
        g->enemy_hp -= dmg;
        g->spec_cd = 3;
        set_fx(fb, DUNGEON_FX_SPARK, 0);
        snprintf(pmsg, sizeof(pmsg), "Feuerball! %d Feuerschaden!", dmg);
        enemy_turn(g, pmsg, fb);
        return;
    }

    int hits = (use_special && g->cls == TAMI_CALL_ROGUE) ? 2 : 1;
    int total_dmg = 0;
    int last_d20 = 0;
    int any_crit = 0;
    int any_hit = 0;

    for (int h = 0; h < hits; h++) {
        int d20 = roll_d20();
        if (use_special && g->cls == TAMI_CALL_RANGER) {
            int d20_b = roll_d20();
            if (d20_b > d20) {
                d20 = d20_b; /* Vorteil (2x W20) */
            }
        }
        last_d20 = d20;
        int crit_min = (g->cls == TAMI_CALL_RANGER) ? 18 : 20;
        int is_crit = (d20 >= crit_min);
        int is_hit = (d20 != 1) && (is_crit || (d20 + g->atk_bonus >= g->enemy_ac));

        if (is_hit) {
            any_hit = 1;
            int dmg = rng_range(g->dmg_min, g->dmg_max) + dungeon_player_dmg_bonus(g);
            if (use_special && g->cls == TAMI_CALL_WARRIOR) {
                dmg = (dmg * 3) / 2;
                g->enemy_stunned = 1;
            }
            if (is_crit) {
                dmg *= 2;
                any_crit = 1;
            }
            total_dmg += dmg;
        }
    }

    if (use_special) {
        g->spec_cd = 3;
    }

    if (any_hit) {
        g->enemy_hp -= total_dmg;
        set_fx(fb, any_crit ? DUNGEON_FX_SPARK : DUNGEON_FX_SLASH, 0);
        if (any_crit) {
            snprintf(pmsg, sizeof(pmsg), "W20:%d KRIT! %d Schaden!", last_d20, total_dmg);
        } else if (use_special && g->cls == TAMI_CALL_WARRIOR) {
            snprintf(pmsg, sizeof(pmsg), "W20:%d Schildstoss! %d DMG + Stun", last_d20, total_dmg);
        } else {
            snprintf(pmsg, sizeof(pmsg), "W20:%d+%d -> %d Schaden!",
                     last_d20, g->atk_bonus, total_dmg);
        }
    } else {
        set_fx(fb, DUNGEON_FX_DUST, 0);
        if (last_d20 == 1) {
            snprintf(pmsg, sizeof(pmsg), "NAT 1! Patzer!");
        } else {
            snprintf(pmsg, sizeof(pmsg), "W20:%d+%d -> Daneben!", last_d20, g->atk_bonus);
        }
    }

    enemy_turn(g, pmsg, fb);
}

void dungeon_combat_block(DungeonState *g, DungeonFeedback *fb) {
    clear_feedback(fb);
    if (g->screen != DUNGEON_SCR_COMBAT) {
        return;
    }
    g->player_blocking = 1;
    if (g->spec_cd > 0) {
        g->spec_cd--; /* Blocken beschleunigt Cooldown */
    }
    enemy_turn(g, "Du hebst den Schild (+5 AC)!", fb);
}

void dungeon_combat_potion(DungeonState *g, DungeonFeedback *fb) {
    clear_feedback(fb);
    if (g->screen != DUNGEON_SCR_COMBAT) {
        return;
    }
    if (g->potions <= 0) {
        snprintf(g->banner, sizeof(g->banner), "Keine Heiltraenke mehr!");
        return;
    }

    g->potions--;
    int heal = (g->hp_max * 45) / 100;
    if (heal < 8) {
        heal = 8;
    }
    g->hp += heal;
    if (g->hp > g->hp_max) {
        g->hp = g->hp_max;
    }
    set_fx(fb, DUNGEON_FX_SPARK, 1);
    /* Trank ist eine Bonusaktion (wie in D&D 5e): Du bleibst am Zug! */
    snprintf(g->banner, sizeof(g->banner), "Trank! +%d HP (Bonusaktion!)", heal);
}

void dungeon_continue(DungeonState *g) {
    if (g->screen == DUNGEON_SCR_EVENT) {
        advance_room(g);
    } else if (g->screen == DUNGEON_SCR_DEAD) {
        g->screen = DUNGEON_SCR_CREATE;
    }
}
