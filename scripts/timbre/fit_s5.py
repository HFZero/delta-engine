#!/usr/bin/env python3
"""fit_s5.py <run dir> <out.json>: envelope of the modelled flute (r17: pitch x vel x wind) vs IRCAM Ord (r16), per pitch and IRCAM dynamic.
Envelope = 5 ms RMS in dB re the steady level (0.8-1.3 s after the note-on); distance = rms difference (dB) over the attack (-0.02..0.3 s) and release (1.5..1.9 s).
Per (pitch, dyn): the model wind comes from the stage-2 level rule (rule.cc11), the velocity is chosen by minimal envelope distance. numpy only."""
import json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))
from lib import read_wav
import rule
R, OUT = sys.argv[1:3]; sr = 48000; H = int(0.005 * sr)
def load(d, tok):
    ix = {c["id"]: c for c in json.load(open(f"{d}/index.json"))["cells"]}; return ix, read_wav(f"{d}/{tok}.wav").mean(1)
ixI, wI = load(f"{R}/r16", "IR_Fl_Cls"); ixM, wM = load(f"{R}/r17", "V_Fl_1")
def env(w, c):
    on = c["on"]; x = w[on - int(0.05 * sr): on + int(2.0 * sr)]; n = len(x) // H
    r = np.sqrt((x[:n * H].reshape(n, H) ** 2).mean(1) + 1e-12); t = (np.arange(n) + 0.5) * H / sr - 0.05
    st = r[(t > 0.8) & (t < 1.3)].mean(); return t, 20 * np.log10(r / st), 20 * np.log10(st)
def metrics(t, e):
    peak = e[(t > 0) & (t < 0.3)].max(); a90 = t[(t > 0) & (e > -1)][0] if np.any((t > 0) & (e > -1)) else np.nan
    a_low = t[(t > 0) & (e > -10)][0] if np.any((t > 0) & (e > -10)) else np.nan
    rel = t > 1.5; r20 = t[rel][e[rel] < -20][0] - 1.5 if np.any(e[rel] < -20) else np.nan
    return {"peak_db": float(peak), "t_minus10": float(a_low), "t_minus1": float(a90), "rel_minus20": float(r20)}
def dist(e1, e2, t):
    m = ((t > 0) & (t < 0.3)) | ((t > 1.5) & (t < 1.9)); return float(np.sqrt(np.mean((np.maximum(e1[m], -40) - np.maximum(e2[m], -40)) ** 2)))
P = list(range(60, 85, 4)); V = (20, 40, 56, 64, 72, 88, 100, 127); W = (30, 60, 90, 127); D = {20: 30, 60: 60, 100: 100}  # IRCAM CC1 -> rule dynamic
res = {"cells": {}, "best": {}}
for p in P:
    for cc, d in D.items():
        ti, ei, _ = env(wI, ixI[f"IR|{p}|{cc}|0"]); mi = metrics(ti, ei)
        wt = rule.cc11(p, d); w = min(W, key=lambda x: abs(x - wt)); row = {}
        for v in V:
            tm, em, lv = env(wM, ixM[f"M|{p}|{v}|{w}"]); row[v] = {**metrics(tm, em), "dist": dist(ei, em, tm), "level_db": float(lv)}
        vb = min(row, key=lambda v: row[v]["dist"])
        res["cells"][f"{p}|{cc}"] = {"ircam": mi, "wind_rule": wt, "wind_used": w, "model": row, "best_vel": vb}
for cc in D:
    print(f"== IRCAM CC1 {cc}")
    print("pitch ircam(peak,t-10ms,t-1ms,rel20)   | best vel | dist@v: " + " ".join(f"v{v}" for v in V))
    for p in P:
        c = res["cells"][f"{p}|{cc}"]; m = c["ircam"]
        print(p, "%.1f %.3f %.3f %.3f" % (m["peak_db"], m["t_minus10"], m["t_minus1"], m["rel_minus20"]), "| %3d |" % c["best_vel"], " ".join("%.1f" % c["model"][v]["dist"] for v in V))
# summary: best velocity vs pitch/dyn; mean distance at fixed vel 100 vs best
for cc in D:
    d100 = np.mean([res["cells"][f"{p}|{cc}"]["model"][100]["dist"] for p in P]); db = np.mean([res["cells"][f"{p}|{cc}"]["model"][res["cells"][f"{p}|{cc}"]["best_vel"]]["dist"] for p in P])
    print(f"cc{cc}: mean envelope distance vel100 {d100:.2f} dB -> best vel {db:.2f} dB")
json.dump(res, open(OUT, "w"), indent=1)
