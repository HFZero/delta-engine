#!/usr/bin/env python3
"""Stage 8 plan: replicate Hosokawa Vertical Song fragment (Fabbriciani YT recording, 2:54.4-3:02.4) on V_Fl_1. Reads the reference only to derive pitch / level contour / vibrato
(numbers, no audio kept). usage: plan_s8.py <ref wav> <out plan.json> <out ref.json>"""
import json, sys, os
import numpy as np
sys.path.insert(0, os.path.dirname(__file__)); import rule
from ref_levels_lib import load, kw
wav, outp, refp = sys.argv[1:4]; T0 = 174.4
x, sr = load(wav); y = kw(x, sr); H = int(0.02 * sr); n = int(0.06 * sr)
t = np.arange(0, 8.0, 0.02); L = np.array([10 * np.log10(np.mean(y[int((T0 + a) * sr):int((T0 + a) * sr) + n] ** 2) + 1e-12) - 0.691 for a in t])
Ls = np.convolve(np.pad(L, 2, mode="edge"), np.ones(5) / 5, "valid")
NOTES = [("A", 77, 0.30, 2.95, 0), ("B", 73, 4.45, 6.65, 100)]   # id, midi, start s, end s, CC1 (vibrato depth: A none, B 5.5 Hz ~8 cents -> CC1 100 ~ 6 cents)
Lmax = max(Ls[int(a / 0.02):int(b / 0.02)].max() for _, _, a, b, _ in NOTES); WMAX = 105
cells = []; ref = {"Lmax": float(Lmax), "t": t.tolist(), "L": Ls.tolist(), "notes": []}
for nid, p, a, b, c1 in NOTES:
    c = rule._L["curves"][str(p)]; lv = c["levels_mix"]; w = c["winds"]
    top = float(np.interp(WMAX, w, lv)); seg = Ls[int(a / 0.02):int(b / 0.02)]
    target = top + (seg - Lmax)                            # model level (dry mono dB scale of the rule) for each 20 ms
    lane = [int(np.clip(round(float(np.interp(v, lv, w))), 12, 127)) for v in target[::1]]
    lane50 = lane                                           # 20 ms = 50 Hz
    cells.append({"id": nid, "token": "V_Fl_1", "pitch": p, "vel": 64, "dur": b - a, "cc": {11: lane50[0], 1: c1, 88: 24, 90: 80}, "lane": {"cc": 11, "values": lane50}, "slot": b - a + 5.0})
    ref["notes"].append({"id": nid, "pitch": p, "start": a, "end": b, "cc1": c1, "wind_min": min(lane), "wind_max": max(lane), "floor_clamped_frac": float(np.mean(np.array(lane) <= 12))})
json.dump({"cells": cells, "tail": 4, "master": True}, open(outp, "w")); json.dump(ref, open(refp, "w"))
print(ref["notes"])
