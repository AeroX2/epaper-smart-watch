#pragma once
// Fake RTC on the simulator's virtual clock.
#include <Arduino.h>

class STM32RTC {
 public:
  enum Source_Clock { LSI_CLOCK, LSE_CLOCK, HSE_CLOCK };
  enum Hour_Format { HOUR_12, HOUR_24 };
  static STM32RTC& getInstance() {
    static STM32RTC instance;
    return instance;
  }
  void setClockSource(Source_Clock) {}
  void begin(bool = false, Hour_Format = HOUR_24) {}
  bool isTimeSet() { return sim::rtc_time_set; }
  void setEpoch(time_t seconds, uint32_t subseconds = 0) {
    sim::rtc_offset_us = static_cast<int64_t>(seconds) * 1000000 +
                         static_cast<int64_t>(subseconds) * 1000 -
                         static_cast<int64_t>(sim::now_us);
    sim::rtc_time_set = true;
  }
  time_t getEpoch(uint32_t* subseconds = nullptr) {
    const int64_t now = sim::rtc_offset_us + static_cast<int64_t>(sim::now_us);
    if (subseconds != nullptr) {
      *subseconds = static_cast<uint32_t>((now % 1000000) / 1000);
    }
    return static_cast<time_t>(now / 1000000);
  }
};
