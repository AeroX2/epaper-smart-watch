// Scenario tests: what the phone asks of the watch, driven through the
// protocol messages of PROTOCOL.md and real button presses.

#include "scenario.h"

using scenario::restarted;

namespace {

bool acked(const std::string& reply) { return reply.rfind("ACK|", 0) == 0; }

std::string number(uint32_t value) { return std::to_string(value); }

bool onClockFace(const Watch& watch) {
  return watch.app->ui_.screen() == WatchScreen::Clock &&
         (watch.view() == 0x00 || watch.view() == 0x80);
}

// View codes of WatchUi::view().
constexpr uint16_t VIEW_CALL = 0x100;
constexpr uint16_t VIEW_PEEK = 0x102;
constexpr uint16_t VIEW_ALARM = 0x104;
constexpr uint16_t VIEW_TIMER_DONE = 0x105;

// ---- Calls -----------------------------------------------------------------

// A call takes the screen over an open app, stays past the screen timeout,
// and CALL|END gives the screen back.
SCENARIO(callScreen, "call-screen-holds-and-ends") {
  Watch watch;
  watch.connectPhone();
  watch.openApp(WatchScreen::Timer);
  CHECK(acked(watch.phoneSend("CALL|RING|Alice Example")));
  CHECK(watch.app->model_.call_active);
  CHECK(watch.view() == VIEW_CALL);
  CHECK(std::string(watch.app->model_.call_caller) == "Alice Example");
  watch.run(15000);  // well past the 10 s screen timeout
  CHECK(watch.app->model_.call_active);
  CHECK(watch.view() == VIEW_CALL);
  CHECK(watch.app->ui_.screen() == WatchScreen::Timer);  // still underneath
  CHECK(acked(watch.phoneSend("CALL|END|")));
  CHECK(!watch.app->model_.call_active);
  CHECK(watch.view() != VIEW_CALL);
  CHECK(Watch::phoneGot("CALL_REJECT") == 0);
  // With nothing pressed since, the app underneath times out to the clock.
  watch.run(11000);
  CHECK(onClockFace(watch));
}

// Select rejects the call on the phone; home only hides it on the watch.
SCENARIO(callButtons, "call-reject-and-hide") {
  Watch watch;
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("CALL|RING|Bob")));
  CHECK(watch.view() == VIEW_CALL);
  watch.press(Watch::NEXT);  // only silences the watch
  CHECK(watch.app->model_.call_active);
  watch.press(Watch::SELECT);
  CHECK(!watch.app->model_.call_active);
  CHECK(watch.runUntil([] { return Watch::phoneGot("CALL_REJECT") == 1; },
                       1000));
  CHECK(onClockFace(watch));

  CHECK(acked(watch.phoneSend("CALL|RING|Carol")));
  CHECK(watch.app->model_.call_active);
  watch.press(Watch::HOME);
  CHECK(!watch.app->model_.call_active);
  watch.run(1000);
  CHECK(Watch::phoneGot("CALL_REJECT") == 1);  // no second reject
  CHECK(onClockFace(watch));
}

// The link drops while the watch shows a call: the call screen goes.
SCENARIO(callLinkDrop, "call-ends-when-link-drops") {
  Watch watch;
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("CALL|RING|Dan")));
  CHECK(watch.view() == VIEW_CALL);
  sim::phoneDisconnect();
  watch.run(1000);
  CHECK(!watch.app->model_.call_active);
  CHECK(onClockFace(watch));
}

// ---- Phone alarm -----------------------------------------------------------

// Runs until the alarm rings; true if it started within 2 s of alarm_utc.
bool ringsOnTime(Watch& watch, uint32_t alarm_utc) {
  const uint32_t now = watch.utcNow();
  if (now + 3 < alarm_utc) {
    watch.run((alarm_utc - now - 3) * 1000);
  }
  if (watch.app->model_.alarm_ringing) {
    return false;  // early
  }
  if (!watch.runUntil([&] { return watch.app->model_.alarm_ringing; },
                      6000)) {
    return false;
  }
  return watch.utcNow() >= alarm_utc && watch.utcNow() <= alarm_utc + 2;
}

