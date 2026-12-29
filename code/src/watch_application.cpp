#include "watch_application.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "board_pins.h"
#include "stm32wbxx_hal.h"
#include "watch_version.h"

namespace {

template <size_t Size>
void copyPhoneText(char (&destination)[Size], const char* source) {
  strncpy(destination, source, Size - 1);
  destination[Size - 1] = '\0';
}

}  // namespace

WatchApplication* WatchApplication::instance_ = nullptr;

WatchApplication::WatchApplication()
    : wire_(BoardPins::I2C_SDA, BoardPins::I2C_SCL),
      i2c_(wire_),
      accelerometer_(i2c_),
      environment_(i2c_),
      fuel_gauge_(i2c_),
      display_spi_(BoardPins::DISPLAY_MOSI, BoardPins::DISPLAY_DUMMY_MISO,
                   BoardPins::DISPLAY_SCK),
      display_(display_spi_, BoardPins::DISPLAY_CS, BoardPins::DISPLAY_DC,
               BoardPins::DISPLAY_RESET, BoardPins::DISPLAY_BUSY),
      ota_(flash_, ble_, model_),
      display_controller_(display_, ui_, model_, buttons_),
      diagnostics_(i2c_, accelerometer_, environment_, fuel_gauge_, display_,
                   buttons_, display_light_on_),
      activity_(accelerometer_, diagnostics_, model_, config_),
      alarm_(rtc_, ui_, model_),
      log_transfer_(ble_, power_log_.ring(), climate_log_.ring()) {}

void WatchApplication::configureGpio() {
  // Safe nPM1100 defaults: automatic buck mode and lower USB current limit.
  pinMode(BoardPins::CHARGER_ISET, OUTPUT);
  digitalWrite(BoardPins::CHARGER_ISET, LOW);
  pinMode(BoardPins::CHARGER_MODE, OUTPUT);
  digitalWrite(BoardPins::CHARGER_MODE, LOW);
  pinMode(BoardPins::SHIP_HOLD, INPUT);

  pinMode(BoardPins::VIBRATION, OUTPUT);
  digitalWrite(BoardPins::VIBRATION, LOW);
  pinMode(BoardPins::BUZZER, OUTPUT);
  digitalWrite(BoardPins::BUZZER, LOW);

  // Recovery state: neither display boost converter may start during boot.
  digitalWrite(BoardPins::DISPLAY_LIGHT, LOW);
  pinMode(BoardPins::DISPLAY_LIGHT, OUTPUT);
  digitalWrite(BoardPins::DISPLAY_RESET, LOW);
  pinMode(BoardPins::DISPLAY_RESET, OUTPUT);
  digitalWrite(BoardPins::DISPLAY_CS, HIGH);
  pinMode(BoardPins::DISPLAY_CS, OUTPUT);
  digitalWrite(BoardPins::DISPLAY_DC, LOW);
  pinMode(BoardPins::DISPLAY_DC, OUTPUT);
  digitalWrite(BoardPins::DISPLAY_SCK, LOW);
  pinMode(BoardPins::DISPLAY_SCK, OUTPUT);
  digitalWrite(BoardPins::DISPLAY_MOSI, LOW);
  pinMode(BoardPins::DISPLAY_MOSI, OUTPUT);
  pinMode(BoardPins::DISPLAY_BUSY, INPUT_PULLDOWN);

  buttons_.begin();
  pinMode(BoardPins::ACCEL_INT1, INPUT);
  pinMode(BoardPins::ACCEL_INT2, INPUT_ANALOG);
  pinMode(BoardPins::BATTERY_ALERT, INPUT_PULLUP);
}

void WatchApplication::printBanner() {
  Serial.println();
  Serial.println(F("E-paper Smart Watch - interactive firmware prototype"));
  Serial.print(F("Firmware version (git commit): "));
  Serial.println(F(WATCH_FIRMWARE_VERSION));
  Serial.println(F("ET011TJ1 reset and LED boost default to off"));
  Serial.print(F("MCU device/revision: 0x"));
  Serial.print(HAL_GetDEVID(), HEX);
  Serial.print(F(" / 0x"));
  Serial.println(HAL_GetREVID(), HEX);
  Serial.print(F("Core clock: "));
  Serial.print(SystemCoreClock / 1000000);
  Serial.println(F(" MHz"));
  watchdog_.printStatus(Serial);
}

void WatchApplication::printHelp() {
  Serial.println();
  Serial.println(F("Commands:"));
  Serial.println(F("  a  run all non-destructive tests"));
  Serial.println(F("  s  read accelerometer, environment, and battery sensors"));
  Serial.println(F("  i  scan the I2C bus"));
  Serial.println(F("  g  read buttons and interrupt/control GPIOs"));
  Serial.println(F("  v  vibrate: the notification double buzz"));
  Serial.println(F("  b  chirp the buzzer"));
  Serial.println(F("  e  reset/probe display logic (booster stays off)"));
  Serial.println(F("  x  arm one display update for 10 seconds"));
  Serial.println(F("  d  show diagnostic pattern (requires x first)"));
  Serial.println(F("  w  refresh display to white (requires x first)"));
  Serial.println(F("  k  refresh display to black (requires x first)"));
  Serial.println(F("  l  toggle the display LED ring"));
  Serial.println(F("  u  render the current watch UI screen"));
  Serial.println(F("  U  force a full cleaning waveform on the current UI"));
  Serial.println(F("  y  switch ordinary updates: quick 1-bpp (default) / GC fast"));
  Serial.println(F("  [/]  previous/next UI screen or item"));
  Serial.println(F("  m/o  UI home/select"));
  Serial.println(F("  j  print the STM32 RTC date/time"));
  Serial.println(F("  r  switch Bluetooth on or off (remembered across resets)"));
  Serial.println(F("  q  probe external flash (JEDEC ID), config store, update state"));
  Serial.println(F("  t  play the next notification alert tone (1-5)"));
  Serial.println(F("  n  show the next sample notification pop-up"));
  Serial.println(F("  c  dump the power log as CSV (tools/power_log.py reads it)"));
  Serial.println(F("  C  twice: erase the power log"));
  Serial.println(F("  *  dump the climate log as CSV (tools/climate_log.py reads it)"));
  Serial.println(F("  #  twice: erase the climate log"));
  Serial.println(F("  p  forget the bonded phone (erase the stored link key)"));
  Serial.println(F("  f  reboot into resident STM32 USB DFU"));
  Serial.println(F("  %  hang on purpose (tests the watchdog and hang monitor)"));
  Serial.println(F("  z  print the sleep policy / power diagnostics"));
  Serial.println(F("  0  deep sleep OFF   1  deep sleep while Bluetooth is off (default)"));
  Serial.println(F("  2  deep sleep also with the radio on (experimental)"));
  Serial.println(F("  @  set local RTC time: @YYYY-MM-DDTHH:MM:SS then Enter"));
  Serial.println(F("  !  test alarm: !HH:MM then Enter"));
  Serial.println(F("  h  show this help"));
  Serial.println();
  Serial.println(F("Actuators only run on explicit v/b commands."));
  Serial.println(F("Pattern tests require x and end in booster-off standby."));
  Serial.println(F("Boot clears the panel and renders the clock automatically."));
  Serial.println(F("Default buttons: TL home, TR previous, BL select, BR next (set in the app)."));
  Serial.println(F("Home twice on the clock face: LED ring on/off."));
}

void WatchApplication::runVibrationTest() {
  Serial.println(F("Vibration motor: the notification double buzz"));
  alarm_.notifyAlert(true, 0);
}

void WatchApplication::runBuzzerTest() {
  Serial.println(F("Buzzer: 2.4 kHz chirp"));
  tone(BoardPins::BUZZER, 2400, 180);
  delay(220);
  WatchAlarm::buzzerOff();
}

void WatchApplication::setDisplayLight(bool on) {
  display_light_on_ = on;
  model_.led_ring_on = on;
  display_light_since_ms_ = millis();
  digitalWrite(BoardPins::DISPLAY_LIGHT, on ? HIGH : LOW);
}

void WatchApplication::toggleDisplayLight() {
  setDisplayLight(!display_light_on_);
  Serial.print(F("Display LED ring: "));
  Serial.println(display_light_on_ ? F("ON") : F("OFF"));
}

// The front-light boost converter draws milliamps for as long as it is on,
// asleep or not: never leave it on unattended.
void WatchApplication::serviceDisplayLight() {
  if (!display_light_on_ ||
      millis() - display_light_since_ms_ < DISPLAY_LIGHT_TIMEOUT_MS) {
    return;
  }
  setDisplayLight(false);
  Serial.println(F("Display LED ring: auto-off."));
  if (display_controller_.active() && ui_.screen() == WatchScreen::Settings &&
      ui_.isInside()) {
    renderUi();  // the Settings list shows the switch
  }
}

void WatchApplication::setDeepSleepMode(DeepSleepMode mode) {
  power_.setMode(mode);
  Serial.print(F("Deep sleep (Stop 2): "));
  Serial.println(mode == DeepSleepMode::Off
                     ? F("OFF")
                     : mode == DeepSleepMode::RadioOffOnly
                           ? F("only while Bluetooth is off (default)")
                           : F("also with the radio on (experimental)"));
  if (!config_.savePowerMode(static_cast<uint8_t>(mode))) {
    Serial.println(F("[WARN] Not stored (no flash): lasts until the reset."));
  }
}

uint8_t WatchApplication::sleepBusy() {
  uint8_t busy = SLEEP_BUSY_NONE;
  if (alarm_.needsFastService()) {
    busy |= SLEEP_BUSY_ACTUATOR;
  }
  if (buttons_.needsService()) {
    busy |= SLEEP_BUSY_BUTTONS;
  }
  if (flash_.awake()) {
    busy |= SLEEP_BUSY_FLASH;
  }
  if (!ota_.idle()) {
    busy |= SLEEP_BUSY_OTA;
  }
  if (history_sending_ || log_transfer_.active() || ble_.sendPending() ||
      ble_.transportBusy() || ble_.rxPending()) {
    busy |= SLEEP_BUSY_LINK;
  }
  if (serial_capture_ || Serial.available() > 0) {
    busy |= SLEEP_BUSY_SERIAL;
  }
  return busy;
}

