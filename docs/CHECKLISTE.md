# Checkliste: die Plaits-Engines auf dem FM-1

Stand: Firmware mit allen fünf Plaits-Engines (WSHAPE, HRMNC, PRTCL, WTABLE, SWARM). Alles hier ist auf dem Host
getestet (Tests, Golden-Renders, bitgleich gegen Plaits' Originalcode). Auf dem Gerät gelaufen ist sie inzwischen
zweimal (2026-11-13 mit dem zweiten Kern, 2026-12-11 der Messlauf des Audio-Plans: [MESSLAUF_1.md](MESSLAUF_1.md),
Abschnitt Ergebnisse); was dort noch nicht gemessen ist, steht unten zum Abhaken. Details:
[PLAITS_PLAN.md](PLAITS_PLAN.md).

## 1. Installieren

- [ ] `dist/M-Vave-OP1-Installer.zip` wie immer installieren.
- [ ] Startet normal (kein Hänger, kein Sprung in den Updater).
- [ ] MENU > SYSTEM > INFO zeigt die neue Version.

## 2. Die Engines in der Liste

- [ ] PRESETS: nach FM6 kommen **WSHAPE, HRMNC, PRTCL, WTABLE, SWARM**, danach LOFI … VDRUM wie bisher.
- [ ] EDIT gehalten + weiße Taste: 16 Engines auf F3 … G5 (alle weißen Tasten belegt), INIT auf F#5 wie bisher.
- [ ] Namen und Seiten-Titel nirgends abgeschnitten (PRESETS, EDIT, HOME).

## 3. Anhören, pro Engine

Für jede Engine: alle 8 Presets durchspielen, tief und hoch; HOME KNOB 1..4 = HARM TIMB MORPH CUT; AUX von 0 bis 127.

| Engine | Worauf hören | ok? |
| --- | --- | --- |
| WSHAPE | HARM ändert die Kurve, TIMB faltet (heller), MORPH macht den Dreieck schief | [ ] |
| HRMNC | TIMB schiebt den Spitzen-Oberton hoch, MORPH 127 = fast Sinus, AUX = Orgel. Helle Presets werden ganz oben leiser (gewollt, wie Plaits) | [ ] |
| PRTCL | MORPH unter 64: Nachhall nach dem Loslassen, über 64: tonale Pings; jeder Ton beginnt mit einem Klick | [ ] |
| WTABLE | TIMB / MORPH / HARM laufen durch die Wellen; HARM über der Mitte: in Stufen statt fließend | [ ] |
| SWARM | jeder Ton startet einen „Burst“ (schnell, dann ruhiger); MORPH hoch = Supersaw-artig | [ ] |

- [ ] ENV DEST SHP (oder LFO DEST SHP) bewegt bei allen fünf TIMB.
- [ ] Keine Klicks beim Anschlagen, beim Loslassen, beim Wechsel der Engine auf einer Spur.
- [ ] Lautstärke der fünf untereinander und gegen ANALOG / FM6 ungefähr passend (sie spielen jetzt in Plaits' eigenen
      Verhältnissen: WSHAPE 0,7, HRMNC 0,8, WTABLE 0,6, PRTCL und SWARM durch Plaits' Limiter).

## 4. CPU messen (das Wichtigste)

MENU > SYSTEM > INFO > CPU, **8 Töne gehalten** auf einer Spur, sonst nichts. Bisher gemessen: 4 Töne WSHAPE 39 %,
8 Töne 64 % (vor dem Sparen bei AUX 0).

| Engine / Preset | AUX | erwartet | gemessen (INFO CPU) | `parts` im schlimmsten Halbpuffer | Stimmen weggenommen |
| --- | --- | --- | --- | --- | --- |
| WSHAPE SOFT FOLD | 0 | ~50 % | 63 % | 54 % | 0 |
| HRMNC BRIGHT LEAD | 0 | ~66 % | 39 % | 29 % (ein Mono-Preset: eine Stimme) | 0 |
| HRMNC DRAWBARS | 127 | ~52 % | 76 % | 85 % | 2 |
| HRMNC AIR PAD | 30 | ~80 % | 60 % | **156 %** | 6 |
| PRTCL DUST CLOUD | 0 | ~55 % | 74 % | 96 % | 3 |
| WTABLE WAVE SCAN | 0 | ~65 % | 73 % | 96 % | 3 |
| SWARM SAW CLOUD | 0 | ~60 % | 69 % | 85 % | 3 |
| VDRUM Kit 1, 8 Lanes | - | - | 35 % | 26 % | 0 |

Gemessen am 2026-12-12 mit `tools/fm1_devtest.py` (MESSLAUF_1.md, Ergebnisse): 8 Töne 10 s gehalten, die FX-Kette
aus, 2ND CORE ON (der zweite Kern bekommt bei einer einzelnen Spur nichts: `cpu2_pct` 0 in jeder Zeile). Die
INFO-Zahl ist ein Mittel über die 10 s und täuscht: bei AIR PAD, PRTCL, WTABLE, SWARM und DRAWBARS liegt der Akkord
anfangs über 85 %, die Firmware nimmt dann gehaltene Töne weg (Spalte rechts), und erst der ausgedünnte Akkord ergibt
den Mittelwert. Maßgeblich ist der schlimmste Halbpuffer: eine HRMNC-Stimme mit OUT und AUX kostet 19 % eines
Halbpuffers, PRTCL und WTABLE 12 %, SWARM 10,6 %, WSHAPE 6,7 %. Die Erwartungen vom Host lagen bei den polyphonen
Zeilen um die Hälfte zu niedrig.

- [x] Über 85 % nimmt die Firmware Stimmen weg statt zu knacken: gemessen, kein Knacken in der Aufnahme, aber bei 8
      Tönen HRMNC AIR PAD fallen 6 der 8 Töne weg, bei PRTCL, WTABLE und SWARM 3. Das ist die nächste Baustelle des
      Audio-Plans (2.8: der zweite Kern rendert Stimmen eines Parts mit, DUALCORE_PLAN Schritt 7). Seit 2.8c
      (`claude/audio-split`) stiehlt eine Note oberhalb des Kostenmodells (`voice.c VOICE_PM`, 65 % eines Halbpuffers)
      beim Anschlag wie eine neunte Note. Der Host-Test `voice_budget_test` erwartet auf einem Kern 3 AIR-PAD-Stimmen,
      5 für PRTCL / WTABLE und 6 für SWARM bei `voices_shed` 0. Der Schutz gegen Überlast wurde beibehalten.
- [x] Nach 2.8 dieselbe Tabelle noch einmal gemessen. Ziel `parts` unter 85 % je Kern.
      Erwartung mit 2.8b (`claude/audio-split`): AIR PAD 7 Töne (4 Stimmen auf CPU1 = 78 %, 3 auf CPU0 = 58,5 % plus
      Grundlast), `cpu2_pct` nicht mehr 0 bei einer einzelnen HRMNC- oder WSHAPE-Spur; DRAWBARS 6, PRTCL / WTABLE 5,
      SWARM 6 Töne auf einem Kern (ihre Stimmen teilen nicht); `voices_shed` 0 in jeder Zeile.

#### Gerätelauf 2 auf `62010ad` (2026-12-13)

2ND CORE ON, acht MIDI-Töne je Preset. Der Läufer setzte ARP, Sends und INSERT zurück. `fx` lag bei 3–4 % Spitze.
Die Wertepaare in der Tabelle zeigen den Durchgang mit USB-Audio bei 44,1 kHz und den Durchgang ohne USB-Audio.
Details zur Volllast und zum Projekt A stehen in [MESSLAUF_1.md](MESSLAUF_1.md#gerätelauf-2-mit-phase-28-2026-12-13).

| Engine / Preset | INFO CPU | `parts` max % (CPU0) | `p1` max % (beide Kerne) | `audio_late` | `voices_shed` |
| --- | --- | --- | --- | --- | --- |
| WSHAPE SOFT FOLD | 45+27 / 44+26 | 32 / 32 | 50 / 49 | 0 / 0 | 0 / 0 |
| HRMNC BRIGHT LEAD | 31+19 / 30+19 | 10 / 10 | 23 / 23 | 0 / 0 | 0 / 0 |
| HRMNC DRAWBARS | 59+43 / 58+43 | 45 / 45 | 78 / 78 | 0 / 0 | 0 / 0 |
| HRMNC AIR PAD | 71+54 / 70+54 | 68 / 68 | 130 / 130 | 0 / 0 | 1 / 1 |
| PRTCL DUST CLOUD | 66+54 / 65+54 | 11 / 11 | 60 / 60 | 0 / 0 | 0 / 0 |
| WTABLE WAVE SCAN | 63+52 / 62+52 | 11 / 12 | 59 / 61 | 0 / 0 | 0 / 0 |
| SWARM SAW CLOUD | 69+58 / 70+58 | 10 / 12 | 62 / 62 | 0 / 0 | 0 / 0 |
| VDRUM Kit 1, 8 Lanes | 28+16 / 28+16 | 10 / 11 | 22 / 22 | 0 / 0 | 0 / 0 |

Alle acht Presets erreichten in beiden Durchgängen `audio_late` 0. Bei AIR PAD griff der Schutz bis zur Messung
während der zehn gehaltenen Sekunden je einmal ein (vorher sechsmal). `parts` misst CPU0. `p1` summiert die
Renderzeit der Spur auf beiden Kernen, daher entsprechen die 130 % bei AIR PAD einem Gesamtaufwand über beide Kerne.
`out` erreichte mit USB-Audio 2 % und ohne USB-Audio 1 % Spitze.

#### Gerätelauf 3 mit dem `mix_split()`-Fix (2026-12-13)

Paket `jan3000-mix-split-critical-path-74041f38.fwsc` vom Zweig `claude/mix-split-critical-path` (noch nicht
eingecheckt), 2ND CORE ON. Von den acht Presets wurde nur HRMNC AIR PAD wiederholt: mit USB-Audio `67+52`, ohne
`66+52`, `parts` 68 %, `p1` 132 / 130 %, `audio_late` 0, `voices_shed` 1, also wie in Lauf 2. Projekt A ohne
USB-Audio fiel von 104 auf 2 verspätete Halbpuffer, die Volllast von 24 154 auf 1 864 (mit USB-Audio) und von
14 955 auf 1 634 (ohne). Das Ziel 0 in der Volllast ist weiter offen. Die Tabellen stehen in
[MESSLAUF_1.md](MESSLAUF_1.md#gerätelauf-3-mit-dem-mix_split-fix-2026-12-13).
- [x] Gerätelauf 4 nach 2.11 (die Kettenlast im Stimmenmodell, die Zwei-Kern-Grenze je Kern), gemessen am
      2026-12-13: AIR PAD 8 Töne klingen als 6 mit `voices_shed` 0 (`72+53`, `p1` 113 %); Projekt A `audio_late` 0.
      Die Volllast blieb unverändert (`voices_shed` rund 4 600, `audio_late` 2 766 / 2 053): dort bindet das
      Stimmenmodell nicht, siehe [MESSLAUF_1.md](MESSLAUF_1.md#gerätelauf-4-mit-der-kettenlast-im-stimmenmodell-2026-12-13).
- [ ] Volllast ohne verspätete Halbpuffer: offen. Die FX-Kette ist ausgeschöpft (Hall-Kerne auf CPU1: 2 053 → 891
      verspätete Halbpuffer); das Stimmenmodell griff dort nicht
      ([MESSLAUF_1.md](MESSLAUF_1.md#warum-das-stimmenmodell-in-der-volllast-nicht-greift-2026-12-14)). Seit 2026-12-14
      rechnet es mit den am Gerät gemessenen Mitteln je Engine, den eigenen Kosten jedes Parts, INSERT und EQ, und
      seine Grenze liegt bei 77 % ([MESSLAUF_1.md](MESSLAUF_1.md#kosten-je-engine-am-gerät-und-das-neue-stimmenmodell-2026-12-14)).
      Am Gerät (`abef623`): Das Modell greift (635 eigene Übernahmen statt 70), verspätete Halbpuffer 891 → 586,
      abgeworfene Stimmen 4 212 → 3 555. Projekt A und AIR PAD bleiben grün. Die Volllast bleibt rot: CPU0 rendert im
      Mittel 75 %, mit TIMER5 liegt jeder zehnte Halbpuffer über 85 %
      ([MESSLAUF_1.md](MESSLAUF_1.md#woher-die-restlichen-abwürfe-kommen-2026-12-14-ohne-installation)). CHORUS und
      DELAY auf CPU1 brächten nur 1,5 bis 3 Punkte (CPU1 rechnet nur neben den Parts, und dort ist es fast so voll wie
      CPU0), der FLANGER klänge einen Block später anders. Die Grenze auf 70 % bringt 5 Punkte und kostet Stimmen. Offen.
      Die Diagnose je Halbpuffer (`a4c12b6`, 2026-12-14): Jeder verspätete Halbpuffer rechnet zu lange, meist einer mit
      Notenstarts (`ev` doppelt so teuer wie im Mittel), um höchstens 690 µs. Kein Start wartet auf USB-MIDI, Flash oder
      gesperrte Interrupts (USB-Audio lief nicht mit; es verlängert das Rechnen). Hörbar wird es, weil die Quittung
      nach dem Rechnen die Meldung des nächsten Halbpuffers löscht: 1 448 der 1 486 kosteten einen ganzen Halbpuffer,
      der nie gerechnet wurde (2,9 ms alter Klang, der Song rutscht 2,9 ms nach)
      ([MESSLAUF_1.md](MESSLAUF_1.md#woher-die-aussetzer-kommen-a4c12b6-2026-12-14)).
- [ ] Quittieren vor dem Rechnen (`fm1_alnk0_irq`, mit Ventil: der zweite verspätete Halbpuffer in Folge lässt den
      nächsten aus):
      - [x] Host-Test mit dem verlorenen Halbpuffer (`audio_test`, rot mit der alten Reihenfolge), Build, ISR-Budget.
      - [x] Am Gerät (`6c71f36`, 2026-12-14), Volllast 10 Minuten: 344,61 Halbpuffer je Sekunde, nie gerechnet nur
            noch die 44 des Ventils statt 1 448, der längste Überlauf 654 µs (unter 2,18 ms), die Hauptschleife so oft
            wie vorher, kein Neustart. `audio_late` 7,2 → 9,1 je 1 000, wie erwartet; es zählt keine Knackser mehr (die
            Ampel in DEVTEST bleibt dort rot)
            ([MESSLAUF_1.md](MESSLAUF_1.md#quittieren-vor-dem-rechnen-am-gerät-6c71f36-2026-12-14)).
      - [ ] Anhören: Volllast fast ohne Knacken (erwartet: eine Auslassung alle 14 Sekunden, aus dem Ventil).
- [x] Die FX-Kette Stufe für Stufe gemessen (2026-12-14, `MESSLAUF_1.md`): ein Hall-Kern 310 µs, ein Chorus-Send weckte
      in der seriellen Kette alle vier Busse (27 % statt rund 5 %).
- [ ] Die Busse nebeneinander, MIX 2 als Zuführung in den REVERB (Host-Tests und Emulator; noch nicht am Gerät):
      - [ ] Neues Projekt, nur CHO-Send auf einer Spur: man hört Chorus ohne Shimmer, Echo und Hall; INFO CPU deutlich
            unter dem Wert mit der Kette.
      - [ ] FX › MIX 2: CHR, SHR, DEL aufdrehen bringt Chorus, Shimmer und Echos hörbar in den Hall; REV 0 macht den
            Hall stumm; kein Knacken beim Drehen.
      - [ ] Ein Projekt von vor der Trennung laden: MIX 2 zeigt DEL voll, CHR und SHR mit den alten Werten; der Hall
            klingt wie vorher.
      - [ ] Speichern, ausschalten, laden: MIX 2 wie eingestellt.
      - [x] Am Gerät gemessen (`b725c7e`, 2026-12-14): mit Zuführungen auf 0 »nur CHORUS« 789 → 185 µs, »nur DELAY«
            451 → 137 µs; alle vier Effekte zusammen unverändert rund 780 µs und überlastet.
- [ ] Die Hall-Kerne auf CPU1 (REVERB HALL und SHIMMER einen Block später, 0,73 ms; Host-Tests und Emulator, noch nicht
      am Gerät; [DUALCORE_PLAN.md](DUALCORE_PLAN.md#die-hall-kerne-auf-cpu1-2026-12-14)):
      - [x] Die Stufenläufe (`c2145e0`, 2026-12-14): `fx` auf CPU0 435 → 128, 476 → 161, 777 → 258 µs; `audio_late` in
            »alles« 528 → 256; CPU1 36 → 51 % ([MESSLAUF_1.md](MESSLAUF_1.md#die-hall-kerne-auf-cpu1-c2145e0-2026-12-14)).
      - [x] AIR PAD 8 Töne und Projekt A: `voices_shed` 0, `audio_late` 0; Projekt A `fx` 776 → 236 µs (grün), AIR PAD
            unverändert 73+54 %. Zweiter Kern ohne Aufgabe, Fehler oder Absturz, Stack höchstens 960 B.
      - [ ] Anhören: HALL und SHIMMER klingen wie vorher (der Versatz von 0,73 ms ist nicht hörbar), kein Knacken beim
            Umschalten von TYPE, beim Ein- und Ausschalten von 2ND CORE und beim Aufwachen aus der Stille.
      - [ ] Die Bildschirme mit den fünf jetzt auf Größe übersetzten Dateien (Karten, TOOLS, HELP, FM6-Operatoren,
            VDRUM) zeichnen nicht spürbar langsamer.

### Stimmen nach CPU (neu)

- [ ] 4 Parts mit je 5 Noten (wie gemessen): Es klingen jetzt mehr als 8 Noten (erwartet 9–10 mit den Plaits-Engines),
      die CPU geht bis etwa 75–80 %, es knackt nicht.
- [ ] Dasselbe mit ANALOG oder LOFI auf den Parts: deutlich mehr Stimmen.
- [ ] Ein großer Akkord auf allen Parts gleichzeitig: kein Aussetzer.

## 5. Alte Sounds

Projekte und User-Presets mit den entfernten Engines laden als erstes Preset des Nachfolgers (die Steps und der Rest
des Sounds bleiben):

| alt | lädt als |
| --- | --- |
| PHASE | WSHAPE SOFT FOLD |
| VOICE | WTABLE WAVE SCAN |
| TRIO | HRMNC DRAWBARS |
| SLICE | SWARM SAW CLOUD |
| DBOX | DRUM |

- [ ] Ein altes Projekt laden (falls noch eins mit diesen Engines da ist): lädt, spielt, nichts hängt.
- [ ] Favoriten (Sterne) der übrigen Engines sind noch da.

## 6. Offene Entscheidungen (für dich)

- [ ] **HRMNC / SWARM Stimmengrenze:** erst nach der CPU-Messung.
- [ ] **SWARM Burst:** jeder Ton startet einen Burst (wie Plaits mit Trigger, wie am Grind). Alternative: der Schwarm
      läuft gleichmäßig durch (besser für lange Flächen). Sag Bescheid, wenn du das lieber hättest.
- [ ] **Presets nach Gehör:** Die 40 neuen Presets habe ich nach den Parametern gebaut, nicht nach Gehör. Was nicht
      gut klingt, sag mir, oder speichere es als User-Preset und nenn mir die Werte.
- [ ] **J-6 Chord Mode (SCL > CSET):** ist wieder drin (siehe unten); auf dem Gerät durchprobieren.
- [x] **Flash:** FLUTE und SAX sind raus (63 KB frei, siehe Abschnitt 9).

## 7. Akkorde: SCL > CHORD mit den Sets des J-6

SCL > CSET (aus dem Branch `claude/cset-chords`, jetzt zusammengeführt) **ersetzt SCL > ORCHID**: die 100 Chord Sets
des Roland J-6, jede Taste ein Akkord des gewählten Sets. Ein Projekt mit ORCHID an lädt mit CSET aus.

- [ ] SCL, mit SELECT zu CHORD: KNOB 1 läuft OFF .. POW und weiter SET 1 .. 100, KNOB 3 springt nach Stilrichtung
      (vor SET 1 zurück zu POW). Eine eigene CSET-Seite gibt es nicht mehr (Phase 2).
- [ ] F3 .. E4 spielen die Akkorde des Sets in der Lage der J-6-Liste; Oktavtasten und TRN verschieben sie.
- [ ] Die Seite zeigt den zuletzt gespielten Akkord. Ein Set macht die Spur POLY, eine Akkordform gibt die vorige
      VOICE zurück. SCL halten, KNOB 3: dieselbe Liste; SAVE halten nimmt den Wechsel zurück.
- [ ] STEP und Live-Aufnahme schreiben die Akkorde; MIDI-Noten spielen ebenfalls den Akkord ihrer Taste.
- [ ] Projekt speichern und laden: ON und Set bleiben pro Spur.

Außerdem gibt es weiterhin **SCL > CHORD** (CHRD, VOIC: eine Taste ein Akkord der Tonart oder ein fester Typ) und
**GLO > KEY** (eine Akkordfolge über die Patterns, wie beim OP-Z). Mit dem Merge kamen auch die **Legato-Aufnahme**
(gebundene Töne bleiben beim Live-Aufnehmen gebunden) und der **VDRUM-Kick ohne Rauschen** im Ausklingen zurück.

## 9. FLUTE und SAX als Dateien, Presets als Datei

- [ ] SAMPLE zeigt ab Werk nur noch PIANO; GRAIN CLOUD PAD und GLITCH nehmen jetzt PIANO als Quelle.
- [ ] Web-Editor > Samples > USR1 > **Slot file**: `samples/FLUTE.slot` (im Installer-ZIP) laden, SAMPLE SET USR1: klingt
      wie früher FLUTE (gehaltene Töne halten durch die Schleife). Dasselbe mit `SAX.slot`. USR1 hält eins von beiden.
- [ ] Web-Editor > Library: Sounds speichern, mit Tags (BASS, LEAD, PAD, ...) versehen, **Export presets**: die Datei
      schickst du mir, ich mache daraus Werks-Presets (`tools/import_presets.py`; gleicher Name ersetzt, neuer Name kommt
      dazu). Ein Werks-Preset hält: E0..E7, ATK DEC SUS REL, ENV>FLT, MONO; LFO, Matrix u. a. gehen dabei verloren.

- [ ] Web-Editor > **Projects > Presets on the device**: die User-Preset-Plätze U01 .. U32 wie Dateien. **Download**
      lädt eins als Datei, **Replace** (oder die Datei auf die Zeile ziehen) ersetzt einen Platz, **Upload files**
      schreibt mehrere (gleicher Name ersetzt, sonst ein leerer Platz), **Download all** alle in eine Datei. Danach am
      Gerät in PRESETS nachsehen: die neuen stehen neben den Werks-Presets.

## 10. Editor ohne Gerät

- [ ] Editor öffnen (Installer-Seite > Editor, oder der Link), oben **Ohne Gerät** klicken: nach ein paar Sekunden
      „Verbunden“, darunter die Tastatur-Zeile. Sprache oben rechts: Deutsch.
- [ ] Tastatur: A W S E D … spielt, Z / X Oktave, C / V Anschlag. Spur 1–4 oben wählen: die Tasten spielen diese Spur.
- [ ] Sound-Tab: Engine und Preset wählen, Regler drehen, man hört es sofort.
- [ ] Bibliothek: „Aktuellen Sound speichern“, mit Tags versehen, „Presets exportieren“ (die Datei an mich).
- [ ] Ein MIDI-Keyboard am Mac spielt den Sound mit (Chrome fragt nach MIDI-Zugriff).
- [ ] Am echten Gerät (Verbinden statt Ohne Gerät): die Tastatur spielt auch dort.
- [ ] FM-1 einmal **Verbinden**: unter Projekte > Presets am Gerät steht „Kopie dieser Seite: <Datum>“ (die User-Presets
      liegen jetzt im Browser). Trennen, **Ohne Gerät**: dieselben Presets sind da und klingen wie am FM-1 (Sound-Tab
      oder Bibliothek > User-Presets > Laden). Bearbeiten, mit SAVE am virtuellen Gerät bzw. im Editor ablegen.
- [ ] Wieder **Verbinden**: Button „Presets von „Ohne Gerät“ aufs FM-1“ bringt sie zurück (fragt vorher, Liste).

## 11. Werks-Presets der Reihe nach überarbeiten

- [ ] Sound-Tab: „Werks-Presets bearbeiten: Änderungen merken“ ist an (Standard).
- [ ] Ein Werks-Preset in der Liste wählen, Regler drehen: rechts steht „<NAME>: deine Fassung“. Das nächste Preset
      wählen, wieder drehen, … Zurück zum ersten: deine Fassung kommt wieder (in der Liste mit ✎ markiert).
- [ ] „Zurück zum Werkszustand“ verwirft die eigene Fassung des gewählten Presets.
- [ ] Am Ende „Bearbeitete exportieren“: eine Datei mit allen bearbeiteten Presets, die schickst du mir (sie ersetzen
      die Werks-Presets gleichen Namens). Die Fassungen liegen auch in der Bibliothek (Tag „edited“).

## 12. ACID (TB-303-Bassline)

Noch nicht auf dem Gerät gelaufen. Engine 22, in PRESETS ganz am Ende.

- [ ] EDIT gehalten + **D#5** (schwarze Taste über den weißen): lädt ACID, die LED leuchtet, solange ACID gewählt ist.
- [ ] Presets durchhören: ACID LINE, SQUELCH, SQR ACID, RUBBER, DIST 303, DEEP SUB, SCREAM, SOFT BASS. Jedes lädt
      sein Pattern mit (ACID 2 .. 5 bzw. ACID): PLAY drücken, es läuft eine Acid-Linie.
- [ ] HOME KNOB 1..4 = CUT RES ENV DEC; auf der ACID-Seite auch WAVE TUNE ACC DIST. RES hoch: quietscht, pfeift aber
      nicht dauerhaft; DIST hoch: verzerrt, ohne Brummen.
- [ ] Accent (Schritt mit ACCENT, Velocity 127): lauter, kürzer, heller; mehrere Accents hintereinander öffnen den
      Filter immer weiter („Wow“).
- [ ] Slide (Schritt mit SLIDE): der Ton gleitet in den nächsten, ohne neuen Anschlag.
- [ ] SEQ + **RANDOM** (D#4) auf einer ACID-Spur: „RANDOM ACID“, eine neue Linie in der Tonleiter der Spur (CHR = Moll),
      Schritt 1 Grundton mit Accent. **COOK** schaltet auch Slides um.
- [ ] Web-Editor, Sequencer-Tab mit einer ACID-Spur: das orange **TD-3-Raster** (Note, Oktave ▲/▼, Zeit ♪/—/·, ACC,
      SLD) schreibt sofort in die Schritte; „Acid würfeln“ würfelt eine Linie.
- [ ] CPU: 4 Spuren ACID gleichzeitig laufen lassen, MENU > SYSTEM > INFO > CPU notieren (auf dem Host kostet ACID
      etwa ein Drittel von ANALOG).

## 8. Erledigt in diesem Durchgang

- [x] WSHAPE sparsamer (AUX 0: Plaits' zweiter Ausgang wird nicht gerechnet, OUT bitgleich)
- [x] HRMNC (Plaits Additive), bitgleich mit Plaits
- [x] PRTCL (Plaits Particle) mit Diffusor pro Part, Delays auf 7/10 gekürzt, bitgleich mit Plaits (volle Längen)
- [x] WTABLE (Plaits Wavetable) mit 8-Bit-Tabellen und Wellen-Cache pro Part, bitgleich mit Plaits (16-Bit-Tabellen)
- [x] SWARM (Plaits Swarm), bitgleich mit Plaits
- [x] Pegel aller fünf wie in Plaits
- [x] alle Host-Tests, Golden-Renders (nur die Plaits-Engines neu), Web-Editor, Doku
