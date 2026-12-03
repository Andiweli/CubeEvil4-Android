# Sprachpakete (Fan-Übersetzungen der europäischen Discs)

Wunsch des Projektinhabers vom 26.11.2026, nach der Machbarkeitsprüfung
`reports/custom-languages-2026-11-26/pack-loading-feasibility.md` (außerhalb des Repos). Beispiel war eine
brasilianisch-portugiesische Fan-Übersetzung, die den spanischen Platz der EU-Discs überschreibt.

## Was ein Sprachpaket ist

Ein Sprachpaket sind **ersetzte Disc-Dateien** einer Fan-Übersetzung für die **europäischen Discs (G4BP08)**:
Texte, Untertitel, Funksprüche, Dokumente und die Menüwörter als Bilder. Meist ersetzt es den Platz einer
vorhandenen Sprache (das Beispiel: Spanisch, Spielsprache 5).

- CubeEvil4 liefert **keine** Sprachpakete und verlinkt auf keine. Der Spieler importiert sein Paket selbst.
- Die Dateien des Pakets sind Spieldaten: **nie** ins Repository, in die APK, in Testdaten oder in einen
  Fehlerbericht. Der Bericht enthält nur Name, Sprache, Anzahl und Größe (`LanguagePacks.reportLine`).

## Import (App und PC, `app/src/main/cpp/language_pack.cpp`)

Quelle: ein Ordner oder eine ZIP-Datei (gespeichert oder deflate, ZIP64; eigener Entpacker ohne Bibliothek in
`language_pack_zip.cpp`). Aufbau beliebig: `Disc 1/…`, `Disc 2/…` (auch „disc2“, „Disco 2“, „CD 1“), ein
einzelner Ordner (gilt dann für jede Disc, die die Datei hat), Dolphins `files/`/`sys/`. Dateien außerhalb
der Spielordner (Lies-mich, Bilder) werden übergangen.

Geprüft wird gegen die **eigenen importierten Discs** des Spielers:

| Regel | Folge |
| --- | --- |
| Discs nicht europäisch | abgelehnt (`kNotEuropean`) |
| Datei gleich wie auf der Disc | übergangen (nur gezählt) |
| Datei nicht auf der Disc | abgelehnt (`kNotOnDisc`, anderes Release) |
| `sys/`, `.dol`, `.rel`, `Rel/` verändert | abgelehnt (`kProgramFile`) |
| andere Datei außerhalb der Erlaubnisliste verändert | abgelehnt (`kNotText`) |
| Raum `St*/r*.das` | Archiv entpackt (yz2); **jeder Teil außer den Texttabellen (MDT)** muss gleich sein – Kollision (SAT), Gegenstände (ITM), Gegnerbereiche (EAT), Kamera, Licht, Modelle … |
| Filmsequenz `Evd/*.evd` | Kopf, Pakete (Ablauf) und Namen gleich; jedes Teilstück außer `.mdt` an gleicher Stelle gleich; eine Texttabelle darf wachsen und ans Ende wandern (Zeiger und Größe im Eintrag) |
| `etc/core.das`, `etc/memcard.das`, `etc/movie.das`, `op/*.das` | gleiche Blöcke und Teile; geändert nur Texttabellen und die **Bildtabellen** der Effektdaten (EFF: TPL-Liste und ihre Kennungen); die übrigen EFF-Tabellen Eintrag für Eintrag gleich (Werkzeuge der Übersetzer legen sie neu an) |
| `ss/**/*.dat` | wie oben, dazu Bildschirm-Layouts (UWF) |
| `ss/**/*.tpl` | gültige TPL mit gleich vielen Bildern |
| `font/*.fnt` | gleicher Kopf, höchstens 4× so groß |

Welche Sprache das Paket ersetzt, ergibt sich aus den geänderten Texten (Plätze der sechssprachigen Tabellen,
Ordner `ss/<Sprache>`). Ohne erkennbare Sprache: abgelehnt.

