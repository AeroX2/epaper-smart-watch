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
  void connectPhone() {
    if (!sim::phoneConnect()) {
      fail("phone could not connect (radio not advertising)");
    }
    phoneSend("HELLO|2");
    phoneSend("TIME|1796256000|39600|0|0");  // 2026-12-03 00:00 UTC, +11 h
    run(300);
  }

  // One protocol message from the phone, with the next sequence number.
  void phoneSend(const std::string& body) {
    sim::phoneWrite(std::to_string(next_seq++) + "|" + body);
    run(20);
  }

  // A full press and release of the button with this role
  // (0 home, 1 next, 2 previous, 3 select).
  void press(uint8_t role) {
    // Corner order of WatchButtons: BUTTON_4, BUTTON_3, BUTTON_1, BUTTON_2.
    static const uint32_t pins[4] = {PB4, PC12, PC10, PC2};
    for (uint8_t index = 0; index < 4; ++index) {
      if (app->buttons_.layout()[index] != role) continue;
      sim::pin_level[pins[index]] = LOW;
      sim::isr_button();
      run(80);
      sim::pin_level[pins[index]] = HIGH;
      sim::isr_button();
      run(80);
      return;
    }
    fail("no button has that role");
  }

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
