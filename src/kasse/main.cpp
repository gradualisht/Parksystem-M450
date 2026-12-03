#include <Arduino.h>
#include <WebServer.h>
#include <WiFi.h>
#include <stdarg.h>
#include <string>
#include <vector>
#include "EventLog.h"
#include "LineBuffer.h"
#include "ParkLogic.h"
#include "ParkProtocol.h"
#include "ServiceCalls.h"
#include "config.h"
#include "webjson.h"
#include "pages.h"

// Kassen-Pico (Pico 1): WLAN-Zugangspunkt, Weboberflaeche fuer Gebuehr und Bezahlung (US4, US5),
// zentrale Datenhaltung (US3) und Schnittstelle fuer den Schranken-Pico.
//
// Geraete-Schnittstelle (vom Schranken-Pico genutzt, Antworten sind flaches JSON):
//   GET  /api/free                    freie Plaetze (US2)
//   POST /api/entry?id=ZH123456       Einfahrt registrieren (US1, US3)
//   POST /api/exit?id=ZH123456        Ausfahrt pruefen und vollziehen (US6)
//   POST /api/call?dir=in|out         Ruftaste (US7)
//   GET  /api/callstatus?call=N       Stand der Ruftaste-Anfrage (US7)
// Weboberflaeche: GET /, GET /api/state, GET /api/quote?id=..., POST /api/pay
// Personal (HTTP Basic, US8): GET /staff, GET /api/staff/state, POST /api/staff/approve|reject|scale
//
// Serielle Kommandos (USB, 115200): status | list | quote <id> | pay <id> <karte|twint> | scale <n> | reset

static WebServer server(HTTP_PORT);
static ParkingDb db(PARK_CAPACITY);
static SimClock simClock(SIM_START_SECONDS, DEFAULT_TIME_SCALE);

static ServiceCalls serviceCalls(SERVICE_CALL_HISTORY);
static EventLog eventLog(KASSE_LOG_LINES);
static LineBuffer serialLine(SERIAL_LINE_MAX);
static uint32_t lastPurgeMs = 0;

static uint32_t simNow() { return simClock.nowSeconds(); }

// Ereignis auf Serial ausgeben und fuer die Personal-Seite merken.
static void logEvent(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  std::string message = formatV(fmt, args, KASSE_LOG_MESSAGE_MAX);
  va_end(args);
  std::string line = formatSimTime(simNow()) + " " + message;
  Serial.println(line.c_str());
  eventLog.add(line);
}

static std::string freeJson() {
  return "\"free\":" + toDecimal(db.freeSpots()) + ",\"capacity\":" + toDecimal(db.capacity()) +
         ",\"occupied\":" + toDecimal(db.parkedCount());
}

// ---- Gast-Seiten ----------------------------------------------------------

static void handleIndex() { server.send(200, "text/html; charset=utf-8", String(INDEX_HTML)); }

static void handleStyle() { server.send(200, "text/css; charset=utf-8", String(STYLE_CSS)); }

static void handleState() {
  sendJson(server, 200, "{" + freeJson() + ",\"simTime\":" + jsonQuote(formatSimTime(simNow())) +
                    ",\"scale\":" + toDecimal(simClock.scale()) + ",\"tariff\":" + jsonQuote(tariffText()) +
                    ",\"validMinutes\":" + toDecimal(PAID_VALID_SECONDS / SECONDS_PER_MINUTE) + "}");
}

static std::string quoteJson(const std::string &id) {
  Quote quote = db.quote(id, simNow());
  if (!quote.found) {
    return "{\"found\":false}";
  }
  return "{\"found\":true,\"id\":" + jsonQuote(id) + ",\"entry\":" + jsonQuote(formatSimTime(quote.entrySec)) +
         ",\"duration\":" + jsonQuote(formatDuration(quote.durationSec)) + ",\"tariff\":" + jsonQuote(tariffText()) +
         ",\"fee\":" + jsonQuote(formatChf(quote.feeRappen)) + ",\"paid\":" + jsonQuote(formatChf(quote.paidRappen)) +
         ",\"due\":" + jsonQuote(formatChf(quote.dueRappen)) + ",\"payValid\":" + jsonBool(quote.payValid) +
         ",\"validLeftMin\":" + toDecimal(minutesRoundedUp(quote.validLeftSec)) + "}";
}

