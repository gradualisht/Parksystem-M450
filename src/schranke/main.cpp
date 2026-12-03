#include <Arduino.h>
#include <HTTPClient.h>
#include <Servo.h>
#include <WebServer.h>
#include <WiFi.h>
#include <stdarg.h>
#include <string>
#include <vector>
#include "EventLog.h"
#include "LineBuffer.h"
#include "ParkLogic.h"
#include "ParkProtocol.h"
#include "ServoMotion.h"
#include "config.h"
#include "webjson.h"
#include "pages.h"

// Schranken-Pico (Pico 2): steuert die Einfahrts- und die Ausfahrtsschranke (zwei SG90),
// simuliert die Kennzeichenerkennung und fragt die Kasse per HTTP ab.
//   Einfahrt (US1): Kennzeichen -> Kasse registriert -> Schranke oeffnet innerhalb von 3 s
//   Anzeige  (US2): freie Plaetze, "Besetzt" bei Vollbelegung (Schranke bleibt zu)
//   Ausfahrt (US6): Kasse prueft Zahlstatus -> Schranke oeffnet nur bei gueltiger Zahlung
//   Ruftaste (US7): kein Kennzeichen erkannt -> Anfrage an die Kasse, Personal gibt frei
// Bedienung: Weboberflaeche http://192.168.4.100/ oder serielle Kommandos (USB, 115200):
//   enter <id> | exit <id> | call in|out | servo in|out open|close | status

static WebServer server(HTTP_PORT);
static Servo entryServo;
static Servo exitServo;

struct Barrier {
  const char *name;
  Servo *servo;
  uint8_t pin;
  bool isOpen;           // Sollzustand (Oeffnen angeordnet, noch nicht wieder geschlossen)
  uint32_t closeAtMs;
  std::string text;      // Anzeigetext am Tor
  int angle;             // aktuell angefahrener Winkel
  int target;            // Zielwinkel
  uint32_t lastStepMs;
};

static Barrier entryBarrier = {"einfahrt", &entryServo, PIN_SERVO_ENTRY, false, 0, "Bereit.",
                            SERVO_ANGLE_CLOSED, SERVO_ANGLE_CLOSED, 0};
static Barrier exitBarrier = {"ausfahrt", &exitServo, PIN_SERVO_EXIT, false, 0, "Bereit.",
                           SERVO_ANGLE_CLOSED, SERVO_ANGLE_CLOSED, 0};

struct Outcome {
  std::string result;   // z. B. OK, FULL, UNPAID, NOT_RECOGNIZED, KASSE_OFFLINE
  std::string message;  // Anzeigetext fuer den Gast
  bool opened;
  uint32_t latencyMs;   // Zeit von der Erkennung bis zum Servo-Befehl (NFR1)
};

static int lastFree = -1;
static int lastCapacity = 0;
static bool kasseOnline = false;
static int32_t lastLatencyMs = -1;
static uint32_t lastFreePollMs = 0;
static uint32_t lastWifiTryMs = 0;
static bool wifiWasUp = false;

static bool callActive = false;
static uint32_t callNo = 0;
static bool callOutbound = false;
static uint32_t callStartMs = 0;
static uint32_t lastCallPollMs = 0;

static EventLog eventLog(SCHRANKE_LOG_LINES);
static LineBuffer serialLine(SERIAL_LINE_MAX);

static void logEvent(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  std::string message = formatV(fmt, args);
  va_end(args);
  std::string line = "t=" + toDecimal(millis() / MILLIS_PER_SECOND) + "s " + message;
  Serial.println(line.c_str());
  eventLog.add(line);
}

// ---- Schranken (US1, US6) ---------------------------------------------------

// Startet die Bewegung zum Zielwinkel. Der erste Schritt erfolgt sofort (NFR1),
// die weiteren Schritte fahren in barrierUpdate().
static void barrierMoveTo(Barrier &barrier, int target) {
  barrier.target = target;
  barrier.lastStepMs = millis() - SERVO_STEP_MS;
}

static void barrierOpen(Barrier &barrier) {
  barrierMoveTo(barrier, SERVO_ANGLE_OPEN);
  barrier.isOpen = true;
  barrier.closeAtMs = millis() + BARRIER_OPEN_MS;
}

