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
static const char *NVS_KEY_BGM = "bgm";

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
static volatile int s_music_enabled = 1;
static volatile int s_vol = AUDIO_VOL_DEF;
static volatile int s_vol_dirty = 1;
static int s_muted = 1;
static uint32_t s_noise_seed = 0x13579BDFu;
static volatile int s_bgm_wanted = 0;
static volatile int s_bgm_reset = 0;
static volatile int s_bgm_track = APP_BGM_MENU;
static int s_bgm_step = 0;
static volatile float s_bgm_target_duck = 1.0f;
static float s_bgm_duck = 0.0f;
static volatile int s_click_trigger = 0;
static int s_click_samples_left = 0;
static int s_click_total_samples = 1;
static float s_click_ph = 0.0f;

/* ============================================================================
 * MENUE-HINTERGRUNDMUSIK: 64-Step Heavy-Metal / Dungeon-Synth (E-Moll/Phrygisch)
 * 8 Takte x 8 Achtel (~160 BPM -> 188 ms/Step), 100% eigene Komposition
 * ========================================================================== */

#define BGM_STEP_MS     188
#define BGM_PM          0x01u /* Palm-muted Staccato-Chug */
#define BGM_HOLD        0x02u /* Laengerer Sustain */
#define BGM_DRUM_MASK   0x0Cu
#define BGM_KICK        0x04u
#define BGM_SNARE       0x08u
#define BGM_HAT         0x0Cu

typedef struct {
    uint16_t bass_hz;
    uint16_t lead_hz;
    uint8_t flags;
} BgmStep;

/* Frequenzen (gerundet, gut hoerbar auf kleinem Speaker: Bass C3..C4 + Quinte) */
#define N_C3   131
#define N_D3   147
#define N_DS3  156
#define N_E3   165
#define N_F3   175
#define N_FS3  185
#define N_G3   196
#define N_A3   220
#define N_B3   247

#define N_G4   392
#define N_A4   440
#define N_B4   494
#define N_C5   523
#define N_D5   587
#define N_DS5  622
#define N_E5   659
#define N_FS5  740
#define N_G5   784
#define N_A5   880
#define N_B5   988
#define N_FS4  370

static const BgmStep k_bgm_seq[] = {
    /* Takt 1: Treibendes E3-Pedalton-Chug */
    {N_E3, 0,     BGM_PM | BGM_KICK},
    {N_E3, 0,     BGM_PM | BGM_HAT},
    {N_E3, 0,     BGM_PM | BGM_SNARE},
    {N_G3, 0,     BGM_PM | BGM_HAT},
    {N_E3, 0,     BGM_PM | BGM_KICK},
    {N_A3, 0,     BGM_PM | BGM_HAT},
    {N_F3, 0,     BGM_PM | BGM_SNARE},
    {N_B3, 0,     BGM_PM | BGM_HAT},
    /* Takt 2: Dramatischer Lead-Einstieg (E5-D5-C5-B4) */
    {N_E3, N_E5,  BGM_PM | BGM_KICK},
    {N_E3, N_E5,  BGM_PM | BGM_HAT},
    {N_E3, N_D5,  BGM_PM | BGM_SNARE},
    {N_G3, N_D5,  BGM_PM | BGM_HAT},
    {N_E3, N_C5,  BGM_PM | BGM_KICK},
    {N_A3, N_C5,  BGM_PM | BGM_HAT},
    {N_B3, N_B4,  BGM_HOLD | BGM_SNARE},
    {N_B3, N_B4,  BGM_PM | BGM_HAT},

    /* Takt 3: Epische Dungeon-Melodie I (E3 -> C3) */
    {N_E3, N_E5,  BGM_PM | BGM_KICK},
    {N_E3, N_B4,  BGM_PM | BGM_HAT},
    {N_E3, N_C5,  BGM_PM | BGM_SNARE},
    {N_E3, N_D5,  BGM_PM | BGM_HAT},
    {N_C3, N_C5,  BGM_PM | BGM_KICK},
    {N_C3, N_B4,  BGM_PM | BGM_HAT},
    {N_C3, N_A4,  BGM_PM | BGM_SNARE},
    {N_C3, N_G4,  BGM_PM | BGM_HAT},
    /* Takt 4: Epische Dungeon-Melodie II (D3 -> E3) */
    {N_D3, N_A4,  BGM_PM | BGM_KICK},
    {N_D3, N_B4,  BGM_PM | BGM_HAT},
    {N_D3, N_C5,  BGM_PM | BGM_SNARE},
    {N_D3, N_A4,  BGM_PM | BGM_HAT},
    {N_E3, N_B4,  BGM_HOLD | BGM_KICK},
    {N_E3, N_B4,  BGM_HOLD | BGM_HAT},
    {N_E3, N_B4,  BGM_PM | BGM_SNARE},
    {N_E3, 0,     BGM_PM | BGM_HAT},

    /* Takt 5: Harmonisch-Moll-Steigerung I (C3 -> D3) */
    {N_C3, N_E5,  BGM_PM | BGM_KICK},
    {N_C3, N_G5,  BGM_PM | BGM_HAT},
    {N_C3, N_FS5, BGM_PM | BGM_SNARE},
    {N_C3, N_E5,  BGM_PM | BGM_HAT},
    {N_D3, N_D5,  BGM_PM | BGM_KICK},
    {N_D3, N_FS5, BGM_PM | BGM_HAT},
    {N_D3, N_E5,  BGM_PM | BGM_SNARE},
    {N_D3, N_D5,  BGM_PM | BGM_HAT},
    /* Takt 6: Harmonisch-Moll-Steigerung II (B3 -> D#3 / F#3) */
    {N_B3, N_B4,  BGM_PM | BGM_KICK},
    {N_B3, N_DS5, BGM_PM | BGM_HAT},
    {N_B3, N_FS5, BGM_PM | BGM_SNARE},
    {N_B3, N_B5,  BGM_PM | BGM_HAT},
    {N_DS3, N_A5, BGM_PM | BGM_KICK},
    {N_DS3, N_G5, BGM_PM | BGM_HAT},
    {N_FS3, N_FS5, BGM_HOLD | BGM_SNARE},
    {N_FS3, N_DS5, BGM_PM | BGM_HAT},

    /* Takt 7: Galopp-Hoehepunkt (E3 -> A3) */
    {N_E3, N_E5,  BGM_PM | BGM_KICK},
    {N_E3, N_E5,  BGM_PM | BGM_KICK},
    {N_E3, N_G5,  BGM_PM | BGM_SNARE},
    {N_E3, N_FS5, BGM_PM | BGM_HAT},
    {N_A3, N_E5,  BGM_PM | BGM_KICK},
    {N_A3, N_D5,  BGM_PM | BGM_HAT},
    {N_A3, N_C5,  BGM_PM | BGM_SNARE},
    {N_A3, N_B4,  BGM_PM | BGM_HAT},
    /* Takt 8: Phrygischer Turnaround (F3 -> B3 / D#3) */
    {N_F3, N_C5,  BGM_PM | BGM_KICK},
    {N_F3, N_B4,  BGM_PM | BGM_HAT},
    {N_F3, N_A4,  BGM_PM | BGM_SNARE},
    {N_F3, N_G4,  BGM_PM | BGM_HAT},
    {N_B3, N_FS4, BGM_PM | BGM_KICK},
    {N_DS3, N_DS5, BGM_PM | BGM_KICK},
    {N_E3, N_E5,  BGM_HOLD | BGM_SNARE},
    {N_B3, 0,     BGM_PM | BGM_HAT},
};

