// Simulator stand-ins for the firmware modules that are register-level
// hardware code: WatchPower, WatchWatchdog, WatchFlash, WatchDfu and the
// I2C sensors. They implement the classes declared in the real headers, so
// the rest of the firmware links against them unchanged.
//
// None of the real src/watch_power.cpp, watch_watchdog.cpp, watch_flash.cpp,
// watch_dfu.cpp or i2c_devices.cpp runs here: bugs inside those files are
// out of this simulator's reach.

#include <Arduino.h>

#include "i2c_devices.h"
#include "stm32wbxx_hal.h"
#include "watch_dfu.h"
#include "watch_flash.h"
#include "watch_power.h"
#include "watch_rtc.h"
#include "watch_watchdog.h"

// ---- WatchPower ------------------------------------------------------------
// Keeps the real decision of whether a sleep may be Stop 2 (blockers()) and
// the real caps on its length; the sleep itself only moves the virtual clock,
// so millis() and the RTC always agree afterwards.

WatchPower* WatchPower::instance_ = nullptr;
void (*WatchPower::button_edge_hook_)() = nullptr;

void WatchPower::begin(WatchRtc& rtc, bool reset_by_watchdog, Print&) {
  instance_ = this;
  rtc_ = &rtc;
  reset_by_watchdog_ = reset_by_watchdog;
  backstop_ok_ = true;
  usb_monitor_ok_ = true;
  boot_ms_ = millis();
  window_started_ms_ = boot_ms_;
  sim::isr_button = &WatchPower::onButtonInterrupt;
  sim::isr_accelerometer = &WatchPower::onAccelerometerInterrupt;
  sim::isr_battery = &WatchPower::onBatteryInterrupt;
}

uint8_t WatchPower::takeEvents() {
  const uint8_t events = pending_events_;
  pending_events_ = WATCH_WAKE_NONE;
  return events;
}

void WatchPower::noteActivity(uint32_t hold_ms) {
  const uint32_t until = millis() + hold_ms;
  if (!hold_active_ || static_cast<int32_t>(until - hold_until_ms_) > 0) {
    hold_until_ms_ = until;
    hold_active_ = true;
  }
}

bool WatchPower::usbPowered() const { return sim::usbPowered(); }

// Same rules as the real one, without the debugger check.
uint16_t WatchPower::blockers(bool radio_on, uint8_t busy) const {
  uint16_t blocks = 0;
  if (mode_ == DeepSleepMode::Off) blocks |= SLEEP_BLOCK_SETTING;
  if (stop_fault_) blocks |= SLEEP_BLOCK_STOP_FAULT;
  if (!backstop_ok_ || rtc_ == nullptr) blocks |= SLEEP_BLOCK_NO_BACKSTOP;
  if (!usb_monitor_ok_ || usbPowered()) blocks |= SLEEP_BLOCK_USB;
  const uint32_t now = millis();
  if (!boot_grace_done_) {
    if (now - boot_ms_ >= BOOT_GRACE_MS) {
      boot_grace_done_ = true;
    } else {
      blocks |= SLEEP_BLOCK_BOOT_GRACE;
    }
  }
  if (hold_active_ && static_cast<int32_t>(hold_until_ms_ - now) > 0) {
    blocks |= SLEEP_BLOCK_ACTIVITY;
  }
  if (radio_on && mode_ != DeepSleepMode::Always) blocks |= SLEEP_BLOCK_RADIO;
  if (busy != SLEEP_BUSY_NONE) blocks |= SLEEP_BLOCK_BUSY;
  return blocks;
}

void WatchPower::selectRadioWakeClock() {}

