// Scenario tests: things that depend on the passing of time and on the
// stored state: the clock face, midnight, daylight saving, status reports.

#include "scenario.h"

namespace {

bool acked(const std::string& reply) { return reply.rfind("ACK|", 0) == 0; }
std::string number(uint32_t value) { return std::to_string(value); }

// Local minute of the hour by the watch's own clock.
uint8_t localMinute(Watch& watch) {
  return static_cast<uint8_t>((watch.app->rtc_.epoch() / 60) % 60);
}

// The clock face follows the minute, asleep or not: within 3 s of every
// minute boundary the panel shows the new minute.
void clockFaceKeepsTime(DeepSleepMode mode) {
  Watch watch(mode);
  watch.run(61000);
  watch.connectPhone();
  for (int minute = 0; minute < 6; ++minute) {
    const uint32_t second = static_cast<uint32_t>(watch.app->rtc_.epoch() % 60);
    watch.run((60 - second) * 1000 + 3000);
    CHECK(watch.app->ui_.screen() == WatchScreen::Clock);
    CHECK(watch.app->model_.minute == localMinute(watch));
    CHECK(watch.app->display_controller_.last_rendered_minute_ ==
          localMinute(watch));
  }
  // One refresh a minute, not more.
  const uint32_t frames = sim::frames_shown;
  watch.run(300000);
  const uint32_t per_five_minutes = sim::frames_shown - frames;
  CHECK(per_five_minutes >= 5 && per_five_minutes <= 12);
}
SCENARIO(clockFaceDefault, "clock-face-keeps-time") {
  clockFaceKeepsTime(DeepSleepMode::RadioOffOnly);
}
SCENARIO(clockFaceDeepSleep, "clock-face-keeps-time-deep-sleep") {
  clockFaceKeepsTime(DeepSleepMode::Always);
}

// Local midnight: the day's steps go into the history, today starts at
// zero, and the history survives a reset.
SCENARIO(midnightRollsSteps, "midnight-rolls-step-history") {
  Watch watch;
  watch.connectPhone();
  sim::steps = 1234;
  // 23:58:00 local on 2026-12-03.
  CHECK(acked(watch.phoneSend("TIME|" + number(Watch::SYNC_UTC + 46680) +
                              "|39600|0|0")));
  CHECK(acked(watch.phoneSend("REQUEST|STATUS")));
  CHECK(watch.app->model_.steps == 1234);
  watch.run(125000);
  CHECK(watch.app->model_.steps == 0);
  sim::steps += 50;
  CHECK(acked(watch.phoneSend("REQUEST|HISTORY")));
  CHECK(watch.runUntil([] { return Watch::phoneGot("HISTORY_END") == 1; },
                       2000));
  CHECK(Watch::phoneGot("HISTORY|20261203|1234") == 1);
  CHECK(Watch::phoneGot("HISTORY|20261204|50") == 1);
  CHECK(Watch::phoneGot("HISTORY|") == 2);

  watch.reboot();
  watch.run(2000);
  sim::radio.notifications.clear();
  CHECK(sim::phoneConnect());
  watch.next_seq = 1;
  CHECK(acked(watch.phoneSend("HELLO|2|1.0")));
  CHECK(acked(watch.phoneSend("REQUEST|HISTORY")));
  CHECK(watch.runUntil([] { return Watch::phoneGot("HISTORY_END") == 1; },
                       2000));
  CHECK(Watch::phoneGot("HISTORY|20261203|1234") == 1);
  CHECK(Watch::phoneGot("HISTORY|20261204|") == 1);
}

// TIME announces a daylight-saving change: the watch applies it by itself
// when the moment passes, keeps UTC continuous, and an alarm set in UTC
// still rings at its time.
SCENARIO(daylightSaving, "daylight-saving-change") {
  Watch watch;
  watch.connectPhone();
  const uint32_t utc = watch.utcNow();
  CHECK(acked(watch.phoneSend("TIME|" + number(utc) + "|39600|" +
                              number(utc + 60) + "|36000")));
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(utc + 150))));
  CHECK(watch.app->rtc_.utcOffset() == 39600);
  watch.run(58000);
  CHECK(watch.app->rtc_.utcOffset() == 39600);
  watch.run(4000);
  CHECK(watch.app->rtc_.utcOffset() == 36000);
  const uint32_t after = watch.utcNow();
  CHECK(after >= utc + 61 && after <= utc + 64);  // no jump in UTC
  // 11:01 became 10:01 on the face.
  CHECK(watch.app->model_.hour == 10);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(watch.runUntil([&] { return watch.app->model_.alarm_ringing; },
                       95000));
  CHECK(watch.utcNow() >= utc + 150 && watch.utcNow() <= utc + 152);
  watch.press(Watch::HOME);
  // The new offset is kept across a reset.
  watch.reboot();
  CHECK(watch.app->rtc_.utcOffset() == 36000);
  CHECK(watch.utcNow() >= utc + 150 && watch.utcNow() <= utc + 160);
}

