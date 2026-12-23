# Pocket D20

**Deutsch** | [English](README.en.md)

Eine spielbare **Fantasy- & Tabletop-Suite** für das **Waveshare ESP32-S3-Touch-AMOLED-1.75** (rundes 466×466 AMOLED-Touchdisplay) auf Basis von ESP-IDF v5.5 und LVGL 9.

## Web-Flasher (Direkt im Browser flashen)

Du kannst die fertige Firmware ohne ESP-IDF direkt per USB-C im Browser installieren (**Chrome, Edge, Brave oder Opera** via ESP Web Tools):

**[https://stonerrock.github.io/Pocket-D20/](https://stonerrock.github.io/Pocket-D20/)**

Die statischen Seiten-Dateien sowie die gemergte ESP32-S3-Firmware (`pocket-d20-merged.bin`, **v1.0.0**) liegen im Ordner [`docs/`](docs/) (`docs/index.html`, `docs/manifest.json`, `docs/firmware/pocket-d20-merged.bin`).

Die Firmware startet in ein erweiterbares **Swipe-Karussell (`POCKET D20`)** mit globaler **DE / EN Sprachumschaltung**, **synthetischer Audio-Engine inkl. 17 eigener Hintergrundmelodien, Musik-Toggle & Lautstärkeregelung** (über den eingebauten ES8311-Lautsprecher), **AXP2101-Akku-Anzeige**, **echtem ESP32-S3 Light Sleep (3 Min., reines Touch-Wakeup)**, **kontextabhängigem Spielstände-Reset** und **16 vollwertigen Apps**:

1. **Dungeon D20** – Rundenbasierter D&D-W20-Dungeon-Crawler
2. **Würfel-Beutel / Dice Bag** – Polyedrischer Tabletop-Würfler (W4 bis W100) mit Animation, Highlights und Verlauf
3. **Magic 8-Ball** – Schüttel-Orakel über den Bewegungssensor mit 156 zweisprachigen Antworten
4. **Katakomben-Labyrinth / Catacomb Maze** – RPG-Neigungs-Labyrinth (6 Level) mit Münzen, Fallen, Tränken & Bestzeit
5. **Schlossknacker / Lockpick Ring** – 25-stufiges Schatztruhen-Timing-Minigame mit 3–5 Pins, voller Touch-Breite, Zeitbonus & Top-5-Rangliste
6. **Pocket Kaiser** – Rundenbasierte Reichsverwaltung mit 1-%-Steuern, Alterung & Sterblichkeit ab 21 & Top-5-Rangliste
7. **Tavernen-Puck / Tavern Puck** – Runen-Airhockey auf dem Holztisch mit Finger-Offset & fairer KI
8. **Schwert-Spott / Sword Quip** – Beleidigungs-Schwertduell gegen 3 Tavernen-Gegner mit 12 DE/EN-Spruchpaaren
9. **Mini-Goblins / Mini Goblins** – 1-Bildschirm-Puzzle mit 3 Leveln (*Brücke, Graben, Stopper, Schirm*)
10. **Schild-Duell / Shield Duel** – Ritter-Schildkampf per Neigung inkl. Zero-Kalibrierung
11. **Runen-Schmiede / Rune Forge** – Amboss-Timing-Spiel (6 Schläge, Tippen oder Hammerschlag per Bewegung) & Top-5-Rangliste
12. **Alchemie-Kessel / Alchemy Cauldron** – Tränke durch Kippen exakt abmessen (Explosionsgefahr!) & Top-5-Rangliste
13. **Karawanen-Händler / Trade Caravan** – 20 Tage Mittelalter-Handel in 5 Städten mit Zufallsereignissen & Top-5-Rangliste
14. **Tavernen-Wirt / Tavern Keeper** – 15 Nächte Gasthaus-Verwaltung (Met, Essen, Preise, Barden, Schlägereien) & Top-5-Rangliste
15. **Bogen-Turnier / Archery Duel** – Runde Zielscheibe mit Fadenkreuz & Wind-Ausgleich (5 Pfeile) & Top-5-Rangliste
16. **Katakomben-Flucht / Rune Dodger** – Action-Arena mit Feuerbällen, Münzen & Überlebens-Highscore

---

## Apps & Features im Überblick

### Hauptmenü (Swipe-Karussell)
- **Modulares App-Host-System** ([app_host.h](device/main/app_host.h), [ui.c](device/main/ui.c)) – neue Apps lassen sich über einen Eintrag in `k_apps[]` ergänzen. Navigation rein per **Swipe** (links/rechts) durch ein einheitliches 3-Karten-Karussell mit Seiten-Punkten und **zweistufigem Starten** (**1. Tippen** = Gold-Auswahl, **2. Tippen** = Start).
- **Globale Akku-Anzeige (AXP2101)** ([pmic_axp2101.h](device/main/pmic_axp2101.h), [pmic_axp2101.c](device/main/pmic_axp2101.c)) – kompakte Pill mit Ladebalken, Prozentwert, Ladestatus (`+`) bzw. `USB` ohne Akku, sichtbar im Launcher und oben rechts in jeder App.
- **Dimmen & echter ESP32-S3 Light Sleep** – nach **1 Minute** Inaktivität dimmt das AMOLED auf 20 % und die Musik wird sanft auf ~28 % abgesenkt; nach **3 Minuten** schaltet die Musik ab und der ESP32-S3 geht in **Light Sleep** (RAM & Spielzustand bleiben komplett erhalten). **Aufwecken rein per Touch** auf das Display (CST9217 Touch-IRQ `GPIO11`), ohne versteckte Tasten drücken zu müssen.
- **Sprache, Musik, Lautstärke & Reset** – direkt unter dem Karussell: **`Sprache: DE/EN`** (`pocket_cfg/lang`), getrennter **`Musik: AN/AUS`**-Schalter (`pocket_cfg/bgm`), **`-` / `Ton: XX%` / `+`** (`pocket_cfg/snd`, `pocket_cfg/vol`) sowie **`Reset`** mit Sicherheitsabfrage (*Ja / Nein*), um alle Spielstände & Highscores sauber zu löschen (Einstellungen bleiben erhalten).
- **Navigation**: Touch-Steuerung (`LV_EVENT_PRESSED`) sowie Seitentasten (`BOOT` / `PWR`). Rückkehr ins Hauptmenü aus jeder App per **`< Menue` / `< Menu`**-Button oben oder **langes Drücken der `BOOT`-Taste (~800 ms)**.
- **Persistente Top-5-Ranglisten** ([highscores.h](device/main/highscores.h), [highscores.c](device/main/highscores.c)) – gemeinsames NVS-Modul mit touchfreundlichem **4-stelligen Buchstaben-Rad** (`A–Z` / `0–9`) für Lockpick-Ring und Pocket Kaiser.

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
- **Mehrstufiges Timing-Gameplay & Zeitbonus**: Tippe irgendwo auf das Display (oder drücke `PWR`), sobald der Marker den goldenen Bereich trifft. Mit jedem Pin und jeder Truhe wechseln Richtung & Position, das Tempo steigt und der Sweet-Spot wird schmaler. Schnelleres Knacken bringt bis zu **+25 Zeitbonus-Punkte** pro Truhe (`Basis + Zeitbonus`).
- **Dietriche & Top-5-Rangliste**: 3 Dietriche pro Truhe; bei 0 ist das Schloss verriegelt. Top-5-Platzierungen öffnen ein **4-stelliges Buchstaben-Rad** (`A–Z`/`0–9`), gespeichert in NVS (`pocket_lock`), jederzeit über **`Top 5`** einsehbar.

### 6. Pocket Kaiser (`kaiser_app.h/.c`)
- **Rundenbasierte Reichsverwaltung**: Jahr, Herrscher-Alter, Titel (*Bürger → Ritter → Baron → Graf → Herzog → König → Kaiser*), Gold, Korn, Volk, Land, Mühlen, Märkte und Soldaten auf 3 Tabs (*Handel / Reich / Rang*).
- **Feinsteuerung & Alterung**: Steuern in **`±1-%`-Schritten** (`5–30 %`), Startalter **20**, jährliches Sterberisiko ab **Alter 21** (Fieber, Jagdunfall, Gift, Pest bzw. Altersschwäche/Herzversagen ab 45+, spätestens mit 65) sowie Zufallsereignisse und NVS-Speicherung (`pocket_kaiser`) inkl. **Top-5-Rangliste mit 4-stelligem Namensrad**.

### 7. Tavernen-Puck / Tavern Puck (`shufflepuck_app.h/.c`)
- **Runen-Airhockey**: Dunkler Holztisch mit Runen-Markierungen, 50-Hz-Physik, fairer KI und erstem Team auf 5 Tore. Der eigene Schild schwebt **28 px oberhalb der Fingerspitze**, damit der Daumen nichts verdeckt. Siege & Serie in NVS (`pocket_puck`).

### 8. Schwert-Spott / Sword Quip (`insult_duel_app.h/.c`)
- **Beleidigungs-Schwertduell**: Tritt gegen 3 Tavernen-Gegner (*Rostbart*, *Kapitän Klingenfluch*, *Baron von Stichwort*) an. Wähle aus 3 Antwort-Buttons den passenden Konter zu den 12 eigenen, zweisprachigen Fantasy-/Piraten-Spruchpaaren (3 Treffer zum Sieg, NVS `pocket_duel`).

### 9. Mini-Goblins / Mini Goblins (`lemmings_app.h/.c`)
- **1-Bildschirm-Puzzle**: 3 kompakte Level (*Die Schlucht*, *Tiefer Schacht*, *Katakomben*) auf einem `14×8`-Blockraster. Rette die Goblins vom Portal zur Schatztruhe mithilfe der Werkzeuge **Brücke, Graben, Stopper & Schirm** (inkl. großzügigem Tipp-Radius & Smart-Brücke/-Graben, NVS `pocket_goblin`).

### 10. Schild-Duell / Shield Duel (`tilt_pong_app.h/.c`)
- **IMU-Ping-Pong**: RPG-Pong mit Steuerung über den **QMI8658-Neigungssensor** (inkl. `Null`/`Zero`-Kalibrierung), fairer KI, erstem Team auf 5 Tore und NVS-Siegesserie (`pocket_tpong`).

### Synthetisches Audio- & Musik-System (`app_audio.h/.c`)
- Nutzt den eingebauten **ES8311 DAC** und **NS4150B-Verstärker** über `bsp_audio_codec_speaker_init()` (I2S1, 22050 Hz, 16-bit Mono) in einem eigenen, auf **Core 1** gepinnten FreeRTOS-Task (`app_sfx`, Priorität 6) mit **Echtzeit-Software-Mixing** (BGM + 2 parallele SFX-Stimmen).
- **30 Soundeffekte** und **17 eigene, lizenzfreie Chiptune-/Synth-Loops** — Heavy-Metal/Dungeon-Synth im Hauptmenü sowie ein individueller Loop pro Spiel (abschaltbar per separatem **Musik-Toggle** im Launcher, ~28 % Pegel beim Dimmen, aus im Light Sleep).

---

## Hardware (Waveshare ESP32-S3-Touch-AMOLED-1.75)

| Komponente | Chip / Bus | Verwendung in Pocket D20 |
| --- | --- | --- |
| MCU | ESP32-S3R8, 240 MHz, 16 MB Flash, 8 MB Octal PSRAM | Firmware, LVGL 9, PSRAM-Asset-Entpacken |
| Display | CO5300 QSPI AMOLED, 466×466 rund | Launcher, Sprites, Animationen |
| Touch | CST9217 (I2C, `0x5A`) | Alle Touch-Buttons (`LV_EVENT_PRESSED`) |
| Motion | QMI8658 6-Achsen-IMU (I2C, `0x6B`) | Magic 8-Ball, Catacomb Maze & Schild-Duell |
| Audio | ES8311 Codec (I2S1 + I2C) + NS4150B Amp (`GPIO46`) | 26 SFX + 11 Chiptune-BGM-Loops (Core 1) |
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
