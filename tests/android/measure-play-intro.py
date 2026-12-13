"""Measure Play Intro on a 640x480 RK3566. Start on the game's main menu.

    python tests/android/measure-play-intro.py OUTPUT --serial 192.168.1.2:5555
    python tests/android/measure-play-intro.py OUTPUT --analyze-only
    python tests/android/measure-play-intro.py OUTPUT --analyze-only --cut-s 12.5 41.2

Leaves video options unchanged. Captures actual presentation times, not engine
FPS. Use a fresh output directory per run and identical options across runs.
Optional cut times are seconds from the first presentation after the load.
"""

import argparse
from bisect import bisect_left, bisect_right
import csv
import json
import math
from pathlib import Path
import subprocess
import time


COMMAND = "/sdcard/OpenDE/debug_cmd.txt"
STATE = "/sdcard/Android/data/com.opende.deusex/files/debug_state.json"


def capture(out, serial):
    def shell(command):
        return subprocess.check_output(
            ["adb", "-s", serial, "shell", command], text=True, timeout=15
        ).strip()

    layers = shell("dumpsys SurfaceFlinger --list").splitlines()
    layer, = [name for name in layers if "OpenDEActivity](BLAST)" in name]
    query_map = (
        f"if [ ! -e {COMMAND} ]; then echo exec mapname > /sdcard/OpenDE/intro_map.next "
        f"&& mv /sdcard/OpenDE/intro_map.next {COMMAND}; fi"
    )
    if shell(f"if [ -e {COMMAND} ]; then echo busy; fi") == "busy":
        raise ValueError("Another debug command is pending")
    previous_state = shell(f"if [ -s {STATE} ]; then cat {STATE}; fi")
    shell(query_map)
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        time.sleep(0.2)
        try:
            raw = shell(f"if [ -s {STATE} ]; then cat {STATE}; fi")
            if raw == previous_state:
                continue
            state = json.loads(raw)
        except ValueError:
            continue
        if state.get("execOut", "").lower() == "dxonly" and state["res"] == [640, 480]:
            break
    else:
        raise ValueError("Expected the 640x480 DXOnly menu before Play Intro")

    seen = set()
    previous = set()
    states = []
    period = None
    wraps = 0
    started = returned = False
    start = time.monotonic()
    try:
        while time.monotonic() - start < 360:
            lines = shell(
                f"dumpsys SurfaceFlinger --latency '{layer}'; cat {STATE}; {query_map}"
            ).splitlines()
            interval = int(lines[0])
            if interval <= 0 or period not in (None, interval):
                raise ValueError("Invalid or changing refresh period")
            period = interval
            stamps = set()
            for line in lines[1:]:
                fields = line.split()
                if len(fields) == 3 and fields[1].isdigit():
                    stamp = int(fields[1])
                    if 0 < stamp < 2**63 - 1:
                        stamps.add(stamp)
            if not stamps:
                raise ValueError("The game layer no longer reports presentations")
            if previous and not previous.intersection(stamps):
                wraps += 1
                raise ValueError("SurfaceFlinger history lost overlap; discard this run")
            previous = stamps
            seen.update(stamps)
            # The debug bridge unlinks the command before it finishes writing JSON.
            try:
                state = json.loads(next(line for line in lines if line.startswith("{")))
            except (ValueError, StopIteration):
                continue
            states.append(dict(t=time.monotonic() - start, sf=max(stamps), **state))
            name = state.get("execOut", "").lower()
            if len(states) == 1:
                if name != "dxonly":
                    raise ValueError("Menu changed before the tap")
                shell("input tap 320 257")
            if name == "00_intro":
                started = True
            elif started and name == "dxonly":
                returned = True
                break
            if not started and time.monotonic() - start > 20:
                raise ValueError("Play Intro did not load 00_Intro")
            time.sleep(0.5)
    finally:
        (out / "present-ns.txt").write_text("\n".join(map(str, sorted(seen))))
        (out / "map-states.json").write_text(json.dumps(states))
        (out / "capture.json").write_text(json.dumps(dict(
            period=period, layer=layer, wraps=wraps, started=started, returned=returned
        )))


def metrics(deltas, duration_ns, refresh):
    duration = duration_ns / 1e9
    p95 = sorted(deltas)[math.ceil(len(deltas) * .95) - 1] / 1e6 if deltas else None
    return dict(intervals=len(deltas), seconds=duration, fps=len(deltas) / duration,
                p95_ms=p95,
                long_intervals=sum(delta >= 1.5 * refresh for delta in deltas))