// The phone's next alarm rings at its time; only home stops it, and the
// phone is told.
SCENARIO(alarmDismiss, "phone-alarm-rings-and-dismisses") {
  Watch watch;
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 90;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  CHECK(watch.app->model_.next_alarm_utc == alarm_utc);
  CHECK(ringsOnTime(watch, alarm_utc));
  CHECK(!watch.app->model_.timer_ringing);
  CHECK(watch.view() == VIEW_ALARM);
  watch.press(Watch::NEXT);
  watch.press(Watch::PREVIOUS);
  CHECK(watch.app->model_.alarm_ringing);  // not stopped by accident
  watch.press(Watch::HOME);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(watch.runUntil([] { return Watch::phoneGot("ALARM|DISMISS") == 1; },
                       1000));
  CHECK(Watch::phoneGot("ALARM|SNOOZE") == 0);
  CHECK(onClockFace(watch));
  // Once per alarm time, also when the phone announces it again.
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  watch.run(180000);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(Watch::phoneGot("ALARM|") == 1);
}

// Select snoozes: the phone is told, and the watch rings again 5 min later.
SCENARIO(alarmSnooze, "phone-alarm-snooze") {
  Watch watch;
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 30;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  CHECK(ringsOnTime(watch, alarm_utc));
  watch.press(Watch::SELECT);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(watch.runUntil([] { return Watch::phoneGot("ALARM|SNOOZE") == 1; },
                       1000));
  const uint32_t snoozed_utc = watch.utcNow();
  CHECK(ringsOnTime(watch, snoozed_utc + 300));
  CHECK(watch.view() == VIEW_ALARM);
  watch.press(Watch::HOME);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(watch.runUntil([] { return Watch::phoneGot("ALARM|DISMISS") == 1; },
                       1000));
}

// After a snooze on the watch the phone announces its own snoozed alarm:
// the watch rings with that one, once, and not for its own snooze as well.
SCENARIO(alarmSnoozeTakenOver, "phone-alarm-snooze-taken-over-by-phone") {
  Watch watch;
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 30;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  CHECK(ringsOnTime(watch, alarm_utc));
  watch.press(Watch::SELECT);
  CHECK(watch.app->alarm_.snoozed());
  // The phone snoozes for 10 minutes, not the watch's 5.
  const uint32_t phone_snooze_utc = watch.utcNow() + 600;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(phone_snooze_utc))));
  CHECK(!watch.app->alarm_.snoozed());
  CHECK(ringsOnTime(watch, phone_snooze_utc));
  watch.press(Watch::HOME);
  watch.run(400000);
  CHECK(!watch.app->model_.alarm_ringing);
}

// The alarm stopped on the phone stops the watch.
SCENARIO(alarmStoppedOnPhone, "phone-alarm-stopped-on-phone") {
  Watch watch;
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 30;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  CHECK(ringsOnTime(watch, alarm_utc));
  CHECK(acked(watch.phoneSend("ALARM_STOP")));
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(onClockFace(watch));
  CHECK(Watch::phoneGot("ALARM|") == 0);
  watch.run(120000);
  CHECK(!watch.app->model_.alarm_ringing);
}

// Snoozed on the phone (Sleep as Android): the phone's snoozed alarm can
// reach the watch before ALARM_STOP. The stop ends this ring only; the
// watch still rings with the phone when the snooze is over.
SCENARIO(alarmSnoozedOnPhone, "phone-alarm-snoozed-on-phone") {
  Watch watch;
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 30;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  CHECK(ringsOnTime(watch, alarm_utc));
  const uint32_t phone_snooze_utc = watch.utcNow() + 600;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(phone_snooze_utc))));
  CHECK(acked(watch.phoneSend("ALARM_STOP")));
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(ringsOnTime(watch, phone_snooze_utc));
  CHECK(acked(watch.phoneSend("ALARM_STOP")));
  CHECK(!watch.app->model_.alarm_ringing);
  watch.run(120000);
  CHECK(!watch.app->model_.alarm_ringing);
}

