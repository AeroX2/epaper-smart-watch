#include "watch_power_log.h"

#include "watch_flash.h"

void WatchPowerLog::begin(WatchFlash& flash, Print& out) {
  ring_.begin(flash);
  printStatus(out);
}

bool WatchPowerLog::append(PowerLogRecord& record) {
  return ring_.append(reinterpret_cast<uint8_t*>(&record));
}

void WatchPowerLog::dump(Print& out) {
  out.println(F("POWERLOG BEGIN"));
  out.println(F(
      "seq,local_epoch,uptime_s,interval_s,type,flags,stop_ms,idle_ms,"
      "awake_ms,sleeps,stops,wake_rtc,wake_button,wake_accel,wake_battery,"
      "wake_radio,wake_usb,wake_other,battery_mv,battery_pct,busy_seen,"
      "blocks_seen,renders,display_cs,ble_rx,ble_tx"));
  const uint32_t printed = ring_.forEach(
      [](const uint8_t* record, void* context) {
        PowerLogRecord r{};
        memcpy(&r, record, sizeof(r));
        char line[200];
        snprintf(line, sizeof(line),
                 "%lu,%lu,%lu,%u,%u,%u,%lu,%lu,%lu,%u,%u,%u,%u,%u,%u,%u,%u,%u,"
                 "%u,%u,%u,%u,%u,%u,%u,%u",
                 static_cast<unsigned long>(r.seq),
                 static_cast<unsigned long>(r.local_epoch),
                 static_cast<unsigned long>(r.uptime_s), r.interval_s, r.type,
                 r.flags, static_cast<unsigned long>(r.stop_ms),
                 static_cast<unsigned long>(r.idle_ms),
                 static_cast<unsigned long>(r.awake_ms), r.sleeps, r.stops,
                 r.wake[0], r.wake[1], r.wake[2], r.wake[3], r.wake[4],
                 r.wake[5], r.wake[6], r.battery_mv, r.battery_pct,
                 r.busy_seen, r.blocks_seen, r.renders, r.display_cs, r.ble_rx,
                 r.ble_tx);
        static_cast<Print*>(context)->println(line);
      },
      &out);
  out.print(F("POWERLOG END "));
  out.println(printed);
}

void WatchPowerLog::clear(Print& out) {
  if (!ring_.available()) {
    return;
  }
  const uint32_t erased = ring_.clear();
  if (!ring_.available() || ring_.records() != 0) {
    out.println(F("[WARN] Power log erase incomplete."));
    return;
  }
  out.print(F("Power log cleared ("));
  out.print(erased);
  out.println(F(" sectors)."));
}

void WatchPowerLog::printStatus(Print& out) const {
  out.print(F("Power log: "));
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
