#pragma once

#include "watch_ui.h"

struct WatchRtc {
  time_t epoch() const { return 1000000 + millis() / 1000; }
  int utcOffset() const { return 0; }
  void updateModel(WatchUiModel& model) { model.time_valid = true; }
};