static void barrierClose(Barrier &barrier) {
  barrierMoveTo(barrier, SERVO_ANGLE_CLOSED);
  barrier.isOpen = false;
}

// Faehrt die Bewegung schrittweise und schliesst die Schranke nach BARRIER_OPEN_MS.
// Alle Zeitvergleiche sind bei einem millis()-Ueberlauf korrekt.
static void barrierUpdate(Barrier &barrier) {
  uint32_t now = millis();
  if (barrier.angle != barrier.target) {
    if (now - barrier.lastStepMs >= SERVO_STEP_MS) {
      barrier.lastStepMs = now;
      barrier.angle = servoStepToward(barrier.angle, barrier.target, SERVO_STEP_DEG);
      barrier.servo->write(barrier.angle);
    }
  }
  if (barrier.isOpen && (int32_t)(now - barrier.closeAtMs) >= 0) {
    barrierClose(barrier);
    logEvent("BARRIER gate=%s state=closed", barrier.name);
  }
}

// Fahrt in die Grundstellung beim Start, die Servos nacheinander (geringerer Anlaufstrom).
// Die Servos bleiben danach angehaengt: Servo::detach() des Cores wartet unbegrenzt auf den
// PIO-Zustand "halt" und kann die Hauptschleife blockieren.
static void barrierInit(Barrier &barrier) {
  barrier.servo->attach(barrier.pin, SERVO_PULSE_MIN_US, SERVO_PULSE_MAX_US);
  barrier.servo->write(SERVO_ANGLE_CLOSED);
  delay(SERVO_INIT_MS);
}

// ---- Kasse abfragen --------------------------------------------------------

// Liefert den HTTP-Code, bei einem Verbindungsfehler einen Wert <= 0.
static int kasseRequest(bool post, const std::string &path, std::string &out) {
  HTTPClient http;
  rp2040.wdt_reset();  // Verbindungsaufbau (bis 5 s) und Antwort (2 s) bleiben unter dem Watchdog
  http.setReuse(false);
  http.setTimeout(KASSE_REQUEST_TIMEOUT_MS);
  std::string url = std::string(KASSE_BASE_URL) + path + (path.find('?') == std::string::npos ? "?" : "&") +
                    "token=" + DEVICE_TOKEN;
  if (!http.begin(String(url.c_str()))) {
    kasseOnline = false;
    return -1;
  }
  int code = post ? http.POST("") : http.GET();
  if (code > 0) {
    out = http.getString().c_str();
  }
  http.end();
  kasseOnline = code > 0;
  return code;
}

static void updateFree(const std::string &body) {
  long freeSpots = jsonGetInt(body, "free", -1);
  if (freeSpots >= 0) {
    lastFree = (int)freeSpots;
    lastCapacity = (int)jsonGetInt(body, "capacity", lastCapacity);
  }
}

static void pollFree() {
  std::string body;
  if (kasseRequest(false, "/api/free", body) == 200) {
    updateFree(body);
  } else {
    lastFree = -1;
  }
}

// ---- Vorgaenge (US1, US6, US7) ---------------------------------------------

static const char MSG_NOT_RECOGNIZED[] = "Kennzeichen nicht erkannt. Bitte die Ruftaste drücken.";
static const char MSG_KASSE_OFFLINE[] = "Kasse nicht erreichbar. Schranke bleibt geschlossen.";

static Outcome withLatency(Outcome o, uint32_t startMs) {
  o.latencyMs = millis() - startMs;
  return o;
}

static Outcome decideEntry(const std::string &raw) {
  uint32_t t0 = millis();
  Outcome o = {"", "", false, 0};
  std::string id = normalizeId(raw);
  if (id.empty()) {
    o.result = "NOT_RECOGNIZED";
    o.message = MSG_NOT_RECOGNIZED;
    return withLatency(o, t0);
  }
  std::string body;
  if (kasseRequest(true, "/api/entry?id=" + urlEncode(id), body) != 200) {
    o.result = "KASSE_OFFLINE";
    o.message = MSG_KASSE_OFFLINE;
    return withLatency(o, t0);
  }
  updateFree(body);
  o.result = jsonGetString(body, "result", "ERROR");
  if (o.result == "OK") {
    barrierOpen(entryBarrier);  // sofort oeffnen, danach erst die Zeit stoppen (NFR1)
    o.opened = true;
    o.message = "Willkommen, die Schranke öffnet. Freie Plätze: " + toDecimal((uint32_t)lastFree) + ".";
  } else if (o.result == "FULL") {
    o.message = "Besetzt. Die Einfahrt ist gesperrt.";
  } else if (o.result == "DUPLICATE") {
    o.message = "Dieses Fahrzeug ist bereits im Parkhaus.";
  } else {
    o.message = MSG_NOT_RECOGNIZED;  // ungueltiges Kennzeichen: wie nicht erkannt behandeln
  }
  return withLatency(o, t0);
}

