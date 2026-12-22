# Pocket D20

**Deutsch** | [English](README.en.md)

Eine spielbare **Fantasy- & Tabletop-Suite** für das **Waveshare ESP32-S3-Touch-AMOLED-1.75** (rundes 466×466 AMOLED-Touchdisplay) auf Basis von ESP-IDF v5.5 und LVGL 9.

## Web-Flasher (Direkt im Browser flashen)

Du kannst die fertige Firmware ohne ESP-IDF direkt per USB-C im Browser installieren (**Chrome, Edge, Brave oder Opera** via ESP Web Tools):

**[https://stonerrock.github.io/Pocket-D20/](https://stonerrock.github.io/Pocket-D20/)**

Die statischen Seiten-Dateien sowie die gemergte ESP32-S3-Firmware (`pocket-d20-merged.bin`) liegen im Ordner [`docs/`](docs/) (`docs/index.html`, `docs/manifest.json`, `docs/firmware/pocket-d20-merged.bin`).

Die Firmware startet in einen erweiterbaren **App-Launcher (`POCKET D20`)** mit globaler **DE / EN Sprachumschaltung**, **synthetischen Audio-Soundeffekten inkl. Lautstärkeregelung** (über den eingebauten ES8311-Lautsprecher), **AXP2101-Akku-Anzeige**, **1-Min./3-Min.-Standby** und fünf vollwertigen Apps:

1. **Dungeon D20** – Rundenbasierter D&D-W20-Dungeon-Crawler (ersetzt die ursprüngliche Idle-Simulation auf dem Gerät)
2. **Würfel-Beutel / Dice Bag** – Polyedrischer Tabletop-Würfler (W4 bis W100) mit Animation, Highlights und Verlauf
3. **Magic 8-Ball** – Schüttel-Orakel über den eingebauten QMI8658-Sensor mit 156 zweisprachigen Antworten
4. **Katakomben-Labyrinth / Catacomb Maze** – RPG-Neigungs-Labyrinth (6 Level) über den QMI8658-Sensor mit Münzen, Fallen, Tränken & Bestzeit
5. **Schlossknacker / Lockpick Ring** – Konzentrisches Schatztruhen-Timing-Minigame mit 3–5 Pins, Dietrichen & NVS-Highscore

---

## Apps & Features im Überblick

### Hauptmenü (Launcher)
- **Modulares App-Host-System** ([app_host.h](device/main/app_host.h), [ui.c](device/main/ui.c)) – neue Apps lassen sich über einen Eintrag in `k_apps[]` ergänzen (automatisches **3+2-Paging** mit `<` / `>`, neutrale App-Kacheln ohne dauerhafte Hervorhebung).
- **Globale Akku-Anzeige (AXP2101)** ([pmic_axp2101.h](device/main/pmic_axp2101.h), [pmic_axp2101.c](device/main/pmic_axp2101.c)) – kompakte Pill mit Ladebalken, Prozentwert, Ladestatus (`+`) bzw. `USB` ohne Akku, sichtbar im Launcher und oben rechts in jeder App.
- **Automatisches Abdunkeln & Standby** – nach **1 Minute** Inaktivität dimmt das AMOLED auf 20 %, nach **3 Minuten** schaltet es sich ab (Aufwecken per Touch oder Seitentaste ohne Fehlklicks).
- **Globale Sprachumschaltung (`DE / EN`)** ([app_lang.h](device/main/app_lang.h), [app_lang.c](device/main/app_lang.c)) – direkt im Launcher umschaltbar, gilt sofort für alle Apps und wird dauerhaft im NVS gespeichert (`pocket_cfg/lang`).
- **Lautstärke & Mute (`-` / `Ton: XX%` / `+`)** ([app_audio.h](device/main/app_audio.h), [app_audio.c](device/main/app_audio.c)) – in 20-%-Stufen (`0–100 %`) direkt im Launcher regelbar, dauerhaft im NVS gespeichert (`pocket_cfg/snd`, `pocket_cfg/vol`).
- **Navigation**: Touch-Steuerung (`LV_EVENT_PRESSED`) sowie Seitentasten (`BOOT` / `PWR`). Rückkehr ins Hauptmenü aus jeder App per **`< Menue` / `< Menu`**-Button oben oder **langes Drücken der `BOOT`-Taste (~800 ms)**.

### 1. Dungeon D20 (`dungeon.h/.c`, `dungeon_app.h/.c`)
- **Charakterwahl**: 4 Rassen (*Mensch/Human, Ork/Orc, Elf, Untoter/Undead*) × 4 Klassen (*Krieger/Warrior, Jäger/Ranger, Magier/Mage, Schurke/Rogue*) mit Rassen-/Klassenboni, Live-Stat-Vorschau (`HP / AC / +ATK`) und Paper-Doll-Vorschau.
- **Dungeon-Struktur**: Wechselnde Biome (*Greenroad, Ironpit, Moonwood, Barrow, Ashfen*), 5 Räume pro Ebene (Kampf, Schatztruhe mit W20-Wurf & Fallenrisiko, Lagerfeuer, Raum 5 = Boss).
- **Rundenbasierter W20-Kampf**: Transparente `W20 + ATK vs. AC`-Würfe, Nat-20-Krit, Nat-1-Patzer, Gegner-Absichten (*Angriff / Schwerer Hieb / Heilung*), 4 Aktionen (*Angriff, Blocken mit +5 AC & Cooldown-Verkürzung, klassenspezifische Spezialfähigkeit, Heiltrank als Bonusaktion*).
- **Sichtbare Ausrüstung & Fortschritt**: Upgrades für Rüstung (Stoff → Leder → Kette → Platte), Waffen (Stab → Streitbeil → Stahlspeer → Runenklinge), Helme (Kappe → Haube → Eisenhelm) und Schilde (Rundschild → Turmschild) werden live auf der Heldenfigur dargestellt.
- **Run-Verwaltung**: Laufende Runs bleiben beim Wechsel ins Hauptmenü im RAM erhalten; über den **`Neu` / `Reset`**-Button (mit Bestätigungsdialog `Neuer Run? Ja / Nein` bzw. `New Run? Yes / No`) kann jederzeit sauber neu gestartet werden.
- **Soundeffekte**: Kampf- & Loot-SFX (Treffer, Krit, Nat 1, Block, Heiltrank/Lagerfeuer, Münzen/Schatz, Level-Up, Game Over).

### 2. Würfel-Beutel / Dice Bag (`dice_app.h/.c`)
- **Würfeltypen**: `W4`, `W6`, `W8`, `W10`, `W12`, `W20`, `W100` (auf Englisch `d4`–`d100`) sowie **1× bis 4× Würfel** gleichzeitig.
- **Feedback**: Kurze sichtbare Würfel-Durchlauf-Animation (~480 ms) mit Würfel-Klappern, große 32-px-Ergebniszahl plus Einzelwurf-Aufschlüsselung bei mehreren Würfeln.
- **D&D-W20-Highlights**: **Nat 20** in **Gold** (mit Funken-Effekt & Fanfare), **Nat 1** in **Rot** (mit Patzer-Sound) sowie kompakter **Verlauf** der letzten 4 Würfe.
- **Seitentasten**: `PWR` würfelt, kurzes `BOOT` wechselt den Würfeltyp.

### 3. Magic 8-Ball (`magic8_app.h/.c`, `magic8_art.h/.c`, `magic8_answers.h`, `imu_qmi8658.h/.c`)
Adaptiert vom Projekt **Magic 8 Ball** (Original: *Razvan Costache*, Referenz-Repo [`Stonerrock/magic-8-ball`](https://github.com/Stonerrock/magic-8-ball)).
- **Bewegungssteuerung (QMI8658 IMU)**: Schütteln, kräftiges Schütteln (Easter Eggs), Face-Down-Flip (umdrehen & wieder aufrichten) sowie Neigungs-Parallaxe und Feder-Physik für die schwimmende „8“ — zusätzlich per Tippen oder `PWR` auslösbar.
- **3 Modi**: **Orakel / Oracle** (mit Common, Rare, Legendary inkl. Gold-Funken, Glitch-Effekt und Secret Easter Eggs), **Klassik / Classic** (die 20 klassischen Magic-8-Ball-Antworten) und **Roast** (mit eigenem Roast-Design).
- **156 zweisprachige Antworten (DE / EN)**: Direkt an die globale NVS-Sprache gekoppelt (inkl. schnellem `DE`/`EN`-Umschalter am unteren Rand).
- **Animationen & Effekte**: 5 Raritäts-Dreiecke, 16-Frame-Taumelwürfel, aufsteigende Blasen, goldene Legendary-Funken sowie mystischer Chime bzw. Legendary-Arpeggio beim Aufdecken der Antwort.
- **Kompakte Assets ohne SD-Karte**: Alle 26 hochauflösenden Original-Grafiken liegen zlib-komprimiert (~355 KB) im internen 16-MB-Flash (`device/main/embed_m8/*.imgz`) und werden beim Öffnen der App bedarfsgerecht in PSRAM entpackt und beim Verlassen wieder freigegeben.

### 4. Katakomben-Labyrinth / Catacomb Maze (`maze_app.h/.c`)
- **Dunkler Katakomben-Look**: Prozedural gerenderte runde 340×340-Steinarena in PSRAM mit Runen-Ringen, 3D-beveled Steinmauern, Goldnieten an den Toren, Schlagschatten und leuchtender Kristallkugel.
- **6 handgefertigte Level**: *Vorhof der Runen*, *Halle der Klingen*, *Schatzkammer*, *Abgrund-Spirale*, *Krypta des Wächters* und *Thronsaal des Lichts* — alle Fallen sind sauber von den Wänden abgesetzt und alle Level inkl. Münzen & Tränken sicher lösbar.
- **Steuerung & RPG-Elemente**: Flüssige 50-Hz-Neigungssteuerung über den **QMI8658**-Sensor inkl. **`Null` / `Zero`-Kalibrierung** für bequeme Handhaltung, 3 Herzen, Goldmünzen, Heiltränke, Stachel-/Abgrund-Fallen, pulsierendes Portal, Timer sowie NVS-Speicherung (`pocket_maze`) von Bestzeit, Highscore-Gold & Gesamt-Gold.
- **Soundeffekte**: Dezentes Stein-Klacken beim Wandabprall, tiefes „Plopp“/Schadensgeräusch bei Fallen, Münz-Klingeln, Trank-Sound, Game Over und magischer Portal-Chime.

### 5. Schlossknacker / Lockpick Ring (`lockpick_app.h/.c`)
- **Schatztruhen-Look**: Dunkler Eisen-/Bronze-Tresor mit bis zu **5 konzentrischen Schloss-Ringen**, goldenem Sweet-Spot-Bogen, rotierendem Marker und zentralem Schlüsselloch-Medaillon.
- **Mehrstufiges Timing-Gameplay**: Tippe irgendwo auf das Display (oder drücke `PWR`), sobald der Marker den goldenen Bereich trifft. Mit jedem Pin und jeder Truhe wechseln Richtung & Position, das Tempo steigt und der Sweet-Spot wird schmaler (3 Pins bei Truhe 1–2, 4 Pins bei 3–4, 5 Pins ab Truhe 5).
- **Dietriche & Highscore**: 3 Dietriche pro Truhe; Fehlschläge brechen einen Dietrich (0 = Schloss verriegelt). Geknackte Truhen belohnen mit Gold inkl. Dietrich-Bonus; Bestwert, Truhen-Rekord und Gesamtanzahl werden im NVS gespeichert (`pocket_lock`).
- **Soundeffekte**: Metallischer Einrast-Klick, dumpfes Bruch-Geräusch und goldener Truhen-Chime.

### Synthetisches Audio-System (`app_audio.h/.c`)
- Nutzt den eingebauten **ES8311 DAC** und **NS4150B-Verstärker** über `bsp_audio_codec_speaker_init()` (I2S1, 22050 Hz, 16-bit Mono).
- Alle **19 Soundeffekte** (UI-Klick, Würfel-Klappern, Nat-20-Fanfare, Nat-1-Patzer, Magic-8-Ball-Chime & Legendary-Arpeggio, Treffer, Krit, Block, Heiltrank, Münzen, Level-Up, Game Over, Wand-Klacken, Fallen-Plopp, Portal-Chime, Pin-Klick, Dietrich-Bruch, Truhen-Chime) werden direkt per PCM-Synthese in einem eigenen FreeRTOS-Task (`app_sfx`) erzeugt — ohne MP3/WAV-Dateien und ohne UI-Ruckler. Im Leerlauf wird der Ausgang automatisch gemutet; Lautstärke (`0–100 %`) und Mute werden im NVS gespeichert.

---

## Hardware (Waveshare ESP32-S3-Touch-AMOLED-1.75)

| Komponente | Chip / Bus | Verwendung in Pocket D20 |
| --- | --- | --- |
| MCU | ESP32-S3R8, 240 MHz, 16 MB Flash, 8 MB Octal PSRAM | Firmware, LVGL 9, PSRAM-Asset-Entpacken |
| Display | CO5300 QSPI AMOLED, 466×466 rund | Launcher, Sprites, Animationen |
| Touch | CST9217 (I2C, `0x5A`) | Alle Touch-Buttons (`LV_EVENT_PRESSED`) |
| Motion | QMI8658 6-Achsen-IMU (I2C, `0x6B`) | Magic 8-Ball (Schütteln/Flip) & Catacomb Maze (Neigung) |
| Audio | ES8311 Codec (I2S1 + I2C) + NS4150B Amp (`GPIO46`) | 19 synthetische SFX mit NVS-Lautstärkeregelung |
| Tasten | `BOOT` (`GPIO0`), `PWR` (TCA9554 P4) | Schnellsteuerung & langes `BOOT` = Hauptmenü |
| Power | AXP2101 PMIC (I2C, `0x34`) | Live-Akkustand, Ladeerkennung & USB-Status |
| RTC / SD | PCF85063, microSD (1-bit SDMMC) | Hardware auf dem Board vorhanden |

Partitionstabelle ([device/partitions.csv](device/partitions.csv)): `factory` = **6 MB**, `storage` (SPIFFS) = **9 MB**, `nvs` = 24 KB.

---

## Build & Flash (ESP-IDF v5.5.x)

Details zur Firmware-Struktur stehen in [`device/README.md`](device/README.md).

### Windows (PowerShell mit lokalem ESP-IDF v5.5.2)
```powershell
# Falls eine neuere System-Python-Version im PATH liegt, IDF-Python voranstellen:
$env:PATH = "C:\Users\stone\.espressif\tools\idf-python\3.11.2;" + $env:PATH
. C:\Users\stone\esp\v5.5.2\esp-idf\export.ps1
cd device
idf.py build
idf.py -p COM5 flash
```

### Linux / macOS
```bash
cd device
. $IDF_PATH/export.sh
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

## Herkunft & übernommene Projekte

- **ProgressQuest-Esp32 / Tami** (*noperai42-eng*, MIT): Liefert die ursprüngliche Hardware-/BSP-Basis, die Fantasy-Sprites (`device/main/embed/*.img`), das Werks-Backup (`backups/20260920-144530/full-flash.bin`) sowie den historischen Idle-RPG-Desktop-Simulator in `app/` und `host/` (inkl. `Makefile`-Targets `make test`, `make sim`, `make gfx`). Auf dem ESP32-S3-Board läuft seit dem Umbau das hier beschriebene **Pocket D20**.
- **Magic 8 Ball** (Original: **Razvan Costache**, Fork [`Stonerrock/magic-8-ball`](https://github.com/Stonerrock/magic-8-ball)): Vorlage für die Magic-8-Ball-App, QMI8658-Ausrichtung & Schüttellogik sowie Antworttexte (**MIT License**) und die 26 Original-Grafiken in `device/main/embed_m8/*.imgz` (**CC BY-NC-SA 4.0**, nicht-kommerziell).

---

## Lizenzen & Credits

- **Projekt-Code**: [MIT License](LICENSE) — Copyright (c) 2026 noperai42-eng (Upstream-Basis *ProgressQuest-Esp32 / Tami*) und Erweiterungen in diesem Repository.
- **Drittanbieter, Vorlagen & Assets**: Alle vollständigen Lizenz- und Urheberrechtshinweise — insbesondere für **Magic 8 Ball** (Code: MIT; übernommene Grafik-Assets in `device/main/embed_m8/*.imgz`: **CC BY-NC-SA 4.0**, Copyright (c) 2026 Razvan Costache), **Waveshare BSP**, **LVGL**, **ESP-IDF / Espressif-Komponenten** sowie die historischen **Progress Quest / pq-cli**-Referenzen — finden sich in [`NOTICE`](NOTICE).
