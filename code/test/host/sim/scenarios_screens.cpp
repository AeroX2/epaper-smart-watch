// Golden-image checks of the main screens: what the real drawing code puts
// on the panel, pixel for pixel. See golden.h for regenerating the images.
//
// Everything on a screen is fixed first: the time by the phone's TIME
// message (11:00 local on 2026-12-03 unless said), battery 80 %, 21.5 C,
// and the step count.

#include "golden.h"
#include "scenario.h"

namespace {

bool acked(const std::string& reply) { return reply.rfind("ACK|", 0) == 0; }
std::string number(uint32_t value) { return std::to_string(value); }

// A watch on the clock face with a phone connected and its usual data.
struct DressedWatch : Watch {
  explicit DressedWatch(uint32_t utc = Watch::SYNC_UTC) {
    sim::steps = 4321;
    connectPhoneAt(utc);
    ok = acked(phoneSend("SUN|345|1200")) &&
         acked(phoneSend("PHONE|77|0|0")) &&
         acked(phoneSend("NEXT_ALARM|" + number(utc + 20 * 3600))) &&
         acked(phoneSend("EVENT|" + number(utc + 5400) + "|Design review")) &&
         acked(phoneSend("NOTIFY|1|Mail|Ann Lee|Lunch on Friday?|0")) &&
         acked(phoneSend("NOTIFY|2|Chat|Ben|Running ten minutes late|0")) &&
         acked(phoneSend("REQUEST|STATUS"));
    run(500);
  }
  bool ok = false;
};

SCENARIO(screenClockDay, "screen-clock-day") {
  DressedWatch watch;
  CHECK(watch.ok);
  CHECK(watch.app->model_.hour == 11 && watch.app->model_.minute == 0);
  CHECK(watch.app->model_.steps == 4321);
  CHECK(watch.view() == 0x00);
  CHECK(golden::matches("clock-day"));
}

SCENARIO(screenClockNight, "screen-clock-night") {
  DressedWatch watch(Watch::SYNC_UTC + 41400);  // 22:30 local
  CHECK(watch.ok);
  CHECK(watch.app->model_.hour == 22 && watch.app->model_.minute == 30);
  CHECK(watch.view() == 0x80);
  CHECK(golden::matches("clock-night"));
}

SCENARIO(screenClockNoPhone, "screen-clock-phone-away") {
  DressedWatch watch;
  CHECK(watch.ok);
  sim::phoneDisconnect();
  watch.run(2000);
  CHECK(watch.app->model_.minute == 0);
  CHECK(golden::matches("clock-phone-away"));
}

SCENARIO(screenPeek, "screen-notification-peek") {
  DressedWatch watch;
  CHECK(watch.ok);
  CHECK(acked(watch.phoneSend(
      "NOTIFY|3|Messages|Carla Jones|Are you coming tonight? Bring the "
      "tickets|1")));
  CHECK(watch.runUntil([&] { return watch.app->model_.notification_peek; },
                       2000));
  CHECK(golden::matches("notification-peek"));
}

SCENARIO(screenLauncher, "screen-launcher") {
  DressedWatch watch;
  CHECK(watch.ok);
  watch.press(Watch::SELECT);
  CHECK(watch.view() == 0x103);
  CHECK(golden::matches("launcher"));
}

SCENARIO(screenNotifications, "screen-notification-list") {
  DressedWatch watch;
  CHECK(watch.ok);
  watch.openApp(WatchScreen::Notifications);
  CHECK(watch.app->model_.notification_count == 2);
  CHECK(golden::matches("notification-list"));
  watch.press(Watch::NEXT);
  CHECK(watch.app->ui_.notificationIndex() == 1);
  CHECK(golden::matches("notification-list-second"));
}

SCENARIO(screenCall, "screen-call") {
  DressedWatch watch;
  CHECK(watch.ok);
  CHECK(acked(watch.phoneSend("CALL|RING|Dana Whitfield")));
  CHECK(watch.view() == 0x100);
  CHECK(golden::matches("call"));
}

// The black pixels of rows 0..rows-1, cropped to their bounding box, as
// one string per row.
std::vector<std::string> ink(const uint8_t* pixels, int rows) {
  int left = 240, right = -1, top = rows, bottom = -1;
  const auto black = [&](int x, int y) {
    return (pixels[static_cast<size_t>(y) * 30 + x / 8] & (0x80 >> (x & 7))) !=
           0;
  };
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < 240; ++x) {
      if (black(x, y)) {
        left = x < left ? x : left;
        right = x > right ? x : right;
        top = y < top ? y : top;
        bottom = y > bottom ? y : bottom;
      }
    }
  }
  std::vector<std::string> shape;
  for (int y = top; y <= bottom; ++y) {
    std::string row;
    for (int x = left; x <= right; ++x) row += black(x, y) ? '#' : '.';
    shape.push_back(row);
  }
  return shape;
}