static Outcome decideExit(const std::string &raw) {
  uint32_t t0 = millis();
  Outcome o = {"", "", false, 0};
  std::string id = normalizeId(raw);
  if (id.empty()) {
    o.result = "NOT_RECOGNIZED";
    o.message = MSG_NOT_RECOGNIZED;
    return withLatency(o, t0);
  }
  std::string body;
  if (kasseRequest(true, "/api/exit?id=" + urlEncode(id), body) != 200) {
    o.result = "KASSE_OFFLINE";
    o.message = MSG_KASSE_OFFLINE;
    return withLatency(o, t0);
  }
  updateFree(body);
  o.result = jsonGetString(body, "result", "ERROR");
  std::string due = jsonGetString(body, "due", "0.00");
  if (o.result == "OPEN") {
    barrierOpen(exitBarrier);
    o.opened = true;
    o.message = "Gute Fahrt, die Schranke öffnet.";
  } else if (o.result == "UNPAID") {
    o.message = "Bitte zuerst an der Kasse bezahlen. Offener Betrag: CHF " + due + ".";
  } else if (o.result == "EXPIRED") {
    o.message = "Die Zahlung ist älter als " + toDecimal(PAID_VALID_SECONDS / SECONDS_PER_MINUTE) +
                  " Minuten. Bitte an der Kasse bezahlen. Offener Betrag: CHF " + due + ".";
  } else {
    o.message = "Fahrzeug nicht registriert. Bitte die Ruftaste drücken.";
  }
  return withLatency(o, t0);
}

// Zeigt das Ergebnis am Tor an und protokolliert es (Latenz fuer NFR1).
static void showOutcome(Barrier &barrier, const std::string &id, const Outcome &o) {
  barrier.text = o.message;
  if (o.opened) {
    lastLatencyMs = (int32_t)o.latencyMs;
  }
  logEvent("RESULT gate=%s id=%s result=%s opened=%d latency_ms=%u free=%d%s", barrier.name, id.c_str(),
           o.result.c_str(), o.opened ? 1 : 0, (unsigned)o.latencyMs, lastFree,
           o.opened && o.latencyMs > MAX_REACTION_MS ? " SLOW" : "");
}

static void performEntry(const std::string &raw) { showOutcome(entryBarrier, normalizeId(raw), decideEntry(raw)); }

static void performExit(const std::string &raw) { showOutcome(exitBarrier, normalizeId(raw), decideExit(raw)); }

static void performCall(bool outbound) {
  Barrier &barrier = outbound ? exitBarrier : entryBarrier;
  if (callActive) {
    barrier.text = "Es läuft bereits eine Anfrage an die Servicezentrale. Bitte warten.";
    return;
  }
  std::string body;
  if (kasseRequest(true, std::string("/api/call?dir=") + (outbound ? "out" : "in"), body) != 200) {
    barrier.text = MSG_KASSE_OFFLINE;
    logEvent("CALL gate=%s result=KASSE_OFFLINE", barrier.name);
    return;
  }
  callNo = (uint32_t)jsonGetInt(body, "call", 0);
  callOutbound = outbound;
  callActive = true;
  callStartMs = millis();
  lastCallPollMs = callStartMs;
  barrier.text = "Die Servicezentrale wurde gerufen. Bitte warten.";
  logEvent("CALL gate=%s no=%u state=PENDING", barrier.name, (unsigned)callNo);
}

