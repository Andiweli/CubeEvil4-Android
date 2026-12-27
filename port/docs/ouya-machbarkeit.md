# OUYA: Machbarkeit eines Test-Builds

**Beendet am 22.10.2026 (Entscheidung des Projektinhabers):** die OUYA ist zu schwach. Der
Kern lief schnell genug (O1), der GLES-2-Renderer zeichnet richtig (O2), aber Wald und Dorf
brauchen auf der OUYA-GPU 200–390 ms je Bild, und selbst ohne jede Farb- und Lichtrechnung
noch 65–78 ms (Abschnitt „Ergebnisse auf der OUYA“). Die ganze OUYA-Arbeit liegt im Branch
`ouya-discarded` (Stand des Branches `claude/adoring-mendel-vclbu8`); sie wird nicht
weitergeführt und nicht in die Haupt-App übernommen.

**Wieder aufgenommen am 28.10.2026 (Wunsch des Projektinhabers):** `ouya-discarded` mit
`master` abgeglichen, um auf dem neuen Stand weiterzutesten (Abschnitt „Abgleich mit master“
am Ende). Nichts davon geht in die Haupt-App. **07.11.2026:** erneut mit `master` (0.99.1-rc)
abgeglichen und eine **leichte OUYA-Fassung** gebaut (kürzere Sicht mit näherem Nebel,
vereinfachte Farbberechnung, kleinere Auflösung): auf der OUYA im Median 89 statt 210 ms je
Bild (Abschnitt „Leichte OUYA-Fassung“ am Ende).

Stand 21.10.2026, Branch `claude/adoring-mendel-vclbu8`. Nur Bestandsaufnahme
in der Cloud: nichts gebaut, nichts auf einer OUYA geprüft. Die Angaben zum
Gerät stammen aus den bekannten technischen Daten der OUYA, nicht aus einer
Messung; was am Gerät zu prüfen ist, steht jeweils dabei.

## Kurz

Ein OUYA-Build ist **möglich, aber kein kleiner Umbau** der heutigen APK. Drei
Hürden, jede für sich größer als eine Sitzung:

1. **Android 4.1 (API 16):** Der Kernmodus verlangt heute Android 6.0
   (`minSdk 23`), der Kern wird für Android 5.0 gebaut (`android-21`), das NDK
   r28c kann Android 4.1 gar nicht mehr.
2. **Nur OpenGL ES 2.0:** Die GX-Nachbildung ist durchgehend GLES 3 (Shader
   mit Ganzzahl-Rechnung, Uniform-Blöcke, MSAA, Fences …). Für die OUYA
   braucht es einen eigenen, vereinfachten GLES-2-Weg.
3. **Leistung (größte Unbekannte):** Schon auf dem Retroid rechnet der Kern
   14–20 ms je Spielbild (von 33,3 ms). Ein Cortex-A9 mit 1,7 GHz ist grob
   geschätzt 4–6× langsamer je Kern als der große Kern des Snapdragon 865.

Vorschlag: **erst messen, dann umbauen** (Stufe O1 unten). Die Messung braucht
keinen neuen Renderer und zeigt, ob sich der Rest lohnt.

## Das Gerät

| | OUYA | Retroid Pocket Flip 2 (zum Vergleich) |
|---|---|---|
| Prozessor | Nvidia Tegra 3, 4× Cortex-A9, 1,7 GHz, NEON | Snapdragon 865 |
| Grafik | ULP GeForce, **nur OpenGL ES 2.0**; Fragment-Shader nur `mediump` (fp20); Tiefenpuffer 16 bit (`GL_NV_depth_nonlinear`); S3TC/DXT vorhanden | Adreno 650, GLES 3.2 |
| Speicher | 1 GB RAM, 8 GB Flash (frei etwa 5 GB), USB-Anschluss für Sticks | |
| System | Android 4.1.2 (API 16), Linux-Kernel 3.1.10, Dalvik (kein ART) | |
| Controller | Standard-Gamepad: O/U/Y/A, Sticks, Steuerkreuz, L1/R1, L2/R2 analog, L3/R3, Touchpad, OUYA-Taste (`KEYCODE_MENU`); **kein SELECT und kein START** | |

ADB geht über das Micro-USB-Kabel (unter Windows braucht `adb` vermutlich die
Herstellerkennung `0x2836` in `%USERPROFILE%\.android\adb_usb.ini`; am Gerät zu
prüfen).

## Was die App heute voraussetzt

| Bereich | Heute | OUYA | Aufwand |
|---|---|---|---|
| Android-Version | Flavor `core`: `minSdk 23`; `ndkVersion 28.2.13676358`; Kern mit `-DANDROID_PLATFORM=android-21` (`whole_build_android.sh`) | API 16 geht nur mit NDK **r23c** (das letzte NDK für API 16–18; r24 hob auf 19, r26 auf 21) | mittel: eigenes NDK für den OUYA-Build, Kern neu bauen, prüfen, ob der Spielkern mit dem älteren clang (LLVM 12) gleich übersetzt |
| Java-Teile | APIs ab 21–33 teils ohne Versionsabfrage: `AudioAttributes` (17×), `AudioTrack(AudioAttributes, …)`, `setBufferSizeInFrames`/`getUnderrunCount` (24), `Spatializer` (32), `Display.Mode` (23), `VibrationEffect`/`VibratorManager` (26/31), `OnBackInvokedCallback` (33), `SUPPORTED_ABIS` (21), Thema `Theme.Material` (21) | Versionsabfragen und alte Wege (Ton über `AudioTrack` mit Stream-Typ, `Vibrator.vibrate(ms)`, Thema Holo) | klein bis mittel, mechanisch; `lint` mit `minSdk 16` listet alles |
| Disc-Import, Speicherkarte | `ACTION_OPEN_DOCUMENT`, `ACTION_OPEN_DOCUMENT_TREE`, `DocumentsContract` (API 19/21) | gibt es nicht; `ACTION_GET_CONTENT` (braucht einen Dateimanager) oder ein fester Ordner, z. B. `/sdcard/CubeEvil4/` mit `READ_EXTERNAL_STORAGE` | klein |
| Laden des Kerns | 32 bit: MEM1 bei `0x80000000..0x83000000`, die Kern-Bibliotheken oberhalb von `0x80000000` (das Spiel erkennt eigene Adressen an Bit 31); Bibliotheken mit `dlopen` nach Namen | Kernel 3.1 legt Speicher auf ARM vermutlich von unten nach oben an (zu prüfen); dann landen Bibliotheken unter `0x80000000`. Der **Kernprozess** (`libre4_coreproc.so`, `host/low_memory.h`) belegt schon heute alle Lücken unter `0x83000000` vorab: das passt. Vor Android 4.3/6.0 sucht der Linker abhängige Bibliotheken nicht im App-Ordner: Bibliotheken der Reihe nach mit vollem Pfad laden | mittel: auf der OUYA immer im Kernprozess laufen |
| Gemeinsamer Speicher | `core_ipc.cpp`: `memfd_create` (Kernel 3.17) oder `ASharedMemory_create` (API 26) | beides fehlt; `/dev/ashmem` direkt (gibt es auf Android 4.1) | klein |
| Absturzbericht | `coreproc.cpp`: `process_vm_readv` (Kernel 3.2) | fehlt; der Bericht verliert nur die Stapel-Suche | keiner |
| Grafik | `glEsVersion 0x00030000` Pflicht; GX-Shader in GLSL ES 3.00 mit Ganzzahl-TEV (8-bit-Rechnung, Bitschieben, `ivec`/`uvec`), Texturkoordinaten in Festkomma (1/128 Texel), Uniform-Blöcke `std140`, `glDrawElementsBaseVertex`, Sampler-Objekte, MSAA-Renderbuffer, `glBlitFramebuffer`, Fences, `glMapBufferRange`, Programm-Binärdaten | eigener GLES-2-Weg der GX-Nachbildung (siehe unten) | **groß**: mehrere Sitzungen |
| Steuerung | Tasten und Achsen über `InputDevice`/`MotionEvent`; App-Menü auf SELECT, Pause auf START | Achsen und Tasten kommen als normales Gamepad an (am Gerät zu prüfen); SELECT/START fehlen: andere Belegung nötig (z. B. OUYA-Taste kurz = START, Touchpad oder L3+R3 = App-Menü) | klein |
| Ton | Kern mischt selbst (DSP/AX in C) | gleich; nur die Java-Ausgabe auf den alten Weg | klein |

## GLES-2-Weg der GX-Nachbildung (Stufe O2)

(Plan vom 21.10.2026; umgesetzt und mit den Messwerten der OUYA-GPU: Abschnitt „Stufe O2:
der GLES-2-Renderer“ unten.) Was auf der OUYA nicht 1:1 geht und wie es ersatzweise ginge:

- **TEV in Gleitkomma statt Ganzzahl.** fp20 im Fragment-Shader stellt ganze
  Zahlen nur bis 8192 genau dar. Werte (0..255, Register mit 11 bit) passen,
  die Zwischenwerte der TEV-Interpolation (bis etwa 65 000) nicht: Interpolation
  normiert rechnen, Rundung der Hardware nur ungefähr. Vergleichsstufen
  (`comp16`/`comp24`) nur näherungsweise.
- **Indirekte Texturen** (Wasser, Hitzeflimmern, Verzerrungen) rechnen in
  Festkomma bis 131 072: in fp20 nicht darstellbar. Erst abschalten oder grob
  nachbilden; direkte Texturen nehmen die Koordinate unverändert aus dem
  Vertex-Shader (dort ist `highp` erlaubt).
- **Tiefe 16 bit** statt 24 bit: Flimmern bei entfernten Flächen möglich
  (`GL_NV_depth_nonlinear` hilft).
- **Uniform-Blöcke → Uniform-Felder** (XF-Block 208 `vec4`; der Grenzwert des
  Tegra 3 ist am Gerät zu prüfen), Matrix-Indizes als `float`-Attribute,
  `BaseVertex` über verschobene Attribut-Zeiger.
- **Ohne MSAA, ohne Blit, ohne Fences:** Kantenglättung, Tiefenschärfe und
  Helligkeits-Pass erst aus oder als einfache Zusatzpässe.
- **Auflösung** auf 640×480 (Spielauflösung, `-Scale 1`) festlegen.

## Leistung: was bekannt ist

Retroid, 32 bit (Status-Datei, „M11 Android-Feinschliff“, „Elfter
Gerätelauf“, zweiter Gerätelauf des Kernprozesses):

- Kern je Spielbild 33,3 ms (30 Hz wie das Original), davon 12,8–19,3 ms
  Leerlauf, also **14–20 ms Rechenzeit**. Gut zwei Drittel davon liegen in der
  Plattformschicht, vor allem im GX-Decoder (120 000–148 000 Punkte je Bild
  auf dem Prozessor umgerechnet); die Spiellogik selbst nur 4–6 %.
- GPU 14–20 ms je Bild bei etwa 1080p mit MSAA.

Grobe Schätzung für die OUYA (nicht gemessen): Kern 60–120 ms je Spielbild,
also nur 8–15 statt 30 Spielbilder je Sekunde, solange der GX-Decoder so
arbeitet wie heute. Die drei freien Kerne des Tegra 3 helfen nur, wenn
Decoder oder Ton auf eigene Threads gehen. Die GPU-Last bei 640×480 ohne MSAA
ist ganz offen.

**Gemessen (21.10.2026, Kern-Probe O1):** r100 10,6 Bilder/s (Kern 94 ms je
Bild), Dorf r101 13,7 (72 ms); gut 60 % davon die GX-Umrechnung, die Spiellogik
etwa 13 % (Status-Datei, Abschnitt „OUYA: Kern-Probe O1“). Entscheidung des
Projektinhabers: **erst die Umrechnung schneller machen (A, gleiche Ausgabe Bit
für Bit), dann in einen eigenen Thread verlegen (B, wie Dolphins „Dual Core“)**.
A ist gebaut (Cloud: −37 % für Modell-Listen, −56 % für Werte, die die CPU
einzeln schickt), B ebenso (`RE4_GX_THREAD=1`, `port/whole/runtime/gx_thread.cpp`:
Modell-Listen kosten den Spiel-Thread dann nichts mehr); beides auf der OUYA
noch nicht gemessen (`ouya-probe.ps1` misst mit und ohne Thread).

**Stand danach (21.10.2026):** mit Grafik-Thread r100 etwa 22–24 Bilder/s, ohne
Bremse 28–32; der Grafik-Thread braucht auf dem Tegra 3 etwa 380 ns je Punkt,
begrenzt durch die Speicheranbindung. Entscheidung des Projektinhabers: **erst
ein Kompaktformat der Punkte** (`RE4_GX_COMPACT=1`: die Bytes, die GX las,
etwa 20 statt 44 Bytes je Punkt; Umrechnen auf der GPU), mit der Probe messen,
**danach O2**: der GLES-2-Renderer liest dieses Format.

**Ergebnis (21.10.2026, sechste Messung):** mit Kompaktformat r100 in Echtzeit
28,3 Bilder/s (Median der Bildzeit 33,6 ms, 96 % der Bilder rechtzeitig), das
Dorf 28,7, ohne Bremse 51 (mit Gleitkomma-Punkten 40). Spiel-Thread 21–23 ms,
Grafik-Thread 24–25 ms je Bild, auf zwei Kernen nebeneinander. **Stufe O1
abgeschlossen**; der Kern reicht für die OUYA. Weiter mit O2.

## Vorschlag: in Stufen, erst messen

| Stufe | Inhalt | Wo | Ergebnis |
|---|---|---|---|
| **O1 Kern-Probe** | Der Kernprozess ohne Bild auf der OUYA: NDK r23c, Kern für `android-16`, `/dev/ashmem` statt `memfd`, per ADB nach `/data/local/tmp`, Disc-Ordner auf `/sdcard` oder USB-Stick, Tastenfolge wie `RE4_PAD_SCRIPT`, ohne Warten auf den Bildschirm (`RE4_VI_FAST=1`); misst Spielbilder je Sekunde mit GX-Decoder und Ton | Cloud (Code) + Windows-PC mit OUYA (Messung) | Zahl, die entscheidet: ab etwa 25 Bildern/s weiter, unter 15 eher nicht |
| O2 GLES-2-Renderer | GLES-2-Weg der GX-Nachbildung wie oben, prüfbar in der Cloud mit llvmpipe (GLES 2 erzwingen) | Cloud oder lokal (22.10.2026: lokal) | Titel und r100 als Bild auf dem PC: **erreicht** (22.10.2026, gleich mit GLES 3 bis auf Rundung); auf der OUYA-GPU: **Bild richtig, aber langsam** (22.10.2026: Wald und Dorf 200–390 ms je Bild, leichte Räume 70–105 ms; Abschnitt „Ergebnisse auf der OUYA“); **Versuch beendet** (22.10.2026) |
| O3 OUYA-APK (nicht begonnen) | eigener Flavor (z. B. `ouya`: nur `armeabi-v7a`, `minSdk 16`, immer Kernprozess, eigene App-ID), Java-Versionsabfragen, Disc-Import ohne SAF, Tastenbelegung | Cloud + OUYA | erster Test auf dem Gerät |

Entscheidungen des Projektinhabers (21.10.2026): **erst die Kern-Probe O1**;
die OUYA bekommt später **eine eigene App** (die Haupt-App bleibt bei Android 6.0
und GLES 3); eine OUYA hängt per ADB am Windows-PC.

## Stufe O1: die Kern-Probe (21.10.2026, Cloud gebaut und geprüft, auf der OUYA gemessen)

**Was sie ist:** `port/whole/host/probe.cpp`, ein kleines Programm (`re4_probe`),
das den Spielkern wie der Kernprozess lädt und laufen lässt, aber ohne Bild. Es
übernimmt die Rolle der App: nimmt jedes GX-Paket des Kerns ab und kopiert es so,
wie der Kernprozess es in den gemeinsamen Speicher kopiert (`--no-copy`: nur
abnehmen), liest den Ton in Echtzeit mit 32 kHz und misst alle 5 s: Spielbilder je
Sekunde, Bildzeiten, Rechenzeit des Spiel-Threads je Bild, Leerlauf (Warten auf
das nächste Halbbild), Prozessor gesamt, GX-Menge und Kopierzeit, Ton, Speicher,
Takt jedes Prozessorkerns. Am Ende eine Zusammenfassung über die Zeit, in der Leon
frei war (ohne Zwischensequenz, ohne Menü), sonst über die Hauptschleife des
Raums: `probe-result: key=value ...`.

**Auf der OUYA:** `port/scripts/ouya-probe.ps1` (Windows, aus dem eigenen Klon
`E:\Development\Android\RE4-OUYA`, Entscheidung des Projektinhabers, 21.10.2026) baut in
WSL mit dem NDK r23c (`whole_setup_linux.sh --ouya`, `whole_build_android.sh --ouya
--work re4-ouya`: Quelltext und Build unter `~/re4-ouya`, getrennt von `~/re4-kern` der
App), legt Disc 1 als Ordner an (einmalig, `RE4-OUYA-Daten` neben dem Klon), kopiert alles
unter der ADB-Sperre nach `/data/local/tmp/re4-ouya` und misst drei Läufe mit der
Tastenfolge der PC-Prüfung: r100 in Echtzeit, r101 (Dorf) in Echtzeit, r100 ohne
Bremse (`RE4_VI_FAST=1`: so schnell der Kern kann). Bericht auf Deutsch in
`Desktop\RE4-OUYA-Probe\bericht.txt`, alles zusammen in `senden.zip`. Mit
`-Serial` läuft dieselbe Probe auch auf dem Retroid (Vergleich).

**Was Android 4.1 anders macht** (Quelltext des Linkers von Android 4.1.2,
`bionic/linker/linker.c`, und die Symbollisten von Bionic nachgelesen):

| Punkt | Android 4.1 | Lösung |
|---|---|---|
| Hash-Tabelle | nur `DT_HASH` (ohne stürzt die Suche mit Division durch 0 ab) | `-Wl,--hash-style=both` für API < 23 (`CMakeLists.txt`), `whole_build_android.sh --ouya` prüft jede Datei |
| Symbolsuche | erst die Bibliothek selbst, dann ihre direkten `DT_NEEDED`; `dlsym(handle)` nur in der Bibliothek selbst | Probe sucht in `libre4_main.so` und `libre4_platform.so`; Module brauchen beide direkt (geprüft); nur `re4_strstr`/`re4_strrchr` stehen doppelt in beiden (harmlos) |
| Bibliotheken je Prozess | höchstens 128 (`SO_MAX`) | Probe: etwa 10 + geladene Module; in einer App mit Zygote (60–80 Systembibliotheken) zu knapp: auf der OUYA immer Kernprozess |
| Suchpfad | `LD_LIBRARY_PATH`, dann `/system/lib`; schon geladene Bibliotheken nach Dateiname | Probe lädt `libc++_shared`, Plattform und Kern mit Pfad; das Skript setzt `LD_LIBRARY_PATH` |
| Adressen | Kernel 3.1 (vermutlich, die Adresskarte im Log zeigt es): positionsunabhängige Programme knapp unter `0x80000000` (2/3 des Adressraums), der Heap zufällig bis 32 MB dahinter, also womöglich in MEM1 | Probe startet sich einmal ohne Adress-Zufall neu (`ADDR_NO_RANDOMIZE`) und belegt alles unter `0x83000000` vorab (`host/low_memory.h`); die Adresskarte steht im Log |
| fehlende Funktionen (API 21) | `fegetenv`/`fesetenv` (ARM), `dl_iterate_phdr` (ARM), `__libc_current_sigrtmin` | `port/src/stack_context.cpp` sichert das FPSCR selbst (`vmrs`/`vmsr`), `os_thread.cpp` findet die Spielbibliothek über `dladdr` und ihre Programmköpfe, `watch.cpp` nimmt Signal 32 + 6 (nur Diagnose) |
| gemeinsamer Speicher | weder `memfd_create` (Kernel 3.17) noch `ASharedMemory` (API 26) | für O1 nicht nötig; für die OUYA-App (O3) `/dev/ashmem` |

Der Abgleich der Bibliotheken des armhf-Builds gegen die Bionic-Listen
(Android 11, mit API-Stufen) fand sonst nur glibc-eigene Namen (`__errno_location`,
`fopen64`, `backtrace`, …), die der Android-Build nicht benutzt. Fehlende
Funktionen im Spielcode würde `whole_stub_check.py --android` als neue Platzhalter
melden.

**Geprüft (Cloud):** `whole_build.sh i686 armhf` grün, dazu die Probe mit dem
Test-Einstieg des Kernprozess-Tests auf i686 und armhf (qemu): Bilder gezählt,
GX-Pakete abgenommen und kopiert, Ton gelesen, Zusammenfassung; die neuen
Android-4.1-Zweige mit `-D__ANDROID__ -D__ANDROID_API__=16` für ARM übersetzt
(FPSCR-Befehle im Objekt); `ouya-probe.ps1` mit PowerShell 7 auf Syntax geprüft
und mit einem nachgebauten `adb` (eine „OUYA“ neben einem „Retroid“) durchgespielt:
OUYA erkannt, Befehle, Bericht, `senden.zip`.

**Nicht geprüft (Stand des ersten Entwurfs):** der Build mit dem NDK r23c (in
der Cloud gesperrt: `dl.google.com`), Windows PowerShell 5.1, alles auf der OUYA.
Inzwischen auf dem Windows-PC gebaut und auf der OUYA gemessen (Status-Datei).

## Stufe O2: der GLES-2-Renderer (22.10.2026)

**Entscheidungen des Projektinhabers (22.10.2026):** der Code liegt in einem eigenen
Ordner `port/ouya` (dort später auch die OUYA-App); der GLES-3-Renderer der Haupt-App
wird **kopiert und für GLES 2 umgebaut** (die Haupt-App bleibt unberührt, Verbesserungen
dort werden bei Bedarf von Hand nachgezogen); die OUYA-App (O3) wird ein **eigenes,
schlankes Projekt** (nur ARM32, Android 4.1, Kern immer im eigenen Prozess, eigene App-ID,
Java-Teile der Haupt-App, wo sie zu Android 4.1 passen); gearbeitet wird **lokal** auf dem
Windows-PC (WSL mit Mesa, Disc-Daten, OUYA per ADB) statt in der Cloud.

**Was die OUYA-Grafik wirklich kann** (gemessen 22.10.2026 mit
`port/ouya/tools/gles2_info.cpp`, `port/scripts/ouya-gpu-info.ps1`; „NVIDIA Tegra 3“,
OpenGL ES 2.0 16.05001):

| Punkt | Tegra 3 | Folge für den Renderer |
|---|---|---|
| Vertex-Uniforms | 256 gemeldet, ein Feld bis 252 `vec4` (darüber „constant register limit“) | nur die Felder, die ein Shader liest; Lichter und Nachtransformations-Zeilen gepackt (höchstens etwa 180) |
| Varyings | 15 gemeldet, nur 9 `vec4` linken | Texturkoordinaten als `vec2`/`vec3`, nur die gelesenen |
| Attribute | 16 | nur die gelesenen (höchstens 17 im Gleitkomma-Punkt, praktisch unter 10) |
| Fragment-Genauigkeit | `mediump` fp20 (13 Bit): ganze Zahlen genau bis 2^13 + 1 ... 2^14; `highp` übersetzt, rechnet aber auch nur so; `lowp` Festkomma in 1/256 | TEV in Gleitkomma mit kleinen Zwischenwerten; Texturen und Sampler `mediump` (in `lowp` würden manche der 255 Stufen zur nächsten) |
| Texturkoordinaten | ab etwa 4 Wiederholungen einer 2048er-Textur jeder Texel falsch, auch unverändert durchgereicht | kein Unterschied zwischen „im Vertex-Shader skaliert“ und „im Fragment-Shader gerechnet“; weit wiederholte Texturen werden ungenau (zu prüfen am Bild) |
| Tiefe | nur 16 Bit (`DEPTH_COMPONENT16`, `16_NONLINEAR_NV`), keine Tiefen-Texturen, kein 24 Bit | EFB-Tiefe als Renderbuffer 16 Bit nichtlinear; Tiefenkopien über `NV_read_depth` (RE4 macht keine: das Pixelformat Z24 setzt es nie, `main_sub.cpp`) |
| Texturen ohne Zweierpotenz | nur mit `CLAMP_TO_EDGE`, Mipmaps erlaubt (`NV_texture_npot_2D_mipmap`) | Wiederholen/Spiegeln dort auf Klemmen (gezählt) |
| Mipmaps | nur vollständige Ketten (kein `TEXTURE_MAX_LEVEL`) | fehlende Stufen werden ergänzt (je 2×2 ein Original-Texel, siehe unten) |
| Shader-Länge | höchstens 256 Anweisungen je Shader („C6002: Instruction limit of 256 exceeded“; gemessen am Vertex-Shader mit fünf Spot-Lichtern und fünf projektiven Texturkoordinaten: 270) | Vertex-Shader sparsam (Bildausschnitt einmal je Zeichenauftrag gerechnet, eine inverse Wurzel je Licht, Nachtransformation als `dot` mit `vec4`); ist er trotzdem zu lang, ein zweiter Versuch ohne den Sonderfall q = 0 (gezählt als `leanShaders`) |
| Shader-Bau | etwa 120 ms je Programm (gemessen 22.10.2026) | ein schweres Bild braucht 27–46 Programme: erster Durchlauf 2–3,7 s |
| Sonstiges | `NV_shader_framebuffer_fetch`, `OES_vertex_array_object`, S3TC/DXT1, `EXT_texture_filter_anisotropic` (15), `NV_timer_query`; **keine** Programm-Binärdaten | Shader werden bei jedem Start neu übersetzt (Ruckler beim ersten Auftreten eines Effekts) |

**Aufbau** (`port/ouya/app/src/main/cpp/gx_gl2.cpp`, `gx_gl2_shader.cpp`; Schnittstelle wie
`re4gx::GxRenderer`, Namensraum `re4gx2`):

