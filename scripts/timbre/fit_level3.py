#!/usr/bin/env python3
"""fit_level3.py <feat_r10.json> <ir_feat.json>... <out.json>: per-semitone level rule (C4..C6). r10 = calibration (cells C-<mix|all>|p|c, analysed 0.4..1.3 s),
the IRCAM sustain levels IR|p|d of all other feature files give the target T(d) = isotonic (monotone in d) mean over all pitches.
Per pitch: mic config 'mix' if the wind reaches T(105) with CC11 <= 125, else 'all'; CC11 for d in 30/55/80/105 is the inverse of the rendered level curve
(piecewise linear in c, linear extrapolation below the lowest wind). The stored curves also give CC11 for any target level (crescendo lanes, shorts)."""
import json, os, sys
import numpy as np
cal = json.load(open(sys.argv[1])); irs = {}
for a in sys.argv[2:-1]: irs.update(json.load(open(a)))
out = sys.argv[-1]; D = [int(x) for x in os.environ.get("DYN", "30,55,80,105").split(",")]; C = [15, 30, 60, 90, 127]; P = list(range(60, 85))
raw = [np.mean([v["level"] for k, v in irs.items() if k.startswith("IR|") and k.endswith(f"|{d}")]) for d in D]
def pav(y):
    y = list(y); w = [1] * len(y); i = 0
    while i < len(y) - 1:
        if y[i] > y[i + 1]: y[i:i + 2] = [(y[i] * w[i] + y[i + 1] * w[i + 1]) / (w[i] + w[i + 1])]; w[i:i + 2] = [w[i] + w[i + 1]]; i = max(i - 1, 0)
        else: i += 1
    return np.repeat(y, w)
T = dict(zip(D, pav(raw))); print("IRCAM mean level", [round(x, 1) for x in raw], "-> target", {d: round(v, 1) for d, v in T.items()})
curves = {}; table = {}; flags = []
def inv(y, t):
    if t < y[0]: return C[0] + (t - y[0]) / max((y[1] - y[0]) / (C[1] - C[0]), 0.1)
    return float(np.interp(t, y, C)) if t <= y[-1] else 999.0
for p in P:
    cy = {n: np.array([cal[f"C-{n}|{p}|{c}"]["level"] for c in C]) for n in ("mix", "all")}
    cfg = "mix" if inv(cy["mix"], T[D[-1]]) <= 125 else "all"; y = cy[cfg]
    row = [inv(y, T[d]) for d in D]
    if min(row) < 8 or max(row) > 127: flags.append((p, cfg, [round(x) for x in row]))
    curves[p] = {"cfg": cfg, "winds": C, "levels": [float(v) for v in y], "levels_mix": [float(v) for v in cy["mix"]], "levels_all": [float(v) for v in cy["all"]]}; table[p] = [int(round(min(127, max(8, v)))) for v in row]
    print(p, cfg, table[p])
print("out of reach (clamped):", flags)
json.dump({"target": {str(d): v for d, v in T.items()}, "table": {str(p): table[p] for p in P}, "curves": {str(p): curves[p] for p in P}, "dyn": D}, open(out, "w"), indent=1)