// Fragt bei offener Ruftaste-Anfrage den Stand ab (US7).
static void pollCall() {
  if (!callActive || millis() - lastCallPollMs < CALL_POLL_MS) {
    return;
  }
  lastCallPollMs = millis();
  Barrier &barrier = callOutbound ? exitBarrier : entryBarrier;
  std::string body;
  int code = kasseRequest(false, "/api/callstatus?call=" + toDecimal(callNo), body);
  if (code == 404) {
    // Kasse kennt die Anfrage nicht mehr (z. B. nach einem Neustart): nicht ewig warten.
    callActive = false;
    barrier.text = "Die Anfrage ist der Kasse nicht mehr bekannt. Bitte die Ruftaste erneut drücken.";
    logEvent("CALL gate=%s no=%u state=UNKNOWN", barrier.name, (unsigned)callNo);
    return;
  }
  if (code != 200) {
    return;
  }
  std::string state = jsonGetString(body, "state", "pending");
  uint32_t waitedMs = millis() - callStartMs;
  if (state == "approved") {
    callActive = false;
    barrierOpen(barrier);
    std::string ticket = jsonGetString(body, "ticket", "");
    barrier.text = callOutbound ? "Freigabe durch die Servicezentrale, die Schranke öffnet."
                             : "Ticket " + ticket + " ausgegeben, die Schranke öffnet.";
    logEvent("CALL gate=%s no=%u state=APPROVED ticket=%s waited_ms=%u", barrier.name, (unsigned)callNo,
             ticket.c_str(), (unsigned)waitedMs);
  } else if (state == "rejected") {
    callActive = false;
    barrier.text = "Die Servicezentrale hat die Anfrage abgelehnt.";
    logEvent("CALL gate=%s no=%u state=REJECTED waited_ms=%u", barrier.name, (unsigned)callNo, (unsigned)waitedMs);
  } else if (waitedMs > SERVICE_CALL_TARGET_MS) {
    barrier.text = "Die Servicezentrale antwortet noch nicht. Bitte weiter warten.";
  }
}

// ---- Weboberflaeche --------------------------------------------------------

static std::string barrierJson(const Barrier &barrier) {
  return std::string("{\"open\":") + jsonBool(barrier.isOpen) + ",\"text\":" + jsonQuote(barrier.text) + "}";
}

static void handleHttpStatus() {
  std::string json = std::string("{\"online\":") + jsonBool(kasseOnline) + ",\"free\":" +
                     std::to_string(lastFree) + ",\"capacity\":" + std::to_string(lastCapacity) +
                     ",\"entry\":" + barrierJson(entryBarrier) + ",\"exit\":" + barrierJson(exitBarrier) +
                     ",\"latencyMs\":" + std::to_string(lastLatencyMs) + ",\"log\":[";
  const std::vector<std::string> &logLines = eventLog.lines();
  for (size_t i = 0; i < logLines.size(); i++) {
    // Oeffentlich einsehbar: Kennzeichen nur als Pseudonym ausgeben (US8 / AC2, Befund F1)
    json += std::string(i ? "," : "") + jsonQuote(maskIdInLogLine(logLines[logLines.size() - 1 - i]));
  }
  json += "]}";
  sendJson(server, 200, json);
}

static void handleHttpEnter() {
  performEntry(server.arg("id").c_str());
  sendJson(server, 200, "{\"result\":\"DONE\"}");
}

static void handleHttpExit() {
  performExit(server.arg("id").c_str());
  sendJson(server, 200, "{\"result\":\"DONE\"}");
}

static void handleHttpCall() {
  performCall(server.arg("dir") == "out");
  sendJson(server, 200, "{\"result\":\"DONE\"}");
}

// ---- Serielle Kommandos ----------------------------------------------------

static void printStatus() {
  Serial.printf("STATUS wifi=%d kasse=%d free=%d capacity=%d entry=%s exit=%s call=%d ip=%s up=%u\n",
                WiFi.status() == WL_CONNECTED ? 1 : 0, kasseOnline ? 1 : 0, lastFree, lastCapacity,
                entryBarrier.isOpen ? "open" : "closed", exitBarrier.isOpen ? "open" : "closed", callActive ? 1 : 0,
                WiFi.localIP().toString().c_str(), (unsigned)(millis() / MILLIS_PER_SECOND));
}

