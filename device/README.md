# Pocket D20 — ESP32-S3 Device Firmware

ESP-IDF v5.5 Firmware für das **Waveshare ESP32-S3-Touch-AMOLED-1.75** (466×466 rundes AMOLED-Display) mit modularem App-Launcher, Akku-Anzeige, 1-/3-Min.-Standby, globaler DE/EN-Sprachumschaltung, synthetischem ES8311-Audio inkl. Lautstärkeregelung und fünf Apps.

## Modulstruktur (`device/main/`)

| Dateien | Aufgabe |
| --- | --- |
| `main.c` | Board-Start (`bsp_display_start()`), NVS, Seitentasten (`BOOT` / `PWR`) & USB-Konsole |
| `ui.c`, `app_host.h` | **Launcher (`POCKET D20`)**, App-Host (`AppDesc`), 3+2-Paging, Akku-Pill, Dim/Off-Standby, `< Menue`-Button & `BOOT`-Longpress |
| `pmic_axp2101.h/.c` | **AXP2101** I2C-PMIC-Treiber (`0x34`) für Akkustand (%), Spannung (mV), Ladestatus & USB-Erkennung |
| `app_lang.h/.c` | Globale Sprachverwaltung (**DE / EN**) mit NVS-Speicherung (`pocket_cfg/lang`) |
| `app_audio.h/.c` | **ES8311** + I2S1 Audio-Treiber, FreeRTOS-Task (`app_sfx`) mit 19 PCM-SFX, Mute & Lautstärke (`pocket_cfg/snd`, `pocket_cfg/vol`) |
| `dungeon.h/.c`, `dungeon_app.h/.c` | **Dungeon D20**: Rundenbasierter W20-Dungeon-Crawler, Ausrüstungs-Sprites, Bosse & Reset-Dialog |
| `dice_app.h/.c` | **Würfel-Beutel / Dice Bag**: W4–W100, 1×–4× Würfel, Animation, Nat-20/Nat-1-Highlights & Verlauf |
| `imu_qmi8658.h/.c` | **QMI8658** I2C-Beschleunigungssensor-Treiber (`0x6B`, ±8 g, 250 Hz, Board-Achs-Mapping) |
| `magic8_app.h/.c`, `magic8_art.h/.c`, `magic8_answers.h` | **Magic 8-Ball**: Schüttel-/Flip-Steuerung, 3 Modi, 156 DE/EN-Antworten, On-Demand-zlib-Entpacken in PSRAM |
| `maze_app.h/.c` | **Katakomben-Labyrinth / Catacomb Maze**: 6 prozedurale RPG-Level, QMI8658-Neigung, `Zero`-Kalibrierung, Fallen, Gold & NVS-Bestzeit |
| `lockpick_app.h/.c` | **Schlossknacker / Lockpick Ring**: 3–5 konzentrische Ringe, Timing-Gameplay, 3 Dietriche, NVS-Highscore |
| `art.h/.c`, `embed/*.img` | Eingebettete Fantasy-Sprites (Rassen, Rüstungen, Waffen, Helme, Schilde, Biome, Monster, FX) |
| `embed_m8/*.imgz` | 26 zlib-komprimierte Magic-8-Ball-Grafiken (~355 KB im Flash, erzeugt mit `scripts/pack-magic8-art.py`) |

## Wichtige LVGL-/Hardware-Konventionen
- Alle Touch-Buttons liegen auf dem Root-Screen und nutzen ausschließlich `LV_EVENT_PRESSED` (kein `LV_EVENT_CLICKED`).
- Auf RGB565A8-Sprites im runden `clip_corner`-Container werden niemals `lv_image_set_rotation` oder `lv_image_set_scale` aufgerufen.
- Partitionstabelle (`device/partitions.csv`): `factory` = 6 MB, `storage` = 9 MB.

## Build & Flash

ESP-IDF v5.5.x, Target `esp32s3`:

```bash
cd device
. $IDF_PATH/export.sh
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Windows PowerShell (mit ESP-IDF v5.5.2):

```powershell
$env:PATH = "C:\Users\stone\.espressif\tools\idf-python\3.11.2;" + $env:PATH
. C:\Users\stone\esp\v5.5.2\esp-idf\export.ps1
cd device
idf.py build
idf.py -p COM5 flash
```

Werks-Backup wiederherstellen (falls benötigt): `./scripts/restore-flash.sh backups/20260920-144530/full-flash.bin`.
