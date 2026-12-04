#!/usr/bin/env python3
"""fit_level.py <feat_r1.json> <feat_r7.json> <out.json>: CC11 (wind) as a function of pitch and IRCAM dynamic so that the modelled flute
reaches the IRCAM level. Level = total power (dB) of the dry mono sustain window. Fit pitches only; held-out pitches are checked by render.
Mic config: 'mix' (default 127/0/2) when the wind can reach the target in [WMIN, WMAX], otherwise 'all' (CC109-111 = 127)."""
import json, sys
import numpy as np
WMIN, WMAX = 12, 125
f1 = json.load(open(sys.argv[1])); f7 = json.load(open(sys.argv[2])); feat = {**f1, **f7}
FIT = [60, 67, 72, 79, 84]; D = [30, 55, 80, 105]; C = [30, 55, 80, 105, 127]
def L(k): return feat[k]["level"]
def curve(cfg, p):
    y = np.array([L(f"V-{cfg}|{p}|{c}") for c in C])
    sl = (y[1] - y[0]) / (C[1] - C[0])
    def inv(t):  # wind that gives level t (piecewise linear, linear extrapolation below 30 with the first slope)
        if t < y[0]: return C[0] + (t - y[0]) / max(sl, 0.2)
        return float(np.interp(t, y, C)) if t <= y[-1] else 999.0
    return inv, y
res = {}
for p in FIT:
    for d in D:
        t = L(f"IR|{p}|{d}"); row = {"ir_level": t}
        for cfg in ("mix", "all"):
            inv, y = curve(cfg, p); row[cfg] = inv(t)
        use = "mix" if WMIN <= row["mix"] <= WMAX else "all"
        row["cfg"] = use; row["cc11"] = int(round(min(127, max(0, row[use])))); res[f"{p}|{d}"] = row
        print(f"p{p} d{d}: IR {t:6.1f} dB  mix->CC11 {row['mix']:6.1f}  all->CC11 {row['all']:6.1f}  use {use} {row['cc11']}")
json.dump(res, open(sys.argv[3], "w"), indent=1)
