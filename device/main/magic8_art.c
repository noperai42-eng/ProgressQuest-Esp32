#include "magic8_art.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "zlib.h"

#include <stdint.h>
#include <string.h>

static const char *TAG = "m8_art";

#define DECL_IMGZ(name)                                                         \
    extern const uint8_t name##_start[] asm("_binary_" #name "_imgz_start");    \
    extern const uint8_t name##_end[] asm("_binary_" #name "_imgz_end")

DECL_IMGZ(m8_sphere);
DECL_IMGZ(m8_window);
DECL_IMGZ(m8_disc8);
DECL_IMGZ(m8_disc8_roast);
DECL_IMGZ(m8_spec);
DECL_IMGZ(m8_tri_blue);
DECL_IMGZ(m8_tri_purple);
DECL_IMGZ(m8_tri_gold);
DECL_IMGZ(m8_tri_red);
DECL_IMGZ(m8_tri_skill);
DECL_IMGZ(m8_die_00);
DECL_IMGZ(m8_die_01);
DECL_IMGZ(m8_die_02);
DECL_IMGZ(m8_die_03);
DECL_IMGZ(m8_die_04);
DECL_IMGZ(m8_die_05);
DECL_IMGZ(m8_die_06);
DECL_IMGZ(m8_die_07);
DECL_IMGZ(m8_die_08);
DECL_IMGZ(m8_die_09);
DECL_IMGZ(m8_die_10);
DECL_IMGZ(m8_die_11);
DECL_IMGZ(m8_die_12);
DECL_IMGZ(m8_die_13);
DECL_IMGZ(m8_die_14);
DECL_IMGZ(m8_die_15);

typedef struct {
    const uint8_t *start;
    const uint8_t *end;
} ImgzBlob;

#define BLOB(name) { name##_start, name##_end }

static const ImgzBlob k_tri_blobs[M8_TRI_COUNT] = {
    BLOB(m8_tri_blue),
    BLOB(m8_tri_purple),
    BLOB(m8_tri_gold),
    BLOB(m8_tri_red),
    BLOB(m8_tri_skill),
};

static const ImgzBlob k_die_blobs[M8_DIE_FRAMES] = {
    BLOB(m8_die_00), BLOB(m8_die_01), BLOB(m8_die_02), BLOB(m8_die_03),
    BLOB(m8_die_04), BLOB(m8_die_05), BLOB(m8_die_06), BLOB(m8_die_07),
    BLOB(m8_die_08), BLOB(m8_die_09), BLOB(m8_die_10), BLOB(m8_die_11),
    BLOB(m8_die_12), BLOB(m8_die_13), BLOB(m8_die_14), BLOB(m8_die_15),
};

/* Exakte Rohgroessen (passend zu scripts/pack-magic8-art.py) */
#define SZ_SPHERE     (440u * 440u * 2u)
#define SZ_WINDOW     (440u * 440u * 2u)
#define SZ_SPEC       (156u * 150u * 3u)
#define SZ_DISC       (160u * 160u * 3u)
#define SZ_TRI        (384u * 340u * 3u)
#define SZ_DIE        (168u * 168u * 3u)

#define SPHERE_DST_W  466u
#define SPHERE_DST_H  466u
#define SZ_SPHERE_DST (SPHERE_DST_W * SPHERE_DST_H * 2u)
#define SZ_WINDOW_DST (SPHERE_DST_W * SPHERE_DST_H * 2u)
#define DISC_DST_W    200u
#define DISC_DST_H    200u
#define SZ_DISC_DST   (DISC_DST_W * DISC_DST_H * 3u)

static uint8_t *s_sphere_buf;
static uint8_t *s_window_buf;
static uint8_t *s_spec_buf;
static uint8_t *s_disc_buf;
static uint8_t *s_tri_buf;
static uint8_t *s_die_buf[M8_DIE_FRAMES];

static int s_loaded = 0;
static int s_disc_cur = -1;
static int s_tri_cur = -1;

static lv_image_dsc_t s_dsc_sphere;
static lv_image_dsc_t s_dsc_window;
static lv_image_dsc_t s_dsc_spec;
static lv_image_dsc_t s_dsc_disc;
static lv_image_dsc_t s_dsc_tri;
static lv_image_dsc_t s_dsc_die[M8_DIE_FRAMES];

static void init_dsc(lv_image_dsc_t *d, lv_color_format_t cf, uint32_t w, uint32_t h,
                     uint32_t data_size, const uint8_t *buf) {
    memset(d, 0, sizeof(*d));
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = cf;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w * 2u;
    d->data_size = data_size;
    d->data = buf;
}

