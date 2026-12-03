#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <stddef.h>
#include <string>
#include <vector>

// Ereignisprotokoll mit fester Obergrenze: Ist es voll, faellt die aelteste Zeile weg.
// Kasse und Schranke fuehren je ein Protokoll fuer die Weboberflaeche.
class EventLog {
 public:
  explicit EventLog(size_t maxLines);

  void add(const std::string &line);
  void clear();

  // Ersetzt das Kennzeichen id in allen Zeilen durch sein Pseudonym (US8).
  void anonymize(const std::string &id);

  // Aelteste Zeile zuerst.
  const std::vector<std::string> &lines() const;

 private:
  size_t maxLines_;
  std::vector<std::string> lines_;
};

#endif
