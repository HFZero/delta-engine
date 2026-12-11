#!/usr/bin/env python3
"""brass_scan.py plan <instrument> <part> <out.json> | analyse <instrument> <render dir>... -- <out.json>
Level scan of a brass / saxophone performer (scripts/brass_ks.py; dry, one note per cell, plan for scripts/timbre/render.py with "base":"none").
Same method as bassoon_scan.py. plan parts: "ord" = model (CC11, vel 64) and IRCAM Cls Ord (CC1) at CC 50/80/110;
an IRCAM token (e.g. IR_Hn_Ext) = every keyswitch layer of that part at CC1 80; pitches = PITCHES[instrument].
analyse: level of each cell = mean power 0.3..1.3 s after the onset (short techniques: 0..0.25 s) (dB re full scale, -180 = silent). Writes
  ord: per pitch and CC the model and IRCAM Ord levels and their difference (paired per note), the mean gap per CC;
  techniques["TOKEN:tech"]: median offset re IRCAM Ord at the same pitch (CC 80) and the sounding range (cells within 30 dB of Ord)."""
import json, os, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre"); sys.path.insert(0, HERE + "/..")
from brass_ks import INSTR, ks_note
PITCHES = {"horn": list(range(34, 78, 3)), "asax": list(range(49, 83, 3)), "trumpet": list(range(52, 86, 3)), "trombone": list(range(34, 74, 3))}
SHORT = ("Stac", "SlapP", "SlapU", "SlapExpl", "Kiss", "KeyC")

def plan(ins, part):
    I = INSTR[ins]; cls = next(iter(I["parts"])); oks = ks_note(I["parts"][cls], I["parts"][cls]["ks"][0][2]); c = []
    if part == "ord":
        for d in (50, 80, 110):
            for p in PITCHES[ins]:
                c.append(dict(id=f"M|Ord|{p}|{d}", token=I["model"], ks=None, pitch=p, vel=64, dur=1.6, cc={"11": d}))
                c.append(dict(id=f"I|Ord|{p}|{d}", token=cls, ks=oks, pitch=p, vel=100, dur=1.6, cc={"1": d}))
    else:
        P = I["parts"][part]
        for t in P["ks"]:
            for p in PITCHES[ins]:
                c.append(dict(id=f"I|{part}:{t[1]}|{p}|80", token=part, ks=ks_note(P, t[2]), pitch=p, vel=100, dur=1.6, cc={"1": 80}))
    return {"cells": c, "base": "none", "tail": 0.8}

def analyse(ins, dirs, out):
    from lib import read_wav
    I = INSTR[ins]; PS = PITCHES[ins]; L = {}
    for R in dirs:
        ix = json.load(open(R + "/index.json")); sr = int(ix["sr"]); W = {}
        for c in ix["cells"]:
            t = c["token"]
            if t not in W: W[t] = read_wav(f"{R}/{t}.wav").mean(1)
            x = W[t][c["on"] + int(.3 * sr):c["on"] + int(1.3 * sr)]; L[c["id"]] = max(-180.0, round(float(10 * np.log10(np.mean(x ** 2) + 1e-18)), 1))
            x = W[t][c["on"]:c["on"] + int(.25 * sr)]; L["short:" + c["id"]] = max(-180.0, round(float(10 * np.log10(np.mean(x ** 2) + 1e-18)), 1))
    res = {"levels": L, "ord": {}, "techniques": {}}
    for d in (50, 80, 110):
        rows = {p: (L.get(f"M|Ord|{p}|{d}"), L.get(f"I|Ord|{p}|{d}")) for p in PS}
        diff = [i - m for m, i in rows.values() if m is not None and i is not None and m > -90 and i > -90]
        res["ord"][d] = {"per_pitch": {p: {"model": m, "ircam": i} for p, (m, i) in rows.items()}, "ircam_minus_model_mean": round(float(np.mean(diff)), 1) if diff else None}
    for tok, P in I["parts"].items():
        for t in P["ks"]:
            key = f"{tok}:{t[1]}"; offs = []; rng = []
            for p in PS:
                k = "short:" if t[1] in SHORT else ""; v = L.get(f"{k}I|{key}|{p}|80"); o = L.get(f"I|Ord|{p}|80")
                if v is None or o is None or o < -90: continue
                if v > o - 30: rng.append(p); offs.append(v - o)
            if f"I|{key}|{PS[0]}|80" in L:
                res["techniques"][key] = {"offset_db": round(float(np.median(offs)), 1) if offs else None, "range": [min(rng), max(rng)] if rng else None, "n": len(offs)}
    json.dump(res, open(out, "w"), indent=1)
    for d, v in res["ord"].items(): print("CC", d, "IRCAM - model", v["ircam_minus_model_mean"])
    for k, v in res["techniques"].items(): print(k, v)

if __name__ == "__main__":
    if sys.argv[1] == "plan": json.dump(plan(sys.argv[2], sys.argv[3]), open(sys.argv[4], "w"))
    else: i = sys.argv.index("--"); analyse(sys.argv[2], sys.argv[3:i], sys.argv[i + 1])
