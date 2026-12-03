# Code-Review Parkhaus (A04-05)

Review der Firmware von Kasse und Schranke, Stand Tag `v1.1` (Commit `f082a10` auf `main`). Alle Zeilenangaben beziehen sich auf diesen Stand. Das Refactoring liegt im Branch `refactoring`. Das Verhalten der Applikation soll sich nicht ändern.

## Geprüft

| Datei | Zeilen | Inhalt |
|---|---|---|
| `src/kasse/main.cpp` | 475 | HTTP-Schnittstelle, Personalbereich, serielle Kommandos, Ruftaste-Verwaltung |
| `src/schranke/main.cpp` | 491 | Servos, Anfragen an die Kasse, Ruftaste, Weboberfläche, serielle Kommandos |
| `lib/ParkLogic/` | 435 | Gebühr, Zahlstatus, Fristen, Datenbank |
| `lib/ParkProtocol/` | 168 | JSON- und URL-Helfer, Pseudonymisierung |
| `include/config.h` | 58 | Konstanten für beide Picos |
| `src/*/pages.h`, `include/webstyle.h` | 322 | HTML, CSS und JavaScript als Raw-Strings |

Die Gebührenberechnung ist bereits sauber von der Hardware getrennt (`ParkLogic` kennt weder Servo noch Pins noch Serial) und hat 51 Unit-Tests. Das ist die Ausgangslage, auf der das Refactoring aufbaut.

## Zusammenarbeit

Jan und Ylldrit haben den Code der Parkhaus-Applikation gemeinsam im Pair Programming durchgesehen und besprochen.

Die schriftlichen Findings (R01 bis R18), das Refactoring in den Commits dieses Branches und die Reflexion wurden am 03.12.2026 im Auftrag der Gruppe mit dem KI-Assistenten Claude Code erstellt. Er hat den Code von `f082a10` gelesen, die Findings formuliert, die Umbauten in kleinen Schritten umgesetzt und nach jedem Schritt Unit-Tests und Build ausgeführt. Deshalb tragen die Commits das Datum 03.12.2026.

## Findings

Priorität: **H** hoch (Fehlerrisiko oder starke Duplizierung), **M** mittel, **N** niedrig. Status: umgesetzt oder nicht umgesetzt, Begründung im Abschnitt «Reflexion».

