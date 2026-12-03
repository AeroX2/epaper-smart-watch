#pragma once
// Host stand-in for the Arduino core, enough for the watch firmware.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

#include "sim.h"

class __FlashStringHelper;
#define F(message) (reinterpret_cast<const __FlashStringHelper*>(message))
#define PROGMEM
#define pgm_read_byte(address) (*reinterpret_cast<const uint8_t*>(address))

enum { DEC = 10, HEX = 16, BIN = 2 };
enum { LOW = 0, HIGH = 1 };
enum {
  INPUT = 0,
  OUTPUT,
  INPUT_PULLUP,
  INPUT_PULLDOWN,
  INPUT_ANALOG,
};
enum { RISING = 1, FALLING, CHANGE };

// Pin names: port * 16 + number.
#define SIM_PORT(letter, base)                                            \
  enum : uint32_t {                                                       \
    P##letter##0 = base, P##letter##1, P##letter##2, P##letter##3,       \
    P##letter##4, P##letter##5, P##letter##6, P##letter##7,              \
    P##letter##8, P##letter##9, P##letter##10, P##letter##11,            \
    P##letter##12, P##letter##13, P##letter##14, P##letter##15           \
  };
SIM_PORT(A, 0)
SIM_PORT(B, 16)
SIM_PORT(C, 32)
SIM_PORT(D, 48)
SIM_PORT(E, 64)
#undef SIM_PORT

class Print {
 public:
  virtual ~Print() = default;
  virtual size_t write(uint8_t value) = 0;
  size_t write(const uint8_t* data, size_t length) {
    for (size_t index = 0; index < length; ++index) write(data[index]);
    return length;
  }
  size_t write(const char* text) {
    return write(reinterpret_cast<const uint8_t*>(text), strlen(text));
  }

  size_t print(const __FlashStringHelper* text) {
    return write(reinterpret_cast<const char*>(text));
  }
  size_t print(const char* text) { return write(text == nullptr ? "" : text); }
  size_t print(char value) { return write(static_cast<uint8_t>(value)); }
  size_t print(unsigned char value, int base = DEC) {
    return printUnsigned(value, base);
  }
  size_t print(int value, int base = DEC) { return printSigned(value, base); }
  size_t print(unsigned int value, int base = DEC) {
    return printUnsigned(value, base);
  }
  size_t print(long value, int base = DEC) { return printSigned(value, base); }
  size_t print(unsigned long value, int base = DEC) {
    return printUnsigned(value, base);
  }
  size_t print(long long value, int base = DEC) {
    return printSigned(value, base);
  }
  size_t print(unsigned long long value, int base = DEC) {
    return printUnsigned(value, base);
  }
  size_t print(double value, int digits = 2) {
    char text[48];
    snprintf(text, sizeof(text), "%.*f", digits, value);
    return write(text);
  }
  size_t print(bool value) { return write(value ? "1" : "0"); }

  size_t println() { return write("\r\n"); }
  template <typename T>
  size_t println(T value) {
    return print(value) + println();
  }
  template <typename T>
  size_t println(T value, int format) {
    return print(value, format) + println();
  }

 private:
  size_t printUnsigned(unsigned long long value, int base) {
    char text[72];
    size_t at = sizeof(text);
    text[--at] = '\0';
    if (base < 2) base = 10;
    do {
      const unsigned digit = static_cast<unsigned>(value % base);
      text[--at] = static_cast<char>(digit < 10 ? '0' + digit
                                                : 'A' + digit - 10);
      value /= base;
    } while (value != 0);
    return write(text + at);
  }
  size_t printSigned(long long value, int base) {
    if (base == 10 && value < 0) {
      return write("-") +
             printUnsigned(0ULL - static_cast<unsigned long long>(value), 10);
    }
    return printUnsigned(static_cast<unsigned long long>(value), base);
  }
};

class Stream : public Print {};

// The USB CDC console: output is captured, input comes from the test.
class SimSerial : public Stream {
 public:
  using Print::write;
  size_t write(uint8_t value) override {
    sim::console.push_back(static_cast<char>(value));
    return 1;
  }
  void begin(unsigned long = 0) {}
  void end() {}
  void flush() {}
  int available() { return static_cast<int>(sim::console_in.size()); }
  int read() {
    if (sim::console_in.empty()) return -1;
    const uint8_t value = sim::console_in.front();
    sim::console_in.pop_front();
    return value;
  }
  int peek() { return sim::console_in.empty() ? -1 : sim::console_in.front(); }
  int availableForWrite() { return 64; }
  explicit operator bool() const { return true; }
};
extern SimSerial Serial;

inline uint32_t millis() {
  return static_cast<uint32_t>((sim::now_us - sim::millis_lost_us) / 1000);
}
inline uint32_t micros() { return static_cast<uint32_t>(sim::now_us); }
inline void delay(uint32_t ms) { sim::advanceMs(ms); }
inline void delayMicroseconds(uint32_t us) { sim::advanceUs(us); }

inline void pinMode(uint32_t, int) {}
inline void digitalWrite(uint32_t pin, int level) {
  if (pin < sim::PIN_COUNT) sim::pin_level[pin] = level;
}
inline int digitalRead(uint32_t pin) {
  return pin < sim::PIN_COUNT ? sim::pin_level[pin] : LOW;
}
inline void analogWrite(uint32_t, int) {}
inline int analogRead(uint32_t) { return 0; }
inline void tone(uint32_t, unsigned, unsigned long = 0) {}
inline void noTone(uint32_t) {}
inline void attachInterrupt(uint32_t, void (*)(), int) {}
inline void detachInterrupt(uint32_t) {}
inline uint32_t digitalPinToInterrupt(uint32_t pin) { return pin; }
inline void yield() {}
inline void interrupts() {}
inline void noInterrupts() {}
inline void __disable_irq() {}
inline void __enable_irq() {}

template <typename T, typename L, typename H>
auto constrain(T value, L low, H high) -> T {
  return value < low ? static_cast<T>(low)
                     : value > high ? static_cast<T>(high) : value;
}
using std::max;
using std::min;