// With deep sleep allowed while connected the watch is in Stop 2 right up
// to the alarm, and still rings on time.
SCENARIO(alarmFromStop, "phone-alarm-rings-out-of-deep-sleep") {
  Watch watch(DeepSleepMode::Always);
  watch.run(61000);
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 600;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  const uint64_t stop_before = sim::stop_us;
  CHECK(ringsOnTime(watch, alarm_utc));
  CHECK(sim::stop_us - stop_before > 550000000ULL);
}

// The alarm is kept in flash: it rings with the phone away and after a
// reset, and a reset after it rang does not ring it again.
SCENARIO(alarmSurvivesReset, "phone-alarm-survives-reset") {
  Watch watch;
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 120;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  sim::phoneDisconnect();
  watch.run(20000);
  watch.reboot();
  CHECK(watch.app->model_.next_alarm_utc == alarm_utc);
  CHECK(ringsOnTime(watch, alarm_utc));
  watch.press(Watch::HOME);
  CHECK(!watch.app->model_.alarm_ringing);
  watch.run(5000);
  watch.reboot();
  watch.run(60000);
  CHECK(!watch.app->model_.alarm_ringing);
}

// ---- Timer -----------------------------------------------------------------

// The countdown timer reaches zero and rings; any button stops it, and the
// phone hears nothing about it.
SCENARIO(timerRings, "timer-counts-down-and-rings") {
  Watch watch;
  watch.connectPhone();
  watch.openApp(WatchScreen::Timer);
  CHECK(watch.app->model_.timer_remaining_seconds == 300);
  for (int presses = 0; presses < 4; ++presses) {
    watch.press(Watch::PREVIOUS);
  }
  CHECK(watch.app->model_.timer_remaining_seconds == 60);
  watch.press(Watch::SELECT);
  CHECK(watch.app->model_.timer_running);
  const uint32_t started_ms = millis();
  watch.run(55000);
  CHECK(watch.app->model_.timer_running);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(watch.runUntil([&] { return watch.app->model_.alarm_ringing; },
                       8000));
  CHECK(millis() - started_ms >= 59000 && millis() - started_ms <= 62000);
  CHECK(watch.app->model_.timer_ringing);
  CHECK(!watch.app->model_.timer_running);
  CHECK(watch.view() == VIEW_TIMER_DONE);
  watch.press(Watch::NEXT);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(!watch.app->model_.timer_ringing);
  watch.run(1000);
  CHECK(Watch::phoneGot("ALARM|") == 0);
}

// ---- Alarm over a notification --------------------------------------------

// An alarm starts while a notification is popped up: the alarm takes the
// screen, and stopping it leaves the clock, not a stale pop-up.
SCENARIO(alarmOverPeek, "alarm-over-notification-peek") {
  Watch watch;
  watch.connectPhone();
  const uint32_t alarm_utc = watch.utcNow() + 20;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(alarm_utc))));
  watch.run((alarm_utc - watch.utcNow() - 2) * 1000);
  CHECK(acked(watch.phoneSend("NOTIFY|7|Messages|Alice|On my way|1")));
  CHECK(watch.runUntil([&] { return watch.app->model_.notification_peek; },
                       2000));
  CHECK(watch.view() == VIEW_PEEK);
  CHECK(watch.runUntil([&] { return watch.app->model_.alarm_ringing; },
                       6000));
  CHECK(watch.view() == VIEW_ALARM);
  watch.press(Watch::HOME);
  CHECK(!watch.app->model_.alarm_ringing);
  CHECK(!watch.app->model_.notification_peek);
  CHECK(onClockFace(watch));
  CHECK(watch.app->model_.notification_count == 1);
  // A notification that arrives while the alarm rings does not pop up
  // afterwards either.
  const uint32_t second_utc = watch.utcNow() + 15;
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(second_utc))));
  CHECK(ringsOnTime(watch, second_utc));
  CHECK(acked(watch.phoneSend("NOTIFY|8|Messages|Bob|Hello|1")));
  watch.run(1000);
  CHECK(watch.view() == VIEW_ALARM);
  watch.press(Watch::HOME);
  watch.run(1000);
  CHECK(!watch.app->model_.notification_peek);
  CHECK(onClockFace(watch));
  CHECK(watch.app->model_.notification_count == 2);
}

