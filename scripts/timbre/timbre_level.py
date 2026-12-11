#!/usr/bin/env python3
"""Level change of a Sample Modeling string part by (pitch x CC91): measurement and fit for the timbre resolver's level table.

The resolver (delta-midi, packages/midi-host/src/timbre_resolver.ts) compensates the level change that the Timbral Shaping bar
CC causes with the part trim. That change depends on the pitch, so the compensation is a table, one file per dictionary:
delta-midi `profiles/timbre_level/<dictionary>.json`  {"cc":91,"pitches":[..],"values":[..],"db":[[..]]}  (dB re CC91 64 at the same pitch).

Same script for every SM string (tokens SM_Vn_Solo, SM_Va_Solo, SM_Vc_Solo, SM_Cb_Solo); one pass per instrument:
  timbre_level.py plan   <token> <plan.json> [--grid | --verify] [--lo 55 --hi 100 --step 3] [--cc 91] [--values 0,32,64,96,127]
  python3 render.py <socket> <plan.json> <outdir>          (scratch engine, the live engine is not touched; see timbre_level_run.sh)
  timbre_level.py fit    <plan.json> <outdir> <table.json> [--dictionary violin]
  timbre_level.py verify <plan.json> <outdir> <table.json>   (cells of a --verify plan are off the grid; reports the residual)
  timbre_level.py selftest
Each cell (3 repetitions, median): one sustained note (vel 100, CC11 80, vibrato CC1 0, CC90 64, the bar CC at the cell value, 2.0 s); level = RMS dB of the dry part over
0.7..1.7 s after the onset (the plugin's own ~250 ms CC smoothing is long over). Needs numpy only.
"""
import argparse, json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))

NEUTRAL = 64
DUR = 2.0
WIN = (0.7, 1.7)
DEFAULT_VALUES = [0, 32, 64, 96, 127]
VERIFY_VALUES = [10, 48, 80, 112]   # off the grid, so the residual is not an interpolation of the fit's own points
RANGES = {"SM_Vn_Solo": (55, 100), "SM_Va_Solo": (48, 91), "SM_Vc_Solo": (36, 81), "SM_Cb_Solo": (28, 67)}  # playable-ish, MIDI


def plan_cells(token, pitches, values, cc, reps=1):
    cells = []
    for r in range(reps):   # repetitions are spread over the whole plan (round robins, bow noise), the median is taken
        for p in pitches:
            for v in values:
                cells.append({"id": f"p{p}_c{v}_r{r}", "token": token, "ks": None, "pitch": p, "vel": 100, "dur": DUR,
                              "cc": {"11": 80, "1": 0, "90": 64, str(cc): v}})
    return cells