| Nr | Datei, Zeile | Problem | Vorschlag | Prio | Status |
|---|---|---|---|---|---|
| R01 | `kasse/main.cpp:52`, `schranke/main.cpp:69` | Die Funktion `num` sagt nicht, was sie tut. | Umbenennen in `toDecimal`. | M | umgesetzt |
| R02 | `schranke/main.cpp:185, 254, 264, 351, 356` | `finish`, `report`, `doEntry` sind unklar. `handleEnter` und `handleExitRequest` heissen anders als `handleExit` auf der Kasse, obwohl sie dasselbe Muster haben. | Namen nach Aufgabe wählen: `withLatency`, `showOutcome`, `performEntry`. | M | umgesetzt |
| R03 | `config.h:37`, `schranke/main.cpp:27-129` | Deutsche und englische Bezeichner gemischt (`PIN_SERVO_EINFAHRT` neben `SERVO_ANGLE_CLOSED`, `Barrier` neben `gate`). Einbuchstabige Namen (`b`, `o`, `q`, `d`, `r`). | Bezeichner englisch, Anzeigetexte deutsch. Sprechende Namen statt Buchstaben. | M | umgesetzt |
| R04 | `ParkLogic.cpp:27, 113, 186` | Magic Numbers: Kennzeichenlänge 3 bis 8, Zeitraffer 1 bis 3600, Ticketzähler 9999. | Benannte Konstanten in `ParkLogic.h`. | M | umgesetzt |
| R05 | `kasse/main.cpp:48, 472`, `schranke/main.cpp:246` | Tarif, Löschfrist und Zahlungsfrist stehen als Text ein zweites Mal im Code («CHF 2.00 pro angefangene 30 Minuten», `retention=24h`, «älter als 15 Minuten»). Wer den Tarif ändert, muss drei Stellen finden. | Texte aus `BLOCK_RAPPEN`, `BLOCK_SECONDS`, `RETENTION_SECONDS` und `PAID_VALID_SECONDS` erzeugen. | H | umgesetzt |
| R06 | `kasse/main.cpp:44, 61, 70, 217, 464`, `schranke/main.cpp:66, 77, 86, 135, 145, 147, 291, 446` | Magic Numbers in der Firmware: Puffergrössen, Protokollgrössen, Intervalle, Timeouts, Servo-Pulsbreiten, Baudrate. | Benannte Konstanten in `config.h` und `ParkLogic.h`. HTTP-Statuscodes (200, 401, 404) und die FNV-1a-Konstanten in `pseudonymize` bleiben, weil das Protokoll und der Algorithmus sie festlegen. | H | umgesetzt |
| R07 | `kasse/main.cpp:253-281, 283-317, 361-401, 457-475` | Lange Funktionen mit mehreren Aufgaben: `handleStaffState` baut drei JSON-Abschnitte, `handleStaffApprove` behandelt Einfahrt und Ausfahrt, `handleCommand` sieben Kommandos in einer Kette, `loop` mischt Takt und Löschlogik. | Aufteilen: `callsJson`, `recordsJson`, `logJson`, `approveEntryCall`, `approveExitCall`, ein Handler je Kommando, `purgeExpiredRecords`. | H | umgesetzt |
| R08 | `schranke/main.cpp:113-129, 290-325, 476-491` | `barrierUpdate` rechnet den Winkelschritt mit einem verschachtelten Ternary direkt neben `servo->write`. `pollCall` hat vier Fälle in einer Funktion. `loop` enthält den Takt für die Platzabfrage. | Schrittberechnung als reine Funktion, `pollCall` je Fall aufteilen, `pollFreeIfDue`. | H | umgesetzt |
| R09 | `schranke/main.cpp:190-251` | `processEntry` und `processExit` beginnen mit demselben Block von rund 15 Zeilen (Kennzeichen normalisieren, leer prüfen, Kasse fragen, Offline behandeln, freie Plätze übernehmen). Nur der Pfad `/api/entry` beziehungsweise `/api/exit` unterscheidet sich. | Gemeinsamen Ablauf in `askKasse` auslagern. Nur die Auswertung der Antwort bleibt getrennt. | H | umgesetzt |
| R10 | `kasse/main.cpp:44-85, 403-416`, `schranke/main.cpp:65-89, 329-332, 410-423` | Doppelter Code in beiden Firmwares: Eingabepuffer samt `readSerial`, Ereignisprotokoll mit Obergrenze, `sendJson`, `quoted`. | Gemeinsame Bausteine: `LineBuffer` und `EventLog` in `lib/ParkSupport`, `sendJson` in `include/webjson.h`, `jsonQuote` in `ParkProtocol`. | H | umgesetzt |
| R11 | `kasse/main.cpp:174, 188, 233, 262` | Ergebnisnamen (`OK`, `FULL`, `OPEN` ...) und Ruftaste-Zustände werden an vier Stellen mit Ketten von `? :` in Text übersetzt. Zwei davon sind dieselbe Zeile. | Je eine Funktion: `entryResultName`, `exitResultName`, `callStateName`. | M | umgesetzt |
| R12 | `kasse/main.cpp:174-177, 188-191`, `schranke/main.cpp:119-120` | Verschachtelte Ternaries mit drei bis vier Ästen sind schwer zu lesen. | Durch die Funktionen aus R08 und R11 ersetzt (`switch` statt Verschachtelung). | M | umgesetzt |
| R13 | `kasse/main.cpp:462`, `schranke/main.cpp:485`, `ParkLogic.h:15-16, 127` | Kommentare wiederholen den Code («Einmal pro Sekunde: Löschfrist prüfen») oder nennen Zahlen, die im Code stehen und veralten («24 h», «15 Minuten»). | Der Funktionsname trägt die Aussage. Kommentare nur dort, wo sie ein Warum erklären. | N | umgesetzt |
| R14 | `ParkLogic.cpp:51`, `ParkLogic.cpp:240` | Toter Code: `isTicketCode` wird nur im Test aufgerufen, nie in der Firmware. `ParkRecord::method` wird geschrieben und nirgends gelesen. Auskommentierten Code gibt es nicht. | `isTicketCode` entfernen, den Test auf das Wesentliche kürzen. `method` bleibt (siehe Reflexion). | N | teilweise umgesetzt |
| R15 | `kasse/main.cpp:30-41, 198-222` | Die Verwaltung der Ruftaste-Anfragen (Nummern, Obergrenze 10, Suche) liegt in `main.cpp` neben `WebServer` und ist ohne Board nicht testbar. | Als Klasse `ServiceCalls` nach `lib/ParkLogic`, mit Unit-Tests. | H | umgesetzt |
| R16 | `ParkLogic.cpp:165-177, 193-203`, `ParkLogic.h:67-98` | Strukturen werden Feld für Feld mit Nullwerten befüllt. | Standardwerte direkt an den Feldern (`uint32_t no = 0;`). | N | umgesetzt |
| R17 | `schranke/main.cpp:59-63` | Fünf lose globale Variablen für die laufende Ruftaste-Anfrage (`callActive`, `callNo`, `callOutbound`, ...). | In einer Struktur bündeln. | N | nicht umgesetzt |
| R18 | `kasse/pages.h`, `schranke/pages.h` | HTML und JavaScript als Raw-String in Headern. Beide Seiten haben eigene Kopien kleiner JS-Helfer. | Eigene Dateien im Dateisystem des Pico oder ein Build-Schritt. | N | nicht umgesetzt |