static void handleQuote() { sendJson(server, 200, quoteJson(normalizeId(server.arg("id").c_str()))); }

static std::string payOutcome(const std::string &id, const std::string &method, bool decline,
                              std::string &message) {
  uint32_t paidNow = 0;
  PayResult payResult = db.pay(id, method, decline, simNow(), paidNow);
  switch (payResult) {
    case PAY_OK:
      message = "Zahlung von CHF " + formatChf(paidNow) + " erfolgreich. Die Ausfahrt ist " +
                toDecimal(PAID_VALID_SECONDS / SECONDS_PER_MINUTE) + " Minuten gültig.";
      logEvent("PAY id=%s method=%s amount=%s result=OK", id.c_str(), method.c_str(),
               formatChf(paidNow).c_str());
      return "OK";
    case PAY_DECLINED:
      message = method == "twint"
                    ? "Zahlung fehlgeschlagen: Twint hat die Zahlung abgelehnt (simuliert). Der Betrag bleibt offen."
                    : "Zahlung fehlgeschlagen: Die Karte wurde abgelehnt (simuliert). Der Betrag bleibt offen.";
      logEvent("PAY id=%s method=%s result=DECLINED", id.c_str(), method.c_str());
      return "DECLINED";
    case PAY_BAD_METHOD:
      message = "Zahlungsmittel nicht unterstützt. Bitte Karte oder Twint wählen.";
      logEvent("PAY id=%s method=%s result=BAD_METHOD", id.c_str(), method.c_str());
      return "BAD_METHOD";
    default:
      message = "Kein Fahrzeug mit diesem Kennzeichen im Parkhaus gefunden.";
      logEvent("PAY id=%s result=UNKNOWN", id.c_str());
      return "UNKNOWN";
  }
}

static void handlePay() {
  std::string id = normalizeId(server.arg("id").c_str());
  std::string method = server.arg("method").c_str();
  std::string message;
  std::string result = payOutcome(id, method, server.arg("decline") == "1", message);
  sendJson(server, 200, "{\"result\":" + jsonQuote(result) + ",\"message\":" + jsonQuote(message) + "}");
}

// ---- Geraete-Schnittstelle fuer den Schranken-Pico -------------------------

// Nur der Schranken-Pico darf Ein- und Ausfahrten sowie Ruftasten melden (Befund F3).
static bool deviceAuthorized() {
  if (server.arg("token") == DEVICE_TOKEN) {
    return true;
  }
  logEvent("DEVICE_AUTH denied uri=%s", server.uri().c_str());
  sendJson(server, 401, "{\"result\":\"UNAUTHORIZED\"}");
  return false;
}

static void handleFree() { sendJson(server, 200, "{" + freeJson() + "}"); }

static void handleEntry() {
  if (!deviceAuthorized()) {
    return;
  }
  std::string id = normalizeId(server.arg("id").c_str());
  const char *name = entryResultName(db.enter(id, simNow()));
  logEvent("ENTRY id=%s result=%s free=%u", id.c_str(), name, (unsigned)db.freeSpots());
  sendJson(server, 200, "{\"result\":\"" + std::string(name) + "\",\"id\":" + jsonQuote(id) + "," + freeJson() + "}");
}

static void handleExit() {
  if (!deviceAuthorized()) {
    return;
  }
  std::string id = normalizeId(server.arg("id").c_str());
  ExitDecision decision = db.tryExit(id, simNow());
  const char *name = exitResultName(decision.result);
  logEvent("EXIT id=%s result=%s due=%s free=%u", id.c_str(), name, formatChf(decision.dueRappen).c_str(),
           (unsigned)db.freeSpots());
  sendJson(server, 200, "{\"result\":\"" + std::string(name) + "\",\"id\":" + jsonQuote(id) + ",\"due\":" +
                    jsonQuote(formatChf(decision.dueRappen)) + "," + freeJson() + "}");
}

