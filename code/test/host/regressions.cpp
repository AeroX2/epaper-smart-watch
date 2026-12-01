#include <cassert>
#include <cstdio>

#include "watch_alarm.h"
#include "watch_crc32.h"
#include "watch_flash.h"
#include "watch_flash_ring.h"
#include "watch_rtc.h"

uint32_t ticks = 10000;

static void alarmOverlap() {
  WatchRtc rtc;
  WatchUi ui;
  WatchUiModel model;
  Print out;
  WatchAlarm alarm(rtc, ui, model);
  alarm.begin();
  model.timer_running = true;
  model.timer_remaining_seconds = 1;
  alarm.timerChanged();
  model.next_alarm_utc = rtc.epoch() + 2;
  ticks += 1000;
  alarm.service(out);
  assert(model.timer_ringing);
  ticks += 1000;
  alarm.service(out);
  assert(!alarm.takeAlarmRung());
  model.next_alarm_utc = 0;  // The phone now advertises a different schedule.
  alarm.dismiss(out);
  ticks += 100;
  alarm.service(out);
  assert(model.alarm_ringing && !model.timer_ringing);
  assert(alarm.takeAlarmRung());
}

// The phone alarm comes due behind a ringing timer and is stopped on the
// phone; the timer is dismissed after the 60 s hold. It must not ring.
static void alarmStoppedBehindTimer() {
  WatchRtc rtc;
  WatchUi ui;
  WatchUiModel model;
  Print out;
  WatchAlarm alarm(rtc, ui, model);
  alarm.begin();
  model.timer_running = true;
  model.timer_remaining_seconds = 1;
  alarm.timerChanged();
  model.next_alarm_utc = rtc.epoch() + 2;
  ticks += 1000;
  alarm.service(out);
  ticks += 1000;
  alarm.service(out);
  assert(model.timer_ringing);
  assert(!alarm.stopFromPhone(out));
  ticks += 120000;
  alarm.service(out);
  alarm.dismiss(out);
  ticks += 100;
  alarm.service(out);
  assert(!model.alarm_ringing && !model.timer_ringing);
}

// Sleep as Android's smart wake-up: rung and dismissed on the phone half an
// hour before the alarm time. The watch must not ring at the alarm time.
static void alarmEndedEarly() {
  WatchRtc rtc;
  WatchUi ui;
  WatchUiModel model;
  Print out;
  WatchAlarm alarm(rtc, ui, model);
  alarm.begin();
  ticks += 1000;
  alarm.service(out);
  model.next_alarm_utc = rtc.epoch() + 1800;
  assert(!alarm.stopFromPhone(out));
  assert(alarm.takeAlarmRung());
  ticks += 1801000;
  alarm.service(out);
  assert(!model.alarm_ringing);
}

static void notificationSelection() {
  WatchUi ui;
  WatchUiModel model;
  ui.showScreen(WatchScreen::Notifications);
  ui.select(model);
  auto post = [&](uint16_t id) {
    WatchNotification notification{};
    notification.id = id;
    return ui.storeNotification(model, notification);
  };
  assert(post(1));  // replace the empty card
  assert(!post(2));
  assert(model.notifications[ui.notificationIndex()].id == 1);
  assert(post(1));  // the open conversation was updated
  assert(model.notifications[ui.notificationIndex()].id == 1);
  for (uint16_t id = 3; id <= 6; ++id) assert(!post(id));
  assert(post(7));  // eviction requires repainting before a dismissal
  assert(model.notifications[ui.notificationIndex()].id == 3);
}

static void ringHole() {
  constexpr size_t record_size = 64;
  WatchFlash flash;
  WatchFlashRing ring(0, flash.bytes.size(), record_size);
  ring.begin(flash);
  uint8_t record[record_size]{};
  assert(ring.append(record));
  flash.reject_program = true;
  assert(!ring.append(record));
  assert(ring.append(record));
  assert(ring.append(record));
  for (int boot = 0; boot < 2; ++boot) {
    WatchFlashRing::Cursor cursor;
    ring.seek(cursor, 0);
    for (unsigned seq = 1; seq <= 3; ++seq) {
      assert(ring.next(cursor, record));
      assert(watchReadLe32(record) == seq);
    }
    assert(!ring.next(cursor, record));
    ring.begin(flash);
    assert(ring.nextSeq() == 4);
  }
}