// Sleep until the next real deadline instead of on a fixed tick. Interrupts
// (buttons, sensors, USB, the radio) end the sleep early by themselves; this
// only has to cover what the loop does on its own clock. WatchPower caps the
// result (10 s in Stop for the watchdog, 1 s in Sleep mode).
uint32_t WatchApplication::sleepBudgetMs() {
  // A log download sends whenever the controller has room; while it has
  // none, the radio interrupt ends the sleep when a buffer frees.
  if (log_transfer_.active()) {
    return log_transfer_.waiting() ? 10 : 1;
  }
  // Debounce, holds, actuator timing and bursts to the phone are polled.
  if (buttons_.needsService() || alarm_.needsFastService() ||
      history_sending_ || ble_.sendPending()) {
    return 10;
  }
  const uint32_t now = millis();
  uint32_t budget = 60000;
  const auto consider = [&budget](uint32_t ms) {
    if (ms < budget) {
      budget = ms;
    }
  };
  const auto remaining = [](uint32_t interval, uint32_t elapsed) -> uint32_t {
    return elapsed >= interval ? 0 : interval - elapsed;
  };
  if (!ota_.idle()) {
    consider(250);  // prompt / chunk time-outs and the reboot delay
  }
  consider(alarm_.msUntilNextEvent(now));
  if (peek_pending_) {
    return 1;
  }
  if (model_.notification_peek) {
    consider(remaining(NOTIFICATION_PEEK_MS, now - peek_since_ms_));
  }
  if (display_controller_.active() && ui_.screen() == WatchScreen::Clock &&
      model_.time_valid) {
    consider(rtc_.msUntilNextMinute());  // the only time-dependent screen
  }
  if (phone_session_ && ble_.connected() && !ota_.transferActive()) {
    consider(remaining(STATUS_INTERVAL_MS, now - last_status_ms_));
  }
  consider(activity_.msUntilNextService(now));
  if (power_log_.available() && ota_.idle()) {
    // Not during an update: no record is written then, and an overdue
    // deadline would keep the loop spinning.
    consider(remaining(POWER_LOG_INTERVAL_MS, now - power_log_ms_));
  }
  consider(ble_.msUntilAdvertisingService());
  if (model_.find_phone_active) {
    consider(remaining(FIND_PHONE_RING_MS, now - find_phone_since_ms_));
  }
  if (model_.camera_state == CameraState::Opening) {
    consider(remaining(CAMERA_OPEN_TIMEOUT_MS, now - camera_state_since_ms_));
  } else if (model_.camera_state == CameraState::Countdown) {
    const uint32_t limit_ms =
        (static_cast<uint32_t>(model_.camera_number) + 6UL) * 1000UL;
    consider(remaining(limit_ms, now - camera_state_since_ms_));
  }
  if (usb_power_seen_ && !usb_started_) {
    consider(remaining(USB_SETTLE_MS, now - usb_power_since_ms_));
  }
  if (!screenTimeoutHeld()) {
    consider(remaining(SCREEN_TIMEOUT_MS, now - last_input_ms_));
  }
  if (display_light_on_) {
    consider(remaining(DISPLAY_LIGHT_TIMEOUT_MS,
                       now - display_light_since_ms_));
  }
  return budget == 0 ? 1 : budget;
}

// Runs with interrupts disabled right before the core stops: controller
// traffic that arrived after the loop's BLE.poll() must be served first.
bool WatchApplication::sleepVeto() {
  return instance_ != nullptr && instance_->ble_.rxPending();
}

void WatchApplication::enterDfu() {
  if (!dfu_.available()) {
    dfu_.request(Serial);
    return;
  }
  activity_.saveNow(Serial);
  display_.shutdown();
  display_light_on_ = false;
  digitalWrite(BoardPins::DISPLAY_LIGHT, LOW);
  WatchAlarm::vibrationOff();
  WatchAlarm::buzzerOff();
  if (ble_.ready()) {
    ble_.end(Serial);
  }
  Serial.println(F("Rebooting into STM32 USB DFU..."));
  Serial.flush();
  delay(25);
  dfu_.request(Serial);
}

void WatchApplication::updateUiSensors() {
  rtc_.updateModel(model_);
  diagnostics_.initializePeripherals();

  // A forced BME280 conversion keeps the MCU awake for about 10 ms. The
  // clock face (redrawn every minute) only shows whole degrees, so measure
  // at most every few minutes.
  const uint32_t now = millis();
  if (!model_.environment_valid ||
      now - environment_read_ms_ >= ENVIRONMENT_INTERVAL_MS) {
    readEnvironment();
  }

  activity_.pollSteps();
  model_.accelerometer_valid = diagnostics_.accelerometerReady();
  readBattery();
  updateMusicPosition();

  model_.led_ring_on = display_light_on_;
  model_.bluetooth_enabled = ble_.ready();
  model_.bluetooth_connected = ble_.connected();
  model_.secure_link_available = config_.available();
  model_.phone_bonded = ble_.bond().valid;
}

// Reads the BME280 into the model. The raw reading is kept for the
// climate log.
bool WatchApplication::readEnvironment() {
  environment_read_ms_ = millis();
  EnvironmentReading environment{};
  model_.environment_valid =
      diagnostics_.environmentReady() && environment_.read(environment);
  if (model_.environment_valid) {
    last_environment_ = environment;
    model_.temperature_tenths_c =
        static_cast<int16_t>(lroundf(environment.temperature_c * 10.0f));
    model_.humidity_percent =
        environment.has_humidity
            ? static_cast<uint8_t>(constrain(
                  lroundf(environment.humidity_percent), 0L, 100L))
            : 0;
  }
  return model_.environment_valid;
}

void WatchApplication::readBattery() {
  BatteryReading battery{};
  model_.battery_valid =
      diagnostics_.fuelGaugeReady() && fuel_gauge_.read(battery);
  if (model_.battery_valid) {
    model_.battery_percent = static_cast<uint8_t>(
        constrain(lroundf(battery.state_of_charge_percent), 0L, 100L));
    model_.battery_millivolts =
        static_cast<uint16_t>(lroundf(battery.voltage_v * 1000.0f));
    ble_.updateBattery(model_.battery_percent);
  }
}

void WatchApplication::updateMusicPosition() {
  uint32_t position = music_base_position_;
  if (model_.music_state == MusicState::Playing) {
    position += (millis() - music_base_ms_) / 1000;
  }
  if (model_.music_duration_seconds != 0 &&
      position > model_.music_duration_seconds) {
    position = model_.music_duration_seconds;
  }
  model_.music_position_seconds = position;
}

void WatchApplication::renderUi() {
  if (defer_render_) {
    render_pending_ = true;
    return;
  }
  updateUiSensors();
  const uint32_t started = millis();
  // Quick refreshes leave faint ghosts: a new screen or overlay (app,
  // launcher, clock, notification pop-up, call) gets a full refresh, changes
  // within one screen a quick one.
  const uint16_t view = ui_.view(model_);
  const bool new_view = view != last_render_view_;
  last_render_view_ = view;
  if (new_view) {
    display_controller_.renderFull(Serial);
  } else {
    display_controller_.render(Serial);
  }
  render_ms_total_ += millis() - started;
  ++renders_;
}

// One power-log record. A boot record carries the state at startup; an
// interval record carries what happened since the previous record.
void WatchApplication::writePowerLog(uint8_t type) {
  if (!power_log_.available() || !ota_.idle() || log_transfer_.active()) {
    return;  // the external flash belongs to an update or log download
  }
  const uint32_t now = millis();
  readBattery();
  WatchPower::Totals totals{};
  power_.totals(totals);

  PowerLogRecord r{};
  r.type = type;
  rtc_.updateModel(model_);
  r.local_epoch = model_.time_valid ? model_.local_epoch : 0;
  r.uptime_s = now / 1000UL;
  uint8_t flags = 0;
  if (ble_.ready()) flags |= PowerLogRecord::FLAG_RADIO_ON;
  if (ble_.connected()) flags |= PowerLogRecord::FLAG_CONNECTED;
  if (power_.usbPowered()) flags |= PowerLogRecord::FLAG_USB_POWER;
  if (display_light_on_) flags |= PowerLogRecord::FLAG_LIGHT_ON;
  if (ble_.ready() && ble_.advertisingFast()) {
    flags |= PowerLogRecord::FLAG_ADV_FAST;
  }
  if (model_.battery_valid) flags |= PowerLogRecord::FLAG_BATTERY_VALID;
  if (model_.time_valid) flags |= PowerLogRecord::FLAG_TIME_VALID;
  r.battery_mv = model_.battery_valid ? model_.battery_millivolts : 0;
  r.battery_pct = model_.battery_valid ? model_.battery_percent : 0;

  auto clamp16 = [](uint32_t value) -> uint16_t {
    return value > 0xFFFFUL ? 0xFFFFU : static_cast<uint16_t>(value);
  };
  if (type == PowerLogRecord::TYPE_BOOT) {
    if (watchdog_.resetByWatchdog()) {
      flags |= PowerLogRecord::FLAG_WATCHDOG_RESET;
    }
    r.busy_seen = static_cast<uint8_t>(power_.mode());
    // Where the last hang was, if the hang monitor recorded one (it
    // survives the crash-loop -> USB DFU -> reflash path).
    r.stop_ms = watchdog_.hangPc();
    r.idle_ms = watchdog_.hangLr();
    r.awake_ms = watchdog_.watchdogResetsInARow();
    r.renders = watchdog_.lastBootStage();  // where a hung start-up stopped
    // The stage the recorded hang was in (99 = running), +0x100 if the
    // previous reset came while in Stop mode (the hang monitor cannot see
    // those).
    r.blocks_seen = static_cast<uint16_t>(watchdog_.hangStage() |
                                          (power_.stopFault() ? 0x100U : 0U));
    // The system clock at start: source (0 MSI, 1 HSI16, 2 HSE, 3 PLL) +
    // 0x10 if it had to be set up again, MHz before, MHz now.
    r.ble_rx = static_cast<uint16_t>(boot_clock_source_ |
                                     (clock_repairs_ != 0 ? 0x10U : 0U));
    r.display_cs = boot_clock_mhz_;
    r.ble_tx = static_cast<uint16_t>(HAL_RCC_GetSysClockFreq() / 1000000UL);
    // When each start-up stage began (10 ms units), to see a slow one.
    auto stage_at = [&](uint8_t stage) {
      return clamp16(WatchWatchdog::bootStageMs(stage) / 10);
    };
    r.sleeps = stage_at(1);
    r.stops = stage_at(2);
    for (uint8_t stage = 3; stage <= 9; ++stage) {
      r.wake[stage - 3] = stage_at(stage);
    }
  } else {
    const uint32_t interval = now - power_log_ms_;
    r.interval_s = clamp16((interval + 500UL) / 1000UL);
    r.stop_ms = totals.stop_ms - power_log_totals_.stop_ms;
    r.idle_ms = totals.idle_ms - power_log_totals_.idle_ms;
    const uint32_t asleep = r.stop_ms + r.idle_ms;
    r.awake_ms = interval > asleep ? interval - asleep : 0;
    r.stops = clamp16(totals.stop_entries - power_log_totals_.stop_entries);
    r.sleeps = clamp16(totals.stop_entries + totals.idle_entries -
                       power_log_totals_.stop_entries -
                       power_log_totals_.idle_entries);
    for (uint8_t cause = 0; cause < WatchPower::WAKE_CAUSES; ++cause) {
      r.wake[cause] = clamp16(totals.wake_cause[cause] -
                              power_log_totals_.wake_cause[cause]);
    }
    r.busy_seen = power_.takeBusySeen();
    r.blocks_seen = power_.takeBlocksSeen();
    r.renders = clamp16(renders_ - power_log_renders_);
    r.display_cs = clamp16((render_ms_total_ - power_log_render_ms_) / 10UL);
    r.ble_rx = clamp16(ble_.rxWrites() - power_log_ble_rx_);
    r.ble_tx = clamp16(ble_.txNotifications() - power_log_ble_tx_);
  }
  r.flags = flags;

  power_log_ms_ = now;
  power_log_totals_ = totals;
  power_log_renders_ = renders_;
  power_log_render_ms_ = render_ms_total_;
  power_log_ble_rx_ = ble_.rxWrites();
  power_log_ble_tx_ = ble_.txNotifications();
  if (type == PowerLogRecord::TYPE_BOOT) {
    power_.takeBusySeen();
    power_.takeBlocksSeen();
  }
  if (!power_log_.append(r)) {
    Serial.println(F("[WARN] Power log record not written."));
  }
}

