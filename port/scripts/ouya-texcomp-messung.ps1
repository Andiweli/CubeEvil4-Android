<#
.SYNOPSIS
Misst auf der OUYA die Testversion 1.3.9-OUYA-tex1: Schalter "Compressed textures" aus gegen an.
.DESCRIPTION
Installiert nichts, startet nichts und aendert nichts auf der OUYA. Unter der gemeinsamen ADB-Sperre
(Global\Retroid_ADB_Exclusive) liest das Skript nur das Protokoll der App mit (adb logcat, die Zeilen der App:
RE4OUYA), bis Enter gedrueckt wird. Danach teilt es die Zeilen nach dem Schalter auf (jeder Neustart des Renderers
nennt seinen Stand: "textures unpacked" oder "textures compressed (DXT1)") und vergleicht:
  - Bilder je Sekunde (die des Spiels und die der Anzeige), Zeit des Renderers je Bild, das laengste Bild;
  - Zeit fuer Texturen (Entpacken und Hochladen in den Grafikchip), wie viele als DXT1 gingen;
  - "Neuaufbau": das erste 10-s-Fenster nach jedem Neustart des Renderers (Umschalten im Menue, Start der App).
    Der Renderer laedt dann alle Texturen des Raums auf einmal, wie nach einem Raumwechsel.
  - Raumwechsel: Fenster, in denen viele neue Texturen kamen (mehr als -DoorTextures), getrennt gezaehlt.
Ablauf (etwa 10 Minuten):
  1. OUYA an, App starten, Spielstand im Dorf laden. Schalter "Compressed textures" (LEISTUNG, Potato) aus.
  2. Dieses Skript starten. 2 Minuten im Dorf herumgehen, einmal durch eine Tuer und zurueck.
  3. Menue: "Compressed textures" an, zurueck ins Spiel. Dieselbe Runde noch einmal (2 Minuten, Tuer hin und zurueck).
  4. Menue: wieder aus, noch 1 Minute (zweiter Neuaufbau ohne den Schalter), dann hier Enter druecken.