#define BGM_LEN ((int)(sizeof(k_bgm_seq) / sizeof(k_bgm_seq[0])))

/* Zusaetzliche Noten fuer die 10 individuellen Spiel-Melodien */
#define N_G2   98
#define N_F4   349
#define N_E4   330
#define N_D4   294
#define N_C4   262
#define N_DS4  311
#define N_GS4  415
#define N_AS4  466
#define N_CS5  554
#define N_F5   698
#define N_GS5  831
#define N_AS5  932
#define N_C6   1047

/* 1. Dungeon D20: Heroisches D-Moll RPG-Abenteuer (32 Steps) */
static const BgmStep k_bgm_dungeon[] = {
    {N_D3, N_D5,  BGM_PM|BGM_KICK}, {N_D3, 0,     BGM_PM|BGM_HAT},
    {N_D3, N_F5,  BGM_PM|BGM_SNARE},{N_D3, N_E5,  BGM_PM|BGM_HAT},
    {N_A3, N_A4,  BGM_PM|BGM_KICK}, {N_A3, N_D5,  BGM_PM|BGM_HAT},
    {N_G3, N_E5,  BGM_HOLD|BGM_SNARE},{N_G3, 0,   BGM_PM|BGM_HAT},
    {N_F3, N_F5,  BGM_PM|BGM_KICK}, {N_F3, N_G5,  BGM_PM|BGM_HAT},
    {N_F3, N_A5,  BGM_HOLD|BGM_SNARE},{N_F3, N_G5,BGM_PM|BGM_HAT},
    {N_C3, N_E5,  BGM_PM|BGM_KICK}, {N_C3, N_D5,  BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_HOLD|BGM_SNARE},{N_D3, 0,   BGM_PM|BGM_HAT},
    {N_D3, N_A5,  BGM_PM|BGM_KICK}, {N_D3, N_G5,  BGM_PM|BGM_HAT},
    {N_D3, N_F5,  BGM_PM|BGM_SNARE},{N_C3, N_E5,  BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_PM|BGM_KICK}, {N_G3, N_E5,  BGM_PM|BGM_HAT},
    {N_A3, N_F5,  BGM_HOLD|BGM_SNARE},{N_A3, N_E5,BGM_PM|BGM_HAT},
    {N_F3, N_D5,  BGM_PM|BGM_KICK}, {N_G3, N_C5,  BGM_PM|BGM_HAT},
    {N_A3, N_CS5, BGM_HOLD|BGM_SNARE},{N_A3, N_E5,BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_HOLD|BGM_KICK},{N_D3, N_A4,  BGM_HOLD|BGM_HAT},
    {N_D3, N_D5,  BGM_HOLD|BGM_SNARE},{N_A3, 0,   BGM_PM|BGM_HAT},
};

/* 2. Dice Bag: Gemuetliche Tavernen-Laute (16 Steps) */
static const BgmStep k_bgm_dice[] = {
    {N_G3, N_G4,  BGM_HOLD|BGM_KICK}, {0,    N_B4,  BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_PM|BGM_SNARE},  {0,    N_B4,  BGM_PM|BGM_HAT},
    {N_F3, N_C5,  BGM_HOLD|BGM_KICK}, {0,    N_A4,  BGM_PM|BGM_HAT},
    {N_C3, N_G4,  BGM_PM|BGM_SNARE},  {0,    N_A4,  BGM_PM|BGM_HAT},
    {N_G3, N_B4,  BGM_HOLD|BGM_KICK}, {0,    N_D5,  BGM_PM|BGM_HAT},
    {N_E3, N_E5,  BGM_PM|BGM_SNARE},  {0,    N_D5,  BGM_PM|BGM_HAT},
    {N_D3, N_C5,  BGM_HOLD|BGM_KICK}, {N_D3, N_B4,  BGM_PM|BGM_HAT},
    {N_G3, N_G4,  BGM_HOLD|BGM_SNARE},{0,    0,     BGM_PM|BGM_HAT},
};

