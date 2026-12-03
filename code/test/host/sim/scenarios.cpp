// Scenario tests: the Bluetooth link, sleep and screen timeouts.

#include "scenario.h"

using scenario::restarted;

namespace {

// The firmware boots to the clock face with Bluetooth advertising, and the
// phone gets its HELLO answered.
void bootAndConnect() {
  Watch watch;
  CHECK(watch.app->display_controller_.active());
  CHECK(watch.app->ui_.screen() == WatchScreen::Clock);
  CHECK(sim::radio.advertising);
  watch.connectPhone();
  CHECK(watch.app->ble_.connected());
  CHECK(watch.app->phone_session_);
  bool hello = false;
  for (const std::string& message : sim::phoneMessages()) {
    hello = hello || message.rfind("HELLO|2|", 0) == 0;
  }
  CHECK(hello);
  CHECK(watch.app->model_.time_valid);
}

// Regression, 2026-12-03 (fixed in 33ef2a8): during a long burst of sends a
// packet is in flight on every loop pass, though the radio core takes each
// one at once. The stall detector took that for a stall and restarted
// Bluetooth 5 s into the burst, dropping a healthy link.
// fast_link: a 7.5 ms connection interval, where the controller never runs
// out of buffers and a packet is waiting for the radio core on nearly every
// pass of the main loop. That is what the detector used to mistake for a
// stall. On the default (slow) link the watch mostly waits for a buffer.
void sendBurstKeepsTheLink(bool fast_link) {
  Watch watch;
  if (fast_link) {
    sim::radio.connection_interval_us = 7500;
    sim::radio.packets_per_event = 6;
  }
  watch.connectPhone();
  const size_t received_before = sim::phoneMessages().size();
  // Keep the outbound queue full, as a log or history sync does.
  uint32_t last_sent = sim::radio.acl_sent;
  uint64_t last_sent_us = sim::now_us;
  uint64_t longest_gap_us = 0;
  const auto top_up = [&] {
    while (watch.app->ble_.outboundFree() > 0 &&
           watch.app->ble_.send(
               "HISTORY|20261203|12345|a long message, sent in fragments")) {
    }
  };
  watch.each_pass = [&] {
    if (sim::radio.acl_sent != last_sent) {
      last_sent = sim::radio.acl_sent;
      last_sent_us = sim::now_us;
    }
    longest_gap_us = std::max(longest_gap_us, sim::now_us - last_sent_us);
    top_up();
  };
  top_up();
  watch.run(12000);
  watch.each_pass = nullptr;
  CHECK(!restarted());
  CHECK(sim::radio.begins == 1);
  // It was one unbroken burst, far longer than the detector's 5 s.
  CHECK(longest_gap_us < (fast_link ? 50000u : 100000u));
  const std::vector<std::string> received = sim::phoneMessages();
  CHECK(received.size() - received_before > (fast_link ? 500u : 150u));
  // Every one arrived whole and in one piece (each is sent in fragments).
  size_t intact = 0;
  for (size_t index = received_before; index < received.size(); ++index) {
    if (received[index] ==
        "HISTORY|20261203|12345|a long message, sent in fragments") {
      ++intact;
    }
  }
  CHECK(intact + 5 >= received.size() - received_before);
  CHECK(sim::radio.connected);
  CHECK(watch.app->ble_.connected());
  CHECK(sim::radio.dropped == 0);
}

// The stall the detector is for: the radio core stops taking packets. After
// 5 s without an acknowledgement Bluetooth is restarted, and not before.
void radioStallRestartsBluetooth() {
  Watch watch;
  watch.connectPhone();
  sim::radio.cpu2_stalled = true;
  CHECK(watch.app->ble_.send("STATUS|stuck"));
  watch.run(4500);
  CHECK(watch.app->ble_.transportBusy());
  CHECK(!restarted());
  // The loop is asleep up to a second at a time by now, so allow for that.
  watch.run(1600);
  CHECK(restarted());
  CHECK(sim::radio.begins == 2);
  // Once the radio core answers again the phone can come back.
  sim::radio.cpu2_stalled = false;
  watch.run(500);
  watch.connectPhone();
  CHECK(watch.app->ble_.connected());
  CHECK(watch.app->phone_session_);
}

// A notification pops up over the clock for 5 s, then the clock is back.
// Run in each deep sleep setting: with setting 2 the watch is in Stop 2
// between loop passes while connected.
void notificationPeek(DeepSleepMode mode) {
  Watch watch(mode);
  watch.run(61000);  // past the boot grace, so deep sleep is allowed
  watch.connectPhone();
  watch.run(2000);
  CHECK(watch.app->ui_.screen() == WatchScreen::Clock);
  CHECK(!watch.app->model_.notification_peek);
  const uint64_t stop_before = sim::stop_us;

  watch.phoneSend("NOTIFY|7|Messages|Alice|Are you coming tonight?|1");
  CHECK(watch.runUntil([&] { return watch.app->model_.notification_peek; },
                       2000));
  CHECK(watch.app->model_.notification_count == 1);
  const uint32_t shown_ms = watch.app->peek_since_ms_;
  // Still up just before the 5 s are over ...
  watch.run(shown_ms + 4900 - millis());
  CHECK(watch.app->model_.notification_peek);
  // ... and gone just after, with the clock drawn again.
  watch.run(1100);
  CHECK(!watch.app->model_.notification_peek);
  CHECK(watch.app->ui_.screen() == WatchScreen::Clock);
  CHECK(watch.app->model_.notification_count == 1);  // kept in the list
  if (mode == DeepSleepMode::Always) {
    // The watch did sleep deeply while the pop-up was up.
    CHECK(sim::stop_us - stop_before > 3000000);
  }
}
void notificationPeekDefaultSleep() {
  notificationPeek(DeepSleepMode::RadioOffOnly);
}
void notificationPeekDeepSleep() { notificationPeek(DeepSleepMode::Always); }

// An app left open goes back to the clock 10 s after the last button press.
void screenTimeout() {
  Watch watch;
  watch.run(1000);
  watch.press(1);  // next
  CHECK(watch.app->ui_.screen() != WatchScreen::Clock);
  const uint32_t pressed_ms = watch.app->last_input_ms_;
  watch.run(pressed_ms + 9800 - millis());
  CHECK(watch.app->ui_.screen() != WatchScreen::Clock);
  watch.run(1500);
  CHECK(watch.app->ui_.screen() == WatchScreen::Clock);
}

// The phone goes out of range in the middle of a burst: nothing is left
// stuck, Bluetooth is not restarted, and the phone can connect again.
void disconnectMidBurst() {
  Watch watch;
  watch.connectPhone();
  while (watch.app->ble_.outboundFree() > 0) {
    watch.app->ble_.send("HISTORY|20261203|12345|a long message in fragments");
  }
  watch.run(30);
  sim::phoneDisconnect();
  watch.run(10000);
  CHECK(!watch.app->ble_.connected());
  CHECK(!watch.app->phone_session_);
  CHECK(watch.app->ble_.outboundIdle());
  CHECK(!watch.app->ble_.transportBusy());
  CHECK(!restarted());
  CHECK(sim::radio.advertising);
  sim::radio.notifications.clear();
  watch.connectPhone();
  CHECK(watch.app->phone_session_);
  bool hello = false;
  for (const std::string& message : sim::phoneMessages()) {
    hello = hello || message.rfind("HELLO|2|", 0) == 0;
  }
  CHECK(hello);
}

// Power: an idle watch spends nearly all its time asleep, and in Stop 2
// whenever the deep sleep setting allows it.
void idleWatchSleeps() {
  {
    Watch watch(DeepSleepMode::Always);
    watch.run(61000);
    watch.connectPhone();
    watch.run(5000);
    const uint64_t stop_before = sim::stop_us;
    watch.run(600000);  // ten minutes, connected, nothing happening
    CHECK(sim::stop_us - stop_before > 590000000ULL);
    CHECK(watch.app->ble_.connected());
  }
  {
    Watch watch;  // setting 1: no Stop while the radio is on
    watch.run(61000);
    const uint64_t stop_before = sim::stop_us;
    const uint64_t idle_before = sim::idle_us;
    watch.run(600000);
    CHECK(sim::stop_us == stop_before);
    CHECK(sim::idle_us - idle_before > 590000000ULL);
  }
}

SCENARIO(runBootAndConnect, "boot-and-connect") { bootAndConnect(); }
SCENARIO(runSendBurst, "send-burst-keeps-the-link") {
  sendBurstKeepsTheLink(false);
}
SCENARIO(runSendBurstFast, "send-burst-keeps-the-link-fast-link") {
  sendBurstKeepsTheLink(true);
}
SCENARIO(runRadioStall, "radio-stall-restarts-bluetooth") {
  radioStallRestartsBluetooth();
}
SCENARIO(runPeek, "notification-peek") { notificationPeekDefaultSleep(); }
SCENARIO(runPeekDeepSleep, "notification-peek-deep-sleep") {
  notificationPeekDeepSleep();
}
SCENARIO(runScreenTimeout, "screen-timeout") { screenTimeout(); }
SCENARIO(runDisconnectMidBurst, "disconnect-mid-burst") {
  disconnectMidBurst();
}
SCENARIO(runIdleWatchSleeps, "idle-watch-sleeps") { idleWatchSleeps(); }

}  // namespace