Ergebnis in -OutDir (Standard: Desktop\RE4-OUYA-Probe\texturen): logcat.txt, messung.txt.
Mit -FromLog wird nur eine schon geholte logcat-Datei ausgewertet (ohne adb).
.EXAMPLE
powershell -ExecutionPolicy Bypass -File .\port\scripts\ouya-texcomp-messung.ps1
.EXAMPLE
powershell -ExecutionPolicy Bypass -File .\port\scripts\ouya-texcomp-messung.ps1 -FromLog C:\Users\...\logcat.txt
#>
param(
    [string]$Serial = '015d46d9751c1613',
    [string]$Adb = '',
    [string]$OutDir = (Join-Path ([Environment]::GetFolderPath('Desktop')) 'RE4-OUYA-Probe\texturen'),
    [string]$FromLog = '',
    [int]$DoorTextures = 30
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$logFile = Join-Path $OutDir 'logcat.txt'

if ($FromLog) {
    $logFile = $FromLog
} else {
    if (-not $Adb) {
        $Adb = Join-Path $env:LOCALAPPDATA 'Android\Sdk\platform-tools\adb.exe'
        if (-not (Test-Path -LiteralPath $Adb)) { $Adb = 'adb' }
    }
    . (Join-Path $PSScriptRoot 'Retroid-Adb-Exclusive.ps1')
    Invoke-RetroidAdbExclusive -ThrowOnUnavailable -LockTimeoutMs 60000 -Sequence {
        $state = ((& $Adb -s $Serial get-state 2>&1) -join ' ')
        if ($state -notmatch 'device') { throw "OUYA $Serial nicht erreichbar: $state" }
        # only reading: what Android kept of the app's lines, then every new one, until Enter
        $p = Start-Process -FilePath $Adb -ArgumentList @('-s', $Serial, 'logcat', '-v', 'time', '-s', 'RE4OUYA:I') `
            -RedirectStandardOutput $logFile -NoNewWindow -PassThru
        Write-Host ''
        Write-Host 'Protokoll laeuft mit. Jetzt die Schritte 2 bis 4 auf der OUYA, danach hier Enter druecken.'
        [void](Read-Host 'Enter = fertig')
        if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
        Start-Sleep -Milliseconds 500
    }
}

$lines = @(Get-Content -LiteralPath $logFile -Encoding UTF8)
# one 10-s window: the three lines the app writes every 10 seconds (ouya_app.cpp)
$phases = [ordered]@{}
$phase = 'unbekannt (vor dem ersten Renderer-Start im Protokoll)'
$fresh = $false
$win = $null
$order = @()
function Add-Window($w) {
    if (-not $w -or -not $w.ContainsKey('pictures') -or -not $w.ContainsKey('decodeMs')) { return }
    $key = $w.phase
    if (-not $script:phases.Contains($key)) {
        $script:phases[$key] = @{ normal = @(); fresh = @(); door = @() }
        $script:order += $key
    }
    if ($w.fresh) { $script:phases[$key].fresh += , $w }
    elseif ($w.decoded -gt $DoorTextures) { $script:phases[$key].door += , $w }
    else { $script:phases[$key].normal += , $w }
}
$starts = @()
foreach ($l in $lines) {
    if ($l -match 'renderer: resolution .*textures (unpacked \(no S3TC\)|unpacked|compressed \(DXT1\))') {
        $phase = switch ($Matches[1]) {
            'compressed (DXT1)' { 'AN  (DXT1)' }
            'unpacked (no S3TC)' { 'AN, aber kein S3TC (wie aus)' }
            default { 'AUS (entpackt)' }
        }
        $fresh = $true
        $starts += ($l.Substring(0, [Math]::Min(18, $l.Length)) + '  ' + $phase)
        continue
    }
    if ($l -match '10 s: (\d+) display frames, (\d+) game pictures \((\d+) left out') {
        $win = @{ phase = $phase; fresh = $fresh; display = [int]$Matches[1]; pictures = [int]$Matches[2];
            leftOut = [int]$Matches[3] }
        if ($l -match 'the game waited (\d+) times') { $win.waited = [int]$Matches[1] }
        $fresh = $false
        continue
    }
    if ($win -and $l -match 'renderer: ([\d.]+) ms of chunks per display frame \(at most (\d+) ms\), (\d+) shaders built, (\d+) textures decoded') {
        $win.renderMs = [double]::Parse($Matches[1], [Globalization.CultureInfo]::InvariantCulture)
        $win.maxMs = [int]$Matches[2]; $win.shaders = [int]$Matches[3]; $win.decoded = [int]$Matches[4]
        continue
    }
    if ($win -and $l -match 'textures: (\d+) ms decoding, (\d+) ms into the GPU') {
        $win.decodeMs = [int]$Matches[1]; $win.uploadMs = [int]$Matches[2]
        $win.dxt = 0; $win.seeThrough = 0
        if ($l -match '; (\d+) as DXT1 \((\d+) CMPR see-through unpacked\)') {
            $win.dxt = [int]$Matches[1]; $win.seeThrough = [int]$Matches[2]
        }
        Add-Window $win
        $win = $null
    }
}

function Avg($list, $field) {
    $v = @($list | ForEach-Object { $_[$field] } | Where-Object { $_ -ne $null })
    if ($v.Count -eq 0) { return $null }
    return ($v | Measure-Object -Average).Average
}
function Sum($list, $field) {
    $v = @($list | ForEach-Object { $_[$field] } | Where-Object { $_ -ne $null })
    if ($v.Count -eq 0) { return 0 }
    return ($v | Measure-Object -Sum).Sum
}
function Max($list, $field) {
    $v = @($list | ForEach-Object { $_[$field] } | Where-Object { $_ -ne $null })
    if ($v.Count -eq 0) { return 0 }
    return ($v | Measure-Object -Maximum).Maximum
}
$inv = [Globalization.CultureInfo]::InvariantCulture
function F($x, $digits = 1) {
    if ($x -eq $null) { return '-' }
    return ([double]$x).ToString('F' + $digits, $inv)
}

$out = @()
$out += 'Messung "Compressed textures" (1.3.9-OUYA-tex1), ' + (Get-Date -Format 'dd.MM.yyyy HH:mm')
$out += "Protokoll: $logFile ($($lines.Count) Zeilen)"
$out += ''
$out += 'Renderer-Starts:'
if ($starts.Count -eq 0) { $out += '  keiner im Protokoll (App vor dem Skript gestartet und das Protokoll schon ueberschrieben?)' }
$starts | ForEach-Object { $out += "  $_" }
foreach ($key in $order) {
    $p = $phases[$key]
    $n = $p.normal
    $out += ''
    $out += "== $key"
    $out += "  normales Spiel: $($n.Count) Fenster zu 10 s"
    if ($n.Count) {
        $out += '    Spielbilder je Sekunde ' + (F ((Avg $n 'pictures') / 10)) + ', Anzeige ' + (F ((Avg $n 'display') / 10)) +
            ' (ausgelassen ' + (F ((Avg $n 'leftOut') / 10)) + ' je s, das Spiel wartete ' + (F (Avg $n 'waited') 0) + ' mal je 10 s)'
        $out += '    Renderer ' + (F (Avg $n 'renderMs')) + ' ms je Bild, laengstes Bild ' + (Max $n 'maxMs') + ' ms'
        $out += '    Texturen je 10 s: ' + (F (Avg $n 'decoded') 0) + ' neu, ' + (F (Avg $n 'decodeMs') 0) + ' ms entpacken, ' +
            (F (Avg $n 'uploadMs') 0) + ' ms hochladen, ' + (F (Avg $n 'dxt') 0) + ' als DXT1'
    }
    foreach ($kind in @(@('door', "Raumwechsel (mehr als $DoorTextures neue Texturen in 10 s)"), @('fresh', 'Neuaufbau (erstes Fenster nach einem Renderer-Start)'))) {
        $list = $p[$kind[0]]
        $out += "  $($kind[1]): $($list.Count) Fenster"
        $i = 0
        foreach ($w in $list) {
            $i++
            $out += "    $i. " + $w.decoded + ' Texturen (' + $w.dxt + ' als DXT1, ' + $w.seeThrough + ' durchsichtig entpackt): ' +
                $w.decodeMs + ' ms entpacken + ' + $w.uploadMs + ' ms hochladen = ' + ($w.decodeMs + $w.uploadMs) +
                ' ms; laengstes Bild ' + $w.maxMs + ' ms, ' + $w.shaders + ' Shader gebaut, Spielbilder ' + (F ($w.pictures / 10)) + ' je s'
        }
        if ($list.Count -gt 1) {
            $out += '    Mittel: ' + (F ((Sum $list 'decodeMs') / $list.Count) 0) + ' ms entpacken + ' +
                (F ((Sum $list 'uploadMs') / $list.Count) 0) + ' ms hochladen, laengstes Bild im Mittel ' + (F (Avg $list 'maxMs') 0) + ' ms'
        }
    }
}
if ($order.Count -eq 0) { $out += ''; $out += 'Keine 10-s-Zeilen der App gefunden: lief die App waehrend der Messung?' }
$out += ''
$out += 'Lesart: Hilft der Schalter, sind unter AN die Zeiten fuer Texturen und das laengste Bild bei Raumwechsel und'
$out += 'Neuaufbau kleiner; die Spielbilder je Sekunde im normalen Spiel sollten gleich bleiben oder steigen.'
$out | Set-Content -LiteralPath (Join-Path $OutDir 'messung.txt') -Encoding UTF8
$out
"Ergebnis: $(Join-Path $OutDir 'messung.txt')"