// ---- Camera ----------------------------------------------------------------

// Open, self-timer, shutter, countdown, saved, close.
SCENARIO(cameraFlow, "camera-open-shoot-close") {
  Watch watch;
  watch.connectPhone();
  watch.openApp(WatchScreen::Camera);
  CHECK(watch.app->model_.camera_state == CameraState::Opening);
  CHECK(watch.runUntil([] { return Watch::phoneGot("CAMERA|OPEN") == 1; },
                       1000));
  CHECK(acked(watch.phoneSend("CAMERA|READY|0|")));
  CHECK(watch.app->model_.camera_state == CameraState::Ready);
  watch.run(15000);  // the open camera holds the screen past the timeout
  CHECK(watch.app->ui_.screen() == WatchScreen::Camera);
  CHECK(watch.app->ui_.isInside());
  watch.press(Watch::NEXT);  // self-timer 3 s
  CHECK(watch.app->model_.camera_timer_seconds == 3);
  watch.press(Watch::SELECT);
  CHECK(watch.runUntil(
      [] { return Watch::phoneGot("CAMERA|SHUTTER|3") == 1; }, 1000));
  CHECK(acked(watch.phoneSend("CAMERA|COUNTDOWN|3|")));
  CHECK(watch.app->model_.camera_state == CameraState::Countdown);
  watch.press(Watch::SELECT);  // nothing during the countdown
  watch.run(3000);
  CHECK(Watch::phoneGot("CAMERA|SHUTTER") == 1);
  CHECK(acked(watch.phoneSend("CAMERA|SAVED|1|")));
  CHECK(watch.app->model_.camera_state == CameraState::Saved);
  CHECK(watch.app->model_.camera_number == 1);
  watch.press(Watch::HOME);
  CHECK(watch.app->model_.camera_state == CameraState::Closed);
  CHECK(!watch.app->ui_.isInside());
  CHECK(watch.runUntil([] { return Watch::phoneGot("CAMERA|CLOSE") == 1; },
                       1000));
}

// The phone never answers CAMERA|OPEN: an error after 10 s, and select
// asks again.
SCENARIO(cameraOpenTimeout, "camera-open-timeout") {
  Watch watch;
  watch.connectPhone();
  watch.openApp(WatchScreen::Camera);
  const uint32_t asked_ms = watch.app->camera_state_since_ms_;
  watch.run(asked_ms + 9500 - millis());
  CHECK(watch.app->model_.camera_state == CameraState::Opening);
  watch.run(1500);
  CHECK(watch.app->model_.camera_state == CameraState::Error);
  CHECK(std::string(watch.app->model_.camera_detail) == "NO RESPONSE");
  CHECK(watch.app->ui_.screen() == WatchScreen::Camera);
  watch.press(Watch::SELECT);
  CHECK(watch.app->model_.camera_state == CameraState::Opening);
  CHECK(watch.runUntil([] { return Watch::phoneGot("CAMERA|OPEN") == 2; },
                       1000));
  // A late answer is still taken.
  CHECK(acked(watch.phoneSend("CAMERA|ERROR|0|NO PERMISSION")));
  CHECK(watch.app->model_.camera_state == CameraState::Error);
  CHECK(std::string(watch.app->model_.camera_detail) == "NO PERMISSION");
  // With the camera not open the app times out to the clock as any other.
  watch.run(11000);
  CHECK(onClockFace(watch));
}