static void legacyHoles() {
  constexpr uint32_t size = 64;
  WatchFlash flash;
  uint8_t record[size]{};
  // Older firmware skipped erased slots, including the first in a sector.
  for (unsigned i = 0; i < 3; ++i) {
    watchWriteLe32(record, i + 1);
    watchWriteLe32(record + size - 4, watchCrc32(record, size - 4));
    const uint32_t slots[] = {1, 3, WatchFlash::SECTOR_SIZE / size + 1};
    assert(flash.program(slots[i] * size, record, size));
  }
  WatchFlashRing ring(0, flash.bytes.size(), size);
  ring.begin(flash);
  assert(ring.nextSeq() == 4);
  assert(ring.append(record));
  WatchFlashRing::Cursor cursor;
  ring.seek(cursor, 0);
  for (unsigned i = 0; i < 4; ++i) {
    assert(ring.next(cursor, record));
    assert(watchReadLe32(record) == i + 1);
  }
  assert(!ring.next(cursor, record));
}

static void sparseLegacyRing(bool wrap) {
  constexpr uint32_t size = 64;
  constexpr uint32_t first_seq = 19;
  WatchFlash flash;
  WatchFlashRing ring(0, flash.bytes.size(), size);
  uint8_t record[size]{};
  watchWriteLe32(record, first_seq);
  watchWriteLe32(record + size - 4, watchCrc32(record, size - 4));
  // Slot 1: older firmware left at most a one-slot gap before a record.
  const uint32_t address = wrap ? flash.bytes.size() - WatchFlash::SECTOR_SIZE + size
                                : 2 * WatchFlash::SECTOR_SIZE + size;
  assert(flash.program(address, record, size));
  ring.begin(flash);
  assert(ring.available() && ring.nextSeq() == first_seq + 1);
  assert(ring.append(record));
  for (int boot = 0; boot < 2; ++boot) {
    WatchFlashRing::Cursor cursor;
    ring.seek(cursor, 0);
    for (unsigned seq = first_seq; seq <= first_seq + 1; ++seq) {
      assert(ring.next(cursor, record));
      assert(watchReadLe32(record) == seq);
    }
    assert(!ring.next(cursor, record));
    ring.begin(flash);
    assert(ring.nextSeq() == first_seq + 2);
  }
}

static void blankDiscovery() {
  for (const uint32_t size : {32U, 64U}) {
    WatchFlash flash;
    WatchFlashRing ring(0, flash.bytes.size(), size);
    ring.begin(flash);
    assert(ring.available() && ring.nextSeq() == 1);
    // Two sequence words per empty sector, not one per slot: the full scan
    // made start-up take seconds.
    const uint32_t sectors = ring.slots() / (WatchFlash::SECTOR_SIZE / size);
    assert(flash.read_bytes == sectors * 2 * sizeof(uint32_t));
  }
}

static void recoveryErrors() {
  WatchFlash flash;
  WatchFlashRing ring(0, flash.bytes.size(), 64);
  ring.begin(flash);
  uint8_t record[64]{};
  assert(ring.append(record));
  flash.reject_record_read = true;
  ring.begin(flash);
  assert(!ring.available());
  assert(!ring.append(record));
  ring.begin(flash);
  assert(ring.nextSeq() == 2);
  flash.reject_erase = true;
  assert(ring.clear() == 0);
  assert(ring.nextSeq() == 2);
  assert(ring.clear() == 1);
  ring.begin(flash);
  assert(ring.nextSeq() == 1);
}

int main(int argc, char** argv) {
  assert(argc == 2);
  if (strcmp(argv[1], "ring") == 0) ringHole();
  else if (strcmp(argv[1], "legacy") == 0) legacyHoles();
  else if (strcmp(argv[1], "sparse") == 0) sparseLegacyRing(false);
  else if (strcmp(argv[1], "wrap") == 0) sparseLegacyRing(true);
  else if (strcmp(argv[1], "alarm") == 0) alarmOverlap();
  else if (strcmp(argv[1], "alarm_stopped") == 0) alarmStoppedBehindTimer();
  else if (strcmp(argv[1], "alarm_early") == 0) alarmEndedEarly();
  else if (strcmp(argv[1], "notifications") == 0) notificationSelection();
  else if (strcmp(argv[1], "blank") == 0) blankDiscovery();
  else if (strcmp(argv[1], "errors") == 0) recoveryErrors();
  else return 1;
  puts(argv[1]);
}
