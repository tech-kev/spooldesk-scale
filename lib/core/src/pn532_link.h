#pragma once
#include <cstddef>
#include <cstdint>

// Umgang mit dem NFC-Leser PN532 am I²C-Bus.
//
// Liegt beim PN532 eine Antwort ungelesen bereit und kommt dann ein neuer Befehl, hält er SCL auf LOW, bis der Strom
// weg ist. Das hängt Display und NFC-Leser auf, auch über jeden Neustart des ESP32 hinweg (auf der Waage nachgemessen,
// sein Reset-Eingang ist dort nicht angeschlossen). Ein neuer Befehl, während er noch arbeitet, bricht dagegen nur
// den alten ab. Deshalb wird jede Antwort ganz gelesen, und vor jedem Befehl wird nachgesehen, ob noch eine bereitliegt.
namespace pn532 {

// Rahmen, wie er über I²C ankommt: RDY, 00 00 FF, LEN, LCS, D5, Befehl+1, Daten, DCS, 00. Liefert die Daten nach dem
// Befehlsbyte. false, wenn der Rahmen unvollständig oder gestört ist oder nicht zur Antwort auf `command` passt.
bool payload(const uint8_t* raw, size_t n, uint8_t command, const uint8_t*& data, size_t& len);

// ACK-Rahmen (RDY, 00 00 FF 00 FF 00): Der Befehl läuft noch, seine Antwort kommt erst
bool isAck(const uint8_t* raw, size_t n);

// UID aus der Antwort auf InListPassiveTarget (ein Tag, ISO14443A). uid muss 10 Bytes fassen.
// false = kein Tag oder Antwort unbrauchbar
bool targetUid(const uint8_t* raw, size_t n, uint8_t* uid, size_t& uidLen);

// Entscheidet vor jedem Befehl, ob er raus darf
class Gate {
 public:
  enum class Action : uint8_t {
    Send,   // nichts kann mehr ungelesen sein
    Drain,  // es liegt etwas bereit: erst abholen
    Wait,   // der letzte Befehl blieb ohne gelesene Antwort und könnte noch eine liefern
  };
  // So lange braucht kein Befehl der Waage (Suche mit 4 Versuchen ohne Tag: 40 ms)
  static constexpr uint32_t kBusyMs = 1000;

  // ready: RDY-Byte des PN532, also ob eine Antwort bereitliegt
  Action next(uint32_t ms, bool ready) const;
  void sent(uint32_t ms);              // Befehl geschrieben, Antwort noch nicht gelesen
  void answered() { open_ = false; }  // Antwort vollständig gelesen
  void drained(bool ack, uint32_t ms);  // bereitliegenden Rahmen abgeholt

 private:
  bool open_ = false;
  uint32_t since_ = 0;
};

}  // namespace pn532
