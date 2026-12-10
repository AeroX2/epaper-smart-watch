// Scenario tests: longer exchanges over the link, and what the watch does
// with its sleep afterwards.

#include "scenario.h"

using scenario::restarted;

namespace {

bool acked(const std::string& reply) { return reply.rfind("ACK|", 0) == 0; }
std::string number(uint32_t value) { return std::to_string(value); }

// A day of wear, then the phone downloads the power log: about 1500
// records in one unbroken stream of notifications, as the app does after
// connecting. This is the transfer that the stall detector cut off before
// 33ef2a8. The link holds, every record arrives, Bluetooth is not restarted.
SCENARIO(logDownload, "power-log-download-after-a-day") {
  Watch watch;
  watch.run(60000);
  watch.connectPhone();
  sim::phoneDisconnect();
  watch.run(25UL * 60UL * 60UL * 1000UL);
  const uint32_t records = watch.app->power_log_.ring().records();
  CHECK(records > 1400);

  sim::radio.subscribe_logs = true;
  watch.connectPhone();
  const uint64_t started_us = sim::now_us;
  CHECK(acked(watch.phoneSend("LOG_BEGIN|POWER|0|180")));
  CHECK(watch.runUntil(
      [] { return Watch::phoneGot("LOG_STATE|END|") == 1; }, 120000));
  const uint64_t took_ms = (sim::now_us - started_us) / 1000;
  std::printf("       (%u records in %u packets, %llu ms)\n",
              static_cast<unsigned>(records),
              static_cast<unsigned>(sim::radio.log_packets),
              static_cast<unsigned long long>(took_ms));
  CHECK(took_ms > 6000);  // longer than the stall detector's 5 s
  CHECK(Watch::phoneGot("LOG_STATE|START|POWER|64|") == 1);
  CHECK(Watch::phoneGot("LOG_STATE|ERROR") == 0);
  // Every byte: records * 64, in packets of 179 payload bytes.
  CHECK(sim::radio.log_packets == (records * 64 + 178) / 179);
  CHECK(Watch::phoneGot("LOG_STATE|END|" + number(records) + "|") == 1);
  CHECK(!restarted());
  CHECK(sim::radio.begins == 1);
  CHECK(watch.app->ble_.connected());
  CHECK(sim::radio.dropped == 0);
}

// The watch ACKs a message while the main loop is busy refreshing the
// panel, and the link drops before the refresh ends. An ACK tells the phone
// the message is "parsed and queued for the application" (PROTOCOL.md), so
// the phone will not send it again: it must still be applied.
KNOWN_FAILURE(ackedThenDropped, "acked-message-survives-link-drop",
              "WatchBle::handleDisconnect() empties the inbound queue: a "
              "message ACKed during a panel refresh is lost if the link "
              "drops before the refresh ends") {
  Watch watch;
  watch.connectPhone();
  int tick = 0;
  sim::on_refresh_tick = [&] {
    ++tick;
    if (tick == 5) {
      sim::phoneWrite("50|NEXT_ALARM|" + number(Watch::SYNC_UTC + 7200));
    } else if (tick == 30) {
      sim::phoneDisconnect();
    }
  };
  watch.press(Watch::SELECT);  // the launcher: one full refresh
  sim::on_refresh_tick = nullptr;
  watch.run(2000);
  CHECK(tick >= 30);
  CHECK(Watch::phoneGot("ACK|50") == 1);  // the phone was told it arrived
  CHECK(!watch.app->ble_.connected());
  CHECK(watch.app->model_.next_alarm_utc == Watch::SYNC_UTC + 7200);
}

// Power: after a burst of everything (notification, alarm, buttons, an app,
// a call, the link dropping and coming back) the watch goes back to Stop 2
// and stays there. Something left "busy" would show here as lost sleep.
SCENARIO(returnsToDeepSleep, "returns-to-deep-sleep-after-activity") {
  Watch watch(DeepSleepMode::Always);
  watch.run(61000);
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("NOTIFY|1|Chat|Ann|Hello|1")));
  watch.run(7000);
  const uint32_t alarm_utc = watch.utcNow() + 10;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  CHECK(watch.runUntil([&] { return watch.app->model_.alarm_ringing; },
                       15000));
  watch.press(Watch::HOME);
  watch.openApp(WatchScreen::Timer);
  watch.press(Watch::HOME);
  watch.press(Watch::HOME);
  CHECK(acked(watch.phoneSend("CALL|RING|Bob")));
  watch.run(3000);
  CHECK(acked(watch.phoneSend("CALL|END|")));
  CHECK(acked(watch.phoneSend("FIND_WATCH")));
  watch.run(12000);
  sim::phoneDisconnect();
  watch.run(3000);
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("REQUEST|HISTORY")));
  // Buttons hold the watch awake for 30 s; give it a minute to settle.
  watch.run(60000);
  CHECK(watch.app->ui_.screen() == WatchScreen::Clock);

  const uint64_t stop_before = sim::stop_us;
  const uint32_t frames_before = sim::frames_shown;
  watch.run(600000);
  const uint64_t stop_ms = (sim::stop_us - stop_before) / 1000;
  std::printf("       (connected: %llu of 600000 ms in Stop 2)\n",
              static_cast<unsigned long long>(stop_ms));
  // All but the once-a-minute clock refresh (about 0.7 s each).
  CHECK(stop_ms > 585000);
  CHECK(sim::frames_shown - frames_before <= 22);

  // Phone out of range: advertising, and still asleep.
  sim::phoneDisconnect();
  watch.run(60000);
  const uint64_t away_before = sim::stop_us;
  watch.run(600000);
  const uint64_t away_ms = (sim::stop_us - away_before) / 1000;
  std::printf("       (phone away: %llu of 600000 ms in Stop 2)\n",
              static_cast<unsigned long long>(away_ms));
  CHECK(away_ms > 585000);
}

}  // namespace