static uint8_t *alloc_psram(size_t sz) {
    uint8_t *p = (uint8_t *)heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        p = (uint8_t *)heap_caps_malloc(sz, MALLOC_CAP_8BIT);
    }
    return p;
}

static int unpack_into(const ImgzBlob *blob, uint8_t *dst, size_t expected_sz) {
    if (!blob || !dst) {
        return -1;
    }
    uLongf dest_len = (uLongf)expected_sz;
    uLong src_len = (uLong)(blob->end - blob->start);
    int rc = uncompress(dst, &dest_len, blob->start, src_len);
    if (rc != Z_OK || dest_len != (uLongf)expected_sz) {
        ESP_LOGE(TAG, "zlib uncompress failed rc=%d (%lu/%u)", rc, (unsigned long)dest_len,
                 (unsigned)expected_sz);
        return -1;
    }
    return 0;
}

static uint16_t pack565(float r, float g, float b) {
    int ri = (int)(r + 0.5f);
    int gi = (int)(g + 0.5f);
    int bi = (int)(b + 0.5f);
    if (ri < 0) ri = 0; else if (ri > 31) ri = 31;
    if (gi < 0) gi = 0; else if (gi > 63) gi = 63;
    if (bi < 0) bi = 0; else if (bi > 31) bi = 31;
    return (uint16_t)((ri << 11) | (gi << 5) | bi);
}

static void scale_rgb565_centered(const uint16_t *src, int sw, int sh,
                                  uint16_t *dst, int dw, int dh, float zoom) {
    float cx_s = (float)(sw - 1) * 0.5f;
    float cy_s = (float)(sh - 1) * 0.5f;
    float cx_d = (float)(dw - 1) * 0.5f;
    float cy_d = (float)(dh - 1) * 0.5f;
    float inv_z = 1.0f / zoom;

    for (int y = 0; y < dh; y++) {
        float sy = cy_s + ((float)y - cy_d) * inv_z;
        int y0 = (int)sy;
        float fy = sy - (float)y0;
        uint16_t *row = dst + y * dw;
        if (sy < 0.0f || sy >= (float)(sh - 1)) {
            memset(row, 0, (size_t)dw * sizeof(uint16_t));
            continue;
        }
        const uint16_t *srow0 = src + y0 * sw;
        const uint16_t *srow1 = srow0 + sw;
        for (int x = 0; x < dw; x++) {
            float sx = cx_s + ((float)x - cx_d) * inv_z;
            if (sx < 0.0f || sx >= (float)(sw - 1)) {
                row[x] = 0;
                continue;
            }
            int x0 = (int)sx;
            float fx = sx - (float)x0;
            uint16_t p00 = srow0[x0];
            uint16_t p10 = srow0[x0 + 1];
            uint16_t p01 = srow1[x0];
            uint16_t p11 = srow1[x0 + 1];

            float w00 = (1.0f - fx) * (1.0f - fy);
            float w10 = fx * (1.0f - fy);
            float w01 = (1.0f - fx) * fy;
            float w11 = fx * fy;

            float r = (float)((p00 >> 11) & 0x1F) * w00 +
                      (float)((p10 >> 11) & 0x1F) * w10 +
                      (float)((p01 >> 11) & 0x1F) * w01 +
                      (float)((p11 >> 11) & 0x1F) * w11;
            float g = (float)((p00 >> 5) & 0x3F) * w00 +
                      (float)((p10 >> 5) & 0x3F) * w10 +
                      (float)((p01 >> 5) & 0x3F) * w01 +
                      (float)((p11 >> 5) & 0x3F) * w11;
            float b = (float)(p00 & 0x1F) * w00 +
                      (float)(p10 & 0x1F) * w10 +
                      (float)(p01 & 0x1F) * w01 +
                      (float)(p11 & 0x1F) * w11;
            row[x] = pack565(r, g, b);
        }
    }
}