Ergebnis im Ordner `language/packs/<Nummer>` neben `game/` (erst `<Nummer>.work`, am Ende umbenannt):
`overlay.tsv` (`V 1`, `L <Sprache>`, je Datei `F <Disc> <Pfad> <Größe> <Datei>`), `pack.properties` (Name, Sprache,
Zahlen), `files/…` (eine Kopie für beide Discs), `disc2/…` (nur wenn Disc 2 abweicht). Mehrere Pakete nebeneinander
(Wunsch des Projektinhabers, 28.11.2026: ein Paket pro Sprache); ein neues Paket mit dem Namen eines vorhandenen
ersetzt es. Das eine Paket von 1.1.6 bis 1.1.8 (`language/pack`) wird beim ersten Start Paket 1.

## Sprachteil-Pakete (ab 28.11.2026: Japanisch, Koreanisch)

Statt ganzer Disc-Dateien nur die Sprachteile; die App setzt sie beim Import in die **eigenen** EU-Dateien des
Spielers ein (`SpliceFile`). Ein ZIP mit `pack.properties` (`format=delta 1`, `name=`, `language=`) und:

| Eintrag | Inhalt |
| --- | --- |
| `text/<d>/<Pfad>@<Ort>` | der japanische Platz (erster Block) einer Texttabelle; `<Ort>` `d<Block>p<Teil>` im Archiv (Räume: yz2 entpackt), `evd` die Tabelle einer Filmsequenz |
| `part/<d>/<Pfad>@<Ort>` | ein ganzer Teil, nur Schrift (FNT, z. B. in `etc/movie.das`) |
| `font/<d>/<Pfad>` | eine Schriftdatei `font/*.fnt` |
| `menu/<d>/<Name>` | eine Menüdatei aus `ss/Jpn` (die EU-Discs haben keine; sie kommt an die Stelle von `ss/Esp/<Name>`) |

| `patch/<d>/<Pfad>@<Ort>` | ein genauer Byte-Patch („C4P1“: Größe und CRC-32 vorher und nachher, Kopieren/Einfügen) gegen die Datei des Spielers; `<Ort>` `file` die ganze Datei, `d<Block>` der Inhalt eines Archivblocks (Räume entpackt, danach neu gepackt) |

`<d>`: 1 oder 2, 0 für beide Discs. Eine Zeile der Länge 0 behält die der Disc.

| `base/<d>/<Pfad>` | die Datei entsteht aus einer anderen Datei der Disc des Spielers (Inhalt: ihr Pfad, z. B. `ss/Eng/ss_cmmn.dat` für `ss/Fra/ss_cmmn.dat`: die englischen Menübilder); ihre Tabellen bekommen danach die Texte; geprüft gegen diese andere Datei |

Texte gehen in den Platz der Sprache aus `pack.properties` (`language=`: 0 der japanische, 4 der französische …);
`text`-Einträge für Menüdateien ersetzen deren einsprachige Tabelle (`<Ort>` `p<Teil>`).

**Russisch (Projektinhaber 28.11.2026: „Ja, mit engl. Wörtern“):** `langpack_tool build-pc --name Русский --out
PAKET.zip --eu DISC1 DISC2 --pc ORDNER [--letters tools/langpack_cyrillic.bin]` liest die Tabellen einer
PC-Übersetzung (UHD, little-endian; BurSoft „Resident Evil 4 HD RU“: `PATCH/BIO4/…`, Filmuntertitel
`ADD/Bin32/re4_tweaks/sideload/…`). Russisch steht dort im französischen Platz und in den Codes des GameCube
(Kyrillisch А–Я 0xE0–0xFF, а–я 0x100–0x11F, ё 0xDF, alles in den 192 Zellen von `font/common_p.fnt`), also ohne
Umkodieren. Regeln: Zeile für Zeile; mehr Zeilen auf dem PC hängen am Ende (Menüs) → die ersten; sonst über gleiche
englische Zeilen; was keine russische Zeile hat, wird englisch (nicht französisch: die Akzentzellen tragen
Kyrillisch). Menüdateien `ss/Fra` aus `ss/Eng` (englische Wortbilder). Schrift: ein Patch, der die 65 Zellen aus
`tools/langpack_cyrillic.bin` setzt (gezeichnet von `langpack_cyrillic.py` aus DejaVu Serif Bold, Lizenz in
`langpack_cyrillic.txt`; nichts aus dem Paket der Übersetzer). Spielsprache Französisch, Name „Русский“.