- **TEV in Gleitkomma:** jede Größe eine ganze Zahl im `float`; `x & 255` als
  `x - 256 floor(x/256)`, Verschieben als Multiplikation und `floor`, die Interpolation als
  `a + (b - a) c'/256` (kleine Zwischenwerte statt bis 65 280); Vergleiche über 16/24 Bit
  der Reihe nach (b, g, r) statt als große Zahl. Mit `highp` (Mesa) Bit für Bit wie der
  GLES-3-Renderer, mit fp20 (OUYA) ist die Rundung der Interpolation nur ungefähr.
- **Kompaktformat direkt:** GL liest die GX-Typen selbst (`GL_BYTE`/`SHORT`/...), der
  Vertex-Shader skaliert mit den Nachkommabits (`uDequant`), Matrix-Indizes als Bytes;
  Plätze, die der Punkt nicht trägt, aus `Re4GxDraw.matrices` (`uMtxDef`). Der
  Gleitkomma-Punkt geht genauso.
- **Uniforms je Programm:** GLES 2 hat keine gemeinsamen Blöcke; jede Änderung trägt einen
  Zeitstempel, ein Programm lädt beim Zeichnen nur, was sich seit seinem letzten Mal
  geändert hat (Matrix-Zeilen in Läufen).
- **Texturkoordinaten:** liest nur eine Textur eine Koordinate, skaliert der Vertex-Shader
  sie auf diese Textur (der Fragment-Shader liest ohne Rechnung); sonst und bei indirekten
  Stufen der Festkomma-Weg (1/128 Texel) des GLES-3-Renderers in Gleitkomma.
- **TEV gefaltet** (nach der ersten Messung auf der OUYA): der Generator kennt den
  Wertebereich jedes Zwischenergebnisses und lässt Abschneiden, Runden und Klemmen weg, wo
  sie nichts ändern; Farbregister und Konstanten kommen zusätzlich schon auf 8 Bit
  abgeschnitten (`uColorsW`, `uKonstW`). Spart auf der OUYA gut ein Fünftel der Zeit je Bild.
- **Bildkopien** lesen das EFB pixelgenau (`NEAREST`, wie die GameCube; linear würde mit den
  fp20-Koordinaten der OUYA benachbarte Pixel einmischen); ein kleines Programm je
  Umwandlung (Format, Halbierung, Faktor) und ein fester Framebuffer je Ziel-Textur.
- **Mipmaps:** wo die GPU `APPLE_texture_max_level` hat (Mesa), endet die Kette wie bei GX;
  sonst (Tegra 3) werden die fehlenden Stufen ergänzt, je 2×2 ein Original-Texel (ein
  Mittelwert machte ausgeschnittenes Laub in der Ferne halb durchsichtig, und der
  Alpha-Test dünnte es aus).
- **Weggelassen:** MSAA, der Autofokus (Tiefenschärfe) der Haupt-App (die Markierung BP 0x5A
  wird gezählt und übergangen), Uniform-Ring, GPU-Zeitmessung, Programm-Binärdaten.

**Prüfung auf dem PC** (`port/ouya/tools/check.sh`; WSL oder Cloud, Mesa auf GLES 2.0
gezwungen mit `MESA_GLES_VERSION_OVERRIDE=2.0`; der GLES-3-Renderer der Haupt-App läuft
in einem eigenen Prozess als Vergleich):

- `gx_gl2_check`: 22 künstliche Szenen (Grundformen, Seiten, Tiefe, Mischen, Alpha-Test,
  TEV-Rechnung mit allen Skalen und Vorzeichen, Licht mit Spot, Kopien und Paletten, Nebel,
  Kopierfilter, 64 zufällige TEV-Aufbauten ohne und mit indirekten Stufen, alle
  Texturformate mit Mipmaps und Wiederholarten, Texturkoordinaten-Erzeugung mit
  Projektion und Nachtransformation, Emboss, Matrizen je Punkt, Perspektive mit Nebel,
  alle Kopierformate, Tiefenkopien, Punkte und Linien, Ziel-Alpha und Logik); der
  GLES-2-Renderer bekommt die Punkte im Kompaktformat, zufällig auf alle Typen,
  Nachkommabits und Komponentenzahlen verteilt. Drei Läufe: wie er läuft; mit der
  Rundung des GLES-3-Renderers (1/128 Texel, Mesas `round()`: **Bild für Bild gleich**,
  außer einer Zelle mit einem Rundungs-Gleichstand x,5 an einer Texel-Ecke); wie auf dem
  Tegra 3 (16-Bit-Tiefe, keine Tiefen-Texturen, NPOT nur geklemmt, die Grenzwerte).
- `gx_gl2_compare`: echte Spielbilder (Mitschnitte des Kerns, `RE4_GX_DUMP`) mit beiden
  Renderern; die Autofokus-Markierung wird beiden genommen.
- Der Renderer übersetzt mit dem NDK r23c für Android 4.1 (`-Wunguarded-availability`).

**Ergebnisse (22.10.2026):**

| Prüfung | wie er läuft | mit der Rundung von GLES 3 | wie auf dem Tegra 3 |
|---|---|---|---|
| 22 künstliche Szenen | bestanden | gleich (eine Zelle: Gleichstand x,5) | bestanden |
| 24 Gleitkomma-Mitschnitte der PC-Prüfung (18.10.; Logos, Titel, r100) | ≤ 0,3 % der Pixel | 0 Pixel | ≤ 2,9 % |
| 30 Kompakt-Mitschnitte (`compare_frames.sh`, r100 und r101 je 6000 Bilder, bis 137 000 Dreiecke und 921 Zeichenaufträge) | ≤ 0,13 % | ≤ 0,06 % | ≤ 2,7 % |

(„Pixel“: mehr als 2 Stufen daneben.) Die Abweichungen „wie er läuft“ sitzen an Texel-Grenzen
(der GLES-3-Renderer rundet Koordinaten auf 1/128 Texel), die „wie auf dem Tegra 3“ in der
Ferne (ergänzte Mipmap-Stufen statt einer endenden Kette, 16-Bit-Tiefe); mit bloßem Auge
sind die Bilder nicht zu unterscheiden.

**Auf der OUYA:** `port/scripts/ouya-gx-render.ps1` (unter der ADB-Sperre) zeichnet die
Mitschnitte mit `port/ouya/tools/gx_gl2_render.cpp` auf der OUYA-GPU, misst die Zeit je Bild
(erster Lauf mit Texturen und Shader-Bau, dann fünfmal wie die folgenden Bilder des Spiels:
Zeit bis zur Übergabe, Zeit mit der GPU, Prozessorzeit des Prozesses samt Treiber) und
vergleicht die Bilder mit GLES 3. `-Probes` misst dieselben Bilder in Varianten
(`RE4_GX2_PROBE`, siehe `GxOptions` in `gx_gl2.h`), `-Only` wählt Bilder aus.

### Ergebnisse auf der OUYA (22.10.2026, 30 Kompakt-Mitschnitte r100 und r101)

**Das Bild stimmt:** alle 30 Bilder vollständig, ohne Shader-Fehler; gegen GLES 3 sind 18 unter
5 % der Pixel daneben, der Rest 5–20 % (der Wald: fp20-Rundung, 16-Bit-Tiefe, ergänzte
Mipmap-Stufen); nebeneinander mit bloßem Auge nicht zu unterscheiden.

**Die Zeit je Bild** (Median der 30 Bilder / langsamstes; volle Auflösung 640×528):

| Stand | volle Auflösung | ein Viertel der Pixel (`half`) |
|---|---|---|
| erster Lauf (Stand `81d2b5bf`) | 276 ms / 501 ms | – |
| TEV gefaltet, Kopien mit eigenen Programmen | 214 ms / 403 ms | 105 ms / 226 ms |
| Vertex-Shader gekürzt (Wald-Shader passt unter 256 Anweisungen) | 210 ms / 377 ms | 129 ms / 259 ms |

Leichte Bilder (Logos, Titel, kleine Räume mit 20 000 Dreiecken) brauchen 15–105 ms, Wald und
Dorf (90 000–137 000 Dreiecke, 450–920 Zeichenaufträge) 200–390 ms. Dasselbe Bild schwankt
zwischen den Läufen um bis zu ein Drittel (der Wald r100-003073: 270 ms in einem kurzen Lauf,
376–390 ms nach längerer Last; vermutlich Wärme und Taktsenkung, nicht geprüft); Unterschiede
unter etwa 15 % zwischen zwei Läufen sagen daher nichts. Gleich gemessen (dieselben zwei
Bilder nacheinander) brachte das Kürzen der Vertex-Shader beim Wald 408 → 270 ms.

**Wohin die Zeit geht** (Messvarianten, drei schwere Bilder im selben Lauf: Wald
r100-003073, r100-004123, Dorf r101-001201; ms je Bild):

| Variante | Wald | r100-004123 | Dorf |
|---|---|---|---|
| normal | 390 | 268 | 306 |
| Fragment-Shader nur Farbe (`flat`): ohne TEV | 143 | 60 | 150 |
| ohne EFB-Kopien (`nocopy`) | 358 | 166 | 288 |
| `flat` + `nocopy` | 138 | 38 | 145 |
| dazu Vertex-Shader ohne Licht und Texturkoordinaten (`simplevs`) | 78 | 31 | 65 |
| ohne die Zeichenaufrufe selbst (`nodraw`: Hochladen, Zustände, Uniforms, Kopien) | 21 | 13 | 24 |
| ein Viertel der Pixel (`half`) | 263 | 140 | 228 |
| `half` + `flat` | 152 | 41 | 144 |

Daraus: der **TEV im Fragment-Shader** kostet 50–80 % der Zeit (bei einem Viertel der Pixel
etwa die Hälfte davon); Licht und Texturkoordinaten im **Vertex-Shader** bis 80 ms; die
**Geometrie selbst** (Punkte holen, Dreiecke aufbauen) mit leeren Shadern noch 20–60 ms; alles
um die Zeichenaufrufe herum nur 13–24 ms; die Kopien meist 20–30 ms (r100-004123: 100 ms).
Die Prozessorzeit (Treiber eingerechnet) liegt bei 20–110 ms je schwerem Bild, das Übergeben
blockiert, bis die GPU nachkommt.

**Shader-Bau:** etwa 120 ms je Programm, ein schweres Bild braucht beim ersten Mal 27–46
Programme: 2–3,7 s (Programm-Binärdaten gibt es auf dem Tegra 3 nicht; nur ein eigener
Vorrat übersetzter Shader beim Start oder Bau im Hintergrund hilft).

**Einordnung:** für 30 Bilder/s hat ein Bild 33 ms. Schon ohne TEV, Licht und
Texturkoordinaten brauchen Wald und Dorf auf der OUYA 65–78 ms, also höchstens 13–15
Bilder/s; mit dem ganzen TEV 3–5 Bilder/s, in leichten Räumen 10–30. Ein schnellerer Weg
müsste beim TEV ungenauer werden (Näherung statt Nachbildung auf die Stufe genau), die
Auflösung senken und Geometrie sparen (das hieße: ins Spiel eingreifen, z. B. Sichtweite).
**Entscheidung des Projektinhabers (22.10.2026): der OUYA-Versuch endet hier**, die OUYA ist
eindeutig zu schwach; die Arbeit liegt im Branch `ouya-discarded`.

## Abgleich mit master (28.10.2026)

`master` (Stand `f1554a06`, 0.95.0-beta, 224 Commits seit dem OUYA-Branch) in `ouya-discarded`
zusammengeführt. **Entscheidung des Projektinhabers (28.10.2026): master ist die Basis.**

- **Kern (GX-Umrechnung):** beide Seiten hatten sie unabhängig umgebaut. Übernommen ist
  master's Fassung: Punkte in Blöcken, Hilfs-Threads für die Punkte (bis zu 3,
  `RE4_GX_THREADS`, Standard: Prozessorkerne minus 3, auf der OUYA also 1), dazu alles Neue
  (Owner-Befehl für 60 FPS, Tiefenkarte für `GXPeekZ` …). **Der eigene Grafik-Thread der OUYA
  (`gx_thread.cpp`, `RE4_GX_THREAD=1`) entfällt**; ob master's Hilfs-Threads auf der OUYA
  genauso viel bringen, ist noch nicht gemessen.
- **Neu auf master's Umrechnung aufgesetzt:** das Kompaktformat der Punkte
  (`RE4_GX_COMPACT=1`; sein Befehl hat jetzt die Nummer 9, master belegt 8 mit `OWNER`) und
  die Textur-Stichprobe (`RE4_GX_TEXTURE_CHECK=sampled`), je mit ihrem Selbsttest aus dem
  OUYA-Branch (Kompaktformat zurückgerechnet = Gleitkomma-Punkte, Bit für Bit; Stichprobe
  erkennt geänderte Texturen).
- **Bleibt aus dem OUYA-Branch:** die Bau-Anpassungen für Android 4.1 (`ai.cpp`,
  `stack_context.cpp`, `watch.cpp`, Prelude, CMake mit `re4_probe` und `--hash-style=both`,
  `whole_build_android.sh --ouya`, `ndk23_check.sh`), die Kern-Probe `host/probe.cpp`
  (meldet ohne Grafik-Thread keine eigene Grafik-Zeit mehr), der GLES-2-Renderer `port/ouya`
  und die Skripte. `ouya-probe.ps1`: die „-gp“-Läufe heißen weiter so, schalten aber nur
  noch Kompaktformat und Textur-Stichprobe ein.
- **Geprüft (PC, WSL):** Kern i686 `-O2` mit `whole_build.sh`: gebaut ohne Fehler, alle
  Prüfungen bestanden bis auf `runtime-test deathlog`, der auf master genauso scheitert (die
  Raum-Logzeile hat dort `game_mode`/`game_country` dazubekommen, die Testerwartung nicht);
  die GX-Prüfsumme und die beiden neuen Selbsttests bestehen mit 3 Hilfs-Threads und ohne.
  `port/ouya/tools/check.sh`: 22 künstliche Szenen in allen drei Läufen bestanden, der
  Renderer übersetzt für Android 4.1. Kern für Android 4.1 (`whole_build_android.sh
  --ouya`): gebaut ohne Fehler (114 Module, Stubs wie erwartet), nachdem zwei Stellen von master angepasst sind, die es erst ab Android 5.0 gibt: das Modul-Fenster über `android_dlopen_ext` (ohne Fenster legt der Linker die Module, wie bei O1) und die Bereiche der Spielbibliotheken über `dl_iterate_phdr` (über `dladdr`, wie im OUYA-Branch schon einmal); keine Systemfunktion fehlt unter Android 4.1 (alle 119 Dateien gegen die Bibliotheken von API 16 geprüft). **Auf der OUYA selbst noch nicht gelaufen.**
- **Vor dem nächsten Gerätelauf nötig:** die Spielbild-Mitschnitte neu machen
  (`port/ouya/tools/compare_frames.sh --data …`): die alten tragen das Kompaktformat unter
  Nummer 8, die jetzt `OWNER` heißt; dann `ouya-probe.ps1` (Kern auf der OUYA, mit master's
  Hilfs-Threads) und `ouya-gx-render.ps1` (Grafik).

## Leichte OUYA-Fassung (07.11.2026)

**Wunsch des Projektinhabers (07.11.2026):** die OUYA-Fassung bekommt eine kürzere Sicht mit
näherem Nebel, die vereinfachte Farbberechnung und eine kleinere Auflösung, „ohne dass das
Spiel Pixelbrei wird“. Vorher `master` (0.99.1-rc, `33f87637`, 256 Commits) in
`ouya-discarded` geholt: ein Konflikt (`ai.cpp`: master's lernender Tonleser mit der
pthread-Sperre der OUYA); die OUYA-Grafik übernimmt die Pixelmitte bei 7/12 des
GLES-3-Renderers (seit 29.10.2026; in die vorberechneten Bildausschnitt-Werte eingerechnet,
keine Anweisung mehr im Shader).

**Die drei Schalter** (alle aus = wie bisher):

| Schalter | Wo | Was |
|---|---|---|
| `RE4_VIEW_DISTANCE=f` | Kern: Patch 0900, `runtime/view_distance.cpp` | Das Spiel koppelt seine Sichtgrenze schon an den Nebel (`cLightMgr::setFog`, `hokanMove`: hinter dem Nebelende wird nichts gezeichnet). Der Patch gibt der GPU Nebelbeginn und -ende mal f (das Ende nicht unter 6 m) und setzt die Sichtgrenze auf dieses Ende; der Nebelwert des Raums selbst bleibt (die Überblendung zwischen zwei Lichtschnitten liest ihn jedes Bild). Räume ohne Nebel (meist innen) bleiben unverändert. |
| `RE4_GX2_FAST_TEV=1` | OUYA-Grafik (`gx_gl2_shader.cpp`, `ShaderKey::fastTev`) | Die Farbstufen (TEV) in Bruchteilen 0..1 statt in ganzen Stufen 0..255: ohne Runden, Abschneiden auf 8 Bit und Überlauf; die Mischung als `mix()`. Vergleichsstufen und Alpha-Test weiter auf den 255 Stufen. |
| `RE4_GX2_SCALE=x` | OUYA-Grafik (`GxOptions::resolutionEighths`) | Das EFB in Achteln der GameCube-Auflösung (0,75: 480×396); Kopien und das Bild für den Schirm folgen. |

**Geprüft am PC** (WSL; Mitschnitte r100 und r101 wie `compare_frames.sh`, je 15 Bilder, mit
f = 1 und 0,5 an denselben Stellen):

- Kern i686 `-O2` und für Android 4.1 gebaut, alle Prüfungen von `whole_build.sh` bestanden,
  keine Systemfunktion fehlt unter API 16 (119 Dateien geprüft).
- `check.sh`: 22 künstliche Szenen in allen drei Läufen bestanden (die Szene „texture formats“
  mit etwas mehr Spielraum: durch die Pixelmitte bei 7/12 fallen im Lauf „wie er läuft“ mehr
  Abtastpunkte an Texelkanten, 833 Pixel; mit der Rundung von GLES 3: 0).
- **Sichtweite 0,5:** Nebelende im Dorf 175 → 87 m, im Wald 107 → 53 m. Gezeichnet wird in den
  schweren Bildern ungefähr die Hälfte: Wald (r100-003074) 137 000 → 70 000 Dreiecke, 524 → 357
  Zeichenaufträge; Dorf (r101-001201) 124 000 → 66 000 Dreiecke, 921 → 499 Aufträge; leichte
  Bilder und Innenräume unverändert. Am Bild: hinten neblig statt abgeschnitten.
- **Vereinfachte Farben:** auf den Spielbildern im Mittel unter 1 von 255 Stufen anders, kein
  Pixel mehr als 8 Stufen (künstliche Szenen: einfache Stufen höchstens 3; nur die
  Zufalls-TEV-Szenen mit absichtlichen Überläufen weichen stark ab).
- **Auflösung** (`gx_gl2_render` mit `RE4_GX2_PRESENT=1440x1080`: so hochgerechnet, wie ein
  1080p-Fernseher das 4:3-Bild zeigt; 1:1-Ausschnitte verglichen): **0,75× gut** (etwas
  weicher, Munitionszahl und Namensfeld gut lesbar); 0,625× Grenzfall (Treppenkanten an
  Leons Hand, Ziffern unsauber); **0,5× Pixelbrei** (die Munitionszahl nicht mehr lesbar).
  Bilder: Desktop `RE4-OUYA-Probe\leicht-bilder` (`sicht-*`, `farbe-*`, `aufl-*`).

**Auf der OUYA** (`ouya-gx-render.ps1`, neue Varianten `fasttev`, `scaleX`):

| Fassung | vier schwerste Bilder (Wald, Dorf), Median / langsamstes | alle 30 Bilder, Median / langsamstes |
|---|---|---|
| wie bisher | 356 / 408 ms | 210 / 377 ms (Lauf vom 22.10.) |
| nur Sichtweite 0,5 | 322 / 352 ms | – |
| Farben vereinfacht + 0,75×, volle Sicht | 225 / 269 ms | – |
| **Sicht 0,5 + Farben vereinfacht + 0,75×** | **123 / 197 ms** | **89 / 124 ms (etwa 11 Bilder/s)** |
| dasselbe mit 0,625× | 105 / 113 ms | 90 / 175 ms |

Die Werte schwanken auf der OUYA stark (dasselbe Bild 54 oder 90 ms in zwei Läufen; nach
langer Last offenbar Wärme und Taktsenkung); Unterschiede unter etwa einem Viertel sagen
nichts. **0,625× bringt gegenüber 0,75× kaum etwas** und sieht schlechter aus: die Pixel sind
nicht mehr der Engpass. Was bleibt (Messvarianten, Dorfbild r101-001201 mit der leichten
Fassung): Farbberechnung je Pixel etwa 50 ms, Licht und Texturkoordinaten je Eckpunkt etwa
55 ms, Kopien und der Rest etwa 35 ms; ohne die Zeichenaufrufe 14 ms.

**Empfehlung:** Sicht 0,5, vereinfachte Farben und 0,75× als Grundeinstellung der leichten
Fassung. Für mehr als etwa 11 Bilder/s (30 Bilder/s = 33 ms je Bild) müssten noch das Licht je
Eckpunkt (weniger Lichter oder einfachere Abschwächung) und die Kopien (der Potato-Modus von
master lässt die Bildverzerrungen weg, die das Bild kopieren) billiger werden; dazu „nur jedes
zweite Bild zeigen“ in einer späteren OUYA-App (dann reichen 66 ms je Bild für 15 Bilder/s).
Noch nicht gemessen: die Kern-Probe (`ouya-probe.ps1`) mit master's Hilfs-Threads statt des
eigenen Grafik-Threads.

### Potato-Modus, weniger Licht, 16-Bit-Farben (07.11.2026, zweiter Teil)

**Wünsche des Projektinhabers (07.11.2026):** auf der OUYA der Potato-Modus von master mit
beiden Schaltern (Wetter- und Spezialeffekte aus), das Licht je Eckpunkt vereinfachen, und die
Frage, ob weniger Farben (16 Bit) schneller wären.

- **Potato-Modus** (`RE4_POTATO=3`, Kern, unverändert von master): lässt in Wald und Dorf viele
  Effektfiguren weg, vor allem die großen halbdurchsichtigen Nebel- und Staubschleier über dem
  Bild (Dorf r101-001201: 499 → 257 Zeichenaufträge, Dreiecke fast gleich); die 8–9 Bildkopien
  je Bild bleiben (sie gehören zum Spiel selbst). Bilder: `potato-*`.
- **Höchstens 2 Lichter je Eckpunkt** (`RE4_GX2_LIGHTS=2`, OUYA-Grafik): gemessen an den
  Mitschnitten rechnen beleuchtete Eckpunkte meist 2 Lichter (40–100 %), sonst 3, selten 4–7;
  die Winkel-Abschwächung wird fast immer gebraucht; die zwei stärksten Lichter geben am Objekt
  92–100 % des Lichts. Deshalb wählt die Grafik je Zeichenauftrag die zwei stärksten (an seinem
  Ursprung) und gibt die übrigen als gleichmäßigen Anteil dazu (ihr Licht am Ursprung, halb, wo
  die Richtung zählt): nichts verschwindet, nichts springt. Bildvergleich gegen alle Lichter: im
  Mittel höchstens 1,6 von 255 Stufen, höchstens 7,5 % der Pixel mehr als 8 Stufen; mit nur
  einem Licht bis 69 % der Pixel (sichtbar heller und flacher). Bilder: `licht*`.
- **16 Bit:** Texturen in 16 Bit (`RE4_GX2_TEX16=1`: RGB565 ohne Alpha, RGBA5551 für
  Ausschnitte, weiches Alpha bleibt 32 Bit) sehen gleich aus (im Mittel unter 1 von 255
  Stufen), bringen auf der OUYA aber **nichts Messbares** (schnellste Läufe 82 gegen 82 ms): die
  OUYA hängt am Rechnen, nicht an der Datenmenge. Das Bild selbst in 16 Bit
  (`RE4_GX2_EFB16=1`, RGB565) geht nicht: RE4 legt jedes Bild durch einen Farbfilter, der den
  Alpha-Kanal des Bildes liest; ohne ihn wird alles orange und zu hell (Bild `efb16-*`). Beide
  Schalter bleiben als Messvarianten, nicht in der Voreinstellung.
- **Messmethode:** nach Stunden Last schwankt die OUYA stark (dasselbe Bild 41 oder 105 ms;
  nacheinander gemessene Varianten wurden langsamer, weil sie sich erwärmt). Jetzt
  `ouya-gx-render.ps1 -Interleave` (jedes Bild in allen Varianten direkt nacheinander) und
  `gx_gl2_render` meldet zusätzlich den schnellsten Lauf je Bild; verglichen wird der Median
  der schnellsten Läufe.

**Messung** (12 schwere Bilder aus r100 und r101, Sicht 0,5, vereinfachte Farben, 0,75×;
abwechselnd, schnellste Läufe):

| | alle Lichter | 2 Lichter |
|---|---|---|
| ohne Potato | 98 ms | 85 ms |
| mit Potato (beide Schalter) | 81 ms | 80 ms |

Potato und weniger Licht bringen je 13–17 %, zusammen etwa 18 %; die Zeiten im Median aller
Läufe (mit den warmen) liegen um 115–130 ms.

**Voreinstellung der leichten OUYA-Fassung (Stand 07.11.2026):** Kern `RE4_POTATO=3`,
`RE4_VIEW_DISTANCE=0.5` (dazu `RE4_GX_COMPACT=1`, `RE4_GX_TEXTURE_CHECK=sampled`; so in
`ouya-probe.ps1`, Läufe „-gp“); Grafik `RE4_GX2_FAST_TEV=1`, `RE4_GX2_SCALE=0.75`,
`RE4_GX2_LIGHTS=2`. Damit in Wald und Dorf etwa 80–120 ms je Bild, also 8–12 Bilder/s; kleine
Räume 40–65 ms.