def cmd_plan(a):
    lo, hi = RANGES.get(a.token, (a.lo, a.hi)) if a.lo is None else (a.lo, a.hi)
    step = a.step
    if a.verify:   # shifted by half a step, so the pitches are off the grid
        pitches = list(range(lo + 1, hi, 3)) if step == 1 else list(range(lo + step // 2 + 1, hi, step)); values = VERIFY_VALUES  # step 1: on the semitone grid, only the CC values are off it
    else:
        pitches = list(range(lo, hi + 1, step)); values = [int(x) for x in a.values.split(",")]
        if NEUTRAL not in values: values.append(NEUTRAL)
        values.sort()
    json.dump({"cells": plan_cells(a.token, pitches, values, a.cc, a.reps), "tail": 0.6, "base": "none",
               "meta": {"token": a.token, "cc": a.cc, "pitches": pitches, "values": values, "verify": a.verify}}, open(a.plan, "w"))
    print(f"{len(pitches)} pitches x {len(values)} values = {len(pitches) * len(values)} cells, about {len(pitches) * len(values) * 3.0 / 60:.0f} min of audio")


def level_db(x, sr, on):
    seg = x[int((on + WIN[0]) * sr):int((on + WIN[1]) * sr)]
    return float(10 * np.log10(np.mean(seg ** 2) + 1e-14))


def measure(plan, outdir):
    from lib import read_wav
    idx = json.load(open(os.path.join(outdir, "index.json"))); sr = idx["sr"]
    tok = plan["meta"]["token"]; w = read_wav(os.path.join(outdir, tok + ".wav")); mono = w.mean(axis=1)
    by = {c["id"]: c for c in idx["cells"]}
    acc = {}
    for c in plan["cells"]:
        i = by[c["id"]]; acc.setdefault((c["pitch"], list(c["cc"].values())[-1]), []).append(level_db(mono, sr, i["on"] / sr))
    return {k: float(np.median(v)) for k, v in acc.items()}, idx.get("dropped", 0)


def build_table(levels, meta, smooth=False):
    pitches, values = meta["pitches"], meta["values"]
    db = []
    for p in pitches:
        ref = levels[(p, NEUTRAL)]
        db.append([round(levels[(p, v)] - ref, 2) for v in values])
    # a single note still scatters by about +-1 dB: a 3-point median over neighbouring pitches per CC value (neutral column stays 0)
    sm = [row[:] for row in db]
    for i in range(1, len(db) - 1):
        for j in range(len(values)):
            if smooth and values[j] != NEUTRAL: sm[i][j] = round(float(np.median([db[i - 1][j], db[i][j], db[i + 1][j]])), 2)
    return {"cc": meta["cc"], "pitches": pitches, "values": values, "db": sm, "raw_db": db}


def bilinear(t, p, v):
    def br(a, x):
        if x <= a[0]: return 0, 0, 0.0
        if x >= a[-1]: return len(a) - 1, len(a) - 1, 0.0
        i = next(k for k in range(1, len(a)) if a[k] >= x); return i - 1, i, (x - a[i - 1]) / (a[i] - a[i - 1])
    p0, p1, pk = br(t["pitches"], p); v0, v1, vk = br(t["values"], v); d = t["db"]
    lo = d[p0][v0] + (d[p0][v1] - d[p0][v0]) * vk; hi = d[p1][v0] + (d[p1][v1] - d[p1][v0]) * vk
    return lo + (hi - lo) * pk


def residuals(levels, table):
    """Measured change minus the table, per cell, with the reference at CC 64 of the table (interpolated for off-grid pitches)."""
    out = []
    for (p, v), lv in sorted(levels.items()):
        ref = levels.get((p, NEUTRAL))
        meas = lv - ref if ref is not None else None
        if meas is None: continue
        out.append((p, v, meas, bilinear(table, p, v), meas - bilinear(table, p, v)))
    return out


def cmd_fit(a):
    plan = json.load(open(a.plan)); levels, dropped = measure(plan, a.outdir)
    t = build_table(levels, plan["meta"], a.smooth)
    t.update({"token": plan["meta"]["token"], "reference": "dB re CC value 64 at the same pitch; dry part, vel 100, CC11 80, CC90 64",
              "dictionary": a.dictionary, "droppedFrames": dropped})
    json.dump(t, open(a.table, "w"), indent=1)
    spread = [max(r) - min(r) for r in zip(*t["db"])]
    print("table ->", a.table, "| range of change per CC value over pitch (dB):", dict(zip(t["values"], [round(s, 2) for s in spread])), "| dropped frames", dropped)


def cmd_verify(a):
    plan = json.load(open(a.plan)); levels, dropped = measure(plan, a.outdir); t = json.load(open(a.table))
    # the off-grid plan has no CC 64 cell: its neutral reference comes from the table's own neutral column, so use absolute levels
    # relative to the first cell of each pitch minus the table's change there
    out = []
    for p in plan["meta"]["pitches"]:
        vs = sorted(v for (pp, v) in levels if pp == p)
        offs = [levels[(p, v)] + (-bilinear(t, p, v)) for v in vs]   # level after compensation = measured - table
        m = float(np.mean(offs))
        for v, o in zip(vs, offs): out.append((p, v, o - m))
    worst = max(abs(r) for _, _, r in out)
    print("after compensation, spread over CC value per pitch (dB, relative to the pitch's mean):")
    for p in plan["meta"]["pitches"]:
        rs = [r for pp, _, r in out if pp == p]
        print(f"  MIDI {p}: {min(rs):+.2f} .. {max(rs):+.2f}")
    spread = max(max(r for pp, _, r in out if pp == p) - min(r for pp, _, r in out if pp == p) for p in plan["meta"]["pitches"])
    print(f"worst deviation from the mean {worst:.2f} dB, worst spread within a pitch {spread:.2f} dB, dropped frames {dropped}")
    print("RESULT", "OK (<= 1 dB)" if spread <= 1.0 else "ABOVE 1 dB")


def cmd_selftest(_):
    sr = 48000; rng = np.random.default_rng(1)
    t0 = {"cc": 91, "pitches": [50, 60, 70, 80], "values": [0, 32, 64, 96, 127],
          "db": [[3, 1.5, 0, -1, -1.5], [2, 1, 0, -1, -3], [4, 1.8, 0, -1.2, -2.7], [3.3, 1.2, 0, -0.9, -1.3]]}
    import tempfile
    d = tempfile.mkdtemp(); plan = {"cells": plan_cells("T", t0["pitches"], t0["values"], 91),
                                   "meta": {"token": "T", "cc": 91, "pitches": t0["pitches"], "values": t0["values"]}}
    n = int(sr * 3.0); wav = np.zeros((n * len(plan["cells"]), 2), "<f4"); cells = []
    for k, c in enumerate(plan["cells"]):
        g = 10 ** ((-20 - 0.2 * (c["pitch"] - 60) + t0["db"][t0["pitches"].index(c["pitch"])][t0["values"].index(c["cc"]["91"])]) / 20)
        s = g * np.sin(2 * np.pi * 440 * np.arange(n) / sr) * (1 + 0.01 * rng.standard_normal(n))
        wav[k * n:(k + 1) * n] = s[:, None]; cells.append({"id": c["id"], "on": k * n})
    raw = wav.tobytes(); open(os.path.join(d, "T.wav"), "wb").write(b"data" + len(raw).to_bytes(4, "little") + raw)
    json.dump({"sr": sr, "cells": cells, "dropped": 0}, open(os.path.join(d, "index.json"), "w"))
    levels, _ = measure(plan, d); t = build_table(levels, plan["meta"])
    err = max(abs(t["raw_db"][i][j] - t0["db"][i][j]) for i in range(4) for j in range(5))
    assert err < 0.15, err
    t["db"] = t["raw_db"]; assert abs(bilinear(t, 65, 80) - bilinear(t0, 65, 80)) < 0.15
    print("selftest OK, max fit error", round(err, 3), "dB")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(); sub = ap.add_subparsers(dest="c", required=True)
    p = sub.add_parser("plan"); p.add_argument("token"); p.add_argument("plan"); p.add_argument("--lo", type=int); p.add_argument("--hi", type=int)
    p.add_argument("--step", type=int, default=1); p.add_argument("--cc", type=int, default=91); p.add_argument("--values", default=",".join(map(str, DEFAULT_VALUES)))
    p.add_argument("--reps", type=int, default=2); p.add_argument("--verify", action="store_true"); p.add_argument("--grid", action="store_true"); p.set_defaults(f=cmd_plan)
    p = sub.add_parser("fit"); p.add_argument("plan"); p.add_argument("outdir"); p.add_argument("table"); p.add_argument("--dictionary", default="violin"); p.add_argument("--smooth", action="store_true"); p.set_defaults(f=cmd_fit)
    p = sub.add_parser("verify"); p.add_argument("plan"); p.add_argument("outdir"); p.add_argument("table"); p.set_defaults(f=cmd_verify)
    p = sub.add_parser("selftest"); p.set_defaults(f=cmd_selftest)
    a = ap.parse_args(); a.f(a)
