"""Report RK3566 job-slot occupancy; requires the perfetto Python package."""

import argparse
import re
from collections import defaultdict
from pathlib import Path
from statistics import median

from perfetto.trace_processor import TraceProcessor


def union_duration(intervals):
    total = 0
    last_end = 0
    for start, end in sorted(intervals):
        total += max(0, end - max(start, last_end))
        last_end = max(end, last_end)
    return total


def analyze(trace, log):
    with TraceProcessor(trace=str(trace)) as db:
        ticks = list(db.query("""
            select s.ts, p.pid, t.utid from slice s
            join thread_track track on track.id = s.track_id
            join thread t using (utid)
            join process p using (upid)
            where s.name = 'DX_Tick' and s.dur > 0 and p.name = 'com.opende.deusex:game'
            order by s.ts
        """))
        if log:
            # The runner uses logcat -v monotonic. Keep entire tick intervals
            # inside its measurement window, excluding the warmup and release.
            line = next((line for line in log.read_text(encoding="utf-8-sig").splitlines()
                         if f"label={trace.stem} n=" in line), None)
            if not line:
                raise ValueError(f"No completed bench result for {trace.stem}")
            match = re.search(r" n=(\d+) .*?frame\[mean=([\d.]+)", line)
            if not match:
                raise ValueError("Bench result has no frame count or mean interval")
            end = float(line.split()[0])
            start = end - int(match[1]) * float(match[2]) / 1000
            offsets = [r.delta for r in db.query("""
                select ts - clock_value as delta from clock_snapshot where clock_name = 'MONOTONIC'
            """)]
            if not offsets or max(offsets) - min(offsets) > 1_000_000:
                raise ValueError("Missing or inconsistent monotonic clock mapping")
            delta = median(offsets)
            ticks = [r for r in ticks if start * 1e9 + delta <= r.ts < end * 1e9 + delta]
            if len(ticks) < int(match[1]) - 2:
                raise ValueError("Trace does not cover the measured walk")
        if len(ticks) < 2 or len({r.utid for r in ticks}) != 1:
            raise ValueError("Expected complete tick intervals from one game thread")
        pid, start, end = ticks[0].pid, ticks[0].ts, ticks[-1].ts
        pending = {}
        intervals = defaultdict(list)
        for r in db.query("""
            select ts, name, extract_arg(arg_set_id, 'kctx_tgid') pid,
                   extract_arg(arg_set_id, 'kctx_id') ctx, extract_arg(arg_set_id, 'jobslot') slot
            from ftrace_event where name in ('mali_JM_SUBMIT', 'mali_JM_JOB_DONE')
            order by ts
        """):
            key = r.pid, r.ctx, r.slot
            if r.name == "mali_JM_SUBMIT":
                if key in pending:
                    raise ValueError("Ambiguous job pairing: multiple submissions per context/slot")
                pending[key] = r.ts
            else:
                # A job already in flight at trace start may finish in our window.
                submitted = pending.pop(key, start)
                a, b = max(start, submitted), min(end, r.ts)
                if a < b:
                    intervals[r.pid, r.slot].append((a, b))
        for (owner, _, slot), ts in pending.items():
            if ts < end:
                intervals[owner, slot].append((max(start, ts), end))
        game = [span for (owner, _), spans in intervals.items() if owner == pid for span in spans]
        if not game:
            raise ValueError("No Mali job intervals for the game in this window")
        n = len(ticks) - 1
        print(f"{trace.name}: {n} tick intervals, mean wall {(end-start)/n/1e6:.3f} ms")
        groups = [(f"game slot {slot}", spans) for (owner, slot), spans in sorted(intervals.items())
                  if owner == pid]
        groups.extend([("game any slot", game), ("all processes", sum(intervals.values(), []))])
        for label, spans in groups:
            occupied = union_duration(spans)
            print(f"{label}: {occupied/n/1e6:.3f} ms/interval, {100*occupied/(end-start):.1f}% wall")
        running = [(max(start, r.ts), min(end, r.ts + r.dur)) for r in db.query(f"""
            select ts, dur from thread_state where utid = {ticks[0].utid} and state = 'Running'
            and dur > 0 and ts < {end} and ts + dur > {start}
        """)]
        if running:
            cpu = union_duration(running)
            jobs = union_duration(game)
            either = union_duration(running + game)
            overlap = cpu + jobs - either
            scale = n * 1e6
            print("mean ms/interval: "
                  f"main running alone={(cpu-overlap)/scale:.3f}, "
                  f"game job pending alone={(jobs-overlap)/scale:.3f}, "
                  f"both={overlap/scale:.3f}, neither={(end-start-either)/scale:.3f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--log", type=Path, help="monotonic bench log whose label matches the trace filename")
    args = parser.parse_args()
    analyze(args.trace, args.log)
