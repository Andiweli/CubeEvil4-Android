# Lokalen Stand mit GitHub abgleichen und die App bauen (Windows-PC)

Wunsch des Projektinhabers (22.10.2026): Jede Sitzung schickt nach Änderungen, die in die App
gehören, diese Befehle mit. Ordner: Repository `E:\Development\Android\CubeEvil4\RE4-Fixed`, Branch
`beta-updates` (Arbeitsbranch seit 26.10.2026, Entscheidung des Projektinhabers; vorher
`claude/adoring-pasteur-h5s2fw`, davor `gui-optimisations` und `beta-optimisations`, alle darin enthalten).

## 1. Stand von GitHub holen (PowerShell)

```powershell
cd E:\Development\Android\CubeEvil4\RE4-Fixed
git status
git pull --no-rebase origin beta-updates
```

- `git status` zeigt geänderte Dateien (`modified: …`)? Dann arbeitet gerade ein anderer Chat in
  diesem Ordner. Ihn bitten, seine Änderungen zu committen, mit `git pull --no-rebase origin
  beta-updates` zu mischen und zu pushen; danach `git pull` hier noch einmal.
  Unversionierte Dateien (`Untracked files: AGENTS.md, core/, …/src/core/assets/`) stören nicht.
- Steht beim `git pull` **CONFLICT** in der Ausgabe: nicht weitermachen, die Ausgabe an den Chat
  schicken.

## 2. Den Spielkern bauen (PowerShell, läuft in WSL)

```powershell
wsl --exec bash -lc "if [ ! -d ~/re4-build/.git ]; then git -c safe.directory='*' clone -q /mnt/e/Development/Android/CubeEvil4/RE4-Fixed ~/re4-build; fi && cd ~/re4-build && git -c safe.directory='*' fetch -q /mnt/e/Development/Android/CubeEvil4/RE4-Fixed HEAD && git checkout -q --detach FETCH_HEAD && git log -1 --format='Stand: %h %s' && port/tools/whole_build_android.sh --into /mnt/e/Development/Android/CubeEvil4/RE4-Fixed/port/android-decomp/app --abi all"
```

- Baut den Kern aus dem Stand, den Schritt 1 geholt hat, in einem eigenen WSL-Ordner
  (`~/re4-build`): der Raum-Rundgang (`~/re4-kern`) wird nicht gestört. Das erste Mal 10–60
  Minuten, danach nur das Geänderte (ohne Änderung am Kern wenige Minuten).
- Die erste Zeile `Stand: …` nennt den Commit; er muss der sein, den der Chat genannt hat.
- Gut ist: zweimal `0 failed build steps` und zweimal `Kern-Bibliotheken …`. Steht dort
  **FEHLER**, die Ausgabe an den Chat schicken.
- Immer ausführen, auch wenn sich nur die App geändert hat: ohne Änderung ist er schnell fertig.

## 3. App bauen und auf den Retroid bringen

In Android Studio wie gewohnt bauen (Variante „core“) und auf den Retroid installieren (Run mit dem
verbundenen Retroid). Laufen gerade Gerätetests eines Chats über ADB, erst danach installieren
(`port/docs/adb-coordination.md`).

Die Sideload-APK (Datenordner nach Wahl, ab 1.0) ist die Variante „sideload“: Build → Generate Signed App Bundle or
APK → APK → dieselbe Signatur wie bei „core“ → Build Variant `sideloadRelease`. Für das GitHub-Release als
`CubeEvil4-<Version>-Android-sideload.apk` hochladen, neben der normalen APK. Sie braucht denselben Spielkern aus
Schritt 2 und installiert sich über die normale App (und umgekehrt).

### Texture Packer (eigene App, Branch `textures`)

In Android Studio oben in der Auswahl der Run-Konfiguration „packer“ statt „app“ wählen, dann wie gewohnt
bauen und installieren. Sie braucht den Spielkern aus Schritt 2 nicht. Ohne Android Studio (PowerShell im Ordner
`port\android-decomp`): `.\gradlew.bat :packer:assembleDebug`, die APK liegt dann in
`port\android-decomp\packer\build\outputs\apk\debug\packer-debug.apk`.

### Texture Packer für Windows (Fenster und Kommandozeile)

Braucht weder WSL noch Android Studio, nur Visual Studio (C++) und CMake. PowerShell:

```powershell
cd E:\Development\Android\CubeEvil4\RE4-Fixed\port\tools\texpack
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Out "E:\Development\Android\CubeEvil4\builds\converter-tool"
```

Gut ist `… checks, 0 failed` und zweimal `Built …`. Danach liegen `CubeEvil4-TexturePacker.exe` (das Fenster) und
`CubeEvil4-TexturePacker-Console.exe` (die Kommandozeile) im angegebenen Ordner (`port/docs/textur-packer-windows.md`).

## Wechsel auf `beta-updates` (einmal)

Wer noch auf `claude/adoring-pasteur-h5s2fw`, `beta-optimisations`, `gui-optimisations`,
`claude/re4-start-controls` oder `performance` steht (alle sind in `beta-updates` enthalten; die alten
Branches gibt es auf GitHub nicht mehr, ein `git pull` darauf schlägt fehl):

```powershell
cd E:\Development\Android\CubeEvil4\RE4-Fixed
git status
git fetch origin beta-updates
git switch beta-updates
git pull --no-rebase origin beta-updates
```
