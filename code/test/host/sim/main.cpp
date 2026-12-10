// Runs the scenarios: all of them, or those named on the command line.

#include "scenario.h"

#include <cstdlib>

namespace scenario {
std::vector<Entry>& all() {
  static std::vector<Entry> entries;
  return entries;
}
int failures = 0;
const char* current = "";
const char* failure_word = "FAIL";
}  // namespace scenario

int main(int argc, char** argv) {
  // Fault injection, to show that a test notices: see fakes/sim.h.
  const char* fault = std::getenv("SIM_FAULT");
  const bool stop_loses_millis =
      fault != nullptr && std::strcmp(fault, "stop-loses-millis") == 0;
  int failed = 0;
  int known = 0;
  int ran = 0;
  for (const scenario::Entry& entry : scenario::all()) {
    bool wanted = argc <= 1;
    for (int index = 1; index < argc; ++index) {
      wanted = wanted || std::strcmp(argv[index], entry.name) == 0;
    }
    if (!wanted) continue;
    ++ran;
    scenario::current = entry.name;
    scenario::failure_word = entry.known_failure != nullptr ? "known" : "FAIL";
    const int before = scenario::failures;
    sim::resetAll();
    sim::fault_stop_loses_millis = stop_loses_millis;
    entry.run();
    if (sim::watchdog_bites != 0 && scenario::failures == before) {
      std::fprintf(stderr,
                   "  FAIL %s: the watchdog would have reset the watch "
                   "(%u times)\n",
                   entry.name, static_cast<unsigned>(sim::watchdog_bites));
      ++scenario::failures;
    }
    const bool passed = scenario::failures == before;
    if (entry.known_failure != nullptr) {
      // Reported, not counted: see KNOWN_FAILURE in scenario.h.
      std::printf("%s %s\n       (%s)\n",
                  passed ? "NOW-PASSES" : "known-fail", entry.name,
                  entry.known_failure);
      if (!passed) ++known;
    } else {
      std::printf("%s %s\n", passed ? "ok  " : "FAIL", entry.name);
      if (!passed) ++failed;
    }
  }
  std::printf("%d scenarios, %d failed, %d known failures\n", ran, failed,
              known);
  if (ran == 0) {
    std::fprintf(stderr, "no scenario of that name\n");
    return 2;
  }
  return failed == 0 ? 0 : 1;
}
