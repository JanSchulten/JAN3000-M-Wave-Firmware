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
| 2.9 Gerätelauf 2 | am 2026-12-13 mit und ohne USB-Audio gemessen, Ergebnisse unten |
| 2.10 `mix_split()` nach dem längeren der beiden Renderpfade | am 2026-12-13 am Gerät gemessen (`claude/mix-split-critical-path`, noch nicht eingecheckt): die Grundlast von CPU0 (`ap.fixb`) ist aus der Teilung heraus, weil Events vor dem Auftrag und FX, Master und Out nach dem Zusammenführen laufen und bei jeder Teilung gleich lang sind. Ergebnisse unter Gerätelauf 3 |
| 2.11 Kettenlast im Stimmenmodell | Host-Tests grün, am Gerät gemessen in Gerätelauf 4: AIR PAD wie erwartet, die Volllast unverändert (`claude/mix-split-critical-path`): `audio.c` mittelt Events, FX, Master und Out der letzten Halbpuffer (`voice_fix_q4`, 16 Halbpuffer); was über den festen 15 % liegt, geht von der Stimmengrenze ab (`voice.c voice_over`, höchstens 40 Punkte). In der Volllast von Lauf 3 (41 %) bleiben den Stimmen damit 39 % statt 65 %. Mit zwei Kernen gilt die Grenze für den volleren Kern bei der besten Teilung statt für die Summe (`VOICE_CORE2` 68 %): ein Halbpuffer ist die feste Kette plus der längere der beiden Renderpfade. 8 AIR-PAD-Töne klingen als 6 statt 7 (die siebte nahm das Gerät in Lauf 2 und 3 weg: `voices_shed` 1), GLASS BELL weiter 8. Host-Test `voice_budget_test`: mit Kette 3 PRTCL- und 5 WSHAPE-Stimmen, mit zwei Kernen 4 AIR-PAD-Stimmen, keine weggenommen; ohne die Änderung nimmt der Schutz je 3 weg. Die Erwartung für Lauf 4 (`voices_shed` in der Volllast nahe 0) traf nicht ein, siehe unten |

## Gerätelauf 2 mit Phase 2.8 (2026-12-13)

Gemessen am selben FM-1 mit 2ND CORE ON. Die Ausgangsmessung lief auf `b92fe47`. Für den Vergleich wurde das
freigegebene Image `62010ad` (`FM-1_953`) installiert. Der Läufer lief auf `15de276`. Die Änderungen seit `62010ad`
betreffen den Läufer, seine Tests und seine Dokumentation.

### Projekt A vor der Installation

Der Läufer lud das gespeicherte Projekt A per SysEx und spielte es jeweils 30 Sekunden über MIDI-Clock ab.
120 BPM und 16 Steps ergeben rund 15 Umläufe. `playing` war in allen drei Durchgängen 1.

| USB-Audio am Gerät | INFO CPU | `audio_late` | `voices_shed` | USB-Unterläufe | Knacken / Aussetzer laut WAV | Im Loop-Raster | `prof` max % (ev / parts / wait / fx / master / out / p1 / p2 / p3 / p4) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 48 kHz, WAV 44,1 kHz | 73+28 | 256 | 535 | 958 | 18 / 0 | 7 von 18 | 17 / 19 / 52 / 30 / 7 / 17 / 20 / 14 / 17 / 19 |
| 44,1 kHz | 71+32 | 137 | 426 | 488 | 24 / 2 | 16 von 26 | 17 / 21 / 53 / 30 / 7 / 2 / 22 / 13 / 16 / 19 |
| aus | 66+28 | 111 | 402 | – | – | – | 17 / 21 / 52 / 30 / 7 / 1 / 20 / 13 / 16 / 19 |

Die 111 verspäteten Halbpuffer ohne USB-Audio belegen Überlast im Gerät. Die Häufung bei 44,1 kHz zeigt eine
wiederkehrende Phase relativ zum Aufnahmestart. Für `audio_late` liegt die Summe über die ganze Aufnahme vor.
Im 48-kHz-Durchgang stieg das Maximum seit Start auf 3 227 µs (111 % von 2 902 µs).

### Projekt A nach der Installation

| USB-Audio am Gerät | INFO CPU | `audio_late` | `voices_shed` | USB-Unterläufe | Knacken / Aussetzer laut WAV | Im Loop-Raster | `prof` max % (ev / parts / wait / fx / master / out / p1 / p2 / p3 / p4) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 44,1 kHz | 69+30 | 146 | 436 | 523 | 18 / 2 | 13 von 20 | 17 / 24 / 53 / 30 / 8 / 2 / 21 / 16 / 16 / 19 |
| aus | 68+30 | 104 | 399 | – | – | – | 16 / 21 / 52 / 30 / 7 / 1 / 20 / 14 / 16 / 19 |

Bei gleichem USB-Modus liegt `audio_late` in derselben Größenordnung wie vor dem Update (137 → 146 mit 44,1 kHz,
111 → 104 ohne USB-Audio). Der 44,1-kHz-Lauf erreichte mit 2 968 µs erneut mehr als einen ganzen Halbpuffer (102 %).
`wait` blieb bei 52–53 % Spitze und `fx` bei 30 %. Ohne USB-Audio erreicht `out` nur 1 % Spitze. Das Gerät meldete
bei allen Durchgängen `no crash record`.

### Presets und FPU

