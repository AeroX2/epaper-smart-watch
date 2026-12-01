#pragma once

#include <Arduino.h>

#include "watch_ui.h"

class WatchRtc;

class WatchAlarm {
 public:
  WatchAlarm(WatchRtc& rtc, WatchUi& ui, WatchUiModel& model);

  void begin();
  void timerChanged();
  bool service(Print& out);

  void dismiss(Print& out);
  void snooze(Print& out);
  // The phone's alarm ended on the phone (ALARM_STOP): stop ringing, and do
  // not start for the phone alarm for a minute (the phone may have rung a
  // little before the watch). A pending snooze stays.
  bool stopFromPhone(Print& out);
  // The phone took over a snooze (its next alarm is the snoozed one): the
  // watch's own five-minute snooze is not needed.
  bool snoozed() const { return snooze_until_utc_ != 0; }
  void cancelSnooze() { snooze_until_utc_ = 0; }
  bool needsFastService() const;
  // Milliseconds until the next thing service() has to act on: timer expiry,
  // snooze end, the phone's alarm, or local midnight. UINT32_MAX if nothing
  // is scheduled.
  uint32_t msUntilNextEvent(uint32_t now);

  // The phone's alarm (model.next_alarm_utc) rings once. rungAlarm() is the
  // next_alarm_utc it last rang for (or skipped because the watch reached it
  // too late), stored so a reset does not ring it again; takeAlarmRung() is
  // true once after it changed.
  void setRungAlarm(uint32_t utc) { rung_alarm_utc_ = utc; }
  uint32_t rungAlarm() const { return rung_alarm_utc_; }
  bool takeAlarmRung();

  // Actuator "off" states that draw nothing: the motor gate as a plain GPIO
  // low with its PWM timer released, and the piezo gate low with the tone
  // timer paused (noTone() alone can leave the gate high mid-cycle, holding
  // the piezo's bleed resistor across the supply).
  static void vibrationOff();
  static void buzzerOff();

  // Incoming-call ring pattern (caller decides whether quiet mode allows it).
  void startCallAlert();
  void stopCallAlert();
  // Find-my-watch: vibrate and buzz regardless of settings for ~10 s.
  void startFindAlert(Print& out);
  bool stopFindAlert();

  // A vibration pattern: steps of (motor drive 0-255, milliseconds), ended
  // by a step of 0 ms.
  struct HapticStep {
    uint8_t strength;
    uint16_t ms;
  };

  // Notification alert: a double buzz and/or alert tone 1-5
  // (0 = no tone). The caller applies the vibration/quiet settings. Ignored
  // while an alarm, find-my-watch or call alert owns the actuators, and cut
  // short if one of those starts.
  static constexpr uint8_t TONE_COUNT = 5;
  void notifyAlert(bool vibrate, uint8_t tone);
  // Advances the actuator timing only (pulse ends, tone notes, alert
  // patterns). Safe to call from the display wait hook: it never renders,
  // touches BLE or changes alarm state.
  void serviceOutput();

 private:
  // Rings over whatever is on screen (WatchUi draws the ringing screen).
  bool start(const __FlashStringHelper* reason, bool timer, Print& out);
  void stopOutput();
  int64_t utcNow();
  void startNote();
  void startHaptic(const HapticStep* pattern);
  void hapticOff();

  WatchRtc& rtc_;
  WatchUi& ui_;
  WatchUiModel& model_;

  uint32_t timer_last_tick_ = 0;
  // The running timer is redrawn every TIMER_REDRAW_SECONDS while its
  // screen is showing; an e-paper update is too slow to do every second.
  static constexpr uint32_t TIMER_REDRAW_SECONDS = 3;
  uint32_t timer_drawn_step_ = 0;
  uint32_t alarm_feedback_at_ = 0;
  uint32_t actuator_off_at_ = 0;
  // Phone alarm: the watch rings only if it gets there at most this late
  // (it was off, or the time is stale), and once per alarm time.
  static constexpr uint32_t ALARM_LATE_LIMIT_S = 10UL * 60UL;
  uint32_t pending_alarm_utc_ = 0;
  uint32_t rung_alarm_utc_ = 0;
  bool alarm_rung_changed_ = false;
  static constexpr uint32_t PHONE_STOP_HOLD_MS = 60000;
  // How early a phone alarm can ring before its alarm time (Sleep as
  // Android's smart wake-up window goes up to 90 minutes).
  static constexpr uint32_t PHONE_EARLY_S = 90UL * 60UL;
  uint32_t phone_stop_ms_ = 0;  // last ALARM_STOP, 0 = none
  uint32_t next_clock_service_at_ = 0;
  // UTC, so a time zone or daylight-saving change during a snooze does not
  // move it.
  int64_t snooze_until_utc_ = 0;
  bool call_alert_ = false;
  bool find_alert_ = false;
  uint32_t find_alert_started_ = 0;
  uint32_t call_alert_started_ = 0;

  // Notification tone being played: index into the note table, 0xFF = none.
  uint8_t tone_sequence_ = 0xFF;
  uint8_t tone_note_ = 0;
  uint32_t tone_note_until_ = 0;

  // Vibration pattern being played (nullptr = none), runs alongside a tone.
  const HapticStep* haptic_ = nullptr;
  uint32_t haptic_step_until_ = 0;

  // An alarm or timer nobody answers stops by itself.
  static constexpr uint32_t RING_MAX_MS = 5UL * 60UL * 1000UL;
  uint32_t ring_started_ms_ = 0;
  static constexpr uint32_t FIND_ALERT_MS = 10000;
  static constexpr uint32_t CALL_ALERT_MAX_MS = 60000;
  bool alerting() const;
};
