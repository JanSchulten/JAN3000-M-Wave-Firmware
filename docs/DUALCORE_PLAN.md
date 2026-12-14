# Plan: der zweite CPU-Kern (CPU1)

Stand 2026-11-02. Der AC791N hat zwei pi32v2-Kerne; M-Vave-OP1 nutzt bisher nur CPU0 (Audio-ISR, Key-Scan-ISR und
Hauptschleife, alles nacheinander). Andere FM-1-Firmwares nutzen CPU1 schon auf dem Gerät. Dieser Plan beschreibt, wie
wir das übernehmen: was es bringt, was dafür im Code geändert werden muss, in welcher Reihenfolge und mit welchen Risiken.

**Fortschritt:** Schritt 1 bis 4 (Abschnitt 5) sind im Code: die Parts teilen beim Rendern nichts mehr (Schritt 2), die
Hardware-Schicht für CPU1 ist eingebaut (Schritt 3) und MENU > SYSTEM > 2ND CORE startet sie beim Einschalten (Schritt 4).
Der erste Gerätetest (Abschnitt 9) ist gelaufen und der zweite Kern läuft auf dem Gerät stabil; **seit Phase 1 des
Audio-Plans (2026-12) ist 2ND CORE ab Werk ON** (OFF im Menü schaltet ihn ab; der Fallback auf einen Kern bei einem
gescheiterten Start oder Lesefehler ist unverändert). Was genau geändert wurde: 3.3 (Spalte „Umgesetzt“), Tests: 3.4,
Zahlen: Abschnitt 4, Schritt 3 und 4 und der Gerätetest: Abschnitt 9, die Entscheidungen: Abschnitt 8.

## 1. Was es schon gibt