void WatchApplication::servicePowerLog() {
  if (millis() - power_log_ms_ < POWER_LOG_INTERVAL_MS || !ota_.idle() ||
      log_transfer_.active()) {
    return;
  }
  const bool use_flash = power_log_.available() || climate_log_.available();
  if (use_flash) {
    flash_.acquire();
  }
  writePowerLog(PowerLogRecord::TYPE_INTERVAL);
  writeClimateLog();
  if (use_flash) {
    flash_.release();
  }
}

// A fresh BME280 and BMA400 reading (about 10 ms awake) with the state that
// heats the sensor: charging, the front light, display refreshes, and wrist
// movement (steps, and the orientation from minute to minute).
void WatchApplication::writeClimateLog() {
  if (!climate_log_.available() || !ota_.idle() || log_transfer_.active()) {
    return;
  }
  ClimateLogRecord r{};
  uint8_t flags = 0;
  const bool have_environment =
      (model_.environment_valid && millis() - environment_read_ms_ < 5000) ||
      readEnvironment();
  if (have_environment) {
    flags |= ClimateLogRecord::FLAG_ENVIRONMENT_VALID;
    r.temperature_cc = static_cast<int16_t>(
        constrain(lroundf(last_environment_.temperature_c * 100.0f), -32768L,
                  32767L));
    r.humidity_cp = static_cast<uint16_t>(
        constrain(lroundf(last_environment_.humidity_percent * 100.0f), 0L,
                  10000L));
    r.pressure_2pa = static_cast<uint16_t>(constrain(
        lroundf(last_environment_.pressure_hpa * 50.0f), 0L, 65535L));
  }
  AccelReading accel{};
  if (diagnostics_.accelerometerReady() && accelerometer_.read(accel)) {
    flags |= ClimateLogRecord::FLAG_ACCEL_VALID;
    auto g64 = [](float g) {
      return static_cast<int8_t>(constrain(lroundf(g * 64.0f), -128L, 127L));
    };
    r.accel_x = g64(accel.x_g);
    r.accel_y = g64(accel.y_g);
    r.accel_z = g64(accel.z_g);
    r.accel_temp_half_c = static_cast<int8_t>(
        constrain(lroundf(accel.temperature_c * 2.0f), -128L, 127L));
  }
  rtc_.updateModel(model_);
  r.local_epoch = model_.time_valid ? model_.local_epoch : 0;
  r.uptime_s = millis() / 1000UL;
  activity_.pollSteps();  // model_.steps is otherwise up to 10 minutes old
  // The day's count is restored from flash some time after start-up, so
  // the first record only sets the baseline. It restarts at midnight.
  if (!climate_log_steps_set_) {
    climate_log_steps_ = model_.steps;
    climate_log_steps_set_ = true;
  }
  const uint32_t steps = model_.steps >= climate_log_steps_
                             ? model_.steps - climate_log_steps_
                             : model_.steps;
  climate_log_steps_ = model_.steps;
  r.steps = static_cast<uint16_t>(steps > 0xFFFFUL ? 0xFFFFUL : steps);
  const uint32_t renders = renders_ - climate_log_renders_;
  climate_log_renders_ = renders_;
  r.renders = static_cast<uint8_t>(renders > 255UL ? 255UL : renders);
  r.battery_mv = model_.battery_valid ? model_.battery_millivolts : 0;
  if (power_.usbPowered()) flags |= ClimateLogRecord::FLAG_USB_POWER;
  if (model_.charging) flags |= ClimateLogRecord::FLAG_CHARGING;
  if (display_light_on_) flags |= ClimateLogRecord::FLAG_LIGHT_ON;
  if (ble_.ready()) flags |= ClimateLogRecord::FLAG_RADIO_ON;
  if (ble_.connected()) flags |= ClimateLogRecord::FLAG_CONNECTED;
  if (model_.time_valid) flags |= ClimateLogRecord::FLAG_TIME_VALID;
  r.flags = flags;
  if (!climate_log_.append(r)) {
    Serial.println(F("[WARN] Climate log record not written."));
  }
}

bool WatchApplication::startBluetooth() {
  if (ble_.ready()) {
    return true;
  }
  if (!rtc_.usingLse()) {
    Serial.println(
        F("[BLOCKED] BLE requires a working 32.768 kHz LSE on STM32WB5MMG."));
    return false;
  }
  const time_t preserved_epoch = rtc_.epoch();
  const uint32_t started = millis();
  // BLE.begin() cannot be fed from inside and spins forever if CPU2 never
  // answers; give it the full watchdog window so a hang resets the watch.
  WatchWatchdog::feed();
  // The BLE controller times its sleep from the "RF wake-up" clock, which
  // the generic WB5MMG clock setup leaves unselected.
  WatchPower::selectRadioWakeClock();
  // The secure-link setting is sampled here: it takes effect when the radio
  // starts, which is why changing it restarts a running radio.
  readBattery();  // so the first Battery Level the phone reads is real
  const bool started_ok =
      ble_.begin(Serial, model_.secure_link, helloFlags());
  WatchWatchdog::feed();
  rtc_.restoreAfterBackupReset(preserved_epoch, millis() - started, Serial);
  model_.bluetooth_connected = ble_.connected();
  return started_ok;
}

void WatchApplication::rememberBluetooth(bool on) {
  if (!config_.saveRadioOn(on) && flash_.present()) {
    Serial.println(F("[WARN] Bluetooth state could not be saved to flash."));
  }
}

// Boot: switch the radio back on if it was on when the watch last ran. Not
// after a watchdog reset: if starting the radio is what hung, doing it again
// on every boot would reset the watch in a loop. The stored state is left
// alone, so the next clean boot tries again.
void WatchApplication::restoreBluetooth() {
  bool was_on = false;
  if (!config_.loadRadioOn(was_on) || !was_on) {
    return;
  }
  if (watchdog_.resetByWatchdog()) {
    Serial.println(
        F("[WARN] Bluetooth was on but is left off after a watchdog reset."));
    return;
  }
  Serial.println(F("Bluetooth was on before the restart; switching it on."));
  startBluetooth();
}

// If the radio core stops taking packets, every send gives up after 250 ms
// (patched library) and the link is dead. Restart Bluetooth rather than
// leave it like that.
//
// "A packet is in flight" is not enough: during a burst of sends one is in
// flight on every pass although each is taken at once. Restarting then cut
// a healthy link a few seconds into the sync after each connection. So the
// same packet has to be in flight the whole time: no acknowledgement since
// the timer started.
void WatchApplication::serviceBleTransport() {
  const uint32_t acks = ble_.transportAcks();
  if (!ble_.transportBusy() || acks != ble_stuck_acks_) {
    ble_stuck_since_ms_ = 0;
    ble_stuck_acks_ = acks;
    return;
  }
  const uint32_t now = millis();
  if (ble_stuck_since_ms_ == 0) {
    ble_stuck_since_ms_ = now | 1U;
    return;
  }
  if (now - ble_stuck_since_ms_ < BLE_STUCK_RESTART_MS) {
    return;
  }
  ble_stuck_since_ms_ = 0;
  Serial.println(F("[WARN] Radio core stopped taking packets; restarting Bluetooth."));
  restartBluetooth();
}

void WatchApplication::restartBluetooth() {
  if (!ble_.ready()) {
    return;
  }
  ble_.end(Serial);
  startBluetooth();
}

uint8_t WatchApplication::helloFlags() const {
  uint8_t flags = 0;
  if (model_.secure_link) {
    flags |= HELLO_FLAG_SECURE;
  }
  if (ota_.supported()) {
    flags |= HELLO_FLAG_OTA;
  }
  if (config_.available()) {
    flags |= HELLO_FLAG_STORAGE;
  }
  if (power_log_.available() || climate_log_.available()) {
    flags |= HELLO_FLAG_LOGS;
  }
  return flags;
}

