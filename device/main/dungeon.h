#pragma once

#include "tami/sim.h"

#include <stddef.h>
#include <stdint.h>

typedef enum {
    DUNGEON_SCR_CREATE = 0, /* Charakterwahl (Rasse & Klasse) */
    DUNGEON_SCR_PATH,       /* Raum-Auswahl (Kampf / Schatz / Lager / Boss) */
    DUNGEON_SCR_COMBAT,     /* Rundenbasierter W20-Kampf */
    DUNGEON_SCR_EVENT,      /* Ergebnis-Anzeige (Loot, Lagerfeuer, Sieg, Falle) */
    DUNGEON_SCR_DEAD        /* Game Over Screen */
} DungeonScreen;

typedef enum {
    DUNGEON_ROOM_FIGHT = 0,
    DUNGEON_ROOM_TREASURE,
    DUNGEON_ROOM_CAMP,
    DUNGEON_ROOM_BOSS
} DungeonRoomType;

typedef enum {
    DUNGEON_INTENT_ATTACK = 0,
    DUNGEON_INTENT_HEAVY,
    DUNGEON_INTENT_GUARD
} DungeonIntent;

typedef enum {
    DUNGEON_FX_NONE = 0,
    DUNGEON_FX_SLASH,
    DUNGEON_FX_SPARK,
    DUNGEON_FX_DUST,
    DUNGEON_FX_COINS
} DungeonFx;

typedef enum {
    DUNGEON_SFX_NONE = 0,
    DUNGEON_SFX_HIT,
    DUNGEON_SFX_CRIT,
    DUNGEON_SFX_NAT1,
    DUNGEON_SFX_BLOCK,
    DUNGEON_SFX_POTION,
    DUNGEON_SFX_COINS,
    DUNGEON_SFX_LEVEL_UP,
    DUNGEON_SFX_GAME_OVER
} DungeonSfx;

typedef struct {
    int hero_lunge;
    int enemy_lunge;
    DungeonFx fx;
    int fx_on_hero;
    DungeonSfx sfx;
} DungeonFeedback;

typedef struct {
    DungeonScreen screen;
    int pick_race;
    int pick_cls;

    /* Held */
    TamiPeople race;
    TamiCalling cls;
    int level;
    int xp;
    int xp_need;
    int hp;
    int hp_max;
    int base_ac;
    int atk_bonus;
    int dmg_min;
    int dmg_max;
    int potions;
    int gold;
    int kills;

    /* Sichtbare Ausruestung */
    int armor_tier;  /* 0=Stoff, 1=Leder, 2=Kette, 3=Platte */
    int weapon_tier; /* 0=Stab, 1=Beil, 2=Speer, 3=Runenklinge */
    int helm_tier;   /* 0=Keine, 1=Kappe, 2=Haube, 3=Eisenhelm */
    int shield_tier; /* 0=Kein, 1=Rundschild, 2=Turmschild */

    /* Dungeon-Fortschritt */
    int depth; /* Ebene 1, 2, 3... */
    int room;  /* Raum 1..5 pro Ebene */
    DungeonRoomType choices[3];
    int choice_count;

    /* Aktueller Kampf */
    int enemy_idx;
    char enemy_name[32];
    uint8_t enemy_fam;
    int enemy_boss;
    int enemy_hp;
    int enemy_hp_max;
    int enemy_ac;
    int enemy_dmg;
    DungeonIntent intent;
    int enemy_stunned;
    int player_blocking;
    int spec_cd; /* Cooldown fuer Spezialfaehigkeit (0 = bereit) */

    /* Text-Feedback fuer Event / Kampf */
    char banner[160];
    char event_title[48];
    char event_body[192];
    int event_is_camp;
} DungeonState;

void dungeon_init(DungeonState *g);
void dungeon_select_race(DungeonState *g, int idx);
void dungeon_select_class(DungeonState *g, int idx);
void dungeon_start_run(DungeonState *g);

void dungeon_choose_path(DungeonState *g, int idx, DungeonFeedback *fb);
void dungeon_combat_attack(DungeonState *g, int use_special, DungeonFeedback *fb);
void dungeon_combat_block(DungeonState *g, DungeonFeedback *fb);
void dungeon_combat_potion(DungeonState *g, DungeonFeedback *fb);
void dungeon_continue(DungeonState *g);

int dungeon_player_ac(const DungeonState *g);
int dungeon_player_dmg_bonus(const DungeonState *g);
void dungeon_preview_stats(int race_idx, int cls_idx, int *out_hp, int *out_ac, int *out_atk);
TamiField dungeon_current_biome(const DungeonState *g);
int dungeon_cls_index(TamiCalling c);

const char *dungeon_race_name(int idx);
const char *dungeon_cls_name(int idx);
const char *dungeon_spec_name(int idx);
TamiPeople dungeon_race_value(int idx);
TamiCalling dungeon_cls_value(int idx);
const char *dungeon_room_label(DungeonRoomType rt);
const char *dungeon_intent_label(const DungeonState *g);
const char *dungeon_enemy_name(const DungeonState *g);