/* 3. Magic 8-Ball: Mystische Orakel-Glocken (16 Steps) */
static const BgmStep k_bgm_magic8[] = {
    {N_A3, N_E5,  BGM_HOLD}, {0,    N_A5,  BGM_HOLD},
    {0,    N_C5,  BGM_HOLD}, {0,    N_E5,  BGM_HOLD},
    {N_F3, N_C5,  BGM_HOLD}, {0,    N_F5,  BGM_HOLD},
    {0,    N_A4,  BGM_HOLD}, {0,    N_C5,  BGM_HOLD},
    {N_G3, N_D5,  BGM_HOLD}, {0,    N_G5,  BGM_HOLD},
    {0,    N_B4,  BGM_HOLD}, {0,    N_D5,  BGM_HOLD},
    {N_E3, N_E5,  BGM_HOLD}, {0,    N_GS5, BGM_HOLD},
    {N_A3, N_A5,  BGM_HOLD}, {0,    0,     0},
};

/* 4. Catacomb Maze: Geheimnisvolle Katakomben (32 Steps) */
static const BgmStep k_bgm_maze[] = {
    {N_C3, N_G4,  BGM_PM|BGM_HAT}, {0,    N_DS5, BGM_HOLD},
    {N_C3, 0,     BGM_PM|BGM_KICK},{0,    N_D5,  BGM_PM|BGM_HAT},
    {N_DS3,N_G4,  BGM_PM|BGM_HAT}, {0,    N_C5,  BGM_HOLD},
    {N_D3, 0,     BGM_PM|BGM_KICK},{0,    N_B4,  BGM_PM|BGM_HAT},
    {N_C3, N_C5,  BGM_HOLD|BGM_KICK},{0,  N_G4,  BGM_PM|BGM_HAT},
    {N_G3, N_DS5, BGM_PM|BGM_SNARE},{0,   N_D5,  BGM_PM|BGM_HAT},
    {N_F3, N_C5,  BGM_HOLD|BGM_KICK},{0,  N_GS4, BGM_PM|BGM_HAT},
    {N_G3, N_G4,  BGM_HOLD|BGM_SNARE},{0, 0,     BGM_PM|BGM_HAT},
    {N_C3, N_C5,  BGM_PM|BGM_KICK}, {N_C3, N_D5, BGM_PM|BGM_HAT},
    {N_DS3,N_DS5, BGM_PM|BGM_SNARE},{0,   N_G5,  BGM_PM|BGM_HAT},
    {N_F3, N_F5,  BGM_HOLD|BGM_KICK},{0,  N_DS5, BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_HOLD|BGM_SNARE},{0, N_C5,  BGM_PM|BGM_HAT},
    {N_DS3,N_DS5, BGM_PM|BGM_KICK},{0,    N_C5,  BGM_PM|BGM_HAT},
    {N_D3, N_B4,  BGM_PM|BGM_SNARE},{0,   N_G4,  BGM_PM|BGM_HAT},
    {N_C3, N_C5,  BGM_HOLD|BGM_KICK},{0,  0,     0},
    {N_G3, N_D5,  BGM_PM|BGM_HAT}, {0,    N_B4,  BGM_PM|BGM_HAT},
};

/* 5. Lockpick-Ring: Spannungsvoller Schleicher-Groove (32 Steps) */
static const BgmStep k_bgm_lockpick[] = {
    {N_FS3,0,     BGM_PM|BGM_KICK}, {N_FS3,N_CS5, BGM_PM|BGM_HAT},
    {0,    0,     BGM_PM|BGM_HAT},  {N_FS3,N_A4,  BGM_PM|BGM_HAT},
    {N_FS3,0,     BGM_PM|BGM_SNARE},{0,    N_CS5, BGM_PM|BGM_HAT},
    {N_E3, 0,     BGM_PM|BGM_KICK}, {N_FS3,N_E5,  BGM_PM|BGM_HAT},
    {N_D3, 0,     BGM_PM|BGM_KICK}, {N_D3, N_D5,  BGM_PM|BGM_HAT},
    {0,    0,     BGM_PM|BGM_HAT},  {N_D3, N_A4,  BGM_PM|BGM_HAT},
    {N_E3, 0,     BGM_PM|BGM_SNARE},{0,    N_B4,  BGM_PM|BGM_HAT},
    {N_FS3,N_CS5, BGM_PM|BGM_KICK}, {0,    0,     BGM_PM|BGM_HAT},
    {N_FS3,N_A5,  BGM_PM|BGM_KICK}, {0,    N_GS5, BGM_PM|BGM_HAT},
    {N_FS3,N_FS5, BGM_PM|BGM_SNARE},{0,    N_CS5, BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_PM|BGM_KICK}, {0,    N_E5,  BGM_PM|BGM_HAT},
    {N_E3, N_FS5, BGM_PM|BGM_SNARE},{0,    N_E5,  BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_PM|BGM_KICK}, {0,    N_CS5, BGM_PM|BGM_HAT},
    {N_E3, N_B4,  BGM_PM|BGM_SNARE},{0,    N_GS4, BGM_PM|BGM_HAT},
    {N_FS3,N_A4,  BGM_HOLD|BGM_KICK},{0,   N_CS5, BGM_PM|BGM_HAT},
    {N_FS3,N_FS4, BGM_PM|BGM_SNARE},{0,    0,     BGM_PM|BGM_HAT},
};