void WatchApplication::loadStoredSettings() {
  StoredSettings settings{};
  if (config_.loadSettings(settings)) {
    model_.vibration_on = settings.vibration;
    model_.quiet_mode = settings.quiet;
    model_.alert_tone = settings.tone;
    model_.secure_link = settings.secure_link;
    Serial.println(F("Settings restored from flash."));
  }
  model_.secure_link_available = config_.available();
  StoredBond bond{};
  if (config_.loadBond(bond) && bond.valid) {
    ble_.setBond(bond);
  }
  model_.phone_bonded = ble_.bond().valid;
  uint8_t roles[WatchButtons::BUTTON_COUNT];
  if (config_.loadButtons(roles) && buttons_.setLayout(roles)) {
    Serial.println(F("Button layout restored from flash."));
  }
  syncButtonCorners();
  StoredPhoneAlarm alarm{};
  if (config_.loadPhoneAlarm(alarm)) {
    model_.next_alarm_utc = alarm.next_utc;
    alarm_.setRungAlarm(alarm.rung_utc);
    Serial.println(F("Phone alarm restored from flash."));
  }
}

void WatchApplication::persistPhoneAlarm() {
  StoredPhoneAlarm alarm{};
  alarm.next_utc = model_.next_alarm_utc;
  alarm.rung_utc = alarm_.rungAlarm();
  if (!config_.savePhoneAlarm(alarm) && flash_.present()) {
    Serial.println(F("[WARN] Phone alarm could not be saved to flash."));
  }
}

// The UI places its +1 / -1 hints by the Next and Previous buttons.
void WatchApplication::syncButtonCorners() {
  const uint8_t* roles = buttons_.layout();
  for (uint8_t corner = 0; corner < WatchButtons::BUTTON_COUNT; ++corner) {
    switch (roles[corner]) {
      case 0: model_.home_corner = corner; break;
      case 1: model_.next_corner = corner; break;
      case 2: model_.previous_corner = corner; break;
      case 3: model_.select_corner = corner; break;
      default: break;
    }
  }
}

void WatchApplication::persistSettings() {
  StoredSettings settings{};
  settings.vibration = model_.vibration_on;
  settings.quiet = model_.quiet_mode;
  settings.tone = model_.alert_tone;
  settings.secure_link = model_.secure_link;
  if (!config_.saveSettings(settings) && flash_.present()) {
    Serial.println(F("[WARN] Settings could not be saved to flash."));
  }
  model_.secure_link_available = config_.available();
}

void WatchApplication::forgetPhone() {
  if (!config_.eraseBond() && flash_.present()) {
    Serial.println(F("[WARN] Stored link key could not be erased."));
  }
  ble_.setBond(StoredBond{});
  model_.phone_bonded = false;
  Serial.println(F("Bonded phone forgotten. Remove the bond on the phone too."));
}

void WatchApplication::printStorageStatus() {
  flash_.printStatus(Serial);
  config_.printStatus(Serial);
  power_log_.printStatus(Serial);
  climate_log_.printStatus(Serial);
  ota_.printStatus(Serial);
  Serial.print(F("Secure link: "));
  Serial.print(model_.secure_link ? F("ON") : F("OFF"));
  Serial.print(F(", phone bonded: "));
  Serial.print(ble_.bond().valid ? F("yes") : F("no"));
  Serial.print(F(", link encrypted: "));
  Serial.println(ble_.encrypted() ? F("yes") : F("no"));
}

void WatchApplication::misoHook(bool held) {
  if (instance_ != nullptr) {
    instance_->buttons_.setSharedHeld(held);
  }
}

void WatchApplication::displayWaitHook() {
  WatchWatchdog::feed();
  backgroundHook();
}

void WatchApplication::backgroundHook() {
  if (instance_ != nullptr) {
    instance_->backgroundService();
  }
}

// Runs from inside blocking work (e-paper BUSY waits, the update read-back).
// It may only do things that cannot start another blocking operation:
// receive/acknowledge/queue BLE traffic and advance actuator timing. Phone
// updates are NOT applied here and nothing here renders.
void WatchApplication::backgroundService() {
  if (in_background_) {
    return;
  }
  const uint32_t now = millis();
  if (now - last_background_ms_ < 20) {
    return;
  }
  last_background_ms_ = now;
  in_background_ = true;
  // Catch presses made during a refresh.
  buttons_.sample();
  ble_.poll();
  alarm_.serviceOutput();
  in_background_ = false;
}

void WatchApplication::otaDataThunk(const uint8_t* data, size_t length) {
  if (instance_ != nullptr) {
    instance_->ota_.handleData(data, length);
  }
}

// Reset into the normal boot path so the resident bootloader installs the
// staged image. The DFU-request backup register is deliberately NOT set.
void WatchApplication::rebootForUpdate() {
  Serial.println(F("Rebooting to install the staged firmware update..."));
  activity_.saveNow(Serial);
  display_.shutdown();
  display_light_on_ = false;
  digitalWrite(BoardPins::DISPLAY_LIGHT, LOW);
  WatchAlarm::vibrationOff();
  WatchAlarm::buzzerOff();
  ble_.flush();
  if (ble_.ready()) {
    ble_.end(Serial);
  }
  // The bootloader only waits about 20 ms for the chip: leave it awake and
  // make sure no erase or program is still in flight.
  if (!flash_.prepareForReset(3000)) {
    Serial.println(F("[WARN] External flash still busy before reset."));
  }
  Serial.flush();
  delay(25);
  NVIC_SystemReset();
  while (true) {
  }
}

void WatchApplication::applyUiAction(WatchUiAction action) {
  switch (action) {
    case WatchUiAction::TimerChanged:
      alarm_.timerChanged();
      break;
    case WatchUiAction::NotificationDismissed:
      dismissShownNotification();
      break;
    case WatchUiAction::MediaPrevious:
      ble_.send("MEDIA|PREV");
      break;
    case WatchUiAction::MediaPlayPause:
      ble_.send("MEDIA|PLAY_PAUSE");
      // Optimistic local toggle; the phone confirms with MUSIC on change.
      updateMusicPosition();
      if (model_.music_state != MusicState::None) {
        music_base_position_ = model_.music_position_seconds;
        music_base_ms_ = millis();
        model_.music_state = model_.music_state == MusicState::Playing
                                 ? MusicState::Paused
                                 : MusicState::Playing;
      }
      break;
    case WatchUiAction::MediaNext:
      ble_.send("MEDIA|NEXT");
      break;
    case WatchUiAction::BluetoothToggle:
      if (ble_.ready()) {
        ble_.end(Serial);
        rememberBluetooth(false);
      } else if (startBluetooth()) {
        rememberBluetooth(true);
      }
      break;
    case WatchUiAction::PhoneSettingsChanged:
      if (model_.quiet_mode && !model_.vibration_on) {
        alarm_.stopCallAlert();
      }
      persistSettings();
      settings_from_watch_ = true;
      sendSettings();
      break;
    case WatchUiAction::AlertToneChanged:
      persistSettings();
      settings_from_watch_ = true;
      sendSettings();
      // Preview the new choice even in quiet mode: the wearer asked for it.
      alarm_.notifyAlert(false, model_.alert_tone);
      break;
    case WatchUiAction::SecureLinkChanged:
      if (!model_.secure_link) {
        // Turning the setting off erases the stored key (PROTOCOL.md).
        forgetPhone();
      }
      persistSettings();
      if (model_.secure_link && !config_.available()) {
        // Never run "secure" on a setting or key that cannot be stored.
        model_.secure_link = false;
        Serial.println(F("[WARN] Secure link needs working flash: left OFF."));
      }
      Serial.print(F("Secure link "));
      Serial.println(model_.secure_link ? F("ON") : F("OFF"));
      restartBluetooth();
      break;
    case WatchUiAction::ForgetPhone:
      forgetPhone();
      if (ble_.secure()) {
        // Drop the session that was encrypted with the erased key.
        restartBluetooth();
      }
      break;
    case WatchUiAction::CameraOpen:
      if (ble_.send("CAMERA|OPEN")) {
        model_.camera_state = CameraState::Opening;
        model_.camera_number = 0;
        camera_state_since_ms_ = millis();
      } else {
        model_.camera_state = CameraState::Closed;
        Serial.println(F("Camera: no phone connected."));
      }
      break;
    case WatchUiAction::CameraShutter:
      if (ble_.sendf("CAMERA|SHUTTER|%u", model_.camera_timer_seconds)) {
        Serial.print(F("Camera: shutter, timer "));
        Serial.println(model_.camera_timer_seconds);
      }
      break;
    case WatchUiAction::FindPhoneToggle: {
      const bool start = !model_.find_phone_active;
      if (ble_.sendf("FIND_PHONE|%d", start ? 1 : 0)) {
        model_.find_phone_active = start;
        find_phone_since_ms_ = millis();
      } else {
        Serial.println(F("Find phone: no phone connected."));
      }
      break;
    }
    default:
      break;
  }

  if (model_.led_ring_on != display_light_on_) {
    setDisplayLight(model_.led_ring_on);
  }
}

void WatchApplication::applyUiSelection() {
  applyUiAction(ui_.select(model_));
}

bool WatchApplication::storeNotification(uint16_t id, const char* app,
                                         const char* title,
                                         const char* text) {
  WatchNotification item{};
  item.id = id;
  copyPhoneText(item.app, app);
  copyPhoneText(item.title, title);
  copyPhoneText(item.text, text);
  return ui_.storeNotification(model_, item);
}

bool WatchApplication::removeNotification(uint16_t id) {
  WatchNotification* list = model_.notifications;
  const uint8_t count = model_.notification_count;
  for (uint8_t index = 0; index < count; ++index) {
    if (list[index].id == id) {
      memmove(&list[index], &list[index + 1],
              sizeof(WatchNotification) * (count - index - 1));
      model_.notification_count = static_cast<uint8_t>(count - 1);
      ui_.clampNotificationIndex(model_.notification_count);
      return true;
    }
  }
  return false;
}