**Arabisch (Projektinhaber 29.11.2026: „Ja soll gebaut werden“; Studie
`reports/custom-languages-2026-11-26/arabic-check.md`, außerhalb des Repos):** `langpack_tool build-pc --arabic --name
العربية --out PAKET.zip --eu DISC1 DISC2 --pc MainData.kdata [--letters tools/langpack_arabic.bin]`. Quelle: die
arabische Übersetzung von Majid Al-Otaibi (MajidKSA) für die PC-Fassung, „HD Project 1.1“ (die Ultimate-HD-Fassung
hat die meisten Filmsequenzen nicht übersetzt). Ihre Dateien sind die der PC-Fassung (`BIO4/…`, meist `.lfs`:
„RDLX“ mit LZX-Blöcken, gelesen von `tools/langpack_lfs.cpp`, eigener Code nach der öffentlichen LZX-Beschreibung),
ganze Raumarchive (`.udas`), Filmsequenzen (`.evd`), Menüs (`SS/fra/*.dat`) und re4_tweaks-Tabellen
(`Bin32/re4_tweaks/sideload/event/…/*.mdt`, gehen vor die eigenen der Filmsequenz; `…/op/unpacked/opNN_PP.MDT`);
`--pc` nimmt den Ordner oder direkt die ZIP-Datei `MainData.kdata`. Ihre Tabellen haben Arabisch im französischen
Platz, in Zellen ihrer eigenen Schrift und **in Sichtreihenfolge** (links nach rechts). Der Baukasten macht daraus:
- die Zeile umgedreht (Lesereihenfolge für den Rechts-nach-links-Stift des Kerns, Patch 0267); Farben bleiben bei
  ihren Buchstaben; eine Zeile mit Auswahl (Code 07) behält die Reihenfolge der Auswahl, jede für sich umgedreht;
- ihre Zellen → Buchstaben (`tools/langpack_arabic_cells.inc`, am Bild ihrer Schrift abgelesen, über Punkte und
  gelesene Zeilen geprüft), jedes Wort neu verbunden (Anfangs-, Mittel-, End-, Einzelform, Lam-Alef) in die Zellen
  0xC0–0x13F von `tools/langpack_arabic.bin` (`langpack_arabic.py`, DejaVu Sans Bold, Lizenz wie
  `langpack_cyrillic.txt`); Punkt, Komma, Fragezeichen arabisch; Knopfbilder der PC-Fassung über die gleichen
  englischen Zeilen auf die des GameCube;
- eine Zeile, die die Übersetzung französisch ließ (gleich der französischen der EU-Disc, oder mehr als 6 % „e“),
  wird englisch; Tabellen ohne arabische: englisch; Tabellen ohne arabische und ohne englische Zeilen (der Vorfilm
  `etc/movie.das`, ein paar kurze Filmsequenzen): leere Zeilen statt der französischen (1.2.2).