/* 6. Pocket Kaiser: Hoefisch-mittelalterlicher Tanz in D-Dorisch (32 Steps) */
static const BgmStep k_bgm_kaiser[] = {
    {N_D3, N_D5,  BGM_HOLD|BGM_KICK},{0,   N_E5,  BGM_PM|BGM_HAT},
    {N_A3, N_F5,  BGM_PM|BGM_SNARE}, {0,   N_G5,  BGM_PM|BGM_HAT},
    {N_C3, N_E5,  BGM_HOLD|BGM_KICK},{0,   N_D5,  BGM_PM|BGM_HAT},
    {N_G3, N_C5,  BGM_PM|BGM_SNARE}, {0,   N_A4,  BGM_PM|BGM_HAT},
    {N_D3, N_B4,  BGM_HOLD|BGM_KICK},{0,   N_C5,  BGM_PM|BGM_HAT},
    {N_A3, N_D5,  BGM_HOLD|BGM_SNARE},{0,  N_E5,  BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_PM|BGM_KICK},  {0,   N_B4,  BGM_PM|BGM_HAT},
    {N_D3, N_A4,  BGM_HOLD|BGM_SNARE},{0,  0,     BGM_PM|BGM_HAT},
    {N_F3, N_A5,  BGM_HOLD|BGM_KICK},{0,   N_G5,  BGM_PM|BGM_HAT},
    {N_C3, N_F5,  BGM_PM|BGM_SNARE}, {0,   N_E5,  BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_HOLD|BGM_KICK},{0,   N_E5,  BGM_PM|BGM_HAT},
    {N_D3, N_F5,  BGM_HOLD|BGM_SNARE},{0,  N_D5,  BGM_PM|BGM_HAT},
    {N_C3, N_E5,  BGM_PM|BGM_KICK},  {0,   N_C5,  BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_PM|BGM_SNARE}, {0,   N_B4,  BGM_PM|BGM_HAT},
    {N_A3, N_CS5, BGM_HOLD|BGM_KICK},{0,   N_E5,  BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_HOLD|BGM_SNARE},{0,  0,     BGM_PM|BGM_HAT},
};

/* 7. Tavernen-Puck: Flottes E-Moll Arcade-Riff (32 Steps) */
static const BgmStep k_bgm_puck[] = {
    {N_E3, N_E5,  BGM_PM|BGM_KICK}, {N_E3, N_G5,  BGM_PM|BGM_HAT},
    {N_E3, N_B5,  BGM_PM|BGM_SNARE},{N_E3, N_G5,  BGM_PM|BGM_HAT},
    {N_C3, N_A5,  BGM_PM|BGM_KICK}, {N_C3, N_G5,  BGM_PM|BGM_HAT},
    {N_C3, N_E5,  BGM_PM|BGM_SNARE},{N_C3, N_C5,  BGM_PM|BGM_HAT},
    {N_D3, N_FS5, BGM_PM|BGM_KICK}, {N_D3, N_A5,  BGM_PM|BGM_HAT},
    {N_D3, N_G5,  BGM_PM|BGM_SNARE},{N_D3, N_FS5, BGM_PM|BGM_HAT},
    {N_B3, N_E5,  BGM_PM|BGM_KICK}, {N_B3, N_DS5, BGM_PM|BGM_HAT},
    {N_B3, N_FS5, BGM_PM|BGM_SNARE},{N_B3, N_B4,  BGM_PM|BGM_HAT},
    {N_E3, N_G5,  BGM_PM|BGM_KICK}, {N_E3, N_E5,  BGM_PM|BGM_HAT},
    {N_G3, N_B5,  BGM_PM|BGM_SNARE},{N_G3, N_A5,  BGM_PM|BGM_HAT},
    {N_A3, N_G5,  BGM_PM|BGM_KICK}, {N_A3, N_E5,  BGM_PM|BGM_HAT},
    {N_A3, N_A5,  BGM_PM|BGM_SNARE},{N_A3, N_G5,  BGM_PM|BGM_HAT},
    {N_C3, N_FS5, BGM_PM|BGM_KICK}, {N_C3, N_E5,  BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_PM|BGM_SNARE},{N_D3, N_FS5, BGM_PM|BGM_HAT},
    {N_E3, N_E5,  BGM_HOLD|BGM_KICK},{N_E3, N_B4, BGM_PM|BGM_HAT},
    {N_B3, N_DS5, BGM_PM|BGM_SNARE},{N_E3, N_E5,  BGM_PM|BGM_HAT},
};

/* 8. Schwert-Spott: Piratiger A-Moll Shanty-Jig (32 Steps) */
static const BgmStep k_bgm_duel[] = {
    {N_A3, N_E5,  BGM_PM|BGM_KICK}, {0,    N_A4,  BGM_PM|BGM_HAT},
    {N_A3, N_C5,  BGM_PM|BGM_SNARE},{0,    N_E5,  BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_PM|BGM_KICK}, {0,    N_B4,  BGM_PM|BGM_HAT},
    {N_G3, N_G4,  BGM_PM|BGM_SNARE},{0,    N_D5,  BGM_PM|BGM_HAT},
    {N_F3, N_C5,  BGM_PM|BGM_KICK}, {0,    N_A4,  BGM_PM|BGM_HAT},
    {N_F3, N_F5,  BGM_PM|BGM_SNARE},{0,    N_E5,  BGM_PM|BGM_HAT},
    {N_E3, N_D5,  BGM_PM|BGM_KICK}, {0,    N_C5,  BGM_PM|BGM_HAT},
    {N_E3, N_B4,  BGM_HOLD|BGM_SNARE},{0,  N_GS4, BGM_PM|BGM_HAT},
    {N_A3, N_A5,  BGM_PM|BGM_KICK}, {0,    N_G5,  BGM_PM|BGM_HAT},
    {N_C3, N_E5,  BGM_PM|BGM_SNARE},{0,    N_C5,  BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_PM|BGM_KICK}, {0,    N_E5,  BGM_PM|BGM_HAT},
    {N_D3, N_F5,  BGM_PM|BGM_SNARE},{0,    N_D5,  BGM_PM|BGM_HAT},
    {N_F3, N_E5,  BGM_PM|BGM_KICK}, {0,    N_C5,  BGM_PM|BGM_HAT},
    {N_G3, N_B4,  BGM_PM|BGM_SNARE},{0,    N_D5,  BGM_PM|BGM_HAT},
    {N_E3, N_GS5, BGM_PM|BGM_KICK}, {0,    N_E5,  BGM_PM|BGM_HAT},
    {N_A3, N_A5,  BGM_HOLD|BGM_SNARE},{0,  0,     BGM_PM|BGM_HAT},
};