## Stufe O3: die spielbare OUYA-App (07.11.2026)

**Wunsch des Projektinhabers (07.11.2026):** eine Fassung, die er selbst auf der OUYA spielen kann,
zuerst mit der Debug-Disc (G4BE08).

- **Die App:** `port/ouya/app` (Gradle, Paket `com.ast.cubeevil4.ouya`, Android 4.1 = API 16,
  nur `armeabi-v7a`, NDK 23.2 für den App-Teil). Der Spielkern läuft wie in der Haupt-App in einem
  eigenen Prozess (`libre4_coreproc.so`, Verbindung `core_ipc`); die App zeigt sein Bild mit dem
  GLES-2-Renderer aus O2, spielt den Ton über OpenSL ES (32 kHz) und gibt den OUYA-Controller als
  GameCube-Controller weiter (O = A, A = B, U = X, Y = Y, R1 = Z, L2/R2 = L/R, OUYA-Knopf = START).
  Disc 1 liegt auf `/sdcard/RE4-OUYA/disc0`, Speicherkarte und `core.log` daneben. Das Bild füllt
  den Schirm wie in der Haupt-App (Zeilen 56..391 des Spiels als 16:9).
- **Bauen und aufspielen:** `port/scripts/ouya-app.ps1` (Kern in WSL, App mit Gradle, unter der
  ADB-Sperre installieren, Disc kopieren, starten, Protokoll holen; `-SkipCore`, `-SkipDisc`,
  `-Seconds`). Ergebnis in `Desktop\RE4-OUYA-Probe\app` (`bericht.txt`, `logcat.txt`, `core.log`).
  Aufruf mit `powershell -ExecutionPolicy Bypass -File .\port\scripts\ouya-app.ps1`: Windows führt
  nicht signierte Skripte sonst nicht aus; der Schalter gilt nur für diesen Aufruf.
- **Von Hand in Android Studio** (seit 08.11.2026 baut der Projektinhaber selbst): erst
  `ouya-app.ps1 -PrepareOnly` (Kern in WSL bauen und nach `app\src\main\jniLibs\armeabi-v7a`
  legen; nur nötig, wenn sich am Kern etwas geändert hat), dann den Ordner `port\ouya` öffnen
  (NDK 23.2.8568313, CMake 3.22.1), Variante `debug` oder `release` wählen; beide sind mit dem
  Debug-Schlüssel des PCs signiert und lassen sich übereinander installieren. Der App-Teil ist in
  beiden mit `-O2` übersetzt, `release` ist deshalb kaum schneller.
- **Hürden von Android 4.1** (alle behoben): Bibliotheken der App werden nicht von selbst geladen
  (`c++_shared` zuerst); `dladdr` nennt keinen Ordner (Bibliotheksordner aus Java); `dlsym` sucht
  nur in der genannten Bibliothek (Kernprozess fragt auch `libre4_platform.so`); der Kernel vergibt
  Adressen von unten (Kernprozess startet sich ohne Adress-Zufall neu und hält die Bereiche unter
  0x83000000 frei, wie die Probe O1); kein `memfd` (`/dev/ashmem`); `PR_SET_PDEATHSIG` gilt je
  Thread (der Start-Thread bleibt bestehen); der Kernel bricht bei schief liegenden
  Mehrfach-Ladebefehlen ab (Compiler-Schalter `-arm-assume-misaligned-load-store`).
- **Compiler (Fund vom 07.11.2026):** der Compiler des NDK r23c (clang 12) kappt Kommazahlen beim
  Umwandeln in kleine Ganzzahlen (u8, s8, u16, s16) **nicht**, auch nicht mit
  `-fno-strict-float-cast-overflow`: 300 wird 44 statt 255. Der GameCube und der Compiler der
  Haupt-App (NDK r28c, clang 19) kappen. Folge auf der OUYA: das Titel-Logo blendete plötzlich aus,
  das Spielmenü verlor seinen Hintergrund. Seitdem baut `whole_build_android.sh --ouya` den Kern mit
  dem Compiler des NDK r28c, aber den Bauvorlagen und Bibliotheken des r23c (Android 4.1,
  libc++ 12); zusammengestellt einmal in `~/.cache/re4-ndk-ouya`. Geprüft am Maschinencode
  (`idSysMove02` vergleicht mit 255); auf der OUYA vom Projektinhaber zu bestätigen.
- **Bildfluss:** ein eigener Thread der App holt jedes fertige Bildpaket sofort aus dem
  gemeinsamen Speicher (der Kernprozess hat nur drei Plätze und wartete sonst auf den Renderer);
  von mehreren seit dem letzten Bildschirmbild gezeichneten Paketen wird nur das neueste gezeichnet,
  die älteren laufen ohne Zeichnen durch (`Skip`). Der Renderer behält höchstens 64 MB entpackte
  Texturen (`RE4_GX_TEXTURE_BUDGET_MB`; ein Film bringt 1,4 MB je Bild, die 256 MB der Haupt-App
  füllten den Speicher der OUYA).
- **App-Menü auf L3** (Wunsch des Projektinhabers, 07.11.2026: Inhalt Grafik und Komfort, im
  Aussehen der Haupt-App): Auflösung (62/75/100 %), Sichtweite (50/75/100 %, wirkt ab der nächsten
  Tür oder Szene; neue Kern-Nachricht `kSetViewDistance`), Farbberechnung (vereinfacht/genau),
  Potato-Schalter, automatisch zielen, immer rennen, weite Kamera. Das Spiel hält an, solange es
  offen ist. Texte aus dem Menü der Haupt-App mit allen Übersetzungen
  (`port/ouya/tools/menu_strings.py`), die fünf neuen auf Englisch und Deutsch.

**Erster Stand auf der OUYA (07.11.2026, Debug-Disc):** startet, Logos, Titel und Film laufen,
Spiel bis r100 ohne Absturz. Titel und Logos 30 Bilder/s. In r100 schafft das Spiel nur etwa 15
Bilder/s (der Kern rechnet 52 ms je Bild, davon 37 ms die Umrechnung von etwa 120.000 Eckpunkten),
der Bildschirm zeigt 8–9 Bilder/s. Beim Betreten eines Raums ein Stocken von bis zu 20 s
(vermutlich das Übersetzen der Shader, je etwa 120 ms). Der Film ruckelte stark (Ursache offen,
Texturspeicher als erster Verdacht).

**Filme und Shader (07.11.2026, gemessen mit dem neuen Protokoll der App: Zeit des Renderers je
Bildschirmbild, gebaute Shader, Auspacken und Hochladen der Texturen; `ouya-log.ps1` holt es):**

- **Die App lief unoptimiert:** Gradle baut die Debug-Fassung, deren C++-Teil ohne Optimierung
  (`-O0`); die Messungen mit `ouya-gx-render.ps1` waren optimiert. Ein Filmbild auszupacken kostete
  so etwa 23 ms je Textur, der Film lief mit 1 Bild/s. Jetzt `-O2` auch in der Debug-Fassung
  (`CMakeLists.txt`): dieselben 44 Texturen 60 statt 1006 ms.
- **Ausgelassene Bilder packen nichts mehr aus:** Texturen eines Bildpakets, das der Frameskip nur
  durchlaufen lässt, bleiben roh liegen und werden erst ausgepackt, wenn ein gezeigtes Bild sie
  braucht (bei Filmen nie).
- **Shader:** einer kostet die OUYA 150–300 ms. Beim Betreten eines Raums entstanden viele, die sich
  nur in Dingen unterschieden, die kein Schritt liest (Farbtausch-Tabellen, Konstanten-Auswahl) oder
  nur in der Nummer der Lichter: diese Teile sind jetzt aus dem Schlüssel (am PC geprüft: 30 echte
  Bilder unverändert, mit 2 Lichtern dieselben Pixel wie vorher, 26 statt 28 Shader). Jeder neue
  Shader schreibt ins Protokoll, worin sich sein Schlüssel vom nächsten unterscheidet.
- **Ergebnis im Eröffnungsfilm:** etwa 32 Bildschirmbilder/s, der Film in Echtzeit (161 Bilder in
  5,35 s, keines ausgelassen). Der Ton läuft im Film fast ohne Lücken; in r100 läuft er trocken,
  weil das Spiel dort langsamer als Echtzeit rechnet (Kern 52 ms je Bild).

**Spieltempo: die GX-Umrechnung wieder auf einem eigenen Thread (07.11.2026, Wunsch des
Projektinhabers: r100 schneller; die Autoszene lief dem Ton davon).** Die Kern-Probe (ohne Bild,
`ouya-probe.ps1 -Runs r100-schnell-gp`, neu: `-RemoteData /sdcard/RE4-OUYA` nimmt die Disc der App,
`-Env` weitere Schalter) maß den Spiel-Thread in r100 mit 41,6 ms je Bild (24 Bilder/s ohne Bremse;
am 21.10. mit dem eigenen Grafik-Thread 51): 40,6 % die Umrechnung der GX-Befehle, dazu ein Teil der
10,8 % Speicherkopien, 19,4 % Spiellogik, 3 % die Zustandsbrücke. Seit dem Abgleich mit master
(28.10.) lief die Umrechnung auf dem Spiel-Thread, nur die Punkte gingen an einen Helfer.

- **Grafik-Thread** (`runtime/gx_thread.cpp`, `RE4_GX_THREAD=1`, in der App an): der Bau vom
  21.10. auf master's Umrechnung neu aufgesetzt. Die Bytes des FIFO gehen über einen Ring an den
  Thread `re4-gp`, die Aufrufe des Ports dazwischen (VI, Markierungen, Listen, `re4_gx_still`)
  als Ereignisse an ihrer Stelle; die Punkt-Helfer arbeiten nun dem Grafik-Thread zu. Der
  Spiel-Thread holt ihn ein, bevor er ein Display-List-Ziel überschreibt, und bei jedem
  Bildwechsel; wartet ein Spiel-Thread, bekommt er, was die Grafik schon fertig hat, und ganz
  gewartet wird erst, wenn das Spiel sonst nichts zu tun hat (wie Prozessor und Grafikchip des
  GameCube). Ohne den Schalter bleibt alles wie in master.
- **Zustandsbrücke ohne Figuren** (`RE4_BRIDGE_MODELS=0`): die OUYA-App liest keine Schnappschüsse.
- **Geprüft (PC, WSL, i686 `-O2`):** `whole_build.sh` ohne und mit `RE4_GX_THREAD=1` vollständig
  bestanden (Fingerabdruck der Umrechnung, Kerntest, Kern im eigenen Prozess, Formatvergleich,
  Film); `whole_build.sh` prüft Laufzeit- und Kerntest jetzt immer auch mit dem Grafik-Thread. Die
  Tests nehmen Bildpakete erst ab, wenn der Thread aufgeholt hat.
- **Gemessen auf der OUYA (Probe, r100 ohne Bremse, Leon frei):** mit dem Grafik-Thread (noch mit
  dem Aufholen bei jedem Warten) 37,4 statt 24,0 Bilder/s; Spiel-Thread 18,7 ms je Bild, Grafik-
  Thread 16,5 ms daneben.

**Für später (Wünsche des Projektinhabers, 07.11.2026, „wenn alles läuft“):**

1. Die OUYA-App bleibt eine eigene APK, unabhängig von der Haupt-App, und bekommt einen eigenen
   Installer für Disc 1 und 2: Debug-Disc, dazu die Verkaufs-Discs US, EU und JP.
2. Alle Spiel-Fixes der Haupt-App auch in der OUYA-Fassung. Die Fixes im Spielkern kommen mit jedem
   Abgleich mit master; die der Haupt-App außerhalb des Kerns (GLES-3-Renderer, Java-Teil) müssen
   für den OUYA-Renderer und die OUYA-App einzeln nachgezogen werden.
3. Der Installer fragt auf der OUYA, ob die Spieldaten in den internen Speicher oder auf einen
   USB-Speicher kommen.

**Spieltempo 30 Bilder/s (07.11.2026, Wunsch des Projektinhabers: „stabile 30, egal was man
runterschrauben müsste“).** Mit dem Grafik-Thread kam das Spiel in der Autoszene und in r100 auf 27–28
Bilder/s, die Szene lief dem Ton um ein paar Sekunden davon; alle vier Kerne waren ausgelastet
(Spiel, Grafik-Thread, Punkt-Helfer, Renderer, Kopien). Schritte:

- **Keine zweite Kopie:** 8 statt 3 Plätze im gemeinsamen Speicher (`re4_core_ipc.h`), 10 statt 4
  Bildpuffer im Kern; die App lässt die Bildpakete in ihren Plätzen, bis der Renderer fertig ist (bisher
  kopierte sie jedes, in r100 2,5 MB). Der Test des Kerns im eigenen Prozess holt jetzt jedes fertige
  Paket ab (mit 8 Plätzen kam die Tiefenkarte sonst zu spät).
- **Punkte vorab angefordert** (`convertCompact`: die Elemente 6 Punkte voraus, `__builtin_prefetch`;
  Ergebnis unverändert), dazu probeweise zwei Punkt-Helfer (`RE4_GX_THREADS=2` über `settings.txt`):
  28–29 Bilder/s.
- **Frameskip im Kern** (`RE4_GX_CHUNK_DRAWLESS`, `re4ipc_set_drawless`): der Renderer zeigt in r100
  nur jedes dritte bis vierte Spielbild, der Kern rechnete aber jedes um (30–50 ms Rechenzeit je Bild).
  Jetzt meldet der Renderer aus seiner Zeit je gezeigtem Bild, das wievielte er braucht; die übrigen
  Bildpakete tragen Zustand, Texturen und Bildkopien, aber keine Zeichenbefehle und Punkte, der
  Renderer lässt sie nur durchlaufen. Nie bei offenem Unterbildschirm des Spiels, 0,8 s aus nach START,
  Y, X, Z und A ohne Zielen (Tasten, die einen Unterbildschirm öffnen können: sein Hintergrund ist eine
  Bildkopie), 3 s aus, wenn ein späteres Bild eine Kopie eines ausgelassenen liest (Selbstkontrolle
  `CopiesReadLater`, im Protokoll „copy checks failed“). PC: Laufzeittest für Bilder ohne Punkte.
- **Ergebnis auf der OUYA** (Autoszene und r100, 50 % Sicht): **29–30 Spielbilder/s** (meist 300 in
  10 s), der Kern hat je Bild noch etwa 7 ms Luft; der Bildschirm zeigt 9–14 Bilder/s; die
  Selbstkontrolle schlug in gut 4 Minuten zweimal an (welcher Effekt, noch offen).
- **Cheats im OUYA-Menü** (Wunsch des Projektinhabers, 07.11.2026: die grundlegenden und die Waffen,
  keine Spielfiguren und Extra-Spiele): wie die Cheat-Seite der Haupt-App, über den Spielkern
  (`runtime/cheats.cpp`, `re4ipc_set_cheats`, `re4ipc_cheat_action`): unendlich Leben, unendlich
  Munition, Unsichtbarkeit, One-Hit-Kill, automatische QTEs (Schalter, gemerkt, beim Start über
  `RE4_CHEATS`), Koffer L, +1.000.000 Ptas und die sechs Waffen der Haupt-App (Knöpfe, mit Antwort
  darunter). Texte aus der Haupt-App mit allen Übersetzungen.
- **Disc-Installer** (Wunsch des Projektinhabers, 07.11.2026, Punkte 1 und 3 der Liste oben;
  `OuyaInstaller.java`): erscheint beim Start, wenn noch keine Discs eingerichtet sind, oder über
  „Andere Discs importieren“ im Menü auf L3 (die App startet dann neu; „Zurück zum Spiel“ nimmt die
  bisherigen). Sucht Disc-Abbilder (ISO, GCM, RVZ) im internen Speicher und auf USB-Speichern (bis zwei
  Ordner tief), zeigt Disc und Fassung (Debug, US, EU, JP), fragt nach dem Ziel (intern oder ein
  USB-Speicher, mit freiem Platz) und richtet dort im Ordner der App (`Android/data/com.ast.cubeevil4.ouya/files`,
  wie die Haupt-App; Wunsch des Projektinhabers) `disc1` und `disc2` ein, wie die Haupt-App
  (Prüfung gegen die Code-Liste der Fassung, beide Discs derselben Fassung). Lesen, Prüfen und Entpacken
  mit den Klassen der Haupt-App (`com.ast.re4decomp.disc`, kopiert von
  `port/ouya/tools/sync_disc_import.py`, ohne das erst ab Android 4.4 vorhandene `StandardCharsets`),
  RVZ über deren C-Teil (zstd) als `libre4rvz.so`. Mit den EU-Discs bekommt das Spiel die Sprache der
  OUYA (`RE4_GAME_LANGUAGE`). Die Speicherkarte des bisherigen Ordners kommt mit, wenn am neuen Ort keine
  liegt. Gebaut und installiert; der Lauf des Installers auf der OUYA ist noch nicht
  getestet (intern ist dort zu wenig Platz frei: Abbild und Dateien brauchen knapp 3 GB).

**Abgleich mit master 0.99.2-rc (07.11.2026, Punkt 2 der Liste oben).** Die 7 neuen Commits
zusammengeführt: in die OUYA-Fassung kommen über den Kern das Eisentor von r224 mit den
Verkaufs-Discs (Patch 0216), Ashleys Rock-Reaktion wie in den Verkaufsfassungen (0217) und der
Item-Zufall (0218). Nur für die Haupt-App (nicht übernommen): Schärfefilter (GLES 3), Lebensanzeige
im Band beim Bildformat 4:3, Vibration im Controller, Export der Touch-Belegung, Texte der
Speicherkarten-Tasten; Totzone und Reichweite der Sticks wären für den OUYA-Controller möglich.
master belegt Bit 7 der Paket-Kennzeichen mit `RE4_GX_CHUNK_MOVIE`, `RE4_GX_CHUNK_DRAWLESS` liegt
seitdem auf Bit 8.

**Abgleich mit master 0.99.15 (14.11.2026, Wunsch des Projektinhabers).** 181 Commits zusammengeführt
(0.99.3 bis 0.99.15). Über den Kern kommen in die OUYA-Fassung alle Spiel-Fixes seither (Patches 0219 bis
0232, u. a. r100-Neustart, Gondel r227, Raum-IDs beim `.gci`-Import, Garrador r201, Krausers Bogen, Wesker und
Ada mit eigenen Waffen-Bewegungen) und der Absturz-Fix der Zeigerprüfung (`os_thread.cpp`: jeder lesbare
Abschnitt einer Bibliothek für sich; in die OUYA-eigene Fassung mit dem Weg für Android 4.1 übernommen).
- **Sichtweite:** master hat sie aus diesem Zweig übernommen (Patch 0223, `re4_core_set_view_distance`) und
  wirkt sofort statt erst an der nächsten Tür. Patch 0900 und die OUYA-eigene `view_distance.cpp` sind
  weg, Nachricht `kSetViewDistance` bleibt 41. `kSetDrawless` liegt jetzt auf 90 (master nutzt 42 für
  `kSetCpuSkip`, 43 bis 45 für Mausrad, Zufallsgegner, sanftere QTEs).
- **Neu im Menü auf L3** (Voreinstellungen wie bisher, sonst wie in der Haupt-App):
  - *Frame Skip Aus / Normal / Aggressiv* statt des Schalters: „Aggressiv“ ist master's Frame Skip des
    Spiels selbst (Patch 0227, `runtime/cpu_skip.cpp`): Hinkt das Spiel hinterher, lässt es höchstens
    jedes zweite Bild ganz aus (Trans und Render, also die Prozessorzeit, die auf der OUYA fehlt; die
    Spiellogik läuft weiter). Dazu weiter die Bilder ohne Zeichenbefehle (`RE4_GX_CHUNK_DRAWLESS`); deren
    Anteil richtet sich bei „Aggressiv“ nach dem gemessenen Abstand der Bilder statt nach 33 ms.
  - *Potato-Modus:* „Partikeleffekte“ Normal / Weniger / Keine und „Schatten & Licht“ (Bits 2 bis 4 von
    `runtime/potato.cpp`; Schatten kosteten am PC 12 bis 25 % der Grafikzeit, vor allem in Zwischensequenzen).
  - *Sanftere QTEs (Professional)*, voreingestellt an wie in der Haupt-App (Patch 0232); der Hilfetext ohne
    den Satz zum Touchscreen.
  - Überschrift „Cheats“ eigen (die Haupt-App sagt „Cheats & Mods“); Hinweis bei der Sichtweite: wirkt sofort.
- **Geprüft am PC (14.11.2026):** `whole_build.sh i686` mit und ohne Grafik-Thread (`RE4_GX_THREAD=0/1`):
  alle Laufzeit-, Kern- und Fernprozess-Tests ohne Fehler. Spielkern für Android 4.1 gebaut (0 Fehler,
  117 Bibliotheken), App gebaut (debug und release), Übersetzungsprüfung aller 11 Sprachen ohne Befund.
  Frame Skip des Spiels mit dem OUYA-Grafik-Thread, Debug-Disc: r100 und r101 je 3500 Bilder ohne und mit
  `RE4_CPU_SKIP_TEST=1` (jedes erlaubte Bild weg): Spielzustand Bild für Bild **gleich** (ohne die GX-Zählung);
  im echten Takt mit `RE4_CPU_SKIP_SLOW_DRAW=40` (der PC als langsamer Prozessor) 298 und 299 von 600 Bildern
  ausgelassen, kein Hänger.
- **Nicht geprüft:** alles auf der OUYA (der Projektinhaber baut selbst); ob „Aggressiv“ und „Schatten &
  Licht aus“ dort spürbar helfen, zeigt erst das Spielen (`ouya-log.ps1` holt die Zahlen).
- **Nicht übernommen (nur Haupt-App):** Vulkan, Bloom, HD-Texturen, 60 FPS / 120 Hz, dynamische Auflösung
  und Benchmark des GLES-3-Renderers, Touch, Maus, Sofortspeichern, ZIP-Export, Zufallsgegner; Totzone der
  Sticks (Java-Teil der Haupt-App) weiter möglich.

**Nach dem ersten Test auf der OUYA (14.11.2026, Rückmeldung des Projektinhabers).**
- *Frame Skip „Aggressiv“* lief auf der OUYA langsamer als „Normal“ (aber schneller als „Aus“). Das Log zeigt warum:
  die Grenze ist der Grafikchip (50 bis 65 ms je gezeigtem Bild im Dorf), nicht der Prozessor des Spiels; der Frame
  Skip des Spiels spart Prozessorzeit und lässt ganze Bilder weg, die Bilder ohne Zeichenbefehle halbieren den Rest
  noch einmal. Voreinstellung bleibt „Normal“.
- *Nebel (Patch 0901):* bei kürzerer Sichtweite verschwanden Häuser hinter der Sichtgrenze, der Nebel dort war aber
  noch dünn (im Dorf bei 35 %: Sichtgrenze 24 m, Nebel dort etwa 40 %), man sah den Boden, wo sie standen. Jetzt endet
  der Nebel, den der Grafikchip bekommt, an der Sichtgrenze (`re4_view_fog_dense`, nicht näher als 6 m: in den kurzen
  Nebeln zwischen zwei Schnitten einer Zwischensequenz lag er sonst bei 2,4 m und vernebelte die Figuren im Auto von
  r100). Am PC mit Debug-Disc geprüft (r100, r101 bei 100 % und 35 %, Bilder mit dem GLES-2-Renderer verglichen).
- *Name:* die App heißt **CubeEvil4-Potato** (Entscheidung des Projektinhabers, 14.11.2026; Paket bleibt
  `com.ast.cubeevil4.ouya`, damit Spielstände und Discs bleiben).
- *Menü auf L3 (Wünsche des Projektinhabers):* oben **Instant-Spielstand** (Speichern / Laden wie in der Haupt-App,
  `re4ipc_instant`); Farbberechnung mit zwei breiten Knöpfen; Potato-Modus mit vier Schaltern (Partikeleffekte als
  Schalter: aus = „Keine“); bei den Cheats neben „Automatische QTEs“ auch „Zufällige Gegenstände“ und „Extra-Spiele
  freischalten“ (mit Neustart des Spiels); **VERWALTUNG** statt DISCS: Spieldaten exportieren (.gci), exportieren (.zip,
  Format der Haupt-App: Speicherkarte und Instant-Spielstand), importieren (.gci, .zip, auch die der Haupt-App), „Alle
  Daten löschen“ (beim nächsten Start, vor dem Kern; `OuyaPlayerData`), dann „Andere Discs importieren“ über die ganze
  Breite; ganz unten **QUELLE** mit dem Link zu GitHub. Android 4.1 hat keinen Dateidialog: der Export schreibt in den
  Ordner `CubeEvil4-Potato` auf dem Laufwerk der Spieldaten, der Import listet die `.gci`- und `.zip`-Dateien dort und
  in den Download-Ordnern.
- *Voreinstellungen beim ersten Start:* Auflösung 75 %, Sichtweite 35 %, Farben vereinfacht, alle Potato-Effekte aus
  (auch Partikel und Schatten & Licht), Frame Skip „Normal“, sanftere QTEs an.
- Am PC gebaut (App debug, Übersetzungsprüfung aller 11 Sprachen ohne Befund); das Menü selbst ist auf der OUYA noch
  nicht geprüft.
- **Version 0.99-Ouya** (Entscheidung des Projektinhabers, 14.11.2026, nach seinem Test auf der OUYA: Menü, Instant-
  Spielstand, Nebel und Icon „klappt wunderbar“): `versionName '0.99-Ouya'`, `versionCode 2`. Das eigene OUYA-Bild
  (`drawable-xhdpi/ouya_icon.png`) bleibt nur lokal beim Projektinhaber (Capcom-Grafik; im Repository das alte).

