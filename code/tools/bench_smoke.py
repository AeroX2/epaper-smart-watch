#!/usr/bin/env python3
"""Flash the watch and watch it boot: the check to run before a push.

    python tools/bench_smoke.py                  # 3 boots of the built image
    python tools/bench_smoke.py --boots 5 --seconds 90

Each round flashes .pio/build/watch/firmware.bin over USB, then listens to
the console for --seconds. A round fails if the watch prints a [WARN] or
[ERROR] line (a Bluetooth restart is one), or prints nothing at all.

With the phone on adb as well, it also counts the phone's connects and
drops in that time; more than one connect, or any drop, fails the round.
That is the test that caught the reconnect loop of 2026-12-03.

Needs pyserial. USB power keeps the watch out of deep sleep, so this says
nothing about deep sleep: see power_log_check.py for that.
"""

from __future__ import annotations

import argparse
import datetime as dt
import glob
import subprocess
import sys
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
IMAGE = TOOLS.parent / ".pio" / "build" / "watch" / "firmware.bin"
PORT_GLOB = "/dev/cu.usbmodem*"
LINK_UP = "onBluetoothCompanionDeviceConnected"
LINK_DOWN = "onBluetoothCompanionDeviceDisconnected"
BAD_MARKS = ("[WARN]", "[ERROR]")


def find_port(wait_s: float) -> str:
    deadline = time.time() + wait_s
    while time.time() < deadline:
        ports = sorted(glob.glob(PORT_GLOB))
        if ports:
            return ports[0]
        time.sleep(0.5)
    raise SystemExit("No watch serial port found. Is the watch plugged in?")


def flash(port: str, image: Path) -> None:
    # The tool reports a failure after the bootloader has already written
    # the image and restarted, so its exit code is not used: the console
    # check below is what proves the new image runs.
    subprocess.run(
        [sys.executable, str(TOOLS / "usb_dfu_update.py"), port, str(image)],
        capture_output=True, text=True, check=False)


def listen(port: str, seconds: float) -> list[str]:
    import serial  # pyserial

    lines: list[str] = []
    with serial.Serial(port, 115200, timeout=0.3) as console:
        time.sleep(1.0)  # writes before this are lost
        console.write(b"z")  # sleep and radio status, for the record
        deadline = time.time() + seconds
        pending = b""
        while time.time() < deadline:
            pending += console.read(4096)
            *whole, pending = pending.split(b"\n")
            lines += [line.decode("ascii", "replace").rstrip()
                      for line in whole]
    return lines


def phone_attached() -> bool:
    try:
        out = subprocess.run(["adb", "get-state"], capture_output=True,
                             text=True, check=False).stdout
    except OSError:
        return False
    return out.strip() == "device"


def link_events(since: dt.datetime) -> list[str]:
    out = subprocess.run(
        ["adb", "logcat", "-b", "system", "-d", "-v", "time"],
        capture_output=True, text=True, errors="replace", check=False).stdout
    start = since.strftime("%H:%M:%S")
    events: list[str] = []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 2 or parts[1][:8] < start:
            continue
        kind = ("DOWN" if LINK_DOWN in line
                else "UP" if LINK_UP in line else None)
        if kind and (not events or events[-1] != kind):
            events.append(kind)
    return events


def run_round(image: Path, seconds: float, with_phone: bool) -> list[str]:
    """Returns the reasons this round failed; empty means it passed."""
    flash(find_port(10), image)
    started = dt.datetime.now()
    time.sleep(7)  # bootloader installs the image and the watch restarts
    lines = listen(find_port(30), seconds)

    problems = [line for line in lines
                if any(mark in line for mark in BAD_MARKS)]
    if not lines:
        problems.append("the console printed nothing")
    if with_phone:
        events = link_events(started)
        print(f"  phone link: {' '.join(events) or 'no events'}")
        if events.count("UP") > 1 or "DOWN" in events:
            problems.append(f"phone link was not steady: {' '.join(events)}")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--boots", type=int, default=3)
    parser.add_argument("--seconds", type=float, default=50)
    parser.add_argument("--image", type=Path, default=IMAGE)
    args = parser.parse_args()
    if not args.image.is_file():
        raise SystemExit(f"{args.image} not found: build the firmware first.")

    with_phone = phone_attached()
    if not with_phone:
        print("No phone on adb: checking the watch console only.")
    failed = 0
    for number in range(1, args.boots + 1):
        print(f"boot {number} of {args.boots}")
        problems = run_round(args.image, args.seconds, with_phone)
        for problem in problems:
            print(f"  FAIL {problem}")
        failed += bool(problems)
    print("OK" if failed == 0 else f"{failed} of {args.boots} boots failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
