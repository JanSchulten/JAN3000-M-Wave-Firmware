# Gerätetest über ein USB-Kabel: `tools/fm1_devtest.py`

Der Device-Test-Runner misst am FM-1, was `docs/MESSLAUF_1.md` von Hand verlangt, und zwar nur über das, was die
Firmware ohnehin über USB anbietet: MIDI (Noten, CCs und das SysEx-Protokoll des Editors), die serielle Konsole
(`status`, `prof`, `fpu`, `crash`) und den USB-Audio-Eingang (der Master-Ausgang, Bit für Bit das, was der DAC
bekommt). **Nichts hier installiert Firmware, nichts schreibt ins Flash**, und der einzige Konsolenbefehl, der das
Gerät umschaltet (`uboot`), wird vom Runner nie gesendet.

## Was er tut

1. **`fpu`** einmal: die FPU-Sonde (sie verweigert in den ersten 30 s nach dem Start; der Runner wartet und
   fragt noch einmal). Die zwei offenen Zeilen aus MESSLAUF_1.md, `fpu_den_ns10` und `fpu_den`, sind dabei.
2. **Presets** (CHECKLISTE.md, Abschnitt 4, dazu die VDRUM-Zeile aus MESSLAUF_1.md Schritt 2): pro Zeile lädt er
   das Preset per SysEx auf Spur 1 (`TRACK`, dann `PRESET`; die Preset-Nummer holt er sich mit `NAMES` vom
   Gerät), tippt `prof` (setzt die Zählung zurück), hält 8 Töne 10 s über MIDI (Kanal 1, Velocity 100 wie die
   Tasten: C4 E4 G4 B4 D4 F4 A4 C5, dieselben Tasten wie `tests/hostsim.c` mit `CHORD=8`), nimmt dabei den
   USB-Audio-Eingang auf, liest `status` **während** die Töne klingen (die CPU-Anzeige mittelt über ~93 ms, danach
   wäre sie schon wieder unten), dann `prof` und `status`. Bei VDRUM spielt er alle 8 Lanes schnell hintereinander.
   Wenn das Gerät auf SysEx nicht antwortet (keine MIDI-Verbindung, eine andere Firmware), zeigt die Seite, welches
   Preset du auf welcher Spur laden sollst, und wartet auf „Weiter“.
3. **Volllast** (TESTLISTE.md, Abschnitt K), 5 Minuten (`--minutes`): vier Spuren über MIDI-Kanal 1..4 (Spur 1
   SWARM mit Vierklängen und ARP UP 1/16, Spur 2 PRTCL mit einer Achtel-Linie, Spur 3 GRAIN mit langen Tönen,
   Spur 4 VDRUM mit einem Kit-Pattern), dazu CC-Sweeps (CC74 Cutoff auf 1..3, CC91/93/94 Sends auf 1 und 2, alle
   50 ms ein Wert), zum Schluss ein großer Akkord auf allen Spuren. Die Presets, die Sends, der INSERT, der ARP
   und REVERB HALL setzt er per SysEx; **REVERB SHIMMER, DELAY CLOUD (FDBK 60), CHORUS FLANGER mit FDBK, EQ und
   MASTER COMP stellst du am Gerät ein** (die FX-Kette hat keine SysEx-Parameter), dann „Weiter“. `status`,
   `dbg` und `prof` vorher und nachher, die Aufnahme über die ganze Zeit.