| Projekt | Was | Lizenz |
| --- | --- | --- |
| Felucca 1.6.1 (unser Upstream) | CPU1 rendert pro Audio-Block einige der 4 Parts; MENU > SYSTEM > 2ND CORE (BETA, Standard OFF); [PR #247](https://github.com/hugelton/Felucca/pull/247), [Discussion #141](https://github.com/hugelton/Felucca/discussions/141) | GPL-3.0 |
| felucca-bsp `chip/fm1_cpu1.h`, `fm1_cpu1.S`, `fm1_cpu1_stop.h` | Start, Mailbox, Prüfwort, Timeout, Fehlerpfad (370 + 29 + 36 Zeilen) | MPL-2.0 |
| fm1-x0x 1.0 | erster Start von CPU1 auf dem FM-1; [Notizen](https://github.com/charlesvestal/fm1-x0x/blob/v1.0/docs/plans/2026-10-04-dual-core-and-clock.md) | GPL-3.0 |
| Melodee, Jangada | stabiler Start, Halten vor Flash-Schreiben und Reset, Host-Test mit Thread als CPU1 | MPL-2.0 (nach Absprache) / GPL-3.0 |

Gemessen von den Autoren (je ein Gerät): Felucca, 4 Spuren GRAIN/DRUM, **65–74 % → 35–51 %** Last, keine verspäteten
Halbpuffer mehr; X0X Worst Case 115 % → 81 %.

Bekanntes Hardwareproblem: auf **manchen FM-1 liest CPU1 ab und zu geteiltes RAM falsch** (0x00200000 statt 0), unter
Last häufiger (keremimo/melodee#17, charlesvestal/fm1-x0x#10). Deshalb hat jeder Auftrag ein Prüfwort, und ein Fehler
schaltet CPU1 ab.

Unsere Basis ist Felucca **1.5.1** (`FELUCCA_VERSION`); Upstream hat inzwischen in Submodule (`bsp/`, `engines/`)
umgebaut. Ein Merge geht nicht: wir **portieren von Hand**, mit den Upstream-Dateien als Vorlage.

## 2. Wie es funktioniert (Upstream-Design, das wir übernehmen)

- **Start** einmal beim Einschalten, vor Audio und Timern (später gestartet erreicht CPU1 ihren Einsprung nie):
  CPU1 halten, ihre Interrupt-Bank aus (`0x1EEF300..`), Einsprungadresse nach `0x01C7FFF8`, `SYS_DIV` (`0x10008`)
  Bit 3 während des Starts, `C1_CON` (`0x1EEE004`) Bit 3 setzen, Bit 1 löschen. Die PC-Limits sind offen, solange CPU1
  durch das ROM bootet, und werden danach wieder scharf geschaltet.
- **CPU1 wartet in einer Schleife im RAM** (`.c1_text`) und holt nie Code aus dem Flash, solange sie nichts zu tun hat.
- **Pro Audio-Block** (`fx.c` `mix_block`): `events_block` und `perf_begin` laufen wie bisher auf CPU0 (Noten,
  Voice-Stealing, alles Geteilte). Dann bekommt CPU1 per Mailbox einige Parts (`c1_parts`) und rendert sie in **eigene
  Summen** (`mix_l/r`, Sends). CPU0 rendert die übrigen, wartet, addiert die Summen und macht FX-Busse und Master wie
  bisher. Da die Summen Ganzzahlen sind, ist das Ergebnis **bitgleich** zum Rendern mit einem Kern.
- **Aufteilung:** aus den Kosten des letzten Blocks die Teilmenge der 4 Parts, die den volleren Kern am wenigsten
  belastet (16 Möglichkeiten); keine Übergabe, wenn sie weniger spart als sie kostet (`C1_HAND`).
- **Absicherung:** ein Auftrag zur Zeit, Prüfwort aus Funktion, Argument und Auftragsnummer. Ein Lesefehler, ein Fault
  auf CPU1 oder ein Auftrag, der nicht innerhalb des Timeouts zurück ist: CPU1 wird gehalten, CPU0 rendert allein weiter
  (`FM1_CPU1_FALLBACK 1`), und die Option schaltet sich auf OFF.

## 3. Was in unserem Code geändert werden muss

### 3.1 HAL und Build (`firmware/hal/`, `app.ld`, `tools/build.py`)

- `fm1_cpu1.h`, `fm1_cpu1.S`, `fm1_cpu1_stop.h` aus felucca-bsp nach `firmware/hal/`, MPL-2.0-Kopfzeilen behalten
  (MPL-2.0 gilt pro Datei und ist mit GPL-3.0 kombinierbar); `LICENSING.md` / Credits ergänzen.
- Fehlt in unserem HAL und kommt dazu: `fm1_cnum()` (welcher Kern), `FM1_DBG_C0` / `FM1_DBG_C1`, `fm1_uptime_ms()`,
  der Aufruf von `fm1_cpu1_fault_c` am Anfang von `fm1_fault_c` (`fm1_irq.h`). Vorhanden: PC-Limits,
  `FM1_C0_WR_LIMIT_EN`, `fm1__dbg_unlock`, `fm1_crash`, `fm1_ticks`.
- `app.ld`: `.c1_text` in `.ram_text`, zwischen `_c1_start` und `_c1_end`.
- `build.py`: `fm1_cpu1.S` assemblieren; prüfen, dass `.c1_text` keine Aufrufe ins XIP enthält; Schalter
  `FELUCCA_CPU2=0` baut nichts davon (wie upstream).

### 3.2 Start, Reset, Update (`main.c`, `ota.c`): Entscheidung des Nutzers

Das berührt den Boot-Pfad und den Update-Pfad, die laut Skill nur auf ausdrücklichen Wunsch angefasst werden:

- `fm1_cpu1_stop()` als Erstes in `fm1_cstart` (ein Reset, der CPU1 laufen ließ).
- `fm1_cpu1_start()` in `fm1_main` vor Audio und Timern, nur wenn 2ND CORE ON ist **und** der Boot-Guard diesen Start
  nicht mehr zählt (nicht in den ersten 30 s nach einem gescheiterten Start).
- CPU1 halten vor jedem Reset: `fm1_reboot`, `fm1_enter_uboot`, UPDATE MODE, der Update-Record des Loaders.
- `firmware/loader/` und die Paketidentität bleiben unberührt.

### 3.3 Parts unabhängig machen (der Hauptteil)

Zwei Parts dürfen beim Rendern nichts gemeinsam beschreiben. Aus der Durchsicht von `mix_part` und den Engines,
geteilter Zustand, der pro Part oder pro Kern werden muss:

| Wo | Was | Umgesetzt |
| --- | --- | --- |
| `fx.c` | `part_buf[CTL]`, die Summen `mix_l/r`, `send_c/d/r`, **`send_sh`** (SHIMMER, gibt es upstream nicht) | `mixsum_t mx[2]` (im Pool) mit allen fünf Sends, dem Part-Block und einem SHIMMER-Flag; `mix_part`, `mix_spread`, `shimmer_send` schreiben über `SM(..)` in die Summen ihres Kerns |
| `fx.c` | `shim_live = 1` in `shimmer_send` (von beiden Kernen geschrieben) | Flag `shl` pro Summe, nach den Parts in `shim_live` übernommen (`mix_parts_end`) |
| `voice.c` | `spread_on`, `spread_buf[CTL]` (SPREAD) | `t->spread_on`, `spread_buf[C1_NP][CTL]` (Pool) |
| `voice.c` | `esync_k[3]` (ENV SYNC) | `t->esync_k` im `track_t`-Pad (Größe unverändert 1824 B, Vielfaches von 16) |
| `mod.c` | `struct mod` (die Matrix des gerade rendernden Parts) | `modw_t mod_w[C1_NP]`, `MOD(t)` |
| `voice.c` `lfo_rand` | LFO-S&H zieht für Parts 1–3 aus dem gemeinsamen `rng()` | `track_lfo_adv` (Phase, beim Rendern) und `track_lfo_end` (S&H, Wert, FADE: nach allen Parts, Part für Part): Ziehreihenfolge wie mit einem Kern, Goldens unverändert |
| `eng_phys.c` | `phys_reset(..., rng())` beim Modellwechsel unter klingender Note | Seed aus einem Generator pro Part (`PHYS_RSEED`, wie upstream); der Note-on zieht weiter `rng()` |
| `eng_part.c` | `static float io[CTL]` (PRTCL-Diffusor) | auf dem Stack |
| `fm6_core.c` | `fm6_bus[2][FM6_N]` (FM6) | auf dem Stack (wie upstream) |
| `plaits_voice.c` | **`plv_out`, `plv_aux`, `plv_o`** (alle Plaits-Engines; fehlte in der Durchsicht) | `plv_buf_t plv_w[C1_NP]` (Pool), `PLV(t)`; seit Schritt 7 je Kern: `plv_w[2]`, `PLV(m)` über `vmod_t.sc` |
| `eng_acid.c` | **`acid_osc`, `acid_o`** (ACID; fehlte in der Durchsicht) | auf dem Stack von `acid_render` |
| `perform.c` | `perf_mute`, `perf_throw` | geprüft: schreiben nur `pf.mg[k]` (pro Track) und die übergebenen Summen; `pf` sonst nur gelesen (`perf_begin` vorher) |
| `voice.c` | `voice_kills`, `vage` | geprüft: nur bei Note-on/Stealing (`events_block`) und in audio.c, nicht beim Rendern |
| `fx.c` | `FX_PART_TAP` (web/bounce) | nur im Pfad mit einem Kern (`C1_ON()` 0) |

Pro Track schon getrennt und unkritisch: Engine-Speicher (`eng_mem[NPART]`), SLICER (`sl[NTRK]`), DRIVE, EQ (`eqa`),
`eng_grain` `gr_rng[NPART]`, `eng_wheel`, `eng_digital`. Die Tabelle ist eine Durchsicht, kein Beweis: was fehlt,
findet der Test in 3.4 (er hat nichts mehr gefunden: 0 Abweichungen, ThreadSanitizer ohne Meldung).

### 3.4 Tests (vor jeder Zeile im Gerät) – erledigt

Umgesetzt in `tests/c1_host.h` und `tests/dualcore_test.c` (in `tests/run_tests.sh`): 38 Szenen (4 Parts jedes Presets
jeder Engine, 6 gemischte Szenen inkl. PHYS-Modellwechsel), DRIVE, EQ (Mono-Summe und SPREAD-Seite), SLICER, SPREAD,
SHIMMER-Send, REV/ECHO THROW, Mutes (Solo), Matrix mit S&H aus dem geteilten und dem eigenen Generator, ENV SYNC. Jede
Szene mit einem Kern und mit 7 Aufteilungen (rotierend, `mix_split`, feste Masken): bitgleich. Unter ThreadSanitizer
(`TSAN=1 tests/run_tests.sh`, ~8 min): keine Meldung. `regress` mit `-DC1_HOST` und mit `-DFELUCCA_CPU2=0`: alle 139
Goldens unverändert. Gegenprobe `-DDUALCORE_BREAK` (die Kopien pro Part wieder zusammengelegt, `C1_PI` 0): alle
gemischten Szenen weichen ab, ThreadSanitizer meldet sofort `mod_begin`.

Ursprüngliche Planung:

- `tests/c1_host.h` (ein pthread spielt CPU1) und `tests/dualcore_test.c` von upstream portieren, Szenen auf
  **unsere** Engines erweitern: die Plaits-Engines (WSHAPE, HRMNC, PRTCL, WTABLE, SWARM), FM6, VDRUM, GRAIN, PHYS mit
  Modellwechsel, DRUM-Kits, dazu SPREAD, SLICER, EQ, DRIVE, SHIMMER-Send, THROW, Matrix mit S&H, ENV SYNC.
- Jede Szene einmal mit einem Kern, dann mit **jeder** Aufteilung der Parts und mit der eigenen Wahl der Firmware:
  **bitgleich**. Gebaut mit `-fsanitize=thread`: jeder Zugriff zweier Parts auf dasselbe ist ein Fehler.
- `tests/regress.c` zusätzlich mit `-DC1_HOST`; die Goldens bleiben unverändert.
- Erst einmal absichtlich etwas Geteiltes einbauen und sehen, dass der Test rot wird.

### 3.5 Aufteilung und Kosten (`fx.c`)

- Kosten pro Part messen: `fm1_ticks()` um jedes `mix_part` (billig, misst die echten Kosten, auch die
  Plaits-Engines), daraus die Aufteilung für den nächsten Block (`mix_split`, `C1_HAND`). **Stand:** erledigt (Audio-Plan
  2.8a, 2026-12): `mix_split` teilt nach den Ticks des letzten Blocks je Part (`aprof.c` `ap_part_c0/c1`, von dem Kern,
  der ihn hatte) und wiegt mit, was CPU0 allein trägt (`ap.fixb`: Events, Kette, Master, Out des letzten Halbpuffers,
  ein Viertel je Block); die Schätzung (`ENG_VCOST`: Stimmen × Kosten pro Stimme) bleibt der Rückfall, wo nichts gemessen
  ist (erster Block, ein Akkord auf einem bis eben stillen Part, der Host). Alle vier Parts dürfen hinüber, wenn die
  Grundlast überwiegt; mit Grundlast 0 (Host) ist die Teilung symmetrisch wie zuvor.
- `c1_wait` und der Abschaltpfad außer Linie (`noinline`), damit `fm1_alnk0_irq` im Budget von
  `tests/target_budget.py` bleibt.

### 3.6 FPU auf CPU1: neu bei uns, upstream nicht geklärt

Unsere Plaits-Engines rechnen mit der FPU (`FM1_FPU`). Ob die FPU auf CPU1 genauso läuft, weiß niemand. Daher:

- `fpu_probe.c` (CHECK: Ergebnisse bitgenau, Waveshaper-Hash) zusätzlich **als Auftrag auf CPU1** laufen lassen
  (MENU > SYSTEM > INFO, nur auf Anforderung, wie heute).
- Bis die Probe auf dem Gerät OK meldet: Parts mit FPU-Engines bleiben auf CPU0 (Maske in `mix_split`). Dann bringt
  CPU1 nur bei den Integer-Engines etwas; danach dürfen alle.

### 3.7 Menü, Anzeige, Speicher

- MENU > SYSTEM > 2ND CORE: OFF (Standard) / ON (BETA), wirkt ab dem nächsten Einschalten. Neues, nie benutztes Bit in
  den Settings (append-only). *Seit 2026-12 ON ab Werk, Abschnitt 9.*
- INFO: Status (an / aus / warum aus), Last von CPU1, Stack-Tiefe; dieselben Werte in der Konsole (`cpu2*`).
- Stellt sich CPU1 wegen Lesefehlern ab: einmal eine Meldung, Option auf OFF gespeichert.
- Alles neu Angezeigte in `graph_signature()`.

## 4. Budgets

Gemessen 2026-11-02 (Toolchain 20260730), vor → nach Schritt 2:

| | vorher | nachher | Grenze |
| --- | --- | --- | --- |
| RAM `.data`+`.bss` | 44 528 B | 42 624 B | 51 200 B (≥ 4 096 frei) |
| Pool | 373 652 B | 377 500 B | 391 168 B (≥ 8 192 frei): 5,4 KB nutzbar übrig |
| Image | 541 380 B | 540 820 B | 581 564 B |
| Audio-ISR `fm1_alnk0_irq` (statisch) | 40 736 | 37 478 | 44 810 (40 736 + 10 %) |

Die Summen, SPREAD-Puffer und Plaits-Puffer liegen im Pool (gleiches SRAM), daher sinkt RAM. Die Übergabe an CPU1
(`mix_parts2`, `c1_parts`, `c1_add`, `mix_split`) ist auf dem Gerät noch toter Code (`C1_ON()` 0) und nicht im Image.
Neu überwacht: `mix_parts_end` (63). Für CPU1s Stack (2,8 KB upstream) reicht der Pool-Rest knapp; sonst RAM, das
jetzt 8,6 KB frei hat (4,5 KB über der Pflichtreserve).

Ursprüngliche Schätzung (Zahlen vom 2026-10-27):

| | frei | braucht CPU1 (upstream) | Folge |
| --- | --- | --- | --- |
| RAM `.data`+`.bss` | 9,3 KB, davon 4 KB Pflichtreserve | ~5,6 KB (3 KB Stack, Summen, Kopien) | **zu knapp**: Stack und Kopien in `.pool` legen |
| Pool | 13,3 KB, davon 8 KB Pflichtreserve | 0 | 5,3 KB nutzbar, reicht für Stack + Kopien |
| Image | ~50 KB | ~2 KB | unkritisch |
| Audio-ISR `fm1_alnk0_irq` | 840 (40 412 von 41 252) | etwas für Übergabe und Addieren | Übergabe schlank, Rest `noinline` |

## 5. Reihenfolge

1. **Vorbereitung:** Toolchain, Budgets messen, Lastmessung als Referenz auf dem Gerät (die Szenen aus
   `CHECKLISTE.md`). *Erledigt bis auf die Lastmessung am Gerät.*
2. **Parts unabhängig machen** (3.3) mit dem Host-Test (3.4), **ohne** CPU1: die Firmware rendert noch mit einem Kern,
   nur die Struktur ist zweikernfähig. Bitgleich, Suite grün. Kann allein ausgeliefert werden. *Erledigt (2026-11-02).*
3. **HAL und Build** (3.1), noch ohne Start: baut, Budgets passen, `.c1_text` geprüft.
4. **Start, Halten, Aufteilung** (3.2, 3.5), Menü und INFO (3.7), FPU-Maske (3.6). Standard OFF bis zum Gerätetest,
   seit 2026-12 Standard ON (Abschnitt 9).
5. **Gerätetest** nur mit Zustimmung, möglichst mit Wiederherstellungshardware (XIAO RP2040, Flash-Backup):
   Einschalten mit OFF (darf sich nichts ändern), dann ON; Lastszenen messen; 10 Minuten Volllast; Projekt speichern,
   Settings, USB DISK, Update mit CPU1 an; alle Reset-Wege. Ergebnisse in `CHECKLISTE.md`.
6. **FPU-Probe auf CPU1**, danach die Maske aufheben.
7. **Aufteilung pro Stimme** (Audio-Plan 2.8b, `claude/audio-split`, 2026-12): ein einzelner Part mit 8 teuren Stimmen
   war der Engpass (Messlauf 1: 8 HRMNC-AIR-PAD-Stimmen 156 % eines Halbpuffers, CPU1 bei 0 %). *Erledigt:* der
   Auftrag eines Blocks trägt neben ganzen Parts die Stimmen einer Maske **eines** Parts (`fx.c C1_ARG`: Parts-Maske,
   n, der geteilte Part, seine Stimmen für CPU1; Mailbox-Protokoll unverändert, ein Auftrag je Block). CPU1 rendert sie
   nach seinen ganzen Parts in sein `mx[1].b` (`c1_voices`), CPU0 die übrigen Stimmen in sein `b`, wartet, addiert
   (Ganzzahlsummen: bitgleich mit einem Kern, egal in welcher Reihenfolge) und führt den Part dann einmal zu Ende
   (`track_render_end`: SPREAD-Summe, `post` der Engine, dann DRIVE, EQ, Sends in `mix_part`). `track_render` ist
   dafür dreigeteilt (`voice.c`: `track_render_begin` einmal je Block auf CPU0 vor der Übergabe (Protokollschritt 1;
   die Terme des Blocks in `vblk[]`), `track_render_voices` für eine Stimmenmaske auf beiden Kernen,
   `track_render_end`). Nur Engines, deren Stimme nichts vom Part schreibt, dürfen teilen (`engine_t.vsplit`: WSHAPE,
   HRMNC; PRTCL und SWARM ziehen je Stimme Zufallszahlen des Parts, WTABLE füllt je Stimme den Wave-Cache des Parts),
   nie ein SPREAD-Part, nie mit ungeprüfter FPU. Der Plaits-Scratch ist jetzt je Kern statt je Part (`vmod_t.sc`,
   `PLV(m)`, 768 B Pool frei). Die Entscheidung je Block (`mix_split`): der teuerste teilbare Part zu seinen Kosten je
   Stimme (gemessene Ticks durch Stimmen) gegen jede Maske der anderen Parts, v Stimmen hinüber, wo der vollere Kern
   niedriger wird als mit ganzen Parts; `C1_HAND` einmal je Auftrag. Die Wartezeit im Join zählt zu `wait`, nicht
   zum Part; die Ticks des Parts sind die beider Kerne. Die Stimmenaufnahme (2.8c) rechnet dann mit beiden Kernen
   (`voice.c voice_two`, von `cpu2.c` gesetzt, wenn CPU1 mit richtiger FPU läuft: 140 % gesamt, ein unteilbarer Part
   höchstens 65 %): **8 AIR-PAD-Töne klingen als 7** (136,5 %: 4 Stimmen auf CPU1 = 78 %, 3 auf CPU0 = 58,5 % + 15 %
   Grundlast = 73,5 %; die achte wären 78 und 93 %), GLASS BELL (ohne AUX) alle 8 (68 + 83 %). Host-Tests:
   `dualcore_test` (jede Szene zusätzlich mit festen Stimmenmasken, die Rotation mit Stimmenteilungen, eine Szene mit
   8 AIR-PAD-Tönen; `mix_split`-Fälle), `voice_budget_test` (die Zeilen mit zwei Kernen). Seit 2.11 (MESSLAUF_1.md)
   gilt die Grenze nicht mehr für die Summe, sondern für den volleren Kern bei der besten Teilung (`VOICE_CORE2`,
   68 %, seit 2026-12-14 mit gemessenen Mitteln und den eigenen Kosten der Parts 62 %, abzüglich der gemessenen
   Kettenlast über 15 %): **8 AIR-PAD-Töne klingen als 6** (3 je Kern; die siebte nahm das Gerät in Lauf 2 und 3
   wieder weg), GLASS BELL weiter alle 8. CPU1-Stack: dieselbe Kette
   wie ein ganzer Part (`pad_render` mit seinen 288 B), 676 von 2 816 B gemessen.

## 6. Was es bringt

- Weniger Last bei mehreren aktiven Parts; laut upstream etwa 30–45 % weniger.
- **Mehr Stimmen:** `voice_space` (PLAITS_PLAN Abschnitt 15; seit dem Audio-Plan 2.8c zuerst das Kostenmodell je
  Stimme, `VOICE_PM`, 65 % eines Halbpuffers, MESSLAUF_1.md) lässt Stimmen über 8 hinaus zu, solange die Last unter 75 %
  liegt. Mit CPU1 sinkt die gemessene Last, also kommen automatisch mehr Stimmen dazu, ohne weitere Änderung.
- Kein Gewinn bei einem einzelnen Part (siehe Schritt 7) und solange FPU-Parts auf CPU0 bleiben.

## 7. Risiken

- **Geräte mit Lesefehlern auf CPU1:** abgefangen (Prüfwort, Abschalten, Option OFF), aber auf solchen Geräten bringt
  es nichts.
- **Boot-Pfad:** ein Fehler beim Start kann das Gerät unbrauchbar machen. Abgesichert durch Standard OFF (bis zum
  Gerätetest; seit 2026-12 ON, und ein Start nach einem gescheiterten läuft mit einem Kern und stellt OFF), Start erst
  nach dem Boot-Guard-Fenster, Fallback statt Neustart, Halten vor jedem Reset; trotzdem nur mit Wiederherstellung.
- **Flash:** ein Auftrag läuft aus dem XIP. CPU0 darf den Flash nur abschalten, wenn kein Auftrag offen ist; das ist
  gegeben, solange der Render auf seinen Auftrag wartet, bevor die ISR zurückkehrt. Beim Gerätetest gezielt prüfen.
- **FPU auf CPU1** ungeklärt (3.6).
- **Übersehener geteilter Zustand:** Klicks oder falsche Töne nur bei bestimmten Aufteilungen. Der bitgleiche Test
  über alle Aufteilungen plus ThreadSanitizer ist die Absicherung.

## 8. Offene Entscheidungen

1. Dürfen `main.c` (Start, Boot-Guard-Umfeld) und die Reset-/Update-Wege für das Halten von CPU1 angefasst werden?
2. Fallback: nach einem CPU1-Fehler mit einem Kern weiter (vorgeschlagen) oder Neustart (Melodee-Standard)?
3. Ist Wiederherstellungshardware vorhanden, bevor Schritt 5 aufs Gerät geht?
4. Schritt 2 zuerst allein ausliefern (vorgeschlagen), oder alles in einem Zug?

Entschieden am 2026-11-13: (1) ja, Start-, Reset- und Update-Pfad dürfen dafür angefasst werden; (2) nach einem
CPU1-Fehler mit einem Kern weiter; (3) Wiederherstellungshardware ist vorhanden.

## 9. Schritt 3 und 4, wie sie umgesetzt sind (2026-11-13)

- **Hardware-Schicht:** `firmware/hal/fm1_cpu1.h`, `fm1_cpu1.S`, `fm1_cpu1_stop.h` aus felucca-bsp (Stand 5942e68,
  MPL-2.0, Kopfzeilen unverändert). Einzige Änderung: der Stack von CPU1 (3 KB) liegt im Pool statt in `.bss`.
  `fm1_irq.h` reicht Fehler von CPU1 weiter, `fm1_vec.S` kehrt danach zu CPU0 zurück, `app.ld` hat `.c1_text` in
  `.ram_text`, `build.py` assembliert `fm1_cpu1.S` und prüft, dass die Warteschleife nur ihren Auftrag aufruft.
  `FELUCCA_CPU2=0 ./build.sh` baut ohne all das.
- **Halten vor jedem Reset:** `fm1_cpu1_stop()` als Erstes in `fm1_cstart` und in `fm1_reboot`, `fm1_enter_uboot`,
  `fm1_core_reset`, `fm1_enter_update` (`fm1_sys.h`). Das läuft bei **jedem** Start und Reset, auch mit 2ND CORE OFF
  (nur Register; so auch in Felucca seit 1.6.1). Der Update-Loader wird ohne gebaut und ist Byte für Byte derselbe wie
  vorher (`build/loader/ota.bin`, SHA-256 92de7616…).
- **Start** (`firmware/src/cpu2.c` `c1_boot`, aus `fm1_main` vor Audio und Timern): nur mit 2ND CORE ON und nie bei
  einem Start, der auf einen gescheiterten folgt (`bootguard.failed`). Ein solcher Start läuft mit einem Kern, stellt
  die Option auf OFF und meldet „2ND CORE OFF: BAD START“. Ein Gerät, auf dem der Start von CPU1 abstürzt, ist also nach
  einem Neustart wieder auf einem Kern.
- **FPU auf CPU1 (anders als in 3.6 geplant):** nicht auf Anforderung in INFO, sondern gleich nach dem Start als erster
  Auftrag: die vier exakten Ergebnisse und der Waveshaper-Hash der FPU-Probe, auf CPU1 gerechnet. Stimmen sie, dürfen
  alle Parts hinüber; sonst bleiben Parts mit FPU-Engine (WSHAPE, HRMNC, PRTCL, WTABLE, SWARM, ACID) oder laufendem EQ
  auf CPU0 (`fx.c` `mix_fpu_parts`). Ein Fault dabei legt CPU1 still (Fallback), kein Absturz. Begründung: das Ergebnis
  müsste sonst gespeichert werden, und der Boot-Guard fängt den schlimmsten Fall ab (siehe Start). Konsole: `cpu2_fpu`.
- **Fehler im Betrieb:** Lesefehler, Fault, verspäteter Auftrag oder keine Antwort: CPU1 wird gehalten, CPU0 rendert
  allein weiter, bis zum Ausschalten gesperrt; `c1_poll` stellt die Option auf OFF und meldet „2ND CORE MISREAD: OFF“.
- **Menü:** MENU > SYSTEM > 2ND CORE, ON / OFF als Schalter wie die anderen Zeilen, **ON ab Werk** (seit 2026-12,
  Phase 1 des Audio-Plans; davor OFF / ON (BETA) als Text). Gespeichert als Bit 1 von `ui_prefs3` (`[15][25]`,
  gesetzt = OFF, `PREF_CPU2_OFF`); Bit 0 war das ON der ersten Builds (gesetzt = ON, solange OFF Standard war) und wird
  nicht mehr gelesen, bleibt aber gespeichert und wird nie neu belegt (append-only, wie alle Setting-Bits: 0 = Standard).
  Migration: keine Umrechnung nötig. Ein Gerät ohne gespeicherte Settings, eines mit einem Datensatz von vor dieser
  Änderung mit Bit 0 und eines ohne Bit 0 starten alle mit zwei Kernen (wer Bit 0 nicht gesetzt hatte, hatte nur den
  alten Standard, nie OFF gewählt); nur ein Datensatz mit Bit 1 (OFF im Menü gewählt, oder `cpu2.c` hat abgeschaltet)
  läuft mit einem Kern. (Die allerersten Builds nahmen Bit 7 von `ui_prefs2`, das ist seit MIDI OUT CLOCK OUT OFF.)
  Editor-Id 33 (nach MIDI OUTs 27..32), Wert 0 ON, 1 OFF; wirkt ab dem nächsten
  Einschalten. INFO: die CPU-Zeile heißt „CPU 1+2“, solange CPU1 mitrendert. Konsole: `cpu2_set`, `cpu2`,
  `cpu2_gave_up`, `cpu2_bad`, `cpu2_fpu`, `cpu2_blocks`, `cpu2_stack`. (Last von CPU1 und Stack-Tiefe stehen nur in der
  Konsole, nicht in INFO.)
- **Aufteilung:** seit dem Audio-Plan 2.8a aus den gemessenen Ticks des letzten Blocks und der Grundlast von CPU0 (3.5);
  die Kostenschätzung (`ENG_VCOST`) nur noch als Rückfall.
- **Budgets** (Toolchain 20260730), vor → nach Schritt 3 und 4: Image 549 664 → 553 244 B, RAM 42 992 → 43 120 B von
  51 200, Pool 377 536 → 380 608 B von 391 168 (Reserve 10 560, Pflicht 8 192). `track_t` ist mit `FELUCCA_CPU2` 16 Byte
  größer (die J-6-Einstellungen hatten 6 Byte des Pads belegt).
- **Tests:** `dualcore_test` (38 Szenen bitgleich, dazu die Aufteilung mit ungeprüfter FPU), `ui_test` (Menüzeile,
  Startentscheidung, Abschalten mit Meldung). Was kein Host-Test zeigen kann: der Start selbst, das Halten, der
  Fehlerpfad, die FPU auf CPU1, die Last.

### Gerätetest (Schritt 5), mit Wiederherstellungshardware und Flash-Backup

1. Installieren, mit 2ND CORE **OFF** einschalten: alles wie vorher (Klang, Speichern, USB, Update-Modus). Das prüft
   das Halten bei jedem Start.
2. Alle Reset-Wege mit OFF: OCT- + OCT+ 5 s (UBOOT), „Return to official V15“ bzw. ein Update, Neustart nach Absturz.
3. 2ND CORE **ON**, aus- und einschalten. INFO zeigt „CPU 1+2“; Konsole: `cpu2 1`, `cpu2_fpu 1`, `cpu2_bad 0`.
4. Lastszenen aus `CHECKLISTE.md` Abschnitt 4 messen, einmal OFF, einmal ON. 10 Minuten Volllast; `cpu2_bad` und
   `cpu2_gave_up` bleiben 0, `cpu2_stack` deutlich unter 2816.
5. Mit ON: Projekt speichern und laden, Einstellungen, eigene Samples, USB DISK, Update, alle Reset-Wege.
6. Klangvergleich OFF gegen ON an denselben Szenen (auf dem Host bitgleich).

### Erster Gerätetest (2026-11-13, JAN3000 v0.3-test, Stand b7249a7, ein Gerät)

- Installiert über den Web-Installer, startet normal.
- 2ND CORE ON: INFO zeigt „CPU 1+2“, der zweite Kern rendert mit.
- Szene mit 8 Stimmen (vier Spuren): **75 % mit OFF, 61 % mit ON.**
- Dichte Szene mit mehr als 8 Stimmen: 69–77 % mit OFF und mit ON. Vermutlich die Stimmenregelung (`voice_space` lässt
  bis 75 % Last weitere Stimmen zu); nicht nachgemessen, ob mit ON mehr Stimmen klingen.
- Noch offen aus der Liste oben: Dauerlauf unter Volllast, Speichern und Laden mit ON, die Reset-Wege, der
  Klangvergleich, die Konsolenwerte (`cpu2_fpu`, `cpu2_bad`, `cpu2_stack`).

### Standard ON (2026-12, Phase 1 des Audio-Plans, Branch `claude/audio-correct-cpu2`)

Der zweite Kern lief auf dem Gerät stabil, darum ist 2ND CORE jetzt ab Werk ON (Menü-Details und Migration: oben
unter „Menü“). Unverändert: der Start nur mit ON und nie nach einem gescheiterten Start (dann ein Kern, Option OFF,
„2ND CORE OFF: BAD START“), die FPU-Probe auf CPU1 beim Start (bis sie stimmt, bleiben die FPU-Parts auf CPU0), Lesefehler
oder Fault im Betrieb (Fallback, Option OFF, „2ND CORE MISREAD: OFF“). Neu dadurch: ein Absturz in den ersten 30 s aus
**irgendeinem** Grund stellt beim nächsten Start 2ND CORE auf OFF (gespeichert); im Menü wieder ON versucht es beim
übernächsten Start erneut. Host-Tests: `ui_test` (Standard, Zeile, Speichern: kein Datensatz / alter mit und ohne Bit 0
= ON, Bit 1 = OFF, Round-Trip), `settings_test` (das Byte bleibt wie gespeichert), `editor_test` (Id 33: ON / OFF, 0 ON).
Die Golden-Hashes (`tests/golden.txt`) sind unverändert: der Host-Harness entscheidet die Aufteilung selbst.

### Die Hall-Kerne auf CPU1 (2026-12-14)

Die Stufenmessung (`MESSLAUF_1.md`) zeigte: Ein Hall-Kern kostet am Gerät rund 310 µs je Halbpuffer, REVERB (HALL) und
SHIMMER zusammen 21 %, und beide liefen auf CPU0 nach den Parts, während CPU1 zu zwei Dritteln frei war. Jetzt rechnet
jeder der beiden Kerne die Eingabe des vorigen Blocks (0,73 ms später; die erste Reflexion kommt nach 21 ms) und
braucht deshalb nichts aus dem laufenden Block. So reitet er im Auftrag des Blocks an CPU1 mit, nach dessen Parts
(`fx.c hall_job`, `hall_due`, `C1_ARG` Bits 24 bis 25). Ohne zweiten Kern, bei falscher FPU oder schlafendem REVERB
rechnet CPU0 dieselben Kerne an derselben Stelle: gleiche Eingabe, gleiche Bits. `mix_split` zählt ihre Zeit als
Grundlast von CPU1, das Stimmenmodell ebenso (`voice_c1_q4`). Host-Tests: `chain_test` LAG (bitgleich mit dem Kern an
Ort und Stelle einen Block später, über Akkord, Ausklang, Schlaf und Aufwachen; rot ohne den Zwischenspeicher und
rot, wenn der Kern im Schlaf ausfällt; der SHIMMER schläft nur, wenn nichts mehr in ihm steckt; der kürzeste Weg
durch den HALL ist 948 Samples, darum braucht ein TYPE-Wechsel, der den Kern an Ort und Stelle rechnet, keinen
Zwischenspeicher), `dualcore_test` mit vier HALL-Szenen, eine davon mit CLOUD, die nach dem Kern in dieselbe
Stereoseite schreibt (bitgleich auf einem und zwei Kernen, auch unter ThreadSanitizer; rot, wenn CPU0 die Kerne noch
einmal rechnet, und rot, wenn CLOUD vor dem Hall schreibt), `voice_budget_test`
mit einer Zeile für 20 % Hall-Last auf CPU1 (AIR PAD 5 statt 6; ohne die Zählung nimmt die Notbremse 2 wieder weg).
Die Hashes der Szenen mit HALL oder SHIMMER in `idle_golden.txt`
(1), `idle2_golden.txt` (3) und `divcache_golden.txt` (2) sind neu geschrieben: Sie kommen aus einem alten Worktree,
den es mit dem Versatz nicht gibt; was sie für den Hall prüften, sichert jetzt der LAG-Nachweis zusammen mit den alten
Hashes, die der Kern an Ort und Stelle erfüllte. Die 139 Golden-Renders sind unverändert (der Host-Harness stellt ROOM
ein). Platz: Die fünf eigenen Bildschirmdateien (`ui_cards.c`, `ui_tools.c`, `ui_help.c`, `ui_fm6op.c`, `ui_vdrum.c`)
werden jetzt wie die übrigen UI-Dateien auf Größe übersetzt (`tools/size_fns.py`), die drei Blockpuffer liegen im Pool.
Am Gerät noch nicht gemessen.