def analyze(out, cuts=()):
    capture_info = json.loads((out / "capture.json").read_text())
    if not capture_info["started"] or not capture_info["returned"] or capture_info["wraps"]:
        raise ValueError("Missing full uninterrupted dxonly -> 00_Intro -> dxonly capture")
    rows = json.loads((out / "map-states.json").read_text())
    maps = [r["execOut"].lower() for r in rows]
    first = maps.index("00_intro")
    last = len(maps) - 1 - maps[::-1].index("00_intro")
    if (maps[0] != "dxonly" or maps[-1] != "dxonly" or
            any(r["execOut"].lower() != "00_intro" or r["res"] != [640, 480]
                for r in rows[first:last + 1])):
        raise ValueError("Unexpected map or resolution during the intro")
    stamps = list(map(int, (out / "present-ns.txt").read_text().split()))
    if not stamps or sorted(set(stamps)) != stamps:
        raise ValueError("Invalid presentation history")
    refresh = capture_info["period"]

    def transition(low, high, minimum):
        # Map queries bracket the load. Trim the load stall itself, never a
        # stall at a camera cut inside the playback interval.
        candidates = range(max(1, bisect_left(stamps, low)), bisect_right(stamps, high))
        idx = max(candidates, key=lambda i: stamps[i] - stamps[i - 1])
        gap = stamps[idx] - stamps[idx - 1]
        if gap < minimum:
            raise ValueError("Ambiguous map transition; inspect the raw timestamps")
        return idx, gap / 1e6

    start, load_in = transition(rows[0]["sf"], rows[first]["sf"] + 2 * refresh, 350_000_000)
    stop, load_out = transition(rows[max(first, last - 1)]["sf"], rows[-1]["sf"], 75_000_000)
    playback = stamps[start:stop]
    if len(playback) < 2:
        raise ValueError("No playback between map transitions")
    deltas = [b - a for a, b in zip(playback, playback[1:])]
    for cut in cuts:
        if not math.isfinite(cut) or not 0 < cut < (playback[-1] - playback[0]) / 1e9:
            raise ValueError(f"Cut outside playback: {cut} s")
    total = metrics(deltas, playback[-1] - playback[0], refresh)
    longest = max(deltas)
    total["max_interval_ms"] = longest / 1e6
    total["max_interval_end_s"] = (playback[deltas.index(longest) + 1] - playback[0]) / 1e9
    windows = []
    for second in range(0, math.ceil(total["seconds"]), 5):
        begin = playback[0] + second * 10**9
        end = min(begin + 5 * 10**9, playback[-1])
        # Assign an interval to the window in which its new frame appeared.
        # A stall crossing a boundary is counted once; empty windows report 0 FPS.
        left = bisect_right(playback, begin) - 1
        right = bisect_right(playback, end) - 1
        windows.append(dict(start_s=second, **metrics(deltas[left:right], end - begin, refresh)))
    with (out / "windows-5s.csv").open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(windows[0]))
        writer.writeheader()
        writer.writerows(windows)
    if cuts:
        cut_rows = []
        for cut in sorted(set(cuts)):
            center = playback[0] + round(cut * 1e9)
            begin = max(playback[0], center - 10**9)
            end = min(playback[-1], center + 10**9)
            left = bisect_right(playback, begin) - 1
            right = bisect_right(playback, end) - 1
            # Cadence counts arrivals. The longest wait also includes a frame
            # that was already on screen and remained there past the window end.
            overlapping = deltas[left:bisect_left(playback, end)]
            cut_rows.append(dict(cut_s=cut, start_s=(begin - playback[0]) / 1e9,
                                 **metrics(deltas[left:right], end - begin, refresh),
                                 max_overlapping_ms=max(overlapping) / 1e6))
        with (out / "cuts-2s.csv").open("w", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=list(cut_rows[0]))
            writer.writeheader()
            writer.writerows(cut_rows)
    total.update(load_in_ms=load_in, load_out_ms=load_out,
                 worst_full_window=min((w for w in windows if w["seconds"] == 5),
                                       key=lambda w: w["fps"], default=None))
    result = json.dumps(total, indent=2)
    (out / "playback.json").write_text(result)
    print(result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--serial", default="192.168.1.2:5555")
    parser.add_argument("--analyze-only", action="store_true")
    parser.add_argument("--cut-s", nargs="+", type=float, default=[], metavar="SECONDS",
                        help="measure ±1 s around each supplied internal cut")
    args = parser.parse_args()
    if not args.analyze_only:
        args.output.mkdir(parents=True)
        capture(args.output, args.serial)
    analyze(args.output, args.cut_s)
