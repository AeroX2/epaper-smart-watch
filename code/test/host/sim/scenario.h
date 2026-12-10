#pragma once
// Scenario registry and checks, shared by the scenarios_*.cpp files.

#include "harness.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace scenario {

struct Entry {
  const char* name;
  void (*run)();
  // Set for a scenario that fails because of a suspected firmware bug: it
  // runs and is reported, but does not fail the suite.
  const char* known_failure;
};

std::vector<Entry>& all();
extern int failures;
extern const char* current;
extern const char* failure_word;  // "FAIL", or "known" in a KNOWN_FAILURE

struct Register {
  Register(const char* name, void (*run)(),
           const char* known_failure = nullptr) {
    all().push_back({name, run, known_failure});
  }
};

inline bool restarted() {
  return sim::console.find("restarting Bluetooth") != std::string::npos;
}

}  // namespace scenario

#define SCENARIO(function, name)                                  \
  static void function();                                         \
  static scenario::Register register_##function(name, function);  \
  static void function()

// As SCENARIO, for one that shows a suspected firmware bug (say which).
#define KNOWN_FAILURE(function, name, why)                             \
  static void function();                                              \
  static scenario::Register register_##function(name, function, why);  \
  static void function()

#define CHECK(condition)                                                    \
  do {                                                                      \
    if (!(condition)) {                                                     \
      std::fprintf(stderr, "  %s %s: %s (%s:%d, t=%llu ms)\n",              \
                   scenario::failure_word, scenario::current, #condition,   \
                   __FILE__, __LINE__,                                      \
                   static_cast<unsigned long long>(sim::now_us / 1000));    \
      ++scenario::failures;                                                 \
      return;                                                               \
    }                                                                       \
  } while (0)
