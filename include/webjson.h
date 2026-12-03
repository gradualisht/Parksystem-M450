#ifndef PARK_WEBJSON_H
#define PARK_WEBJSON_H

#include <WebServer.h>
#include <string>

// Antwortet mit JSON. Der Browser soll die Antwort nicht zwischenspeichern, weil sich Zustand
// und Platzanzeige laufend aendern.
static inline void sendJson(WebServer &server, int code, const std::string &body) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", String(body.c_str()));
}

#endif