**Verbesserungen 1 bis 4 (14./15.11.2026, Wunsch des Projektinhabers über die Hauptsitzung; Liste
`reports\ouya-verbesserungen-2026-11-14.md`).**
1. *Keine Sperre mehr nach Tastendrücken:* bisher zeichnete die App nach START, Y, X, Z und A ohne Zielen 0,8 s lang
   jedes Bild (im Dorf 50 bis 65 ms je Bild), auch nach Türen und Gegenständen ohne Untermenü. Jetzt hält der Spielkern
   selbst alle Bilder voll, sobald das Spiel ein Untermenü anfordert (`STA_SSCRN_REQUEST`, gesetzt von `SubScreenOpen`
   einige Bilder vor `STA_SUB_SCRN`; `core_bridge.cpp`, `gx_decode.cpp`). Die App zählt die Tasten nur noch; das Log zeigt
   je 10 s „presses of START/Y/X/Z/A (no hold)“, die Zeit der Sperre nach fehlgeschlagenen Kopie-Prüfungen und im
   Kern-Log „held with their draws for a sub screen“ und „GX: sub screen asked for / open / closed“. Am PC geprüft
   (`RE4_GX_DRAWLESS=3`, nur jedes dritte Bild mit Zeichenbefehlen, Debug-Disc r100): Koffer (Y), Karte (Z) und
   Optionen (START) sehen genauso aus wie mit vollem Zeichnen.
2. *Shader im Voraus bauen:* die Liste der gebauten Shader-Schlüssel kommt in `<Spieldaten>/shaders-gles2.keys` (alle
   10 s, wenn neue dazukamen); beim nächsten Start baut ein eigener Thread auf einem zweiten, geteilten GL-Kontext
   (1×1-Pbuffer, niedrigere Priorität) alle vor, während Logos, Titel und Ladezeiten laufen, und die Bildschirmbilder
   übergeben sie dem Renderer (`GxRenderer::BuildShared`, `Adopt`). Log: „shaders ahead: …“. Am PC
   (`gx_gl2_render` mit `RE4_GX2_AHEAD`, 30 Bilder r100/r101): im zweiten Lauf 0 statt 636 Shader beim Zeichnen gebaut,
   alle Bilder byte-gleich.
3. *Einfacheres Licht für die Umgebung:* als Messvariante gebaut (`RE4_GX2_LEVEL_LIGHT=1`, in `ouya-gx-render.ps1`
   `levellight`): Zeichenaufträge, die keine Figur sind (Besitzer-Markierung des Kerns mit `RE4_GX_OWNER_FIGURE`),
   bekommen ihr Licht einmal je Auftrag an seinem Ursprung, Figuren behalten es je Eckpunkt. Neue Testbilder mit
   Figuren-Markierung und den OUYA-Einstellungen (Sichtweite 35 %, Potato 27) in `~/re4-ouya/o2/frames-p099`.
   **Noch nicht auf der OUYA gemessen** (die Messung braucht das Gerät); erst danach wird es ein Schalter.
4. *Effekt-Kopien in halber Auflösung:* die Kopien mit dem 2×2-Filter von GX (Quellen der Unschärfen und Filter) nur
   noch mit einem Viertel der Pixel, der Filter entsprechend breiter (`GxOptions::softCopies`, in der App an).
   Display-, Tiefen- und Vollbild-Kopien bleiben. Am PC: 30 Bilder r100/r101, schlechtestes 43,6 dB PSNR gegen
   bisher, mit bloßem Auge kein Unterschied. Die Ersparnis auf der OUYA ist noch nicht gemessen.
- Die PC-Werkzeuge bauen wieder (master hat den Renderer der Haupt-App aufgeteilt: `gx_core.cpp`, `gx_renderer.cpp`,
  `tex_pack.cpp`, `etc2.cpp`); `gx_gl2_check` ohne Befund, Laufzeit- und Kerntests mit Grafik-Thread ohne Fehler,
  Spielkern für Android 4.1 und App gebaut.
- **Messung auf der OUYA (15.11.2026, `ouya-gx-render.ps1 -Interleave`, 30 neue Testbilder r100/r101 mit den
  Einstellungen des Projektinhabers):** Median je Bild heute Dorf 83,4 ms, Wald 75,3 ms; mit dem einfachen Licht der
  Umgebung 67,2 / 63,8 ms (etwa −19 % / −15 %); mit den halben Effekt-Kopien 81,5 / 74,1 ms (etwa −2 %); beides
  65,3 / 62,1 ms. Am PC sehen Figuren gleich aus, Boden und Bäume stellenweise etwas flacher.
- **Schalter „Detailliertes Licht“ im Potato-Modus** (Entscheidung des Projektinhabers, 15.11.2026: als neuer Schalter,
  voreingestellt schneller): aus (Voreinstellung) = Licht der Umgebung einmal je Zeichenauftrag
  (`GxOptions::levelLight`), an = je Eckpunkt wie bisher; wirkt sofort (neuer Renderer). Texte in 11 Sprachen.
- **SELECT** (15.11.2026, Wunsch des Projektinhabers): öffnet und schließt das Menü wie L3 (andere Controller; der
  OUYA-Controller hat keine SELECT-Taste).
- **RetroTouch** (15.11.2026, Wunsch des Projektinhabers): die Touch-Steuerung der Haupt-App (`libs/retrotouch.aar`,
  dieselbe Datei; keiner ihrer 76 Android-Aufrufe ist neuer als Android 4.1, Lint ohne `NewApi`) für die OUYA-APK auf
  einem Handy oder Tablet mit Android 4.x: nur sichtbar, wo Android einen Touchscreen meldet (die OUYA selbst hat
  keinen), nach der Einstellung „Touch-Steuerung“ Auto / Immer / Unterdrücken wie in der Haupt-App; Belegung,
  Layout (Name `cubeevil4`, wie in der Haupt-App), Editor und Button-Stil RE / GC wie dort, MENU öffnet das Menü;
  Festhalten von L/R und B. Abschnitt im Menü nur mit Touchscreen. `OuyaTouch`, `OuyaTouchControls`, `TouchStyle`,
  `TouchShowRule`. Gebaut; auf einem Touch-Gerät noch nicht getestet.
- **15.11.2026, Wünsche des Projektinhabers:** als Spiel gemeldet (`android:isGame`, `android:appCategory="game"`,
  dazu wie bisher `tv.ouya.intent.category.GAME`); Name **„CubeEvil4 Potato“** (ohne Bindestrich; der Export-Ordner
  heißt weiter `CubeEvil4-Potato`); **Spielsprache** mit den EU-Discs ganz unten im Menü (Gerätesprache, Englisch,
  Deutsch, Französisch, Spanisch, Italienisch; eine andere Sprache startet das Spiel nach Rückfrage neu,
  `re4ipc_restart_game`; gemerkt als `gameLanguage`, gilt auch beim nächsten Start); RetroTouch 1.0.0-beta.11 (die
  Datei aus 0.99.17; ebenfalls nichts Neueres als Android 4.1), Button-Stil RE (Symbole) voreingestellt.
  „Leistungskerne nutzen“ der Haupt-App ist auf der OUYA nicht nötig: der Tegra 3 hat vier gleiche Kerne (der
  fünfte Stromspar-Kern wird vom System selbst geschaltet), es gibt keine schnelleren, an die man binden könnte.
- **15.11.2026, nach Tests des Projektinhabers:** Installer zeigt nur noch Disc 1 je Fassung und Format als
  **„Disc bundle 1+2“** (Disc 2 derselben Fassung, gleiches Format, gleicher Ordner zuerst, kommt automatisch mit)
  oder „Disc 1 only“; geprüft werden ISO/GCM und RVZ (Disc-Kennung im RVZ-Kopf bei 0x58). „Andere Discs importieren“
  und „Alle Daten löschen“ starten die App über `OuyaRestart` (eigener Prozess, wartet bis der alte weg ist) neu statt
  über einen Wecker: auf der OUYA blieb man damit im Android-Menü, ab Android 10 darf ein Wecker kein Fenster öffnen.
  Breite Bildschirme (Retroid): `android.max_aspect`/`maxAspectRatio` 2.4, `resizeableActivity`, Vollbild mit
  ausgeblendeten Systemleisten (ab Android 4.4 dauerhaft) und ab Android 9 bis in die Kamera-Aussparung; vorher bekam
  die App für Android 4.1 höchstens das Seitenverhältnis 1,86 (graue Streifen). Auf den Geräten noch nicht geprüft.
- **Update-Knopf** (15.11.2026, Wunsch des Projektinhabers): links neben „Zurück zum Spiel“ (und der Version) wie in
  der Haupt-App: grün „Aktuell“ (aus) oder rot „Update“ (öffnet die Release-Seite auf GitHub; ohne Browser die
  Adresse als Hinweis). `OuyaUpdate` sucht in den 15 neuesten Releases die neueste OUYA-APK (`CubeEvil4-0.99-OUYA.apk`
  oder `CubeEvil4-Potato-1.0.apk`) und vergleicht ihre Versionsnummer mit der installierten; schaltet für Android 4.1
  TLS 1.2 ein. Ohne Antwort (kein Internet) bleibt die letzte Antwort stehen, anfangs „Aktuell“ (Wunsch des
  Projektinhabers). Neue Berechtigung `INTERNET`. Ob die OUYA GitHub mit ihren alten Zertifikaten erreicht, ist nicht
  geprüft; wenn nicht, bleibt „Aktuell“.

### 1.0.0 der Haupt-App übernommen (18.11.2026)

Wunsch des Projektinhabers (17.11.2026): aus 1.0.0 „Ruhiges Zielen“, „Kostüme“, die besseren Übersetzungen und
RetroTouch mit den neuen Tastenstilen; dazu für Tastatur, Maus und sehr alte Handys Spielen mit Tastatur und Maus,
„Vertikal umkehren“ und „Leistungskerne nutzen“. Nicht übernommen: zufällige Gegner, die neue Sichtweite „Weit“,
Echtzeit-Schatten (Grafik der Haupt-App), Zielen mit dem Mauszeiger, freie Tastenbelegung, dynamische Auflösung.

- **Abgleich:** `origin/release-candidate` (0939f61f) in `ouya-discarded` zusammengeführt (83ae7499). Konflikte:
  `re4_core_ipc.h` (Nachrichten 46–48 der Haupt-App neben der OUYA-Nummer 90) und `re4_gx_frame.h`: die Haupt-App
  vergibt die Grafik-Op 9 an `RE4_GX_OP_SHADOW`; die Kompakt-Formate der OUYA (`RE4_GX_OP_COMPACT_FORMAT`) haben
  jetzt 0x40. Ältere Mitschnitte im Kompaktformat passen damit nicht mehr (neu erzeugen mit
  `port/ouya/tools/compare_frames.sh`).
- **Nebel:** Patch 0901 entfällt. Die Haupt-App macht den Nebel der GPU seit 0.99.18 selbst an der Sichtgrenze dicht
  (Patch 0223, `re4_view_fog`), aber nur unter 50 %; die OUYA-App setzt `RE4_VIEW_DENSE=2` (bei jeder kürzeren
  Sichtweite dicht, wie 0901). Gleiches Verhalten, gleiche 6-m-Untergrenze.
- **Cheats:** „Ruhiges Zielen“ (Bit 31, Patch 0233) und „Kostüme“ Normal / Leons Jacke / Spezial (Bit 256 bzw.
  `leonJacket`, Patches 0235/0236; `RE4_LEON_JACKET` beim Start, danach `re4ipc_set_leon_jacket`) in der zweiten Reihe
  wie in der Haupt-App; Koffer und Geld stehen jetzt unter „Allgemein & Inventar“.
- **RetroTouch 1.0.0-beta.13** (aus der Haupt-App; geprüft gegen die API-Liste: keiner seiner 236 Bezüge auf Android
  ist neuer als Android 4.1): die vier Tastenstile RE, GC, PS2 und XBOX als Skins (`TouchStyle` aus der Haupt-App, ohne
  die Knöpfe R3, Zoom und die Ziel-/Messer-Sticks, die das OUYA-Layout nicht hat). Wer den alten GC-Stil hatte, bekommt
  den GC-Skin. Im Menü vier Knöpfe in einer Reihe.
- **Tastatur und Maus** (`OuyaKeyboard`, Belegung der Haupt-App ohne deren Tastenbelegungsseite): W A S D laufen
  (und zielen), Umschalt rennen, E Aktion, rechte Maustaste zielen, + links schießen, + R nachladen, C Messer, + links
  zustechen, Q Ashley, Tab Koffer, M Karte, Esc Optionen des Spiels, F1 das Menü (F1 und Esc schließen es auch), I J K L
  Kamera bzw. Zoom; Pfeiltasten, Enter und Rücktaste immer. Das Mausrad zoomt Zielfernrohr und Fernglas
  (`re4ipc_zoom`). Der Mauszeiger zielt nicht: Android hält ihn erst ab Android 8 für eine App fest. Eine rechte
  Maustaste, die Android als „Zurück“ meldet, zählt als rechte Maustaste. Hilfetext im Menü unter „Komfort“.
- **Vertikal umkehren** (Bit 0 der Ziel-Einstellung, die Option des Spiels selbst, gilt für Controller, Tastatur und
  Touch) und **Leistungskerne nutzen** (`re4ipc_set_fast_cores`: Spiel- und GX-Thread auf die schnellen Kerne; der
  GL-Thread der App mit `re4_cpu_info.h` ebenso, Leistungshinweis ab Android 13). Beide aus voreingestellt; auf der
  OUYA bewirken die Leistungskerne nichts (vier gleiche Kerne).
- Texte: `menu_strings.py` holt die neuen Schlüssel der Haupt-App, `menu_strings_management.json` hat die zwei neuen
  OUYA-Hilfetexte in 11 Sprachen; `check_translations.py` ohne Befund.

- **Geprüft (18.11.2026, PC):** Kern für Android 4.1 ohne Fehler (nur das bekannte `__cxa_thread_atexit_impl` der
  C++-Bibliothek fehlt in API 16); App mit Gradle gebaut, Lint ohne `NewApi`; `check.sh` alle Szenen bestanden, die
  Grafik übersetzt für Android 4.1; `re4_host --runtime-test` 0 Fehler; `compare_frames.sh` (r100 und r101 mit dem
  neuen Kompaktformat 0x40) direkt, genau und wie auf dem Tegra 3 je 0 abweichende Bilder. Auf der OUYA, mit Tastatur
  und Maus und auf einem Touch-Gerät noch nicht getestet.

### 1.1.0 der Haupt-App übernommen (22.11.2026, nur lokal bis zum 1.1.0-Release)

Wunsch des Projektinhabers (22.11.2026): die Gruppen 1 bis 3 aus 1.1.0 schon jetzt, aber nicht online vor dem
Release von 1.1.0. Der lokale `master` von RE4-Fixed (f0cd8d0e) ist zusammengeführt (51255e67); die Commits von
`ouya-potatomode` bleiben bis dahin auf dem PC.

- Konflikte: `kSetDrawless 90` neben den neuen Nachrichten 49–53; `RE4_GX_CHUNK_DRAWLESS` von `1u << 8` (jetzt
  `RE4_GX_CHUNK_PHOTO`) auf `1u << 16`; die Bildschirm-Bits mit `NOHUD` und dem eigenen Bit 0x100 der OUYA; der
  CMake-Block für Android 4.x neben PGO; `port/LICENSE` aus master.
- **Gruppe 1, Fehler des Spiels** (kommt mit dem Kern): Schießstand wie im fertigen Spiel (Patches 0246–0248), r333 mit
  EU-Discs. Ebenso Heap 4 größer (Patch 0245; die 48 MB MEM1 sind ohnehin reserviert, belegt wird nur, was ein Raum
  braucht).
- **Gruppe 2:** „Intro überspringen“ neben „Vertikal umkehren“ (`RE4_SKIP_INTRO` beim Start, Patch 0242); Ashley
  aufholen (zweimal schnell drücken oder 2 s halten, `ashley_catchup.cpp`, ohne Schalter) mit Hilfetext; die Cheats
  „Munition stapeln“ (Standard/250/500/999, Bits 21..22 der Ziel-Einstellung, Patch 0254) und „Munition auffüllen“
  (Aktion 10) unter Koffer und Geld.
- **Gruppe 3:** „Nachladen ohne Zielen“ (Tastatur-R ohne rechte Maustaste, `re4ipc_quick_reload`, Patch 0241) unter
  „Tastatur und Maus“; die Maus in Titel-, Schwierigkeits- und Optionsmenü (Patch 0239): Android zeigt auf der OUYA
  seinen eigenen Mauszeiger, seine Stelle über der 16:9-Fläche geht an `re4ipc_mouse_menu`, ein Linksklick wählt; nur
  solange der Kern „Menü“ meldet (Bit 4 seines Rumble-Worts), damit ein Klick beim Schießen kein Menü auslöst.
- Nicht übernommen (Entscheidung des Projektinhabers): Lebensbalken, Fotomodus, „Mehr Gegner“, Hochskalierer, Vulkan,
  120 Hz, Gyro, Shader beim Start, das neue Menü-Design. Sie sind im Kern aus und werden von der OUYA-App nie
  eingeschaltet.

- **Geprüft (22.11.2026, PC):** Kern für Android 4.1 ohne Fehler (47 Stubs wie erwartet); App mit Gradle gebaut, Lint
  ohne Fehler und ohne `NewApi`; `re4_host --runtime-test` 0 Fehler; `check.sh` alle Szenen bestanden, die Grafik
  übersetzt für Android 4.1; `compare_frames.sh` r100 und r101 direkt, genau und wie auf dem Tegra 3 je 0 abweichende
  Bilder. Dafür vergleicht `compare_frames.sh` jetzt mit `RE4_GX_MAKE_MIPS=0`: Die Grafik der Haupt-App macht seit 1.1.0
  Mipmaps für Raumtexturen ohne eigene, die OUYA-Grafik nicht (mit ihnen 28 von 30 Bildern anders). Die Referenz-Grafik
  am PC braucht seit 1.1.0 `gx_upscale.cpp`. Menütexte: `check_translations.py` ohne Befund. Auf der OUYA und mit
  echter Tastatur und Maus noch nicht getestet.

### 1.2.0-OUYA: aus der Haupt-App 1.1.7 übernommen (29.11.2026)

Auswahl des Projektinhabers (29.11.2026) aus den veröffentlichten Versionen 1.1.1 bis 1.1.7 (origin/master 9ccb28e7,
zusammengeführt a54a5931); die lokale 1.2.0-Arbeit der Haupt-App ist nicht dabei.

- **Mit dem Kern:** Händler-Absturz mit dem Spray-Stapel (Patch 0261), Krauser als Ersatzfigur (Zielen + X),
  „Gegenstände stapeln“ für Granaten, Kräuter, Mischungen, Sprays, Fisch und Eier (Patches 0257, 0260), der
  Koffer-Cheat gibt XL.
- **Kein Berserker auf der OUYA** (mehr Gegner): `RE4_BERSERKER=0` lässt seine Zeile im Schwierigkeitsmenü weg
  (`runtime/berserker.cpp`, nur dieser Schalter; die Haupt-App setzt ihn nicht).
- **Neue Schalter** (Bits der Ziel-Einstellung wie in der Haupt-App): Schnellfeuer (Bit 30, Patch 0263),
  Blutiger-Modus (Bit 23, Patch 0258), alle Waffen / alle Tunings beim Händler (Bits 6/7, Patch 0259).
- **Waffen-Schnellwechsel** (`runtime/quick_weapon.cpp`): Schalter und Granaten über `re4ipc_quick_weapon`
  (0x40000000 | an | 2), Steuerkreuz links/rechts und das Mausrad außerhalb des Zielfernrohrs macht der Kern, die
  Tasten 1–9 die App; die Anzeige `OuyaQuickWeaponLabel` (die `QuickWeaponLabel` der Haupt-App für Android 4.1) links
  neben der Lebensanzeige, alle 100 ms abgefragt.
- **Minikarte mit Schätzen und Items** (`ouya_app.cpp` `MinimapDraw`, die Zeichnung der Haupt-App mit GLES 2 nach
  dem Bild, `minimap_view.h` unverändert): Leons Ort und Richtung aus dem Zustandsabbild, das dafür jetzt nur Leon
  enthält (`RE4_BRIDGE_MODELS=player`, `runtime/core_bridge.cpp`; vorher keine Modelle), Raum-Umriss und Fundstücke
  über `re4ipc_room_outline` / `re4ipc_room_pickups`.
- **Menü in Unterseiten** wie die Haupt-App: Hauptseite mit Instant-Spielstand, fünf Seiten-Knöpfen (Anzeige,
  Performance, Steuerung, Cheats, Management), Spielsprache und Quelle; A, Zurück und Esc gehen eine Seite zurück,
  L3, START, SELECT, der OUYA-Knopf und F1 zum Spiel. Die Beschreibungen der Seiten und die Hilfe zum Schnellwechsel
  (ohne Touch und Tastenbelegung) sind eigene Texte in 11 Sprachen (`menu_strings_management.json`; `menu_strings.py`
  schreibt ein „&“ dort jetzt als `&amp;`).

- **Geprüft (29.11.2026, PC):** Kern für Android 4.1 ohne Fehler (47 Stubs wie erwartet); App mit Gradle gebaut, Lint
  ohne Fehler und ohne `NewApi`; die 211 Android-Funktionen der App-Bibliothek gibt es alle in API 16;
  `re4_host --runtime-test` 0 Fehler; `check.sh` alle Szenen bestanden; `compare_frames.sh` r100 und r101 direkt, genau
  und wie auf dem Tegra 3 je 0 abweichende Bilder; Menütexte ohne Befund. Nicht geprüft: auf der OUYA (Minikarte,
  Waffenanzeige, Unterseiten mit dem Controller, Berserker-Zeile fehlt), mit echter Tastatur (1–9, Mausrad).

### 1.2.5-OUYA: aus der Haupt-App 1.2.4 übernommen (03.12.2026)

Auswahl des Projektinhabers (03.12.2026, Gruppen 1 bis 4) aus 1.1.8 bis 1.2.4 (origin/master d2a6f8ac, zusammengeführt
acf00048; Konflikt nur in `berserker.cpp`: das Ausblenden der japanischen Zeile vor dem `RE4_BERSERKER=0` der OUYA).

- **Mit dem Kern:** „Schatten & Licht“ aus lässt die Lichtmuster der Räume (Patch 0266; r317, Krausers Messerkampf und
  die Insel waren auf der OUYA, wo der Schalter voreingestellt aus ist, fast schwarz), Waffen-Schnellwechsel nur im
  Spiel und mit Schaft und Zielfernrohr, r101-Glocke beim Instant-Spielstand (0270), 0268/0269, der Schalldämpfer
  bleibt bei Leon und ist leise (0273, 0274).
- **AUDIO** (Wunsch eines Spielers): Musik und Effekte 0–100 % als Schieberegler (D-Pad links/rechts, auch das
  Steuerkreuz als Hat und der Stick), je eine Stummschaltung; `re4ipc_set_sound_volume` beim Start und bei jeder
  Änderung. Die Hauptseite hat jetzt sechs Seiten in drei Reihen.
- **Steuerung:** Zielhilfe (Laserstrahl, Laserpunkt, Fadenkreuz, aus; `re4ipc_set_laser_colour` Bits 4..7, Farbe
  bleibt das Rot des Spiels) und Ziel-Kurve (die Kurve aus `CoreInput.aimCurve` der Haupt-App in `sendPad`, mit dem
  Maßstab 100 der OUYA-App, solange L oder R gehalten wird und kein Spielmenü offen ist); Schnellfeuer in vier Stufen
  (Bits 30 und 19; ein „An“ aus 1.2.0-OUYA gilt als „Nur Schusswaffen“) neben der Messer-Parade (Bit 31).
- **Cheats:** „In den Koffer“ mit vier Auswahlfeldern (‹ / › wählen, die Mitte legt den Gegenstand in den Koffer;
  Aktion 0x100 + Gegenstand) statt der sechs Waffen-Knöpfe, „Heilung“ (Erste-Hilfe-Spray, Kräuter), „Genickbruch
  (HUNK)“ (`re4ipc_set_neck_break`).
- **QTEs per Tippen** (Wunsch des Projektinhabers, 03.12.2026; nur auf Geräten mit Touchscreen, die OUYA hat keinen):
  ein Finger, der neben den Touch-Knöpfen auf das Bild kommt, drückt die Tasten der eingeblendeten QTE wie in der
  Haupt-App (`CoreActivity.watchTap` / `CoreBridge.touchDown`): `OuyaActivity.qteTap` → `nativeQteTap` →
  `re4ipc_touch(-2, -2)` → `re4_core_touch` → `qte_touch.cpp re4_qte_tap`. Auch ein zweiter Finger zählt; nicht bei
  offenem App-Menü, Installer oder Touch-Editor. `OuyaTouchControls.onControl` wie in der Haupt-App (Blickzonen
  zählen nicht als Knopf). Der Kern ist unverändert.

- **Geprüft (03.12.2026, PC):** Kern für Android 4.1 ohne Fehler (47 Stubs wie erwartet); App mit Gradle gebaut, Lint
  ohne Fehler und ohne `NewApi`; die 211 Android-Funktionen der App-Bibliothek gibt es alle in API 16;
  `re4_host --runtime-test` 0 Fehler; `check.sh` alle Szenen bestanden; `compare_frames.sh` r100 und r101 je 0
  abweichende Bilder; Menütexte ohne Befund. Nicht geprüft: auf der OUYA und dem Retroid (Audio-Regler mit dem
  Steuerkreuz, die Auswahlfelder „In den Koffer“, Zielhilfe, Ziel-Kurve, Parade, QTEs per Tippen auf dem Retroid).

### 1.2.7-OUYA (04.12.2026; zuerst 1.2.6-OUYA genannt)

versionName 1.2.7-OUYA wie die Haupt-App 1.2.7 (Wunsch des Projektinhabers, 04.12.2026 abends), versionCode 7: als
1.2.6-OUYA gebaut, aber nie veröffentlicht (wie 1.3.0-OUYA → 1.2.5-OUYA mit versionCode 6).

