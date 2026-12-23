#include "highscores.h"

#include "app_audio.h"
#include "app_lang.h"
#include "nvs.h"

#include <stdio.h>
#include <string.h>

#define HS_MAGIC 0x48533531u /* "HS51" */
#define HS_KEY   "hs5"

typedef struct {
    uint32_t magic;
    uint8_t count;
    uint8_t pad[3];
    HsEntry entries[HS_MAX_ENTRIES];
} HsBlob;

static const char k_alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789. ";
#define ALPHA_LEN ((int)(sizeof(k_alphabet) - 1))

/* Picker-Zustand */
static int s_open = 0;
static int s_idx[4] = {0, 0, 0, 0}; /* "AAAA" -> gemerkt fuer naechste Eingabe */
static HsDoneCb s_cb = NULL;
static void *s_ud = NULL;

/* UI-Objekte */
static lv_obj_t *s_box;
static lv_obj_t *s_title_lab;
static lv_obj_t *s_sub_lab;
static lv_obj_t *s_char_box[4];
static lv_obj_t *s_char_lab[4];
static lv_obj_t *s_up_btn[4];
static lv_obj_t *s_dn_btn[4];
static lv_obj_t *s_ok_btn;

/* ============================================================================
 * NVS-RANGLISTEN
 * ========================================================================== */

