#pragma once

#include "lvgl.h"

typedef struct {
    lv_obj_t *scr;  /* Aktiver Root-Screen (fuer Touch-Buttons ohne Clipping) */
    lv_obj_t *disc; /* Runder 466x466 Clip-Container (fuer Hintergrund/Sprites/HUD) */
} AppHostCtx;

typedef struct {
    const char *id;
    const char *title_de;
    const char *title_en;
    const char *subtitle_de;
    const char *subtitle_en;
    int accent; /* 0=Standard, 1=Gold, 2=Rot */
    void (*init)(const AppHostCtx *ctx);
    void (*enter)(void);
    void (*leave)(void);
    void (*on_side_key)(int dir);
    void (*tick)(void); /* 80ms UI-Tick, nur aufgerufen wenn App aktiv */
} AppDesc;

/* Gemeinsame Host-Helfer (immer LV_EVENT_PRESSED fuer Touch-Buttons) */
void app_host_return_home(void);
void app_host_refresh_lang(void);
void app_host_notify_activity(void);
void app_host_wake_from_sleep(void);
int app_host_is_screen_off(void);
int app_host_get_brightness(void);
void app_host_set_brightness(int pct);
int app_host_step_brightness(int delta_pct);
void app_set_hidden(lv_obj_t *o, int hide);
void app_set_img(lv_obj_t *o, const lv_image_dsc_t *src, int show);
void app_set_btn_text(lv_obj_t *btn, const char *txt);
void app_style_btn(lv_obj_t *b, int accent);
lv_obj_t *app_make_layer(lv_obj_t *parent);
lv_obj_t *app_make_chip(lv_obj_t *parent, int border);
lv_obj_t *app_make_btn(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, void *ud);
