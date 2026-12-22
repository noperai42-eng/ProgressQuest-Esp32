#include "app_audio.h"

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

static const char *TAG = "app_audio";
static const char *NVS_NS = "pocket_cfg";
static const char *NVS_KEY = "snd";
static const char *NVS_KEY_VOL = "vol";

#define AUDIO_SR        22050
#define AUDIO_VOL_DEF   60
#define AUDIO_CHUNK     256
#define AUDIO_TWO_PI    6.2831853f

typedef enum {
    WAVE_SINE = 0,
    WAVE_TRI,
    WAVE_WARM_SQ,
    WAVE_NOISE,
    WAVE_BELL
} WaveKind;

static esp_codec_dev_handle_t s_spk = NULL;
static QueueHandle_t s_q = NULL;
static volatile int s_enabled = 1;
static volatile int s_vol = AUDIO_VOL_DEF;
static volatile int s_vol_dirty = 1;
static int s_muted = 1;
static uint32_t s_noise_seed = 0x13579BDFu;

static int vol_to_hw(int pct) {
    if (pct <= 0) {
        return 0;
    }
    if (pct > 100) {
        pct = 100;
    }
    return 36 + (pct * 62) / 100;
}

static void save_audio_nvs(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u8(h, NVS_KEY, (uint8_t)s_enabled);
        (void)nvs_set_u8(h, NVS_KEY_VOL, (uint8_t)s_vol);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static float next_noise(void) {
    s_noise_seed = s_noise_seed * 1664525u + 1013904223u;
    int16_t v = (int16_t)(s_noise_seed >> 16);
    return (float)v / 32768.0f;
}

static void write_silence_ms(int ms) {
    if (!s_spk || ms <= 0) {
        return;
    }
    int16_t zeros[AUDIO_CHUNK];
    memset(zeros, 0, sizeof(zeros));
    int left = (AUDIO_SR * ms) / 1000;
    while (left > 0) {
        int n = (left > AUDIO_CHUNK) ? AUDIO_CHUNK : left;
        (void)esp_codec_dev_write(s_spk, zeros, n * (int)sizeof(int16_t));
        left -= n;
    }
}

static void synth_tone(float f0, float f1, int ms, float amp, WaveKind wave, float decay) {
    if (!s_spk || ms <= 0) {
        return;
    }
    int total = (AUDIO_SR * ms) / 1000;
    if (total < 1) {
        total = 1;
    }
    int attack = (AUDIO_SR * 3) / 1000; /* 3ms weicher Einschwing-Fade */
    if (attack < 1) {
        attack = 1;
    }

    int16_t buf[AUDIO_CHUNK];
    float phase = 0.0f;
    float phase2 = 0.0f;
    int done = 0;

    while (done < total) {
        int n = total - done;
        if (n > AUDIO_CHUNK) {
            n = AUDIO_CHUNK;
        }
        for (int i = 0; i < n; i++) {
            int idx = done + i;
            float t = (float)idx / (float)total;
            float freq = f0 + (f1 - f0) * t;
            phase += AUDIO_TWO_PI * freq / (float)AUDIO_SR;
            if (phase >= AUDIO_TWO_PI) {
                phase -= AUDIO_TWO_PI;
            }

            float env = expf(-decay * t);
            if (idx < attack) {
                env *= (float)idx / (float)attack;
            }
            if (idx > total - attack) {
                env *= (float)(total - idx) / (float)attack;
            }

            float s = 0.0f;
            switch (wave) {
            case WAVE_SINE:
                s = sinf(phase);
                break;
            case WAVE_TRI: {
                float p = phase / AUDIO_TWO_PI;
                s = 4.0f * fabsf(p - 0.5f) - 1.0f;
                break;
            }
            case WAVE_WARM_SQ:
                /* Weicher Retro-Mix: Grundton + gedämpfte 3. Harmonische */
                s = 0.72f * sinf(phase) + 0.28f * sinf(3.0f * phase);
                break;
            case WAVE_BELL:
                phase2 += AUDIO_TWO_PI * (freq * 2.756f) / (float)AUDIO_SR;
                if (phase2 >= AUDIO_TWO_PI) {
                    phase2 -= AUDIO_TWO_PI;
                }
                s = 0.70f * sinf(phase) + 0.30f * sinf(phase2) * expf(-3.5f * t);
                break;
            case WAVE_NOISE:
                s = 0.65f * next_noise() + 0.35f * sinf(phase);
                break;
            }

            float out = s * env * amp * 26000.0f;
            if (out > 32000.0f) {
                out = 32000.0f;
            } else if (out < -32000.0f) {
                out = -32000.0f;
            }
            buf[i] = (int16_t)out;
        }
        (void)esp_codec_dev_write(s_spk, buf, n * (int)sizeof(int16_t));
        done += n;
    }
}

static void render_sfx(AppSfx sfx) {
    switch (sfx) {
    case APP_SFX_CLICK:
        synth_tone(920.0f, 620.0f, 20, 0.28f, WAVE_SINE, 5.5f);
        break;

    case APP_SFX_DICE_ROLL:
        synth_tone(460.0f, 290.0f, 28, 0.36f, WAVE_NOISE, 6.0f);
        write_silence_ms(22);
        synth_tone(580.0f, 360.0f, 26, 0.38f, WAVE_NOISE, 6.0f);
        write_silence_ms(20);
        synth_tone(510.0f, 320.0f, 26, 0.35f, WAVE_NOISE, 6.0f);
        write_silence_ms(24);
        synth_tone(640.0f, 410.0f, 30, 0.40f, WAVE_NOISE, 5.5f);
        break;

    case APP_SFX_NAT20:
        synth_tone(523.25f, 523.25f, 70, 0.45f, WAVE_WARM_SQ, 2.2f);  /* C5 */
        synth_tone(659.25f, 659.25f, 70, 0.48f, WAVE_WARM_SQ, 2.2f);  /* E5 */
        synth_tone(783.99f, 783.99f, 75, 0.50f, WAVE_WARM_SQ, 2.0f);  /* G5 */
        synth_tone(1046.50f, 1046.50f, 175, 0.52f, WAVE_BELL, 3.2f);  /* C6 */
        break;

    case APP_SFX_NAT1:
        synth_tone(246.94f, 220.00f, 110, 0.45f, WAVE_TRI, 2.4f);     /* B3 -> A3 */
        synth_tone(207.65f, 164.81f, 190, 0.48f, WAVE_TRI, 3.0f);     /* G#3 -> E3 */
        break;

    case APP_SFX_M8_REVEAL:
        synth_tone(440.00f, 440.00f, 95, 0.38f, WAVE_BELL, 3.0f);     /* A4 */
        synth_tone(659.25f, 659.25f, 105, 0.40f, WAVE_BELL, 3.0f);    /* E5 */
        synth_tone(880.00f, 880.00f, 180, 0.42f, WAVE_BELL, 3.4f);    /* A5 */
        break;

    case APP_SFX_M8_LEGENDARY:
        synth_tone(587.33f, 587.33f, 75, 0.42f, WAVE_BELL, 2.4f);     /* D5 */
        synth_tone(739.99f, 739.99f, 75, 0.45f, WAVE_BELL, 2.4f);     /* F#5 */
        synth_tone(880.00f, 880.00f, 80, 0.48f, WAVE_BELL, 2.4f);     /* A5 */
        synth_tone(1174.66f, 1174.66f, 200, 0.50f, WAVE_BELL, 3.2f);  /* D6 */
        break;

    case APP_SFX_HIT:
        synth_tone(260.0f, 95.0f, 95, 0.55f, WAVE_NOISE, 4.8f);
        break;

    case APP_SFX_CRIT:
        synth_tone(320.0f, 110.0f, 80, 0.55f, WAVE_NOISE, 4.2f);
        synth_tone(880.0f, 1174.66f, 120, 0.48f, WAVE_WARM_SQ, 3.0f);
        break;

    case APP_SFX_BLOCK:
        synth_tone(540.0f, 420.0f, 110, 0.46f, WAVE_BELL, 4.8f);
        break;

    case APP_SFX_POTION:
        synth_tone(523.25f, 659.25f, 65, 0.36f, WAVE_SINE, 2.5f);
        synth_tone(659.25f, 783.99f, 65, 0.38f, WAVE_SINE, 2.5f);
        synth_tone(783.99f, 1046.50f, 105, 0.42f, WAVE_BELL, 3.2f);
        break;

    case APP_SFX_COINS:
        synth_tone(987.77f, 987.77f, 55, 0.40f, WAVE_BELL, 4.0f);     /* B5 */
        synth_tone(1318.51f, 1318.51f, 130, 0.44f, WAVE_BELL, 3.6f);  /* E6 */
        break;

    case APP_SFX_LEVEL_UP:
        synth_tone(440.00f, 440.00f, 70, 0.44f, WAVE_WARM_SQ, 2.0f);  /* A4 */
        synth_tone(554.37f, 554.37f, 70, 0.46f, WAVE_WARM_SQ, 2.0f);  /* C#5 */
        synth_tone(659.25f, 659.25f, 75, 0.48f, WAVE_WARM_SQ, 2.0f);  /* E5 */
        synth_tone(880.00f, 880.00f, 200, 0.52f, WAVE_BELL, 3.0f);    /* A5 */
        break;

    case APP_SFX_GAME_OVER:
        synth_tone(392.00f, 369.99f, 130, 0.44f, WAVE_TRI, 2.2f);     /* G4 -> F#4 */
        synth_tone(349.23f, 329.63f, 130, 0.44f, WAVE_TRI, 2.2f);     /* F4 -> E4 */
        synth_tone(293.66f, 220.00f, 230, 0.46f, WAVE_TRI, 2.8f);     /* D4 -> A3 */
        break;

    case APP_SFX_WALL_BUMP:
        synth_tone(310.0f, 145.0f, 20, 0.28f, WAVE_NOISE, 7.0f);
        break;

    case APP_SFX_TRAP:
        synth_tone(230.0f, 68.0f, 110, 0.48f, WAVE_SINE, 3.2f);
        synth_tone(150.0f, 75.0f, 75, 0.40f, WAVE_NOISE, 5.2f);
        break;

    case APP_SFX_PORTAL:
        synth_tone(659.25f, 659.25f, 65, 0.38f, WAVE_BELL, 2.6f);     /* E5 */
        synth_tone(830.61f, 830.61f, 65, 0.40f, WAVE_BELL, 2.6f);     /* G#5 */
        synth_tone(987.77f, 987.77f, 75, 0.44f, WAVE_BELL, 2.4f);     /* B5 */
        synth_tone(1318.51f, 1318.51f, 190, 0.48f, WAVE_BELL, 3.2f);  /* E6 */
        break;

    case APP_SFX_LOCK_PIN:
        synth_tone(1280.0f, 1040.0f, 22, 0.34f, WAVE_BELL, 6.5f);
        synth_tone(420.0f, 260.0f, 18, 0.24f, WAVE_NOISE, 7.5f);
        break;

    case APP_SFX_LOCK_BREAK:
        synth_tone(340.0f, 110.0f, 55, 0.48f, WAVE_NOISE, 5.5f);
        synth_tone(195.0f, 92.0f, 115, 0.44f, WAVE_TRI, 3.6f);
        break;

    case APP_SFX_LOCK_OPEN:
        synth_tone(523.25f, 523.25f, 55, 0.36f, WAVE_BELL, 3.0f);     /* C5 */
        synth_tone(659.25f, 659.25f, 65, 0.40f, WAVE_BELL, 2.8f);     /* E5 */
        synth_tone(783.99f, 783.99f, 75, 0.44f, WAVE_BELL, 2.6f);     /* G5 */
        synth_tone(1046.50f, 1046.50f, 200, 0.50f, WAVE_BELL, 3.2f);  /* C6 */
        break;

    case APP_SFX_KAISER_FANFARE:
        synth_tone(392.00f, 392.00f, 70, 0.42f, WAVE_WARM_SQ, 2.4f);  /* G4 */
        write_silence_ms(18);
        synth_tone(392.00f, 392.00f, 65, 0.44f, WAVE_WARM_SQ, 2.4f);  /* G4 */
        synth_tone(587.33f, 587.33f, 95, 0.46f, WAVE_WARM_SQ, 2.0f);  /* D5 */
        synth_tone(783.99f, 783.99f, 220, 0.50f, WAVE_BELL, 2.8f);    /* G5 */
        break;

    case APP_SFX_KAISER_BAD:
        synth_tone(165.0f, 110.0f, 160, 0.46f, WAVE_TRI, 2.6f);
        synth_tone(110.0f, 78.0f, 120, 0.38f, WAVE_NOISE, 4.2f);
        break;

    default:
        break;
    }
    write_silence_ms(16);
}

static void audio_task(void *arg) {
    (void)arg;
    for (;;) {
        AppSfx sfx = APP_SFX_NONE;
        TickType_t wait = s_muted ? portMAX_DELAY : pdMS_TO_TICKS(80);
        if (xQueueReceive(s_q, &sfx, wait) == pdTRUE) {
            if (!s_enabled || s_vol <= 0 || !s_spk || sfx == APP_SFX_NONE) {
                continue;
            }
            if (s_vol_dirty) {
                s_vol_dirty = 0;
                (void)esp_codec_dev_set_out_vol(s_spk, vol_to_hw(s_vol));
            }
            if (s_muted) {
                (void)esp_codec_dev_set_out_mute(s_spk, false);
                s_muted = 0;
            }
            render_sfx(sfx);
        } else if (!s_muted && s_spk) {
            /* Im Leerlauf muten, damit der Verstaerker nicht rauscht */
            (void)esp_codec_dev_set_out_mute(s_spk, true);
            s_muted = 1;
        }
    }
}

void app_audio_init(void) {
    /* Gespeicherten Tonstatus & Lautstaerke aus NVS laden */
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t v = 1;
        if (nvs_get_u8(h, NVS_KEY, &v) == ESP_OK) {
            s_enabled = v ? 1 : 0;
        }
        uint8_t vol = AUDIO_VOL_DEF;
        if (nvs_get_u8(h, NVS_KEY_VOL, &vol) == ESP_OK && vol <= 100) {
            s_vol = (int)vol;
        }
        nvs_close(h);
    }

    s_spk = bsp_audio_codec_speaker_init();
    if (!s_spk) {
        ESP_LOGW(TAG, "ES8311 Lautsprecher-Codec nicht verfuegbar");
        return;
    }

    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = 16,
        .channel = 1,
        .sample_rate = AUDIO_SR,
    };
    if (esp_codec_dev_open(s_spk, &fs) != ESP_OK) {
        ESP_LOGW(TAG, "esp_codec_dev_open fehlgeschlagen");
        s_spk = NULL;
        return;
    }
    (void)esp_codec_dev_set_out_vol(s_spk, vol_to_hw(s_vol));
    s_vol_dirty = 0;
    (void)esp_codec_dev_set_out_mute(s_spk, true);
    s_muted = 1;

    s_q = xQueueCreate(8, sizeof(AppSfx));
    if (s_q) {
        xTaskCreate(audio_task, "app_sfx", 4096, NULL, 3, NULL);
    }
    ESP_LOGI(TAG, "Audio bereit (ES8311 @ %d Hz, Vol %d%%, Ton=%s)",
             AUDIO_SR, s_vol, s_enabled ? "AN" : "AUS");
}