static void scale_rgb565a8(const uint8_t *src, int sw, int sh,
                           uint8_t *dst, int dw, int dh) {
    const uint16_t *sc = (const uint16_t *)src;
    const uint8_t *sa = src + (size_t)sw * (size_t)sh * 2u;
    uint16_t *dc = (uint16_t *)dst;
    uint8_t *da = dst + (size_t)dw * (size_t)dh * 2u;

    float sx_step = (float)(sw - 1) / (float)(dw - 1);
    float sy_step = (float)(sh - 1) / (float)(dh - 1);

    for (int y = 0; y < dh; y++) {
        float sy = (float)y * sy_step;
        int y0 = (int)sy;
        int y1 = (y0 + 1 < sh) ? (y0 + 1) : y0;
        float fy = sy - (float)y0;
        for (int x = 0; x < dw; x++) {
            float sx = (float)x * sx_step;
            int x0 = (int)sx;
            int x1 = (x0 + 1 < sw) ? (x0 + 1) : x0;
            float fx = sx - (float)x0;

            float w00 = (1.0f - fx) * (1.0f - fy);
            float w10 = fx * (1.0f - fy);
            float w01 = (1.0f - fx) * fy;
            float w11 = fx * fy;

            uint16_t p00 = sc[y0 * sw + x0];
            uint16_t p10 = sc[y0 * sw + x1];
            uint16_t p01 = sc[y1 * sw + x0];
            uint16_t p11 = sc[y1 * sw + x1];

            float r = (float)((p00 >> 11) & 0x1F) * w00 +
                      (float)((p10 >> 11) & 0x1F) * w10 +
                      (float)((p01 >> 11) & 0x1F) * w01 +
                      (float)((p11 >> 11) & 0x1F) * w11;
            float g = (float)((p00 >> 5) & 0x3F) * w00 +
                      (float)((p10 >> 5) & 0x3F) * w10 +
                      (float)((p01 >> 5) & 0x3F) * w01 +
                      (float)((p11 >> 5) & 0x3F) * w11;
            float b = (float)(p00 & 0x1F) * w00 +
                      (float)(p10 & 0x1F) * w10 +
                      (float)(p01 & 0x1F) * w01 +
                      (float)(p11 & 0x1F) * w11;
            dc[y * dw + x] = pack565(r, g, b);

            float a = (float)sa[y0 * sw + x0] * w00 +
                      (float)sa[y0 * sw + x1] * w10 +
                      (float)sa[y1 * sw + x0] * w01 +
                      (float)sa[y1 * sw + x1] * w11;
            int ai = (int)(a + 0.5f);
            if (ai < 0) ai = 0; else if (ai > 255) ai = 255;
            da[y * dw + x] = (uint8_t)ai;
        }
    }
}

int magic8_art_load(void) {
    if (s_loaded) {
        return 0;
    }

    s_sphere_buf = alloc_psram(SZ_SPHERE_DST);
    s_window_buf = alloc_psram(SZ_WINDOW_DST);
    s_spec_buf = alloc_psram(SZ_SPEC);
    s_disc_buf = alloc_psram(SZ_DISC_DST);
    s_tri_buf = alloc_psram(SZ_TRI);
    if (!s_sphere_buf || !s_window_buf || !s_spec_buf || !s_disc_buf || !s_tri_buf) {
        ESP_LOGE(TAG, "PSRAM-Allokation fuer Basis-Assets fehlgeschlagen");
        magic8_art_unload();
        return -1;
    }

    for (int i = 0; i < M8_DIE_FRAMES; i++) {
        s_die_buf[i] = alloc_psram(SZ_DIE);
        if (!s_die_buf[i]) {
            ESP_LOGE(TAG, "PSRAM-Allokation fuer Die-Frame %d fehlgeschlagen", i);
            magic8_art_unload();
            return -1;
        }
    }

    uint8_t *tmp = alloc_psram(SZ_SPHERE);
    if (!tmp) {
        ESP_LOGE(TAG, "PSRAM-Scratch-Puffer fehlgeschlagen");
        magic8_art_unload();
        return -1;
    }

    const ImgzBlob b_sphere = BLOB(m8_sphere);
    const ImgzBlob b_window = BLOB(m8_window);
    const ImgzBlob b_spec = BLOB(m8_spec);

    int ok = 1;
    if (unpack_into(&b_sphere, tmp, SZ_SPHERE) != 0) {
        ok = 0;
    } else {
        scale_rgb565_centered((const uint16_t *)tmp, 440, 440,
                              (uint16_t *)s_sphere_buf, (int)SPHERE_DST_W, (int)SPHERE_DST_H, 1.18f);
    }
    if (ok && unpack_into(&b_window, tmp, SZ_WINDOW) != 0) {
        ok = 0;
    } else if (ok) {
        scale_rgb565_centered((const uint16_t *)tmp, 440, 440,
                              (uint16_t *)s_window_buf, (int)SPHERE_DST_W, (int)SPHERE_DST_H, 1.06f);
    }
    heap_caps_free(tmp);

    if (!ok || unpack_into(&b_spec, s_spec_buf, SZ_SPEC) != 0) {
        magic8_art_unload();
        return -1;
    }

    for (int i = 0; i < M8_DIE_FRAMES; i++) {
        if (unpack_into(&k_die_blobs[i], s_die_buf[i], SZ_DIE) != 0) {
            magic8_art_unload();
            return -1;
        }
        init_dsc(&s_dsc_die[i], LV_COLOR_FORMAT_RGB565A8, 168, 168, SZ_DIE, s_die_buf[i]);
    }

    init_dsc(&s_dsc_sphere, LV_COLOR_FORMAT_RGB565, SPHERE_DST_W, SPHERE_DST_H, SZ_SPHERE_DST, s_sphere_buf);
    init_dsc(&s_dsc_window, LV_COLOR_FORMAT_RGB565, SPHERE_DST_W, SPHERE_DST_H, SZ_WINDOW_DST, s_window_buf);
    init_dsc(&s_dsc_spec, LV_COLOR_FORMAT_RGB565A8, 156, 150, SZ_SPEC, s_spec_buf);
    init_dsc(&s_dsc_disc, LV_COLOR_FORMAT_RGB565A8, DISC_DST_W, DISC_DST_H, SZ_DISC_DST, s_disc_buf);
    init_dsc(&s_dsc_tri, LV_COLOR_FORMAT_RGB565A8, 384, 340, SZ_TRI, s_tri_buf);

    s_disc_cur = -1;
    s_tri_cur = -1;
    s_loaded = 1;

    (void)magic8_art_disc(0);
    (void)magic8_art_tri(M8_TRI_BLUE);

    ESP_LOGI(TAG, "Magic-8-Ball-Assets in PSRAM geladen (466px Kugel / 200px 8-Scheibe)");
    return 0;
}

