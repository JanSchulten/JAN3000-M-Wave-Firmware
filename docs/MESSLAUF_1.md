# Messlauf 1: wo die Zeit im Audio-Interrupt hingeht (Phase 0.6 des Audio-Plans)

Diese Firmware ist die normale Firmware vom Branch `claude/audio-measure` (ab Commit `5fc3343`) mit einem
Profil im Audio-Interrupt (`firmware/src/aprof.c`, immer an, unter 1 % der ISR-Kosten) und drei neuen Werten an
der Konsole. Nichts am Loader, Boot-Guard, an der Paket-Identität oder am OTA-Pfad ist angefasst. Sie wird
genauso installiert wie jede andere (Installer, `build/felucca.fwsc`). Trotzdem gilt: **ohne Recovery-Hardware
ist jede Installation möglicherweise endgültig.** Der Rückweg, solange die Firmware startet, ist der Installer
mit „Return to official V15“ (docs/ERSTER_FLASH.md, Abschnitt Rückweg).

Vorher am Mac: `./build.sh` (Docker), dann `sh tests/run_tests.sh` im Hintergrund, letzte Zeile muss
`ALL HOST TESTS PASSED` sein. Das Build-Protokoll muss `image 574724 B` (oder nahe dran; auf `claude/audio-perf`
f03a1ba nach den Phasen 1 bis 3: `image 579436 B`) und `register access: hal/ only` zeigen;
`python3 tests/target_budget.py build/felucca.dis tests/target_budget.txt` ohne `OVER`.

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

- [x] WSHAPE SOFT FOLD
- [x] HRMNC AIR PAD (AUX 30)
- [x] PRTCL DUST CLOUD
- [x] WTABLE WAVE SCAN
- [x] SWARM SAW CLOUD
- [x] VDRUM, ein Kit, alle 8 Lanes schnell hintereinander

Erledigt am 2026-12-12 durch `tools/fm1_devtest.py` (unten, Ergebnisse).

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

## Ergebnisse (Stand 2026-12-11)

Gelaufen auf dem Gerät mit der Firmware von `claude/audio-perf` (Phasen 0 bis 3.2 des Audio-Plans), 2ND CORE ON:

| Wert | gemessen | Bedeutung |
| --- | --- | --- |
| INFO > CPU | 60+10 | vier Instrumente und FX: dieser Kern 60 %, die Parts des zweiten Kerns 10 % (`cpu_pct`, `cpu2_pct`) |
| `cpu2_stack` | 844 | Bytes des CPU1-Stacks, die je benutzt wurden, von 2816: 70 % Reserve, 1.8 (größerer Stack) entfällt |
| `cpu2_blocks` | 1,96 Millionen | Blöcke, in denen der zweite Kern Parts gerendert hat, ohne Lesefehler und ohne Fault |
| `fpu_state` | 1 (OK) | die exakten Prüfungen und der Waveshaper-Hash bitgleich mit dem Host |
| `fpu_fmac_ns10` | 335 | Float-Multiply-Add 33,5 ns je Glied der Kette |
| `fpu_imac_ns10` | 282 | Integer-Multiply-Add 28,2 ns |
| `fpu_fdiv_ns10` | 309 | Float-Division 30,9 ns |
| `fpu_ws_pm` | 45 | eine WSHAPE-Stimme 4,5 % der Audio-Zeit (erster Lauf vor dem Audio-Plan: 6,3 %) |

Die Zahlen stehen auch in `.claude/skills/fm1-firmware/references/hardware.md` (der zweite Kern, die FPU).

Noch offen nach dem 2026-12-11 (erledigt am 2026-12-12, unten): Schritt 2 je Zeile, die DEN-Zeilen von `fpu`,
Schritt 3 mit `audio_late`, Schritt 5. Weiter offen: Schritt 3 mit 2ND CORE OFF, Schritt 4 (CC-Automation von Hand;
der Läufer fährt CC 74 / 91 / 93 / 94 in der Volllast mit).

## Ergebnisse (Stand 2026-12-12, tools/fm1_devtest.py, zwei Läufe)

Gelaufen mit dem Device-Test-Runner (docs/DEVTEST.md) am Mac über das USB-Kabel: Presets per SysEx, Noten per MIDI,
`status` / `prof` / `fpu` / `dbg` / `crash` über die Konsole, die Aufnahme über den USB-Audio-Eingang; Firmware
b92fe47 (`claude/eager-franklin-tulzav`, Phasen 0 bis 3.2 plus idle2), 2ND CORE ON. Zwei Läufe hintereinander; die
Preset-Zeilen des zweiten sind ungültig (das Gerät hatte noch ARP, Sends, INSERT und die FX-Kette der ersten Volllast:
`fx` 24 % in jeder Zeile, 66 bis 74 weggenommene Stimmen, weil der Arp dauernd neu anschlägt; der Läufer setzt die
Spuren seitdem vorher zurück). Die Volllast gab es zweimal.