Bei allen acht Presets blieb `audio_late` mit und ohne USB-Audio bei 0. Bei HRMNC AIR PAD sank `voices_shed` von
6 auf 1 je Durchgang. Mit USB-Audio zeigte INFO `71+54`, und CPU0s `parts` erreichte 68 % Spitze (vorher 156 %
auf CPU0). Das `p1`-Maximum von 130 % summiert die Arbeit der Spur auf beiden Kernen. Ohne USB-Audio lagen die
Werte bei `70+54`, 68 % und 130 %. Der Vergleich je Preset steht in [CHECKLISTE.md](CHECKLISTE.md#4-cpu-messen-das-wichtigste).

Die FPU-Sonde meldete `fpu_state` 1. `fpu_fmac_ns10` und `fpu_den_ns10` lagen beide bei 337, `fpu_den` blieb bei 0.

### Volllast mit und ohne USB-Audio

Je fünf Minuten mit 41 164 MIDI-Ereignissen und 2ND CORE ON. DELAY CLOUD (FDBK 60), CHORUS FLANGER,
Vierband-EQ und MASTER COMP wurden am Gerät eingestellt und für beide Durchgänge beibehalten. In den Läufen
vom 12. Dezember wurden EQ und COMP von Hand unterschiedlich eingestellt. Der gespeicherte Vergleichslauf
mit `77+23` lief am FM-1 mit 48 kHz USB-Audio. Der neue Durchgang mit USB-Audio lief am FM-1 mit 44,1 kHz.

| Wert | b92fe47, erster Lauf | b92fe47, zweiter Lauf | 62010ad, USB-Audio | 62010ad, ohne USB-Audio |
| --- | --- | --- | --- | --- |
| INFO CPU | 74+19 | 77+23 | 85+44 | 82+43 |
| `audio_late` (Anteil am Soll von rund 103 400 Halbpuffern) | 3 626 (3,5 %) | 10 038 (9,7 %) | 24 154 (23,4 %) | 14 955 (14,5 %) |
| `voices_shed` | 4 850 | 4 668 | 4 371 | 4 589 |
| `audio_max_us` seit Start | 4 917 | 4 917 | 3 726 (128 %, neues Maximum) | 3 726 (Maximum aus dem vorherigen Durchgang) |
| `prof` max % (ev / parts / wait / fx / master / out) | 22 / 76 / 10 / 30 / 7 / 18 | 18 / 74 / 12 / 30 / 7 / 16 | 25 / 54 / 58 / 32 / 8 / 2 | 25 / 59 / 58 / 31 / 8 / 1 |
| `prof` p1 / p2 / p3 / p4 max % | – | – | 38 / 39 / 30 / 29 | 37 / 37 / 29 / 30 |
| `wait` avg / max µs | 38 / – | 55 / 353 | 1 114 / 1 687 | 1 058 / 1 704 |
| `fx` avg µs | 757 | 791 | 822 | 806 |
| `out` avg / max µs | 256 / – | 260 / 465 | 30 / 79 | 19 / 49 |
| Knacken / Aussetzer laut WAV | 1 / 0 | 0 / 0 | 46 / 51 | – |

Die Volllast verfehlte das Ziel von 0 verspäteten Halbpuffern in beiden Durchgängen. CPU1 arbeitete mehr als im
Referenzlauf und `wait` auf CPU0 war mit 58 % Spitze deutlich höher. Ohne USB-Audio sank `out` auf 49 µs Spitze,
während 14 955 verspätete Halbpuffer verblieben. Die WAV des USB-Durchgangs hat 294,84 s, der USB-Unterlaufzähler
stieg um 100 304. Die WAV-Markierungen enthalten damit auch mögliche USB-Artefakte. Beide Durchgänge meldeten
`no crash record`.

Die Berichte und WAVs liegen lokal in `devtest-results/20261213-165647-b92fe47-slot-a*` sowie
`devtest-results/20261213-170052-62010ad/`. `messbloecke.md` enthält die unbearbeiteten `results.md`-Blöcke
mit einer Deutung je Durchgang. Die Aufnahmen entstanden ohne Host-Referenzrender (`build/gen` fehlte).

## Gerätelauf 3 mit dem `mix_split()`-Fix (2026-12-13)

Gemessen am selben FM-1 mit 2ND CORE ON, direkt nach Gerätelauf 2. Installiert war das Paket
`jan3000-mix-split-critical-path-74041f38.fwsc` (`FM-1_953`, App-Image 581 016 B) vom Arbeitsstand des Zweigs
`claude/mix-split-critical-path` auf `15de276`. Der Vergleich ist `62010ad` aus Gerätelauf 2: dieselben Szenen,
derselbe Läufer, dieselbe von Hand eingestellte FX-Kette. Die Wertepaare zeigen `62010ad` → mit Fix.

### Projekt A ohne USB-Audio

Slot A per SysEx geladen, 30 Sekunden über MIDI-Clock, 16 Steps bei 120 BPM. `playing` 1, `uac_alt` 0.

| Wert | `62010ad` | mit Fix |
| --- | --- | --- |
| INFO CPU | 68+30 | 62+21 |
| `audio_late` | 104 | 2 |
| `voices_shed` | 399 | 2 |
| `audio_max_us` seit Start | 2 968 (102 %) | 2 729 (94 %, frisch gestartetes Gerät) |
| `wait` avg µs / max % | 955 / 52 | 41 / 12 |
| `prof` max % (ev / parts / wait / fx / master / out / p1 / p2 / p3 / p4) | 16 / 21 / 52 / 30 / 7 / 1 / 20 / 14 / 16 / 19 | 17 / 46 / 12 / 30 / 7 / 1 / 24 / 16 / 24 / 26 |

CPU0 rendert wieder selbst mit (`parts` 21 → 46 % Spitze), statt auf CPU1 zu warten (`wait` 52 → 12 %). Die
verspäteten Halbpuffer und die weggenommenen Stimmen sind damit bis auf je 2 verschwunden.

### Volllast mit und ohne USB-Audio

Je fünf Minuten mit 41 164 MIDI-Ereignissen. Der Durchgang mit USB-Audio lief am FM-1 mit 44,1 kHz.

| Wert | USB-Audio | ohne USB-Audio |
| --- | --- | --- |
| INFO CPU | 85+44 → 72+32 | 82+43 → 77+37 |
| `audio_late` (Anteil am Soll von rund 103 400 Halbpuffern) | 24 154 → 1 864 (23,4 → 1,8 %) | 14 955 → 1 634 (14,5 → 1,6 %) |
| `voices_shed` | 4 371 → 4 116 | 4 589 → 4 901 |
| `audio_max_us` seit Start | 3 726 → 3 616 (125 %, neues Maximum seit der Installation) | 3 616 (Maximum aus dem Durchgang davor) |
| `prof` max % (ev / parts / wait / fx / master / out) | 25 / 54 / 58 / 32 / 8 / 2 → 24 / 70 / 29 / 32 / 8 / 3 | 25 / 59 / 58 / 31 / 8 / 1 → 22 / 66 / 29 / 31 / 7 / 1 |
| `prof` p1 / p2 / p3 / p4 max % | 38 / 39 / 30 / 29 → 45 / 44 / 26 / 34 | 37 / 37 / 29 / 30 → 46 / 44 / 28 / 29 |
| `wait` avg / max µs | 1 114 / 1 687 → 83 / 864 | 1 058 / 1 704 → 141 / 865 |
| `fx` avg µs | 822 → 809 | 806 → 804 |
| `out` avg / max µs | 30 / 79 → 28 / 89 | 19 / 49 → 17 / 46 |
| Knacken / Aussetzer laut WAV | 46 / 51 → 11 / 2 | – |

`audio_late` fiel in beiden Durchgängen auf rund ein Zehntel, das Ziel von 0 verspäteten Halbpuffern ist aber
weiter verfehlt, und der längste Halbpuffer liegt mit 3 616 µs noch über einem ganzen (2 902 µs). `voices_shed`
blieb in der Größenordnung von Lauf 2: der Schutz nimmt in der Volllast weiter Stimmen weg. Die `wait`-Spitze
halbierte sich auf 29 %, `fx` blieb mit 31–32 % der größte feste Posten auf CPU0. Beide Durchgänge meldeten
`no crash record`.

### HRMNC AIR PAD

Acht MIDI-Töne, zehn Sekunden gehalten, AUX 30.

| USB-Audio | INFO CPU | `audio_late` | `voices_shed` | `parts` max % (CPU0) | `p1` max % (beide Kerne) |
| --- | --- | --- | --- | --- | --- |
| 44,1 kHz | 71+54 → 67+52 | 0 → 0 | 1 → 1 | 68 → 68 | 130 → 132 |
| aus | 70+54 → 66+52 | 0 → 0 | 1 → 1 | 68 → 68 | 130 → 130 |

Unverändert, wie erwartet: die Teilung je Stimme (2.8b) bestimmt diese Szene, nicht die Grundlast.

Die Berichte und WAVs liegen lokal in `devtest-results/20261213-175529-mix-split-74041f38/`; `auswertung.md`
enthält die Wertepaare und die unbearbeiteten `results.md`-Blöcke. Die Aufnahmen entstanden ohne
Host-Referenzrender. Die übrigen sieben Presets und die FPU-Sonde wurden in diesem Lauf nicht wiederholt.

## Gerätelauf 4 mit der Kettenlast im Stimmenmodell (2026-12-13)

Derselbe FM-1, 2ND CORE ON, dieselben fünf Durchgänge wie Lauf 3, dieselbe FX-Kette am Gerät. Installiert war
`jan3000-voice-chain-58cbb42-e2345a7c.fwsc` (`FM-1_953`, App-Image 581 096 B, Commit `58cbb42`). Die Wertepaare
zeigen Lauf 3 (`mix_split()`-Fix allein) → Lauf 4.

| Durchgang | INFO CPU | `audio_late` | `voices_shed` | `audio_max_us` | `wait` max % |
| --- | --- | --- | --- | --- | --- |
| Projekt A, ohne USB-Audio | 62+21 → 57+18 | 2 → 0 | 2 → 1 | 2 729 → 2 668 | 12 → 12 |
| Volllast, USB-Audio 44,1 kHz | 72+32 → 76+35 | 1 864 → 2 766 | 4 116 → 4 590 | 3 616 → 3 728 | 29 → 31 |
| Volllast, ohne USB-Audio | 77+37 → 75+34 | 1 634 → 2 053 | 4 901 → 4 574 | 3 616 → 3 840 | 29 → 30 |
| AIR PAD, USB-Audio | 67+52 → 72+53 | 0 → 0 | 1 → 0 | – | 11 → 1 |
| AIR PAD, ohne USB-Audio | 66+52 → 71+53 | 0 → 0 | 1 → 0 | – | – → 1 |

**AIR PAD.** Die Grenze je Kern greift: 8 Töne klingen als 6, der Schutz nimmt keine Stimme mehr weg, `p1` über
beide Kerne 113–116 % Spitze statt 130–132 %, `parts` auf CPU0 weiter 68–69 %.

**Projekt A.** Kein verspäteter Halbpuffer mehr, der längste Halbpuffer 2 668 µs (92 %).

**Volllast.** Keine Wirkung: `voices_shed` bleibt bei rund 4 600, `audio_late` liegt mit 2 766 und 2 053 über
Lauf 3 (die Streuung zwischen zwei Läufen desselben Stands war am 12. Dezember größer: 3 626 und 10 038). `prof`
ist praktisch gleich: ev 186 / fx 821 / master 177 / out 32 µs im Mittel (zusammen 42 % eines Halbpuffers), `parts`
978 µs, `wait` 131 µs; p1 / p2 / p3 / p4 im Mittel 532 / 790 / 406 / 121 µs. Der Grund steht in den Zählern:
`voices_given_up` stieg um 4 595, `voices_shed` um 4 590, das Modell hat also in fünf Minuten nur fünfmal eine
Stimme gestohlen, alles andere nahm der Schutz. Die Szene hat wenige Stimmen (SWARM mit ARP, eine PRTCL-Linie,
ein langer GRAIN-Ton, das VDRUM-Kit); ihre Summe im Modell bleibt auch unter der gesenkten Grenze, und je Part ist
der tiefste gehaltene Ton ohnehin geschützt. Die Last kommt hier aus den Kosten je Part, die das Modell nicht
kennt: der eine GRAIN-Ton kostet gemessen 14 % im Mittel und 28 % Spitze (`VOICE_PM` rechnet 1,2 %), das VDRUM-Kit
bis 29 %. Mit 42 % fester Kette bleibt für den volleren Kern 38 %, die Parts brauchen im Mittel 64 % zusammen.

Was daraus folgt: in der Volllast ist nicht die Stimmenaufnahme der Hebel, sondern die Kette (billiger, oder ein
Teil davon auf CPU1, wo 65 % frei sind). Die Zahlen der Integer-Engines in `VOICE_PM` (aus `ENG_VCOST` skaliert,
nie am Gerät gemessen) sind für GRAIN um eine Größenordnung zu niedrig. Ob `voice_over` am Gerät den erwarteten
Wert hat, zeigt die Konsole nicht (kein Feld für `voice_fix_q4`): belegt ist die Kettenlast im Modell nur durch
den Host-Test.

Die Berichte liegen lokal in `devtest-results/20261213-211820-voice-chain-58cbb42/`. Alle fünf Durchgänge meldeten
`no crash record`.

## Die FX-Kette Stufe für Stufe (2026-12-14)

Derselbe FM-1 mit `58cbb42`, 2ND CORE ON, die Volllast je zwei Minuten ohne USB-Audio, die FX-Kette am Gerät wie in
Lauf 3 und 4 (DELAY CLOUD, CHORUS FLANGER, EQ, COMP, REVERB HALL). Je Durchgang sendet nur ein Bus: die Sends der
vier Spuren per SysEx (REV 60, DLY 50, SHIM 40, CHOR 60 oder 0), und die Szene ohne ihre Controller-Fahrten auf den
Sends (CC für REV auf Spur 1, DLY und CHO auf Spur 2: sie überschreiben die Sends, vier erste Durchgänge mit ihnen
waren deshalb ohne Aussage und stehen nicht in der Tabelle).

| Sends | `fx` avg / max µs | Anteil am Halbpuffer (avg) | INFO CPU | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- | --- |
| keine | 114 / 179 | 4 % | 64+51 | 17 | 68 |
| nur REVERB (HALL) | 422 / 517 | 15 % | 72+46 | 131 | 1 296 |
| nur DELAY (CLOUD) | 451 / 540 | 16 % | 74+44 | 145 | 1 429 |
| nur SHIMMER | 729 / 842 | 25 % | 72+34 | 484 | 1 732 |
| nur CHORUS (FLANGER) | 789 / 912 | 27 % | 66+28 | 439 | 1 761 |
| alle vier | 787 / 913 | 27 % | 65+27 | 537 | 1 772 |
| alle vier, mit den Controller-Fahrten (die Szene wie in Lauf 4) | 786 / 899 | 27 % | 69+31 | 539 | 1 753 |
| .. dasselbe mit ROOM statt HALL | 680 / 798 | 23 % | 75+39 | 548 | 1 705 |

Was daraus folgt:

- Die Kette ruht ohne Eingang: 114 µs (4 %). Ohne FX ist die Volllast fast sauber (17 verspätete Halbpuffer und 68
  weggenommene Stimmen in zwei Minuten statt 537 und 1 772): die FX-Kette ist der Grund der Überlast.
- Ein Hall-Kern (`hall_block`) kostet rund 310 µs, 10,6 % eines Halbpuffers. Der REVERB als HALL ist einer, der
  SHIMMER ein zweiter: »nur SHIMMER« ist »nur REVERB« plus 307 µs, weil der SHIMMER in den REVERB weiterläuft.
- Der CLOUD-DELAY und der FLANGER selbst kosten je rund 30 µs. »Nur DELAY« kostet trotzdem 451 µs, weil seine Echos
  den REVERB wecken, und »nur CHORUS« kostet so viel wie alle vier zusammen: der CHORUS weckt über die Kette SHIMMER,
  DELAY und REVERB, auch wenn keine Spur dorthin sendet. In der seriellen Kette mit MIX 2 auf den Werkswerten kostet
  also ein einzelner Chorus-Send 27 % eines Halbpuffers statt rund 5 %.
- Die Schätzung aus den Kostenbudgets (HALL rund 80 % der FX-Stufe, 650 µs) war doppelt so hoch wie gemessen; die
  zwei Hall-Kerne zusammen sind es: 620 µs, 21 %.

Die Berichte liegen lokal in `devtest-results/20261214-fx-stages-58cbb42/` (`7-…` bis `12-…`, dazu `1-alles` und
`3-room-statt-hall`).

Folge (2026-12-14): die vier Busse laufen wieder nebeneinander, MIX 2 stellt die Zuführung in den REVERB ein
(`FX_KETTE_PLAN.md`, Stand oben).

### Die Busse nebeneinander, erster Stand (`910dbc0`)

Dieselben Durchgänge mit `910dbc0` am Gerät; das Projekt stammt aus der Zeit der Kette und lädt mit offenen
Zuführungen (CHR SHR DEL 127). `fx` avg µs, davor die Kette (`58cbb42`):

| Sends | Kette | `910dbc0` | INFO CPU | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- | --- |
| keine | 114 | 121 | 63+50 | 0 | 13 |
| nur REVERB (HALL) | 422 | 500 | 76+49 | 126 | 1 315 |
| nur DELAY (CLOUD) | 451 | 519 | 73+42 | 167 | 1 340 |
| nur SHIMMER | 729 | 761 | 73+36 | 643 | 1 825 |
| nur CHORUS (FLANGER) | 789 | 557 | 75+43 | 135 | 1 352 |
| alle vier | 787 | 835 | 75+36 | 652 | 1 833 |

»Nur CHORUS« spart 232 µs (der SHIMMER läuft nicht mehr mit; der REVERB bleibt über die offene Zuführung wach). Alles
mit dem REVERB wurde aber 50 bis 80 µs teurer: `chain_reverb` rechnete je Sample vier Multiplikationen statt einer,
auch bei einer Zuführung von 0 oder 127.

### Die Zuführung ohne Multiplikation bei 0 und voll (`b725c7e`)

`chain_feed`: 0 und voll ohne Multiplikation, schlafende Busse übergangen. Dieselben Durchgänge, dasselbe Projekt
(Zuführungen offen):

| Sends | Kette | `910dbc0` | `b725c7e` | INFO CPU | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- | --- | --- |
| keine | 114 | 121 | 124 | 66+51 | 2 | 59 |
| nur REVERB (HALL) | 422 | 500 | 467 | 76+50 | 137 | 1 220 |
| nur DELAY (CLOUD) | 451 | 519 | 481 | 74+44 | 132 | 1 255 |
| nur SHIMMER | 729 | 761 | 737 | 76+38 | 594 | 1 783 |
| nur CHORUS (FLANGER) | 789 | 557 | 528 | 73+43 | 136 | 1 333 |
| alle vier | 787 | 835 | 815 | 76+38 | 706 | 1 831 |

Die Korrektur holt 20 bis 40 µs zurück. Mit dem REVERB bleiben 8 bis 45 µs über der Kette, deren Grund offen ist:
die Schleife rechnet jetzt nicht mehr als die der Kette. Die Durchgänge laufen in der Überlast (`parts` schwankt von
Lauf zu Lauf um 150 µs, MASTER fiel um 20 µs, ohne dass sich dort etwas geändert hat), und der Code liegt anders im
Flash: beides kann Stufenzeiten in dieser Größe verschieben. Belegt ist nur: »nur CHORUS« 789 → 528 µs.

### Zuführungen auf 0 (`b725c7e`, MIX 2 CHR SHR DEL von Hand auf 0, REV 127)

So beginnt ein neues Projekt. Dieselben Durchgänge:

| Sends | Kette | Zuführungen offen | Zuführungen 0 | INFO CPU | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- | --- | --- |
| keine | 114 | 124 | 101 | 63+51 | 1 | 25 |
| nur REVERB (HALL) | 422 | 467 | 435 | 75+50 | 84 | 971 |
| nur DELAY (CLOUD) | 451 | 481 | 137 | 65+51 | 5 | 97 |
| nur SHIMMER | 729 | 737 | 476 | 72+46 | 118 | 1 291 |
| nur CHORUS (FLANGER) | 789 | 528 | 185 | 66+51 | 2 | 170 |
| alle vier | 787 | 815 | 777 | 74+36 | 528 | 1 756 |

- »Nur DELAY« 451 → 137 µs, »nur CHORUS« 789 → 185 µs: der REVERB schläft, die Volllast-Szene läuft damit fast sauber
  (5 und 2 verspätete Halbpuffer in zwei Minuten statt 145 und 439).
- »Nur SHIMMER« 729 → 476 µs: ein Hall-Kern statt zwei.
- »Alle vier« bleibt bei rund 780 µs und überlastet: die Szene sendet in beide Hall-Kerne. Dafür bleibt der zweite
  Schritt, die Hall-Kerne auf den zweiten Kern.

Die Berichte: `devtest-results/20261214-fx-buses-910dbc0-feeds-voll/` `…-b725c7e-feeds-voll/` und `…-b725c7e-feeds-0/`.

### Die Hall-Kerne auf CPU1 (`c2145e0`, 2026-12-14)

REVERB (HALL) und SHIMMER rechnen einen Block später und reiten im Auftrag an CPU1 mit
([DUALCORE_PLAN.md](DUALCORE_PLAN.md#die-hall-kerne-auf-cpu1-2026-12-14)). Installiert über USB-MIDI, dasselbe Projekt
(Zuführungen 0, REV 127). Dieselben Durchgänge, `fx` avg µs auf CPU0:

| Sends | Zuführungen 0 (`b725c7e`) | `c2145e0` | `parts` avg µs | INFO CPU | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- | --- | --- |
| keine | 101 | 102 | 1 556 → 1 601 | 63+51 → 60+49 | 1 → 0 | 25 → 12 |
| nur REVERB (HALL) | 435 | 128 | 1 402 → 1 661 | 75+50 → 67+44 | 84 → 54 | 971 → 149 |
| nur DELAY (CLOUD) | 137 | 148 | 1 562 → 1 586 | 65+51 → 62+49 | 5 → 1 | 97 → 37 |
| nur SHIMMER | 476 | 161 | 1 347 → 1 614 | 72+46 → 68+43 | 118 → 95 | 1 291 → 677 |
| nur CHORUS (FLANGER) | 185 | 212 | 1 538 → 1 558 | 66+51 → 65+49 | 2 → 14 | 170 → 138 |
| alle vier | 777 | 258 | 1 013 → 1 597 | 74+36 → 72+51 | 528 → 256 | 1 756 → 1 386 |

Dazu die Läufe von Gerätelauf 4 (`58cbb42`, die serielle Kette) mit `c2145e0`:

| Lauf | `fx` avg µs | INFO CPU | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- |
| Projekt A, ohne USB | 776 → 236 | 57+18 → 46+26 | 0 → 0 | 1 → 0 (gelb → grün) |
| Volllast, ohne USB | 815 → 275 | 75+34 → 74+51 | 2 053 → 891 | 4 574 → 4 212 |
| Volllast, USB-Audio | 821 → 273 | 76+35 → 75+50 | 2 766 → 1 438 | 4 590 → 4 410 |
| AIR PAD 8 Töne, ohne / mit USB | 85 → 95, 88 → 89 | 71+53 → 73+54 | 0 → 0 | 0 → 0 |

- Die Hall-Kerne sind auf CPU1: `fx` auf CPU0 fällt um 300 bis 520 µs, wo ein Hall läuft. CPU1 trägt in »alle vier«
  15 Punkte mehr (36 → 51 %).
- In der Überlast wird CPU0 dadurch nicht leerer: `mix_split` gibt Parts von CPU1 an CPU0 zurück (`parts` in »alle
  vier« 1 013 → 1 597 µs, die Summe ev + parts + wait + fx + master bleibt bei rund 2 250 µs), und das Stimmenmodell
  lässt mehr Stimmen zu. Der Gewinn zeigt sich als weniger verspätete Halbpuffer (»alle vier« halbiert, Volllast
  2 053 → 891) und weniger abgeworfene Stimmen.
- Projekt A wird grün; AIR PAD bleibt, wie es war (die geänderte Stimmenaufteilung ändert dort nichts).
- »Nur DELAY« und »nur CHORUS« (der REVERB schläft) liegen 11 und 27 µs über `b725c7e`; »keine« ist gleich. Der Grund
  ist nicht geklärt (der schlafende Hall rechnet jetzt zwei Kopien von 128 B mehr; die Läufe streuen in dieser Größe).
- Zweiter Kern: `cpu2_gave_up` 0, `cpu2_bad` 0, FPU ok, Stack höchstens 960 von 2 816 B, kein Absturz.
- Die Volllast bleibt rot: Dort bindet das Stimmenmodell nicht (rund 4 200 abgeworfene Stimmen in fünf Minuten, die
  Volllast-Durchgänge laufen fünf, die Stufenläufe zwei Minuten); die FX-Kette ist als Hebel damit ausgeschöpft.
- Das Modell selbst greift etwas öfter: `voices_given_up` minus `voices_shed` (die eigenen Übernahmen des Modells) 68
  und 64 statt rund 5 in Gerätelauf 4, die Hall-Last auf CPU1 zählt mit.

Die Berichte: `devtest-results/20261214-hall-c1-c2145e0/` (Stufen) und `devtest-results/20261214-140153-hall-c1-c2145e0/`.

## Warum das Stimmenmodell in der Volllast nicht greift (2026-12-14)

Die Volllast-Szene (`fullload_scene`, Seed 1, fünf Minuten) am Host nachgespielt: hostsim mit den vier Presets, den
Sends, dem INSERT, dem ARP und HALL, die Profil-Hooks der Firmware (`aprof.c AP_TICKS`) auf dem Befehlszähler des Kernels.
Je Block die Befehle der Events und jedes Parts und die klingenden Stimmen; die Mittel je Part auf die Mittel des Geräts
(`c2145e0`, ohne USB) umgerechnet. Werkzeug und Auswertung liegen lokal in `build/device-test/fullload-replay/`.
Die Nachbildung trifft das Gerät: CPU0 im Mittel 77 % (Gerät 79 %), 3,7 % der Halbpuffer über 85 % (Gerät: die Bremse in
4,1 %), Spitze zu Mittel je Part 1,5 bis 2,6 (Gerät 1,6 bis 3,0).

**1. Das Modell verweigert in dieser Szene nie eine Stimme.** Am Host mit dem festen Anteil und der Hall-Last des Geräts
(22,7 und 21,4 %) keine einzige: die 1 150 Übernahmen sind die gewöhnlichen innerhalb eines Parts und mit und ohne
Grenze gleich. Seine Schätzung: der vollere Kern 45 %, mit dem festen Anteil 68 %, unter seiner Grenze von 83 %.

**2. Die Tabelle liegt in beide Richtungen daneben.** Je Part im Mittel, Tabelle (Stimmen × `VOICE_PM`) gegen gemessen:

| Part | Stimmen im Mittel | Tabelle | gemessen |
| --- | --- | --- | --- |
| SWARM mit ARP | 3,6 | 38,5 % | 26,6 % |
| PRTCL-Linie | 1,8 | 21,5 % | 27,1 % |
| GRAIN, ein langer Ton | 1,0 | 1,2 % | 17,5 % |
| VDRUM-Kit | 1,2 Lanes | 4,0 % | 9,6 % |

GRAIN ist der größte Fehler und einer der Art: sein Grain-Pool gehört dem Part, die Stimmen teilen ihn
(`eng_grain.c`: GR_NG je Part, durch GR_LOAD_MAX begrenzt), die Kosten hängen an DENS und SIZE, nicht an der Zahl der
Stimmen; »8 Töne geteilt durch 8« (`ENG_VCOST`) macht daraus 1,2 % je Stimme. SWARM steht zu hoch, weil die Werte
der FPU-Engines aus dem schlimmsten Halbpuffer stammen, die der Integer-Engines aus Schätzungen: zwei verschiedene
Grundlagen in einer Tabelle.

> Nachtrag (die Messung je Engine, [unten](#kosten-je-engine-am-gerät-und-das-neue-stimmenmodell-2026-12-14)): Die
> Erklärung mit dem Pool stimmt nicht. GRAIN kostet am Gerät 4,3 % je Stimme und dazu die festen Kosten des Parts wie
> jede andere Engine; falsch war die geschätzte Zahl selbst. Die Spalte »gemessen« ist außerdem nicht sauber: Am Gerät
> hatte die Bremse schon Stimmen abgeworfen (4 200 in fünf Minuten), die Nachbildung zählt die Stimmen ohne Bremse.
> Deshalb wirkt SWARM dort billiger, als es ist.

**3. Auch mit richtigen Zahlen bliebe es knapp.** Mit GRAIN als Kosten des Parts (17,9 %, solange er klingt) stünde
das Modell im Mittel bei 55 + 22,7 = 78 %, im oberen Zehntel an seiner Grenze. Die Grenze (83 %) liegt aber nur
2 Punkte unter der Bremse (85 % in zwei Halbpuffern hintereinander), und die Halbpuffer von CPU0 streuen: Median 78 %,
90 % unter 82, 99 % unter 91. In den Halbpuffern über 85 % liegen alle Parts etwas höher (je rund 50 µs) und die
Events deutlich (Stimmstarts: ein Block mit Akkorden auf allen vier Spuren kostet am Host 19-mal einen ohne Ereignis,
Noten auf PRTCL und VDRUM das 9-fache, Controller-Fahrten das 4,5-fache, die Arp-Schritte (intern, ohne MIDI) bis zum
48-fachen; das Modell kennt diese Kosten nicht, sie fallen auf CPU0 an).
Verschoben um x Punkte bei gleicher Streuung (Nachbildung):

| CPU0 im Mittel | über 85 % | zwei hintereinander | über 100 % |
| --- | --- | --- | --- |
| 77,4 % (heute) | 3,7 % | 223 | 249 |
| 73,4 % | 1,5 % | 20 | 156 |
| 69,4 % | 0,8 % | 10 | 97 |
| 65,4 % | 0,4 % | 4 | 60 |

Die Halbpuffer über 100 % (am Gerät `audio_late`, 891) folgen langsam: sie kommen aus seltenen großen Spitzen. Diese
Spalte ist die unsicherste der Nachbildung (die Events des Geräts haben einen großen festen Anteil, ihre Spitzen sind
mit dem Mittel umgerechnet).

**Was folgt.** Die Bremse nimmt zuerst ausklingende Stimmen (`shed_voice`), die rund 4 200 Abwürfe in fünf Minuten sind
also vermutlich meist Ausklänge des Arps und der Linie (nicht gemessen: der Zähler trennt nicht). Hörbar sind eher die
verspäteten Halbpuffer (0,9 %). Wege:
1. Die Tabelle auf eine Grundlage stellen (das Mittel je Stimme), GRAIN als Kosten des Parts: das Modell schätzt dann
   richtig, greift aber erst an seiner Grenze.
2. Die Grenze senken (`VOICE_CORE2`), so dass das Mittel 6 bis 8 Punkte unter der Bremse liegt: kaum noch Abwürfe,
   aber weniger Stimmen überall.
3. Die Kosten messen statt schätzen: je Part aus den Ticks, die `mix_split` schon hat (Grundkosten des Parts und je
   Stimme), so kennt das Modell auch GRAIN, INSERT und EQ; größerer Umbau, am Host nicht mehr deterministisch.
4. Hinnehmen und nach `audio_late` urteilen.

## Kosten je Engine am Gerät und das neue Stimmenmodell (2026-12-14)

Gemessen mit `build/device-test/engine_cost_runner.py` am installierten `c2145e0`, ohne neue Firmware: Spur 1, alle
Spuren ohne ARP, Sends und INSERT, je Engine das teuerste POLY-Preset am Host (`ecost.c`, alle Presets mit 4 Tönen).
Erst ein Ton, dann vier (60 64 67 71), je 7 s gehalten; `prof` 1,2 s nach dem Anschlag zurückgesetzt und 5 s später
gelesen (rund 1 760 Halbpuffer), die Stufe `p1` des Parts (bei geteilten Stimmen die Ticks beider Kerne). Wie viele
Stimmen klingen, sagt der Host mit denselben Zeilen (GRAIN und PHYS höchstens 3, ACID einstimmig). DRUM und VDRUM: die
Schläge von `vdrum_scene` (8 Lanes im Abstand einer 1/16) über die klingenden Lanes. Keine Stimme abgeworfen oder
übernommen. Auf Spur 1 lief ein EQ-Band (L.SHF +6,5 dB, mit `memr` gelesen: `build/device-test/read_eq.py`); drei
Zeilen auf Spur 2 ohne EQ wiederholt: 50 bis 59 µs weniger, je Stimme gleich. Ein EQ-Band kostet also 1,9 %, das ist
unten abgezogen. Ergebnisse: `devtest-results/20261214-engine-cost` und `…-engine-cost-track2`.

Eine Stimme ist die Steigung von einem zu vier Tönen, die eigenen Kosten des Parts das, was ein Ton darüber hinaus
kostet. Alles im Mittel, in Prozent eines Halbpuffers (2 902 µs):

| Engine (Preset) | 1 Ton µs | 4 Töne µs | Stimmen | Part eigen | je Stimme | bisher je Stimme |
| --- | --- | --- | --- | --- | --- | --- |
| ANALOG PWM STR | 301 | 630 | 1 / 4 | 4,7 | 3,8 | 2,2 |
| ANALOG PWM STR mit INSERT SOFT | 402 | 725 | 1 / 4 | 8,2 | 3,7 | |
| LOFI ARP 8BIT | 211 | 306 | 1 / 4 | 4,3 | 1,1 | 1,0 |
| WHEEL FULL ORGAN | 323 | 712 | 1 / 4 | 4,8 | 4,5 | 2,1 |
| GRAIN CLOUD PAD | 313 | 561 | 1 / 3 | 4,8 | 4,3 | 1,2 |
| PHYS BOWED METAL | 567 | 1 271 | 1 / 3 | 5,5 | 12,2 | 2,2 |
| NOISE RAIN | 278 | 537 | 1 / 4 | 4,7 | 3,0 | 2,1 |
| FM6 BRASS | 333 | 704 | 1 / 4 | 5,3 | 4,3 | 2,2 |
| ANALOG2 SWEEP PAD | 299 | 630 | 1 / 4 | 4,6 | 3,8 | 2,5 |
| WSHAPE SWEEP | 407 | 1 040 | 1 / 4 | 4,9 | 7,3 | 6,7 |
| HRMNC AIR PAD (AUX 30) | 694 | 2 232 | 1 / 4 | 4,4 | 17,7 | 19,5 |
| HRMNC AIR PAD, AUX 0 | 577 | 1 765 | 1 / 4 | 4,3 | 13,7 | 17,0 |
| HRMNC AIR PAD, AUX 127 | 436 | 1 199 | 1 / 4 | 4,4 | 8,8 | 10,6 |
| PRTCL DUST CLOUD | 585 | 1 299 | 1 / 4 | 10,1 | 8,2 | 12,0 |
| WTABLE WAVE SCAN | 523 | 1 323 | 1 / 4 | 6,9 | 9,2 | 12,0 |
| SWARM SAW CLOUD | 423 | 1 130 | 1 / 4 | 4,6 | 8,1 | 10,6 |
| SWARM DRONE | 439 | 1 208 | 1 / 4 | 4,4 | 8,9 | 10,6 |
| ACID ACID LINE (einstimmig) | 289 | 290 | 1 / 1 | (4,7) | 3,4 | 6,0 |
| DRUM 808 KIT, Schläge | 654 | | 4,4 Lanes | (4,7) | 3,7 | 1,7 |
| VDRUM Kit, Schläge | 487 | | 3,4 Lanes | (4,7) | 3,0 | 3,3 |

- Die Integer-Engines sind am Chip nicht billig: PHYS kostet je Stimme das 5,5-fache, GRAIN das 3,6-fache der
  Schätzung. Die FPU-Engines liegen im Mittel 10 bis 30 % unter dem schlimmsten Halbpuffer, aus dem ihre Werte stammten.
- Jeder klingende Part kostet selbst 4,3 bis 5,5 %, egal mit welcher Engine (PRTCL 10,1, WTABLE 6,9). Ein stummer
  Part kostet 1,4 %. Der INSERT kostet 3,5 %, bei einem und bei vier Tönen gleich; ein EQ-Band 1,9 %. Gemessen sind
  nur der INSERT-Typ SOFT und ein Band (L.SHF). Das Modell nimmt die anderen Typen als gleich teuer und mehrere Bänder
  als ein Vielfaches an.
- SAMPLE ließ sich nicht messen: Das Preset lud nicht, der Part blieb stumm. Der Wert 2,7 % ist aus den Befehlen am
  Host gegen ANALOG gerechnet.
- Die Sends sind nicht gemessen; am Host kosten REV, DLY und SHIM zusammen ein Zehntel der eigenen Kosten des Parts.

**Was das Modell jetzt rechnet** (`voice.c`): je klingendem Part seine eigenen Kosten (`PART_PM`, dazu `INS_PM` 3,5 %
bei einem INSERT, `EQ_BAND_PM` 1,9 % je spielendem EQ-Band) und je Stimme `VOICE_PM`, alles aus der Tabelle oben. Bei
geteilten Stimmen bleiben die eigenen Kosten auf CPU0. Die Grenze ist 62 % für einen Kern und für den volleren von
zweien (`VOICE_LIMIT`, `VOICE_CORE2`), mit dem festen Anteil 77 %, also 8 Punkte unter der Bremse. Bei 8 Tönen
(Host-Test `voice_budget_test`, von Hand nachgerechnet; in Klammern bisher):

| | ein Kern | zwei Kerne | ein Kern mit Kette (41 %) | zwei Kerne mit Kette |
| --- | --- | --- | --- | --- |
| HRMNC AIR PAD | 3 (3) | 6 (6) | | 3 (4) |
| HRMNC GLASS BELL | 4 (3) | 8 (8) | | |
| HRMNC DRAWBARS | 6 (6) | | | |
| PRTCL DUST CLOUD | 6 (5) | 6 (5) | 3 (3) | |
| WTABLE WAVE SCAN | 5 (5) | | | |
| SWARM SAW CLOUD | 6 (6) | 6 (6) | | |
| WSHAPE SOFT FOLD | 7 (8) | 8 (8) | 4 (5) | 8 (8) |

Von den Referenz-Renders ändern sich zwei: HRMNC GLASS BELL und SPECTRAL (AUX 0) spielen den Akkord aus 5 Tönen jetzt
mit 4 statt 3 Stimmen. `union_test`, `budget_test` und `worstcase_test` prüfen nicht die Aufnahme und heben die
Grenzen deshalb auf. Mit der neuen Tabelle hätte das Modell dort gegriffen: ein PHYS-Akkord neben einem zweiten Part,
20 ANALOG-Stimmen auf vier Parts (95 %), die schwerste Szene mit vier EQ-Bändern je Part. Ohne Grenze stimmen alle 546
Wechselfolgen weiter mit 1.4 überein.

**Die Volllast am Host nachgespielt** (`fullload-replay`, fester Anteil 22,7 %, Hall-Kerne 21,4 % wie am Gerät):
Das neue Modell schätzt die Szene ohne Grenze auf 81 % im Mittel (das Gerät maß 79 %, mit Bremse), es sieht sie also
jetzt. Mit Grenze schätzt es höchstens 77 %, im Mittel 69 %. Dafür klingen im Mittel 4,9 statt 7,6 Stimmen (SWARM 2,2
statt 3,6, PRTCL 1,0 statt 1,8, VDRUM 0,8 statt 1,2, GRAIN unverändert 1,0): Das Modell übernimmt in fünf Minuten rund
1 250 Stimmen mehr selbst, zuerst ausklingende. Am Gerät hat bisher die Bremse rund 4 200 Stimmen abgeworfen, erst nach
zwei vollen Halbpuffern. Ob `voices_shed` und `audio_late` jetzt fallen, zeigt nur ein Lauf am Gerät.

Der EQ der Szene fehlte in der Nachbildung. Am Gerät kommt er aus Projekt A, das die Läufe vor der Volllast aus dem
Speicher des Geräts laden (`run_device_checks_5.sh` und `_6.sh`, Durchgang »projekt-a«): ein Band L.SHF +6,5 dB auf
Spur 1. `read_eq.py` las es nach dem Lauf vom 2026-12-14 dort, vorher stand von Hand ein anderes auf Spur 3; das Laden
überschreibt, was man unter HOME > EQ einstellt, und wohl auch die übrige Kette des Projekts. Mit dem EQ in der
Nachbildung (Bänder je +3 dB):

| EQ | Schätzung im Mittel | p99 | Stimmen im Mittel | Übernahmen |
| --- | --- | --- | --- | --- |
| keiner (oben) | 69,4 % | 74,1 % | 4,91 | 2 397 |
| Spur 1 ein Band | 71,0 % | 74,1 % | 4,90 | 2 357 |
| Spur 1 alle vier | 68,2 % | 70,9 % | 3,89 (SWARM 1,5, VDRUM 0,4) | 3 162 |
| alle Spuren alle vier | 78,1 % | 83,1 % | 3,84 | 3 150 |

Im letzten Fall kosten die vier Parts mit INSERT und EQ schon mit je einer Stimme mehr als die Grenze; das Modell
übernimmt dann nur noch innerhalb der Parts und die Bremse bleibt der Schutz. Die Zeile »Spur 1 ein Band« ist die der
Volllast am Gerät.

### Gerätelauf mit dem neuen Stimmenmodell (`abef623`, 2026-12-14)

Installiert über USB-MIDI (Paket `e5ce2a90`), dieselben fünf Durchgänge wie mit `c2145e0`
(`build/device-test/run_device_checks_6.sh`, Vergleich `compare6.py`), 2ND CORE an:

| Lauf | INFO CPU | `audio_late` | `voices_shed` | Übernahmen des Modells | `parts` avg µs |
| --- | --- | --- | --- | --- | --- |
| Projekt A, ohne USB | 46+26 → 44+25 | 0 → 0 | 0 → 0 | 7 → 7 | 933 → 846 |
| Volllast, ohne USB | 74+51 → 72+53 | 891 → 586 | 4 212 → 3 555 | 70 → 635 | 1 549 → 1 483 |
| Volllast, USB-Audio | 75+50 → 71+50 | 1 438 → 916 | 4 410 → 3 932 | 65 → 432 | 1 516 → 1 446 |
| AIR PAD 8 Töne, ohne USB | 73+54 → 67+52 | 0 → 0 | 0 → 0 | 0 → 0 | 1 821 → 1 750 |
| AIR PAD 8 Töne, USB-Audio | 73+54 → 68+53 | 0 → 0 | 0 → 0 | 0 → 0 | 1 210 → 1 730 |

(Übernahmen des Modells: `voices_given_up` minus `voices_shed`.)

- Das Modell greift jetzt in der Volllast: 635 und 432 eigene Übernahmen statt rund 70. Verspätete Halbpuffer
  ein Drittel weniger (891 → 586, 1 438 → 916), abgeworfene Stimmen 11 bis 16 % weniger.
- Die Volllast bleibt rot. Die Bremse wirft weiter rund 3 500 Stimmen in fünf Minuten ab. Woher sie kommen, steht im
  nächsten Abschnitt: nicht aus Spitzen bei Notenstarts, sondern aus der Lage der ganzen Verteilung.
- Je Part am Gerät im Mittel über alle Halbpuffer: SWARM 25,1 %, PRTCL 25,5, GRAIN 16,7, VDRUM 8,8. Das Modell rechnet,
  solange der Part klingt, mit SWARM 29,6 % (mit dem EQ-Band), PRTCL 21,9, GRAIN 12,6, VDRUM 11,4. PRTCL liegt am
  Gerät darüber.
- Projekt A und AIR PAD bleiben grün; AIR PAD weiter 6 Stimmen.
- Zweiter Kern: `cpu2_gave_up` 0, `cpu2_bad` 0, Stack höchstens 960 von 2 816 B, kein Absturz.
- Die USB-Aufnahmen sind stumm (Spitze −180 dBFS), wie schon beim Lauf mit `c2145e0`: Am Mac kommt nichts an, obwohl
  der Strom läuft (`uac_alt` 1). Klicks lassen sich daraus nicht beurteilen; die Last des USB-Audios ist gemessen.

Die Berichte: `devtest-results/20261214-160914-cost-model-abef623/`.

### Woher die restlichen Abwürfe kommen (2026-12-14, ohne Installation)

Drei Messungen am Gerät mit `abef623`, ohne neue Firmware; jede lädt wie die Läufe oben zuerst Projekt A.

**1. Der Zeitverlauf** (`build/device-test/fullload_timeline.py`: die Volllast, `prof` alle 0,1 s, `status` alle 0,5 s;
`analyze_timeline.py`; `devtest-results/20261214-163049-fullload-timeline`): 3 462 Abwürfe, 566 verspätete Halbpuffer,
so viele wie im Lauf oben. Die Bremse wirft gleichmäßig ab, rund 12 Stimmen in der Sekunde, 35 je 1 000 Halbpuffer,
in jedem 20-s-Abschnitt gleich viele. Sie folgt weder dem 30-s-Dreieck der Sends noch dem 8-s-Dreieck des Cutoffs, und
in Abschnitten mit 70 % CPU0 wirft sie so oft ab wie in solchen mit 78 %.

**2. Der Zustand der Bremse** (`fullload_timeline.py --mem`: `audio.c shed_over`, `shed_count` und `felucca_dbg.last_us`
mit `memr` gelesen, die Adressen aus `build/felucca.elf`; `analyze_guard.py`; `devtest-results/20261214-164020-ablation`,
je 1,5 Minuten):

| Szene | Abwürfe je 1 000 Halbpuffer | verspätet je 1 000 | über 85 % (Bremse) | ein Halbpuffer allein: Mittel / p90 / p99 |
| --- | --- | --- | --- | --- |
| Volllast | 35,3 | 6,2 | 9,9 % | 75,4 / 81,0 / 102,9 % |
| ohne die Controller-Fahrten | 34,3 | 4,4 | 8,5 % | 75,5 / 81,0 / 95,7 % |
| ohne den ARP auf Spur 1 | 35,2 | 5,4 | 7,8 % | 75,6 / 81,1 / 98,3 % |

- Ein Halbpuffer rendert im Mittel 75 % und streut nur mäßig: 90 % liegen unter 81 %. Die Bremse rechnet die
  geschachtelten TIMER5-Aufrufe mit (`shed_check`: die Zeit mit ihnen, `last_us` ohne), rund 3 Punkte. So liegt jeder
  zehnte Halbpuffer über 85 % und etwa jeder dreißigste bildet ein Paar. Die Abwürfe kommen also aus der Lage der ganzen
  Verteilung, nicht aus einzelnen Spitzen. Ohne die Controller-Fahrten und ohne den ARP bleiben es gleich viele.
- Die verspäteten Halbpuffer sind eine eigene kleine Gruppe einzelner Halbpuffer mit 90 bis 107 %. Die
  Controller-Fahrten tragen etwa 30 % davon, der ARP etwa 13 %.
- *Korrektur nach der Diagnose je Halbpuffer (nächster Abschnitt):* Mittel und p90 stimmen (gezählt: 74,4 und 81,2 %),
  p99 nicht. Die Lesungen mit `memr` treffen langsame Halbpuffer öfter, als sie vorkommen; gezählt liegt p99 bei 91,5 %,
  nicht bei 96 bis 103 %. Die geschachtelten TIMER5-Aufrufe kosten 5,4 Punkte, nicht 3. Die verspäteten Halbpuffer
  rendern allein 94 bis 102 % (p10 bis p90), mit TIMER5 100 bis 124 %.
- Die Nachbildung am Host sieht diese Streuung nicht. Geschlossen mit der echten Bremse (`flr_cl.c`, die Stufen auf die
  Mittel des Geräts geeicht) trifft sie jedes Mittel auf wenige µs, wirft aber 51 statt 3 462 Stimmen ab. Über die
  Bremse urteilen kann nur das Gerät.

**3. Was die Hebel bringen:**
- *Eine tiefere Grenze:* Bei 74 % und 72 % ändert sich in der Nachbildung fast nichts (4,9 Stimmen, Schätzung 71 %).
  Erst 70 % senkt die Last, um gut 5 Punkte, mit 3,9 statt 4,9 Stimmen (SWARM 1,5 statt 2,2). AIR PAD auf zwei Kernen
  hätte dann 5 statt 6 Stimmen, auf einem Kern 2 statt 3, GLASS BELL auf zwei Kernen 7 statt 8.
- *CPU1 besser nutzen:* CPU1 liegt in der Volllast bei 47 bis 53 %, CPU0 bei 75 %. Das heißt aber nicht, dass CPU1
  ein Viertel frei hat: CPU1 rechnet nur, während CPU0 die Parts rechnet (ein Auftrag je Block, zwischen `ev` und
  `fx`). In dieser Zeit sind beide fast gleich voll, CPU0 mit SWARM, GRAIN und VDRUM (1 487 µs), CPU1 mit PRTCL und den
  Hall-Kernen (rund 1 360 µs), CPU0 wartet im Mittel 56 µs. Events, Busse und Master (630 µs) rechnet CPU0 allein,
  während CPU1 ruht. Verlegt man Arbeit aus `fx` auf CPU1, wird der Auftrag von CPU1 länger, und CPU0 wartet länger.
  Was sich verlegen lässt, sind `cho_bus` (der FLANGER) und `cloud_render`. Nach den Stufenläufen oben kosten sie
  zusammen 90 bis 120 µs (»nur CHORUS« und »nur DELAY« über »keine«, ohne die Rückwege, die in der Volllast ohnehin
  laufen). Der Gewinn ist damit 1,5 bis 3 Punkte, nicht 7: Die erste Schätzung (68 %) nahm 155 µs an und rechnete CPU1
  als frei. Dazu kommt: Der FLANGER liest seine Leitung schon 22 Samples nach dem Schreiben, er geht nur einen Block
  später auf CPU1. Dann wird sein Kammfilter mit dem trockenen Signal um 0,73 ms länger (0,5 bis 6,3 ms werden 1,2 bis
  7,0 ms), das ist hörbar. Der DELAY (bei Zeiten ab 32 Samples, also fast immer) und die CLOUD (ihre Körner bleiben 64
  Samples hinter dem Schreibkopf) lesen nur, was vor dem Block geschrieben wurde. Sie könnten im selben Block auf CPU1,
  Bit für Bit gleich, und nur das Schreiben des Eingangs bliebe nach den Parts auf CPU0. Das bringt aber nur rund 1
  Punkt.
- *Die Bremse ohne TIMER5:* Gemessen an 85 % ohne die geschachtelten Aufrufe läge die Hälfte weniger Halbpuffer
  darüber. Das ändert aber nur, wann sie greift; an den verspäteten Halbpuffern ändert es nichts.

### Woher die Aussetzer kommen (`a4c12b6`, 2026-12-14)

Für diese Messung zählt eine Diagnose im Audio-Interrupt jeden Halbpuffer (`audio.c half_notes`, 316 B, Klang
unverändert; installiert als Paket `df432e24`). Jeder Halbpuffer geht mit seiner Renderzeit ohne TIMER5 und dem Abstand
zum vorigen Start in je ein Histogramm. Die letzten 8 verspäteten Halbpuffer behalten dazu die geschachtelte
TIMER5-Zeit, die Leerlaufzeit seit dem Render-Ende des vorigen Halbpuffers und ihre Stufen. Gelesen mit
`fullload_timeline.py --hn` (die Liste alle 0,25 s, die Histogramme am Anfang und am Ende, die Adressen aus einer Kopie
der ELF-Datei neben dem Paket), ausgewertet mit `analyze_notes.py`. Volllast 10 Minuten, Bildschirm an, ohne
USB-Audio (`uac_alt` 0), `devtest-results/20261214-181937-late-diag`.

| | Wert |
| --- | --- |
| Halbpuffer / verspätet / abgeworfene Stimmen | 205 439 / 1 486 (7,2 je 1 000) / 6 732 (32,8 je 1 000) |
| Renderzeit ohne TIMER5, alle Halbpuffer: Mittel / p90 / p99 / p99,9 | 74,4 / 81,2 / 91,5 / 100,9 % |
| verspätete Halbpuffer, Renderzeit mit TIMER5: p10 / p50 / p90 / höchstens | 100,3 / 103,0 / 109,2 / 123,8 % |
| Überlauf über die Periode: p50 / p90 / höchstens | 86 / 266 / 690 µs |
| verspätete Halbpuffer, `ev` / `parts` (Median) gegen das Mittel des Laufs | 423 gegen 197 µs / 2 014 gegen 1 567 µs |
| Abstände von zwei Perioden (5,8 ms) zwischen zwei Starts | 1 448 |

- **Jeder Aussetzer ist zu langes Rechnen.** 1 436 der 1 486 verspäteten Halbpuffer (97 %) rechnen mit TIMER5 länger
  als die Periode von 2 902 µs. Die übrigen 50 liegen bei 99,8 bis 99,9 %; ihnen fehlen die wenigen µs vor der
  Zeitmessung (Eintritt in den Interrupt, `fm1_audio_pending`). Kein Start wurde von etwas anderem aufgehalten: Gegenüber
  dem vorigen Start kam keiner mehr als 29 µs später (außer nach einem verlorenen Halbpuffer), und vor jedem Start lag
  die CPU mindestens 199 µs außerhalb des Audio-Interrupts (p10 469, p50 675 µs). USB-MIDI, das Schreiben in den Flash
  und Code mit gesperrten Interrupts halten den Start nicht auf. USB-Audio lief in diesem Lauf nicht; es verlängert,
  wenn es läuft, das Rechnen selbst (`uac_service` läuft geschachtelt im Audio-Interrupt, 586 → 916 verspätete mit
  `abef623`), wirkt also über denselben Weg.
- **Die verspäteten Halbpuffer sind Halbpuffer mit Ereignissen.** `ev` (Notenstarts, ARP, Controller) kostet in ihnen
  im Median 423 µs, gut doppelt so viel wie im Mittel aller Halbpuffer (197 µs), und `parts` 2 014 statt 1 567 µs (die
  frisch gestarteten Stimmen). `wait`, `fx` und `master` liegen wie sonst. Die TIMER5-Zeit (6,9 %) ist so viel höher,
  wie das längere Rechnen mehr Ticks einschließt. Die Bremse greift erst nach zwei Halbpuffern über 85 %; ein einzelner
  Halbpuffer mit Ereignissen geht durch.
- **Fast jeder Aussetzer kostet den nächsten Halbpuffer ganz** (1 448 der 1 486). `fm1_alnk0_irq` quittiert den
  Interrupt des Halbpuffers erst nach dem Rechnen (`fm1_audio_ack_half()`, `hal/fm1_audio.h`: das Löschbit der
  Meldung). Ist der DMA bis dahin weitergelaufen, löscht diese Quittung schon die Meldung des nächsten Halbpuffers, und
  der wird nie gerechnet. Die übrigen 38 überschritten die Grenze erst nach der Quittung (sie liegt vor der Prüfung auf
  Verspätung) und verloren nichts. Belege: 1 448 Abstände von genau zwei Perioden. Über 600 s zählte das Gerät 205 309
  Halbpuffer; mit den 1 448 verlorenen sind es 206 757, die Uhr des Macs erwartet 206 666. Der Codec läuft also mit
  44,1 kHz, und was fehlt, sind die verlorenen Halbpuffer. Hörbar ist das so: Der DMA spielt den nicht gerechneten
  Halbpuffer mit seinem Inhalt von 5,8 ms vorher (2,9 ms alter Klang). Weil der Sequenzer je gerechnetem Block
  weiterzählt (`events_block`), rutscht die Zeit des Songs jedes Mal um 2,9 ms nach: 4,2 s in 10 Minuten, und die
  MIDI-Clock nach außen läuft unter Volllast 0,7 % zu langsam. Unter Volllast geschieht das rund 2,4-mal in der
  Sekunde.
- Mit 7,2 verspäteten je 1 000 Halbpuffer liegt der Lauf etwas über den früheren mit `--mem` (6,0 und 6,9). Die Diagnose
  liest seltener als jene Läufe, und kein Start wartete auf USB-MIDI; der Unterschied liegt in der Streuung der Szene.

**Die Hebel:**
1. *Quittieren vor dem Rechnen* (die Reihenfolge in `fm1_alnk0_irq`, die HAL-Aufrufe selbst bleiben). Dann bleibt die
   Meldung des nächsten Halbpuffers stehen, und er wird gleich nach dem verspäteten gerechnet. Der verspätete selbst
   klingt ganz, solange er weniger als 2,18 ms nach der Grenze fertig wird: Erst dann erreicht der DMA seinen letzten
   Block von 32 Samples. Der längste gemessene Überlauf war 690 µs. Der nächste Halbpuffer beginnt bis zu 690 µs später
   und holt das mit seinen üblichen 75 % in einem Halbpuffer auf. Erwartet: Die verspäteten Halbpuffer bleiben gezählt,
   die verlorenen fallen von 1 448 auf nahe 0, ohne eine Stimme weniger. Offen ist, ob die Hardware eine frühe Quittung
   verträgt (die Meldung ist ein reines Löschbit je Kanal, `fm1_audio_ack_aux` quittiert die anderen drei schon vor dem
   Rechnen) und was bei Dauerüberlast geschieht: Dann liefe der Audio-Interrupt ohne Pause, und die Hauptschleife käme
   nicht mehr dran. Ein Ventil wäre, nach zwei verspäteten Halbpuffern in Folge am Ende noch einmal zu quittieren, also
   einen Halbpuffer auszulassen wie heute. Zu prüfen am Host (ein Test, der den verlorenen Halbpuffer nachbildet) und am
   Gerät (die Abstände von zwei Perioden und die Zahl der Halbpuffer je Sekunde aus `half_notes`).
   *Umgesetzt (2026-12-14, Host):* `fm1_alnk0_irq` quittiert gleich nach dem Lesen des freien Halbpuffers; der zweite
   verspätete Halbpuffer in Folge quittiert am Ende noch einmal (`audio_late_run`). Verspätet heißt für das Ventil auch
   ein Rechnen von einer Periode oder länger, denn das eine Bit des DMA sieht nach zwei Grenzen unverändert aus.
   `audio_test` bildet die Meldung des nächsten Halbpuffers nach (sie entsteht im ersten Block, eine Quittung löscht
   sie): Mit der alten Reihenfolge ging sie verloren, jetzt bleibt sie stehen; zwei verspätete in Folge lassen den
   nächsten aus, danach wird wieder einer gehalten. `fm1_alnk0_irq` 9 141 → 9 207 (Budget 9 112, +10 % erlaubt). Am
   Gerät noch nicht gemessen. Woran man den Erfolg erkennt: Das Gerät rechnet wieder 344,5 Halbpuffer je Sekunde, und
   was nach der Uhr fehlt, kommt nur noch aus dem Ventil (`analyze_notes.py` rechnet es aus). `audio_late` zählt keine
   Knackser mehr und bleibt etwa gleich oder steigt etwas: Ein gehaltener Halbpuffer beginnt bis zu 690 µs später und
   hat weniger Zeit. Die Fächer der Abstände von 40 bis 520 µs zeigen jetzt den Überlauf der gehaltenen Halbpuffer; ab
   520 µs Überlauf fallen sie ins selbe Fach wie ein ausgelassener.
2. *Die Halbpuffer mit Ereignissen:* Notenstarts über die vier Blöcke eines Halbpuffers verteilen oder im Stimmenmodell
   mitrechnen. Das senkt die Zahl der verspäteten Halbpuffer selbst; nach Hebel 1 wären sie aber ohnehin kaum noch zu
   hören.

### Quittieren vor dem Rechnen am Gerät (`6c71f36`, 2026-12-14)

Installiert über USB-MIDI (Paket `b09b6d9f`, die ELF-Datei daneben). Im Leerlauf 344,8 Halbpuffer je Sekunde, die
Konsole antwortet, kein verspäteter Halbpuffer. Dann dieselbe Volllast wie mit `a4c12b6`: 10 Minuten, Bildschirm an,
ohne USB-Audio, `fullload_timeline.py --hn`, `analyze_notes.py`; `devtest-results/20261214-220426-ack-first`.

| | `a4c12b6`, Quittung nach dem Rechnen | `6c71f36`, Quittung davor |
| --- | --- | --- |
| Halbpuffer je Sekunde (nach der Uhr des Macs 344,53) | 342,27 | 344,61 |
| nie gerechnete Halbpuffer | 1 448 | 44 (das Ventil) |
| verspätet je 1 000 Halbpuffer | 7,2 | 9,1 |
| abgeworfene Stimmen je 1 000 Halbpuffer | 32,8 | 29,8 |
| längster Überlauf über die Grenze | 690 µs | 654 µs |
| Durchläufe der Hauptschleife je Sekunde | 62,7 | 62,5 |

- **Die verlorenen Halbpuffer sind bis auf die des Ventils weg: 1 448 → 44 (−97 %).** Das Gerät rechnet so viele
  Halbpuffer, wie die Uhr erwartet. Nach der Bilanz des Laufs davor läuft der Codec 0,04 % schneller als die Uhr des
  Macs; damit fehlen rund 45, so viele, wie das Ventil ausließ (44 verspätete Halbpuffer, die gleich nach einem
  verspäteten begannen).
- Die übrigen 1 835 verspäteten Halbpuffer endeten höchstens 654 µs nach der Grenze, weit vor 2,18 ms, wenn der DMA
  ihren letzten Block erreicht. Sie sollten ganz klingen. Das lässt sich nur durch Hören bestätigen; die
  USB-Aufnahmen am Mac sind weiter stumm.
- Gezählt sind mehr verspätete Halbpuffer (7,2 → 9,1 je 1 000), wie erwartet: Der Halbpuffer nach einem verspäteten
  beginnt bis zu 650 µs später und hat weniger Zeit. 44 davon wurden selbst verspätet und lösten das Ventil aus. Die
  Abstände zwischen zwei Starts zeigen es: 1 729 gehaltene Halbpuffer begannen 40 bis 520 µs nach der Periode, ihre
  Nachfolger entsprechend früher (1 698 unter −40 µs).
- Die Hauptschleife kommt so oft dran wie vorher (62,5 gegen 62,7 Durchläufe je Sekunde), kein Neustart, der zweite
  Kern ohne Fehler. Die Bremse wirft etwas weniger ab.
- Hörbar bleiben die 44 Auslassungen des Ventils, eine alle 14 Sekunden unter Volllast. Sie kommen aus zwei schweren
  Halbpuffern in Folge; Hebel 2 (die Halbpuffer mit Notenstarts) würde sie seltener machen.

