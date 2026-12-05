#!/usr/bin/env python3
"""contrabass_scan.py plan <part|ord|all> <out.json> | analyse <render dir>... -- <out.json>
Level scan of the double bass performer parts (dry, one note per cell, plan for scripts/timbre/render.py with "base":"none").
plan "ord": model SM_Cb_Solo (CC11, vel 100 = original attack) and IRCAM Cls Ord (CC1) at CC 50/80/110 on pitches 28..67 step 3;
     an IRCAM token (e.g. IR_Cb_Cls) or "all": every technique of that IRCAM part (all parts) at CC1 80 on the same pitches.
analyse: level of each cell = mean power 0.3..1.3 s after the onset (short sounds 0..0.25 s), dB re full scale; per technique the median
  offset re IRCAM Ord at the same pitch and the sounding range (cells within 30 dB of Ord); for ord the model / IRCAM gap per CC."""
import json, os, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre"); sys.path.insert(0, HERE + "/..")
from contrabass_ks import IRCAM, SM_TOKEN
PITCHES = list(range(28, 68, 3))
SHORT = ("Stac", "Pizz", "PizzSecco", "PizzBartok", "CLeg", "Hit", "Fixed05")

def plan(part):
    c = []
    if part == "ord":
        for d in (50, 80, 110):
            for p in PITCHES:
                c.append(dict(id=f"M|Ord|{p}|{d}", token=SM_TOKEN, ks=None, pitch=p, vel=100, dur=1.6, cc={"11": d}))
                c.append(dict(id=f"I|Ord|{p}|{d}", token="IR_Cb_Cls", ks=12, pitch=p, vel=100, dur=1.6, cc={"1": d}))
    else:
        for tok in (IRCAM if part == "all" else [part]):
            for tid, path, ks, _, _ in IRCAM[tok][1]:
                for p in PITCHES:
                    c.append(dict(id=f"I|{path}|{p}|80", token=tok, ks=ks, pitch=p, vel=100, dur=1.6, cc={"1": 80}))
    return {"cells": c, "base": "none", "tail": 0.8}

def analyse(dirs, out):
    from lib import read_wav
    L = {}
    for R in dirs:
        ix = json.load(open(R + "/index.json")); sr = int(ix["sr"]); W = {}
        for c in ix["cells"]:
            t = c["token"]
            if t not in W: W[t] = read_wav(f"{R}/{t}.wav").mean(1)
            x = W[t][c["on"] + int(.3 * sr):c["on"] + int(1.3 * sr)]; L[c["id"]] = max(-180.0, round(float(10 * np.log10(np.mean(x ** 2) + 1e-18)), 1))
            x = W[t][c["on"]:c["on"] + int(.25 * sr)]; L["short:" + c["id"]] = max(-180.0, round(float(10 * np.log10(np.mean(x ** 2) + 1e-18)), 1))
    old = json.load(open(out)) if os.path.exists(out) else {}
    L = {**old.get("levels", {}), **L}
    res = {"levels": L, "ord": {}, "techniques": {}}
    for d in (50, 80, 110):
        rows = {p: (L.get(f"M|Ord|{p}|{d}"), L.get(f"I|Ord|{p}|{d}")) for p in PITCHES}
        diff = [i - m for m, i in rows.values() if m is not None and i is not None and m > -90 and i > -90]
        res["ord"][d] = {"per_pitch": {p: {"model": m, "ircam": i} for p, (m, i) in rows.items()}, "ircam_minus_model_mean": round(float(np.mean(diff)), 1) if diff else None}
    for tok, (_, ts) in IRCAM.items():
        for _, path, _, _, _ in ts:
            offs = []; rng = []
            for p in PITCHES:
                k = "short:" if path.split("_")[0] in SHORT else ""; v = L.get(f"{k}I|{path}|{p}|80"); o = L.get(f"I|Ord|{p}|80")
                if v is None or o is None or o < -90: continue
                if v > o - 30: rng.append(p); offs.append(v - o)
            if offs or f"I|{path}|{PITCHES[0]}|80" in L:
                res["techniques"][path] = {"part": tok, "offset_db": round(float(np.median(offs)), 1) if offs else None, "range": [min(rng), max(rng)] if rng else None, "n": len(offs)}
    json.dump(res, open(out, "w"), indent=1)
    for d, v in res["ord"].items(): print("CC", d, "IRCAM - model", v["ircam_minus_model_mean"])
    for k, v in res["techniques"].items(): print(k, v)

if __name__ == "__main__":
    if sys.argv[1] == "plan": json.dump(plan(sys.argv[2]), open(sys.argv[3], "w"))
    else: i = sys.argv.index("--"); analyse(sys.argv[2:i], sys.argv[i + 1])
