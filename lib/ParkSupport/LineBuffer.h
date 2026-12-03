#ifndef LINE_BUFFER_H
#define LINE_BUFFER_H

#include <stddef.h>
#include <string>

// Setzt Zeichen von der seriellen Schnittstelle zu Kommandozeilen zusammen.
// Eine Zeile endet bei \n oder \r, leere Zeilen werden uebersprungen, Zeichen
// ueber maxLength hinaus werden verworfen.
class LineBuffer {
 public:
  explicit LineBuffer(size_t maxLength);

  // Liefert true, sobald mit diesem Zeichen eine Zeile fertig wurde.
  bool push(char c);

  // Die fertige Zeile als veraenderbarer C-String (fuer strtok). Der Zeiger gilt bis zum
  // naechsten take(); danach beginnt eine neue Zeile.
  char *take();

 private:
  size_t maxLength_;
  std::string pending_;
  std::string taken_;
};

#endif
