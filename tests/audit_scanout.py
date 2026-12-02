#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Check the ESP-IDF monitor output or a timestamped Mac mini soak log."""
import argparse
import json
from pathlib import Path
import re
import sys

ANSI = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
SCENE = re.compile(r"I \((\d+)\) apotris: Presenting (\w+)")
FRAME = re.compile(
    r"I \((\d+)\) apotris: Frame submission (\w+) [\d.]+ fps, panel ([\d.]+) Hz, "
    r"(\d+) missed scans, .*?max ([\d.]+) ms"
)
FATAL = re.compile(
    r"Guru Meditation|panic'ed|assert failed|Task watchdog got triggered|"
    r"stack canary watchpoint|brownout detector was triggered|underrun happens|\[soak\] serial disconnected",
    re.IGNORECASE,
)


def audit(lines, minimum_seconds, panel_hz):
    failures = []
    scene, previous = None, None
    last_uptime = None
    game_time = 0
    game_windows = 0
    windows = 0
    misses = 0
    peak = 0.0
    panel_rates = set()

    for number, line in enumerate(lines, 1):
        line = ANSI.sub("", line)
        if FATAL.search(line):
            failures.append(f"line {number}: {line.strip()}")
        if "tab5tris: Tab5tris " in line and last_uptime is not None:
            failures.append(f"line {number}: firmware restarted during capture")
        marker = SCENE.search(line)
        if marker:
            scene_start = int(marker[1])
            scene = marker[2]
            previous = scene_start if last_uptime is None or scene_start >= last_uptime else None
        match = FRAME.search(line)
        if not match:
            continue
        when, this_scene, hz, missed, maximum = match.groups()
        when, hz, missed, maximum = int(when), float(hz), int(missed), float(maximum)
        if last_uptime is not None and when <= last_uptime:
            failures.append(f"line {number}: device uptime went backwards")
        last_uptime = when
        if this_scene == scene and previous is not None:
            gap = when - previous
            if hz > 0 and gap > 287_000 / hz + 500:
                failures.append(f"line {number}: {gap} ms between {scene} reports")
            if scene == "game":
                game_time += max(gap, 0)
        scene, previous = this_scene, when
        windows += 1
        game_windows += this_scene == "game"
        misses += missed
        peak = max(peak, maximum)
        panel_rates.add(hz)
        if panel_hz is not None and abs(hz - panel_hz) > 0.1:
            failures.append(f"line {number}: measured {hz:.2f} Hz, expected {panel_hz:.2f} Hz")
        if hz <= 0 or maximum > 1000 / hz:
            failures.append(f"line {number}: {maximum:.2f} ms exceeded the measured frame budget")

    if misses:
        failures.append(f"{misses} missed scans in the capture")
    if not game_windows:
        failures.append("no gameplay samples")
    if game_time < minimum_seconds * 1000:
        failures.append(f"{game_time / 1000:.2f} s of gameplay, expected at least {minimum_seconds:g} s")
    return {
        "status": "fail" if failures else "pass",
        "windows": windows,
        "game_windows": game_windows,
        "game_seconds": game_time / 1000,
        "missed_scans": misses,
        "peak_frame_ms": peak,
        "panel_hz": sorted(panel_rates),
        "failures": failures,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", help="log file or - for standard input")
    parser.add_argument("--minimum-seconds", type=float, default=1800, help="minimum measured gameplay duration")
    parser.add_argument("--panel-hz", type=float, help="expected refresh rate for the installed panel")
    args = parser.parse_args()
    if args.log == "-":
        report = audit(sys.stdin, args.minimum_seconds, args.panel_hz)
    else:
        with Path(args.log).open(encoding="utf-8", errors="replace") as log:
            report = audit(log, args.minimum_seconds, args.panel_hz)
    print(json.dumps(report, indent=2))
    return int(report["status"] != "pass")


if __name__ == "__main__":
    sys.exit(main())