// The link drops during a self-timer countdown: the camera closes on the
// watch and nothing is left counting.
SCENARIO(cameraLinkDrop, "camera-link-drop-during-countdown") {
  Watch watch;
  watch.connectPhone();
  watch.openApp(WatchScreen::Camera);
  CHECK(acked(watch.phoneSend("CAMERA|READY|0|")));
  watch.press(Watch::PREVIOUS);  // self-timer 10 s
  CHECK(watch.app->model_.camera_timer_seconds == 10);
  watch.press(Watch::SELECT);
  CHECK(acked(watch.phoneSend("CAMERA|COUNTDOWN|10|")));
  CHECK(watch.app->model_.camera_state == CameraState::Countdown);
  watch.run(2000);
  sim::phoneDisconnect();
  watch.run(1000);
  CHECK(watch.app->model_.camera_state == CameraState::Closed);
  watch.run(20000);  // past the countdown's own time limit
  CHECK(watch.app->model_.camera_state == CameraState::Closed);
  CHECK(onClockFace(watch));  // and the app has timed out
  // Opening it with no phone says so and asks for nothing.
  watch.openApp(WatchScreen::Camera);
  CHECK(watch.app->model_.camera_state == CameraState::Closed);
  watch.connectPhone();
  CHECK(Watch::phoneGot("CAMERA|OPEN") == 1);  // only the first one
}

// ---- Session start and reconnect ------------------------------------------

// Everything the app sends at session start (PROTOCOL.md), in its order.
// Returns "" when every message was ACKed, else the first that was not.
std::string sessionStart(Watch& watch, uint32_t alarm_utc,
                         uint32_t event_utc) {
  const std::string messages[] = {
      Watch::TIME_MESSAGE,
      "SETTINGS|1|0|2",
      "PHONE|77|0|0",
      "NEXT_ALARM|" + number(alarm_utc),
      "EVENT|" + number(event_utc) + "|Standup",
      "SUN|345|1200",
      "BUTTONS|0|2|3|1",
      "MUSIC|1|10|200|Song|Artist",
      "NOTIFY_CLEAR|0",
      "NOTIFY|1|Mail|Ann|First|0",
      "NOTIFY|2|Mail|Ben|Second|0",
      "NOTIFY|3|Chat|Cat|Third|0",
      "REQUEST|HISTORY",
  };
  for (const std::string& message : messages) {
    if (!acked(watch.phoneSend(message))) {
      return message;
    }
  }
  return "";
}

bool sessionStateRight(const Watch& watch, uint32_t alarm_utc,
                       uint32_t event_utc) {
  const WatchUiModel& model = watch.app->model_;
  return model.time_valid && model.vibration_on && !model.quiet_mode &&
         model.alert_tone == 2 && !model.phone_dnd &&
         model.next_alarm_utc == alarm_utc && model.event_utc == event_utc &&
         std::string(model.event_title) == "Standup" &&
         model.sunrise_minutes == 345 && model.sunset_minutes == 1200 &&
         model.music_state == MusicState::Playing &&
         std::string(model.music_title) == "Song" &&
         model.notification_count == 3 && model.notifications[0].id == 3 &&
         model.notifications[1].id == 2 && model.notifications[2].id == 1 &&
         !model.notification_peek && !model.alarm_ringing;
}

