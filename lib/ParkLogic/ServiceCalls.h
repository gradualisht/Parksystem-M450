#ifndef SERVICE_CALLS_H
#define SERVICE_CALLS_H

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

// Ruftaste-Anfragen der Schranke an das Personal (US7). Keine Arduino-Abhaengigkeit.

enum CallState { CALL_PENDING, CALL_APPROVED, CALL_REJECTED };

// "pending", "approved" oder "rejected" (Name in der JSON-Schnittstelle).
const char *callStateName(CallState state);

struct ServiceCall {
  uint32_t no = 0;
  bool outbound = false;  // true: Ausfahrt, false: Einfahrt
  CallState state = CALL_PENDING;
  std::string ticket;     // Ticketcode, nur bei freigegebener Einfahrt
  uint32_t createdMs = 0;
};

// Merkt sich die letzten maxEntries Anfragen. Ist die Liste voll, faellt die aelteste weg.
class ServiceCalls {
 public:
  explicit ServiceCalls(size_t maxEntries);

  // Legt eine neue Anfrage mit der naechsten laufenden Nummer an und liefert eine Kopie davon.
  ServiceCall create(bool outbound, uint32_t nowMs);

  // Liefert NULL, wenn es die Nummer nicht (mehr) gibt.
  ServiceCall *find(uint32_t no);

  const std::vector<ServiceCall> &all() const;

  // Leert die Liste und beginnt wieder bei Nummer 1.
  void clear();

 private:
  size_t maxEntries_;
  uint32_t nextNo_;
  std::vector<ServiceCall> calls_;
};

#endif