/* 9. Mini-Goblins: Verspieltes Puzzle-Chiptune (32 Steps) */
static const BgmStep k_bgm_goblins[] = {
    {N_C3, N_C5,  BGM_PM|BGM_KICK}, {0,    N_E5,  BGM_PM|BGM_HAT},
    {N_G3, N_G5,  BGM_PM|BGM_SNARE},{0,    N_E5,  BGM_PM|BGM_HAT},
    {N_A3, N_A5,  BGM_PM|BGM_KICK}, {0,    N_G5,  BGM_PM|BGM_HAT},
    {N_E3, N_E5,  BGM_PM|BGM_SNARE},{0,    N_C5,  BGM_PM|BGM_HAT},
    {N_F3, N_F5,  BGM_PM|BGM_KICK}, {0,    N_A5,  BGM_PM|BGM_HAT},
    {N_C3, N_G5,  BGM_PM|BGM_SNARE},{0,    N_F5,  BGM_PM|BGM_HAT},
    {N_G3, N_D5,  BGM_PM|BGM_KICK}, {0,    N_F5,  BGM_PM|BGM_HAT},
    {N_G3, N_G5,  BGM_PM|BGM_SNARE},{0,    N_B4,  BGM_PM|BGM_HAT},
    {N_C3, N_E5,  BGM_PM|BGM_KICK}, {0,    N_C5,  BGM_PM|BGM_HAT},
    {N_A3, N_A4,  BGM_PM|BGM_SNARE},{0,    N_E5,  BGM_PM|BGM_HAT},
    {N_F3, N_D5,  BGM_PM|BGM_KICK}, {0,    N_F5,  BGM_PM|BGM_HAT},
    {N_G3, N_E5,  BGM_PM|BGM_SNARE},{0,    N_D5,  BGM_PM|BGM_HAT},
    {N_C3, N_G5,  BGM_PM|BGM_KICK}, {0,    N_A5,  BGM_PM|BGM_HAT},
    {N_F3, N_C6,  BGM_PM|BGM_SNARE},{0,    N_A5,  BGM_PM|BGM_HAT},
    {N_G3, N_G5,  BGM_PM|BGM_KICK}, {0,    N_B4,  BGM_PM|BGM_HAT},
    {N_C3, N_C5,  BGM_HOLD|BGM_SNARE},{0,  0,     BGM_PM|BGM_HAT},
};

/* 10. Neigungs-Pong: Treibendes G-Moll Synth-Pong (32 Steps) */
static const BgmStep k_bgm_tiltpong[] = {
    {N_G3, N_G5,  BGM_PM|BGM_KICK}, {N_G3, N_AS5, BGM_PM|BGM_HAT},
    {N_G3, N_G5,  BGM_PM|BGM_SNARE},{N_G3, N_D5,  BGM_PM|BGM_HAT},
    {N_DS3,N_DS5, BGM_PM|BGM_KICK}, {N_DS3,N_G5,  BGM_PM|BGM_HAT},
    {N_DS3,N_AS5, BGM_PM|BGM_SNARE},{N_DS3,N_G5,  BGM_PM|BGM_HAT},
    {N_F3, N_F5,  BGM_PM|BGM_KICK}, {N_F3, N_A5,  BGM_PM|BGM_HAT},
    {N_F3, N_C6,  BGM_PM|BGM_SNARE},{N_F3, N_A5,  BGM_PM|BGM_HAT},
    {N_D3, N_D5,  BGM_PM|BGM_KICK}, {N_D3, N_FS5, BGM_PM|BGM_HAT},
    {N_D3, N_A5,  BGM_PM|BGM_SNARE},{N_D3, N_D5,  BGM_PM|BGM_HAT},
    {N_G3, N_AS5, BGM_PM|BGM_KICK}, {N_G3, N_A5,  BGM_PM|BGM_HAT},
    {N_G3, N_G5,  BGM_PM|BGM_SNARE},{N_G3, N_F5,  BGM_PM|BGM_HAT},
    {N_C3, N_DS5, BGM_PM|BGM_KICK}, {N_C3, N_G5,  BGM_PM|BGM_HAT},
    {N_C3, N_C6,  BGM_PM|BGM_SNARE},{N_C3, N_AS5, BGM_PM|BGM_HAT},
    {N_D3, N_A5,  BGM_PM|BGM_KICK}, {N_D3, N_G5,  BGM_PM|BGM_HAT},
    {N_D3, N_FS5, BGM_PM|BGM_SNARE},{N_D3, N_D5,  BGM_PM|BGM_HAT},
    {N_G3, N_G5,  BGM_HOLD|BGM_KICK},{N_G3, N_D5, BGM_PM|BGM_HAT},
    {N_D3, N_FS5, BGM_PM|BGM_SNARE},{N_G3, N_G5,  BGM_PM|BGM_HAT},
};

