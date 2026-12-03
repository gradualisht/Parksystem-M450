#ifndef PARK_PROTOCOL_H
#define PARK_PROTOCOL_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string>

// Kleine Helfer fuer die HTTP/JSON-Schnittstelle zwischen Schranken-Pico und Kassen-Pico.
// Die Geraete-Antworten sind bewusst flache JSON-Objekte ({"result":"OK","free":4}),
// damit der Schranken-Pico sie ohne JSON-Bibliothek auslesen kann.

// Maskiert ", \ und Steuerzeichen fuer JSON-Strings.
std::string jsonEscape(const std::string &text);

// Baut JSON-Werte: jsonQuote("a") -> "a" mit Anfuehrungszeichen, jsonBool(true) -> true.
std::string jsonQuote(const std::string &text);
const char *jsonBool(bool value);

// 42 -> "42"
std::string toDecimal(uint32_t value);

// Wie vsnprintf, liefert aber einen std::string. Das Ergebnis ist auf maxLength Zeichen begrenzt,
// weil Protokollzeilen auch Eingaben von aussen enthalten (Kennzeichen, Zahlungsmittel).
std::string formatV(const char *fmt, va_list args, size_t maxLength);

// Liest den String-Wert zu "key" aus einem flachen JSON-Objekt; sonst fallback.
std::string jsonGetString(const std::string &body, const std::string &key,
                          const std::string &fallback);

// Liest den Zahlenwert zu "key" aus einem flachen JSON-Objekt; sonst fallback.
long jsonGetInt(const std::string &body, const std::string &key, long fallback);

// Prozent-Kodierung fuer URL-Parameter.
std::string urlEncode(const std::string &text);

// Pseudonym fuer ein Kennzeichen: "#" plus 4 Hex-Stellen (FNV-1a). Gleiches Kennzeichen ergibt
// dasselbe Pseudonym, ein Rueckschluss auf das Kennzeichen ist nicht moeglich (US8).
std::string pseudonymize(const std::string &id);

// Ersetzt in einer Protokollzeile jeden Wert von "id=<wert>" durch sein Pseudonym. Mit onlyId
// wird nur dieses eine Kennzeichen ersetzt (Anonymisierung nach der Loeschfrist).
std::string maskIdInLogLine(const std::string &line, const std::string &onlyId = "");

#endif