Schrift: ein Patch, der `font/common_p.fnt` um 4 Zeilen (128 Zellen) auf 1024×320 verlängert (das Spiel reserviert
den Speicher der Schrift in der Größe von `common_j.fnt`, 230 688 Byte; die neue ist 164 640). `pack.properties`
`direction=rtl`; der Import schreibt `R\t1` ins `overlay.tsv`, der Kern zeichnet damit rechts nach links
(`runtime/text_rtl.cpp`, Patch 0267: jede Seite mit diesen Zellen; Zeilen enden rechts, linksbündige Kästen an der
breitesten Zeile; der Text erscheint von rechts; Zahlen bleiben links nach rechts). Menüwörter englisch wie beim
Russischen. Vokalzeichen gibt es nicht (das Werkzeug lässt sie weg).

**Ganze-Datei-Pakete klein (Wunsch des Projektinhabers, 28.11.2026, PT-BR):** `langpack_tool build-patch --name NAME
--out PAKET.zip --eu-root ORDNER --pack VOLLPAKET` importiert das volle Paket einmal mit dem Import der App und
schreibt für jede behaltene Datei einen Patch gegen die EU-Datei. Ergebnis nach dem Import: dieselben Disc-Dateien,
jede bytegleich, Räume mit gleichem Inhalt (neu gepackt). PT-BR: 602 MB → 2,6 MB. Volle Pakete gehen weiter. Räume werden nach dem Einsetzen
wieder mit yz2 gepackt (`ports/yz2.cpp EncodeYz2`: nur Literale, etwa 3/4 der Rohgröße, vom Decoder des Spiels
bytegleich gelesen). Jede eingesetzte Datei durchläuft danach die Prüfung oben (Räume nur Texttabellen …).

**Japanischer Platz:** Koreanisch und Japanisch stehen im japanischen Platz der Tabellen und brauchen die
japanischen Schriften (`*_j.fnt`, die Schriftzeichen in Zellen). Das Spiel läuft dafür mit den EU-Discs als
Sprache 0 (japanischer Modus): `game_language.cpp` erlaubt 0 nur, wenn ein Paket für diesen Platz an ist; der
Kern liest `SS/jpn/X` aus `ss/Esp/X` des Pakets (sonst `ss/Esy/X`, die Kartenobjekte, wie Patch 0141); die
Gore-Regel bleibt die der EU-Discs (`re4_gore_country`, wie bei den JP-Discs). Das japanische Paket braucht nur
`ss/Jpn`: die EU-Discs tragen die japanischen Texte und Schriften schon.

**Erstellen:** `langpack_tool build-delta --name NAME --out PAKET.zip --translated DISC1 DISC2 --eu DISC1 DISC2
[--base DISC1 DISC2] [--menus-only]` (`tools/langpack_build.cpp`; ISO/GCM, RVZ oder ausgepackter Ordner). `--base`:
die Fassung, auf der die Übersetzung beruht (JP), um Zeilen dort einzusetzen, wo die EU-Discs mehr oder weniger
haben; Zeilen ohne Gegenstück werden **leer** (nur ihre Steuercodes, Entscheidung des Projektinhabers 28.11.2026).
`--menus-only` für Japanisch. Die ZIPs sind Spieldaten: nie ins Repository, die APK oder Berichte.

## Kern (`port/whole/runtime/dvd.cpp`)

`RE4_LANGUAGE_PACK=<Ordner der Pakete>` (immer bei EU-Discs; am PC auch ein einzelner Paketordner),
`RE4_LANGUAGE_PACK_ID=<Nummer>` (das gewählte), `RE4_LANGUAGE_PACK_ON=1` (wenn ein Paket gewählt ist).
`loadDisc` → `applyPack`: nur bei EU-Discs, Overlay-Version 1 und wenn die Spielsprache die des Pakets ist. Für
jede Datei mit passender Größe wird die Länge im FST gesetzt und `entryPath` liefert die Paketdatei. Damit sehen
`lookup`, `DVDFastOpen`, `readFile`/`entryForStart`, `FileExistCheck` (Puffer nach Dateigröße) und die
Ablageorte von Kern- und Optionsdaten alle dieselbe Größe.