typedef struct {
    const BgmStep *steps;
    int len;
    int step_ms;
} BgmTrackDef;

static const BgmTrackDef k_bgm_tracks[APP_BGM_COUNT] = {
    {k_bgm_seq,      (int)(sizeof(k_bgm_seq) / sizeof(k_bgm_seq[0])),           188},
    {k_bgm_dungeon,  (int)(sizeof(k_bgm_dungeon) / sizeof(k_bgm_dungeon[0])),   195},
    {k_bgm_dice,     (int)(sizeof(k_bgm_dice) / sizeof(k_bgm_dice[0])),         220},
    {k_bgm_magic8,   (int)(sizeof(k_bgm_magic8) / sizeof(k_bgm_magic8[0])),     250},
    {k_bgm_maze,     (int)(sizeof(k_bgm_maze) / sizeof(k_bgm_maze[0])),         215},
    {k_bgm_lockpick, (int)(sizeof(k_bgm_lockpick) / sizeof(k_bgm_lockpick[0])), 185},
    {k_bgm_kaiser,   (int)(sizeof(k_bgm_kaiser) / sizeof(k_bgm_kaiser[0])),     210},
    {k_bgm_puck,     (int)(sizeof(k_bgm_puck) / sizeof(k_bgm_puck[0])),         160},
    {k_bgm_duel,     (int)(sizeof(k_bgm_duel) / sizeof(k_bgm_duel[0])),         165},
    {k_bgm_goblins,  (int)(sizeof(k_bgm_goblins) / sizeof(k_bgm_goblins[0])),   175},
    {k_bgm_tiltpong, (int)(sizeof(k_bgm_tiltpong) / sizeof(k_bgm_tiltpong[0])), 160},
};

static float s_bgm_g1_ph = 0.0f;
static float s_bgm_g2_ph = 0.0f;
static float s_bgm_lead_ph = 0.0f;

static void audio_wake(void) {
    if (s_q) {
        AppSfx nop = APP_SFX_NONE;
        (void)xQueueSend(s_q, &nop, 0);
    }
}

static int vol_to_hw(int pct) {
    if (pct <= 0) {
        return 0;
    }
    if (pct > 100) {
        pct = 100;
    }
    return 36 + (pct * 62) / 100;
}

static void apply_vol_and_unmute(void) {
    if (!s_spk) {
        return;
    }
    if (s_vol_dirty) {
        s_vol_dirty = 0;
        (void)esp_codec_dev_set_out_vol(s_spk, vol_to_hw(s_vol));
    }
    if (s_muted) {
        (void)esp_codec_dev_set_out_mute(s_spk, false);
        s_muted = 0;
    }
}

static void save_audio_nvs(void) {
    nvs_handle_t h = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_u8(h, NVS_KEY, (uint8_t)s_enabled);
        (void)nvs_set_u8(h, NVS_KEY_VOL, (uint8_t)s_vol);
        (void)nvs_set_u8(h, NVS_KEY_BGM, (uint8_t)s_music_enabled);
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

    case APP_SFX_PUCK_HIT:
        synth_tone(740.0f, 310.0f, 22, 0.42f, WAVE_NOISE, 7.5f);
        synth_tone(520.0f, 380.0f, 18, 0.34f, WAVE_TRI, 6.5f);
        break;

    case APP_SFX_PUCK_GOAL:
        synth_tone(523.25f, 523.25f, 70, 0.42f, WAVE_WARM_SQ, 2.2f);
        synth_tone(659.25f, 659.25f, 75, 0.46f, WAVE_WARM_SQ, 2.0f);
        synth_tone(1046.50f, 1046.50f, 180, 0.50f, WAVE_BELL, 3.0f);
        break;

    case APP_SFX_SWORD_CLANG:
        synth_tone(1680.0f, 1120.0f, 60, 0.44f, WAVE_BELL, 4.5f);
        synth_tone(2240.0f, 1500.0f, 70, 0.36f, WAVE_BELL, 4.8f);
        synth_tone(920.0f, 480.0f, 35, 0.24f, WAVE_NOISE, 6.5f);
        break;

    case APP_SFX_GOBLIN_BUILD:
        synth_tone(420.0f, 260.0f, 24, 0.36f, WAVE_TRI, 6.5f);
        synth_tone(320.0f, 190.0f, 20, 0.28f, WAVE_NOISE, 7.0f);
        break;

    case APP_SFX_GOBLIN_SAVE:
        synth_tone(783.99f, 783.99f, 55, 0.38f, WAVE_BELL, 3.4f);
        synth_tone(1174.66f, 1174.66f, 120, 0.44f, WAVE_BELL, 3.2f);
        break;

    default:
        break;
    }
    write_silence_ms(16);
}

