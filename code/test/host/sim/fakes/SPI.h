#pragma once
#include <Arduino.h>

enum { MSBFIRST = 1, SPI_MODE0 = 0 };
struct SPISettings {
  SPISettings() = default;
  SPISettings(uint32_t, int, int) {}
};
class SPIClass {
 public:
  SPIClass() = default;
  SPIClass(uint32_t, uint32_t, uint32_t) {}
  SPIClass(uint32_t, uint32_t, uint32_t, uint32_t) {}
  void begin() {}
  void end() {}
  void setMOSI(uint32_t) {}
  void setMISO(uint32_t) {}
  void setSCLK(uint32_t) {}
};