4. Zum Schluss `crash`.
5. **Eigenes Pattern** (`--only own` oder der Knopf „Eigenes Pattern“; nicht im Standardlauf, weil das Gerät
   dabei selbst spielen muss): du startest dein Pattern am Gerät (PLAY) und drückst „Weiter“; der Runner liest
   `status`, `dbg` und `prof`, nimmt 30 s auf (`--seconds`), ohne etwas über MIDI zu senden, und liest die drei noch
   einmal. Die Knacken und Aussetzer der Aufnahme legt er auf das Loop-Raster (`bpm` aus `status`, `--loop-steps`
   16 Sechzehntel): liegen alle an einer Stelle des Loops, kommen sie vom Loop-Ende (ein zu langer Block am Takt 1,
   `audio_late` zählt dann einen je Loop, oder ein Retrigger dort), verstreut kommen sie von den Klängen selbst.
   Die Aufnahme liegt als `own.wav` bei.
   **Ohne Hand am Gerät:** mit `--scene DATEI` (`tools/devtest_scenes/*.json`) baut der Runner die Szene selbst
   auf, per SysEx: je Spur Preset, Parameter (`params`, die Namen aus `P` in `fm1_devtest.py`: LEVEL, VOICE,
   CHOR, DLY, REV, SHIM, ITYPE ...), die Steps (`TRACK_STEP`: Noten, `"tie"`, `"rest"` oder 0, oder
   `{notes, time, acc, slide, vel, hit, accent}`; `hit` / `accent` sind die Lane-Masken des Drum-Grids), LEN und
   DIV 1/16, das Tempo; oder `"project": 0..3` lädt ein gespeichertes Projekt. Den Transport fährt er dann über
   MIDI (`--transport midi`, mit einer Szene der Default): CLOCK per SysEx auf USB, MIDI-Clock im Tempo der Szene,
   Start, die Aufnahme, Stop, CLOCK wieder zurück (`--transport hand`: du drückst PLAY wie oben). Nur die FX-Kette
   (DELAY- und CHORUS-Typ, EQ, COMP) bleibt, wie sie am Gerät steht: sie hat keine SysEx-Parameter.
   `tools/devtest_scenes/loop_click.json` ist die Szene zum Knacken am Loop-Ende (ACID SQUELCH, WSHAPE WARM PAD,
   NOISE WIND, VDRUM ELECTRO, die Sends an).

Jede Aufnahme wird analysiert (numpy): **Aussetzer** (Läufe gleicher Frames länger als ein Block von 32, exakte
Nullen eingeschlossen, wo davor Signal war und, wenn es ein Host-Render gibt, wo der Host dort Signal hat),
**Knacken** (ein Sample-Sprung in einem 64-Frame-Fenster, der das Fünffache des größten Sprungs der 0,25 s davor
ist, mindestens 256 Einheiten; das Modell ist `tests/regress.c chk_steal_fade`; ein harter Anschlag in einer
leisen Stelle kann mitzählen, das Verhältnis steht im JSON), Spitze, RMS und DC-Versatz, ein Spektrum (FFT), und
für die Preset-Zeilen der **Abstand zum Host-Render** derselben Töne (`tests/hostsim.c` mit `CHORD=8
CHORD_HOLD=10 PRESET=1`, gebaut nach `build/host/`, wenn `build/gen` da ist): die Spektren in dB, jedes um seinen
Mittelwert verschoben, als RMS-Differenz, und die Pegeldifferenz in dB. Der Abstand ist ein Maß, keine
Bit-Identität: ein paar dB sind normal (andere Seeds, der Limiter), 15 dB und mehr heißen „anderer Klang“.

## Installieren und starten

```bash
pip install mido python-rtmidi pyserial sounddevice numpy
python3 tools/fm1_devtest.py
```

Die Seite öffnet sich unter `http://127.0.0.1:<port>/` (der Port steht im Terminal; `--port 8080` legt ihn fest,
`--no-open` öffnet keinen Browser). Oben siehst du die drei Verbindungen mit den Gerätenamen, dann die Läufe
mit „Alles starten“ oder einzeln, die Liste der Zeilen mit Ampel, CPU, `audio_late`, `voices_shed`, Aussetzern,
Knacken und dem Host-Abstand; ein Klick auf eine Zeile zeigt die `prof`-Stufen als Balken (das schlechteste
Halbpuffer in Prozent von 2,9 ms), die Wellenform mit Aussetzern (rot) und Knacken (gelb) und das Spektrum. Die
Konsole unten zeigt die rohen `status` / `prof` / `fpu`-Ausgaben und nimmt eigene Befehle an (`help` listet sie).
Export: JSON, CSV und der Markdown-Block.

Ohne Seite:

