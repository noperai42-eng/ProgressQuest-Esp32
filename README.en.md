# Pocket D20

[Deutsch](README.md) | **English**

A playable **fantasy & tabletop suite** for the **Waveshare ESP32-S3-Touch-AMOLED-1.75** (round 466×466 AMOLED touch display) built on ESP-IDF v5.5 and LVGL 9.

## Web Flasher (Flash directly in your browser)

You can install the ready-to-run firmware over USB-C directly from your browser without installing ESP-IDF (**Chrome, Edge, Brave, or Opera** via ESP Web Tools):

**[https://stonerrock.github.io/Pocket-D20/](https://stonerrock.github.io/Pocket-D20/)**

The static page files and the merged ESP32-S3 firmware (`pocket-d20-merged.bin`, **v1.0.0**) live in [`docs/`](docs/) (`docs/index.html`, `docs/manifest.json`, `docs/firmware/pocket-d20-merged.bin`).

The firmware boots into an extensible **swipe carousel (`POCKET D20`)** with global **DE / EN language switching**, **synthesized audio with 17 original background music loops, music toggle & volume control** (via the built-in ES8311 speaker), an **AXP2101 battery indicator**, **real ESP32-S3 light sleep (3 min, touch-only wake)**, **contextual save reset**, and **16 full apps**:

1. **Dungeon D20** – Turn-based D&D d20 dungeon crawler
2. **Dice Bag / Würfel-Beutel** – Polyhedral tabletop dice roller (d4 to d100) with animation, highlights, and history
3. **Magic 8-Ball** – Shake oracle powered by the motion sensor with 156 bilingual answers
4. **Catacomb Maze / Katakomben-Labyrinth** – RPG tilt maze (6 levels) with coins, traps, potions, and best time
5. **Lockpick Ring / Schlossknacker** – 25-level treasure-chest timing minigame with 3–5 pins, full-width touch, time bonus, and Top-5 leaderboard
6. **Pocket Kaiser** – Turn-based kingdom strategy with 1% tax steps, aging & mortality from age 21, and Top-5 leaderboard
7. **Tavern Puck / Tavernen-Puck** – Rune air-hockey on a tavern table with thumb-offset paddle and fair AI
8. **Sword Quip / Schwert-Spott** – Insult sword duel against 3 tavern rivals with 12 original DE/EN comeback pairs
9. **Mini Goblins / Mini-Goblins** – Single-screen puzzle with 3 levels (*Bridge, Dig, Stop, Glider*)
10. **Shield Duel / Schild-Duell** – Knight shield duel controlled by tilt with zero calibration
11. **Rune Forge / Runen-Schmiede** – Anvil timing game (6 strikes by tap or hammer shake) with Top-5 leaderboard
12. **Alchemy Cauldron / Alchemie-Kessel** – Tilt to pour exact potion recipes (watch for explosions!) with Top-5 leaderboard
13. **Trade Caravan / Karawanen-Händler** – 20-day medieval trading across 5 cities with road events & Top-5 leaderboard
14. **Tavern Keeper / Tavernen-Wirt** – 15-night inn sim (mead, food, prices, bards, brawls) with Top-5 leaderboard
15. **Archery Duel / Bogen-Turnier** – Round target with tilt crosshair & wind compensation (5 arrows) & Top-5 leaderboard
16. **Rune Dodger / Katakomben-Flucht** – Circular fireball survival arena with coins & Top-5 leaderboard

---

## Apps & Features Overview

### Main Menu (Swipe Carousel)
- **Modular app-host system** ([app_host.h](device/main/app_host.h), [ui.c](device/main/ui.c)) – new apps can be added with a single entry in `k_apps[]`. Pure **swipe navigation** (left/right) across a uniform 3-card carousel with dot indicators and **two-tap launching** (**1st tap** = gold highlight, **2nd tap** = launch).
- **Global battery indicator (AXP2101)** ([pmic_axp2101.h](device/main/pmic_axp2101.h), [pmic_axp2101.c](device/main/pmic_axp2101.c)) – compact pill with charge bar, percentage, charging indicator (`+`), or `USB` when no battery is connected; visible in the launcher and top-right inside every app.
- **Auto-dim & real ESP32-S3 light sleep** – after **1 minute** of inactivity the AMOLED dims to 20% and music ducks smoothly to ~28%; after **3 minutes** music stops and the ESP32-S3 enters **light sleep** (RAM and game state remain intact). **Wakes purely by touching the screen** (CST9217 touch IRQ `GPIO11`), with no hidden buttons required.
- **Language, music, volume & reset** – below the carousel: **`Lang: EN/DE`** (`pocket_cfg/lang`), separate **`Music: ON/OFF`** toggle (`pocket_cfg/bgm`), **`-` / `Vol: XX%` / `+`** (`pocket_cfg/snd`, `pocket_cfg/vol`), and **`Reset`** with a confirmation modal (*Yes / No*) that erases all game saves & high scores while keeping settings intact.
- **Navigation**: Touch input (`LV_EVENT_PRESSED`) plus side buttons (`BOOT` / `PWR`). Return to the main menu from any app via the **`< Menu` / `< Menue`** button at the top or by **holding the `BOOT` button (~800 ms)**.
- **Persistent Top-5 leaderboards** ([highscores.h](device/main/highscores.h), [highscores.c](device/main/highscores.c)) – shared NVS module with a touch-friendly **4-letter name wheel** (`A–Z` / `0–9`) used by Lockpick Ring and Pocket Kaiser.

### 1. Dungeon D20 (`dungeon.h/.c`, `dungeon_app.h/.c`)
- **Character creation**: 4 races (*Human, Orc, Elf, Undead*) × 4 classes (*Warrior, Ranger, Mage, Rogue*) with race/class bonuses, live stat preview (`HP / AC / +ATK`), and paper-doll preview.
- **Dungeon structure**: Rotating biomes (*Greenroad, Ironpit, Moonwood, Barrow, Ashfen*), 5 rooms per floor (combat, treasure chest with d20 roll & trap risk, campfire, room 5 = boss).
- **Turn-based d20 combat**: Transparent `d20 + ATK vs. AC` rolls, Nat 20 crit, Nat 1 fumble, enemy intents (*Attack / Heavy Strike / Heal*), 4 actions (*Attack, Block with +5 AC & cooldown reduction, class special ability, Healing Potion as a bonus action*).
- **Visible gear & progression**: Upgrades for armor (cloth → leather → mail → plate), weapons (stick → hatchet → spear → rune blade), helmets (cap → coif → iron helm), and shields (round shield → tower shield) render live on the hero sprite.
- **Run management**: Active runs stay in RAM when returning to the launcher; start over any time with the **`Reset` / `Neu`** button (with confirmation dialog `New Run? Yes / No`).
- **Sound effects**: Combat & loot SFX (hit, crit, Nat 1, block, potion/campfire, coins/treasure, level up, game over).

### 2. Dice Bag / Würfel-Beutel (`dice_app.h/.c`)
- **Dice types**: `d4`, `d6`, `d8`, `d10`, `d12`, `d20`, `d100` (German `W4`–`W100`) and **1× to 4× dice** at once.
- **Feedback**: Short animated roll (~480 ms) with dice rattle SFX, large 32-px total, and individual roll breakdown for multi-dice throws.
- **D&D d20 highlights**: **Nat 20** in **gold** (with spark FX & fanfare), **Nat 1** in **red** (with fumble sound), and a compact **history** of the last 4 rolls.
- **Side buttons**: `PWR` rolls, short `BOOT` cycles the die type.

### 3. Magic 8-Ball (`magic8_app.h/.c`, `magic8_art.h/.c`, `magic8_answers.h`, `imu_qmi8658.h/.c`)
Adapted from **Magic 8 Ball** (original: *Razvan Costache*, reference repo [`Stonerrock/magic-8-ball`](https://github.com/Stonerrock/magic-8-ball)).
- **Motion controls (QMI8658 IMU)**: Shake, hard shake (easter eggs), face-down flip (flip over & back up), and tilt parallax with spring physics for the floating "8" — also triggerable by tap or `PWR`.
- **3 modes**: **Oracle** (with Common, Rare, Legendary incl. gold sparks, glitch effect, and secret easter eggs), **Classic** (the 20 traditional Magic 8-Ball answers), and **Roast** (with custom Roast artwork).
- **156 bilingual answers (DE / EN)**: Tied directly to the global NVS language (plus a quick `DE`/`EN` toggle at the bottom).
- **Animations & effects**: 5 rarity triangles, 16-frame tumbling die, rising bubbles, golden Legendary sparks, and mystical chime / Legendary arpeggio on reveal.
- **Compact assets without SD card**: All 26 high-res original graphics are stored zlib-compressed (~355 KB) in internal 16 MB flash (`device/main/embed_m8/*.imgz`), decompressed on demand into PSRAM when opening the app, and freed on exit.

### 4. Catacomb Maze / Katakomben-Labyrinth (`maze_app.h/.c`)
- **Dark catacomb look**: Procedurally rendered round 340×340 stone arena in PSRAM with rune rings, 3D-beveled stone walls, gold gatepost rivets, drop shadows, and a glowing crystal hero orb.
- **6 handcrafted levels**: *Rune Courtyard*, *Hall of Blades*, *Vault Labyrinth*, *Abyss Spiral*, *Warden's Crypt*, and *Sanctum of Light* — all traps have generous wall clearance and every level (including all coins & potions) is verified safely solvable.
- **Controls & RPG mechanics**: Smooth 50 Hz tilt control via the **QMI8658** IMU including **`Zero` / `Null` calibration** for any comfortable holding angle, 3 hearts, gold coins, healing potions, spike/abyss traps, pulsing portal, timer, and NVS persistence (`pocket_maze`) for best time, best run gold, and total lifetime gold.
- **Sound effects**: Subtle stone clack on wall bounce, deep "plop"/damage sound on traps, coin chime, potion sound, game over, and magical portal chime.

### 5. Lockpick Ring / Schlossknacker (`lockpick_app.h/.c`)
- **Treasure-chest look**: Dark iron/bronze vault with up to **5 concentric lock rings** (native LVGL 9 arcs, smooth 50 Hz / 20 ms), golden sweet-spot arc, rotating marker, and central keyhole medallion with hit/break/open flash.
- **Multi-stage timing gameplay & time bonus**: Tap anywhere on the lock (or press `PWR`) as the marker crosses the golden sweet spot. Each pin and chest alternates direction & sweet-spot position, speeds up, and narrows the target zone. Faster unlocks award up to **+25 time-bonus points** per chest (`base + time bonus`).
- **Lockpicks & Top-5 leaderboard**: 3 lockpicks per chest; misses break a lockpick (0 = lock jammed / game over). Top-5 runs open a **4-letter name wheel** (`A–Z`/`0–9`), persisted in NVS (`pocket_lock`) and viewable via **`Top 5`**.

### 6. Pocket Kaiser (`kaiser_app.h/.c`)
- **Turn-based kingdom strategy**: Year, ruler age, title (*Citizen → Knight → Baron → Count → Duke → King → Emperor*), gold, grain, population, land, mills, markets, and soldiers across 3 tabs (*Trade / Realm / Rank*).
- **Fine tax & mortality**: Taxes in **`±1%` steps** (`5–30%`), starting age **20**, annual mortality risk starting at **age 21** (fever, hunting accident, poison, plague, or old age/heart failure at 45+, capped at 65), random events, and NVS persistence (`pocket_kaiser`) including a **Top-5 leaderboard with 4-letter name wheel**.

### 7. Tavern Puck / Tavernen-Puck (`shufflepuck_app.h/.c`)
- **Rune air-hockey**: Dark wooden table with rune markings, 50 Hz physics, fair AI, first to 5 goals wins. Your paddle floats **28 px above your fingertip** so your thumb never obscures it. Wins & streak saved in NVS (`pocket_puck`).

### 8. Sword Quip / Schwert-Spott (`insult_duel_app.h/.c`)
- **Insult sword duel**: Face 3 tavern rivals (*Rustbeard*, *Captain Bladebane*, *Baron von Quip*). Pick the matching comeback from 3 buttons across 12 original bilingual fantasy/pirate quip pairs (first to 3 hits wins, NVS `pocket_duel`).

### 9. Mini Goblins / Mini-Goblins (`lemmings_app.h/.c`)
- **Single-screen puzzle**: 3 compact levels (*The Chasm*, *Deep Shaft*, *Catacombs*) on a `14×8` block grid. Guide goblins from the portal to the treasure chest using **Bridge, Dig, Stop & Glider** tools (with generous tap radius & smart bridge/dig placement, NVS `pocket_goblin`).

### 10. Shield Duel / Schild-Duell (`tilt_pong_app.h/.c`)
- **IMU ping-pong**: RPG pong controlled via the **QMI8658 tilt sensor** (with `Zero` calibration), fair AI opponent, first to 5 goals wins, and NVS win streak (`pocket_tpong`).

### Synthesized Audio & Music System (`app_audio.h/.c`)
- Uses the built-in **ES8311 DAC** and **NS4150B amplifier** via `bsp_audio_codec_speaker_init()` (I2S1, 22050 Hz, 16-bit mono) in a dedicated FreeRTOS task (`app_sfx`, priority 6) pinned to **Core 1** with **real-time software mixing** (BGM + 2 parallel SFX voices).
- **30 sound effects** and **17 original, royalty-free chiptune/synth loops** — heavy-metal/dungeon-synth in the launcher plus a distinct loop per game (toggleable independently via **`Music: ON/OFF`**, ~28% ducking when dimmed, muted during light sleep).

---

## Hardware (Waveshare ESP32-S3-Touch-AMOLED-1.75)

| Component | Chip / Bus | Usage in Pocket D20 |
| --- | --- | --- |
| MCU | ESP32-S3R8, 240 MHz, 16 MB Flash, 8 MB Octal PSRAM | Firmware, LVGL 9, PSRAM asset unpacking |
| Display | CO5300 QSPI AMOLED, 466×466 round | Launcher, sprites, procedural arenas, animations |
| Touch | CST9217 (I2C, `0x5A`) | All touch buttons (`LV_EVENT_PRESSED`) |
| Motion | QMI8658 6-axis IMU (I2C, `0x6B`) | Magic 8-Ball, Catacomb Maze & Shield Duel |
| Audio | ES8311 Codec (I2S1 + I2C) + NS4150B Amp (`GPIO46`) | 26 SFX + 11 chiptune BGM loops (Core 1) |
| Buttons | `BOOT` (`GPIO0`), `PWR` (TCA9554 P4) | Quick controls & hold `BOOT` = main menu |
| Power | AXP2101 PMIC (I2C, `0x34`) | Live battery level, charging state & USB detection |
| RTC / SD | PCF85063, microSD (1-bit SDMMC) | Present on board |

Partition table ([device/partitions.csv](device/partitions.csv)): `factory` = **6 MB**, `storage` (SPIFFS) = **9 MB**, `nvs` = 24 KB.

---

## Build & Flash (ESP-IDF v5.5.x)

See [`device/README.md`](device/README.md) for firmware module details.

### Windows (PowerShell with local ESP-IDF v5.5.2)
```powershell
# If a newer system Python is on PATH, prepend IDF Python:
$env:PATH = "C:\Users\stone\.espressif\tools\idf-python\3.11.2;" + $env:PATH
. C:\Users\stone\esp\v5.5.2\esp-idf\export.ps1
cd device
idf.py build
idf.py -p COM4 flash
```

### Linux / macOS
```bash
cd device
. $IDF_PATH/export.sh
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

## Origins & Upstream Projects

- **ProgressQuest-Esp32 / Tami** (*noperai42-eng*, MIT): Provides the original hardware/BSP foundation, fantasy sprites (`device/main/embed/*.img`), factory flash backup (`backups/20260920-144530/full-flash.bin`), and the historical idle-RPG desktop simulator in `app/` and `host/` (`Makefile` targets `make test`, `make sim`, `make gfx`). The ESP32-S3 device itself now runs **Pocket D20** as described above.
- **Magic 8 Ball** (original: **Razvan Costache**, fork [`Stonerrock/magic-8-ball`](https://github.com/Stonerrock/magic-8-ball)): Basis for the Magic 8-Ball app, QMI8658 orientation & shake logic, and answer texts (**MIT License**), as well as the 26 original graphics in `device/main/embed_m8/*.imgz` (**CC BY-NC-SA 4.0**, non-commercial).

---

## Licenses & Credits

- **Project code**: [MIT License](LICENSE) — Copyright (c) 2026 noperai42-eng (upstream *ProgressQuest-Esp32 / Tami* base) and extensions in this repository.
- **Third-party, upstream & assets**: Full license and copyright notices — especially for **Magic 8 Ball** (code: MIT; graphic assets in `device/main/embed_m8/*.imgz`: **CC BY-NC-SA 4.0**, Copyright (c) 2026 Razvan Costache), **Waveshare BSP**, **LVGL**, **ESP-IDF / Espressif components**, and the historical **Progress Quest / pq-cli** references — are listed in [`NOTICE`](NOTICE).