void WatchPower::sleep(uint32_t maximum_ms, bool radio_on, uint8_t busy) {
  if (rtc_ == nullptr || maximum_ms == 0) {
    return;
  }
  if (pending_events_ != WATCH_WAKE_NONE) {
    return;
  }
  if (hold_active_ && static_cast<int32_t>(hold_until_ms_ - millis()) <= 0) {
    hold_active_ = false;
  }
  const uint16_t blocks = blockers(radio_on, busy);
  last_blocks_ = blocks;
  blocks_seen_ |= blocks;
  busy_seen_ |= busy;

  const bool stop = blocks == 0 && maximum_ms >= STOP_MIN_MS;
  const uint32_t limit_ms = stop ? std::min(maximum_ms, STOP_MAX_MS)
                                 : std::min(maximum_ms, IDLE_MAX_MS);
  if (veto_ != nullptr && veto_()) {
    if (stop) ++stop_abandoned_;
    return;  // controller traffic is waiting: back to the loop
  }
  // An interrupt ends the sleep early: here, the radio core's.
  uint64_t wake_us = sim::now_us + static_cast<uint64_t>(limit_ms) * 1000;
  wake_us = std::min(wake_us, sim::nextRadioEventUs());
  wake_us = std::min(wake_us, sim::sleep_limit_us);
  if (wake_us <= sim::now_us) {
    return;
  }
  const uint64_t slept_us = wake_us - sim::now_us;
  // The watchdog keeps running in Stop; the real sleep is short enough.
  sim::advanceUs(static_cast<uint32_t>(slept_us));
  ++sim::sleeps;
  const uint32_t slept_ms = static_cast<uint32_t>(slept_us / 1000);
  if (stop) {
    ++stop_entries_;
    ++stop_system_;
    stop_ms_total_ += slept_ms;
    sim::stop_us += slept_us;
    if (sim::fault_stop_loses_millis) {
      sim::millis_lost_us += slept_us;
    }
  } else {
    ++idle_entries_;
    idle_ms_total_ += slept_ms;
    sim::idle_us += slept_us;
  }
}

void WatchPower::totals(Totals& out) const {
  out.stop_ms = stop_ms_total_;
  out.idle_ms = idle_ms_total_;
  out.stop_entries = stop_entries_;
  out.idle_entries = idle_entries_;
  for (uint8_t index = 0; index < WAKE_CAUSES; ++index) {
    out.wake_cause[index] = wake_cause_[index];
  }
}

uint16_t WatchPower::takeBlocksSeen() {
  const uint16_t seen = blocks_seen_;
  blocks_seen_ = 0;
  return seen;
}

uint8_t WatchPower::takeBusySeen() {
  const uint8_t seen = busy_seen_;
  busy_seen_ = 0;
  return seen;
}

void WatchPower::printStatus(Print& out, bool radio_on, uint8_t busy) {
  out.print(F("Sleep blockers (simulator): 0x"));
  out.println(blockers(radio_on, busy), HEX);
}

void WatchPower::setEvent(uint8_t event) {
  if (instance_ != nullptr) {
    instance_->pending_events_ |= event;
  }
}

void WatchPower::onButtonInterrupt() {
  if (button_edge_hook_ != nullptr) {
    button_edge_hook_();
  }
  setEvent(WATCH_WAKE_BUTTON);
}

void WatchPower::onAccelerometerInterrupt() {
  setEvent(WATCH_WAKE_ACCELEROMETER);
}

void WatchPower::onBatteryInterrupt() { setEvent(WATCH_WAKE_BATTERY); }

void watchPowerUsbSupplyInterrupt() {
  WatchPower::setEvent(WATCH_WAKE_USB_POWER);
}

namespace sim {
void usbSupplyChanged() { watchPowerUsbSupplyInterrupt(); }
}  // namespace sim

// ---- WatchWatchdog ---------------------------------------------------------

uint32_t watchI2cStormCount() { return 0; }

void WatchWatchdog::begin() { sim::last_feed_us = sim::now_us; }
void WatchWatchdog::feed() { sim::last_feed_us = sim::now_us; }
void WatchWatchdog::pauseHangMonitor() {}
void WatchWatchdog::resumeHangMonitor() {}
void WatchWatchdog::bootStage(uint8_t) {}
uint32_t WatchWatchdog::bootStageMs(uint8_t) { return 0; }
void WatchWatchdog::service() {}
void WatchWatchdog::printStatus(Print& out) const {
  out.println(F("Watchdog (simulator)."));
}

// ---- WatchFlash: 4 MB of NOR flash in RAM ----------------------------------

void WatchFlash::begin() { configured_ = true; }