**Waffen-Schnellwechsel im Boot.** Aus der Haupt-App 1.2.6 übernommen (2fdcb73d; Freigabe des Projektinhabers
04.12.2026 über den Koordinator), nur `port/whole/runtime/quick_weapon.cpp`; die Datei der OUYA war bis auf die
Zeilenenden gleich der der Haupt-App vor dem Fix. Der Schnellwechsel setzt Leons Routine auf ihren Anfang zurück
(`switchTask`); im Boot auf dem See stand er dabei auf, lief über das Wasser und kam nicht mehr ins Boot (das Boot
blieb im Fahrzustand 1/1, nur der Wartezustand 1/0 bietet das Einsteigen an; Nutzerbericht über den Projektinhaber).
Jetzt verweigert `allowed()` den Wechsel im Boot (`STA_PL_BOAT`, Routine 0xF) und geduckt in niedrigen Durchgängen
(Routine 0x11, dort stand er ebenso auf); Log „quick weapon: not now (in the boat or crouched in a low passage)“, das
Steuerkreuz bleibt dort beim Spiel.

**Dezenteres Fadenkreuz** (Wahl des Projektinhabers „Vorschlag A“, 04.12.2026 abends; gleiche Änderung wie die
Haupt-App 1.2.7 c7ee150d, `port/whole/runtime/laser_colour.cpp` unverändert übernommen, die Datei der OUYA war
gleich der der Haupt-App davor): die Zielhilfe „Crosshair“ (OUYA-Menü seit 1.2.5-OUYA) zeichnet statt des vollen Plus
vier kurze Striche mit offener Mitte und einem kleinen Punkt, 11 Einheiten breit, leicht durchsichtig, mit feinem
dunklem Rand, in der Laserfarbe; alle Kanten auf ganzen Bildpunkten (die OUYA zeichnet immer bei 1x).

- **Geprüft (04.12.2026, PC, Stand 3c6962be):** Kern für Android 4.1 ohne Fehler (114 Module, 47 Stubs wie erwartet);
  i686 `-O2` mit `whole_build.sh`: `--runtime-test` und `--core-test` 0 Fehler; Boot auf dem See (r10b, der Ablauf
  `qwboat` der Haupt-App: drei Anfragen, zwei Tipper auf die Lebensanzeige, zwei Mausrad-Rasten) 7-mal „not now“, kein
  Wechsel, Leon bleibt im Boot (Routine 0/15), der Stick fährt das Boot, das Steuerkreuz bleibt beim Spiel; geduckt
  (r107) bleibt er geduckt (0/17); zu Fuß (r100, `qw117`) 9 Wechsel und 1 „not now“, in denselben Frames wie die
  Haupt-App 1.2.6; App mit Gradle gebaut (versionCode 7, damals 1.2.6-OUYA), Lint ohne `NewApi` (einziger
  Fehler-Eintrag `ExpiredTargetSdkVersion`: targetSdk 16 mit Absicht), die 211 Android-Funktionen der App-Bibliothek
  gibt es alle in API 16; `check.sh` alle Szenen bestanden; `compare_frames.sh` r100 und r101 je 0 abweichende Bilder.
  Nicht geprüft: auf der OUYA und im Boot nach Del Lago.
- **Fadenkreuz geprüft (04.12.2026, PC, Stand 8c6b5d4d):** Kern für Android 4.1 ohne Fehler (47 Stubs + 1 Daten-Stub
  wie erwartet); i686 `-O2` mit `whole_build.sh`: `--runtime-test` und `--core-test` 0 Fehler (auch GP-Thread),
  Fern- und Filmtests bestanden; Bilder mit dem GLES-2-Renderer der OUYA (`gx_gl2_render`, kompakte Vertices wie die
  OUYA, 1x, als 720p-Bildschirm wie die App): r10b heller Himmel und r10c dunkler Fels, Rot und Gelb, gegen den
  Stand davor nur das Fadenkreuz anders (je 61 Bildpunkte in einem Feld von 13×13 um den Zielpunkt), Vergleichsbild
  `builds/workthread-1.2.7/crosshair/ouya-crosshair-compare.png` (ganze 720p-Bildschirme in `screens/ouya-*`).
  Renderer und App unverändert (kein Gradle-Lauf nötig). Nicht geprüft: auf der OUYA.

Changelog 1.2.7-OUYA (English, for testers; changes since 1.2.5-OUYA):

