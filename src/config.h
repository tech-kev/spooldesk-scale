#pragma once
#include <cstdint>

// Verdrahtung wie bei FilaMan (ESP32 DevKit), damit die vorhandene Waage ohne Umbau läuft
constexpr int PIN_PN532_IRQ = 32;
constexpr int PIN_PN532_RESET = 33;
constexpr int PIN_HX711_DOUT = 16;
constexpr int PIN_HX711_SCK = 17;
constexpr int PIN_TOUCH = 25;
constexpr int PIN_SDA = 21;
constexpr int PIN_SCL = 22;
constexpr uint8_t OLED_ADDRESS = 0x3C;

constexpr char PORTAL_NAME[] = "SpoolDesk-Waage";

#ifndef FW_VERSION
#define FW_VERSION "0.0.0"
#endif
