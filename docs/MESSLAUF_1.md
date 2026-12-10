# Messlauf 1: wo die Zeit im Audio-Interrupt hingeht (Phase 0.6 des Audio-Plans)

Diese Firmware ist die normale Firmware vom Branch `claude/audio-measure` (ab Commit `5fc3343`) mit einem
Profil im Audio-Interrupt (`firmware/src/aprof.c`, immer an, unter 1 % der ISR-Kosten) und drei neuen Werten an
der Konsole. Nichts am Loader, Boot-Guard, an der Paket-Identität oder am OTA-Pfad ist angefasst. Sie wird
genauso installiert wie jede andere (Installer, `build/felucca.fwsc`). Trotzdem gilt: **ohne Recovery-Hardware
ist jede Installation möglicherweise endgültig.** Der Rückweg, solange die Firmware startet, ist der Installer
mit „Return to official V15“ (docs/ERSTER_FLASH.md, Abschnitt Rückweg).

Vorher am Mac: `./build.sh` (Docker), dann `sh tests/run_tests.sh` im Hintergrund, letzte Zeile muss
`ALL HOST TESTS PASSED` sein. Das Build-Protokoll muss `image 574724 B` (oder nahe dran) und `register access: hal/
only` zeigen; `python3 tests/target_budget.py build/felucca.dis tests/target_budget.txt` ohne `OVER`.

## Die Konsole

MENU > SYSTEM > USB SERIAL steht ab Werk auf ON. Am Mac mit USB-Kabel:

```bash
ls /dev/cu.usbmodem*
```

```bash
screen /dev/cu.usbmodemXXXX
```

(die Baudrate ist egal; `screen` beenden mit Ctrl-A, dann K, dann Y). Befehle: `help`, `status`, `prof`, `dbg`, `fpu`.

- `status` druckt `name value` Zeilen. Für diesen Lauf zählen: `cpu_pct` (dieser Core, Warten auf den zweiten
  eingeschlossen), `cpu2_pct` (die Parts des zweiten Cores), `audio_late` (Halbpuffer, die der DMA überholt hat:
  jeder ein Knacken), `audio_max_us`, `cpu2_stack` (Bytes des CPU1-Stacks, die je benutzt wurden; der Stack hat
  2816), `voices_shed`, `nested`.
- `prof` druckt pro Stufe eine Zeile `name avg_us max_us max_pct`: `ev` (Events / Sequencer), `parts` (die Parts
  dieses Cores), `wait` (Warten auf den zweiten Core), `fx` (die FX-Busse), `master`, `out` (Rest von audio_block),
  `p1..p4` (jeder Part, egal auf welchem Core). `max_pct` ist das schlechteste Halbpuffer als Anteil von 2,9 ms.
  **Jeder Aufruf setzt die Zählung zurück**: also `prof` tippen, die Szene spielen, wieder `prof`.
- INFO (MENU > SYSTEM > INFO) zeigt in der CPU-Zeile `61+38`, wenn der zweite Core an ist: dieser Core + der zweite.

## Protokoll

Bitte die Konsolenausgabe als Text kopieren (nicht abtippen) und mir mit der Nummer des Schritts schicken.

### 1. Leerlauf

- [ ] Gerät frisch gestartet, nichts gedrückt, 2ND CORE wie eingestellt (ab Werk OFF auf `claude/audio-measure`; seit
      Phase 1, `claude/audio-correct-cpu2`, ab Werk ON). `status`, dann `prof`,
      30 s warten, `prof`.
- [ ] `fpu` (erst nach 30 s, vorher sagt es das): die FPU-Sonde aus INFO mit einer neuen Messung (Phase 1.4):
      `fpu_den_ns10` gegen `fpu_fmac_ns10` sagt, ob der FPU bei subnormalen Zahlen langsamer wird (Faktor 10 bis
      100 wäre üblich), `fpu_den` ob er sie behält (0), auf null setzt (1) oder etwas anderes tut (2). Davon hängt ab,
      ob die Filter- und Hallzustände eine Untergrenze brauchen. Dasselbe zeigt INFO > OCT+ als Meldung
      („FPU OK DEN x1.0“ oder „FPU OK DEN FLUSHED“).

### 2. Eine Engine, 8 Töne (die Tabelle aus CHECKLISTE.md, Abschnitt 4)

Pro Zeile: Preset laden, `prof`, 8 Tasten 10 s halten, loslassen, `prof`, dazu die INFO-CPU-Zahl.

- [ ] WSHAPE SOFT FOLD
- [ ] HRMNC AIR PAD (AUX 30)
- [ ] PRTCL DUST CLOUD
- [ ] WTABLE WAVE SCAN
- [ ] SWARM SAW CLOUD
- [ ] VDRUM, ein Kit, alle 8 Lanes schnell hintereinander

### 3. Volllast (TESTLISTE.md, Abschnitt K), 5 Minuten, einmal je Core-Einstellung

Szene: vier Spuren laufen, Spur 1 SWARM mit vollen Akkorden (POLY) und ARP, Spur 2 PRTCL, Spur 3 GRAIN, Spur 4
VDRUM; REVERB SHIMMER, DELAY CLOUD (FDBK 60), CHORUS FLANGER mit FDBK, INSERT an, EQ alle Bänder, MASTER COMP;
dazu FX halten und Punch-ins drücken, KEY live wechseln, am Ende einen großen Akkord auf allen Spuren.

- [ ] **2ND CORE OFF**: `prof`, 5 Minuten spielen, `prof`, `status`.
- [ ] **2ND CORE ON** (MENU > SYSTEM, dann neu starten): dasselbe, `prof`, 5 Minuten, `prof`, `status`.
- [ ] Knackt es, fallen Töne weg (`voices_shed` steigt), hakt das Display? Welche Kombination löst es aus?

### 4. Automation über MIDI-CC (ein Pfad, den der Register-Lint markiert hat)

- [ ] Mit laufendem Sequencer und REC auf einer Spur per MIDI-Controller einen CC drehen (Cutoff), 1 Minute; dann
      `status`: `audio_late` und `nested` dürfen nicht gestiegen sein, `crash` muss leer bleiben.

### 5. Danach

- [ ] `crash` (die Konsole): muss „no crash record“ zeigen, oder denselben Stand wie vor dem Lauf.
- [ ] Die Werte aus Schritt 2 in die Tabelle in CHECKLISTE.md, Abschnitt 4, eintragen (Spalte „gemessen“).

Was ich damit mache: die Zahlen je Stufe (`parts`, `fx`, `master`, `wait`) ordnen Phase 2 des Plans; `cpu2_stack`
entscheidet 1.8 (Stack vergrößern bei unter 25 % Reserve); `audio_late` über 5 Minuten ist die Messlatte für
Lauf 2 nach Phase 2 (Ziel 0, und die CPU-Spitze deutlich unter 85 %).