void WatchApplication::dismissShownNotification() {
  const uint8_t index = ui_.notificationIndex();
  if (index >= model_.notification_count) {
    return;
  }
  const uint16_t id = model_.notifications[index].id;
  removeNotification(id);
  // id 0 is a local message (the 'n' sample) with no phone counterpart.
  if (id != 0) {
    ble_.sendf("NOTIFY_DISMISS|%u", id);
  }
}

void WatchApplication::sendStatus() {
  if (!ble_.connected()) {
    return;
  }
  activity_.pollSteps();
  readBattery();
  // The board has no charger-status input wired to the MCU; USB power
  // present (the VDDUSB monitor) is reported as charging: with USB in, the
  // nPM1100 is charging or holding the battery full.
  const bool sent = ble_.sendf(
      "STATUS|%d|%u|%lu|%d",
      model_.battery_valid ? static_cast<int>(model_.battery_percent) : -1,
      model_.battery_valid ? static_cast<unsigned>(model_.battery_millivolts)
                           : 0U,
      static_cast<unsigned long>(model_.steps), model_.charging ? 1 : 0);
  if (sent) {
    last_status_ms_ = millis();
    last_status_battery_ =
        model_.battery_valid ? static_cast<int16_t>(model_.battery_percent)
                             : -1;
  }
}

void WatchApplication::sendSettings() {
  ble_.sendf("SETTINGS|%d|%d|%u", model_.vibration_on ? 1 : 0,
             model_.quiet_mode ? 1 : 0,
             static_cast<unsigned>(model_.alert_tone));
}

void WatchApplication::serviceHistory() {
  // Leave queue room for ACK/NAK replies while the burst drains.
  while (history_sending_ && ble_.outboundFree() > 2) {
    if (history_next_ >= activity_.historyCount()) {
      ble_.send("HISTORY_END");
      history_sending_ = false;
      break;
    }
    uint32_t date = 0;
    uint32_t steps = 0;
    if (activity_.historyEntry(history_next_, date, steps)) {
      ble_.sendf("HISTORY|%lu|%lu", static_cast<unsigned long>(date),
                 static_cast<unsigned long>(steps));
    }
    ++history_next_;
  }
}

void WatchApplication::servicePhoneLink() {
  if (ble_.takeDisconnected()) {
    Serial.println(F("Phone disconnected."));
    phone_session_ = false;
    history_sending_ = false;
    log_transfer_.onDisconnect();
    model_.find_phone_active = false;
    model_.music_state = MusicState::None;
    model_.phone_dnd = false;
    bool redraw = ota_.onDisconnect(Serial);
    model_.camera_state = CameraState::Closed;
    // These screens show the link state.
    const WatchScreen screen = ui_.screen();
    redraw |= screen == WatchScreen::Clock ||
              (ui_.isInside() &&
               (screen == WatchScreen::Music ||
                screen == WatchScreen::Settings ||
                screen == WatchScreen::FindPhone ||
                screen == WatchScreen::Camera));
    if (model_.call_active) {
      endCall();
      redraw = true;
    }
    if (redraw && display_controller_.active()) {
      renderUi();
    }
  }
  if (!phone_session_ || !ble_.connected()) {
    return;
  }
  if (ota_.transferActive()) {
    return;  // STATUS and HISTORY are suspended during a firmware transfer
  }
  serviceHistory();
  const int16_t battery =
      model_.battery_valid ? static_cast<int16_t>(model_.battery_percent) : -1;
  if (battery != last_status_battery_ ||
      millis() - last_status_ms_ >= STATUS_INTERVAL_MS) {
    sendStatus();
  }
}

void WatchApplication::endCall() {
  model_.call_active = false;
  alarm_.stopCallAlert();
}

bool WatchApplication::handleCallButton(bool select, bool back) {
  if (select) {
    ble_.send("CALL_REJECT");
    endCall();
    Serial.println(F("Call rejected."));
    return true;
  }
  if (back) {
    // Hide the call screen locally; the phone keeps ringing.
    endCall();
    return true;
  }
  alarm_.stopCallAlert();  // any other button just silences the watch
  return false;
}

bool WatchApplication::applyPhoneUpdate(const PhoneUpdate& update) {
  const int32_t* n = update.number;
  const WatchScreen screen = ui_.screen();
  switch (update.type) {
    case PhoneUpdateType::Hello:
      Serial.print(F("Phone HELLO, protocol "));
      Serial.println(n[0]);
      phone_session_ = true;
      history_sending_ = false;
      model_.find_phone_active = false;
      if (!ota_.transferActive()) {
        sendStatus();
        if (settings_from_watch_) {
          sendSettings();  // changed here while the phone was away
        }
      }
      ota_.sendBootReport(Serial);
      model_.camera_state = CameraState::Closed;
      // These screens show the link state.
      return screen == WatchScreen::Clock ||
             (ui_.isInside() &&
              (screen == WatchScreen::Music ||
               screen == WatchScreen::Settings ||
               screen == WatchScreen::FindPhone ||
               screen == WatchScreen::Camera));
    case PhoneUpdateType::Time: {
      // Sent at every session start: only a changed minute or date is worth
      // an e-paper refresh.
      const uint32_t shown_minute = model_.local_epoch / 60UL;
      const bool was_valid = model_.time_valid;
      if (rtc_.setUtc(update.utc, n[0])) {
        rtc_.setTransition(update.transition_utc, n[1]);
        rtc_.updateModel(model_);
        Serial.print(F("BLE time synchronization applied, UTC offset "));
        Serial.println(n[0]);
      }
      return screen == WatchScreen::Clock &&
             (!was_valid || model_.local_epoch / 60UL != shown_minute);
    }
    case PhoneUpdateType::Notify: {
      const bool redraw_card = storeNotification(
          static_cast<uint16_t>(n[0]), update.text_a, update.text_b,
          update.text_c);
      if (n[1] == 1) {
        // New arrival: phone DND/silent mutes both vibration and tone;
        // otherwise vibration follows its own setting and quiet mode
        // silences the tone.
        if (!model_.phone_dnd) {
          alarm_.notifyAlert(model_.vibration_on,
                             model_.quiet_mode ? 0 : model_.alert_tone);
        }
        Serial.print(F("Notification alert: "));
        Serial.print(update.text_a);
        Serial.print(F(" / "));
        Serial.println(update.text_b);
        // Show it for a few seconds, unless the Messages card is already
        // open. The loop draws it once this batch of updates is done, so
        // no e-paper refresh starts from inside BLE processing.
        if (!(screen == WatchScreen::Notifications && ui_.isInside())) {
          peek_pending_ = true;
        }
      }
      return redraw_card ||
             (screen == WatchScreen::Notifications && ui_.isInside());
    }
    case PhoneUpdateType::NotifyClear:
      if (n[0] == 0) {
        model_.notification_count = 0;
        ui_.clampNotificationIndex(0);
        return screen == WatchScreen::Notifications && ui_.isInside();
      }
      return removeNotification(static_cast<uint16_t>(n[0])) &&
             screen == WatchScreen::Notifications && ui_.isInside();
    case PhoneUpdateType::Call:
      if (n[0] == 1) {
        // Calls are the one phone event that deliberately takes the screen.
        model_.call_active = true;
        copyPhoneText(model_.call_caller, update.text_a);
        if (!model_.phone_dnd && (model_.vibration_on || !model_.quiet_mode)) {
          alarm_.startCallAlert();
        }
        Serial.println(F("Incoming call."));
        return true;
      }
      if (model_.call_active) {
        endCall();
        return true;
      }
      return false;
    case PhoneUpdateType::Music:
      model_.music_state = static_cast<MusicState>(n[0]);
      music_base_position_ = static_cast<uint32_t>(n[1]);
      music_base_ms_ = millis();
      model_.music_duration_seconds = static_cast<uint32_t>(n[2]);
      copyPhoneText(model_.music_title, update.text_a);
      copyPhoneText(model_.music_artist, update.text_b);
      updateMusicPosition();
      return screen == WatchScreen::Music && ui_.isInside();
    case PhoneUpdateType::NextAlarm: {
      if (model_.next_alarm_utc == update.utc) {
        return false;
      }
      model_.next_alarm_utc = update.utc;
      persistPhoneAlarm();
      // Snoozed here and the phone's next alarm is now soon: that is the
      // phone's own snooze, so the watch rings with it instead.
      rtc_.updateModel(model_);
      const int64_t wait = static_cast<int64_t>(update.utc) -
                           (static_cast<int64_t>(model_.local_epoch) -
                            rtc_.utcOffset());
      if (alarm_.snoozed() && model_.time_valid && wait > 0 &&
          wait <= 60 * 60) {
        alarm_.cancelSnooze();
        Serial.println(F("Snooze taken over by the phone's alarm."));
      }
      return screen == WatchScreen::Clock ||
             (screen == WatchScreen::Alarms && ui_.isInside());
    }
    case PhoneUpdateType::AlarmStop:
      return alarm_.stopFromPhone(Serial);
    case PhoneUpdateType::Event: {
      const bool changed = model_.event_utc != update.utc ||
                           strcmp(model_.event_title, update.text_c) != 0;
      model_.event_utc = update.utc;
      copyPhoneText(model_.event_title, update.text_c);
      return changed && screen == WatchScreen::Clock;
    }
    case PhoneUpdateType::Sun: {
      const bool changed = model_.sunrise_minutes != n[0] ||
                           model_.sunset_minutes != n[1];
      model_.sunrise_minutes = static_cast<int16_t>(n[0]);
      model_.sunset_minutes = static_cast<int16_t>(n[1]);
      return changed && screen == WatchScreen::Clock;
    }
    case PhoneUpdateType::Phone:
      model_.phone_dnd = n[2] != 0;
      if (model_.phone_dnd) {
        alarm_.stopCallAlert();
      }
      return false;
    case PhoneUpdateType::Settings:
      if (settings_from_watch_) {
        // The phone echoes the watch's SETTINGS once it has them. Anything
        // else is its older copy (session start pushes it): a quiet switch
        // turned on here while the link was down came back off that way.
        if ((n[0] != 0) == model_.vibration_on &&
            (n[1] != 0) == model_.quiet_mode &&
            (n[2] < 0 || n[2] == model_.alert_tone)) {
          settings_from_watch_ = false;
        } else {
          sendSettings();
        }
        return false;
      }
      model_.vibration_on = n[0] != 0;
      model_.quiet_mode = n[1] != 0;
      if (n[2] >= 0) {
        model_.alert_tone = static_cast<uint8_t>(n[2]);
      }
      if (model_.quiet_mode && !model_.vibration_on) {
        alarm_.stopCallAlert();
      }
      persistSettings();  // writes flash only if something changed
      return screen == WatchScreen::Settings && ui_.isInside();
    case PhoneUpdateType::Buttons: {
      const uint8_t roles[WatchButtons::BUTTON_COUNT] = {
          static_cast<uint8_t>(n[0]), static_cast<uint8_t>(n[1]),
          static_cast<uint8_t>(n[2]), static_cast<uint8_t>(n[3])};
      if (buttons_.setLayout(roles)) {
        Serial.print(F("Button layout (TL TR BL BR):"));
        for (const uint8_t role : roles) {
          Serial.print(' ');
          Serial.print(role);
        }
        Serial.println();
        // A half-finished double press belongs to the old layout.
        home_press_armed_ = false;
        if (!config_.saveButtons(roles) && flash_.present()) {
          Serial.println(F("[WARN] Button layout not saved to flash."));
        }
        syncButtonCorners();
        return (screen == WatchScreen::Timer && ui_.isInside()) ||
               model_.call_active || model_.alarm_ringing ||
               model_.ota_screen == OtaScreen::Confirm;
      }
      return false;
    }
    case PhoneUpdateType::TonePreview:
      alarm_.notifyAlert(false, static_cast<uint8_t>(n[0]));
      return false;
    case PhoneUpdateType::LogBegin:
      log_transfer_.begin(static_cast<uint8_t>(n[0]), update.utc,
                          static_cast<uint16_t>(n[1]), !ota_.idle(), Serial);
      return false;
    case PhoneUpdateType::LogAbort:
      log_transfer_.abort(Serial);
      return false;
    case PhoneUpdateType::OtaBegin:
      log_transfer_.abort(Serial);  // the update owns the link now
      return ota_.handleBegin(static_cast<uint32_t>(n[0]), update.utc,
                              update.text_a,
                              model_.alarm_ringing || model_.call_active,
                              Serial);
    case PhoneUpdateType::OtaEnd:
      if (ota_.handleEnd(Serial)) {
        // The read-back takes several seconds: show why first. BLE stays
        // serviced through the wait hook / idle hook meanwhile.
        if (display_controller_.active()) {
          renderUi();
        }
        ota_.verify(Serial);
      }
      return true;
    case PhoneUpdateType::OtaAbort:
      return ota_.handleAbort(Serial);
    case PhoneUpdateType::OtaReportAck:
      ota_.acknowledgeBootReport(update.utc, Serial);
      return false;
    case PhoneUpdateType::FindWatch:
      alarm_.startFindAlert(Serial);
      return false;
    case PhoneUpdateType::Camera:
      model_.camera_state = static_cast<CameraState>(n[0]);
      model_.camera_number = static_cast<uint16_t>(n[1]);
      copyPhoneText(model_.camera_detail, update.text_a);
      camera_state_since_ms_ = millis();
      Serial.print(F("Camera: phone state "));
      Serial.println(n[0]);
      return screen == WatchScreen::Camera && ui_.isInside();
    case PhoneUpdateType::RequestStatus:
      if (!ota_.transferActive()) {
        sendStatus();
      }
      return false;
    case PhoneUpdateType::RequestHistory:
      if (ota_.transferActive()) {
        return false;
      }
      activity_.pollSteps();  // today's entry is the live count
      history_sending_ = true;
      history_next_ = 0;
      serviceHistory();
      return false;
    case PhoneUpdateType::StepsReset:
      activity_.resetSteps(Serial);
      return screen == WatchScreen::Clock ||
             (screen == WatchScreen::Activity && ui_.isInside());
    default:
      return false;
  }
}

