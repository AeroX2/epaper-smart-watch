#!/usr/bin/env python3
"""Read the watch's climate log over USB, save it as CSV and summarise it.

    python tools/climate_log.py COM27                    # read, save, summarise
    python tools/climate_log.py --csv climate_log.csv    # summarise a saved file
    python tools/climate_log.py COM27 --room 29.0        # also show offsets

A CSV saved by the companion app (Download watch logs, Save as CSV) has the same
columns and is read with --csv.

The watch writes one record a minute to external flash (console `*` dumps
it, `#` twice erases it): the BME280's temperature, humidity and pressure,
the accelerometer's orientation and die temperature, steps, display
refreshes, and whether it was on USB or charging. It is for working out how
much the wrist, the battery and charging warm the sensor.

Each minute is put in one state: "charging" (on USB), "worn" (steps, or the
watch's orientation changed by more than 0.1 g since the minute before;
the minute after that counts too) or "still" (on a desk). With --room, each
state's mean offset from that room temperature is printed, and the humidity
the room would have at that temperature if the air the sensor sees holds the
same water (Magnus formula). Needs pyserial for reading.
"""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import math
import sys
import time
from pathlib import Path
from typing import Any

FLAG_ENVIRONMENT_VALID = 1 << 0
FLAG_ACCEL_VALID = 1 << 1
FLAG_USB_POWER = 1 << 2
FLAG_CHARGING = 1 << 3
FLAG_TIME_VALID = 1 << 7

MOVED_G = 0.1
REQUIRED_COLUMNS = [
    "seq", "local_epoch", "uptime_s", "temperature_c", "humidity_pct",
    "accel_x_g", "accel_y_g", "accel_z_g", "accel_temp_c", "steps", "flags",
]


def read_from_watch(port: str) -> list[str]:
    try:
        import serial  # pyserial
    except ImportError as exc:
        raise SystemExit(
            "pyserial is required to read from USB: python -m pip install pyserial"
        ) from exc

    lines: list[str] = []
    with serial.Serial(port, 115200, timeout=0.5) as link:
        time.sleep(0.5)
        link.reset_input_buffer()
        link.write(b"*")
        started = False
        deadline = time.monotonic() + 300
        while time.monotonic() < deadline:
            raw = link.readline()
            if not raw:
                continue
            line = raw.decode(errors="replace").strip()
            if line == "CLIMATELOG BEGIN":
                started = True
                continue
            if line.startswith("CLIMATELOG END"):
                return lines
            if started and line:
                lines.append(line)
    raise SystemExit("The watch did not finish the dump (no CLIMATELOG END).")


def saturation_kpa(celsius: float) -> float:
    """Saturation vapour pressure over water (Magnus, Alduchov-Eskridge)."""
    return 0.61094 * math.exp(17.625 * celsius / (celsius + 243.04))


def humidity_at(sensor_c: float, sensor_rh: float, room_c: float) -> float:
    vapour = sensor_rh / 100.0 * saturation_kpa(sensor_c)
    return 100.0 * vapour / saturation_kpa(room_c)


def classify(rows: list[dict[str, Any]]) -> None:
    previous: dict[str, Any] | None = None
    moved_before = False
    for row in rows:
        if previous is not None and int(row["seq"]) != int(previous["seq"]) + 1:
            previous = None
            moved_before = False
        flags = int(row["flags"])
        moved = row["steps"] > 0
        if previous is not None and flags & FLAG_ACCEL_VALID and \
                int(previous["flags"]) & FLAG_ACCEL_VALID:
            change = math.dist((row["accel_x_g"], row["accel_y_g"], row["accel_z_g"]),
                               (previous["accel_x_g"], previous["accel_y_g"],
                                previous["accel_z_g"]))
            moved = moved or change > MOVED_G
        if flags & (FLAG_USB_POWER | FLAG_CHARGING):
            row["state"] = "charging"
        elif moved or moved_before:
            row["state"] = "worn"
        else:
            row["state"] = "still"
        moved_before = moved
        previous = row


def when(row: dict[str, Any]) -> str:
    if not int(row["flags"]) & FLAG_TIME_VALID:
        return f"uptime {int(row['uptime_s'])} s"
    return dt.datetime.fromtimestamp(int(row["local_epoch"]), dt.timezone.utc) \
        .strftime("%Y-%m-%d %H:%M")


def summarise(rows: list[dict[str, Any]], room: float | None) -> None:
    rows = [r for r in rows if int(r["flags"]) & FLAG_ENVIRONMENT_VALID]
    if not rows:
        print("No records with a sensor reading.")
        return
    classify(rows)
    print(f"{len(rows)} minutes, {when(rows[0])} to {when(rows[-1])}")
    print()
    header = f"{'state':<9} {'minutes':>7} {'temp C':>7} {'min':>6} {'max':>6} " \
             f"{'RH %':>6} {'die C':>6}"
    if room is not None:
        header += f" {'offset':>7} {'RH at room':>10}"
    print(header)
    for state in ("still", "worn", "charging"):
        group = [r for r in rows if r["state"] == state]
        if not group:
            continue
        temps = [r["temperature_c"] for r in group]
        mean_t = sum(temps) / len(temps)
        mean_rh = sum(r["humidity_pct"] for r in group) / len(group)
        die_readings = [
            r["accel_temp_c"] for r in group if int(r["flags"]) & FLAG_ACCEL_VALID
        ]
        die_cell = (
            f"{sum(die_readings) / len(die_readings):>6.1f}"
            if die_readings else f"{'-':>6}"
        )
        line = f"{state:<9} {len(group):>7} {mean_t:>7.2f} {min(temps):>6.2f} " \
               f"{max(temps):>6.2f} {mean_rh:>6.1f} {die_cell}"
        if room is not None:
            line += f" {mean_t - room:>+7.2f} {humidity_at(mean_t, mean_rh, room):>10.1f}"
        print(line)
    print()
    print("The last 10 minutes:")
    for r in rows[-10:]:
        print(f"  {when(r)}  {r['state']:<8} {r['temperature_c']:6.2f} C "
              f"{r['humidity_pct']:5.1f} %  steps {int(r['steps'])}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("port", nargs="?", help="watch USB serial port, e.g. COM27")
    parser.add_argument("--csv", type=Path, default=Path("climate_log.csv"),
                        help="file to write (with a port) or read (without)")
    parser.add_argument("--room", type=float,
                        help="reference room temperature, C, for offsets")
    args = parser.parse_args()

    if args.port:
        lines = read_from_watch(args.port)
        args.csv.write_text("\n".join(lines) + "\n", encoding="utf-8")
        print(f"Saved {max(0, len(lines) - 1)} records to {args.csv}")
    elif not args.csv.exists():
        parser.error("give the watch's port, or --csv with a saved log")

    with args.csv.open(newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        fieldnames = set(reader.fieldnames or ())
        missing = [col for col in REQUIRED_COLUMNS if col not in fieldnames]
        if missing:
            raise SystemExit(
                f"{args.csv} is missing required climate-log columns: {', '.join(missing)}"
            )
        rows: list[dict[str, Any]] = [
            {k: float(v or 0) for k, v in row.items() if k} for row in reader
        ]
    summarise(rows, args.room)
    return 0


if __name__ == "__main__":
    sys.exit(main())