static void handleCall() {
  if (!deviceAuthorized()) {
    return;
  }
  ServiceCall call = serviceCalls.create(server.arg("dir") == "out", millis());
  logEvent("CALL no=%u dir=%s state=PENDING", (unsigned)call.no, call.outbound ? "out" : "in");
  sendJson(server, 200, "{\"result\":\"PENDING\",\"call\":" + toDecimal(call.no) + "}");
}

static void handleCallStatus() {
  if (!deviceAuthorized()) {
    return;
  }
  ServiceCall *call = serviceCalls.find((uint32_t)server.arg("call").toInt());
  if (call == NULL) {
    sendJson(server, 404, "{\"state\":\"unknown\"}");
    return;
  }
  sendJson(server, 200, "{\"state\":\"" + std::string(callStateName(call->state)) + "\",\"ticket\":" + jsonQuote(call->ticket) + "}");
}

// ---- Personal (US7, US8) ---------------------------------------------------

static bool requireStaff() {
  if (!server.authenticate(STAFF_USER, STAFF_PASSWORD)) {
    server.requestAuthentication(BASIC_AUTH, "Parkhaus Personal");
    return false;
  }
  return true;
}

static void handleStaffPage() {
  if (requireStaff()) {
    server.send(200, "text/html; charset=utf-8", String(STAFF_HTML));
  }
}

static std::string callsJson() {
  std::string json = "[";
  const std::vector<ServiceCall> &calls = serviceCalls.all();
  for (size_t i = 0; i < calls.size(); i++) {
    const ServiceCall &call = calls[i];
    json += std::string(i ? "," : "") + "{\"no\":" + toDecimal(call.no) + ",\"outbound\":" + jsonBool(call.outbound) +
            ",\"state\":\"" + callStateName(call.state) + "\",\"waitSec\":" +
            toDecimal((millis() - call.createdMs) / MILLIS_PER_SECOND) + "}";
  }
  return json + "]";
}

static std::string recordsJson() {
  std::string json = "[";
  const std::vector<ParkRecord> &records = db.records();
  for (size_t i = 0; i < records.size(); i++) {
    const ParkRecord &record = records[i];
    json += std::string(i ? "," : "") + "{\"no\":" + toDecimal(record.no) + ",\"id\":" + jsonQuote(record.id) +
            ",\"ticket\":" + jsonBool(record.isTicket) + ",\"entry\":" + jsonQuote(formatSimTime(record.entrySec)) +
            ",\"exited\":" + jsonBool(record.exited) +
            ",\"exit\":" + jsonQuote(record.exited ? formatSimTime(record.exitSec) : "") +
            ",\"paid\":" + jsonQuote(record.hasPaid ? formatChf(record.paidRappen) : "") + "}";
  }
  return json + "]";
}

// Neueste Zeile zuerst.
static std::string logJson() {
  std::string json = "[";
  const std::vector<std::string> &lines = eventLog.lines();
  for (size_t i = 0; i < lines.size(); i++) {
    json += std::string(i ? "," : "") + jsonQuote(lines[lines.size() - 1 - i]);
  }
  return json + "]";
}

static void handleStaffState() {
  if (!requireStaff()) {
    return;
  }
  sendJson(server, 200, "{\"simTime\":" + jsonQuote(formatSimTime(simNow())) + ",\"scale\":" +
                            toDecimal(simClock.scale()) + "," + freeJson() + ",\"calls\":" + callsJson() +
                            ",\"records\":" + recordsJson() + ",\"log\":" + logJson() + "}");
}

static void sendStaffResult(bool ok, const std::string &message) {
  sendJson(server, 200, std::string("{\"result\":\"") + (ok ? "OK" : "ERROR") + "\",\"message\":" + jsonQuote(message) + "}");
}

// Einfahrt ohne erkanntes Kennzeichen: manuelles Ticket mit Einfahrtszeit (US7).
static void approveEntryCall(ServiceCall &call) {
  std::string ticketCode;
  if (db.issueTicket(simNow(), ticketCode) == ENTRY_FULL) {
    sendStaffResult(false, "Parkhaus besetzt, kein Ticket möglich.");
    return;
  }
  call.state = CALL_APPROVED;
  call.ticket = ticketCode;
  logEvent("CALL no=%u dir=in state=APPROVED ticket=%s", (unsigned)call.no, ticketCode.c_str());
  sendStaffResult(true, "Ticket " + ticketCode + " ausgegeben, Schranke öffnet.");
}