bool WatchFlash::probe() {
  present_ = true;
  jedec_id_ = EXPECTED_JEDEC_ID;
  return true;
}

uint32_t WatchFlash::capacityBytes() const { return CAPACITY; }
void WatchFlash::acquire() { ++hold_count_; }
void WatchFlash::release() {
  if (hold_count_ > 0) --hold_count_;
}

bool WatchFlash::rangeValid(uint32_t address, size_t length) const {
  return address <= CAPACITY && length <= CAPACITY - address;
}

bool WatchFlash::read(uint32_t address, uint8_t* data, size_t length) {
  if (!present_ || !rangeValid(address, length)) return false;
  memcpy(data, sim::flash.data() + address, length);
  return true;
}

bool WatchFlash::program(uint32_t address, const uint8_t* data,
                         size_t length) {
  if (!present_ || !rangeValid(address, length)) return false;
  for (size_t index = 0; index < length; ++index) {
    sim::flash[address + index] &= data[index];  // NOR: bits only clear
  }
  sim::advanceUs(static_cast<uint32_t>(700 * (1 + length / PAGE_SIZE)));
  return true;
}

bool WatchFlash::eraseSector(uint32_t address) {
  if (!present_ || !rangeValid(address, SECTOR_SIZE)) return false;
  const uint32_t start = address - address % SECTOR_SIZE;
  memset(sim::flash.data() + start, 0xFF, SECTOR_SIZE);
  sim::advanceMs(45);
  return true;
}

bool WatchFlash::prepareForReset(uint32_t) { return true; }
uint8_t WatchFlash::statusRegister() { return 0; }
void WatchFlash::printStatus(Print& out) {
  probe();
  out.println(F("External flash (simulator): 4 MB in RAM."));
}

// ---- WatchDfu --------------------------------------------------------------

bool WatchDfu::available() const { return false; }
void WatchDfu::request(Print& out) const {
  out.println(F("DFU is not available in the simulator."));
}

// ---- I2C sensors -----------------------------------------------------------

I2cBus::I2cBus(TwoWire& wire) : wire_(wire) {}
void I2cBus::begin() {}
bool I2cBus::recoverIfStormed() { return false; }
bool I2cBus::probe(uint8_t) { return true; }
uint8_t I2cBus::scan(Print&) { return 3; }
TwoWire& I2cBus::wire() { return wire_; }

Bma400::Bma400(I2cBus& bus) : bus_(bus) {}
bool Bma400::begin() {
  address_ = BMA400_I2C_ADDRESS_DEFAULT;
  chip_id_ = 0x90;
  return true;
}
bool Bma400::read(AccelReading& reading) {
  reading = AccelReading{0.0f, 0.0f, 1.0f, 24.0f};
  return true;
}
bool Bma400::configureActivityInterrupts() { return true; }
bool Bma400::configureGestures() { return true; }
bool Bma400::readInterruptStatus(uint16_t& status) {
  status = sim::accel_interrupt_status;
  sim::accel_interrupt_status = 0;
  sim::pin_level[PC0] = LOW;  // reading the status releases INT1
  return true;
}
bool Bma400::readStepCount(uint32_t& count, uint8_t& activity_type) {
  count = sim::steps;
  activity_type = 0;
  return true;
}
uint8_t Bma400::address() const { return address_; }
uint8_t Bma400::chipId() const { return chip_id_; }

Bme280::Bme280(I2cBus& bus) : bus_(bus) {}
bool Bme280::begin() {
  address_ = 0x76;
  chip_id_ = 0x60;
  return true;
}
bool Bme280::read(EnvironmentReading& reading) {
  reading = EnvironmentReading{21.5f, 1013.2f, 45.0f, true};
  return true;
}
uint8_t Bme280::address() const { return address_; }
uint8_t Bme280::chipId() const { return chip_id_; }

Max17048::Max17048(I2cBus& bus) : bus_(bus) {}
bool Max17048::begin() {
  ready_ = true;
  return true;
}
bool Max17048::read(BatteryReading& reading) {
  reading = BatteryReading{sim::battery_voltage, sim::battery_percent, -1.0f,
                           0x0012, 0};
  return true;
}
bool Max17048::clearAlert() { return true; }
