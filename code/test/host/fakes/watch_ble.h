#pragma once

#include <cstdio>
#include <string>

struct WatchBle {
  std::string queued;

  bool connected() const { return true; }
  bool send(const char* text) {
    queued = text;
    return true;
  }
  template <typename... Args>
  bool sendf(const char* format, Args... args) {
    char message[128];
    std::snprintf(message, sizeof(message), format, args...);
    return send(message);
  }
};