// Ausfahrt ohne erkanntes Kennzeichen: Freigabe nur mit gueltiger Zahlung (US6).
static void approveExitCall(ServiceCall &call) {
  std::string id = normalizeId(server.arg("id").c_str());
  ExitDecision decision = db.tryExit(id, simNow());
  if (decision.result == EXIT_UNKNOWN) {
    sendStaffResult(false, "Fahrzeug nicht registriert.");
    return;
  }
  if (decision.result != EXIT_OPEN) {
    sendStaffResult(false, "Nicht freigegeben: Gebühr offen (CHF " + formatChf(decision.dueRappen) + ").");
    return;
  }
  call.state = CALL_APPROVED;
  logEvent("CALL no=%u dir=out state=APPROVED id=%s", (unsigned)call.no, id.c_str());
  sendStaffResult(true, "Ausfahrt freigegeben, Schranke öffnet.");
}

static void handleStaffApprove() {
  if (!requireStaff()) {
    return;
  }
  ServiceCall *call = serviceCalls.find((uint32_t)server.arg("call").toInt());
  if (call == NULL || call->state != CALL_PENDING) {
    sendStaffResult(false, "Anfrage nicht gefunden oder bereits bearbeitet.");
  } else if (call->outbound) {
    approveExitCall(*call);
  } else {
    approveEntryCall(*call);
  }
}

static void handleStaffReject() {
  if (!requireStaff()) {
    return;
  }
  ServiceCall *call = serviceCalls.find((uint32_t)server.arg("call").toInt());
  if (call != NULL && call->state == CALL_PENDING) {
    call->state = CALL_REJECTED;
    logEvent("CALL no=%u state=REJECTED", (unsigned)call->no);
  }
  sendJson(server, 200, "{\"result\":\"OK\"}");
}

static void handleStaffScale() {
  if (!requireStaff()) {
    return;
  }
  simClock.update(millis());
  uint32_t value = (uint32_t)server.arg("value").toInt();
  bool ok = simClock.setScale(value);
  if (ok) {
    logEvent("SCALE value=%u", (unsigned)value);
  }
  sendJson(server, 200, std::string("{\"result\":\"") + (ok ? "OK" : "ERROR") + "\",\"scale\":" + toDecimal(simClock.scale()) + "}");
}

// ---- Serielle Kommandos ----------------------------------------------------

static void printStatus() {
  Serial.print("STATUS time=");
  Serial.print(formatSimTime(simNow()).c_str());
  Serial.print(" scale=");
  Serial.print(simClock.scale());
  Serial.print(" free=");
  Serial.print(db.freeSpots());
  Serial.print(" capacity=");
  Serial.print(db.capacity());
  Serial.print(" records=");
  Serial.print((unsigned)db.records().size());
  Serial.print(" clients=");
  Serial.println(WiFi.softAPgetStationNum());
}

static void printRecordList() {
  const std::vector<ParkRecord> &records = db.records();
  for (size_t i = 0; i < records.size(); i++) {
    const ParkRecord &record = records[i];
    Serial.printf("RECORD no=%u id=%s entry=%s exited=%d paid=%s\n", (unsigned)record.no, record.id.c_str(),
                  formatSimTime(record.entrySec).c_str(), record.exited ? 1 : 0, formatChf(record.paidRappen).c_str());
  }
  Serial.println("LIST_END");
}

static void printQuote(const char *plate) {
  Serial.print("QUOTE ");
  Serial.println(quoteJson(normalizeId(plate)).c_str());
}

static void payFromConsole(const char *plate, const char *method) {
  std::string message;
  std::string result = payOutcome(normalizeId(plate), method, false, message);
  Serial.print("PAY_RESULT ");
  Serial.print(result.c_str());
  Serial.print(" ");
  Serial.println(message.c_str());
}

