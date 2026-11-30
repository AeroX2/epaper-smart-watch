#include "watch_climate_log.h"

#include "watch_flash.h"

void WatchClimateLog::begin(WatchFlash& flash, Print& out) {
  ring_.begin(flash);
  printStatus(out);
}

bool WatchClimateLog::append(ClimateLogRecord& record) {
  return ring_.append(reinterpret_cast<uint8_t*>(&record));
}

void WatchClimateLog::dump(Print& out) {
  out.println(F("CLIMATELOG BEGIN"));
  out.println(F(
      "seq,local_epoch,uptime_s,temperature_c,humidity_pct,pressure_pa,"
      "accel_x_g,accel_y_g,accel_z_g,accel_temp_c,steps,battery_mv,renders,"
      "flags"));
  const uint32_t printed = ring_.forEach(
      [](const uint8_t* record, void* context) {
        ClimateLogRecord r{};
        memcpy(&r, record, sizeof(r));
        // Fixed point printed as integers: printf has no float support here.
        auto fixed = [](char* text, size_t size, int32_t value, int32_t scale,
                        uint8_t places) {
          const char* sign = value < 0 ? "-" : "";
          const int32_t magnitude = value < 0 ? -value : value;
          snprintf(text, size, "%s%ld.%0*ld", sign,
                   static_cast<long>(magnitude / scale), places,
                   static_cast<long>(magnitude % scale));
        };
        char temperature[12], humidity[12], ax[12], ay[12], az[12], die[12];
        fixed(temperature, sizeof(temperature), r.temperature_cc, 100, 2);
        fixed(humidity, sizeof(humidity), r.humidity_cp, 100, 2);
        // 1/64 g and 0.5 C, both exact in decimals.
        fixed(ax, sizeof(ax), r.accel_x * 15625L, 1000000, 6);
        fixed(ay, sizeof(ay), r.accel_y * 15625L, 1000000, 6);
        fixed(az, sizeof(az), r.accel_z * 15625L, 1000000, 6);
        fixed(die, sizeof(die), r.accel_temp_half_c * 5L, 10, 1);
        char line[160];
        snprintf(line, sizeof(line),
                 "%lu,%lu,%lu,%s,%s,%lu,%s,%s,%s,%s,%u,%u,%u,%u",
                 static_cast<unsigned long>(r.seq),
                 static_cast<unsigned long>(r.local_epoch),
                 static_cast<unsigned long>(r.uptime_s), temperature, humidity,
                 static_cast<unsigned long>(r.pressure_2pa) * 2UL, ax, ay, az,
                 die, r.steps, r.battery_mv, r.renders, r.flags);
        static_cast<Print*>(context)->println(line);
      },
      &out);
  out.print(F("CLIMATELOG END "));
  out.println(printed);
}

void WatchClimateLog::clear(Print& out) {
  if (!ring_.available()) {
    return;
  }
  const uint32_t erased = ring_.clear();
  if (!ring_.available() || ring_.records() != 0) {
    out.println(F("[WARN] Climate log erase incomplete."));
    return;
  }
  out.print(F("Climate log cleared ("));
  out.print(erased);
  out.println(F(" sectors)."));
}

void WatchClimateLog::printStatus(Print& out) const {
  out.print(F("Climate log: "));
  if (!ring_.available()) {
    out.println(F("off (no external flash)"));
    return;
  }
  out.print(ring_.records());
  out.print(F(" records of "));
  out.print(ring_.slots());
  out.print(F(", next #"));
  out.print(ring_.nextSeq());
  if (ring_.writeFailures() != 0) {
    out.print(F(", write failures "));
    out.print(ring_.writeFailures());
  }
  out.println();
}