## Vorgehen beim Refactoring

- Ein Schritt pro Commit. Die Nachrichten der Umbauten nennen die Findings (Nr) und was sich ändert.
- Nach jedem Schritt: `pio test -e native` (Unit-Tests) und `pio run -e kasse -e schranke` (beide Firmwares müssen bauen).
- Neue Bausteine bekommen zuerst Unit-Tests, bevor die Firmware sie benutzt.
- Ausgaben auf Serial, JSON-Felder und Anzeigetexte bleiben Zeichen für Zeichen gleich, weil `tools/hwtest.py` und `tools/testprotokoll.py` darauf prüfen.

## Ergebnis

Die Commits seit `f082a10` (siehe `git log main..refactoring`) haben jeweils grüne Unit-Tests und bauen beide Firmwares. Die Zahlen stammen aus einem Vergleich von `f082a10` mit dem Branch.

| Messwert | vorher | nachher |
|---|---|---|
| Unit-Tests (`pio test -e native`) | 51 | 78 |
| längste Funktion in `src/` | 41 Zeilen (`handleCommand` der Kasse) | 28 Zeilen (`setup` der Kasse, danach `payOutcome` mit 27) |
| Funktionen in `src/` mit 30 Zeilen oder mehr | 6 | 0 |
| Logik, die ohne Board testbar ist | `ParkLogic`, `ParkProtocol` | zusätzlich `ServiceCalls`, `EventLog`, `LineBuffer`, `servoStepToward` |

Die Dateien `main.cpp` selbst sind kaum kürzer (475 auf 457 und 491 auf 490 Zeilen). Der Gewinn liegt nicht in der Länge, sondern darin, dass Logik aus den Hardware-Dateien in getestete Bausteine gewandert ist.

Meldungen im Ereignisprotokoll bleiben wie bisher begrenzt: bei 159 Zeichen in der Kasse und 199 Zeichen in der Schranke, je ohne Zeitstempel (`KASSE_LOG_MESSAGE_MAX`, `SCHRANKE_LOG_MESSAGE_MAX` in `config.h`). Eine unabhängige Prüfung des Diffs hatte zuerst eine gemeinsame Grenze von 160 Zeichen beanstandet, weil eine überlange `id` über `/api/enter` der Schranke dann früher abgeschnitten worden wäre. Das ist behoben.

## Reflexion

### Beispiel 1: verschachtelter Ternary (R11, R12)

Vorher, in `kasse/main.cpp` bei `handleEntry`, ein zweites Mal ähnlich bei `handleExit`:

```cpp
EntryResult r = db.enter(id, simNow());
const char *name = r == ENTRY_OK        ? "OK"
                   : r == ENTRY_FULL    ? "FULL"
                   : r == ENTRY_INVALID ? "INVALID"
                                        : "DUPLICATE";
```

Nachher:

```cpp
const char *name = entryResultName(db.enter(id, simNow()));
```

`entryResultName` ist ein `switch` in `ParkLogic.cpp` mit einem Unit-Test, der alle vier Namen prüft. Bei einem `switch` über ein `enum` kann der Compiler fehlende Fälle melden (`-Wswitch`). Beim Ternary wäre ein neues Ergebnis still im letzten Zweig `DUPLICATE` gelandet.

### Beispiel 2: doppelter Ablauf in der Schranke (R09)

Vorher begannen `processEntry` und `processExit` mit demselben Block von rund 15 Zeilen (Kennzeichen normalisieren, leer prüfen, Kasse fragen, Offline behandeln, freie Plätze übernehmen), nur der Pfad war verschieden. Nachher steht dieser Ablauf einmal in `askKasse`, und `decideEntry` fängt so an:

