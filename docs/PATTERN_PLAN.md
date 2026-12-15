# SEQ > PATTERN: Patterns pro Szene, wie auf der K.O. II

Stand: umgesetzt am 15.12.2026 (scene.c, opstore.c, ui_pages.c PATN_OPS; Tests in tests/pattern_test.c), auf dem Gerät
noch nicht ausprobiert. Ersetzt auf SEQ > PATTERN die Kette der Projekt-Slots A–D. Wo die Umsetzung vom Entwurf abweicht,
steht es unten dabei.

## Was die K.O. II (EP-133) macht

- Eine Szene ist laut TE „an arrangement of patterns“: Sie merkt sich, welches Pattern jede Gruppe A–D spielt.
  Bis zu 99 Patterns pro Gruppe und 99 Szenen pro Projekt (<https://teenage.engineering/guides/ep-133/workflow>).
- Die Szene verweist auf das Pattern, sie kopiert es nicht: Ein geändertes Pattern ändert sich in jeder Szene, die es
  spielt. TE schreibt das nicht wörtlich; Rezensionen und Nutzer bestätigen es
  (<https://www.soundtech.co.uk/musicians-blog/our-guide-ep133-koii-sampler-composer-teenage-engineering.html>,
  <https://www.elektronauts.com/t/teenage-engineering-ep-133-k-o-ii/203660?page=193>).
- Pattern einer Gruppe wählen: in MAIN die Gruppentaste halten und MINUS/PLUS drücken oder die Nummer auf den Pads
  tippen; SHIFT+GROUPA springt zum nächsten leeren Pattern (<https://teenage.engineering/guides/ep-133/modes>, 8.3).
- SHIFT+MAIN (commit) dupliziert die Szene. Laut mehreren Nutzern bekommt die Kopie neue, eigene Pattern-Nummern; TE sagt
  dazu nichts (<https://www.elektronauts.com/t/teenage-engineering-ep-133-k-o-ii/203660?page=97>).
- Szenenwechsel beim Spielen: sofort (Grundeinstellung), am Taktende oder am Pattern-Ende
  (<https://teenage.engineering/guides/ep-133/system>).
- Der Song ist eine Liste von Positionen, jede verweist auf eine Szene (<https://teenage.engineering/guides/ep-133/workflow>, 6.2).

## Was du auf dem FM-1 bekommst

### Patterns und Szenen

- Jede Spur hat 16 Patterns. Pattern n einer Spur ist das, was Szene n bisher auf dieser Spur hatte.
- Jede Szene merkt sich pro Spur eine Pattern-Nummer. Neu und in alten Projekten spielt Szene n auf jeder Spur Pattern n:
  Alles klingt wie bisher.
- Spielen Szene 2 und Szene 3 auf Spur 1 Pattern 3, ist das ein und dasselbe Pattern. Änderst du es in Szene 2, ist es
  in Szene 3 auch geändert.
- Ein Pattern bleibt immer auf seiner Spur, wie bei der K.O. II die Patterns auf ihrer Gruppe.
- FX TRACKS und KEY gehören weiter zur Szene, nicht zu einem Pattern.

### Die Seite SEQ > PATTERN (vierte Seite von SEQ)

- Sie zeigt die laufende Szene. Eine andere Szene wählst du wie bisher mit SEQ gehalten und einer weißen Taste.
- KNOB 1–4: das Pattern von T1–T4 in dieser Szene, 1–16. Wer KNOB n dreht, wählt damit auch Spur n aus.
- Weiße Tasten F3 bis G5: Pattern 1–16 der ausgewählten Spur (die zuletzt gedrehte oder wie überall gewählte); die LED
  zeigt, welches sie spielt. Die Tasten klingen auf dieser Seite nicht, die schwarzen Tasten tun hier nichts.
- Beim Drehen zählt je Durchlauf der Hauptschleife nur das Ziel: Die Raststufen eines Durchlaufs ergeben einen einzigen
  Wechsel, schnelles Drehen überspringt also Patterns; eine weiße Taste springt direkt hin.
- Karten: T1 T2 T3 T4, jeweils mit der Pattern-Nummer (blass, wenn das Pattern leer ist).
- Feld: ein Raster aus 4 Spuren × 16 Patterns. Ein Pattern mit Inhalt ist halb hell, das gespielte hell (das der
  gewählten Spur in der Akzentfarbe), darüber steht die Szene („SCENE 2“) und rechts, welche Spur die Tasten setzen
  („KEYS T1“) oder welche Szene wartet („NEXT 6“). Im Seitentitel unten steht die Szene mit („PATTERN S2“).
- Der Wechsel geht sofort, gestoppt wie spielend: Die Spur spielt ab dem Step weiter, an dem sie gerade ist (ist die
  neue LEN kürzer, an der entsprechenden Stelle der neuen Länge).
- Ein Wechsel leert das Undo (SAVE gehalten), wie heute ein Szenenwechsel; zurückdrehen holt das alte Pattern unverändert
  zurück, weil nichts überschrieben wird.
- Automation: Alle vier Spuren einer Szene teilen sich 128 Automations-Einträge. Bräuchten die gewählten Patterns
  zusammen mehr, wird der Wechsel mit AUTOMATION FULL abgelehnt und nichts ändert sich (ebenso eine Szenenwahl).
  Dasselbe gilt für den Eintrag in der Bank: Die Patterns einer Nummer (Pattern n aller vier Spuren) zusammen haben
  höchstens 128 Einträge; ein Wechsel, nach dem das nicht mehr stimmen würde, wird ebenso abgelehnt.
- Wartet gerade ein Szenenwechsel (von Hand oder die nächste Szene des Szenen-Songs), wird er beim Pattern-Wechsel
  zurückgenommen und sofort neu vorbereitet, damit er die neue Zuordnung kennt; der Song läuft weiter.
- OCT– geht zurück wie auf jeder Seite; PLAY und REC tun hier, was sie überall tun.
- Meldungen: „T1 PATTERN 3“ nach einem Wechsel; SCENE MEMORY FULL, AUTOMATION FULL, STOP THE SONG FIRST (eine Kette
  aus dem Editor spielt) oder SCENE DAMAGED, wenn nichts geschah. Passte eine wartende Szene danach nicht mehr, fällt
  ihre Wahl weg und danach steht NEXT: MEMORY FULL oder NEXT: AUTOMATION FULL.

### SEQ gehalten (SCENES)

- Szene wählen: wie bisher, am Ende des Patterns oder am nächsten Takt (MENU > CONTROL > SCENE CHANGE). Alle Spuren
  starten dort bei Step 1, auch die, deren Pattern in beiden Szenen gleich ist.
- OCT+ gehalten (Kopie): Die neue Szene bekommt eigene Kopien aller vier Patterns (ihre eigenen Nummern) sowie die
  FX TRACKS und den KEY. „Frei“ ist eine Szene, die leer ist und deren Patterns keine andere Szene benutzt.
- OCT– gehalten (Leeren): löscht die Patterns mit der Nummer dieser Szene sowie ihre FX TRACKS und ihren KEY und stellt
  ihre Spuren auf die eigenen Nummern zurück. Patterns mit anderen Nummern bleiben unberührt. Benutzt eine andere Szene
  ein Pattern dieser Szene, ist es dort danach auch leer.
- Eine Szenen-Zelle ist belegt, wenn die Szene etwas spielt: eines ihrer vier Patterns, ihre FX TRACKS oder ihr KEY hat
  Inhalt.

### Szenen-Song und A–D-Kette

- Der Szenen-Song bleibt, wie er ist: Er verweist auf Szenen-Nummern und spielt deren Patterns mit.
- Die A–D-Kette verschwindet vom Gerät: die Seite, ihre Tasten, REC-Ketten (rund 6 KB Code, die das Image für die
  neue Seite braucht). In Projekten gespeicherte Ketten laden und speichern weiter unverändert, der Editor bearbeitet
  und spielt sie noch. Die Ketten-Engine (song_chain.c) bleibt im Image, auch ihr Teil für Änderungen im laufenden Song,
  den nichts mehr auslöst; sie auszubauen ist ein eigener Schritt (gäbe rund 21 KB Pool frei).
- Was damit wegfällt: Sequenzen aus anderen gespeicherten Projekten (Slots A–D) in einem Song spielen, und eine Kette
  beim Spielen mit REC und den Tasten tippen. Reihenfolge, Wiederholungen, LOOP und pro Abschnitt andere Spuren deckt
  der Szenen-Song mit den Patterns ab; eine stumme Spur ist ein leeres Pattern.

## Speicher (nur angehängt, nichts umgedeutet)

- Die Szenen-Bank bleibt Szene für Szene im heutigen gepackten Format. Eintrag n hält die Patterns n aller vier Spuren
  und die FX TRACKS und den KEY von Szene n.
- Neu ist eine Tabelle: 16 Szenen × 4 Spuren × 4 Bit = 32 Byte, im Kopf der Bank (Version 2). Sie wird nur geschrieben,
  wenn mindestens eine Szene ein Pattern mit fremder Nummer spielt; sonst bleibt die Bank Byte für Byte Version 1.
- Ältere Firmware liest Version 1 wie bisher. Version 2 lehnt sie ab, wie heute schon eine Bank mit einem KEY pro Szene
  oder mit 128 Steps, und lädt dann nur die Szene, die beim Speichern lief.
- Kosten: Eine Bank der Version 2 hat 32 Byte weniger Platz (7848 statt 7880 Byte, Kopf 84 statt 52 Byte); ist sie zu
  voll, wird der Verweis mit SCENE MEMORY FULL abgelehnt und nichts ändert sich. Die Tabelle liegt im Pool (64 Byte,
  ausgepackt), dazu ein Merker pro Szene; das RAM (.data+.bss) ist mit der Seite zusammen sogar kleiner geworden.
- Alte Projekte: Die Tabelle fehlt, also spielt jede Szene ihre eigenen Nummern.
- Die Web-Bibliothek und der Bounce lesen die Bank mit dem Code der Firmware (felucca_bounce.wasm): Sie können
  Version 2, sobald das wasm neu gebaut ist; ein altes wasm sieht bei Version 2 nur die laufende Szene.

## Wie es intern funktioniert

- Die Spuren halten die vier Patterns der laufenden Szene und deren FX TRACKS und KEY; genau diese Teile fehlen in der
  Bank. Heute fehlt dort die ganze laufende Szene: Das ist der Sonderfall „jede Szene spielt ihre eigenen Nummern“.
- Pattern-Wechsel (Hauptschleife): Das neue Pattern wird aus seinem Eintrag entpackt, die Spur mit gesperrten
  Interrupts getauscht (Steps, LEN DIV SWING GATE QUANTIZE, ihre Automation und Locks), das alte Pattern zurück in seinen
  Eintrag gepackt. Vorher wird geprüft, ob es in die Bank passt.
- Szenenwechsel: Der Puffer wird aus bis zu fünf Einträgen zusammengesetzt. Die Audio-ISR tauscht am Pattern-Ende nur
  die Teile, die sich ändern; die Automation der Spuren, die bleiben, bleibt. Ob das Zurückpacken passt, prüft die ISR
  einmal pro Wechsel mit einer oberen Schranke, wie sie heute die abgehende Szene misst.
- Zum Umpacken dient der zweite Puffer der Kette (chain.source[1]), frei, solange keine Kette spielt; auf dem Gerät
  spielt keine mehr. Kein zusätzlicher Pool.

## Tests

- tests/pattern_test.c (neu): PAGE (Tasten ohne Ton, LED, Knöpfe mit Spurwahl und Anschlag, PLAY, REC, die Signatur des
  Felds), REF (der Verweis), NOW (Wechsel spielend ab dem laufenden Step, die anderen Spuren, ihre Automation und die
  FX TRACKS unberührt), AUTO (128 Einträge, auch pro Bank-Eintrag), FULL (Kopf mit Tabelle zu voll: abgelehnt, ohne
  Tabelle wie bisher), BANK (Version 1 Byte für Byte, Version 2 hin und zurück, kaputte Tabellen und Köpfe abgelehnt),
  SONG (wartende Szenen von Hand und aus dem Szenen-Song werden neu vorbereitet), COPY und CLEAR nach den Regeln oben,
  dazu 4000 zufällige Schritte gestoppt und 6000 spielend gegen ein Modell der 64 Patterns. Dass die Tests scheitern
  können, ist mit absichtlichen Fehlern geprüft: 14 von 14 im Kern erkannt, 5 von 6 in der Seite (der sechste nimmt die
  Tabelle aus der Signatur des Felds, die sich über die Generation der Bank trotzdem ändert: kein sichtbarer Fehler).
- scene_test, ssong_test, opstore_test: unverändert grün. songchain_test prüft die Ketten-Engine jetzt direkt (LOOP,
  Übergabe im Spiel, FX TRACKS je Abschnitt) und dass PLAY und REC auf PATTERN die normalen sind.
- ui_test, workflow_test, ui_render: die Prüfungen der alten Seite sind entfernt oder auf die neue umgestellt; ui_render
  zeichnet die Seite in neun Zuständen (pattern, pattern_empty, pattern_t2, pattern_playing, pattern_next,
  pattern_hot, pattern_msg, pattern_s16, pattern_full) in allen Paletten.
