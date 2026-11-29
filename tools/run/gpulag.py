#!/usr/bin/env -S uv run --script
"""Where a big submit's replay spends the time until its first part reaches the GPU, from a MKW_SIMTRACE file.

Why: with a GPU as slow as the replay each millisecond the GPU starts earlier is a millisecond off the frame (framesim
--lag-cut, 28/11/2026); in build/cap/race2pl the GPU began 3.3 ms after the replay started a big submit, and the marks
below told the uniform snapshot (1.85 ms) and the head's first 64 draws (1.3 ms) apart.

Marks (runtime): rb replay start; m0 mirror begun; u1/u2/u3 uniform ranges collected, sorted, merged and resolved; ub
snapshot copied (with MKW_USNAP_SPLIT its first batch); u4 the whole snapshot joined; he serial head ends; pk prescan and slot check done; c0 chunks out; sp a part goes (first one);
s0 recorder caught up; su uploads flushed; sq prologue made (shadow sync, mirror copies); s1 past the write-back
wait; s2 holding the queue; gpu the simulated GPU's run (MKW_GPU_SIM). Only submits over --draws draws whose GPU was
idle when they came (else the start is the previous one's end).

Usage: uv run tools/run/gpulag.py TRACE [--draws 1000]
"""

from __future__ import annotations

import argparse
import statistics

MARKS = ("rb", "m0", "u1", "u2", "u3", "ub", "u4", "he", "pk", "c0", "sp", "s0", "su", "sq", "s1", "s2")
STEPS = [("rb", "m0"), ("m0", "u1"), ("u1", "u2"), ("u2", "u3"), ("u3", "ub"), ("ub", "sp"), ("sp", "s0"),
         ("s0", "su"), ("su", "sq"), ("sq", "s1"), ("s1", "s2"), ("s2", "gs"), ("rb", "gs"),
         ("ub", "he"), ("he", "pk"), ("pk", "c0"), ("rb", "u4")]


def main() -> int:
    ap = argparse.ArgumentParser(description=(__doc__ or "").split("\n\n")[0])
    ap.add_argument("trace")
    ap.add_argument("--draws", type=int, default=1000)
    a = ap.parse_args()
    ev: dict[int, dict[str, int]] = {}
    with open(a.trace) as f:
        for line in f:
            p = line.rstrip("\n").split("\t")
            if len(p) < 6 or p[0] == "ns":
                continue
            ns, e, fence = int(p[0]), p[1], int(p[3])
            d = ev.setdefault(fence, {})
            if e == "gpu":
                d["gs"], d["ge"] = int(p[4]), int(p[5])
            elif e == "gpd":
                d["draws"] = int(p[4])
            elif e in MARKS:
                d.setdefault(e, ns)
    rows, prev_end = [], 0
    for fence in sorted(ev):
        d = ev[fence]
        if "gs" not in d or "rb" not in d:
            continue
        idle = d["gs"] > prev_end + 1000
        prev_end = d["ge"]
        if d.get("draws", 0) > a.draws and idle:
            rows.append(d)
    print(f"{len(rows)} submits over {a.draws} draws with the GPU idle; medians, ms")
    for x, y in STEPS:
        xs = [(d[y] - d[x]) / 1e6 for d in rows if x in d and y in d]
        if xs:
            print(f"  {x:>2} -> {y:<2} {statistics.median(xs):6.2f}  (p25 {statistics.quantiles(xs, n=4)[0]:.2f}, "
                  f"p75 {statistics.quantiles(xs, n=4)[2]:.2f}, n {len(xs)})" if len(xs) > 1 else
                  f"  {x:>2} -> {y:<2} {xs[0]:6.2f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