// Draws a newly alerted notification over the current screen, and draws the
// screen underneath again once NOTIFICATION_PEEK_MS has passed.
void WatchApplication::serviceNotificationPeek() {
  if (peek_pending_) {
    peek_pending_ = false;
    if (display_controller_.active() && model_.notification_count > 0 &&
        !model_.call_active && !model_.alarm_ringing &&
        !ota_.screenShown()) {
      model_.notification_peek = true;
      renderUi();
      // Counted from when the refresh finished, so it is on screen for the
      // whole time.
      peek_since_ms_ = millis();
    }
    return;
  }
  if (model_.notification_peek &&
      millis() - peek_since_ms_ >= NOTIFICATION_PEEK_MS) {
    endNotificationPeek();
  }
}

// Plugging USB into a running watch: the nPM1100 probes the port first
// (BC1.2), and with the USB device already attached the host never sees
// it. So USB is detached whenever there is no USB power and attached once
// power has been present for USB_SETTLE_MS, as setup() does at boot. This
// looks at the level on every pass, so a missed or bouncing plug event
// cannot leave USB off.
void WatchApplication::serviceUsb() {
  const uint32_t now = millis();
  if (!power_.usbPowered()) {
    usb_power_seen_ = false;
    if (usb_started_) {
      Serial.end();
      usb_started_ = false;
    }
    return;
  }
  if (!usb_power_seen_) {
    usb_power_seen_ = true;
    usb_power_since_ms_ = now;
  }
  if (!usb_started_ && now - usb_power_since_ms_ >= USB_SETTLE_MS) {
    Serial.begin(115200);
    usb_started_ = true;
  }
}

// INT1 is latched: read (and so clear) the BMA400's interrupt status whenever
// the line is high, whether or not the wake event was seen, so it can never
// stay stuck high and stop further gestures.
void WatchApplication::serviceGestures(uint8_t wake_events) {
  if (!gestures_ready_) {
    return;
  }
  if ((wake_events & WATCH_WAKE_ACCELEROMETER) == 0 &&
      digitalRead(BoardPins::ACCEL_INT1) == LOW) {
    return;
  }
  uint16_t status = 0;
  if (!accelerometer_.readInterruptStatus(status)) {
    return;
  }

  if ((status & BMA400_ASSERTED_D_TAP_INT) != 0) {
    Serial.println(F("Gesture: double tap."));
    if (model_.notification_peek) {
      endNotificationPeek();
    } else if (model_.notification_count > 0 && !model_.call_active &&
               !model_.alarm_ringing && !ota_.screenShown() &&
               display_controller_.active()) {
      model_.notification_peek = true;
      renderUi();
      peek_since_ms_ = millis();
    }
  }
}

// Things that keep an app open past the timeout: the phone's camera is in
// use, the phone is ringing, or a full-screen overlay is up.
bool WatchApplication::screenTimeoutHeld() const {
  if (ui_.screen() == WatchScreen::Clock) {
    return true;  // nothing to go back from
  }
  if (ui_.screen() == WatchScreen::Camera && ui_.isInside() &&
      model_.camera_state != CameraState::Closed &&
      model_.camera_state != CameraState::Error) {
    return true;
  }
  if (model_.find_phone_active) {
    return true;
  }
  return model_.call_active || model_.alarm_ringing ||
         model_.notification_peek || ota_.screenShown();
}

// Back to the clock after SCREEN_TIMEOUT_MS without a button press.
void WatchApplication::serviceScreenTimeout() {
  if (screenTimeoutHeld() ||
      millis() - last_input_ms_ < SCREEN_TIMEOUT_MS) {
    return;
  }
  Serial.println(F("No buttons for 10 s: back to the clock."));
  ui_.showScreen(WatchScreen::Clock);
  if (display_controller_.active()) {
    renderUi();
  }
}

void WatchApplication::serviceFindPhone() {
  if (!model_.find_phone_active ||
      millis() - find_phone_since_ms_ < FIND_PHONE_RING_MS) {
    return;
  }
  model_.find_phone_active = false;
  Serial.println(F("Find phone: phone has stopped ringing by now."));
  if (display_controller_.active() && !model_.notification_peek &&
      ui_.screen() == WatchScreen::FindPhone && ui_.isInside()) {
    renderUi();
  }
}

void WatchApplication::serviceCameraTimeout() {
  uint32_t limit_ms = 0;
  if (model_.camera_state == CameraState::Opening) {
    limit_ms = CAMERA_OPEN_TIMEOUT_MS;
  } else if (model_.camera_state == CameraState::Countdown) {
    limit_ms = (static_cast<uint32_t>(model_.camera_number) + 6UL) * 1000UL;
  } else {
    return;
  }
  if (millis() - camera_state_since_ms_ < limit_ms) {
    return;
  }
  model_.camera_state = CameraState::Error;
  copyPhoneText(model_.camera_detail, "NO RESPONSE");
  last_input_ms_ = millis();
  Serial.println(F("Camera: phone did not respond."));
  if (display_controller_.active() && !model_.notification_peek &&
      ui_.screen() == WatchScreen::Camera && ui_.isInside()) {
    renderUi();
  }
}

// Returns whether a peek was showing.
bool WatchApplication::endNotificationPeek() {
  if (!model_.notification_peek) {
    return false;
  }
  model_.notification_peek = false;
  if (display_controller_.active()) {
    renderUi();
  }
  return true;
}

void WatchApplication::processPhoneUpdates() {
  bool should_render = false;
  PhoneUpdate update{};
  // Bounded by the inbound queue size; render once for the whole batch.
  for (uint8_t processed = 0;
       processed < WatchBle::INBOUND_CAPACITY && ble_.takeUpdate(update);
       ++processed) {
    should_render |= applyPhoneUpdate(update);
  }
  if (should_render && display_controller_.active()) {
    renderUi();
  }
}

