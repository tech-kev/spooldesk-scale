#pragma once
#include "Arduino.h"
class Print {
 public:
  virtual ~Print() = default;
  virtual size_t write(uint8_t) = 0;
  void print(const char* s) { while (*s) write(static_cast<uint8_t>(*s++)); }
};