static void resetAll() {
  db.clear();
  eventLog.clear();  // die Datensaetze sind geloescht, also auch die Kennzeichen im Protokoll
  serviceCalls.clear();
  logEvent("RESET records cleared");
}

static void setScaleFromConsole(const char *value) {
  simClock.update(millis());
  bool ok = simClock.setScale((uint32_t)atoi(value));
  Serial.printf("SCALE %s value=%u\n", ok ? "OK" : "REJECTED", (unsigned)simClock.scale());
}

static void handleCommand(char *line) {
  char *cmd = strtok(line, " ");
  char *arg1 = strtok(NULL, " ");
  char *arg2 = strtok(NULL, " ");
  if (cmd == NULL) {
    return;
  }
  if (strcmp(cmd, "status") == 0) {
    printStatus();
  } else if (strcmp(cmd, "list") == 0) {
    printRecordList();
  } else if (strcmp(cmd, "quote") == 0 && arg1 != NULL) {
    printQuote(arg1);
  } else if (strcmp(cmd, "pay") == 0 && arg1 != NULL) {
    payFromConsole(arg1, arg2 != NULL ? arg2 : "karte");
  } else if (strcmp(cmd, "reset") == 0) {
    resetAll();
  } else if (strcmp(cmd, "scale") == 0 && arg1 != NULL) {
    setScaleFromConsole(arg1);
  } else {
    Serial.println("UNKNOWN_COMMAND (status | list | quote <id> | pay <id> <karte|twint> | scale <n> | reset)");
  }
}

static void readSerial() {
  while (Serial.available() > 0) {
    if (serialLine.push((char)Serial.read())) {
      handleCommand(serialLine.take());
    }
  }
}

// ---- Start und Hauptschleife -----------------------------------------------

static void startAccessPoint() {
  IPAddress ip(KASSE_IP_OCTETS);
  IPAddress mask(NETMASK_OCTETS);
  WiFi.softAPConfig(ip, ip, mask);
  bool ok = WiFi.softAP(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("AP %s ssid=%s ip=%s\n", ok ? "UP" : "FAILED", WIFI_SSID, WiFi.softAPIP().toString().c_str());
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  startAccessPoint();

  server.on("/", HTTP_GET, handleIndex);
  server.on("/style.css", HTTP_GET, handleStyle);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/quote", HTTP_GET, handleQuote);
  server.on("/api/pay", HTTP_POST, handlePay);
  server.on("/api/free", HTTP_GET, handleFree);
  server.on("/api/entry", HTTP_POST, handleEntry);
  server.on("/api/exit", HTTP_POST, handleExit);
  server.on("/api/call", HTTP_POST, handleCall);
  server.on("/api/callstatus", HTTP_GET, handleCallStatus);
  server.on("/staff", HTTP_GET, handleStaffPage);
  server.on("/api/staff/state", HTTP_GET, handleStaffState);
  server.on("/api/staff/approve", HTTP_POST, handleStaffApprove);
  server.on("/api/staff/reject", HTTP_POST, handleStaffReject);
  server.on("/api/staff/scale", HTTP_POST, handleStaffScale);
  server.begin();

  simClock.update(millis());
  digitalWrite(LED_BUILTIN, HIGH);
  Serial.printf("READY kasse capacity=%u scale=%u\n", (unsigned)PARK_CAPACITY, (unsigned)simClock.scale());
}

static void purgeExpiredRecordsIfDue() {
  uint32_t nowMs = millis();
  if (nowMs - lastPurgeMs < PURGE_CHECK_MS) {
    return;
  }
  lastPurgeMs = nowMs;
  std::vector<std::string> removedIds;
  uint32_t removed = db.purge(simNow(), &removedIds);
  for (size_t i = 0; i < removedIds.size(); i++) {
    eventLog.anonymize(removedIds[i]);  // Kennzeichen auch aus dem Ereignisprotokoll entfernen (Befund F2)
  }
  if (removed > 0) {
    logEvent("PURGE removed=%u retention=%uh", (unsigned)removed, (unsigned)(RETENTION_SECONDS / SECONDS_PER_HOUR));
  }
}

void loop() {
  simClock.update(millis());
  server.handleClient();
  readSerial();
  purgeExpiredRecordsIfDue();
}