### 2. Eine Engine, 8 Töne (Lauf 1, die Kette aus)

Ein Halbpuffer sind 128 Samples, 2,9 ms; `max %` ist der schlimmste Halbpuffer der 10 s, `avg` das Mittel in us.

| Preset | INFO CPU | `parts` avg / max us | `parts` max % | `fx` | `master` | `out` | `ev` | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| WSHAPE SOFT FOLD | 63+0 | 940 / 1 568 | 54 | 3 % | 5 % | 17 % | 8 % | 0 | 0 |
| HRMNC BRIGHT LEAD (mono) | 39+0 | 609 / 847 | 29 | 4 | 5 | 9 | 9 | 0 | 0 |
| HRMNC DRAWBARS (AUX 127) | 76+0 | 1 530 / 2 480 | 85 | 3 | 5 | 9 | 8 | 2 | 2 |
| HRMNC AIR PAD (AUX 30) | 60+0 | 1 300 / 4 547 | **156** | 4 | 5 | 9 | 8 | 6 | 6 |
| PRTCL DUST CLOUD | 74+0 | 1 522 / 2 790 | 96 | 3 | 5 | 9 | 8 | 3 | 3 |
| WTABLE WAVE SCAN | 73+0 | 1 468 / 2 810 | 96 | 3 | 4 | 9 | 8 | 3 | 3 |
| SWARM SAW CLOUD | 69+0 | 1 407 / 2 471 | 85 | 3 | 5 | 9 | 8 | 3 | 3 |
| VDRUM Kit 1, 8 Lanes | 35+0 | 531 / 780 | 26 | 4 | 5 | 9 | 8 | 0 | 0 |

Aufnahme: keine Aussetzer, kein Knacken in allen acht Zeilen. Was die Zahlen sagen:

- **Der Akkord passt nicht in den Halbpuffer.** Eine HRMNC-Stimme mit OUT und AUX kostet 0,56 ms (19 % eines Halbpuffers:
  24 plus 12 Teiltöne, je Sample vier FPU-Operationen à 33,7 ns), PRTCL und WTABLE 12 %, SWARM und HRMNC auf AUX allein
  10,6 %, WSHAPE 6,7 %, eine VDRUM-Lane 3,3 %. Acht AIR-PAD-Stimmen sind 156 %, zweimal über 85 % hintereinander, also
  nimmt audio.c Stimmen weg (`voices_shed`), und zwar gehaltene, bis es passt: von den 8 Tönen bleiben 2 bis 5. Der
  INFO-Mittelwert (60 %) zeigt nur den ausgedünnten Akkord. `audio_late` zählt dabei die Halbpuffer, die der DMA vor dem
  Ausdünnen überholt hat.
- **Der zweite Kern hilft dabei nicht:** `cpu2_pct` 0 in jeder Zeile, weil `mix_split` nur ganze Parts verteilt. Mit
  einer Teilung pro Stimme (DUALCORE_PLAN Schritt 7) wären es 2 x 78 %: das ist Phase 2.8.
- `out` 9 % (17 % bei der ersten Zeile, als der USB-Strom anlief) ist die Aufnahme selbst: `uac_tap` kopiert jeden
  Block in den USB-Ring, dazu Scope, Click-Prüfung und die 24-Bit-Schiebung. Ohne laufende Aufnahme entfällt der
  größte Teil; beim nächsten Lauf einmal mit `--audio none` gegenmessen.
- `ev` 8 % (70 bis 85 us) ohne laufenden Sequencer: die Events, LFOs und die Modmatrix je Block. Klein, aber konstant.
- `fx` 3 bis 4 % und `master` 5 % bei Kette aus: die Sleeps aus idle2 / idle3 greifen.

### 3. Volllast (TESTLISTE.md, Abschnitt K), 5 Minuten, 2ND CORE ON, zweimal

SWARM mit Akkorden und Arp, PRTCL, GRAIN, VDRUM; REV 60 / DLY 50 / SHIM 40 / INSERT auf allen vier; DELAY CLOUD FDBK
60, CHORUS FLANGER, HALL, EQ, MASTER COMP; CC-Sweeps alle 50 ms; der große Akkord am Ende. 5 Minuten sind ~103 000
Halbpuffer.

