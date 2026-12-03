#pragma once
// Shared state of the host simulator: one virtual clock, the fake pins, the
// captured console and the fake radio. See ../README in run.sh's header.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace sim {

// ---- Virtual time --------------------------------------------------------
// Microseconds since "boot". millis(), the fake RTC and the fake radio all
// read this one clock; only advance() moves it.
extern uint64_t now_us;
void advanceMs(uint32_t ms);
void advanceUs(uint32_t us);
// millis() = (now_us - millis_lost_us) / 1000. millis_lost_us only grows
// with the fault below switched on.
extern uint64_t millis_lost_us;
// Fault injection: Stop 2 does not add the time slept to millis(), the bug
// of 2026-12-03 in the real WatchPower::sleep() (fixed in 74988a6). The
// simulator does not run that code; this shows what the bug does to the
// application and that the scenario tests notice.
extern bool fault_stop_loses_millis;
// RTC time (microseconds since 1970) = rtc_offset_us + now_us.
extern int64_t rtc_offset_us;
extern bool rtc_time_set;

// ---- Pins ----------------------------------------------------------------
constexpr int PIN_COUNT = 80;
extern int pin_level[PIN_COUNT];

// ---- Console -------------------------------------------------------------
extern std::string console;            // everything printed to Serial
extern std::deque<uint8_t> console_in; // bytes "typed" by the test

// ---- Display -------------------------------------------------------------
extern uint32_t frames_shown;          // panel refreshes that drove pixels
constexpr size_t PANEL_STRIDE = 30;    // 240 pixels a row, 1 = black
extern uint8_t panel[PANEL_STRIDE * 240];  // what the panel shows now
// Called every 10 ms of a panel refresh, if set: lets a test make something
// happen while the main loop is inside a refresh.
extern std::function<void()> on_refresh_tick;

// ---- Sensors -------------------------------------------------------------
extern uint32_t steps;                 // BMA400 step counter
extern uint16_t accel_interrupt_status;
extern float battery_percent;
extern float battery_voltage;

// ---- External flash (kept across a simulated reboot) -----------------------
extern std::vector<uint8_t> flash;

// ---- Power ---------------------------------------------------------------
extern uint32_t sleeps;                // WatchPower::sleep() calls that slept
extern uint64_t stop_us;               // virtual time spent in Stop 2
extern uint64_t idle_us;               // ... and in Sleep mode
extern bool system_reset;              // NVIC_SystemReset() was called
// WatchPower::sleep() never sleeps past this (the harness sets it so that
// run(ms) returns on time).
extern uint64_t sleep_limit_us;
void setUsbPower(bool powered);
bool usbPowered();
void usbSupplyChanged();  // the PVM1 interrupt (fake WatchPower)
// Interrupt entry points, set by the fake WatchPower.
extern void (*isr_button)();
extern void (*isr_accelerometer)();
extern void (*isr_battery)();

// ---- Watchdog ------------------------------------------------------------
// The independent watchdog in virtual time: counts every time more than
// 20 s passed without WatchWatchdog::feed().
extern uint64_t last_feed_us;
extern uint32_t watchdog_bites;

// ---- Radio (fake controller behind the real WatchBle) ---------------------
struct Radio {
  // Controller configuration.
  uint32_t take_delay_us = 2000;   // CPU2 takes an ACL packet after this long
  // ... and it goes out at a connection event: at most this many packets
  // an event, an event every interval (39 units of 1.25 ms, the Pixel's
  // first interval). Its controller buffer is free again from then.
  uint32_t connection_interval_us = 48750;
  uint8_t packets_per_event = 4;
  uint8_t acl_buffers = 8;         // controller ACL buffer count
  uint16_t mtu = 185;              // ATT MTU the phone negotiated
  bool cpu2_stalled = false;       // CPU2 stops taking packets
  bool subscribe_logs = false;     // the phone also subscribes to log data

  // Link state.
  bool begun = false;
  bool advertising = false;
  bool connected = false;
  uint32_t begins = 0;             // BLE.begin() calls
  uint32_t ends = 0;               // BLE.end() calls

  uint32_t dropped = 0;            // sends the library gave up on
  uint32_t acl_sent = 0;           // ACL packets handed to CPU2

  // What the phone has received from the watch-to-phone characteristic,
  // one entry per notification (a fragment, not a whole message).
  std::vector<std::string> notifications;
  uint32_t log_packets = 0;        // ... and from the log characteristic

  void reset();
};
extern Radio radio;

// Phone side of the link.
bool phoneConnect();                 // connect and subscribe to notifications
void phoneDisconnect();
void phoneWrite(const std::string& message);  // write to phone-to-watch
// Whole messages received by the phone, fragments reassembled.
std::vector<std::string> phoneMessages();

// Moves the fake controller forward to now_us. Called from the fake library
// wherever the real one would service the transport.
void serviceRadio();
// Time of the radio's next internal event, or UINT64_MAX.
uint64_t nextRadioEventUs();

// Everything back to power-on state (except what a test set up afterwards).
void resetAll();

}  // namespace sim