// STATUS goes out when the battery level changes and every 10 minutes,
// also when the watch is in deep sleep between.
void statusReports(DeepSleepMode mode) {
  Watch watch(mode);
  watch.run(61000);
  watch.connectPhone();
  watch.run(5000);
  const size_t before = Watch::phoneGot("STATUS|");
  watch.run(21 * 60 * 1000);
  CHECK(Watch::phoneGot("STATUS|") >= before + 2);
  CHECK(Watch::phoneGot("STATUS|") <= before + 3);
  sim::battery_percent = 64.0f;
  sim::steps = 321;
  // Battery and steps are read with the clock face, once a minute.
  watch.run(125000);
  CHECK(Watch::phoneGot("STATUS|64|3900|321|0") >= 1);
}
SCENARIO(statusDefault, "status-reports") {
  statusReports(DeepSleepMode::RadioOffOnly);
}
SCENARIO(statusDeepSleep, "status-reports-deep-sleep") {
  statusReports(DeepSleepMode::Always);
}

// USB power appearing is reported as charging, and removal as on battery.
SCENARIO(chargingReported, "charging-reported") {
  Watch watch;
  watch.connectPhone();
  CHECK(Watch::phoneGot("STATUS|80|3900|0|0") >= 1);
  sim::setUsbPower(true);
  watch.run(3000);
  CHECK(watch.app->model_.charging);
  CHECK(Watch::phoneGot("STATUS|80|3900|0|1") >= 1);
  const size_t on_battery = Watch::phoneGot("STATUS|80|3900|0|0");
  sim::setUsbPower(false);
  watch.run(3000);
  CHECK(!watch.app->model_.charging);
  CHECK(Watch::phoneGot("STATUS|80|3900|0|0") == on_battery + 1);
}

// FIND_WATCH alerts for about 10 s or until a button.
SCENARIO(findWatch, "find-watch") {
  Watch watch;
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("FIND_WATCH")));
  CHECK(watch.app->alarm_.find_alert_);
  watch.run(9000);
  CHECK(watch.app->alarm_.find_alert_);
  watch.run(1500);
  CHECK(!watch.app->alarm_.find_alert_);
  CHECK(acked(watch.phoneSend("FIND_WATCH")));
  watch.press(Watch::NEXT);
  CHECK(!watch.app->alarm_.find_alert_);
  // That press only stopped the alert; it did not also navigate.
  CHECK(watch.app->ui_.screen() == WatchScreen::Clock);
}

// A phone that does not wait for ACKs: the watch queues 8 and refuses the
// rest with FULL, losing none silently.
SCENARIO(inboundQueueFull, "inbound-queue-full") {
  Watch watch;
  watch.connectPhone();
  for (int index = 0; index < 12; ++index) {
    sim::phoneWrite(number(100 + index) + "|NOTIFY|" + number(index + 1) +
                    "|App|Title|Text|0");
  }
  watch.run(1000);
  CHECK(Watch::phoneGot("ACK|10") == 8);  // 100..107
  CHECK(Watch::phoneGot("NAK|1") == 4);
  for (int index = 8; index < 12; ++index) {
    CHECK(Watch::phoneGot("NAK|" + number(100 + index) + "|FULL") == 1);
  }
  CHECK(watch.app->model_.notification_count == 5);
  CHECK(watch.app->model_.notifications[0].id == 8);
}

// Bluetooth switched off and on again in Settings while a phone is
// connected: the session ends cleanly and the phone can come back.
SCENARIO(bluetoothToggle, "bluetooth-off-and-on-in-settings") {
  Watch watch;
  watch.connectPhone();
  watch.openApp(WatchScreen::Settings);
  watch.press(Watch::SELECT);  // first row: Bluetooth
  CHECK(!watch.app->ble_.ready());
  CHECK(!sim::radio.begun);
  watch.run(1000);
  CHECK(!watch.app->phone_session_);
  CHECK(!watch.app->model_.bluetooth_connected);
  watch.press(Watch::SELECT);
  CHECK(watch.app->ble_.ready());
  CHECK(sim::radio.advertising);
  watch.connectPhone();
  CHECK(watch.app->phone_session_);
  // Off is remembered across a reset too.
  watch.press(Watch::SELECT);
  CHECK(!watch.app->ble_.ready());
  watch.reboot();
  CHECK(!watch.app->ble_.ready());
}

}  // namespace