// The link drops and comes back: the whole session start is accepted again
// and leaves the same state, with no duplicates and no pop-ups.
SCENARIO(reconnectResync, "reconnect-resync") {
  Watch watch;
  sim::phoneConnect();
  CHECK(acked(watch.phoneSend("HELLO|2|1.0")));
  const uint32_t alarm_utc = Watch::SYNC_UTC + 7200;
  const uint32_t event_utc = Watch::SYNC_UTC + 1800;
  CHECK(sessionStart(watch, alarm_utc, event_utc) == "");
  CHECK(watch.runUntil([] { return Watch::phoneGot("HISTORY_END") == 1; },
                       2000));
  CHECK(Watch::phoneGot("HELLO|2|") == 1);
  CHECK(Watch::phoneGot("STATUS|80|3900|") >= 1);
  CHECK(Watch::phoneGot("HISTORY|20261203|") == 1);  // today only
  CHECK(Watch::phoneGot("NAK|") == 0);
  CHECK(sessionStateRight(watch, alarm_utc, event_utc));
  CHECK(onClockFace(watch));

  watch.run(30000);
  sim::phoneDisconnect();
  watch.run(5000);
  CHECK(!watch.app->phone_session_);
  CHECK(watch.app->model_.music_state == MusicState::None);
  CHECK(watch.app->model_.notification_count == 3);  // kept while away
  CHECK(sim::radio.advertising);

  sim::radio.notifications.clear();
  CHECK(sim::phoneConnect());
  watch.next_seq = 1;
  CHECK(acked(watch.phoneSend("HELLO|2|1.0")));
  CHECK(sessionStart(watch, alarm_utc, event_utc) == "");
  CHECK(watch.runUntil([] { return Watch::phoneGot("HISTORY_END") == 1; },
                       2000));
  CHECK(Watch::phoneGot("HELLO|2|") == 1);
  CHECK(Watch::phoneGot("NAK|") == 0);
  CHECK(sessionStateRight(watch, alarm_utc, event_utc));
  CHECK(onClockFace(watch));
  CHECK(!restarted());
}

// A resent message (its ACK was lost) is acknowledged again and not applied
// a second time.
SCENARIO(resendNotAppliedTwice, "resent-message-applied-once") {
  Watch watch;
  watch.connectPhone();
  const size_t status_before = Watch::phoneGot("STATUS|");
  sim::phoneWrite("40|REQUEST|STATUS");
  watch.run(200);
  sim::phoneWrite("40|REQUEST|STATUS");
  watch.run(200);
  CHECK(Watch::phoneGot("ACK|40") == 2);
  CHECK(Watch::phoneGot("STATUS|") == status_before + 1);
  // Unknown and malformed messages are refused, with the reason.
  sim::phoneWrite("41|NO_SUCH_THING|1");
  sim::phoneWrite("42|SUN|600|620");
  sim::phoneWrite("nonsense");
  watch.run(300);
  CHECK(Watch::phoneGot("NAK|41|UNKNOWN") == 1);
  CHECK(Watch::phoneGot("NAK|42|PARSE") == 1);
  CHECK(Watch::phoneGot("NAK|0|PARSE") == 1);
}

// ---- Notifications ---------------------------------------------------------

// Several alerting notifications in a row give one pop-up, which shows the
// newest and lasts 5 s from the last arrival.
SCENARIO(notificationsInARow, "notifications-in-a-row") {
  Watch watch;
  watch.connectPhone();
  for (int id = 1; id <= 5; ++id) {
    CHECK(acked(watch.phoneSend("NOTIFY|" + number(id) +
                                "|Chat|Group|Message " + number(id) +
                                "|1")));
  }
  CHECK(watch.runUntil([&] { return watch.app->model_.notification_peek; },
                       2000));
  CHECK(watch.app->model_.notification_count == 5);
  CHECK(watch.app->model_.notifications[0].id == 5);
  watch.run(4000);
  CHECK(watch.app->model_.notification_peek);
  watch.run(8000);
  CHECK(!watch.app->model_.notification_peek);
  CHECK(onClockFace(watch));
}

// A second notification arrives while the first is popped up: the pop-up
// changes to the new one and stays for its own 5 s.
SCENARIO(notificationDuringPeek, "notification-during-peek") {
  Watch watch;
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("NOTIFY|10|Chat|Ann|First|1")));
  CHECK(watch.runUntil([&] { return watch.app->model_.notification_peek; },
                       2000));
  watch.run(3000);
  CHECK(watch.app->model_.notification_peek);
  CHECK(acked(watch.phoneSend("NOTIFY|11|Chat|Ben|Second|1")));
  watch.run(1500);
  CHECK(watch.app->model_.notification_peek);
  CHECK(watch.app->model_.notifications[0].id == 11);
  const uint32_t second_shown_ms = watch.app->peek_since_ms_;
  // 5 s after the first arrived the new one is still up ...
  watch.run(second_shown_ms + 4500 - millis());
  CHECK(watch.app->model_.notification_peek);
  // ... and it goes 5 s after it was drawn.
  watch.run(1500);
  CHECK(!watch.app->model_.notification_peek);
  CHECK(watch.app->model_.notification_count == 2);
}

