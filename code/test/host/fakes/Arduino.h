#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ctime>

class __FlashStringHelper {};
#define F(message) reinterpret_cast<const __FlashStringHelper*>(message)

struct Print {
  void println() {}
  template <typename T> void print(T) {}
  template <typename T> void println(T) {}
};

extern uint32_t ticks;
inline uint32_t millis() { return ticks; }
enum { LOW, OUTPUT };
inline void digitalWrite(int, int) {}
inline void pinMode(int, int) {}
inline void tone(int, int, int) {}
inline void noTone(int) {}
inline void analogWrite(int, int) {}
