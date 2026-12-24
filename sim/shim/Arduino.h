// Gerade genug Arduino, um Adafruit_GFX auf dem PC zu übersetzen
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#define PROGMEM
#define pgm_read_byte(a) (*(const uint8_t*)(a))
#define pgm_read_word(a) (*(const uint16_t*)(a))
#define pgm_read_dword(a) (*(const uint32_t*)(a))
#define F(s) (s)
using boolean = bool;
class __FlashStringHelper;
class String : public std::string {
 public:
  using std::string::string;
};
inline void yield() {}