// The store keeps the newest five, replaces by id, and follows dismissals
// on the watch and clears from the phone.
SCENARIO(notificationStore, "notification-store") {
  Watch watch;
  watch.connectPhone();
  for (int id = 1; id <= 6; ++id) {
    CHECK(acked(watch.phoneSend("NOTIFY|" + number(id) + "|Mail|Sender " +
                                number(id) + "|Text|0")));
  }
  const WatchUiModel& model = watch.app->model_;
  CHECK(model.notification_count == 5);
  CHECK(model.notifications[0].id == 6);
  CHECK(model.notifications[4].id == 2);  // 1 was the oldest: gone
  CHECK(!model.notification_peek);        // silent ones do not pop up
  // A re-post replaces its entry and moves to the front.
  CHECK(acked(watch.phoneSend("NOTIFY|4|Mail|Sender 4|Edited|0")));
  CHECK(model.notification_count == 5);
  CHECK(model.notifications[0].id == 4);
  CHECK(std::string(model.notifications[0].text) == "Edited");

  // Dismiss the one shown in the Messages app.
  watch.openApp(WatchScreen::Notifications);
  CHECK(watch.app->ui_.notificationIndex() == 0);
  watch.press(Watch::SELECT);
  CHECK(model.notification_count == 4);
  CHECK(model.notifications[0].id == 6);
  CHECK(watch.runUntil(
      [] { return Watch::phoneGot("NOTIFY_DISMISS|4") == 1; }, 1000));
  // With the app open a new arrival is shown there, not as a pop-up.
  CHECK(acked(watch.phoneSend("NOTIFY|9|Chat|Zed|New|1")));
  watch.run(1000);
  CHECK(!model.notification_peek);
  CHECK(model.notification_count == 5);

  CHECK(acked(watch.phoneSend("NOTIFY_CLEAR|6")));
  CHECK(model.notification_count == 4);
  CHECK(acked(watch.phoneSend("NOTIFY_CLEAR|999")));  // not there: no harm
  CHECK(model.notification_count == 4);
  CHECK(acked(watch.phoneSend("NOTIFY_CLEAR|0")));
  CHECK(model.notification_count == 0);
  watch.press(Watch::SELECT);  // nothing to dismiss
  watch.run(500);
  CHECK(Watch::phoneGot("NOTIFY_DISMISS") == 1);
}

// ---- Settings --------------------------------------------------------------

// SETTINGS and BUTTONS from the phone take effect and survive a reset.
SCENARIO(settingsRoundTrip, "settings-survive-reset") {
  Watch watch;
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("SETTINGS|0|1|3")));
  CHECK(!watch.app->model_.vibration_on);
  CHECK(watch.app->model_.quiet_mode);
  CHECK(watch.app->model_.alert_tone == 3);
  CHECK(acked(watch.phoneSend("SETTINGS|1|1")));  // tone not given
  CHECK(watch.app->model_.vibration_on);
  CHECK(watch.app->model_.alert_tone == 3);
  CHECK(watch.phoneSend("SETTINGS|1|0|9").rfind("NAK|", 0) == 0);

  // Top-left becomes Next: on the clock face it now opens the launcher.
  CHECK(watch.phoneSend("BUTTONS|0|0|3|1").rfind("NAK|", 0) == 0);
  watch.pressCorner(0);
  CHECK(onClockFace(watch));  // still Home, which does nothing here
  CHECK(acked(watch.phoneSend("BUTTONS|1|0|3|2")));
  watch.pressCorner(0);
  CHECK(watch.app->ui_.screen() == WatchScreen::Notifications);
  watch.pressCorner(1);  // top-right is Home now
  CHECK(onClockFace(watch));

  watch.reboot();
  CHECK(watch.app->model_.vibration_on);
  CHECK(watch.app->model_.quiet_mode);
  CHECK(watch.app->model_.alert_tone == 3);
  watch.run(1000);
  watch.pressCorner(0);
  CHECK(watch.app->ui_.screen() == WatchScreen::Notifications);
}