| Wert | Lauf 1 | Lauf 2 | Bedeutung |
| --- | --- | --- | --- |
| INFO > CPU | 74+19 | 77+23 | dieser Kern + die Parts des zweiten (`cpu_pct`, `cpu2_pct`) |
| `audio_late` | 3 626 (3,5 %) | 10 038 (9,7 %) | Halbpuffer, die der DMA überholt hat (Ziel 0) |
| `voices_shed` | 4 850 | 4 668 | weggenommene Stimmen |
| `audio_max_us` | 4 917 | 4 917 | der längste Halbpuffer: 170 % |
| `cpu2_stack` | 676 | 676 | von 2 816 B: 76 % Reserve, 1.8 bleibt entschieden (Stack bleibt) |
| `cpu2_blocks` | 392 420 | 758 857 | der zweite Kern lief ohne Lesefehler, ohne Fault |
| `nested` | 2 317 382 | 2 287 148 | TIMER5-Ticks im Audio-Interrupt: 10 kHz x Last, erwartet, kein Fehler |
| Aufnahme | 0 Aussetzer, 1 Knacken | 0 / 0 | die Analyse erkennt verspätete Halbpuffer nicht (siehe unten) |
| `prof` avg us | ev 142, parts 973, wait 38, fx 757, master 146, out 256 | ev 165, parts 995, wait 55, fx 791, master 168, out 260 | Summe ~2 300 us = 80 % im Mittel |
| `prof` max % | ev 22, parts 76, wait 10, fx 30, master 7, out 18 | ev 18, parts 74, wait 12, fx 30, master 7, out 16 | je Stufe für sich; die Summe der Maxima ist der 4 917-us-Halbpuffer |
| Parts avg us | p1 404, p2 663, p3 332, p4 95 | p1 432, p2 713, p3 373, p4 101 | SWARM, PRTCL, GRAIN, VDRUM |

Was die Zahlen sagen:

- **Die Kette ist die Grundlast:** `fx` 757 bis 791 us in jedem Halbpuffer (26 bis 27 %), CLOUD, FLANGER, SHIMMER,
  HALL, EQ und COMP zusammen; `master` 5 bis 7 %, `out` 9 % (die Aufnahme). Die Parts liegen bei 34 %, davon PRTCL
  (p2) allein 23 %. Mit 80 % im Mittel ist jeder Schub (ein Arp-Schlag, der große Akkord, ein CC-Sprung) ein
  überholter Halbpuffer: 3,5 bzw. 9,7 % der Halbpuffer waren spät.
- **Die Kernaufteilung ist schief:** CPU0 74 bis 77 %, CPU1 19 bis 23 %, und trotzdem `wait` bis 353 us (12 %), weil
  `mix_split` nach `ENG_VCOST` (Schätzwerte je Stimme) teilt. Nach den gemessenen Ticks (p1..p4) gehörten PRTCL und
  GRAIN (p2 + p3 = 1 000 us) auf den zweiten Kern, SWARM und VDRUM (500 us) zu Events, Kette und Master auf den
  ersten: 62 + 34 statt 74 + 19. Das ist 2.8a (die Ticks aus `aprof.c` statt `ENG_VCOST`).
- **Die Aufnahme-Analyse ist blind für `audio_late`:** ein überholter Halbpuffer spielt den alten Inhalt der Hälfte
  weiter (kein Lauf gleicher Frames, kein großer Sprung), also 0 Aussetzer trotz 10 038 späten Halbpuffern. Der Läufer
  braucht dafür den Vergleich mit dem Host-Render (die Spalten „Abstand zum Host“, erst mit `./build.sh`) oder einen
  Zähler des Geräts je Aufnahme; bis dahin ist `audio_late` die Wahrheit, nicht die Aufnahmespalte.
- Lauf 2 war schwerer als Lauf 1 (EQ auf allen vier Bändern, COMP höher, von Hand eingestellt), daher die 10 038.

### 1. `fpu` (beide Läufe gleich)

| Wert | gemessen | Bedeutung |
| --- | --- | --- |
| `fpu_state` | 1 | OK: die exakten Prüfungen und der Waveshaper-Hash bitgleich mit dem Host |
| `fpu_fmac_ns10` / `fpu_imac_ns10` / `fpu_fdiv_ns10` | 337 / 282 / 309 | 33,7 / 28,2 / 30,9 ns je Glied der Kette (wie am 2026-12-11) |
| `fpu_ws_pm` | 46 | eine WSHAPE-Stimme 4,6 % der Audio-Zeit |
| `fpu_den_ns10` | 337 | die subnormale Kette: so schnell wie die normale |
| `fpu_den` | 0 | Subnormale werden behalten (IEEE), nicht auf null gesetzt |

**Phase 1.4 ist damit geschlossen:** Subnormale kosten auf diesem FPU nichts, die Filter-, Hall-, Plaits- und
Kompressor-Zustände brauchen keine Untergrenze.

### 5. `crash`

`no crash record` nach beiden Läufen.

### Was daraus folgt (der Audio-Plan, Phase 2)