static void render_bgm_step(const BgmTrackDef *tr, int step_idx) {
    if (!s_spk || !tr || step_idx < 0 || step_idx >= tr->len) {
        return;
    }
    const BgmStep *st = &tr->steps[step_idx];
    const int total = (AUDIO_SR * tr->step_ms) / 1000;
    const int attack = (AUDIO_SR * 3) / 1000;
    const int pm = (st->flags & BGM_PM) ? 1 : 0;
    const int hold = (st->flags & BGM_HOLD) ? 1 : 0;
    const uint8_t drum = (uint8_t)(st->flags & BGM_DRUM_MASK);

    const float f_root = (float)st->bass_hz;
    const float f_fifth = f_root * 1.4983f; /* Quinte fuer Power-Chord */
    const float f_lead = (float)st->lead_hz;
    const int gate_end = pm ? ((total * 62) / 100) : (hold ? total : ((total * 92) / 100));

    const int kick_len = (AUDIO_SR * 35) / 1000;
    const int snare_len = (AUDIO_SR * 30) / 1000;
    const int hat_len = (AUDIO_SR * 12) / 1000;
    float drum_ph = 0.0f;

    int16_t buf[AUDIO_CHUNK];
    int done = 0;

    while (done < total) {
        if (s_vol_dirty) {
            s_vol_dirty = 0;
            (void)esp_codec_dev_set_out_vol(s_spk, vol_to_hw(s_vol));
        }

        int abort_now = (!s_bgm_wanted || !s_music_enabled || !s_enabled || s_vol <= 0 ||
                         (s_q && uxQueueMessagesWaiting(s_q) > 0)) ? 1 : 0;
        int n = total - done;
        if (n > AUDIO_CHUNK) {
            n = AUDIO_CHUNK;
        }

        for (int i = 0; i < n; i++) {
            int idx = done + i;
            float t = (float)idx / (float)total;

            /* Voice 1: Verzerrter Power-Chord (Saw/Square-Mix + Quinte + Soft-Clip) */
            float g = 0.0f;
            if (f_root > 0.0f && idx < gate_end) {
                s_bgm_g1_ph += AUDIO_TWO_PI * f_root / (float)AUDIO_SR;
                if (s_bgm_g1_ph >= AUDIO_TWO_PI) {
                    s_bgm_g1_ph -= AUDIO_TWO_PI;
                }
                s_bgm_g2_ph += AUDIO_TWO_PI * f_fifth / (float)AUDIO_SR;
                if (s_bgm_g2_ph >= AUDIO_TWO_PI) {
                    s_bgm_g2_ph -= AUDIO_TWO_PI;
                }
                float saw1 = (s_bgm_g1_ph / 3.14159265f) - 1.0f;
                float sq1 = (s_bgm_g1_ph < 3.14159265f) ? 1.0f : -1.0f;
                float sq2 = (s_bgm_g2_ph < 3.14159265f) ? 1.0f : -1.0f;
                float raw = (0.48f * saw1 + 0.52f * sq1) * 0.72f + sq2 * 0.36f;
                /* Warmes Overdrive / Soft-Clip */
                float drv = raw * 1.9f;
                float dist = drv / (1.0f + 0.7f * fabsf(drv));

                float g_env = pm ? expf(-4.6f * t) : (hold ? expf(-1.1f * t) : expf(-2.0f * t));
                if (idx < attack) {
                    g_env *= (float)idx / (float)attack;
                }
                int g_rel = gate_end - idx;
                if (g_rel < attack) {
                    g_env *= (float)g_rel / (float)attack;
                }
                g = dist * g_env * 0.62f;
            }

            /* Voice 2: Dungeon-Synth Lead (25% Puls / Warm-Square) */
            float lead = 0.0f;
            if (f_lead > 0.0f) {
                s_bgm_lead_ph += AUDIO_TWO_PI * f_lead / (float)AUDIO_SR;
                if (s_bgm_lead_ph >= AUDIO_TWO_PI) {
                    s_bgm_lead_ph -= AUDIO_TWO_PI;
                }
                float pulse = (s_bgm_lead_ph < (AUDIO_TWO_PI * 0.25f)) ? 1.0f : -0.65f;
                float l_sig = 0.60f * pulse + 0.40f * sinf(s_bgm_lead_ph);
                float l_env = hold ? expf(-0.9f * t) : expf(-1.7f * t);
                if (idx < attack) {
                    l_env *= (float)idx / (float)attack;
                }
                int l_rel = total - idx;
                if (l_rel < attack * 2) {
                    l_env *= (float)l_rel / (float)(attack * 2);
                }
                lead = l_sig * l_env * 0.46f;
            }

            /* Voice 3: Schlagzeug (Kick / Snare / Hi-Hat) */
            float dr = 0.0f;
            if (drum == BGM_KICK && idx < kick_len) {
                float dt = (float)idx / (float)kick_len;
                float kf = 180.0f - 115.0f * dt;
                drum_ph += AUDIO_TWO_PI * kf / (float)AUDIO_SR;
                if (drum_ph >= AUDIO_TWO_PI) {
                    drum_ph -= AUDIO_TWO_PI;
                }
                dr = sinf(drum_ph) * expf(-4.5f * dt) * 0.58f;
            } else if (drum == BGM_SNARE && idx < snare_len) {
                float dt = (float)idx / (float)snare_len;
                drum_ph += AUDIO_TWO_PI * 210.0f / (float)AUDIO_SR;
                if (drum_ph >= AUDIO_TWO_PI) {
                    drum_ph -= AUDIO_TWO_PI;
                }
                dr = (0.72f * next_noise() + 0.28f * sinf(drum_ph)) * expf(-5.2f * dt) * 0.36f;
            } else if (drum == BGM_HAT && idx < hat_len) {
                float dt = (float)idx / (float)hat_len;
                dr = next_noise() * expf(-7.0f * dt) * 0.16f;
            }

            /* Sanftes Ducking-Ramp (Dim/Sleep/Wake ohne Knacken) */
            s_bgm_duck += (s_bgm_target_duck - s_bgm_duck) * 0.0018f;

            float mix = (g + lead + dr) * s_bgm_duck * 0.34f * 26000.0f;

            /* Unterbrechungsfreies Overlay-Click-Mixing beim Swipen/Tippen */
            if (s_click_trigger) {
                s_click_trigger = 0;
                s_click_total_samples = (AUDIO_SR * 20) / 1000;
                s_click_samples_left = s_click_total_samples;
                s_click_ph = 0.0f;
            }
            if (s_click_samples_left > 0) {
                int cidx = s_click_total_samples - s_click_samples_left;
                float ct = (float)cidx / (float)s_click_total_samples;
                float cf = 920.0f - 300.0f * ct;
                s_click_ph += AUDIO_TWO_PI * cf / (float)AUDIO_SR;
                if (s_click_ph >= AUDIO_TWO_PI) {
                    s_click_ph -= AUDIO_TWO_PI;
                }
                float cenv = expf(-5.5f * ct);
                if (cidx < attack) {
                    cenv *= (float)cidx / (float)attack;
                }
                mix += sinf(s_click_ph) * cenv * 0.28f * 26000.0f;
                s_click_samples_left--;
            }

            if (abort_now) {
                /* Linearer Fade-out ueber aktuellen Chunk, um Knacken zu vermeiden */
                mix *= (float)(n - 1 - i) / (float)n;
            }
            if (mix > 30000.0f) {
                mix = 30000.0f;
            } else if (mix < -30000.0f) {
                mix = -30000.0f;
            }
            buf[i] = (int16_t)mix;
        }

        (void)esp_codec_dev_write(s_spk, buf, n * (int)sizeof(int16_t));
        done += n;

        if (abort_now) {
            if (!s_bgm_wanted || !s_music_enabled || !s_enabled || s_vol <= 0) {
                write_silence_ms(12);
            }
            return;
        }
    }
}