void magic8_art_unload(void) {
    if (s_sphere_buf) {
        heap_caps_free(s_sphere_buf);
        s_sphere_buf = NULL;
    }
    if (s_window_buf) {
        heap_caps_free(s_window_buf);
        s_window_buf = NULL;
    }
    if (s_spec_buf) {
        heap_caps_free(s_spec_buf);
        s_spec_buf = NULL;
    }
    if (s_disc_buf) {
        heap_caps_free(s_disc_buf);
        s_disc_buf = NULL;
    }
    if (s_tri_buf) {
        heap_caps_free(s_tri_buf);
        s_tri_buf = NULL;
    }
    for (int i = 0; i < M8_DIE_FRAMES; i++) {
        if (s_die_buf[i]) {
            heap_caps_free(s_die_buf[i]);
            s_die_buf[i] = NULL;
        }
    }
    s_loaded = 0;
    s_disc_cur = -1;
    s_tri_cur = -1;
}

const lv_image_dsc_t *magic8_art_sphere(void) {
    return s_loaded ? &s_dsc_sphere : NULL;
}

const lv_image_dsc_t *magic8_art_window(void) {
    return s_loaded ? &s_dsc_window : NULL;
}

const lv_image_dsc_t *magic8_art_spec(void) {
    return s_loaded ? &s_dsc_spec : NULL;
}

const lv_image_dsc_t *magic8_art_disc(int roast) {
    if (!s_loaded) {
        return NULL;
    }
    int want = roast ? 1 : 0;
    if (s_disc_cur != want) {
        const ImgzBlob b = want ? (ImgzBlob)BLOB(m8_disc8_roast) : (ImgzBlob)BLOB(m8_disc8);
        uint8_t *tmp = alloc_psram(SZ_DISC);
        if (tmp) {
            if (unpack_into(&b, tmp, SZ_DISC) == 0) {
                scale_rgb565a8(tmp, 160, 160, s_disc_buf, (int)DISC_DST_W, (int)DISC_DST_H);
                s_disc_cur = want;
            }
            heap_caps_free(tmp);
        }
    }
    return &s_dsc_disc;
}

const lv_image_dsc_t *magic8_art_tri(int idx) {
    if (!s_loaded) {
        return NULL;
    }
    if (idx < 0 || idx >= M8_TRI_COUNT) {
        idx = M8_TRI_BLUE;
    }
    if (s_tri_cur != idx) {
        if (unpack_into(&k_tri_blobs[idx], s_tri_buf, SZ_TRI) == 0) {
            s_tri_cur = idx;
        }
    }
    return &s_dsc_tri;
}

const lv_image_dsc_t *magic8_art_die(int frame) {
    if (!s_loaded) {
        return NULL;
    }
    if (frame < 0) {
        frame = 0;
    }
    frame %= M8_DIE_FRAMES;
    return &s_dsc_die[frame];
}