// A setting changed on the watch is sent to the phone and kept.
SCENARIO(settingsFromWatch, "settings-changed-on-watch") {
  Watch watch;
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("SETTINGS|1|0|2")));
  watch.openApp(WatchScreen::Settings);
  watch.press(Watch::NEXT);  // Bluetooth -> Quiet
  watch.press(Watch::SELECT);
  CHECK(watch.app->model_.quiet_mode);
  CHECK(watch.runUntil(
      [] { return Watch::phoneGot("SETTINGS|1|1|2") == 1; }, 1000));
  watch.reboot();
  CHECK(watch.app->model_.quiet_mode);
  CHECK(watch.app->model_.alert_tone == 2);
}

// Quiet turned on at the watch while the phone is away survives the phone's
// session-start SETTINGS (its older copy, which turned quiet back off and
// let the next alarm beep). The watch re-sends its own; once the phone has
// echoed them back, phone changes apply again.
SCENARIO(settingsFromWatchOffline, "settings-changed-on-watch-offline") {
  Watch watch;
  watch.connectPhone();
  CHECK(acked(watch.phoneSend("SETTINGS|1|0|2")));
  sim::phoneDisconnect();
  watch.run(1000);
  watch.openApp(WatchScreen::Settings);
  watch.press(Watch::NEXT);  // Bluetooth -> Quiet
  watch.press(Watch::SELECT);
  CHECK(watch.app->model_.quiet_mode);
  CHECK(Watch::phoneGot("SETTINGS|1|1|2") == 0);  // nobody to tell

  watch.connectPhone();
  CHECK(watch.runUntil(
      [] { return Watch::phoneGot("SETTINGS|1|1|2") >= 1; }, 2000));
  const size_t sent = Watch::phoneGot("SETTINGS|1|1|2");
  CHECK(acked(watch.phoneSend("SETTINGS|1|0|2")));  // the phone's old copy
  CHECK(watch.app->model_.quiet_mode);
  CHECK(watch.runUntil(
      [sent] { return Watch::phoneGot("SETTINGS|1|1|2") > sent; }, 2000));

  CHECK(acked(watch.phoneSend("SETTINGS|1|1|2")));  // the phone's echo
  CHECK(watch.app->model_.quiet_mode);
  CHECK(acked(watch.phoneSend("SETTINGS|1|0|2")));  // a change in the app
  CHECK(!watch.app->model_.quiet_mode);
}

// ---- Stall detector in deep sleep -----------------------------------------

// Pins what the firmware does today: the stall detector's 5 s deadline is
// not one of the sleep deadlines, so with deep sleep allowed while connected
// a stalled radio core is only noticed at the next wake. It is restarted
// within 5 s plus one Stop period (10 s).
SCENARIO(stallInDeepSleep, "radio-stall-in-deep-sleep-restarts-late") {
  Watch watch(DeepSleepMode::Always);
  watch.run(61000);
  watch.connectPhone();
  watch.run(5000);
  sim::radio.cpu2_stalled = true;
  CHECK(watch.app->ble_.send("STATUS|stuck"));
  const uint32_t stalled_ms = millis();
  watch.run(4500);
  CHECK(!restarted());
  CHECK(watch.runUntil([] { return restarted(); }, 11500));
  std::printf("       (stall noticed after %u ms)\n",
              static_cast<unsigned>(millis() - stalled_ms));
  CHECK(sim::radio.begins == 2);
}

}  // namespace