static void audio_task(void *arg) {
    (void)arg;
    for (;;) {
        if (s_bgm_wanted && s_music_enabled && s_enabled && s_vol > 0 && s_spk) {
            AppSfx sfx = APP_SFX_NONE;
            if (xQueueReceive(s_q, &sfx, 0) == pdTRUE) {
                if (sfx == APP_SFX_NONE) {
                    continue;
                }
                apply_vol_and_unmute();
                render_sfx(sfx);
                continue;
            }
            int ti = s_bgm_track;
            if (ti < 0 || ti >= APP_BGM_COUNT) {
                ti = APP_BGM_MENU;
            }
            const BgmTrackDef *tr = &k_bgm_tracks[ti];
            if (s_bgm_reset) {
                s_bgm_reset = 0;
                s_bgm_step = 0;
            }
            if (s_bgm_step >= tr->len) {
                s_bgm_step = 0;
            }
            apply_vol_and_unmute();
            render_bgm_step(tr, s_bgm_step);
            s_bgm_step = (s_bgm_step + 1) % tr->len;
            continue;
        }

        AppSfx sfx = APP_SFX_NONE;
        TickType_t wait = s_muted ? portMAX_DELAY : pdMS_TO_TICKS(60);
        if (xQueueReceive(s_q, &sfx, wait) == pdTRUE) {
            if (!s_enabled || s_vol <= 0 || !s_spk || sfx == APP_SFX_NONE) {
                continue;
            }
            apply_vol_and_unmute();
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
        uint8_t bgm = 1;
        if (nvs_get_u8(h, NVS_KEY_BGM, &bgm) == ESP_OK) {
            s_music_enabled = bgm ? 1 : 0;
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
        xTaskCreatePinnedToCore(audio_task, "app_sfx", 4096, NULL, 6, NULL, 1);
    }
    ESP_LOGI(TAG, "Audio bereit (ES8311 @ %d Hz, Vol %d%%, Ton=%s, Musik=%s)",
             AUDIO_SR, s_vol, s_enabled ? "AN" : "AUS", s_music_enabled ? "AN" : "AUS");
}

void app_audio_play(AppSfx sfx) {
    if (!s_enabled || s_vol <= 0 || !s_q || !s_spk || sfx == APP_SFX_NONE) {
        return;
    }
    if (sfx == APP_SFX_CLICK && s_bgm_wanted && s_music_enabled) {
        s_click_trigger = 1;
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
    if (s_enabled && s_vol > 0) {
        audio_wake();
    }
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
    if (s_enabled && s_vol > 0) {
        audio_wake();
    }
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

int app_audio_is_music_enabled(void) {
    return s_music_enabled ? 1 : 0;
}

void app_audio_set_music_enabled(int on) {
    s_music_enabled = on ? 1 : 0;
    save_audio_nvs();
    if (s_music_enabled && s_bgm_wanted) {
        s_bgm_duck = 0.0f;
        audio_wake();
    }
    ESP_LOGI(TAG, "Musik %s", s_music_enabled ? "AN" : "AUS");
}

int app_audio_toggle_music(void) {
    app_audio_set_music_enabled(!s_music_enabled);
    app_audio_play(APP_SFX_CLICK);
    return app_audio_is_music_enabled();
}

void app_audio_set_music(int on) {
    int want = on ? 1 : 0;
    if (want && !s_bgm_wanted) {
        s_bgm_duck = 0.0f;
        s_bgm_reset = 1;
        s_bgm_wanted = 1;
        audio_wake();
    } else if (!want) {
        s_bgm_wanted = 0;
    }
}

void app_audio_set_music_track(AppBgmTrack track) {
    int ti = (int)track;
    if (ti < 0 || ti >= APP_BGM_COUNT) {
        ti = APP_BGM_MENU;
    }
    if (s_bgm_track != ti) {
        s_bgm_track = ti;
        s_bgm_reset = 1;
        s_bgm_duck = 0.0f;
        if (s_bgm_wanted && s_music_enabled) {
            audio_wake();
        }
    }
}

int app_audio_is_music_active(void) {
    return (s_bgm_wanted && s_music_enabled && s_enabled && s_vol > 0) ? 1 : 0;
}

void app_audio_set_music_duck(int pct) {
    if (pct < 0) {
        pct = 0;
    } else if (pct > 100) {
        pct = 100;
    }
    s_bgm_target_duck = (float)pct / 100.0f;
}
