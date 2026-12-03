#!/bin/sh
# Scenario tests on the host simulator: the real application, UI, alarm,
# Bluetooth protocol, buttons, display controller, RTC, configuration and log
# code, on fake hardware with a virtual clock. See fakes/sim.h.
set -eu
cd "$(dirname "$0")/../../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CXX:-c++}" -std=c++17 -O1 -Wno-string-plus-int -Itest/host/sim/fakes -Iinclude \
  src/watch_application.cpp src/watch_ble.cpp src/watch_ui.cpp \
  src/watch_alarm.cpp src/watch_assets.cpp src/watch_config.cpp \
  src/watch_activity.cpp src/watch_buttons.cpp src/watch_display.cpp \
  src/watch_diagnostics.cpp src/watch_rtc.cpp src/watch_ota.cpp \
  src/watch_log_transfer.cpp src/watch_power_log.cpp \
  src/watch_climate_log.cpp src/watch_flash_ring.cpp \
  test/host/sim/sim.cpp test/host/sim/sim_hardware.cpp \
  test/host/sim/scenarios.cpp -o "$tmp/scenarios"
"$tmp/scenarios" "$@"