```bash
python3 tools/fm1_devtest.py --headless            # alles, der Markdown-Block am Ende auf dem Terminal
python3 tools/fm1_devtest.py --headless --only fpu --only presets
python3 tools/fm1_devtest.py --dry-run --fast      # ohne Gerät: Beispieldaten, die Seite zum Ausprobieren
python3 tools/fm1_devtest.py --headless --only own  # das eigene Pattern, das am Gerät läuft, 30 s
python3 tools/fm1_devtest.py --headless --only own --scene tools/devtest_scenes/loop_click.json   # die Szene per SysEx, Transport per MIDI
```

Weitere Optionen: `--minutes 2` (Volllast kürzer), `--hold 10` (Sekunden je Preset), `--seconds 30` und
`--loop-steps 16` (das eigene Pattern: Aufnahmelänge, Loop-Länge in Sechzehnteln), `--scene DATEI` und
`--transport midi|hand` (die Szene per SysEx, der Transport über MIDI-Clock oder von Hand), `--audio NAME` (der
Audio-Eingang, ein Teil des Namens oder seine Nummer; ohne Angabe der, in dessen Namen „Felucca“ oder „FM-1“
steht), `--midi NAME`, `--console /dev/cu.usbmodem1234`, `--out ORDNER`, `--no-render` (kein Host-Render).

Die Ergebnisse liegen unter `devtest-results/<Datum-Uhrzeit>/` (nicht in git): `results.json` (alles, auch die
rohen Konsolenantworten), die Aufnahmen als WAV (`01_wshape_soft_fold.wav` ..., `fullload.wav`, `own.wav`), `results.md`
(der Markdown-Block) und `results.csv`.

**Nicht abbrechen, warten.** Die Volllast endet von selbst nach `--minutes`; erst danach liest der Runner `status`,
`prof`, `dbg` und `crash`, schreibt die Aufnahme und die Ergebnisse und setzt die Spuren per SysEx zurück. Muss es
doch sein: „Abbrechen“ auf der Seite oder Ctrl-C im Terminal beenden den laufenden Schritt sauber (die Aufnahme bis
dahin, `prof` und `status` danach, die Ergebnisse geschrieben, CLOCK zurückgestellt), Stand dann „abgebrochen“.

## Am Gerät und am Computer

- MENU > SYSTEM > **USB SERIAL ON** (ab Werk ON). Ohne die Konsole läuft der Rest, aber ohne `status`, `prof`
  und `fpu`.
- Der USB-Audio-Eingang muss mit **44,1 kHz** geöffnet werden; der Runner tut das (bei 48 kHz würde die Firmware
  resampeln, und die Aufnahme wäre nicht mehr Bit für Bit die des DAC). Wenn ein anderes Programm (DAW, die
  Systemeinstellungen) den Eingang auf 48 kHz gestellt hat, schließe es vorher.
- `screen` (oder ein anderes Terminal auf dem seriellen Port) **vorher beenden**: der Port ist exklusiv. Ebenso
  den Web-Editor und den Installer schließen: der MIDI-Port ist nur einmal zu haben.
- Direkt am Computer einstecken, ein Datenkabel (kein reines Ladekabel), kein Hub.
- Das Gerät frisch gestartet, 2ND CORE so, wie du messen willst (MENU > SYSTEM; der Runner liest `cpu2_set` und
  `cpu2` in `status` mit, stellt es aber nicht um). Für die Vergleichbarkeit der Preset-Zeilen mit den
  Erwartungen in CHECKLISTE.md ist es egal: ein Part läuft ganz auf einem Kern.
- Der MASTER-Regler ändert den USB-Pegel (MENU > AUDIO > USB LEVEL MASTER); für vergleichbare Pegel USB LEVEL
  FIXED, oder den Regler bei jedem Lauf gleich stellen.
- macOS fragt beim ersten Start nach dem Mikrofon-Zugriff für das Terminal: zulassen, sonst nimmt sounddevice
  Stille auf.

## Was die Ergebnisse bedeuten und wohin damit

- **CPU** je Zeile: `cpu_pct + cpu2_pct` aus `status` während die 8 Töne klingen, geschrieben wie INFO sie zeigt
  („61+38“). Das ist die Spalte „gemessen“ der Tabelle in **docs/CHECKLISTE.md, Abschnitt 4**; die Zeile mit
  dem höchsten Wert sagt, welche Engine eine Stimmengrenze braucht (über 85 %).