- Quick weapon switch: in the boat on the lake and while crouching through low passages, switching weapons no longer makes Leon stand up and leave the boat (he could not get back on); the switch is simply not available there.
- Aim sight "Crosshair": smaller and more subtle, with an open centre and a small dot, slightly see-through (still in the laser's colour).

### 1.2.8-OUYA (06.12.2026)

versionName 1.2.8-OUYA wie die Haupt-App 1.2.8, versionCode 8. Entscheidung des Projektinhabers (06.12.2026, über den
Koordinator): die Fixes aus der ersten Runde der Haupt-App 1.2.8 auch für die OUYA, die neuen Funktionen (Minikarte per
Taste, Granaten auf dem Steuerkreuz hoch/runter) nicht; wie immer kein Berserker, kein move-aim, keine Sprachpakete.
Nachtrag (Projektinhaber 06.12.2026): die Granaten auf dem Steuerkreuz hoch/runter doch auch für die OUYA, die
Minikarten-Taste nicht (die OUYA hat keine Tastenbelegung); versionCode bleibt 8.

**Cheat „Unsichtbarkeit“ und Wegbefehle, Patch 0275** (aus der Haupt-App b73aecab, die Patch-Datei unverändert; die
OUYA hat dieselben Patches 0001–0274 und den Cheat aus Patch 0204). Mit dem Cheat blieb in 3-3 (r206) der Anführer der
zweiten Welle stehen, die Kamerafahrt, die auf ihn wartet, endete nie, Ashley stand am Tor (Nutzerbericht 05.12.2026,
Haupt-App 1.2.5). Jetzt geht ein Ganado mit Wegbefehl auch mit dem Cheat zu seinem Punkt; Entdecken und Angreifen
bleiben aus. Beschreibung und Prüfung in der Status-Datei der Haupt-App (Abschnitt 1.2.8, Punkt 1).

**Waffen-Schnellwechsel: eine Granatenart je Halt** (aus der Haupt-App 3f3723f0, nur
`port/whole/runtime/quick_weapon.cpp`; die Datei der OUYA war bis auf die Zeilenenden gleich der der Haupt-App vor dem
Fix). Mit „Grenades in the cycle“ war jede Granate (jeder Stapel) ein eigener Halt, ein Wechsel konnte auf dieselbe Art
gehen; jetzt hält jede Art einmal, an der Stelle ihrer ersten Zelle (oder der Zelle in der Hand). Der zweite Teil des
Fixes (die Anfrage -1 „Previous weapon“ wurde für die Schalter des Menüs gehalten) betrifft nur belegte Tasten der
Haupt-App; die OUYA schickt -1 nicht (Steuerkreuz im Kern, Zifferntasten 101–109), die geänderte Reihenfolge schadet ihr
nicht.

**Spielmenü schließt mit seiner Taste** (Haupt-App fcef0d89): keine Änderung nötig. Die Haupt-App nimmt in den Menüs des
Spiels die Standardbelegung statt der Belegung des Spielers, darum schloss die Karte auf L3 dort nicht mit L3. Die OUYA
hat keine Tastenbelegung: Controller (R1 = Z Karte, Y Koffer, START/Systemknopf Optionen) und Tastatur (M = Z, Tab = Y,
Esc = START, `OuyaKeyboard.buttons`) geben überall dieselben GameCube-Tasten, im Spiel wie in seinen Menüs; L3/SELECT und
F1 öffnen und schließen das App-Menü.

**Zielfernrohr und Fernglas scharf, Patch 0276** (aus der Haupt-App aa694762; Patch-Datei und `runtime/dof.cpp`
unverändert, die Datei der OUYA war gleich der der Haupt-App davor). Anlass: Bericht des Projektinhabers zur Haupt-App
(„Mit aktivem DoF Static wird im Zielfernrohr alles weichgezeichnet“). Die OUYA hat weder „Static“ noch einen
Tiefenschärfe-Schalter, aber die Ursache liegt im Kern: Zielfernrohr und Fernglas bitten jedes Bild um die ferne
Unschärfe des Spiels (Stufe 0, wenn der Zoom steht), und Filter01 legt dann das Bild in halber Größe viermal über alles.
Die OUYA-App schaltet die Tiefenschärfe des Spiels nie ab (`re4_core_set_dof` bleibt beim Standard an), darum war der Blick
durchs Zielfernrohr auch auf der OUYA immer verwaschen. Jetzt fällt diese Anfrage beim Blick durch Zielfernrohr oder
Fernglas weg; die Unschärfe beim Zoomen bleibt. Nebenbei spart das im Zielfernrohr je Bild eine EFB-Kopie und vier
bildschirmfüllende Flächen.

**Granaten auf dem Steuerkreuz hoch/runter** (Nachtrag des Projektinhabers; aus der Haupt-App ec176f88, a784f40f und
04de9335). Kern: `runtime/quick_weapon.cpp` byte-gleich mit der Haupt-App (Blob 24d6c0e5): eine zweite Liste aus Hand-,
Brand-, Blendgranate und Minenwerfer, jede Art einmal, nur was im Koffer liegt; mit Bit 16 gehen Steuerkreuz runter/hoch
(nur im Spiel, wo auch links/rechts wechseln dürfen) durch sie, links/rechts durch die übrigen Waffen (der Raketenwerfer
bleibt dort); die Antwort meldet die Liste mit 0x10000 in der Anzahl. `re4_core.h` und `re4_core_ipc.h` nur mit den
Kommentaren der Haupt-App (IPC-Form unverändert). OUYA-Menü (CONTROLS, Assists): aus dem Schalter „Grenades in the cycle“
wird die Auswahl „Grenades: Off / In the cycle / On D-pad up/down“ (`OuyaMenu.cycle`, Einstellung
`quickWeaponGrenadeMode` 0/1/2 wie in der Haupt-App; ohne sie gilt der alte Schalter `quickWeaponGrenades`: an = In the
cycle, aus = Off; Standard Off). `OuyaActivity.quickWeaponSend` schickt Bit 2 für „In the cycle“, Bit 16 für „On D-pad
up/down“; die Anzeige (`OuyaQuickWeaponLabel`) nimmt 0x10000 aus der Anzahl und zeigt dann wie die Haupt-App seit 04de9335
die Waffenpfeile ‹ › um 90° gedreht (`TurnedMark`) statt ▲ ▼. Texte `ingame_quick_grenades`, `ingame_grenades_cycle`,
`ingame_grenades_up_down` und der Hilfetext `ouya_quick_weapon_help` (dessen Granaten-Satz ist jetzt der der Haupt-App ohne
den Satz zu belegten Tasten) in allen 11 Sprachen aus der Haupt-App, eingetragen in
`port/ouya/tools/menu_strings_management.json` (die Kopie der Haupt-App-Texte in diesem Branch hat sie nicht);
`ingame_quick_weapon_grenades` fällt weg; `menu_strings.py` gibt die Dateien so wieder. „Next Grenade“ / „Previous
Grenade“ gibt es auf der OUYA nicht: keine Tastenbelegung, am Controller keine freie Taste, die Tastatur hat feste Tasten
(1–9, Mausrad). Die Tastatur-Pfeile kommen als Steuerkreuz (`OuyaKeyboard`), hoch/runter wechseln also auch dort.

- **Geprüft (06.12.2026, PC, Stand 70f3229d):** Kern für Android 4.1 ohne Fehler (47 Stubs + 1 Daten-Stub wie
  erwartet); i686 `-O2` mit `whole_build.sh`: `--runtime-test` und `--core-test` 0 Fehler (auch GP-Thread), Fern-,
  Format- und Filmtests bestanden; `check.sh` alle Szenen bestanden, der Renderer übersetzt für Android 4.1;
  `compare_frames.sh` r100 und r101 je 0 abweichende Bilder (direct, exact, tegra3). r206 (Debug-Start mit den drei
  Schlössern getroffen und Luis' Tod gesehen, Cheats des Nutzers mit Unsichtbarkeit, die Wellen per `RE4_TEST_EM_KILL`):
  der Anführer (em 0x11/8) läuft bei Bild 1680 von (14402 0 -11744) los nach (9837 0 -11857), wie in der Haupt-App ohne
  Cheat; die Szene endet, das Spiel geht bei Bild 2301 weiter nach r20d; 0 Abstürze. Schnellwechsel (r101, drei
  Handgranaten und zwei Brandgranaten einzeln in den Koffer, „Grenades in the cycle“): drei Halte, vorwärts Handgranate →
  Brandgranate → Handgun → Handgranate, rückwärts Handgun → Brandgranate → Handgranate. App-Code unverändert (nur
  versionCode und versionName). Nicht geprüft: auf der OUYA.
- **Zielfernrohr geprüft (06.12.2026, PC):** OUYA-Baum mit 0276, i686 `-O2`: `--runtime-test` und `--core-test`
  0 Fehler; Debug-Start r101, Gewehr, R gehalten, kompakte Vertices wie die OUYA, Bild des GLES-2-Renderers der OUYA
  (`gx_gl2_render`, Tegra-3-Pfad, 1x, als 720p-Bildschirm wie die App): mit `RE4_DOF_SCOPE_OLD=1` (wie bis 1.2.7)
  verwaschen, jetzt scharf (415 383 Bildpunkte anders); Bilder `builds/workthread-1.2.8/pictures/scope/ouya`
  (außerhalb des Repositorys). Nicht geprüft: auf der OUYA.
- **Granaten geprüft (06.12.2026, PC):** OUYA-Baum mit der neuen `quick_weapon.cpp`, i686 `-O2`: `--runtime-test` und
  `--core-test` 0 Fehler (auch GP-Thread), Fern-, Format- und Filmtests bestanden; `check.sh` alle Szenen bestanden;
  `compare_frames.sh` r100 und r101 je 0 abweichende Bilder (direct, exact, tegra3). Debug-Start r101, in den Koffer zwei
  Handgranaten-Stapel, Brand-, Blendgranate, Minenwerfer, Raketenwerfer; Steuerkreuz per Pad-Skript: „On D-pad up/down“
  runter Hand → Brand → Blend → Minenwerfer → Hand (1–4 of 4), hoch zurück auf den Minenwerfer, rechts/links nur Handgun ↔
  Rocket Launcher (of 2); „In the cycle“ rechts durch alle 6 (die zwei Stapel ein Halt), hoch/runter beim Spiel; „Off“
  Minenwerfer und Raketenwerfer unter den Waffen, keine Granaten, hoch/runter beim Spiel; Koffer offen und Pausemenü
  (START): hoch/runter beim Spiel, danach im Spiel wieder Wechsel; ohne Granaten und Minenwerfer „no grenade and no Mine
  Thrower in the case“; 0 Abstürze. Java der App übersetzt fehlerfrei (Hilfsprojekt außerhalb des Repositorys:
  `port/ouya/app/src/main` mit Robolectric, Android 13 statt 4.1, 1080p-Fernseher): die Menüzeile schaltet In the cycle →
  On D-pad up/down → Off → In the cycle, der alte Schalter „an“ wird „In the cycle“; die Anzeige über einem Bild des
  GLES-2-Renderers der OUYA (r101, Handgranate in der Hand, 720p). Bilder `builds/workthread-1.2.8/pictures/ouya`
  (außerhalb des Repositorys). Kern für Android 4.1 mit `ouya-app.ps1 -PrepareOnly` (Stand-Zeile in `kern-build.log`).
  Nicht geprüft: auf der OUYA, die Tastatur-Pfeile.

Changelog 1.2.8-OUYA (English, for testers; changes since 1.2.7-OUYA):

Fixed:

- Cheat "Invisibility": in chapter 3-3 (the hall where Leon covers Ashley from the balcony) the game no longer gets stuck in the camera scene after the second wave of enemies appears, with Ashley waiting at the gate. Their leader now walks to his place as he does without the cheat; other enemies that a story scene sends somewhere move with the cheat on as well. They still do not notice or attack Leon.
- Quick weapon switch with "Grenades in the cycle": every kind of grenade is one stop now, however many you carry. Before, every grenade (or stack) was a stop of its own, so a switch could land on the same kind of grenade again.
- Scope and binoculars: the view through the rifles' scope, the Rocket Launcher's and the binoculars is sharp now (until now it was soft all over); the short blur while you zoom stays.

New:

- Quick weapon switch: "Grenades" has a new choice, "On D-pad up/down". D-pad up and down then go through the hand, incendiary and flash grenades and the Mine Thrower (each kind once, only what is in the case); left and right go through the other weapons, the Rocket Launcher stays with them. The label shows arrows up and down for these switches, drawn like the weapons' arrows. In the game's menus up and down stay the game's.

Changed:

- Quick weapon switch: the switch "Grenades in the cycle" is now a choice "Grenades: Off / In the cycle / On D-pad up/down". Your setting is kept (on is "In the cycle", off is "Off"), Off stays the default.

### 1.2.9-OUYA (08.12.2026)

versionName 1.2.9-OUYA wie die Haupt-App 1.2.9, versionCode 9. Auftrag des Projektinhabers über den Koordinator
(08.12.2026, „Ja, OUYA auch“): die beiden Händler-Fixes und der Minenwerfer aus der Haupt-App 1.2.9, nur lokal; nicht
der Aufnahmemodus, keine Tastenbelegung, kein Berserker, kein move-aim, keine Sprachpakete.

- **Schnellwechsel nach dem Händler und Minenwerfer** (Haupt-App 0073f4ab): `runtime/quick_weapon.cpp` byte-gleich mit
  der Haupt-App (Blob 1645b562; vorher gleich 04de9335). `allowed()` sperrte bei `STA_INTO_SHOP`, das der Gruß des
  Händlers setzt und erst der nächste Raum löscht; nach jedem Händlerbesuch ging also kein Wechsel bis zur nächsten Tür
  (auch 1.2.8-OUYA). Der Laden selbst ist ein Unterbildschirm und bleibt gesperrt. Bei „On D-pad up/down“ ist der
  Minenwerfer jetzt eine Waffe (links/rechts), hoch/runter nur Hand-, Brand- und Blendgranate. `re4_core.h` nur der
  Kommentar aus 0073f4ab. Hilfetext `ouya_quick_weapon_help` in allen 11 Sprachen: der Satz zu „On D-pad up/down“ aus
  der Haupt-App (`menu_strings_management.json`, `menu_strings.py` erzeugt die Dateien).
- **Schnellspeichern nach dem Händler** (Haupt-App 33a1571c): `unsafePlace()` in `runtime/instant_game.cpp` ohne
  `STA_INTO_SHOP`; im offenen Laden sperrt weiter `pauseReady()`, Schnellladen war nie betroffen.

- **Geprüft (08.12.2026, PC, Stand 2f8045c0):** i686 `-O2`: `--runtime-test` und `--core-test` 0 Fehler; `check.sh`
  alle Szenen bestanden, der Renderer übersetzt für Android 4.1; `compare_frames.sh` r100 und r101 je 0 abweichende
  Bilder (direct, exact, tegra3); App mit Gradle gebaut, Lint ohne Fehler (nur der bekannte Hinweis zu targetSdk 16) und
  ohne `NewApi`; Menütexte in 10 Sprachen ohne Befund. Händler-Test (`port/build/shop129.sh`, nicht im Repository):
  Debug-Start r10f, Hand-, Brand-, Blendgranate, Minenwerfer und Raketenwerfer in den Koffer, `RE4_TEST_SHOP_OPEN`
  (Laden auf, mit B zu bei Bild 1071), danach Anfragen +1 / g+1 und Steuerkreuz rechts/runter/hoch: in allen drei
  Einstellungen Wechsel wie vor dem Laden (bis 1.2.8-OUYA „not now (… the shop …)“, Befund der Haupt-App am OUYA-Baum
  55dab7da). „Off“: rechts Handgun → Minenwerfer → Raketenwerfer (3 Waffen); „In the cycle“: 6 Halte mit den Granaten;
  „On D-pad up/down“: rechts Handgun 1/3 → Minenwerfer 2/3, runter Handgranate 1/3, hoch Blendgranate 3/3 (Granatenliste
  mit 3, ohne Minenwerfer). Schnellspeichern im offenen Laden abgelehnt (why 0x8), nach dem Laden gespeichert (0, why
  0x0) und 100 Bilder später geladen: r10f läuft wieder, Leon an derselben Stelle, 22 Gegner; 0 Abstürze.
  Nicht geprüft: auf der OUYA und dem Retroid.

### 1.2.10-OUYA (10.12.2026)

versionName 1.2.10-OUYA wie die Haupt-App 1.2.10, versionCode 10. Auftrag des Projektinhabers über den Koordinator
(10.12.2026, „Ja, OUYA auch“): die beiden Punkte der Haupt-App 1.2.10, nur lokal.

- **Einfache USB-Pads mit nummerierten Tasten** (Anlass: Haupt-App 50cd4b9f, ein PS2-Pad „ USB Gamepad “ 0810:0001
  schickt nur `KEYCODE_BUTTON_1..16`). Die OUYA-App hat anders als die Haupt-App keine eigene Tastenbelegung
  (`OuyaActivity.buttonOf`: die Tasten des OUYA-Controllers), so ein Pad tat auf der OUYA also überall nichts, nicht nur
  in den Menüs. Vorschlag an den Koordinator, Entscheidung des Projektinhabers („So einbauen“, 10.12.2026): eine feste
  Zuordnung nach den Plätzen eines PS2-Pads (die Belegung aus dem Bericht), `OuyaNumberedPad`: 3 Kreuz = O (GameCube
  A), 4 Quadrat = A (B), 2 Kreis = U (X), 1 Dreieck = Y, 8 R1 = R1 (Z), 5 L2 = L2 (L), 6 R2 = R2 (R), 10 Start = START,
  9 Select und 11 L3 = App-Menü; 7 L1, 12 R3 und 13..16 ohne Funktion. Die Taste wird am Eingang übersetzt
  (`OuyaActivity.dispatchKeyEvent`, `OuyaMenu.dispatchKeyEvent`, die Dialoge des Menüs), gilt also im Spiel, in seinen
  Menüs, im App-Menü (3 wählt, 4 zurück) und im Installer. Der OUYA-Controller und Pads mit A/B schicken diese Tasten
  nicht; für sie ändert sich nichts. Stick und Steuerkreuz (Achsen, Hut) gingen schon vorher.
- **Helligkeitsregler des Spiels** (Haupt-App 81cf3f91): die Option des Spiels (`Bg_brightness_set`, Summe des
  Kopierfilters 34..114, Mitte 64) vervielfachte jede Farbe der Bildschirmkopie und schnitt bei Weiß ab, wie eine
  Belichtung. `gx_gl2.cpp EfbCopy`: eine Bildschirmkopie abseits von 64 gibt dem Kopier-Shader eine negative Verstärkung,
  der rechnet 1 - (1 - c)^g (`CopyProgramFor`, Schlüssel-Bit 128); pow(0, g) bleibt außen vor (`step`), damit Weiß auch
  auf GPUs weiß bleibt, deren pow exp2(g · log2 x) ist. 64 nimmt den alten Weg, Texturkopien behalten die Verstärkung
  des GameCube. `gx_gl2_render`: `RE4_GX_TEST_BRIGHTNESS=N` wie `gx_chunk_render` der Haupt-App.

- **Geprüft (10.12.2026, PC):** `port/ouya/tests/OuyaNumberedPadTests.java` (Host-Java gegen android.jar): 39 Prüfungen
  bestanden (die 16 nummerierten Tasten, die Tasten des OUYA-Controllers, Steuerkreuz und Tastatur unverändert).
  Helligkeit mit dem GLES-2-Renderer der OUYA (`gx_gl2_render`, Tegra-3-Weg, Mesa) gegen 1.2.9-OUYA (734287e7 mit
  demselben Testschalter), r101, r100 und der dunkle r207 (Debug-Start, kompakte Vertices), Werte -30/0/+25/+50
  (Summe 34/64/89/114): bei 0 in allen 5 Bildern 0 Pixel anders; bei +50 bisher 3 457–5 903 rein weiße Pixel je
  Bild, jetzt 0–6; bei -30 die dunklen Teile wie bisher (Mittel 23,1 → 24,8 in r101). Bilder
  `builds\workthread-1.2.10\pictures\brightness\ouya` (r100/r101/r207-ouya.png, oben alt, unten neu).
  Nicht geprüft: auf der OUYA, dem Retroid und mit einem echten PS2-Pad.

### 1.3.0-OUYA (11.12.2026, zuerst 1.2.11-OUYA)

versionName 1.3.0-OUYA wie die Haupt-App 1.3.0, versionCode 11. Zuerst als 1.2.11-OUYA gebaut (nie veröffentlicht); umbenannt am 11.12.2026, weil die Haupt-App statt 1.2.11 die 1.3.0 wird (Projektinhaber über den Koordinator: „Ja, 1.3.0-OUYA“), Inhalt unverändert; die Erfolge der Haupt-App kamen am selben Tag dazu (19 von 20, siehe unten). Auftrag des Projektinhabers über den Koordinator
(11.12.2026, „Ja, OUYA auch“): aus der Haupt-App 1.3.0 (zuerst 1.2.11) zuerst nur der Mittelweg der Helligkeit (Blood Mist kam am selben Tag dazu, siehe unten); Minimap-Plätze und
das neue Bloom kommen nicht auf die OUYA (die OUYA hat kein Bloom, also auch keinen Ausgleich).

- **Helligkeit, Mittelweg auf der hellen Seite** (ein Tester zu 1.2.10: „a bit blurry look“, die Mitteltöne flacher;
  der Projektinhaber: „Mittelweg nur auf der hellen Seite“): `gx_gl2.cpp CopyProgramFor`, Schlüssel-Bit 128: über der
  Mitte (Summe > 64, g > 1) die Hälfte der 1.2.10-Kurve 1 - (1 - c)^g und die Hälfte der GameCube-Verstärkung,
  bei Weiß abgeschnitten, min(c · g, 1); unter der Mitte die 1.2.10-Kurve unverändert; 64 nimmt weiter den eigenen
  Weg. Dieselbe Formel wie die Haupt-App 1.3.0 (`kCopyFs bright`, g > 1).

- **Geprüft (11.12.2026, PC):** Renderer der OUYA (`gx_gl2_render`, Tegra-3-Weg, Mesa) gegen 1.2.10-OUYA (feb3498c),
  r101, r100 und r207 (Debug-Start, kompakte Vertices), Werte -30/0/+25/+50 (Summe 34/64/89/114): bei -30 und 0 in
  allen Bildern 0 Pixel anders. Über der Mitte liegt 1.3.0-OUYA zwischen 1.2.9 und 1.2.10 (Mittelwert r101 bei +50: 1.2.9
  76,7, 1.2.10 69,5, 1.3.0 73,1; Kontrast als Streuung der Helligkeit: 51,7 / 44,9 / 48,3), rein weiße Pixel bei +50
  weiter 0 (1.2.9: 3 457–3 643 je Bild). Bilder `builds\workthread-1.2.11\pictures\brightness\ouya`
  (r100/r101/r207-ouya.png, Zeilen 1.2.9 / 1.2.10 / 1.3.0). Nicht geprüft: auf der OUYA.

**Infinite Launcher in der Untersuchungsansicht, Patch 0278** (Nachtrag 11.12.2026, Projektinhaber über den
Koordinator: „OUYA soll auch den Launcher-Fix bekommen“; aus der Haupt-App 382a8a41, die Patch-Datei unverändert, die
OUYA hat 0180 und 0199 schon). Ein Fehler des Prototyps in den Disc-Daten: `SS/item/idm06d.bin/.tpl` (Gegenstand
0x6D) ist auf der Prototyp-Disc ein älteres Modell, ein Schnelllader mit sechs Patronen (47974 Bytes, auch in
`RE4-OUYA-Daten`); auf allen Verkaufs-Discs ist es Byte für Byte `idm035`, der Raketenwerfer. Mit den Discs des
Debug-Builds liest die Untersuchungsansicht für 0x6D jetzt `idm035` und nimmt die `exam_info`-Zeile der Verkaufs-Discs
(5°, Teiler 2,5, Licht 2); Verkaufs-Discs unverändert. In 1.3.0-OUYA (versionCode 11).

- **Geprüft (11.12.2026, PC):** OUYA-Baum mit 0278, i686 `-O2`: `--runtime-test` und `--core-test` 0 Fehler,
  `check.sh` alle bestanden, `compare_frames` r100/r101 0 Bilder abweichend. Ablauf r10f, 0x6D per
  `RE4_TEST_CASE_PUT` in den Koffer, Koffer offen (`RE4_TEST_SSCRN_OPEN`), zweimal unten, A, unten, A
  („Examine“), Bild 500 nach frei, mit dem OUYA-Renderer gezeichnet: vorher (Prototyp-Disc, ohne 0278) liest das Spiel
  `idm06d` und zeigt den Schnelllader, nachher `idm035` und den Raketenwerfer, im Modell pixelgleich zur EU-Disc
  (Unterschiede nur Schrift und Kofferzeichen); EU-Disc vor und nach 0278 pixelgleich (liest weiter `idm06d`). Bild
  `builds\workthread-1.2.11\pictures\infinite-launcher-ouya\infinite-launcher-ouya.png` (vorher / nachher / EU).
  Nicht geprüft: auf der OUYA.

**Blood Mist** (Nachtrag 11.12.2026, Projektinhaber über den Koordinator: „nimm bei ouya auch den roten nebel als
feature dazu“; Vorlage Haupt-App 9904cc3a). Der Nebel des Spiels wird blutrot: Seite DISPLAY, Zeile „Blood Mist“ unter
der Farbberechnung, Aus (Standard) / Leicht / Stark, mit Hilfezeile; der Name bleibt in allen 11 Sprachen „Blood Mist“,
Werte und Hilfe aus der Haupt-App (`menu_strings_management.json`, `menu_strings.py`). `gx_gl2_shader.cpp`: im Nebelteil
die Formel der Haupt-App (die Nebelfarbe nach ihrer Helligkeit dunkel karminrot, höchstens 105, je dichter der Nebel an
der Stelle, desto mehr: `smoothstep(0.2, 0.85, fog)`), Stärke `uFog[1].w` (0,6 / 1). Anders als in der Haupt-App hängt
der Code an einem eigenen Schlüssel-Bit (`ShaderKey::fogTint`, nur Shader mit Nebel und nur wenn an): bei Aus entstehen
genau die bisherigen Shader, kein Befehl mehr auf der Tegra 3; Einschalten baut die Nebel-Shader einmal neu (kurzer
Ruck), Leicht und Stark teilen sie. `GxRenderer::SetFogTint` jederzeit (`nativeBloodMist`, im nächsten Bild),
`RE4_GX_FOG_TINT=1|2` für die Werkzeuge. Kein Kern-Build nötig.

- **Geprüft (11.12.2026, PC):** `gx_gl2_check` neue Prüfung (Tegra-3-Weg, TEV in Stufen und in Anteilen): dichter
  weißer Nebel Aus 229, Leicht 148/109/115 (Anteile 148/110/115), Stark 94/30/39 (94/31/40), dünner Nebel 25 (26),
  wieder Aus 229, wie die Haupt-App (229, 148/109/115, 94/30/39, 25); alle übrigen Prüfungen bestanden. Bilder mit
  `gx_gl2_render` (Tegra-3-Weg) r100, r103, r10a (Debug-Start, kompakte Vertices): Aus gegen den Renderer vor Blood
  Mist (5ed81f63) in allen drei 0 Pixel anders, TEV in Anteilen und in Stufen; Leicht/Stark färben in r103 37 614 /
  38 916 und in r10a 26 212 / 27 523 Pixel (die Ferne), r100 (Blick zur Wand, kein dichter Nebel) 0. Zeit (Mesa, nur
  Anhalt): 20,1 ms ohne, 20,2 Aus, 20,3 Leicht, 19,7 Stark je Bild (im Rauschen). Übersetzungen: 11 Sprachen, je 252
  Texte, ok. Bild `builds\workthread-1.3.0\pictures\blood-mist-ouya\blood-mist-ouya.png`.
  Nicht geprüft: auf der OUYA (die Kosten auf der Tegra 3, wenn an), das Menü auf einem Gerät.

**Erfolge** (Nachtrag 11.12.2026, Projektinhaber über den Koordinator: „… und ebenso die Erfolge“, nach dem Commit der
Haupt-App 0268e07d). 19 der 20 Erfolge der Haupt-App: „Rot sehen“ / „Seeing Red“ (20, ein Kapitel im Berserker-Modus)
fehlt, die OUYA hat keinen Berserker-Modus. Anzeige „x / 19“, 20 weder als offener Eintrag noch im Zähler.

- **Kern** (Commit 90021c0c): aus 0268e07d unverändert: Patch 0279, `runtime/achievements.cpp`,
  `achievements_state.h`, `tests/achievements_test.cpp`, `whole_build.sh`, `CMakeLists.txt`, `coreproc.cpp` (IPC 59),
  `cheats.cpp`, `core_api.cpp`, `state_trace.cpp`; die vier Einfügungen in `re4_core.h`, `re4_core_client.h`,
  `re4_core_ipc.h`, `core_ipc_client.cpp` von Hand nach den Neck-Break-Zeilen (der Haupt-App-Kontext mit dem
  Aufnahmemodus fehlt der OUYA). Eine Abweichung: `achievements.cpp` sperrt mit einer pthread-Sperre statt `std::mutex`
  (`<mutex>` der NDK r23 baut mit den Spiel-Flags nicht, wie schon `ai.cpp` und `core_api.cpp`). Der Kern zählt 20 wie in der Haupt-App, die 20 kann auf der OUYA nie freiwerden
  (kein Berserker); die App blendet sie aus. Kern-Build nötig (neue Kernfunktion `re4_core_achievements`).
- **App** (`Achievements`, `AchievementIcon`, `AchievementOverlay`, `AchievementViews`, für Android 4.1):
  `nativeAchievements(op, arg)` / `nativeAchievementsState()` in `ouya_app.cpp` rufen `re4ipc_achievements`. Alle
  250 ms Abfrage op 0; ein Fenster nur, wenn Bit 0 (der Spieler spielt), die App vorn ist und weder das App-Menü, der
  Disc-Installer noch der Touch-Editor offen sind (Foto- und Aufnahmemodus gibt es auf der OUYA nicht); dann op 1 mit
  dem Schalter „Ton“. Eine 20 aus op 1 (nur nach einem Import möglich) wird ohne Fenster abgenommen. Fenster Stil B
  wie die Haupt-App: dunkles Band oben in der Mitte des 16:9-Bildes, Goldlinien, Droid Serif kursiv, Kelch links;
  0,35 s herein, 8 s, 0,35 s hinaus, einer nach dem anderen; Arabisch von rechts nach links (aus der Sprache, Android
  4.1 hat keine Layout-Richtung), Arabisch, Chinesisch, Hindi, Russisch in der Systemschrift. Kelch aus
  `<Spielordner>/disc1|disc0|disc2/files/ss/<Sprache>/ss_item.dat` (Archiv-Eintrag 1, Textur 110, Bilder 24 blau /
  25 rot, 66 × 48 C8), nur im Speicher, sonst ein gezeichneter.
- **Menü:** Hauptseite zwischen Instant-Spielstand und den Seiten ein Eintrag „Erfolge ›“ mit „x / 19 freigeschaltet ·
  Zuletzt: …“ und Balken; Listenseite (`OuyaMenu.ACHIEVEMENTS`) mit Übersicht, „Pop-ups“ und „Ton“ (beide an, in den
  Einstellungen der App), „Zurücksetzen…“ (rot, fragt vorher, Fokus auf „Abbrechen“), Gruppen, Fortschritt, Datum,
  gesperrte grau, geheime als „???“ mit Schloss; Zeilen mit dem Controller anwählbar. Cheat-Seite oben „Cheats an –
  Erfolge pausiert“ (Kern-Bit 1, Regel unten) bzw. die Markierung (Bit 2), zweimal je Sekunde neu.
- **Spieldaten:** Export (.zip) nimmt `achievements.json` mit (op 0 vorher, die Zähler geschrieben), der Import
  vereinigt (`Achievements.merge`: nichts geht verloren, das frühere Datum, je Zähler der größere; die 20 einer
  Haupt-App-Sicherung bleibt in der Datei) und lässt den Kern neu lesen (op 4); „Alle Daten löschen“ löscht die
  Datei. Texte `ingame_achievement*`, `ingame_achv_*`, `ingame_backup_*achievements*` der Haupt-App ohne 20 in
  `menu_strings_management.json`; die Rücksetz-Frage nennt 19; `ouya_wipe_text` nennt die Erfolge.
- **PC-Tests** (`app/src/test/.../AchievementsOuyaTest.java`, Robolectric wie die Haupt-App, nur am PC, nicht im
  APK; dafür `android.useAndroidX=true` in `gradle.properties`, die App selbst nutzt kein AndroidX): `gradlew
  testDebugUnitTest`. Bilder nur mit `RE4_ACHV_SHOTS` / `RE4_ACHV_MENU_SHOTS` / `RE4_ACHV_DISC`.

- **Geprüft (11.12.2026, PC):** Kern i686 `-O2`: `re4_achievements_test` 28 Prüfungen, 0 Fehler; `--runtime-test` und
  `--core-test` 0 Fehler; `check.sh` alle bestanden; `compare_frames` r100/r101 0 Bilder abweichend (direkt, exakt,
  Tegra 3). App: Gradle `assembleDebug` und Lint (NewApi 0); Übersetzungen 11 Sprachen, je 314 Texte, ok;
  `AchievementsOuyaTest` 9 Prüfungen bestanden, darunter der Ablauf (der Kern meldet 9 und 4, das Fenster fährt mit
  dem Ton ein, steht 8 s, fährt aus, dann 4; die 20 ohne Fenster; bei offenem Menü oder ohne Spielen wartet es; mit
  „Pop-ups“ aus ohne Fenster und ohne Ton), 19 statt 20, Import/Export/Löschen der Datei, der Kelch aus einem
  nachgebauten `ss_item.dat` in `disc0`. Bilder (Robolectric, nicht das Gerät): Fenster über einem Bild des
  OUYA-Renderers (r100, Tegra-3-Weg, 1280 × 720) in Englisch, Deutsch (rot, schwer), Arabisch, Russisch;
  Hauptseite, Listenseite, Cheat-Seite in Englisch, Deutsch, Arabisch: `builds\workthread-1.3.0\pictures\achievements-ouya`.
  Nicht geprüft: auf der OUYA (Schrift, Ablauf, Ton, Controller auf der Listenseite), mit echtem Spielverlauf.
- **Neue Cheat-Regel** (Nachtrag 11.12.2026 nachmittags, Projektinhaber über den Koordinator: „Erfolge sollen nur dann
  nicht gewertet werden …, wenn SPIELERCHEATS, WAFFENCHEATS oder ALLGEMEINES UND INVENTAR aktiv sind“, dazu „Steady Aim
  soll auch sperren“; Haupt-App 789b97d6 + eb3bd6d1). Es pausieren: Spieler (Gesundheit 1, Munition 2, Unsichtbar 512,
  Ein Treffer 4, Steady Aim Bit 31), der Ersatz-Spieler (7 << 5), auf der OUYA-Seite „In den Koffer“, „Gesundheit“,
  „Freischaltungen“ (Auto-QTE 8), „Stapelbar“, „Händler“; deren Einmal-Knöpfe markieren das Spiel. Nicht: die Kostüme
  (256, nur Optik) und „Gegner und Umgebung“ (Blutiger Modus, HUNKs Genickbruch); Zufällige Gegenstände (1024) zählen
  nicht mehr (gibt es auf der OUYA ohnehin nicht). Kern: `re4achv::kBlockingCheatBits` und `cheatsBlock` in
  `achievements_state.h`, `achievements_test.cpp` (41 Prüfungen) wie in der Haupt-App, `achievements.cpp` mit
  derselben Änderung und weiter der pthread-Sperre (Commit 8a3bbe35). App: keine Logik nötig, die Zeile „Cheats an –
  Erfolge pausiert“ folgt dem Kern-Bit 1; `ingame_achv_help` in 11 Sprachen aus eb3bd6d1, die Abschnitte mit den
  Seitenbeschriftungen der OUYA-Cheat-Seite benannt; `AchievementsOuyaTest.theCheatLineFollowsTheNewRule` liest die
  Maske aus `achievements_state.h`: Genickbruch allein keine Zeile, Steady Aim allein die Zeile.

### 1.3.2-OUYA (12.12.2026)

versionName 1.3.2-OUYA wie die Haupt-App 1.3.2, versionCode 12. Auftrag des Projektinhabers über den Koordinator
(12.12.2026, „bitte OUYA auch noch bauen mit diesen anpassungen“): die zehn Waffen-Erfolge der Haupt-App (21–30, je 50
Gegner mit Pistole, Punisher, Red9, Blacktail, Matilda, Killer7, Handcannon, Schrotflinte, Gewehr, TMP). Die
Lichtkorrekturen der Haupt-App 1.3.1 kommen nicht auf die OUYA (nicht beauftragt; die OUYA hat kein Bloom).

- **Kern** (Commit c92a7159): aus der Haupt-App d0b2d3b3 unverändert: Patch 0280 (`em.cpp` cDmgInfo::set leert das
  ungenutzte Byte, `pl_wep.cpp` PlWepHitCheck2 markiert Leons eigene Treffer mit der Waffe; Luis' Schüsse in r11c
  zählen nicht), `achievements_state.h` (30, zehn Zähler `w_handgun` … `w_tmp`), `tests/achievements_test.cpp`
  (55 Prüfungen), `achievements.cpp` mit derselben Änderung und weiter der pthread-Sperre. Kern-Build nötig.
- **App:** `Achievements.java` 30 im Kern, 29 auf der OUYA („Rot sehen“ bleibt weg), Gruppe „Waffen“ mit den zehn,
  „Urknall“ (Handcannon) mit dem roten Kelch, 17 Zähler; `def(id)` sucht jetzt nach der Nummer (die Liste springt von
  19 auf 21). Liste: die Gruppe „Waffen“ zwei nebeneinander wie in der Haupt-App (Layout B), gleich breit und hoch,
  rechts nach links gespiegelt, Texte ohne Zeilenbegrenzung; mit dem Controller hoch/runter und links/rechts. Die
  Frage von „Zurücksetzen…“ nennt die Zahl (`ingame_achv_reset_text` mit `%1$d`, die OUYA gibt 29). Texte
  `ingame_achv_group_weapons`, `ingame_achv_21`…`30` (+ `_text`) und `ingame_achv_reset_text` in 11 Sprachen aus der
  Haupt-App 9e8f8ae0.
- **Geprüft (12.12.2026, PC):** siehe Bericht an den Koordinator; Bilder in
  `builds\workthread-1.3.0\pictures\achievements-ouya-1.3.2`. Nicht geprüft: auf der OUYA, mit echtem Spielverlauf
  (50 Gegner mit einer Waffe).

### 1.3.4-OUYA (14.12.2026)

versionName 1.3.4-OUYA wie die Haupt-App 1.3.4, versionCode 13 (die OUYA lässt 1.3.3 aus: die breite Türen-Ansicht
der Haupt-App kommt nicht, Entscheidung des Projektinhabers). Auftrag des Projektinhabers über den Koordinator
(14.12.2026, „übernimm diese anpassungen aber auch gleich für ouya im ouya-subthread“), aus der Haupt-App f5dc88db und
4ba9c9b3 (7eded0b7, Version und Releasetext der Haupt-App, nicht übernommen).

- **Patch 0281** (Commit 47437c7f, `src/st2/r22c.cpp`, „a bug of the prototype“, byte-gleich zur Haupt-App, Blob
  5b4fe4ee): Kronkorken, die man schon hat, bleiben während eines Besuchs der Schießbude im Koffer und kommen nicht
  doppelt; während einer Runde ist die Doppeltür abgeschlossen; auf den Verkaufs-Discs fragt A an der Tür „Quit target
  practice?“ (Ja beendet die Runde ohne Wertung und Kronkorken), auf der Debug-Disc beendet A dort die Runde sofort
  (Wahl des Projektinhabers). Kern-Build nötig.
- **Minikarte:** versteckte Gegenstände (geschlossene Truhen, heile Kisten und Fässer, Gegner) als kleine braune
  Kisten mit goldenem oder blauem Punkt statt dünner Ringe, nur aus Dreiecken (auf jeder GPU gleich, auch bei
  1-Pixel-Linien der Tegra 3). Nur `re4mm::PickupDots` in der 1.2.10-Kopie von `minimap_view.h` (Diff der Haupt-App
  f5dc88db, die Plätze und Größen der Haupt-App kommen nicht mit); `ouya_app.cpp` unverändert (dieselbe Reihenfolge
  wie die Haupt-App: Kreis, Umriss, Gegenstände, Pfeil). Hilfetext `ingame_minimap_pickups_help` in 11 Sprachen.
- **Neues App-Symbol** (Wunsch des Projektinhabers, 14.12.2026, wie die Haupt-App 1.3.4 nach der Play-Warnung „Identitätsdiebstahl“): `drawable-nodpi/icon.png` ist jetzt der dunkle Würfel auf altem Pergament (1:1 die Datei der Haupt-App `icon_cubeevil4.png`, 512×512); auch das Symbol vor „CubeEvil4 Potato Options“ im Menü. Die OUYA-Kachel `ouya_icon.png` ist lokal getauscht, bleibt aber wie bisher nur lokal (Capcom-Bild, skip-worktree).
- **Menüfarben in den Sepiatönen des neuen Symbols** (Wunsch des Projektinhabers, 14.12.2026, Variante 2 wie die Haupt-App): GOLD #d7bc7d → #e4b882 und ACTIVE #45432e → #583c28 in `OuyaMenu` und `OuyaInstaller`, der Fortschrittsbalken der Erfolge (`AchievementViews.FILL`, in der Haupt-App `CoreMenu.GOLD`) ebenso. Die OUYA hat keinen `FocusLook` (ihr Fokus ist der weiße Rahmen) und keinen `BenchmarkFlow`; Grün/Rot, fertiger Balken #c9a85e, Erfolgs-Meldung, Pokal, Minikarte, Touch-Rahmen und Grundfarben unverändert. Bildtest `menuAsPictures` zeigt dazu die Grafik-Seite mit Fokus, gedrücktem und ausgewählten Knöpfen.
- **Menüfarben wieder wie 1.3.3** (Wunsch des Projektinhabers, 15.12.2026, wie die Haupt-App 1.3.5): die Werte von 441a16bf zurück, GOLD #d7bc7d und ACTIVE #45432e in `OuyaMenu` und `OuyaInstaller`, `AchievementViews.FILL` #d7bc7d; die Sepia gab es also nur in 1.3.4-OUYA. Die ausgegrauten Knöpfe (5799817d) bleiben. Kommt mit 1.3.5-OUYA (siehe dort, auch die Symbolwahl).
- **Knöpfe, die gerade nicht gehen** (Fund des Projektinhabers, 14.12.2026): ein abgeschalteter Knopf sieht wie ein normaler aus (Fläche und Rahmen wie unbenutzt, Text grau), nie mit Sepia-Fläche und Goldrahmen, auch wenn er ausgewählt ist (auf der OUYA betraf das „Schätze und Items“ bei ausgeschalteter Minikarte); der Controller überspringt ihn (`OuyaMenu.usable`, Android 4.1 würde ihn sonst fokussieren), im Disc-Import ebenso. „Speichern“ beim Instant-Spielstand war auf der OUYA schon richtig grau, wo der Kern kein Speichern erlaubt (Titelbild).
- **Geprüft:** siehe Bericht an den Koordinator; nicht geprüft: auf der OUYA selbst.

### 1.3.5-OUYA (16.12.2026)

versionName 1.3.5-OUYA, versionCode 14. Auftrag des Projektinhabers über den Koordinator (16.12.2026, „wenn auf ouya
der erfolg-tausch auch geht, nimm ihn dort auch vor“, „Yes, 1.3.5-OUYA“): die Menüfarben von 1.3.3 (ecdbeef2, siehe
1.3.4-OUYA) und der Erfolg „Limited Healing“ der Haupt-App (Branch `achv-limited-healing`) statt „Steady Hands“. Die
Symbolwahl kam am selben Tag dazu (Auftrag des Projektinhabers, 16.12.2026: „bitte ouya auch auf 1.3.5 heben … die icon
wahl wie auch aus der android version übernehmen und unter "management" platzieren“; Branch `ouya-135-iconchoice`,
Nummer bleibt vc 14); der Testzweig `ouya-icon-filter-test` gehört nicht dazu.

- **Kern** (Commit 29e09cb0, aus der Haupt-App 0ff3c18b unverändert, mit Versatz angewendet): Patch 0282
  (`item.cpp` `cItemMgr::use` meldet jeden verbrauchten Gegenstand, Ereignis 12), `achievements_state.h` (Id 31, 13
  stillgelegt, `kMaxId` 31, Heil-Byte), `tests/achievements_test.cpp` (75 Prüfungen), `state_trace.cpp`
  (`RE4_TEST_ITEM_USE` mit Liste), `achievements.cpp` mit derselben Änderung und weiter der pthread-Sperre. Gezählt
  werden Spray, grünes Kraut und alle Mischungen mit Grün, die Eier und der Schwarzbarsch, für Leon oder Ashley; die Zahl
  des Kapitels steht im Spielstand (GLOBAL_WK `pad_82ED[2]`), Continue und Laden nehmen sie mit dem Koffer zurück; ein
  drittes im Kapitel oder ein Kapitel mit sperrendem Cheat kostet den Erfolg. Kern-Build nötig.
- **App:** `Achievements.java` `COUNT` 31 (die höchste Nummer des Kerns), `RETIRED` 13 wird beim Lesen verworfen (also
  nie gezeigt, exportiert oder beim Import übernommen), Def 31 (Können, roter Kelch, nicht geheim) an der Stelle von 13;
  weiter 29 auf der OUYA (ohne 13 und „Rot sehen“, 20). Texte `ingame_achv_13*` raus, `ingame_achv_31*` neu in 11
  Sprachen (aus der Haupt-App, auch in `tools/menu_strings_management.json`; `menu_strings.py` ergibt genau diese
  Änderung). Test `limitedHealingTakesSteadyHandsPlace`.
- **Geprüft (16.12.2026, PC):** siehe Bericht an den Koordinator; Bilder in
  `builds\update-1.3.6\limited-healing\ouya`. Nicht geprüft: auf der OUYA selbst, das Story-Ende im Spiel.
- **„Couch Potato“ (32), nur OUYA** (Wahl des Projektinhabers 16.12.2026: „wir nehmen "couch potato" aber nicht 10
  stunden sondern 2 stunden“; damit wieder 30 auf der OUYA; die Haupt-App bleibt bei 30 ohne 32): 2 Stunden Spielzeit in
  einem Spiel. Gezählt wird die eigene Spielzeit des Spiels (`GetGameTime`, `main_sub.cpp`: die gespeicherte
  `play_time` und der laufende Teil seit `InitGameTime`/`SetGameTime`, echte Sekunden, die Zeit des Speichern-Bildschirms;
  Continue behält sie, Laden bringt die des Spielstands, die Zeit im App-Menü zählt nicht). Kern (f7fba93b, kein Patch):
  `re4_achv_frame` prüft einmal pro Sekunde (alle 60 Bilder) im Spiel ab 2:00:00; nie in einem markierten Spiel, und
  wie die Ereignisse nicht, solange ein sperrender Cheat seit Kapitelbeginn an war (`gTaint`; dann im nächsten Kapitel).
  `kMaxId` 32, `kCount` 31 (was der Kern kennt), Test 77 Prüfungen; PC-Schalter `RE4_TEST_PLAY_TIME="free+N:SEC"`.
  App: `COUNT` 32, `SHOWN` 30, Def 32 in „Besonderes“ nach 19 (normaler Kelch, nicht geheim, kein Zähler), Texte
  `ingame_achv_32*` in 11 Sprachen (nur OUYA, in `tools/menu_strings_management.json`), Tests
  `couchPotatoIsTheOuyasOwn`, Bildtest `couchPotatoAsPictures` (`RE4_ACHV_COUCH_SHOTS`). Ein Export zur Haupt-App
  verliert die 32 dort (sie kennt sie nicht). Geprüft am PC (Debug-Discs, r106): 7195 s gesetzt → nach wenigen
  Sekunden freigeschaltet, einmal; 7000 s → nichts; markiertes Spiel mit 7300 s → nichts. Kern für Android 4.1
  (android-16) 0 Fehler, 114 Module, 47 Stubs wie erwartet. Bilder in `builds\update-1.3.6\couch-potato-ouya`, OK
  des Projektinhabers 16.12.2026 („Couch Potato OK“, auch der Text). Nicht geprüft: auf der OUYA selbst, echte 2
  Stunden Spiel. Tester-Changelog 1.3.5-OUYA: New „Couch Potato“, Changed: mit ihm wieder 30 auf der OUYA.
- **App-Symbol wählbar** (wie die Haupt-App 1.3.5, `AppIcon`/`LauncherRestartActivity`): unten in MANAGEMENT „App
  icon“ mit den vier Bildern der Haupt-App in ihrer Reihenfolge (1 Silhouette, Standard; 2 Mann in Sepia; 3 Kettensäge;
  4 Dornen-Emblem; `res/values/app_icons.xml`, die Dateien `drawable-nodpi/icon_choice_*.webp` der Haupt-App unverändert,
  WebP mit Verlust ohne Transparenz, das liest Android 4.0 und neuer). Die vier Einträge `AppIcon1`–`AppIcon4`
  (activity-alias, genau einer an) tragen den Filter, den bis dahin `OuyaActivity` hatte (MAIN, LAUNCHER, OUYA-GAME):
  PLAY findet weiter genau ein Spiel, die App-Liste genau einen Eintrag. Die PLAY-Kachel ist eine pro App
  (`ouya_icon.png`) und bleibt für jedes Symbol dieselbe; sichtbar wird die Wahl in der App-Liste (Handy; auf der OUYA
  MAKE → SOFTWARE, falls sie dort das App-Symbol zeigt, am Gerät zu prüfen) und vor „CubeEvil4 Potato Options“. Das
  App-Symbol selbst (`android:icon`) ist Symbol 1; der Würfel `drawable-nodpi/icon.png` ist raus. Umschalten nur mit
  Neustart (`OuyaRestart`, jetzt in eigener Aufgabe mit `taskAffinity …restart`, für die anderen Neustarts unverändert):
  das Spiel endet, `OuyaAppIcon.switchTo` schaltet (der neue zuerst, `DONT_KILL_APP`), ab Android 5 gehen vorher die
  alten Aufgaben der App (`getAppTasks`, wie die Haupt-App: ab Android 7 schließt Android sonst das neu gestartete
  Spiel), dann startet das Spiel über den neuen Eintrag. Texte `ingame_app_icon`, `_number`, `_text` aus der Haupt-App
  und `ouya_app_icon_help` (eigener Text: App-Liste, PLAY-Kachel bleibt) in 11 Sprachen in
  `tools/menu_strings_management.json`, `ingame_cancel` neu in der Liste von `menu_strings.py`. Test `AppIconOuyaTest`
  (4). Auf Emulatoren mit der echten `OuyaAppIcon`/`OuyaRestart` und dem echten Manifest (Ersatz-Spiel, weil der Kern
  nur ARM kann; 16.12.2026): Android 4.1.2, 4.4.2 und 13 je genau ein Eintrag für PLAY (GAME) und die App-Liste vor und
  nach jedem Wechsel, das Spiel kommt über den neuen Eintrag zurück und bleibt vorn (10–12 s geprüft), ein erneuter
  Start bringt dieselbe Aufgabe, „Andere Discs importieren“ startet wie bisher; die App-Liste von 4.1 zeigt jedes der
  vier Bilder. Bilder in `builds\update-1.3.5\ouya-iconchoice` (mit Prüfliste für die OUYA,
  `checkliste-ouya-de-en.md`), OK des Projektinhabers 16.12.2026 („Pictures OK“, auch die Silhouette als neues
  Standard-Symbol). Nicht geprüft: auf der OUYA selbst (PLAY, MAKE → SOFTWARE, Neustart). Zeigt MAKE → SOFTWARE das
  App-Symbol nicht, Vorschlag: die Zeile nur auf der OUYA ausblenden, auf Handys behalten. Tester-Changelog 1.3.5-OUYA
  dazu: New: Management → App icon: pick one of four icons for the app list; the game restarts to switch (the OUYA's
  PLAY tile stays the same). Changed: the default app icon is now the red silhouette instead of the cube.

### 1.3.6-OUYA (19.12.2026)

Auftrag des Projektinhabers über den Koordinator (19.12.2026, „Ja beides übernehmen“: die Korrektur der Handkanone und
die Lasersichtbarkeit der Haupt-App 1.3.6, Branch `fix-136-waffe-laser`). Branch `ouya-136` auf 1.3.5-OUYA = db553b80,
Worktree `RE4-ouya136`, WSL `~/re4-136/ouya`. Nur lokal; Push und Tags nur auf Wort des Projektinhabers.
versionName 1.3.6-OUYA, versionCode 15 (Wort des Projektinhabers 19.12.2026: „Ja auf 1.3.6, ebenso dann OUYA“).

- **Kern: Patch 0283** (Commit der Haupt-App a0e8a082 per Cherry-Pick, Code byte-gleich: `re4_ppc.h`
  `re4_quantize_round`, `0283-skinning-round.patch`, `runtime_tests.cpp`; die Doku-Teile der Haupt-App nicht): `Sk1Loop`
  (Patch 0021) speichert die CPU-verformten Positionen und Normalen gerundet statt abgeschnitten; die Trommel der
  Handkanone zittert im Stand nicht mehr (Ursache und Prüfung in `whole-program-status.md`, Abschnitt 1.3.6). Die
  OUYA-eigenen Kernteile (`achievements_state.h`, `achievements.cpp`, `state_trace.cpp`, Host-Test) sind nicht berührt.
  Kern-Build nötig.
  - PC (i686 -O2, Debug-Discs), 1.3.5-OUYA gegen 0283, je Bild alle Zeichenaufträge Ecke für Ecke: Handkanone im Stand
    r100 (8 Bilder, 907 260 Ecken) und betäubter Gegner nah r103 (6 Bilder, 1 356 272 Ecken): alle Aufträge gleich,
    Ecken höchstens 1 Einheit je Achse verschoben (größte Strecke 1,732 = √3), 0 Abstürze; wie in der Haupt-App.
  - `whole_build.sh i686` (`RE4_OPT=2`): 0 Bauschritte fehlgeschlagen, `runtime-test: 0 failed` (mit der neuen
    Rundungsprüfung), `core-test: 0 failed`, Erfolge 77 Prüfungen, Fernprozess-, Film-, libc++- und Werkzeugprüfungen ok.
  - Nicht geprüft: auf der OUYA selbst.
- **Gewehr bei 60 FPS** (Haupt-App 79ea7c0c): nicht übernommen. Die Korrektur sitzt in `GxCore::BlendDraw`, dem
  Zwischenbild der 60 FPS; die OUYA hat keine 60 FPS (ihr Renderer `gx_gl2.cpp` zeigt nur die Bilder des Spiels).
- **Lasersichtbarkeit Normal / Stark** (Haupt-App 53b03054 und f96162e1; Kern byte-gleich: `0284-laser-visibility.patch`,
  `runtime/laser_colour.cpp`). „Stark“ mit den Werten von „Sehr stark“ (Projektinhaber 19.12.2026: „statt "Stark" nur
  "Sehr Stark" … Im Menu soll es aber nur "Normal" und "Stark" heißen“): der Strahl des Spieler-Visiers mit
  Linienbreite 18 (drei Pixel des Spielbilds) und bis zum Ende hell, der Punkt dreimal so groß und voll hell. Port-Funktion,
  Kern-Build nötig.
  - App: Steuerung → Komfort-Steuerung, neue Zeile „Laser visibility · Normal/Strong“ unter „Aim sight“, seit dem
    Wunsch des Projektinhabers vom 19.12.2026 („beides ja“) über die ganze Breite wie in der Haupt-App (der Knopf
    allein in seiner Zeile; `LaserOuyaTest` prüft Breite und den Weg des Controller-Fokus) (Pref
    `laserVisibility`, int), mitgeschickt in `OuyaMenu.laser` in Bit 8 (über den Fernprozess `kSetLaserColour` zum Kern,
    der den ganzen Wert nimmt). Die Zeile leuchtet nur bei „Stark“ mit Zielhilfe Laserstrahl oder Laserpunkt; die OUYA
    hat keine Farbwahl (Rot wie im Spiel). Texte in 11 Sprachen über `menu_strings_management.json` und
    `menu_strings.py` (die Texte der Haupt-App). Log von `ouya_app.cpp` nennt Zielhilfe und Sichtbarkeit.
    Test `LaserOuyaTest` (Bit 8, Leuchten, Bilder mit `RE4_LASER_SHOTS`). Bilder für den Projektinhaber
    `builds\update-1.3.6\ouya\menue\` (de, en; freigegeben 19.12.2026 mit „1. Ja.“, Namen Normal / Stark).
  - PC (i686 -O2, r103, betäubter Gegner, Pistole; Punkt am Kopf und Strahl an einer Holzwand): Normal gegen Kern nur
    mit 0283 **0 Pixel** anders, im Renderer der Haupt-App (1×, 3×) und im OUYA-Renderer `gx_gl2_render`; Fadenkreuz
    Stark gegen Normal 0; Stark gegen Normal 1323/1324 Pixel (OUYA-Renderer, am Gegner) bzw. 777/786 (Wand); die
    GX-Bilder sind dieselben wie in der Haupt-App (0 Pixel anders). 0 Abstürze, `runtime-test: 0 failed`.
    `gx_gl2_check` (GLES 2 gegen GLES 3, NDK r23c) ok. Kern für Android 4.1 (`--ouya`, armeabi-v7a, android-16):
    0 Bauschritte fehlgeschlagen, 47 Stubs wie erwartet. `testDebugUnitTest` (24 Tests, 0 Fehler) und `lintDebug`
    (nur das bekannte `ExpiredTargetSdkVersion`).
  - Nicht geprüft: auf der OUYA selbst. Ob Tegra 3 Linien von drei Pixeln Breite zeichnet, ist offen (der Renderer
    gibt `glLineWidth` weiter; ein Treiber mit kleinerem `ALIASED_LINE_WIDTH_RANGE` zeichnet schmaler). Hell bis zum
    Ende und der größere Punkt hängen nicht daran.
- **Zwei Knöpfe über die ganze Breite** (Wunsch des Projektinhabers 19.12.2026: „performance: detailliertes licht
  button über ganze breite. steuerung: nachladen ohne zielen button über ganze breite.“): LEISTUNG, Potato-Modus,
  „Detailed lighting“ und STEUERUNG, Tastatur & Maus, „Reload without aiming“ stehen wie „Laser visibility“ allein in
  ihrer Zeile (die leere Zelle daneben entfällt). Nur App, kein Kern-Build. Test `WideRowsOuyaTest` (Breite, Weg des
  Controller-Fokus nach unten und oben; Bilder mit `RE4_WIDE_SHOTS`/`RE4_WIDE_TAG` nach
  `builds\update-1.3.6\ouya\menue\breite-zeilen\`, vorher und nachher). `testDebugUnitTest` 27 Tests, 0 Fehler;
  `lintDebug` nur das bekannte `ExpiredTargetSdkVersion`. Nicht geprüft: auf der OUYA selbst.

### 1.3.7-OUYA (ab 19.12.2026)

Auftrag des Projektinhabers über den Koordinator (19.12.2026, nach der Fork-Prüfung
`reports\fork-checks\summary-2026-12-19.md`: „Für OUYA alle 4 Punkte übernehmen.“, das sind die Punkte 3–7 der
Zusammenfassung). Branch `ouya-137` auf 1.3.6-OUYA = 061dc9e6, Worktree `RE4-ouya137`, WSL `~/re4-ouya137`. Nur
lokal; Push und Tags nur auf Wort des Projektinhabers. Nur die Ideen der Forks, eigener Code.
versionName 1.3.7-OUYA, versionCode 16 (Auftrag über den Koordinator, 19.12.2026).

- **Inhalts-Prüfsumme der Texturen mit den Runden von xxHash32** (Punkt 3 der Fork-Prüfung; Commit der Haupt-App
  925d6260 per Cherry-Pick, Code byte-gleich: `runtime/gx_decode.cpp` `hashBytes` und `re4_gx_content_hash`,
  `runtime_tests.cpp`; die Doku-Teile der Haupt-App nicht, Konflikt im Test nur durch den OUYA-Test „drawless“
  daneben, beide behalten). Mit den alten Runden hatten 751 von 161 001 Eingaben (0–200 Bytes, jedes einzelne Bit
  gekippt) dieselbe Prüfsumme wie eine andere, jetzt keine (Einzelheiten in `whole-program-status.md`, Abschnitt
  1.3.7). Die Schlüssel liegen nur im Speicher. Port-Laufzeitcode, Kern-Build nötig. Geprüft in diesem Branch (19.12.2026):
  `whole_build.sh i686` (`RE4_OPT=2`) 0 Bauschritte fehlgeschlagen, `runtime-test: 0 failed` und `core-test: 0 failed`
  mit und ohne Grafik-Thread, Fingerabdruck der Umrechnung `326ff090ec03225b` wie in der Haupt-App, Erfolge 77
  Prüfungen, Fernprozess-, Film- und Speicherprüfungen ok; Kern für Android 4.1 (`--ouya`, armeabi-v7a, android-16)
  0 Bauschritte fehlgeschlagen, 47 Stubs wie erwartet.
- **Schnelleres Entpacken der Texturen** (Punkt 6 der Fork-Prüfung; `port/android-decomp/app/src/main/cpp/gx_texture.cpp`,
  das die OUYA aus der Haupt-App mitbaut, geändert nur in diesem Branch, nicht in `master`): ein 32-bit-Wort je Texel
  statt vier einzelner Bytes, die 16 bzw. 256 Farben von C4 und C8 einmal je Stufe umgerechnet statt an jedem Texel,
  jede sichtbare Zeile einer Kachel auf einmal kopiert, und die Texel nicht mehr vorher gelöscht (jedes wird
  geschrieben). Nur App, kein Kern-Build. Prüfung `port/ouya/tools/gx_texture_check.cpp` (in `check.sh` und als
  CMake-Test): der Decoder von 1.3.6-OUYA unverändert daneben, alle Formate (auch unbekannte), 22 Größen (auch solche,
  die mitten in einer Kachel enden, und 0), alle TLUT-Formate, Paletten mit weniger Einträgen als das Format braucht,
  ohne TLUT, zu kurze und fehlende Daten, ein vorher anders gefüllter Ausgabepuffer, jedes Byte an jeder Stelle einer
  8×8-Kachel: **22 770 Fälle, 0 Abweichungen** (Texel Byte für Byte und Antwort gleich), x86_64 und i686.
  Zeit am PC (x86_64, -O2, das Beste aus 30 Runden, 10 Texturen wie in den Räumen): 0,52 ms gegen 0,14 ms
  (**3,7-mal so schnell**; C8 8,5×, C4 7,4×, CMPR 2,8×, RGBA8 1,9×). Für die OUYA gebaut (NDK r23c, armeabi-v7a,
  API 16).
- **App-Symbol 3 ist wieder das alte Symbol der App** (Wunsch des Projektinhabers 19.12.2026: „Die OUYA soll als
  drittes Icon auch das alte übernehmen“; wie die Haupt-App 1.3.7, Commit 99c7cfe8): das eigene Symbol der App bis
  1.3.3, das dunkle Wappen auf körnigem Rot, statt der Kettensäge. `res/drawable-nodpi/icon_choice_crest.webp` ist
  byte-gleich mit dem der Haupt-App, `icon_choice_chainsaw.webp` ist raus, `values/app_icons.xml` Platz 3. Der Alias
  bleibt `AppIcon3`: wer Symbol 3 gewählt hat, bekommt das Wappen. Die PLAY-Kachel (`ouya_icon.png`) ändert sich nicht.
  Test `AppIconOuyaTest.iconThreeIsTheCrest`, Bilder mit `RE4_ICON_SHOTS`/`RE4_ICON_TAG` (Verwaltung, vorher und
  nachher, de und en) in `builds\update-1.3.7\ouya\symbol-nr3\`. `testDebugUnitTest` 29 Tests, 0 Fehler (5 ohne
  Bild-Ordner übersprungen); `lintDebug` ohne neuen Befund. Nur App, kein Kern-Build. Nicht geprüft: auf der OUYA selbst.
- **Grafik-Thread an und aus am PC** (Punkt 5 der Fork-Prüfung): `RE4_GX_THREAD` 0 gegen 0 und 0 gegen 1 in r100, r101,
  r103 und r104, je 10 Bilder, gezeichnet mit `gx_gl2_render`: alle Bilder gleich, keine Kopier- und keine
  Absturzmeldung (`builds\update-1.3.7\ouya\gx-thread\`).
- **Messungen auf der OUYA selbst** (19.12.2026, Freigabe des Projektinhabers: „Ja, kopieren und messen“; nichts
  installiert, nur der neue Ordner `/data/local/tmp/re4-ouya137` (bleibt stehen), die App lief nicht, die Disc nur
  gelesen; Skript und Ergebnisse in `builds\update-1.3.7\ouya\messung\`, Auszug in `phasen.txt`). Die Disc der OUYA
  ist eine Verkaufs-Disc: `RE4_START_ROOM` wirkt dort nicht (kein `debug/roomInfo.dat`), das Spiel beginnt in r120.
  Die Läufe „r101“ (B überspringt die Tür-Szene) messen deshalb 235 s Freispiel in r100, immer derselbe Weg (das
  Pad-Skript zählt Bilder), die Läufe „r100“ r120 (frei, dann die Szene) und danach r100. Messkern `re4_probe` von
  `ouya-137` (fe087707), ohne Bild und ohne Bremse (`RE4_VI_FAST=1`), mit den `kCoreSettings` der App, Potato 3,
  halbe Sichtweite.
  - Texturen (`gx_texture_check`, das Beste aus 30 Runden): 22 770 Fälle, 0 Abweichungen; die 10 Texturen 3,82 ms
    gegen 2,11 ms, **1,8-mal so schnell** (C4 3,4×, C8 3,3×, I4 2,1×, I8 1,8×, CMPR 1,6×; IA8 und RGBA8 0,9×).
  - Ton mit NEON (`dsp_mix_check`, 200 000 Runden): 533 712 Fälle, 0 Abweichungen, aber **langsamer** als der bisherige
    Code (Mischen 0,098 gegen 0,088 µs, 0,9×; Hüllkurve 0,119 gegen 0,082 µs, 0,7×), weil der Compiler die alten
    Schleifen schon selbst mit NEON baut. Deshalb wieder heraus (Revert 0035f1d3), der Ton ist wie in 1.3.6-OUYA.
  - Skinning (`sk1_bench`, nur gemessen, nicht übernommen): je Ecke `fmaf` 240–278 ns (in Software, der Tegra 3 hat
    kein FMA), Multiplizieren und Addieren 148–163 ns, NEON 66–72 ns. NEON weicht von `fmaf` in 0,003–0,024 % der
    Werte um höchstens 1 ab, von Multiplizieren und Addieren in keinem. Übernehmen hieße: andere Ecken als die
    Haupt-App (Patch 0021, 0283).
  - Grafik-Thread (Punkt 5), aus gegen an, 1 Helfer: r100 frei **32,2 gegen 52,8 Bilder/s** (+64 %, verspätete Bilder
    658 gegen 10), r120 frei 69,4 gegen 100,4, die Szene in r120 23,5 gegen 35,5 (ohne die ersten 5 s). Die App hat
    `RE4_GX_THREAD=1` schon seit 07.11.2026; bleibt.
  - Helfer für die Ecken (Punkt 4, `RE4_GX_THREADS`, Grafik-Thread an), 1 gegen 2: r100 frei 52,8 gegen 51,4 Bilder/s
    (−3 %); an schweren Stellen (die Szene in r120, r100 danach; 2,2–2,6 MB GX je Bild, der Grafik-Thread braucht dort
    länger als das Spiel) 2 Helfer 8–17 % schneller (Szene 35,5 gegen 41,4, r100 danach 40,7 gegen 43,9). Der Messkern
    zeichnet nicht; in der App belegt das Zeichnen mit GLES2 einen weiteren der 4 Kerne, ein zweiter Helfer hätte dann
    keinen freien mehr. Kein klarer Gewinn: `kCoreSettings` bleibt ohne `RE4_GX_THREADS` (Kerne − 3 = 1 Helfer). Zum
    Ausprobieren in der App: `RE4_GX_THREADS=2` in `settings.txt` im Datenordner der App.
- **RetroTouch 1.0.0-beta.14 und ein Touch-Knopf RELOAD** (Wunsch des Projektinhabers 20.12.2026: „Bitte auch in der
  OUYA Version die Schnelladefunktion und die neue RetroTouch Version einbauen“; wie die Haupt-App 1.3.7, Commits
  bad2ccf4 und 2a30c261). Die OUYA selbst hat keinen Touchscreen; RetroTouch gilt für die OUYA-APK auf Handys und
  Tablets mit Android 4.x. `app/libs/retrotouch.aar` ist byte-gleich mit dem der Haupt-App (sha256
  `18d05075…f6`, 62 787 Bytes). Geändert ist dort nur `RetroTouchView` (RESET im Editor fragt erst; drei neue
  öffentliche Methoden); seine einzigen neuen Android-Aufrufe sind `RectF.top` und `.bottom`, das Manifest nennt kein
  minSdk, `R.txt` und `proguard.txt` sind gleich: es läuft weiter ab Android 4.1. Die App behält die Vorgaben der
  Bibliothek (die Frage an, englisch wie der übrige Editor). Neu `OuyaTouch.RELOAD` („reload“, der Name der Haupt-App)
  direkt hinter MENU in der Reihenfolge des Editors (ADD, dann 9-mal ACTION), Symbol der Haupt-App (Patrone im
  Kreispfeil) in allen vier Stilen, nicht im Standard-Layout. Ein Druck ruft `nativeQuickReload` (Patch 0241, wie
  „Reload without aiming“ der Tastatur, aber unabhängig von diesem Schalter), nicht im Spielmenü, nicht im Menü der
  App und nicht bei offenem Editor; das Spiel lädt nur, wo es selbst nachladen würde. Gespeicherte Layouts halten die
  Aktion jedes Knopfs über ihre Kennung, die neue Reihenfolge ändert keines. Test `TouchReloadOuyaTest` (Reihenfolge,
  ein Nachladen je Druck ohne GameCube-Taste, nicht im Editor, ADD + 9 × ACTION, die Frage vor RESET), Bilder mit
  `RE4_RELOAD_SHOTS` über einem schlichten dunklen Bild (kein Bild aus dem Spiel) in
  `builds\update-1.3.7\ouya\reload\`. `testDebugUnitTest` 33 Tests, 0 Fehler (7 Bild-Tests übersprungen);
  `lintDebug` ohne neuen Befund. Nur App, kein Kern-Build. Nicht geprüft: auf einem Gerät mit Touchscreen.
- **L1 lädt nach („Reload with L1“)** (Wahl des Projektinhabers 20.12.2026 nach dem Vorschlag einer freien Taste: „L1,
  eigener Schalter an“). Frei waren am OUYA-Controller nur L1 und R3 (L3 ist das Menü der App, die Systemtaste kurz
  START); R3 verworfen (beim schnellen Umsehen leicht aus Versehen gedrückt, in der Haupt-App die Grafik-Aufnahme), ein
  Touchpad-Klick (dort die Maus) und ein Doppeldruck (zeitabhängig, stört Messer und Zielen) ebenso. L1 allein ruft
  `nativeQuickReload` (Patch 0241, wie der Touch-Knopf RELOAD), einmal je Druck (nicht beim Halten, nicht beim
  Loslassen), nur im Spiel: nicht im Spielmenü, nicht im Menü der App, nicht vor dem Start des Kerns; keine
  GameCube-Taste. Beim Zielen lädt man wie bisher mit R2 + A. L1 wird auch mit ausgeschaltetem Schalter genommen (das
  Spiel hat keine Verwendung dafür). Am PS2-Pad im Adapter (1.2.10-OUYA, `OuyaNumberedPad`) ist Taste 7 jetzt L1;
  12 (R3) und 13–16 tun weiter nichts. Schalter `RELOAD_L1` („reloadL1“, Standard an) unter STEUERUNG in einer eigenen
  Zeile „Controller“ über „Keyboard & Mouse: Reload without aiming“, Hilfetext unter dem der Zielkurve. Texte
  `ouya_reload_l1` und `ouya_reload_l1_help` als eigene der OUYA in `menu_strings_management.json` (alle 11 Sprachen),
  die Seitenbeschriftung `ingame_map_controller` aus der Haupt-App (`menu_strings.py`). Test `ReloadL1OuyaTest`
  (ein Nachladen je Druck, nicht ausgeschaltet, nicht im Spielmenü, im App-Menü und vor dem Start, Taste 7 des
  PS2-Pads, die Zeile und ihr Schalter, die Texte in allen Sprachen), Bilder mit `RE4_RELOAD_L1_SHOTS` (STEUERUNG,
  de und en, vorher und nachher) in `builds\update-1.3.7\ouya\reload\`. `testDebugUnitTest` 39 Tests, 0 Fehler (7 Bild-Tests
  übersprungen); `lintDebug` ohne neuen Befund. Nur App, kein Kern-Build. Nicht geprüft: auf der OUYA und mit einem
  PS2-Pad.

### 1.3.9-OUYA (23.–25.12.2026, zuerst als 1.3.8-OUYA)

Wunsch des Projektinhabers 23.12.2026 (über den Koordinator): „die minimap anpassung und den * hinweis könntest du in
die OUYA version auch integrieren“, also die beiden Neuerungen der Haupt-App 1.3.8 (Commit 967dd8dd; `master` = Tag
`1.3.8` = bc728a1a), nicht die Weihnachtseffekte und nicht die Korrektur gegen das Flackern bei 60 FPS (die OUYA hat
kein 60 FPS). Weiter im Branch `ouya-137` (Worktree `RE4-ouya137`, WSL `~/re4-ouya137`), 1.3.7-OUYA wurde nicht
veröffentlicht. Zuerst versionName 1.3.8-OUYA, versionCode 17 (nie veröffentlicht); seit 25.12.2026 1.3.9-OUYA,
versionCode 18, passend zur Haupt-App 1.3.9 (der Projektinhaber, 24.12.2026: „Müsste OUYA nicht auch 1.3.9
sein?!“); 18 installiert sich auch über eine schon gebaute 1.3.8-OUYA. „1.3.8-OUYA“ in Kommentaren des Codes meint
diese Runde. Nur lokal; Push und Tags nur auf Wort des Projektinhabers.
Bilder in `builds\update-1.3.8\ouya\`.

- **Gegner auf der Minimap** (Kern und App, Kern-Build nötig, kein Patch). Kern wie `master` (`re4_core.h`
  `RE4_CORE_MODEL_ENEMY`, `core_bridge.cpp` `livingEnemy`: die Auswahl der Lebensbalken, Leben über 0, sichtbar
  geschaltet; `state_trace.cpp` Zeilen `enemy` im Abzug von `RE4_TEST_MINIMAP`; `minimap_view.h` `EnemyArrows`;
  `minimap_check --enemies`), die Unterschiede der OUYA in `state_trace.cpp` bleiben. Neu nur für die OUYA:
  `RE4_BRIDGE_MODELS=minimap` (vorher `player`): der Zustand, den die App ohnehin jedes Bild liest, enthält das Modell
  des Spielers und die der lebenden Gegner, weiter keine Kulisse (Re4CoreModel je etwa 80 Bytes). `ouya_app.cpp`
  sammelt die markierten Modelle (5 Zahlen je Gegner, wie `core_mode.cpp`) und zeichnet die Pfeile über die Schätze,
  unter den Pfeil des Spielers. Schalter „Enemies“ (`minimapEnemies`, ab Werk aus) unter ANZEIGE › MINIMAP: die
  Minimap jetzt allein über die ganze Zeile, darunter „Treasures and items“ und „Enemies“, beide nur mit
  eingeschalteter Minimap (sonst ausgegraut); `nativeMinimap` hat dafür ein drittes Argument.
  - PC (i686 -O2, Debug-Discs): r111, r10c, r20d, r103 je einmal mit allen Modellen (wie die Haupt-App) und einmal mit
    `RE4_BRIDGE_MODELS=minimap`: Ort und Blick des Spielers und alle Zeilen `enemy` (8, 1, 2, 5) gleich. Bilder der
    Minimap, wie `ouya_app.cpp` sie zeichnet (dieselben Ecken, Farben und Linienbreite, 4-fach abgetastet), auf
    neutralem Grau statt des Spielbilds: `builds\update-1.3.8\ouya\minimap\` (drei Räume, aus und an, doppelt groß;
    dieselben in Originalgröße bei 1080p).
- **Stern bei Optionen, die Leistung kosten** (`OuyaMenu.COSTS`, `name()`, `footnote()` wie `CoreMenu` der
  Haupt-App; Fußnote `ingame_cost_footnote` am Ende jedes Abschnitts mit Stern). Gewählt nach den Messungen auf der
  OUYA (Tegra 3), nicht nach der Liste der Haupt-App:
  - ANZEIGE: Auflösung (Pixel; 0,75 mit einfacher Farbe 356 → 225 ms), Sichtweite (0,5 allein 356 → 322 ms),
    Farbberechnung (genau je Pixel etwa 50 ms im Dorf);
  - LEISTUNG › POTATO-MODUS: Wetter, Spezialeffekte, Schatten & Licht, Partikel (je 13–17 %, Schatten 12–25 % der
    GPU-Zeit am PC) und „Detailed lighting“ (aus −19 % im Dorf, −15 % im Wald);
  - CHEATS: Bloody mode (bis zu 160 Blutlachen bleiben liegen und werden gezeichnet; nicht gemessen).
  - Keinen Stern: Blood Mist (nur die Farbe des Nebels), die Minimap und was sie zeigt, Frame-Skip und
    Leistungskerne (sollen entlasten), Steuerung, Ton, die übrigen Cheats.
- Texte `ingame_minimap_enemies`, `ingame_minimap_enemies_help` und `ingame_cost_footnote` aus der Haupt-App 1.3.8
  (alle 11 Sprachen) als eigene der OUYA in `menu_strings_management.json`, weil die Kopie der Haupt-App in diesem
  Branch 1.3.7 ist.
- **Geprüft (23.12.2026):** `whole_build.sh i686` (`RE4_OPT=2`) 0 Bauschritte fehlgeschlagen, `runtime-test: 0 failed`
  und `core-test: 0 failed` mit Grafik-Thread an und aus (auch die Ecken nur auf dem Kern-Thread), Erfolge 77
  Prüfungen, Fernprozess-, Film- und Speicherprüfungen ok; `minimap_check --enemies` 6 von 6 und `--photo` ok;
  App (Java, Tests, `libre4ouya.so` für armeabi-v7a) übersetzt; `testDebugUnitTest` 45 Tests, 0 Fehler (neu
  `MinimapStarOuyaTest`: Stern nur bei `COSTS` und genau eine Fußnote am Ende jedes Abschnitts mit Stern auf allen
  Seiten, der Schalter folgt der Minimap, `nativeMinimap` bekommt ihn, Texte in allen Sprachen); `lintDebug` ohne
  neuen Befund (1 Fehler `ExpiredTargetSdkVersion` wie bisher). Menübilder mit `RE4_STAR_SHOTS` (ANZEIGE, LEISTUNG,
  CHEATS, die Minimap-Zeilen aus und an; de und en) in `builds\update-1.3.8\ouya\menue\`.
- **Nicht geprüft:** auf der OUYA (Bild und Leistung der Pfeile), mit Verkaufs-Discs.

**Nachtrag 24.12.2026** (Wunsch des Projektinhabers über den Koordinator, „Ja bitte an den OUYA Thread übergeben“): zwei
Punkte der Haupt-App 1.3.9 (Commit 5eff7199, nur lokal in `master`), damals noch als 1.3.8-OUYA, versionCode 17. Nicht
übernommen: Grim Mist, die gemeinsame Zeile Blood/Grim Mist und die Korrektur der Tastenbelegung beim Klettern (die
OUYA hat noch das ältere `re4_game_menu_open`).

- **Hütten in r119** (Patch 0286, Kern-Build nötig): mit EU-, JP- und KR-Discs lagen die Gegenstände der drei Hütten
  doppelt, auf dem Tisch und darunter am Boden. `src/st1/r119.cpp` ist in beiden Ständen gleich, kein anderer Patch
  der OUYA berührt die Datei; `re4_disc_retail_eu/jp` gibt es in `runtime/dvd.cpp`. Der Patch gilt unverändert.
- **Cheat „Drops stay“** (Patch 0287, `runtime/keep_drops.cpp`, Kern-Build nötig): Beute von Gegnern, Kisten und
  Fässern bleibt liegen (bis zu 24 je Raum mit einem Eintrag im Spielstand wie Peseten, weitere bis zum Verlassen des
  Raums; nicht in der Schießbude). `src/game/sce_at.cpp` und `runtime/aim_options.cpp` sind gleich wie in `master`
  vor der Änderung, beide Dateien daher wie dort (Bit 18 des Aim-Worts, die Zielgeschwindigkeit jetzt in Bit 8..17);
  in `port/whole/CMakeLists.txt` nur der Eintrag `runtime/keep_drops.cpp` (die Liste der OUYA ist eine andere). App:
  `Settings.KEEP_DROPS` (`keepDrops`, ab Werk aus) setzt Bit 18 in `Settings.aim()`; der Schalter steht auf der
  Seite CHEATS unter „Bloody mode“ und „Neck break (HUNK)“ allein über die ganze Zeile (wie die anderen einzelnen
  Schalter der OUYA), der Hilfetext nach dem des Genickbruchs. Texte `ingame_cheat_keep_drops` und
  `ingame_cheat_keep_drops_help` aus `master` (11 Sprachen) in `menu_strings_management.json`.
  - Erfolge: pausiert keine (wie die Haupt-App; das Wort der Cheats, nach dem der Kern urteilt, ändert sich nicht).
  - Kein Stern: Der Cheat legt nie mehr in einen Raum, als das Spiel selbst gleichzeitig zeigt. Gemessen (PC, r10a,
    40 Gegenstände): das GX-Bild eines Frames mit den 40 liegenden 4 173 658 Bytes gegen 3 954 386 ohne (+5,5 %,
    Texturen eingerechnet), genauso groß wie ohne Cheat, solange die 40 noch nicht verschwunden sind (4 174 618 in
    beiden Läufen); im selben Raum lagen ohne Cheat zeitweise 90. Im normalen Spiel (r103) liegen 4–5.
- **Geprüft (24.12.2026):** `whole_build.sh i686` (`RE4_OPT=2`) 0 Bauschritte fehlgeschlagen, `runtime-test` und
  `core-test` 0 Fehler mit Grafik-Thread an und aus, Erfolge 77 Prüfungen 0 Fehler; im vorbereiteten Baum r119 mit 8
  Abfragen der Disc, `sce_at.cpp` mit 6 Aufrufen. r119 mit EU-, US-, JP- und KR-Discs (`RE4_TRACE_ITEMS`): Hütten
  stehend 0x93–0x99 an und 0x9F–0xA4 aus, eingestürzt (`RE4_TEST_RSF=0x119:1,2,3`) umgekehrt; US hat 0x9F–0xA4 nicht.
  Cheat (EU, `RE4_KEEP_DROPS=1`, Zählung mit einem Hilfsstück nur im Testklon): r103 mit Raumwechsel nach r106 und
  zurück, aus verschwinden die Beutestücke, an liegen sie wieder da (3, dann 5 mit Eintrag); r10a mit 40 Gegenständen
  verschwindet keiner (24 mit Eintrag, 16 angehalten), mit 120 gehen die 36 ältesten, ohne Cheat sind alle weg. App:
  `testDebugUnitTest` 49 Tests, 0 Fehler (neu `DropsStayOuyaTest`: Zeile unter Bloody mode über die ganze Breite und
  der Weg des Controllers, Bit 18 frei und gesetzt, kein Stern, das Wort der Cheats unverändert, Texte in allen
  Sprachen); `lintDebug` 1 Fehler (`ExpiredTargetSdkVersion`) und 50 Warnungen wie bisher. Bilder der Seite CHEATS
  (de, en; aus und an) mit `RE4_DROPS_SHOTS` in `builds\update-1.3.8\ouya\cheat-beute\`.
- **Nicht geprüft:** auf der OUYA (Schalter, Beute über Raumwechsel und Laden, Leistung mit vielen liegenden
  Gegenständen).

### Testversion 1.3.9-OUYA-tex1: „Compressed textures“ (27.12.2026)

Aus der Studie `reports\spieldaten-konvertierung-2026-12-27.md` (Frage des Projektinhabers 27.12.2026, ob konvertierte
Spieldaten wie bei den Skyrim- und Morrowind-Ports die OUYA schneller machen): Umgewandelte Spieldaten lohnen nicht,
die OUYA hängt an der GPU; der eine kleine Gewinn ist, CMPR-Texturen beim Laden als DXT1 an den Grafikchip zu geben.
Der Projektinhaber wählte am 27.12.2026 „Ja, Testversion bauen“ und nach den Bildern der Menüzeile „Passt so“.
Branch `ouya-texcomp` von `ccc552e4` (1.3.9-OUYA), Worktree `RE4-ouyatexcomp`, WSL `~/re4-ouya137`; 1.3.9-OUYA
(`ouya-137`, `RE4-OUYA`) bleibt unverändert. Nur lokal; Push und Tags nur auf Wort des Projektinhabers. Kein Kern-Build,
kein Patch (nur der Renderer der App).

- **Version:** versionName `1.3.9-OUYA-tex1`, versionCode 18 wie 1.3.9-OUYA. Android installiert eine APK mit gleichem
  versionCode über die vorhandene, so geht die Testversion über 1.3.9-OUYA und 1.3.9-OUYA danach wieder zurück, beide
  ohne Deinstallation und ohne Verlust der Spielstände; mit 19 ginge der Weg zurück nur mit Deinstallation.
- **Schalter „Compressed textures“** (`Settings.COMPRESSED_TEXTURES`, `compressedTextures`, ab Werk aus): LEISTUNG ›
  POTATO-MODUS unter „Detailed lighting“, ebenso breit, Hilfetext nach dem der Beleuchtung; kein Stern (er soll
  entlasten). Ausgegraut, wo der Grafikchip kein S3TC kann (`Host.noCompressedTextures()` = `nativeNoCompressedTextures`,
  nach dem Start des Renderers). Texte `ouya_compressed_textures` und `ouya_compressed_textures_help` in allen 11
  Sprachen in `menu_strings_management.json`. Umschalten wirkt sofort: `nativeCompressedTextures` → beim nächsten Bild
  ein neuer Renderer (wie Auflösung und Farbberechnung).
- **Renderer** (`gx_gl2_dxt.h`, `gx_gl2.cpp` `UploadDxt`): mit `GxOptions::dxt` und S3TC (`GL_EXT_texture_compression_s3tc`,
  `_dxt1` oder `GL_NV_texture_compression_s3tc`) gehen CMPR-Texturen ohne Entpacken als `GL_COMPRESSED_RGB_S3TC_DXT1_EXT`
  hoch: die 8×8-Kacheln in Blockzeilen umgestellt, die Farben byteweise getauscht, die 2-Bit-Indizes gespiegelt.
  Ausnahmen bleiben entpackt wie bisher: Texturen, deren Größe kein Vielfaches von 4 ist, und Texturen mit einem
  durchsichtigen Texel (Dreifarbenblock mit Index 3: der GameCube gibt dort die Mittelfarbe mit Alpha 0, DXT1 Schwarz).
  Fehlt `APPLE_texture_max_level` (Tegra 3), entstehen die fehlenden Mipmap-Stufen wie bisher aus der letzten Stufe und
  werden als DXT1 gepackt (`EncodeDxt1`). Meldet der Treiber beim ersten Hochladen einen Fehler, schaltet der Renderer
  DXT1 für sich ab und entpackt (Log „refused DXT1“). Unterschied zur Entpackung: die Mischfarben rechnet der Chip mit
  2/3 und 1/3 statt 5/8 und 3/8. Zähler `GxStats::texturesDxt` und `dxtSeeThrough`; die 10-s-Zeile „textures:“ nennt
  sie, die Zeile „renderer: resolution …“ den Stand („textures unpacked/compressed (DXT1)“). Am PC `RE4_GX2_DXT=1`.
- **Geprüft (27.12.2026, PC):** `gx_dxt_check` (neu, in CMake und `check.sh`): 640 zufällige CMPR-Texturen (1×1 bis
  256×64, auch Stufen kleiner als eine Kachel) als DXT1 und mit der Regel des GameCube gelesen geben genau die Texel des
  Decoders der App; durchsichtige Texel nur innerhalb der Stufe erkannt; gepackte Stufen höchstens 11/255 daneben (eine
  Farbe 4, wie RGB565 sie hält); Umstellen 3,6-mal schneller als Entpacken, 130 statt 1040 KB für den Grafikchip.
  `gx_texture_check`, `gx_gl2_check` grün, Renderer mit NDK r23c für Android 4.1 übersetzt. Bildvergleich mit
  `gx_gl2_render` (Mesa bietet S3TC, Tegra-3-Nachbildung, Optionen der OUYA), EU-Discs: r100 (12 Bilder) und r101 (9)
  frisch aus dem Kern von 1.3.9-OUYA, r10a (11) aus der vorigen Runde. Je Bild gingen bis zu 72 von 112 Texturen als
  DXT1, eine mit durchsichtigen Texeln blieb entpackt. Aus gegen an: mittlere Abweichung 0,40/255 (schlechtestes Bild
  0,82), größte 15, 0,43 % der Pixel über 4, keines über 16; 6 Bilder gleich. r101 mit Grafik-Thread des Kerns aus:
  dieselben Bilder wie mit Thread (aus und an), bis auf zwei Startbilder (Zeitpunkt der Logos, in beiden Ständen
  gleich). App: `testDebugUnitTest` 54 Tests, 0 Fehler, 11 übersprungen (neu `CompressedTexturesOuyaTest`: Platz und
  Breite unter „Detailed lighting“, Weg des Controllers, ab Werk aus, kein Stern, der Schalter erreicht
  `settingsChanged`, ausgegraut ohne S3TC, Texte in allen Sprachen; Bilder mit `RE4_TEXCOMP_SHOTS`);
  `lintDebug` 1 Fehler (`ExpiredTargetSdkVersion`) und 50 Warnungen wie bisher; `assembleDebug` mit den
  Kern-Bibliotheken von 1.3.9-OUYA (aus `RE4-OUYA` kopiert, Kern seit `4bacc537` unverändert): APK 1.3.9-OUYA-tex1,
  versionCode 18. Menübilder in `builds\spieldaten-konvertierung\menue\`.
- **Messen auf der OUYA:** `port/scripts/ouya-texcomp-messung.ps1` liest unter der ADB-Sperre nur das Protokoll der
  App mit (installiert und ändert nichts), bis Enter, und vergleicht aus gegen an: Spielbilder je Sekunde, Zeit des
  Renderers, längstes Bild, Zeit für Texturen bei Raumwechseln und beim Neuaufbau nach dem Umschalten. Ablauf im Kopf
  des Skripts; `-FromLog` wertet eine geholte Datei aus (am PC mit einem nachgebauten Protokoll geprüft).
- **Nicht geprüft:** auf der OUYA (ob der Tegra 3 die DXT1-Texturen nimmt, Bild, Ladezeiten, Bildrate), mit
  US-, JP- und KR-Discs.

### 1.3.10-OUYA (27.12.2026, zuerst 1.4.0-OUYA genannt)

Auftrag über den Koordinator nach dem Wunsch des Projektinhabers 27.12.2026 („Prüfe auch für OUYA sobald hier der Fix
von gestern erfolgreich getestet wurde, sollte der Textur-Fix in die normale OUYA Version übernommen werden“; „bitte auf
der ouya version die beiden buttons "detailliertes licht" und "komprimierte texturen" nebeneinander“, nach dem Bild
„Passt so“). Branch `ouya-140` von `ccc552e4` (1.3.9-OUYA, veröffentlicht am 24.12.2026; GitHub-Zweig
`ouya-potatomode` steht noch auf 1.3.6-OUYA), Worktree `RE4-ouya140`, WSL `~/re4-ouya137`. versionName zuerst 1.4.0-OUYA, seit dem Wort des
Projektinhabers (27.12.2026, „und mach bitte nicht 1.4.0 sondern 1.3.10 daraus“) 1.3.10-OUYA, versionCode 19 in beiden
Fällen; Branch und Worktree behalten den Namen `ouya-140`. Die Update-Prüfung der App vergleicht Teil für Teil als
Zahl (`OuyaUpdate.compare`), 1.3.10 gilt also als neuer als 1.3.9 (`UpdateVersionOuyaTest`). Nur lokal; Push und Tags
nur auf Wort des Projektinhabers. Bilder in `builds\update-1.4.0\ouya\` (angelegt, als die Runde noch 1.4.0-OUYA
hieß), Changelog in `builds\update-1.3.10\ouya\`.

- **Schießbude, die Runden des fertigen Spiels** (GitHub #595, Patch 0288 aus `master` a5c67b1d/78f7e1d7, Kern-Build
  nötig): `runtime/gallery_script.cpp` und der Patch byte-gleich wie in `master`, `re4_module_section` in `os_link.cpp`
  und `re4_runtime.h` wie dort; in `port/whole/CMakeLists.txt` nur der Eintrag `runtime/gallery_script.cpp` (die Liste
  der OUYA ist eine andere), in `runtime_tests.cpp` die Prüfungen `gallery` und `link` wie in `master`. Die
  Patches der OUYA, die `r22c.cpp` oder `em3e.cpp` berühren (0090, 0110, 0124, 0131, 0187, 0246, 0248, 0279, 0281),
  sind gleich wie in `master`. Beschreibung in `whole-program-status.md` von `master` („1.4.0: Schießbude …“).
- **Start mit der App auf USB-Speicher** (aus `ouya-texcomp` 441bc914, `CoreProgram.java`): Liegt die App in einem
  ASEC-Container (auf USB verschoben), darf Android das Kernprogramm dort nicht starten; die App startet dann eine Kopie
  in ihrem eigenen Ordner (`app_core/re4_coreproc`). Auf der OUYA des Projektinhabers bestätigt (27.12.2026, Testversion
  als Release: „a copy runs: /data/data/com.ast.cubeevil4.ouya/app_core/re4_coreproc“). Die Fehlersuche steht im
  Abschnitt der Testversion 1.3.9-OUYA-tex1.
- **Schalter „Compressed textures“** (aus `ouya-texcomp` 93dbe7af, Beschreibung im Abschnitt der Testversion): ab Werk
  aus. Jetzt neben „Detailed lighting“ in einer Zeile, die beiden so breit wie „Shadows & light“ und „Particle effects“
  darüber; der Controller geht links/rechts zwischen beiden und hinauf zum Knopf darüber. Wie die übrigen Zeilen der
  Seite nicht gespiegelt (die OUYA spiegelt nur die Erfolgsseite). Messung des Projektinhabers auf der OUYA (zweiter
  Lauf, 27.12.2026): Neuaufbau mit 188 Texturen aus 222 ms, an 114 ms (134 als DXT1), keine Fehler im Bild, Bildrate
  ohne klaren Unterschied.
- **Update-Prüfung auf der OUYA (nur Befund, nichts geändert):** Im Protokoll des Projektinhabers scheitert sie mit
  „SSLHandshakeException … SSL23_GET_SERVER_HELLO:unsupported protocol“. TLS 1.2 schaltet `OuyaUpdate.Tls12` schon seit
  1.0.0 ein. Am PC geprüft (27.12.2026, `openssl s_client`): `api.github.com`, `github.com`, `raw.githubusercontent.com`
  und `codeload.github.com` nehmen mit TLS 1.2 nur noch AES-GCM (ECDHE-…-GCM-SHA256 an, ECDHE-RSA-AES128-SHA, AES128-SHA
  und die übrigen CBC-Verfahren abgelehnt, TLS 1.0 gar nicht). Android 4.1 hat GCM erst ab API 20; dazu stammen die
  Zertifikate von Let's Encrypt (ISRG Root X1/X2) und Sectigo (USERTrust ECC), deren Wurzeln Android 4.1 nicht kennt. Mit
  den Mitteln des Systems kann die OUYA GitHub also nicht mehr erreichen; nur ein eigener TLS-Stapel mit eigenen
  Wurzelzertifikaten (eine neue Bibliothek) oder ein anderer Server ginge. Die App zeigt wie vorgesehen die letzte
  Antwort.
- **Geprüft (27.12.2026):** `whole_build.sh i686` (`RE4_OPT=2`) 0 Bauschritte fehlgeschlagen, `runtime-test` und
  `core-test` 0 Fehler mit Grafik-Thread an und aus (neu `gallery`, `link` erweitert), Erfolge 77 Prüfungen 0 Fehler.
  Schießbude (r22c, `RE4_TEST_GALLERY`, `RE4_TRACE_EM=3e:15`): alle acht Runden mit der US-Disc lesen die Runde der
  Disc (26, 29, 31, 27, 28, 31, 48, 64 Einträge), A2 mit EU-, JP- und KR-Discs gleich (28 Figuren, höchstens 8
  zugleich, höchstens 2 auf einem Platz; vorher bis zu 13 zugleich und 4 auf einem Platz), alle bis zum Ende ohne
  Fehler; Debug-Disc (`RE4-OUYA-Daten`): A1 von der Disc, für A2 „the prototype's“ mit den Figuren der ersten Runde, wie
  in `master`. App: `testDebugUnitTest` 58 Tests, 0 Fehler, 11 übersprungen (ohne die Bilder) (neu `CoreProgramOuyaTest`,
  `CompressedTexturesOuyaTest.besideDetailedLighting`, `UpdateVersionOuyaTest`; `WideRowsOuyaTest` ohne die Zeile „Detailed lighting“);
  `lintDebug` 1 Fehler (`ExpiredTargetSdkVersion`) und 50 Warnungen wie bisher. Bilder der Zeile (de, en; aus, an,
  ausgegraut; ganze Seite) mit `RE4_TEXCOMP_SHOTS` in `builds\update-1.4.0\ouya\licht-texturen\`.
- **Nicht geprüft:** die Schießbude auf der OUYA (Kappen ab der vierten, die Sonderkappe), die neue Zeile auf der OUYA.