void WatchApplication::parseCapturedCommand() {
  serial_line_[serial_line_length_] = '\0';
  if (serial_line_[0] == '@') {
    unsigned int year = 0;
    unsigned int month = 0;
    unsigned int day = 0;
    unsigned int hour = 0;
    unsigned int minute = 0;
    unsigned int second = 0;
    const bool parsed =
        sscanf(serial_line_ + 1, "%u-%u-%uT%u:%u:%u", &year, &month, &day,
               &hour, &minute, &second) == 6;
    const bool set = parsed &&
                     rtc_.setDateTime(
                         static_cast<uint16_t>(year),
                         static_cast<uint8_t>(month), static_cast<uint8_t>(day),
                         static_cast<uint8_t>(hour),
                         static_cast<uint8_t>(minute),
                         static_cast<uint8_t>(second));
    Serial.println(set ? F("[PASS] RTC updated")
                       : F("[FAIL] Use @YYYY-MM-DDTHH:MM:SS"));
    rtc_.print(Serial);
  } else if (serial_line_[0] == '!') {
    unsigned int hour = 0;
    unsigned int minute = 0;
    rtc_.updateModel(model_);
    if (sscanf(serial_line_ + 1, "%u:%u", &hour, &minute) == 2 && hour < 24 &&
        minute < 60 && model_.time_valid) {
      // A test alarm: stands in for the phone's next alarm until the phone
      // sends its own. The next HH:MM, today or tomorrow, in local time.
      const uint32_t now = model_.local_epoch;
      uint32_t local = now - now % 86400UL + hour * 3600UL + minute * 60UL;
      if (local <= now) {
        local += 86400UL;
      }
      model_.next_alarm_utc =
          static_cast<uint32_t>(static_cast<int64_t>(local) - rtc_.utcOffset());
      persistPhoneAlarm();
      Serial.println(F("[PASS] Test alarm set (the phone's next alarm replaces it)"));
    } else {
      Serial.println(F("[FAIL] Use !HH:MM (needs the clock set)"));
    }
  }
}

void WatchApplication::handleSerialByte(char value) {
  if (!serial_capture_ && (value == '@' || value == '!')) {
    serial_capture_ = true;
    serial_line_length_ = 0;
    serial_line_[serial_line_length_++] = value;
    return;
  }
  if (!serial_capture_) {
    handleCommand(value);
    return;
  }
  if (value == '\r' || value == '\n') {
    parseCapturedCommand();
    serial_capture_ = false;
    serial_line_length_ = 0;
    return;
  }
  if (serial_line_length_ < sizeof(serial_line_) - 1) {
    serial_line_[serial_line_length_++] = value;
  }
}

void WatchApplication::handleCommand(char command) {
  switch (command) {
    case 'a': case 'A': diagnostics_.runAll(Serial); break;
    case 's': case 'S': diagnostics_.printSensors(Serial); break;
    case 'i': case 'I': i2c_.scan(Serial); break;
    case 'g': case 'G': diagnostics_.printGpio(Serial); break;
    case 'v': case 'V': runVibrationTest(); break;
    case 'b': case 'B': runBuzzerTest(); break;
    case 'e': case 'E': diagnostics_.probeDisplay(Serial); break;
    case 'x': case 'X': diagnostics_.armDisplay(Serial); break;
    case 'd': case 'D':
      diagnostics_.runDisplayTest(ET011TJ1Pattern::Diagnostic, Serial);
      break;
    case 'w': case 'W':
      diagnostics_.runDisplayTest(ET011TJ1Pattern::White, Serial);
      break;
    case 'k': case 'K':
      diagnostics_.runDisplayTest(ET011TJ1Pattern::Black, Serial);
      break;
    case 'l': case 'L': toggleDisplayLight(); break;
    case 'u': renderUi(); break;
    case 'y': case 'Y':
      display_controller_.setKwMode(!display_controller_.kwMode());
      Serial.println(display_controller_.kwMode()
                         ? F("Quick 1-bpp display update: ON")
                         : F("Quick 1-bpp display update: OFF (GC fast)"));
      renderUi();
      break;
    case 'U':
      updateUiSensors();
      display_controller_.renderFull(Serial);
      break;
    // Exactly what the buttons do (pop-ups, timeout, double presses).
    case '[': handleButton(2, millis()); break;
    case ']': handleButton(1, millis()); break;
    case 'm': case 'M': handleButton(0, millis()); break;
    case 'o': case 'O': handleButton(3, millis()); break;
    case 'j': case 'J': rtc_.print(Serial); break;
    case 'r': case 'R':
      applyUiAction(WatchUiAction::BluetoothToggle);
      break;
    case '%':
      // Deliberate hang: checks that the watchdog resets the watch and that
      // the hang monitor reports this loop on the next boot.
      Serial.println(F("Hanging on purpose; the watchdog resets in 20 s."));
      Serial.flush();
      for (;;) {
      }
    case 'q': case 'Q': printStorageStatus(); break;
    case 't': case 'T':
      preview_tone_ = static_cast<uint8_t>(
          preview_tone_ % WatchAlarm::TONE_COUNT + 1);
      Serial.print(F("Alert tone "));
      Serial.println(preview_tone_);
      alarm_.notifyAlert(false, preview_tone_);
      break;
    case 'p': case 'P':
      forgetPhone();
      if (ble_.secure()) {
        restartBluetooth();
      }
      break;
    case 'f': case 'F': enterDfu(); break;
    case 'z': case 'Z':
      power_.printStatus(Serial, ble_.ready(), sleepBusy());
      Serial.print(F("Next loop deadline in ms: "));
      Serial.println(sleepBudgetMs());
      Serial.print(F("Advertising: "));
      Serial.println(!ble_.ready() ? F("radio off")
                                   : ble_.connected()
                                         ? F("connected")
                                         : ble_.advertisingFast()
                                               ? F("fast (100 ms)")
                                               : F("slow (1 s)"));
      Serial.print(F("MAX17048 forced hibernate: "));
      Serial.println(fuel_gauge_.hibernating() ? F("yes") : F("no"));
      break;
    case '0': setDeepSleepMode(DeepSleepMode::Off); break;
    case '1': setDeepSleepMode(DeepSleepMode::RadioOffOnly); break;
    case '2': setDeepSleepMode(DeepSleepMode::Always); break;
    case 'n': case 'N': {
      // Shows the next sample notification as a pop-up (no phone needed).
      static constexpr const char* SAMPLES[][3] = {
          {"Messages", "Alexandra Montgomery-Smith",
           "Running about ten minutes late, save me a seat please!"},
          {"Gmail", "Your order has shipped", "Arriving Thursday"},
          {"Calendar", "", "Team stand-up in 10 minutes, room 4.02"},
          {"WhatsApp", "Mum", "ok"},
      };
      static uint8_t sample = 0;
      const char* const* chosen = SAMPLES[sample];
      sample = static_cast<uint8_t>((sample + 1) % 4);
      storeNotification(0, chosen[0], chosen[1], chosen[2]);
      peek_pending_ = true;
      Serial.print(F("Sample notification: "));
      Serial.println(chosen[0]);
      break;
    }
    case 'c':
      power_log_.dump(Serial);
      break;
    case 'C':
      // Twice within 3 s: erasing the log is not undoable.
      if (power_log_clear_armed_ms_ != 0 &&
          millis() - power_log_clear_armed_ms_ <= 3000) {
        power_log_clear_armed_ms_ = 0;
        power_log_.clear(Serial);
        writePowerLog(PowerLogRecord::TYPE_BOOT);
      } else {
        power_log_clear_armed_ms_ = millis();
        Serial.println(F("Send C again within 3 s to erase the power log."));
      }
      break;
    case '*':
      climate_log_.dump(Serial);
      break;
    case '#':
      if (climate_log_clear_armed_ms_ != 0 &&
          millis() - climate_log_clear_armed_ms_ <= 3000) {
        climate_log_clear_armed_ms_ = 0;
        climate_log_.clear(Serial);
      } else {
        climate_log_clear_armed_ms_ = millis();
        Serial.println(F("Send # again within 3 s to erase the climate log."));
      }
      break;
    case 'h': case 'H': case '?': printHelp(); break;
    case '\r': case '\n': case ' ': case '\t': break;
    default:
      Serial.print(F("Unknown command '"));
      Serial.print(command);
      Serial.println(F("'. Press h for help."));
      break;
  }
}

void WatchApplication::handleButton(size_t index, uint32_t at_ms) {
  Serial.print(F("Button "));
  Serial.print(index + 1);
  Serial.println(F(" press"));
  last_input_ms_ = at_ms;
  // Only two home presses in a row on the clock face count as a double press.
  const bool second_home_press =
      index == 0 && home_press_armed_ &&
      at_ms - home_press_ms_ <= DOUBLE_PRESS_MS;
  home_press_armed_ = false;
  if (alarm_.stopFindAlert()) {
    Serial.println(F("Find my watch: stopped by button."));
    return;
  }
  // Ringing comes first: its screen covers everything else. Alarm: home
  // stops, select snoozes, the others do nothing (no stopping it by
  // accident). Timer: any button stops it.
  if (model_.alarm_ringing) {
    // The phone's alarm: the same press stops or snoozes it on the phone.
    const bool phone_alarm = !model_.timer_ringing;
    if (model_.timer_ringing || index == 0) {
      alarm_.dismiss(Serial);
      if (phone_alarm) {
        ble_.send("ALARM|DISMISS");
      }
    } else if (index == 3) {
      alarm_.snooze(Serial);
      ble_.send("ALARM|SNOOZE");
    } else {
      return;
    }
    endNotificationPeek();
    renderUi();
    return;
  }
  // Any button just closes a notification that is being shown briefly.
  if (endNotificationPeek()) {
    return;
  }
  if (model_.call_active) {
    if (handleCallButton(index == 3, index == 0)) {
      renderUi();
    }
    return;
  }
  if (ota_.screenShown()) {
    // Select accepts and back declines the update prompt; nothing else is
    // navigable while the update overlay is up.
    if (ota_.handleButton(index == 3, index == 0, Serial)) {
      renderUi();
    }
    return;
  }
  if (index == 0 && ui_.screen() == WatchScreen::Clock) {
    // Home does nothing on the clock face, so nothing is redrawn: a refresh
    // would block the buttons for most of the double-press window.
    if (second_home_press) {
      toggleDisplayLight();
    } else {
      home_press_armed_ = true;
      home_press_ms_ = at_ms;
    }
    return;
  }
  if (index == 0 && ui_.screen() == WatchScreen::FindPhone && ui_.isInside() &&
      model_.find_phone_active) {
    applyUiAction(WatchUiAction::FindPhoneToggle);  // leaving stops the ring
  }
  if (index == 0 && ui_.screen() == WatchScreen::Camera && ui_.isInside() &&
      model_.camera_state != CameraState::Closed) {
    ble_.send("CAMERA|CLOSE");  // leaving closes the phone's camera too
    model_.camera_state = CameraState::Closed;
  }
  switch (index) {
    case 0: ui_.home(); break;
    case 1: applyUiAction(ui_.next(model_)); break;
    case 2: applyUiAction(ui_.previous(model_)); break;
    case 3: applyUiSelection(); break;
    default: return;
  }
  renderUi();
}

