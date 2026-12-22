#pragma once

#include "app_host.h"
#include <stddef.h>
#include <stdint.h>

#define HS_MAX_ENTRIES 5

typedef struct {
    char name[5]; /* 4 Zeichen + NUL */
    uint32_t score;
    uint16_t meta;
} HsEntry;

typedef struct {
    uint8_t count;
    HsEntry entries[HS_MAX_ENTRIES];
} HsTable;

typedef void (*HsDoneCb)(const char *name4, void *ud);

/* NVS-Ranglisten-API (Blob-Key "hs5" im jeweiligen Spiel-Namespace) */
void hs_load(const char *nvs_ns, HsTable *out);
void hs_save(const char *nvs_ns, const HsTable *t);
int hs_qualifies(const HsTable *t, uint32_t score);
void hs_insert(HsTable *t, const char *name4, uint32_t score, uint16_t meta);
void hs_format_lines(const HsTable *t, char *buf, size_t len, const char *suffix);

/* Gemeinsames 4-stelliges Buchstaben-Rad-Overlay (A-Z / 0-9) */
void hs_picker_init(const AppHostCtx *ctx);
void hs_picker_open(const char *title, const char *sub, HsDoneCb cb, void *ud);
void hs_picker_close(void);
int hs_picker_is_open(void);
