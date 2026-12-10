#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CXX:-c++}" -std=c++17 -Itest/host/fakes -Iinclude \
  src/watch_flash_ring.cpp src/watch_alarm.cpp src/watch_ui.cpp \
  src/watch_assets.cpp test/host/regressions.cpp -o "$tmp/regressions"
for test in ring legacy sparse wrap blank alarm alarm_stopped alarm_early notifications errors; do
  "$tmp/regressions" "$test" || failed=1
done
# Scenario tests: the whole application on the host simulator.
sh test/host/sim/run.sh || failed=1
exit "${failed:-0}"