void hs_load(const char *nvs_ns, HsTable *out) {
    memset(out, 0, sizeof(*out));
    if (!nvs_ns) {
        return;
    }
    nvs_handle_t h = 0;
    if (nvs_open(nvs_ns, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    HsBlob blob;
    size_t sz = sizeof(blob);
    if (nvs_get_blob(h, HS_KEY, &blob, &sz) == ESP_OK &&
        sz == sizeof(blob) &&
        blob.magic == HS_MAGIC &&
        blob.count <= HS_MAX_ENTRIES) {
        out->count = blob.count;
        for (int i = 0; i < (int)out->count; i++) {
            out->entries[i] = blob.entries[i];
            out->entries[i].name[4] = '\0';
        }
    }
    nvs_close(h);
}

void hs_save(const char *nvs_ns, const HsTable *t) {
    if (!nvs_ns || !t) {
        return;
    }
    nvs_handle_t h = 0;
    if (nvs_open(nvs_ns, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    HsBlob blob;
    memset(&blob, 0, sizeof(blob));
    blob.magic = HS_MAGIC;
    blob.count = (t->count > HS_MAX_ENTRIES) ? HS_MAX_ENTRIES : t->count;
    for (int i = 0; i < (int)blob.count; i++) {
        blob.entries[i] = t->entries[i];
        blob.entries[i].name[4] = '\0';
    }
    (void)nvs_set_blob(h, HS_KEY, &blob, sizeof(blob));
    (void)nvs_commit(h);
    nvs_close(h);
}

int hs_qualifies(const HsTable *t, uint32_t score) {
    if (!t || score == 0u) {
        return 0;
    }
    if (t->count < HS_MAX_ENTRIES) {
        return 1;
    }
    return (score > t->entries[HS_MAX_ENTRIES - 1].score) ? 1 : 0;
}

void hs_insert(HsTable *t, const char *name4, uint32_t score, uint16_t meta) {
    if (!t) {
        return;
    }
    int pos = (int)t->count;
    for (int i = 0; i < (int)t->count; i++) {
        if (score > t->entries[i].score) {
            pos = i;
            break;
        }
    }
    if (pos >= HS_MAX_ENTRIES) {
        return;
    }
    int new_count = (t->count < HS_MAX_ENTRIES) ? (int)t->count + 1 : HS_MAX_ENTRIES;
    for (int i = new_count - 1; i > pos; i--) {
        t->entries[i] = t->entries[i - 1];
    }
    memset(&t->entries[pos], 0, sizeof(HsEntry));
    for (int i = 0; i < 4; i++) {
        char ch = (name4 && name4[i] != '\0') ? name4[i] : 'A';
        t->entries[pos].name[i] = ch;
    }
    t->entries[pos].name[4] = '\0';
    t->entries[pos].score = score;
    t->entries[pos].meta = meta;
    t->count = (uint8_t)new_count;
}

void hs_format_lines(const HsTable *t, char *buf, size_t len, const char *suffix) {
    if (!buf || len == 0) {
        return;
    }
    if (!t || t->count == 0) {
        snprintf(buf, len, "%s", app_tr("Noch keine Eintraege.", "No entries yet."));
        return;
    }
    size_t off = 0;
    buf[0] = '\0';
    for (int i = 0; i < (int)t->count && off < len; i++) {
        int n = snprintf(buf + off, len - off, "%d. %-4s  %lu%s%s",
                         i + 1, t->entries[i].name, (unsigned long)t->entries[i].score,
                         suffix ? suffix : "",
                         (i + 1 < (int)t->count) ? "\n" : "");
        if (n <= 0) {
            break;
        }
        if ((size_t)n >= len - off) {
            off = len - 1;
            break;
        }
        off += (size_t)n;
    }
}

/* ============================================================================
 * 4-STELLIGES BUCHSTABEN-RAD (TOUCH-OVERLAY)
 * ========================================================================== */

static void render_chars(void) {
    char tmp[2] = {'A', '\0'};
    for (int i = 0; i < 4; i++) {
        tmp[0] = k_alphabet[s_idx[i]];
        lv_label_set_text(s_char_lab[i], tmp);
    }
}

static void on_step_btn(lv_event_t *e) {
    if (!s_open) {
        return;
    }
    intptr_t code = (intptr_t)lv_event_get_user_data(e);
    int slot = (int)(code & 0x3);
    int dir = (code & 0x4) ? 1 : -1;
    s_idx[slot] = (s_idx[slot] + dir + ALPHA_LEN) % ALPHA_LEN;
    app_audio_play(APP_SFX_CLICK);
    render_chars();
}

static void on_ok_btn(lv_event_t *e) {
    (void)e;
    if (!s_open) {
        return;
    }
    char name4[5];
    for (int i = 0; i < 4; i++) {
        name4[i] = k_alphabet[s_idx[i]];
    }
    name4[4] = '\0';
    HsDoneCb cb = s_cb;
    void *ud = s_ud;
    hs_picker_close();
    app_audio_play(APP_SFX_CLICK);
    if (cb) {
        cb(name4, ud);
    }
}

void hs_picker_init(const AppHostCtx *ctx) {
    s_open = 0;
    s_cb = NULL;
    s_ud = NULL;

    s_box = lv_obj_create(ctx->scr);
    lv_obj_set_size(s_box, 316, 276);
    lv_obj_align(s_box, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(s_box, lv_color_make(18, 14, 24), 0);
    lv_obj_set_style_bg_opa(s_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_box, 16, 0);
    lv_obj_set_style_border_color(s_box, lv_color_make(255, 218, 102), 0);
    lv_obj_set_style_border_width(s_box, 2, 0);
    lv_obj_set_style_pad_all(s_box, 0, 0);
    lv_obj_set_scrollable(s_box, false);
    lv_obj_set_clickable(s_box, true);
    app_set_hidden(s_box, 1);

    s_title_lab = lv_label_create(s_box);
    lv_obj_set_style_text_font(s_title_lab, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_title_lab, lv_color_make(255, 224, 128), 0);
    lv_obj_align(s_title_lab, LV_ALIGN_TOP_MID, 0, 10);

    s_sub_lab = lv_label_create(s_box);
    lv_obj_set_style_text_font(s_sub_lab, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_sub_lab, lv_color_make(224, 210, 184), 0);
    lv_obj_align(s_sub_lab, LV_ALIGN_TOP_MID, 0, 36);

    const int ox[4] = {-96, -32, 32, 96};
    for (int i = 0; i < 4; i++) {
        s_char_box[i] = lv_obj_create(s_box);
        lv_obj_set_size(s_char_box[i], 54, 44);
        lv_obj_align(s_char_box[i], LV_ALIGN_CENTER, ox[i], -4);
        lv_obj_set_style_bg_color(s_char_box[i], lv_color_make(36, 28, 44), 0);
        lv_obj_set_style_bg_opa(s_char_box[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s_char_box[i], 8, 0);
        lv_obj_set_style_border_color(s_char_box[i], lv_color_make(220, 184, 98), 0);
        lv_obj_set_style_border_width(s_char_box[i], 2, 0);
        lv_obj_set_style_pad_all(s_char_box[i], 0, 0);
        lv_obj_set_scrollable(s_char_box[i], false);
        lv_obj_set_clickable(s_char_box[i], false);

        s_char_lab[i] = lv_label_create(s_char_box[i]);
        lv_obj_set_style_text_font(s_char_lab[i], &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(s_char_lab[i], lv_color_make(255, 244, 200), 0);
        lv_obj_center(s_char_lab[i]);

        /* Hoch/Runter-Buttons direkt auf ctx->scr */
        s_up_btn[i] = app_make_btn(ctx->scr, "^", on_step_btn, (void *)(intptr_t)(i | 0x4));
        lv_obj_set_size(s_up_btn[i], 54, 36);
        lv_obj_align(s_up_btn[i], LV_ALIGN_CENTER, ox[i], -52);
        lv_obj_set_ext_click_area(s_up_btn[i], 4);
        app_set_hidden(s_up_btn[i], 1);

        s_dn_btn[i] = app_make_btn(ctx->scr, "v", on_step_btn, (void *)(intptr_t)(i));
        lv_obj_set_size(s_dn_btn[i], 54, 36);
        lv_obj_align(s_dn_btn[i], LV_ALIGN_CENTER, ox[i], 44);
        lv_obj_set_ext_click_area(s_dn_btn[i], 4);
        app_set_hidden(s_dn_btn[i], 1);
    }

    s_ok_btn = app_make_btn(ctx->scr, "OK", on_ok_btn, NULL);
    app_style_btn(s_ok_btn, 1);
    lv_obj_set_size(s_ok_btn, 160, 38);
    lv_obj_align(s_ok_btn, LV_ALIGN_CENTER, 0, 104);
    lv_obj_set_ext_click_area(s_ok_btn, 8);
    app_set_hidden(s_ok_btn, 1);

    render_chars();
}

void hs_picker_open(const char *title, const char *sub, HsDoneCb cb, void *ud) {
    if (!s_box) {
        return;
    }
    s_cb = cb;
    s_ud = ud;
    s_open = 1;
    lv_label_set_text(s_title_lab, title ? title : app_tr("TOP 5!", "TOP 5!"));
    lv_label_set_text(s_sub_lab, sub ? sub : app_tr("4-stelliger Name:", "4-letter name:"));
    render_chars();

    app_set_hidden(s_box, 0);
    lv_obj_move_foreground(s_box);
    for (int i = 0; i < 4; i++) {
        app_set_hidden(s_up_btn[i], 0);
        app_set_hidden(s_dn_btn[i], 0);
        lv_obj_move_foreground(s_up_btn[i]);
        lv_obj_move_foreground(s_dn_btn[i]);
    }
    app_set_hidden(s_ok_btn, 0);
    lv_obj_move_foreground(s_ok_btn);
}

void hs_picker_close(void) {
    if (!s_box) {
        return;
    }
    s_open = 0;
    s_cb = NULL;
    s_ud = NULL;
    app_set_hidden(s_box, 1);
    for (int i = 0; i < 4; i++) {
        app_set_hidden(s_up_btn[i], 1);
        app_set_hidden(s_dn_btn[i], 1);
    }
    app_set_hidden(s_ok_btn, 1);
}

int hs_picker_is_open(void) {
    return s_open;
}
