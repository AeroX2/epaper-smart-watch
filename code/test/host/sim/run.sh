#!/bin/sh
# Scenario tests on the host simulator: the real application, UI, alarm,
# Bluetooth protocol, buttons, display controller, RTC, configuration and log
# code, on fake hardware with a virtual clock. See fakes/sim.h.
#
#   sh test/host/sim/run.sh [scenario...]     all, or the named scenarios
#   SIM_UPDATE_GOLDEN=1 sh test/host/sim/run.sh   rewrite the golden screen
#       images in golden/ from what the firmware draws now (see golden.h)
#
# A screen that differs from its golden image is written to out/.
set -eu
cd "$(dirname "$0")/../../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p test/host/sim/golden test/host/sim/out
# -ffp-contract=off: the clock face is drawn with floats; without fused
# multiply-add the pixels are the same on every host. The firmware's "RTC
# unset" start time is its build time: fixed here so runs do not differ.
"${CXX:-c++}" -std=c++17 -O1 -ffp-contract=off -Wno-string-plus-int \
  -Wno-builtin-macro-redefined -D__DATE__='"Dec  1 2026"' \
  -D__TIME__='"09:00:00"' -Itest/host/sim/fakes -Iinclude \
  src/watch_application.cpp src/watch_ble.cpp src/watch_ui.cpp \
  src/watch_alarm.cpp src/watch_assets.cpp src/watch_config.cpp \
  src/watch_activity.cpp src/watch_buttons.cpp src/watch_display.cpp \
  src/watch_diagnostics.cpp src/watch_rtc.cpp src/watch_ota.cpp \
  src/watch_log_transfer.cpp src/watch_power_log.cpp \
  src/watch_climate_log.cpp src/watch_flash_ring.cpp \
  test/host/sim/sim.cpp test/host/sim/sim_hardware.cpp \
  test/host/sim/main.cpp test/host/sim/scenarios*.cpp -o "$tmp/scenarios"
"$tmp/scenarios" "$@"