- **`prof`** je Zeile: welche Stufe die Zeit braucht (`parts`, `fx`, `master`, `wait`, `p1..p4`), `max_pct` ist das
  schlechteste Halbpuffer. Das ist das, was MESSLAUF_1.md unter „Noch offen“ für Schritt 2 verlangt.
- **`audio_late`** (Differenz vorher / nachher): Halbpuffer, die der DMA überholt hat, jedes ein Knacken. Ziel 0,
  besonders nach den 5 Minuten Volllast (MESSLAUF_1.md, Schritt 3). **`voices_shed`**: Stimmen, die die Firmware
  über 85 % weggenommen hat. Beides rot bzw. gelb in der Ampel; **rot** auch bei einem Aussetzer in der Aufnahme
  oder einem `crash`-Eintrag.
- **Aussetzer / Knacken in der Aufnahme**: unabhängig von den Zählern der Firmware, aus dem Signal. Ein Aussetzer
  ohne `audio_late` kann auch der USB-Eingang auf dem Computer sein (`uac_underruns` in `status`, und der Runner
  meldet eigene Überläufe des Audio-Eingangs als Meldung).
- **`fpu`**: `fpu_den_ns10` gegen `fpu_fmac_ns10` (Faktor 10 bis 100 hieße: die FPU wird bei subnormalen Zahlen
  langsam), `fpu_den` 0 behalten / 1 auf null / 2 anderes. Davon hängt Phase 1.4 des Audio-Plans ab.
- Der Markdown-Block (`results.md`, oder „Markdown kopieren“ auf der Seite) hat die Überschriften von
  **docs/MESSLAUF_1.md** („Ergebnisse“) und kann dort als neuer Stand eingefügt werden; die CPU-Spalte gehört in
  CHECKLISTE.md.

## Was er nicht testen kann

- Den **Lautsprecher**, den Kopfhörerausgang, den Akku: die Aufnahme ist der digitale Master vor dem Analogteil.
- Das **Display**, die LEDs, die Tasten und Knöpfe, das Gefühl beim Spielen: die Konsole kennt noch kein `key` /
  `enc`, und `inp` liest nur den Scan mit. Punch-ins, FX halten, KEY live wechseln, die Szene von Hand (TESTLISTE K)
  bleiben beim Spielen am Gerät.
- Die **FX-Kette** (DELAY CLOUD, CHORUS FLANGER, EQ, MASTER COMP): sie hat keine SysEx-Parameter, du stellst sie vor
  der Volllast ein und danach wieder zurück (die Seite sagt es). Was er per SysEx setzt, setzt er auch zurück: vor den
  Preset-Zeilen und nach der Volllast stehen ARP, Sends und INSERT der vier Spuren auf 0, sonst messen die Zeilen den
  Arp und die Sends des vorigen Laufs mit (`fx max %` in der Tabelle zeigt, ob die Kette noch an ist: ohne Sends
  3 bis 5 %).
- 2ND CORE OFF gegen ON: der Runner schaltet nichts um (`MENU_SET` könnte es, gilt aber erst ab dem nächsten
  Start). Zweimal laufen lassen, dazwischen umstellen und neu starten.
- **Nichts hier installiert Firmware.** Der Runner sendet keine Update-SysEx, kein `uboot`, keine
  Flash-Schreibbefehle; `PRESET`, `TRACK_PARAM` und `SET` ändern nur den Klang im RAM wie ein Knopfdruck
  (ein gespeichertes Projekt bleibt, bis du speicherst).

## Ohne Gerät

`tests/devtest_test.py` (in `tests/run_tests.sh`) prüft die Analyse an synthetischen Signalen und an
Host-Renders, die Konsolen-Parser an echten Ausgaben, die Szenen-Zeiten und einen Trockenlauf des Ganzen; nichts
davon berührt Hardware. `--dry-run --fast` startet die Seite mit Beispieldaten (eine Aufnahme aus Sinustönen mit
einem eingebauten Aussetzer bei 3 s und einem Knacken bei 5 s), um die Seite zu sehen.