// True if the heading on the panel (everything above row 43) is exactly
// these words in the title font, not cut short.
bool headingReads(const char* words, bool report = true) {
  // As the font draws them mid-panel, where nothing clips.
  static MonochromeCanvas scratch;
  scratch.clear();
  scratch.centeredFontText(WatchAssets::Ui16, words, 120, 110);
  const std::vector<std::string> wanted = ink(scratch.data(), 240);
  const std::vector<std::string> shown = ink(sim::panel, 43);
  if (report && shown != wanted && !wanted.empty()) {
    std::fprintf(stderr,
                 "    heading: %d pixels wide on the panel; \"%s\" in that "
                 "font is %d\n",
                 shown.empty() ? 0 : static_cast<int>(shown[0].size()), words,
                 static_cast<int>(wanted[0].size()));
  }
  return !wanted.empty() && shown == wanted;
}

// The call screen's heading reads "INCOMING CALL" in full.
KNOWN_FAILURE(screenCallTitle, "screen-call-title-in-full",
              "drawCall() fits its title to the round panel's width at the "
              "top row: \"INCOMING CALL\" is too wide there and is drawn "
              "as \"INCOMING CA...\" (see golden/call.pbm)") {
  DressedWatch watch;
  CHECK(watch.ok);
  CHECK(acked(watch.phoneSend("CALL|RING|Dana Whitfield")));
  CHECK(watch.view() == 0x100);
  CHECK(headingReads("INCOMING CALL"));
}

// The same check on a heading that fits: the Alarms app.
SCENARIO(screenAlarmsTitle, "screen-alarms-title-in-full") {
  DressedWatch watch;
  CHECK(watch.ok);
  watch.openApp(WatchScreen::Alarms);
  CHECK(headingReads("ALARMS"));
  CHECK(!headingReads("ALARM", false));
}

SCENARIO(screenAlarm, "screen-alarm-ringing") {
  DressedWatch watch;
  CHECK(watch.ok);
  CHECK(acked(watch.phoneSend("NEXT_ALARM|" + number(watch.utcNow() + 5))));
  CHECK(watch.runUntil([&] { return watch.app->model_.alarm_ringing; },
                       10000));
  watch.run(1000);
  CHECK(watch.app->model_.minute == 0);
  CHECK(watch.view() == 0x104);
  CHECK(golden::matches("alarm-ringing"));
}

SCENARIO(screenTimer, "screen-timer") {
  DressedWatch watch;
  CHECK(watch.ok);
  watch.openApp(WatchScreen::Timer);
  CHECK(watch.app->model_.timer_remaining_seconds == 300);
  CHECK(golden::matches("timer-set"));
  // One minute, started, and run out: the "time is up" screen.
  for (int presses = 0; presses < 4; ++presses) {
    watch.press(Watch::PREVIOUS);
  }
  watch.press(Watch::SELECT);
  CHECK(watch.runUntil([&] { return watch.app->model_.timer_ringing; },
                       70000));
  watch.run(1000);
  CHECK(watch.view() == 0x105);
  CHECK(golden::matches("timer-ringing"));
}

SCENARIO(screenAlarms, "screen-alarms") {
  DressedWatch watch;
  CHECK(watch.ok);
  watch.openApp(WatchScreen::Alarms);
  CHECK(golden::matches("alarms"));
}

SCENARIO(screenMusic, "screen-music") {
  DressedWatch watch;
  CHECK(watch.ok);
  // Paused, so the position does not move while the screen is drawn.
  CHECK(acked(watch.phoneSend("MUSIC|2|75|240|Blue in Green|Miles Davis")));
  watch.openApp(WatchScreen::Music);
  CHECK(golden::matches("music"));
}

SCENARIO(screenActivity, "screen-activity") {
  DressedWatch watch;
  CHECK(watch.ok);
  watch.openApp(WatchScreen::Activity);
  CHECK(golden::matches("activity"));
}

SCENARIO(screenCamera, "screen-camera") {
  DressedWatch watch;
  CHECK(watch.ok);
  watch.openApp(WatchScreen::Camera);
  CHECK(acked(watch.phoneSend("CAMERA|READY|0|")));
  CHECK(golden::matches("camera-ready"));
}

SCENARIO(screenSettings, "screen-settings") {
  DressedWatch watch;
  CHECK(watch.ok);
  CHECK(acked(watch.phoneSend("SETTINGS|1|0|2")));
  watch.openApp(WatchScreen::Settings);
  CHECK(golden::matches("settings"));
  // Further down the list, which scrolls.
  for (int presses = 0; presses < 5; ++presses) {
    watch.press(Watch::NEXT);
  }
  CHECK(golden::matches("settings-scrolled"));
}

}  // namespace