void app_audio_play(AppSfx sfx) {
    if (!s_enabled || s_vol <= 0 || !s_q || !s_spk || sfx == APP_SFX_NONE) {
        return;
    }
    (void)xQueueSend(s_q, &sfx, 0);
}

int app_audio_is_enabled(void) {
    return (s_enabled && s_vol > 0) ? 1 : 0;
}

void app_audio_set_enabled(int on) {
    s_enabled = on ? 1 : 0;
    if (s_enabled && s_vol <= 0) {
        s_vol = AUDIO_VOL_DEF;
        s_vol_dirty = 1;
    }
    save_audio_nvs();
    ESP_LOGI(TAG, "Ton %s (Vol %d%%)", s_enabled ? "AN" : "AUS", s_vol);
}

int app_audio_toggle(void) {
    app_audio_set_enabled(!(s_enabled && s_vol > 0));
    if (s_enabled && s_vol > 0) {
        app_audio_play(APP_SFX_CLICK);
    }
    return app_audio_is_enabled();
}

int app_audio_get_volume(void) {
    return s_vol;
}

void app_audio_set_volume(int pct) {
    if (pct < 0) {
        pct = 0;
    } else if (pct > 100) {
        pct = 100;
    }
    s_vol = pct;
    s_vol_dirty = 1;
    s_enabled = (pct > 0) ? 1 : 0;
    save_audio_nvs();
    ESP_LOGI(TAG, "Lautstaerke gesetzt: %d%% (Ton=%s)", s_vol, s_enabled ? "AN" : "AUS");
}

int app_audio_volume_step(int delta_pct) {
    int next;
    if (delta_pct > 0 && !s_enabled) {
        next = (s_vol > 0) ? s_vol : 20;
    } else if (delta_pct < 0 && !s_enabled) {
        next = 0;
    } else {
        next = s_vol + delta_pct;
    }
    if (next < 0) {
        next = 0;
    } else if (next > 100) {
        next = 100;
    }
    /* Auf 20%-Stufen einrasten */
    next = ((next + 10) / 20) * 20;
    if (next > 100) {
        next = 100;
    }
    app_audio_set_volume(next);
    if (next > 0) {
        app_audio_play(APP_SFX_CLICK);
    }
    return next;
}