void WatchApplication::pollButtons() {
  // Handle everything queued (presses made during a refresh too), then draw
  // once: a burst of Next presses costs one refresh, not one each.
  WatchButtonEvent event{};
  defer_render_ = true;
  while (buttons_.poll(event)) {
    handleButton(event.button_index, event.at_ms);
  }
  defer_render_ = false;
  if (render_pending_) {
    render_pending_ = false;
    renderUi();
  }
}

extern "C" void SystemClock_Config(void);
extern "C" void configIPClock(void);

// The system clock should be the 64 MHz PLL. Starts on battery after a
// Bluetooth install ran about 5x slow and never recovered until USB was
// plugged in; if the clock set-up did not take, do it again (the same
// repair WatchPower makes after Stop). Returns whether it had to.
bool WatchApplication::ensureSystemClock() {
  if (LL_RCC_GetSysClkSource() == LL_RCC_SYS_CLKSOURCE_STATUS_PLL) {
    return false;
  }
  configIPClock();
  SystemClock_Config();
  ++clock_repairs_;
  return true;
}

void WatchApplication::setup() {
  // What the clock was when the application started (boot record).
  boot_clock_source_ = static_cast<uint8_t>(LL_RCC_GetSysClkSource() >>
                                            RCC_CFGR_SWS_Pos);
  boot_clock_mhz_ = static_cast<uint8_t>(HAL_RCC_GetSysClockFreq() / 1000000UL);
  ensureSystemClock();
  configureGpio();
  watchdog_.begin();
  WatchWatchdog::bootStage(1);
  // Take the external flash pins early (the bootloader leaves them analog)
  // so its chip select is never left floating; reported further down.
  flash_.begin();
  instance_ = this;
  display_.setWaitHook(displayWaitHook);
  display_.setIdleBusPins(BoardPins::DISPLAY_SCK, BoardPins::DISPLAY_MOSI);
  display_.setUnusedMisoPin(BoardPins::DISPLAY_DUMMY_MISO);
  display_.setMisoHook(misoHook);
  WatchPower::setButtonEdgeHook(WatchButtons::onEdge);
  i2c_.begin();
  WatchWatchdog::bootStage(2);

  // USB only with USB power present (the VDDUSB monitor, set up properly by
  // WatchPower later): started with no supply, the USB core can raise
  // interrupts nonstop, which starves the lowest-priority SysTick so
  // delay() never returns. serviceUsb() starts it when a cable appears.
  // The monitor's output takes a while to settle after it is switched on:
  // poll for a few ms before concluding there is no USB power.
  PWR->CR2 |= PWR_CR2_PVME1;
  bool usb_power = false;
  for (uint8_t i = 0; i < 50 && !usb_power; ++i) {
    delayMicroseconds(100);
    usb_power = (PWR->SR2 & PWR_SR2_PVMO1) == 0;
  }
  if (usb_power) {
    // Let the nPM1100 finish port detection before attaching the console.
    delay(750);
    Serial.begin(115200);
    usb_started_ = true;
    const uint32_t console_started = millis();
    while (!Serial && millis() - console_started < 3000) {
      delay(10);
    }
  }
  WatchWatchdog::bootStage(3);

  printBanner();
  rtc_.begin(Serial);
  WatchWatchdog::bootStage(4);
  WatchWatchdog::feed();
  // External flash: non-destructive probe, then settings/bond/steps and any
  // firmware-update result. Everything below works without it (RAM only).
  flash_.printStatus(Serial);
  config_.begin(flash_, Serial);
  loadStoredSettings();
  ota_.begin(Serial);
  ota_.setIdleHook(backgroundHook);
  ble_.setOtaDataHandler(otaDataThunk);
  WatchWatchdog::feed();
  WatchWatchdog::bootStage(5);
  diagnostics_.runAll(Serial);
  WatchWatchdog::feed();
  WatchWatchdog::bootStage(6);
  activity_.begin(Serial);
  WatchWatchdog::bootStage(7);
  gestures_ready_ = accelerometer_.configureGestures();
  WatchWatchdog::bootStage(8);
  Serial.println(gestures_ready_ ? F("Gestures: double tap.")
                                 : F("[WARN] Gestures unavailable."));
  alarm_.begin();
  power_.begin(rtc_, watchdog_.resetByWatchdog(), Serial);
  power_.setWakeVeto(sleepVeto);
  uint8_t stored_sleep_mode = 0;
  // Safe mode (a crash loop on battery) keeps the default deep sleep
  // setting: setting 2 is experimental.
  if (!watchdog_.safeMode() && config_.loadPowerMode(stored_sleep_mode)) {
    power_.setMode(static_cast<DeepSleepMode>(stored_sleep_mode));
  }
  WatchWatchdog::bootStage(9);
  // Safe mode leaves the logs closed: their start-up scan is where the
  // crash loop of 2026-12-01 hung (cause not found).
  if (!watchdog_.safeMode()) {
    power_log_.begin(flash_, Serial);
    climate_log_.begin(flash_, Serial);
    writePowerLog(PowerLogRecord::TYPE_BOOT);
  }
  printHelp();
  updateUiSensors();
  WatchWatchdog::feed();
  WatchWatchdog::bootStage(10);
  display_controller_.begin(Serial);
  WatchWatchdog::bootStage(11);
  restoreBluetooth();
  WatchWatchdog::bootStage(WatchWatchdog::BOOT_STAGE_DONE);
}

void WatchApplication::loop() {
  WatchWatchdog::feed();
  if (ensureSystemClock()) {
    Serial.println(F("[WARN] System clock was not the PLL; set it up again."));
  }
  watchdog_.service();
  if (i2c_.recoverIfStormed()) {
    Serial.println(F("[WARN] I2C interrupt storm broken; bus restarted."));
  }
  const uint8_t wake_events = power_.takeEvents();

  while (Serial.available() > 0) {
    // Someone is at the console: stay in USB-safe Sleep mode for a while
    // whatever the VDDUSB detection says.
    power_.noteActivity(WatchPower::CONSOLE_HOLD_MS);
    handleSerialByte(static_cast<char>(Serial.read()));
  }
  ble_.poll();
  ble_.serviceAdvertising();
  model_.bluetooth_enabled = ble_.ready();
  model_.bluetooth_connected = ble_.connected();
  servicePhoneLink();
  processPhoneUpdates();
  serviceNotificationPeek();
  serviceFindPhone();
  serviceCameraTimeout();
  serviceScreenTimeout();
  log_transfer_.service(Serial);
  serviceBleTransport();
  if (ble_.takeBondChange()) {
    // A phone has just paired: keep its key (flash work stays out of the
    // BLE callback that reported it).
    model_.phone_bonded = true;
    Serial.println(F("Phone paired; storing the link key."));
    if (!config_.saveBond(ble_.bond())) {
      Serial.println(F("[WARN] Link key not saved; it is lost at reset."));
    }
  }
  if (ota_.service(Serial) && display_controller_.active()) {
    renderUi();
  }
  if (ota_.rebootDue()) {
    rebootForUpdate();
  }
  if (alarm_.service(Serial) && display_controller_.active()) {
    renderUi();
  }
  if (alarm_.takeAlarmRung()) {
    persistPhoneAlarm();  // a reset must not ring it again
  }
  if (rtc_.serviceTransition()) {
    Serial.println(F("UTC offset change (daylight saving) applied."));
    if (display_controller_.active()) {
      renderUi();
    }
  }
  if (model_.time_valid) {
    // Rolls the step history at local midnight.
    activity_.serviceDay(model_.local_epoch / 86400UL, rtc_.timeTrusted(),
                         Serial);
  }
  activity_.serviceStorage(Serial);
  serviceGestures(wake_events);
  // The clock face shows a charging bolt while USB power is present.
  const bool charging = power_.usbPowered();
  if (charging != model_.charging) {
    model_.charging = charging;
    if (phone_session_ && !ota_.transferActive()) {
      sendStatus();  // the app shows Charging / On battery
    }
    if (display_controller_.active() && ui_.screen() == WatchScreen::Clock) {
      renderUi();
    }
  }
  serviceUsb();
  if ((wake_events & WATCH_WAKE_BATTERY) != 0) {
    if (diagnostics_.fuelGaugeReady()) {
      fuel_gauge_.clearAlert();
    }
    updateUiSensors();
  }
  if ((wake_events & WATCH_WAKE_BUTTON) != 0 || buttons_.needsService()) {
    pollButtons();
    if (buttons_.needsService()) {
      // A button really is down (the display SPI borrowing PB4 also raises
      // the button interrupt, with nothing pressed). Full clocks for a while
      // after any press: snappy follow-up presses, and a way to get the USB
      // console up if VDDUSB detection ever fails.
      power_.noteActivity(WatchPower::BUTTON_HOLD_MS);
      display_light_since_ms_ = millis();
    }
  }
  serviceDisplayLight();
  servicePowerLog();
  if (display_controller_.active() && ui_.screen() == WatchScreen::Clock) {
    // The alarm service refreshes the time at most every 100 ms; a pass just
    // before a minute boundary would leave the face a wake late.
    rtc_.updateModel(model_);
  }
  if (display_controller_.clockMinuteChanged()) {
    renderUi();
  }
  // Send anything queued by button handling or alarms before sleeping.
  ble_.flush();

  // Sleep until the next deadline or interrupt. WatchPower chooses Stop 2 or
  // plain Sleep mode from the radio state and the busy flags.
  const uint32_t budget_ms = sleepBudgetMs();
  power_.sleep(budget_ms, ble_.ready(), sleepBusy());
}