static void handleCommand(char *line) {
  char *space = strchr(line, ' ');
  std::string arg;
  if (space != NULL) {
    *space = '\0';
    arg = space + 1;
  }
  const char *cmd = line;
  if (strcmp(cmd, "status") == 0) {
    printStatus();
  } else if (strcmp(cmd, "log") == 0) {
    for (size_t i = 0; i < eventLog.lines().size(); i++) {
      Serial.println(eventLog.lines()[i].c_str());
    }
    Serial.println("LOG_END");
  } else if (strcmp(cmd, "enter") == 0) {
    performEntry(arg);
  } else if (strcmp(cmd, "exit") == 0) {
    performExit(arg);
  } else if (strcmp(cmd, "call") == 0) {
    performCall(arg == "out");
  } else if (strcmp(cmd, "servo") == 0) {
    // Verdrahtungstest: servo in|out open|close
    Barrier &barrier = arg.compare(0, 3, "out") == 0 ? exitBarrier : entryBarrier;
    if (arg.find("open") != std::string::npos) {
      barrierOpen(barrier);
    } else {
      barrierClose(barrier);
    }
    Serial.printf("SERVO gate=%s pin=%u state=%s\n", barrier.name, (unsigned)barrier.pin, barrier.isOpen ? "open" : "closed");
  } else {
    Serial.println("UNKNOWN_COMMAND (enter <id> | exit <id> | call in|out | servo in|out open|close | status)");
  }
}

static void readSerial() {
  while (Serial.available() > 0) {
    if (serialLine.push((char)Serial.read())) {
      handleCommand(serialLine.take());
    }
  }
}

// ---- WLAN, Start und Hauptschleife -------------------------------------------

static void startWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.config(IPAddress(SCHRANKE_IP_OCTETS), IPAddress(KASSE_IP_OCTETS), IPAddress(KASSE_IP_OCTETS),
              IPAddress(NETMASK_OCTETS));
  WiFi.noLowPowerMode();  // niedrige Antwortzeit wichtiger als Stromsparen (NFR1)
  WiFi.beginNoBlock(WIFI_SSID, WIFI_PASSWORD);
  lastWifiTryMs = millis();
}

// Verbindet bei Verbindungsverlust neu, ohne die Schrankensteuerung zu blockieren.
static void keepWifi() {
  bool up = WiFi.status() == WL_CONNECTED;
  if (up && !wifiWasUp) {
    logEvent("WIFI connected ssid=%s ip=%s", WIFI_SSID, WiFi.localIP().toString().c_str());
  } else if (!up && wifiWasUp) {
    logEvent("WIFI lost");
    kasseOnline = false;
  }
  wifiWasUp = up;
  if (!up && millis() - lastWifiTryMs >= WIFI_RETRY_MS) {
    lastWifiTryMs = millis();
    WiFi.disconnect();
    WiFi.beginNoBlock(WIFI_SSID, WIFI_PASSWORD);
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  barrierInit(entryBarrier);
  barrierInit(exitBarrier);

  startWifi();

  server.on("/", HTTP_GET, []() { server.send(200, "text/html; charset=utf-8", String(SCHRANKE_HTML)); });
  server.on("/style.css", HTTP_GET, []() { server.send(200, "text/css; charset=utf-8", String(STYLE_CSS)); });
  server.on("/api/status", HTTP_GET, handleHttpStatus);
  server.on("/api/enter", HTTP_POST, handleHttpEnter);
  server.on("/api/exit", HTTP_POST, handleHttpExit);
  server.on("/api/call", HTTP_POST, handleHttpCall);
  server.begin();

  rp2040.wdt_begin(WATCHDOG_MS);  // haengt die Hauptschleife, startet die Schranke selbst neu

  Serial.printf("READY schranke einfahrt=GP%u ausfahrt=GP%u\n", (unsigned)PIN_SERVO_ENTRY, (unsigned)PIN_SERVO_EXIT);
}

void loop() {
  rp2040.wdt_reset();
  keepWifi();
  server.handleClient();
  readSerial();
  barrierUpdate(entryBarrier);
  barrierUpdate(exitBarrier);
  pollCall();

  // Anzeige der freien Plaetze regelmaessig aktualisieren (US2: spaetestens nach 5 s).
  if (WiFi.status() == WL_CONNECTED && millis() - lastFreePollMs >= FREE_POLL_MS) {
    lastFreePollMs = millis();
    pollFree();
  }
  digitalWrite(LED_BUILTIN, kasseOnline ? HIGH : LOW);
}