```cpp
static Outcome decideEntry(const std::string &raw) {
  uint32_t startMs = millis();
  Outcome outcome;
  std::string body;
  if (!askKasse("/api/entry?id=", normalizeId(raw), outcome, body)) {
    return withLatency(outcome, startMs);
  }
  if (outcome.result == "OK") {
    ...
```

Die Gesamtzahl der Zeilen ist ungefähr gleich geblieben. Geändert hat sich, dass eine Anpassung am Ablauf (zum Beispiel ein anderer Timeout-Text) nur noch an einer Stelle nötig ist.

### Umgesetzt und nicht umgesetzt

Umgesetzt sind R01 bis R16, mit einer Einschränkung bei R14. Nicht umgesetzt sind drei Punkte:

- **R14, `ParkRecord::method`:** Das Feld wird geschrieben und nie gelesen. Es bleibt, weil das Zahlungsmittel zum Datensatz einer Zahlung gehört (US5) und ein Entfernen eine inhaltliche Entscheidung ist, kein Aufräumen. `isTicketCode` dagegen war nirgends in der Firmware im Einsatz und ist entfernt.
- **R17, Ruftaste-Zustand der Schranke bündeln:** Fünf globale Variablen zu einer Struktur zusammenzufassen ändert wenig an der Lesbarkeit. Der Code liegt im Ruftaste-Ablauf, den nur ein Hardware-Test belastbar prüft. Das Risiko stand in keinem Verhältnis zum Nutzen.
- **R18, HTML und JavaScript aus den Headern lösen:** Die Seiten lassen sich nur im Browser prüfen, die Unit-Tests erreichen sie nicht. Ein Umbau ohne diese Absicherung hätte gegen die Vorgabe «Verhalten bleibt gleich» verstossen.

### Was das Refactoring erleichtert hat

- Die Gebührenberechnung war von Anfang an ohne Hardware testbar. Die 51 bestehenden Unit-Tests waren das Sicherheitsnetz für alle Änderungen in `ParkLogic`.
- Neue Bausteine (`ServiceCalls`, `EventLog`, `LineBuffer`, `servoStepToward`, `formatV`) haben zuerst einen Test bekommen und wurden erst danach in der Firmware benutzt.
- `pio run -e kasse -e schranke` fängt Tippfehler und falsche Signaturen in den Hardware-Dateien, auch ohne angeschlossenes Board.
- Bei `servoStepToward` liess sich die alte und die neue Formel für alle 32 580 Winkelpaare von 0 bis 180 Grad vergleichen. Es gab keine Abweichung.

### Was das Refactoring erschwert hat

- `main.cpp` bindet `WebServer`, `Servo`, `HTTPClient` und `WiFi` ein. Diese Teile laufen nicht im `native`-Test. Dass `handleStaffState`, `decideEntry` und `pollCall` nach der Umstellung dasselbe tun wie vorher, ist durch Lesen, Vergleich der Texte und erfolgreiches Kompilieren abgesichert, nicht durch einen Testlauf.
- Der Regressionstest mit den Testfällen aus dem Testkonzept (`tools/testprotokoll.py` für TC01 bis TC22, `tools/hwtest.py` für die Schranke) braucht beide Picos mit der neuen Firmware und das WLAN `Parkhaus`. Er wurde bei diesem Refactoring nicht ausgeführt, weil die Hardware nicht zur Verfügung stand. Als Ersatz dienen die 78 Unit-Tests, der Build beider Firmwares und der Vergleich der Texte und Felder mit dem Stand `f082a10`.
- Ausgaben auf Serial und Felder im JSON sind Teil der Schnittstelle zu den Python-Testskripten. Deshalb blieben Schlüssel wie `gate=einfahrt` stehen, auch wo der Code jetzt `barrier` heisst.
- Ein Fehler im eigenen Refactoring fiel erst beim Gegenlesen auf: Die erste Fassung von `formatV` schnitt Protokollzeilen nicht mehr ab. Die Kasse protokolliert aber Kennzeichen und Zahlungsmittel aus Anfragen von aussen (`/api/pay` ist für Gäste offen), ein sehr langer Parameter hätte das Protokoll im RAM aufblähen können. Der alte Puffer hatte das nebenbei verhindert. Seither begrenzt `formatV` die Länge, und ein Test deckt es ab. Solche impliziten Eigenschaften zeigt kein Unit-Test der alten Fassung, nur das Lesen des Codes.

