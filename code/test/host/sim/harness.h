#pragma once
// Scenario-test harness: boots the real WatchApplication on the simulator
// and drives its loop in virtual time.

#include <Arduino.h>

#include <cstdio>
#include <functional>
#include <memory>
#include <string>

// Tests look inside the application. Everything the standard library needs
// is already included above, so this only opens the firmware's own classes.
#define private public
#include "watch_application.h"
#undef private

struct Watch {
  std::unique_ptr<WatchApplication> app;
  uint16_t next_seq = 1;

  // Called after every pass of the main loop, if set.
  std::function<void()> each_pass;

  // Power-on with empty flash, on battery, Bluetooth switched on and the
  // given deep sleep setting stored (console commands, then a reset so that
  // no console activity is holding the watch awake).
  explicit Watch(DeepSleepMode mode = DeepSleepMode::RadioOffOnly) {
    sim::resetAll();
    start();
    type('r');
    if (mode != DeepSleepMode::RadioOffOnly) {
      type(static_cast<char>('0' + static_cast<int>(mode)));
    }
    reboot();
    if (!app->ble_.ready() || app->power_.mode() != mode) {
      fail("Bluetooth or the deep sleep setting did not survive the reset");
    }
    takeConsole();
  }

  // One console command.
  void type(char command) {
    sim::console_in.push_back(static_cast<uint8_t>(command));
    run(50);
  }

  // A reset: RAM is lost, flash and the RTC keep their contents.
  void reboot() {
    app.reset();
    start();
  }

  // Runs the main loop for this much virtual time.
  void run(uint32_t ms) {
    const uint64_t deadline = sim::now_us + static_cast<uint64_t>(ms) * 1000;
    while (sim::now_us < deadline) {
      sim::sleep_limit_us = deadline;
      pass();
    }
    sim::sleep_limit_us = UINT64_MAX;
  }

  // Runs until the condition holds; false if it did not within the limit.
  bool runUntil(const std::function<bool()>& condition, uint32_t limit_ms) {
    const uint64_t deadline =
        sim::now_us + static_cast<uint64_t>(limit_ms) * 1000;
    while (!condition()) {
      if (sim::now_us >= deadline) return false;
      sim::sleep_limit_us = deadline;
      pass();
    }
    sim::sleep_limit_us = UINT64_MAX;
    return true;
  }

  // Phone connects and completes the HELLO exchange and the time sync.
  // The seq numbers start again at 1, as the app's do.
  void connectPhone() { connectPhoneAt(SYNC_UTC); }

  // ... with the phone's clock at this UTC time (offset +11 h).
  void connectPhoneAt(uint32_t utc) {
    if (!sim::phoneConnect()) {
      fail("phone could not connect (radio not advertising)");
    }
    next_seq = 1;
    phoneSend("HELLO|2");
    phoneSend("TIME|" + std::to_string(utc) + "|39600|0|0");
    run(300);
  }

  // 2026-12-03 00:00:00 UTC, offset +11 h: 11:00 local.
  static constexpr uint32_t SYNC_UTC = 1796256000;
  static constexpr const char* TIME_MESSAGE = "TIME|1796256000|39600|0|0";

  // The watch's idea of UTC now.
  uint32_t utcNow() {
    return static_cast<uint32_t>(app->rtc_.epoch() - app->rtc_.utcOffset());
  }

  // One protocol message from the phone, sent as the app does: stop and
  // wait for the ACK or NAK, resend the same seq after 1500 ms, three
  // retries. Returns the reply ("ACK|7", "NAK|7|PARSE") or "" if none came.
  std::string phoneSend(const std::string& body) {
    const std::string seq = std::to_string(next_seq++);
    if (next_seq == 0) next_seq = 1;
    const size_t before = sim::phoneMessages().size();
    std::string reply;
    for (int attempt = 0; attempt < 4 && reply.empty(); ++attempt) {
      sim::phoneWrite(seq + "|" + body);
      runUntil(
          [&] {
            const std::vector<std::string> messages = sim::phoneMessages();
            for (size_t index = before; index < messages.size(); ++index) {
              const std::string& message = messages[index];
              if (message == "ACK|" + seq ||
                  message.rfind("NAK|" + seq + "|", 0) == 0) {
                reply = message;
                return true;
              }
            }
            return false;
          },
          1500);
    }
    return reply;
  }

  // Number of messages the phone has received that start with this text.
  static size_t phoneGot(const std::string& start) {
    size_t count = 0;
    for (const std::string& message : sim::phoneMessages()) {
      if (message.rfind(start, 0) == 0) ++count;
    }
    return count;
  }

  // A full press and release of the button in this corner
  // (0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right).
  void pressCorner(uint8_t corner) {
    // Corner order of WatchButtons: BUTTON_4, BUTTON_3, BUTTON_1, BUTTON_2.
    static const uint32_t pins[4] = {PB4, PC12, PC10, PC2};
    sim::pin_level[pins[corner]] = LOW;
    sim::isr_button();
    run(80);
    sim::pin_level[pins[corner]] = HIGH;
    sim::isr_button();
    run(80);
  }

  // ... of the button with this role (0 home, 1 next, 2 previous,
  // 3 select) in the current layout.
  void press(uint8_t role) {
    for (uint8_t corner = 0; corner < 4; ++corner) {
      if (app->buttons_.layout()[corner] == role) {
        pressCorner(corner);
        return;
      }
    }
    fail("no button has that role");
  }
  static constexpr uint8_t HOME = 0;
  static constexpr uint8_t NEXT = 1;
  static constexpr uint8_t PREVIOUS = 2;
  static constexpr uint8_t SELECT = 3;

  // From the clock face: launcher, along to the app, and into it.
  void openApp(WatchScreen screen) {
    if (app->ui_.screen() != WatchScreen::Clock) {
      fail("openApp() starts from the clock face");
    }
    press(SELECT);
    for (int steps = 0; app->ui_.screen() != screen; ++steps) {
      if (steps > 10) fail("app not found in the launcher");
      press(NEXT);
    }
    press(SELECT);
    if (!app->ui_.isInside()) fail("the app did not open");
  }

  // What is on the panel: the view code of WatchUi::view().
  uint16_t view() const { return app->ui_.view(app->model_); }

  // Lines printed on the console since the last call.
  std::string takeConsole() {
    std::string text;
    text.swap(sim::console);
    return text;
  }

  bool consoleHas(const char* text) const {
    return sim::console.find(text) != std::string::npos;
  }

  [[noreturn]] static void fail(const char* message) {
    std::fprintf(stderr, "    harness: %s\n", message);
    std::exit(1);
  }

 private:
  static constexpr uint32_t LOOP_PASS_US = 1000;  // cost of one loop pass

  void pass() {
    app->loop();
    sim::advanceUs(LOOP_PASS_US);
    if (each_pass) each_pass();
  }

  void start() {
    sim::radio.reset();
    sim::system_reset = false;
    next_seq = 1;
    app = std::make_unique<WatchApplication>();
    app->setup();
  }
};
