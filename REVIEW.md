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

## Findings

Priorität: **H** hoch (Fehlerrisiko oder starke Duplizierung), **M** mittel, **N** niedrig. Status: umgesetzt oder nicht umgesetzt, Begründung im Abschnitt «Reflexion».

| Nr | Datei, Zeile | Problem | Vorschlag | Prio | Status |
|---|---|---|---|---|---|
| R01 | `kasse/main.cpp:52`, `schranke/main.cpp:69` | Die Funktion `num` sagt nicht, was sie tut. | Umbenennen in `toDecimal`. | M | umgesetzt |
| R02 | `schranke/main.cpp:185, 254, 264, 351, 356` | `finish`, `report`, `doEntry` sind unklar. `handleEnter` und `handleExitRequest` heissen anders als `handleExit` auf der Kasse, obwohl sie dasselbe Muster haben. | Namen nach Aufgabe wählen: `withLatency`, `showOutcome`, `performEntry`. | M | umgesetzt |
| R03 | `config.h:37`, `schranke/main.cpp:27-129` | Deutsche und englische Bezeichner gemischt (`PIN_SERVO_EINFAHRT` neben `SERVO_ANGLE_CLOSED`, `Barrier` neben `gate`). Einbuchstabige Namen (`b`, `o`, `q`, `d`, `r`). | Bezeichner englisch, Anzeigetexte deutsch. Sprechende Namen statt Buchstaben. | M | umgesetzt |
| R04 | `ParkLogic.cpp:27, 113, 186` | Magic Numbers: Kennzeichenlänge 3 bis 8, Zeitraffer 1 bis 3600, Ticketzähler 9999. | Benannte Konstanten in `ParkLogic.h`. | M | umgesetzt |
| R05 | `kasse/main.cpp:48, 472`, `schranke/main.cpp:246` | Tarif, Löschfrist und Zahlungsfrist stehen als Text ein zweites Mal im Code («CHF 2.00 pro angefangene 30 Minuten», `retention=24h`, «älter als 15 Minuten»). Wer den Tarif ändert, muss drei Stellen finden. | Texte aus `BLOCK_RAPPEN`, `BLOCK_SECONDS`, `RETENTION_SECONDS` und `PAID_VALID_SECONDS` erzeugen. | H | umgesetzt |
| R06 | `kasse/main.cpp:44, 61, 70, 217, 464`, `schranke/main.cpp:66, 77, 86, 135, 145, 147, 291, 446` | Magic Numbers in der Firmware: Puffergrössen, Protokollgrössen, Intervalle, Timeouts, Servo-Pulsbreiten, Baudrate. | Benannte Konstanten in `config.h`. | H | umgesetzt |
| R07 | `kasse/main.cpp:253-281, 283-317, 361-401, 457-475` | Lange Funktionen mit mehreren Aufgaben: `handleStaffState` baut drei JSON-Abschnitte, `handleStaffApprove` behandelt Einfahrt und Ausfahrt, `handleCommand` sieben Kommandos in einer Kette, `loop` mischt Takt und Löschlogik. | Aufteilen: `callsJson`, `recordsJson`, `logJson`, `approveEntryCall`, `approveExitCall`, ein Handler je Kommando, `purgeExpiredRecords`. | H | umgesetzt |
| R08 | `schranke/main.cpp:113-129, 290-325, 476-491` | `barrierUpdate` rechnet den Winkelschritt mit einem verschachtelten Ternary direkt neben `servo->write`. `pollCall` hat vier Fälle in einer Funktion. `loop` enthält den Takt für die Platzabfrage. | Schrittberechnung als reine Funktion, `pollCall` je Fall aufteilen, `pollFreeIfDue`. | H | umgesetzt |
| R09 | `schranke/main.cpp:190-251` | `processEntry` und `processExit` sind zu rund zwei Dritteln identisch (Kennzeichen normalisieren, leer prüfen, Kasse fragen, Offline behandeln, Latenz messen). | Gemeinsamen Ablauf in `askKasse` auslagern. Nur die Auswertung der Antwort bleibt getrennt. | H | umgesetzt |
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

- Ein Schritt pro Commit, jede Nachricht nennt die Findings (Nr) und was sich ändert.
- Nach jedem Schritt: `pio test -e native` (Unit-Tests) und `pio run -e kasse -e schranke` (beide Firmwares müssen bauen).
- Neue Bausteine bekommen zuerst Unit-Tests, bevor die Firmware sie benutzt.
- Ausgaben auf Serial, JSON-Felder und Anzeigetexte bleiben Zeichen für Zeichen gleich, weil `tools/hwtest.py` und `tools/testprotokoll.py` darauf prüfen.
