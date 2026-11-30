#pragma once

#include <Arduino.h>

#include "watch_flash_ring.h"

class WatchFlash;

// One minute of temperature and humidity readings, with what the watch was
// doing, to calibrate the compensation for the sensor's heat sources (the
// wrist, the battery and charging) against a reference thermometer.
struct __attribute__((packed)) ClimateLogRecord {
  static constexpr uint8_t FLAG_ENVIRONMENT_VALID = 1U << 0;
  static constexpr uint8_t FLAG_ACCEL_VALID = 1U << 1;
  static constexpr uint8_t FLAG_USB_POWER = 1U << 2;
  static constexpr uint8_t FLAG_CHARGING = 1U << 3;
  static constexpr uint8_t FLAG_LIGHT_ON = 1U << 4;
  static constexpr uint8_t FLAG_RADIO_ON = 1U << 5;
  static constexpr uint8_t FLAG_CONNECTED = 1U << 6;
  static constexpr uint8_t FLAG_TIME_VALID = 1U << 7;

  uint32_t seq;               // 1, 2, 3... (filled in by the ring)
  uint32_t local_epoch;       // RTC local time, 0 if not set
  uint32_t uptime_s;
  int16_t temperature_cc;     // BME280, 0.01 C
  uint16_t humidity_cp;       // BME280, 0.01 %RH
  uint16_t pressure_2pa;      // BME280, units of 2 Pa
  int8_t accel_x;             // BMA400 at write time, 1/64 g (wrist
  int8_t accel_y;             // movement shows as the orientation changing
  int8_t accel_z;             // from minute to minute)
  int8_t accel_temp_half_c;   // BMA400 die temperature, 0.5 C
  uint16_t steps;             // steps during the minute
  uint16_t battery_mv;
  uint8_t renders;            // display refreshes during the minute
  uint8_t flags;
  uint32_t crc;               // CRC-32 of the 28 bytes above
};
static_assert(sizeof(ClimateLogRecord) == 32,
              "ClimateLogRecord must be 32 bytes");

// A ring of ClimateLogRecords at 0x040000-0x0FFFFF in the external flash:
// 24576 records, about 17 days at one a minute.
class WatchClimateLog {
 public:
  static constexpr uint32_t REGION_START = 0x040000UL;
  static constexpr uint32_t REGION_SIZE = 0x0C0000UL;

  void begin(WatchFlash& flash, Print& out);
  bool available() const { return ring_.available(); }
  bool append(ClimateLogRecord& record);
  // Every record, oldest first, as CSV between "CLIMATELOG BEGIN" and
  // "CLIMATELOG END" lines.
  void dump(Print& out);
  void clear(Print& out);
  void printStatus(Print& out) const;
  // For reading records a few at a time (download over Bluetooth).
  WatchFlashRing& ring() { return ring_; }

 private:
  WatchFlashRing ring_{REGION_START, REGION_SIZE, sizeof(ClimateLogRecord)};
};
