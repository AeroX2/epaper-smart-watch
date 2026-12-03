#!/usr/bin/env python3
"""Check a saved power log for faults that only show on a worn watch.

    python tools/power_log_check.py power_log.csv
    python tools/power_log_check.py power_log.csv --since 2026-12-03T14:00

Deep sleep cannot be tested on the bench: USB power keeps the watch out of
Stop 2. So after a day on the wrist, save the log (tools/power_log.py, or the
companion app's Save as CSV) and run this. It exits 1 if it finds:

  * a minute that accounts for far more than a minute of sleep. The log is
    written every 60 s of millis(), so this means millis() stood still while
    the watch slept, and every timeout on the watch ran slow with it;
  * a boot that followed a watchdog reset.

Boots without a watchdog reset are listed but are not a failure (a flash
is one).
"""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import sys
from pathlib import Path

TYPE_BOOT = 1
TYPE_INTERVAL = 2
FLAG_WATCHDOG_RESET = 1 << 6
# Stop and Sleep time are measured by the RTC, the interval by millis().
# Rounding and a late loop pass make them differ by a second or two.
SLACK_MS = 5000
SLACK_RATIO = 1.25


def local_time(epoch: int) -> str:
    return dt.datetime.fromtimestamp(epoch, dt.timezone.utc).strftime(
        "%m-%d %H:%M")


def load(path: Path) -> list[dict[str, int]]:
    with path.open(newline="", encoding="utf8") as handle:
        return [{key: int(value) for key, value in row.items() if value != ""}
                for row in csv.DictReader(handle)]


def stretched(row: dict[str, int]) -> bool:
    interval_ms = row.get("interval_s", 60) * 1000
    accounted = row["stop_ms"] + row["idle_ms"] + row["awake_ms"]
    return accounted > interval_ms * SLACK_RATIO + SLACK_MS


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("csv", type=Path)
    parser.add_argument(
        "--since", type=dt.datetime.fromisoformat,
        help="only records at or after this watch-local time")
    args = parser.parse_args()

    rows = load(args.csv)
    if args.since is not None:
        since = int(args.since.replace(tzinfo=dt.timezone.utc).timestamp())
        rows = [row for row in rows if row["local_epoch"] >= since]
    if not rows:
        print("No records to check.")
        return 1

    intervals = [row for row in rows if row["type"] == TYPE_INTERVAL]
    boots = [row for row in rows if row["type"] == TYPE_BOOT]
    slow = [row for row in intervals if stretched(row)]
    watchdog = [row for row in boots if row["flags"] & FLAG_WATCHDOG_RESET]
    stop_minutes = sum(1 for row in intervals if row["stop_ms"] > 0)

    print(f"{len(intervals)} minutes from {local_time(rows[0]['local_epoch'])}"
          f" to {local_time(rows[-1]['local_epoch'])}, "
          f"{stop_minutes} with deep sleep, {len(boots)} boots.")
    if stop_minutes == 0:
        print("NOTE: no deep sleep in this log, so it says nothing about "
              "time keeping in deep sleep.")

    for row in slow[:10]:
        slept_s = (row["stop_ms"] + row["idle_ms"]) // 1000
        print(f"FAIL {local_time(row['local_epoch'])} seq {row['seq']}: "
              f"one logged minute slept {slept_s} s "
              f"(millis() stood still in deep sleep)")
    if len(slow) > 10:
        print(f"FAIL ... and {len(slow) - 10} more such minutes")
    for row in watchdog:
        print(f"FAIL {local_time(row['local_epoch'])} seq {row['seq']}: "
              f"boot after a watchdog reset")
    for row in boots:
        if not row["flags"] & FLAG_WATCHDOG_RESET:
            print(f"boot {local_time(row['local_epoch'])} seq {row['seq']}")

    if slow or watchdog:
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
