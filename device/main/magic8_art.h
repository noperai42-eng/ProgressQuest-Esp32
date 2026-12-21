#pragma once

#include "lvgl.h"

#define M8_DIE_FRAMES 16
#define M8_TRI_COUNT  5

enum {
    M8_TRI_BLUE = 0,
    M8_TRI_PURPLE = 1,
    M8_TRI_GOLD = 2,
    M8_TRI_RED = 3,
    M8_TRI_SKILL = 4
};

/* Entpackt die komprimierten Magic-8-Ball-Assets bedarfsgerecht in PSRAM. */
int magic8_art_load(void);

/* Gibt alle PSRAM-Puffer beim Verlassen der App wieder frei.
 * WICHTIG: Vorher alle lv_image_set_src()-Referenzen auf NULL setzen! */
void magic8_art_unload(void);

const lv_image_dsc_t *magic8_art_sphere(void);
const lv_image_dsc_t *magic8_art_window(void);
const lv_image_dsc_t *magic8_art_spec(void);
const lv_image_dsc_t *magic8_art_disc(int roast);
const lv_image_dsc_t *magic8_art_tri(int idx);
const lv_image_dsc_t *magic8_art_die(int frame);
