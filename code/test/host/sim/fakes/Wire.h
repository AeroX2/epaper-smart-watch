#pragma once
#include <Arduino.h>

class TwoWire {
 public:
  TwoWire() = default;
  TwoWire(uint32_t, uint32_t) {}
  void begin() {}
  void end() {}
  void setClock(uint32_t) {}
  void setSDA(uint32_t) {}
  void setSCL(uint32_t) {}
};