Umschalten im Spiel: `re4_core_restart_game(sprache | 0x200 | 0x100 an | Nummer << 12)` (Sprache 0 mit 0x100: der
japanische Modus eines Pakets für diesen Platz). Beim Neustart-Haken
(`game_language.cpp`, vor dem Soft-Reset) lädt `re4_language_pack_switch` beide Discs neu, auch das FST im MEM1.
Der Soft-Reset liest `etc/core.das` neu. **`etc/memcard.das` liest das Spiel nur beim Start:** die
Speicherkarten-Meldungen wechseln erst beim nächsten App-Start.

## App

- `LanguagePacks.java`: Ordner (`language/packs/<Nummer>`), Liste, Info, Import (SAF-Ordner oder ZIP über
  `ParcelFileDescriptor`), Umbenennen, Löschen; JNI-Bibliothek `re4langpack` (`language_pack_jni.cpp`), lädt das
  Spiel nicht.
- „Cheats & Mods“ → **Sprachpakete**: je Paket eine Zeile mit seinem Namen als Beschriftung, „Sprachpaket löschen“
  (leises Rot) und darunter ersetzte Sprache, Anzahl, Größe, Datum, „Gerade in Gebrauch“; dann „Sprachpaket
  importieren“ (Frage: Ordner oder ZIP). Nach dem Import: Name eingeben, „Jetzt spielen“ oder „Später“.
- „Spielsprache“: nach den fünf Sprachen jedes Paket unter seinem Namen (Wahl `LanguagePacks.CHOICE_BASE` + Nummer;
  die alte Wahl 7 wird Paket 1), je Paket eine Hilfezeile. Neustart wie bei jedem Sprachwechsel. Ist ein Paket in
  Gebrauch, startet das Spiel vor seinem Löschen in der Gerätesprache neu; ersetzt ein neues Paket das benutzte,
  geht das Spiel erst zum neuen über.
- Eigene Leser der App (Speicherbild `save_native.cpp`, Startbilder `startup_data.cpp`, `core_scene.cpp`) fragen
  `re4lang::DiscFile` (`language_pack_files.cpp`, gesetzt über `CoreBridge.setLanguagePack`).
- `DataFolder.ENTRIES` enthält `language` (zieht beim Verschieben des Datenordners mit).

## Prüfen

- PC: `tools/langpack_tool.cpp` (`import GAMEROOT DEST QUELLE`, `selftest-room RAUM.das`, `build-delta …`,
  `build-patch …`, `build-pc …`). Windows-Fassung `CubeEvil4-LanguagePackTool.exe`: `tools/langpack/build.ps1`
  (Visual Studio + CMake, eine .exe ohne DLLs, UTF-8-Codepage über das Manifest; POSIX-Ersatz in
  `ports/win_posix.h`); `build-patch` nimmt auch Disc-Abbilder (`--eu`) und packt sie dafür kurz aus. Am PC
  (28.11.2026) machen Windows- und WSL-Fassung bytegleiche ZIPs (JP, KR, PT-BR, RU).
- Japanischer Modus am PC: `RE4_GAME_LANGUAGE=0` mit einem Paket für den japanischen Platz; Umschalten zu Paket 2
  mit `RE4_TEST_LANGUAGE_RESTART="N:8960"` (0 | 0x200 | 0x100 | 2 << 12), aus mit `"N:514"`.
- Kern am PC: `RE4_LANGUAGE_PACK`, `RE4_LANGUAGE_PACK_ON=1`, `RE4_GAME_LANGUAGE=5`; Umschalten mit
  `RE4_TEST_LANGUAGE_RESTART="N:773"` (an) / `"N:517"` (aus); neuer Testschalter `RE4_TEST_SSCRN_OPEN="free+N:T"`
  (Untermenü vom Typ T, 64 die Dokumente).
- Bilder der Menüteile: `LanguagePackShotTest` (nur mit `RE4_MENU_SHOTS`).