| Punkt | Entscheidung |
| --- | --- |
| 1.4 Denormals | geschlossen, keine Änderung nötig |
| 1.8 CPU1-Stack | bleibt bei 2 816 B (676 benutzt) |
| 2.3 Divides je Sample | nicht jetzt: `master` 5 %, die BLEP-Engines sind nicht der Engpass, eine Division kostet 30,9 ns wie ein MAC |
| 2.6 `-O2` für den ISR | blockiert: 1 876 B Flash frei (docs/FLASH_AUDIT.md: erst FELUCCA_UART oder Ähnliches abgeben) |
| 2.7 heißer Code im RAM | zurückgestellt: die FPU-Engines sind rechen-, nicht cache-gebunden (33,7 ns je MAC aus einer gecachten Schleife); ein Versuch lohnt erst für Integer-Engines, nach 2.8 |
| **2.8a Kernaufteilung nach gemessenen Ticks** | **erledigt** (`claude/audio-split`): `mix_split` teilt nach den Ticks des letzten Blocks je Part (`ap_part_c0/c1`, von dem Kern, der ihn hatte) und wiegt die Grundlast von CPU0 mit (`ap.fixb`: Events, Kette, Master, Out des letzten Halbpuffers, ein Viertel je Block); `ENG_VCOST` nur noch als Rückfall, wo nichts gemessen ist (erster Block, ein eben angeschlagener Akkord auf einem stillen Part, der Host). Alle vier dürfen hinüber, wenn die Grundlast überwiegt. Host-Tests: dualcore_test (die Volllast-Zahlen: mit 7 806 Ticks Grundlast gehen SWARM, PRTCL und GRAIN hinüber, 8 394 gegen 8 476), idle_test (64 000 Zufallsfälle gegen die einfache Aufzählung). Goldens unverändert. Ziel in der Volllast 62 + 34: Lauf 2 misst es |
| **2.8b Teilung pro Stimme** | **erledigt** (`claude/audio-split`, DUALCORE_PLAN Schritt 7): der Auftrag eines Blocks trägt die Stimmen einer Maske eines Parts mit (WSHAPE, HRMNC; PRTCL / SWARM / WTABLE nicht: Zufallszahlen und Cache je Part), CPU0 addiert die Puffer bitgleich und führt den Part einmal zu Ende; die Teilung je Block aus den gemessenen Ticks je Stimme. Mit beiden Kernen rechnet die Aufnahme 140 %: **AIR PAD 8 Töne klingen als 7** (4 auf CPU1 = 78 %, 3 auf CPU0 = 58,5 + 15 % = 73,5 %; alle 8 wären 78 und 93 %, über der 85-%-Linie), GLASS BELL alle 8 (68 + 83 %), PRTCL / WTABLE / SWARM wie mit einem Kern (5 / 5 / 6), keine weggenommenen Stimmen. Host-Tests: dualcore_test (39 Szenen, jede mit Stimmenmasken), voice_budget_test. Lauf 2 misst `parts` je Kern |
| **2.8c Stimmen nach Kosten** | **erledigt** (`claude/audio-split`): statt einer festen Grenze je Engine ein Kostenmodell in `voice.c` (`VOICE_PM`: je Stimme in Zehntelprozent eines Halbpuffers, aus der Tabelle oben; HRMNC nach AUX 19,5 / 17 / 10,6 %, PRTCL und WTABLE 12, SWARM 10,6, WSHAPE 6,7, VDRUM 3,3, die Integer-Engines aus `ENG_VCOST`). Eine Note über 65 % (`VOICE_LIMIT`: 80 % minus 15 % für Events, Master, Out) stiehlt wie eine neunte Note (die älteste gehaltene, nie der Bass; weitere, bis es passt), statt aufgenommen und zwei Halbpuffer später weggenommen zu werden: 8 AIR-PAD-Töne klingen als 3 von Anfang an (DRAWBARS 6, PRTCL / WTABLE 5, SWARM 6, WSHAPE und die Integer-Engines alle 8), `voices_shed` bleibt 0. Die Kette ist nicht im Modell; das Wegnehmen bleibt die Sicherung dahinter. Host-Test `tests/voice_budget_test.c` (der echte ISR mit einer Uhr, die das Modell liest: ohne Modell 8 Töne, 6 weggenommen, wie am Gerät). Goldens: die vier HRMNC-Presets mit 4-Ton-Akkorden über 65 % (AIR PAD, GLASS BELL, COMB KEYS, SPECTRAL) klingen jetzt mit 3 Stimmen. Nach 2.8b steigt die Grenze auf zwei Kerne |
| 2.9 Gerätelauf 2 | nach 2.8 dieselben Szenen mit dem Läufer, einmal mit `--audio none` für das echte `out` |
