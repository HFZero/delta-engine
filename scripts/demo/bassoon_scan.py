#!/usr/bin/env python3
"""bassoon_scan.py plan <part> <out.json> | analyse <render dir>... -- <out.json>
Level scan of the bassoon performer parts (dry, one note per cell, plan for scripts/timbre/render.py with "base":"none").
plan parts: "ord" = model V_Bn_1 (CC11, vel 64 = normal attack) and IRCAM Cls Ord (CC1) at CC 50/80/110 on pitches 34..76 step 3;
            "cls"/"ext"/"trns" = every keyswitch layer of that IRCAM preset at CC1 80 on the same pitches.
analyse: level of each cell = mean power 0.3..1.3 s after the onset (Stac: 0..0.25 s) (dB re full scale, dual mono mean; -180 = silent). Writes
  ord: per pitch and CC the model and IRCAM Ord levels and their difference (paired per note), the mean gap per CC;
  techniques: per technique the median offset re IRCAM Ord at the same pitch (CC 80) and the sounding range (cells within 30 dB of Ord)."""
import json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../timbre")
PITCHES = list(range(34, 77, 3))
SHORT = ("Stac",)   # short sounds: level 0..0.25 s after the onset, against the sustained IRCAM Ord (0.3..1.3 s)
# IRCAM Solo Instruments 2, Bassoon (08): keyswitch layers read from the loaded presets 2026-12-04, C0 = 24 (verified by render: D#0 = 27 selects staccato), = manual p.18-19
KS = {"cls": ("IR_Bn_Cls", [("Ord", 24), ("Vib", 25), ("sfz", 26), ("Stac", 27), ("Flz", 28), ("Trill", 29), ("TrillMaj2", 30), ("Fixed05", 31), ("Fixed1", 32), ("sfp", 33)]),
      "ext": ("IR_Bn_Ext", [("MuteOrd", 24), ("QtrTone", 25), ("NH", 26), ("Mphon", 27), ("BlowNoReed", 28)]),
      "trns": ("IR_Bn_Trns", [("OrdT", 24), ("cresc", 25), ("swell", 26), ("dim", 27), ("ThroatGlissDnSlow", 28), ("ThroatGlissDnMed", 29), ("ThroatGlissDnFast", 30),
                              ("ThroatGlissUpSlow", 31), ("ThroatGlissUpMed", 32), ("ThroatGlissUpFast", 33), ("ChromScale", 34)])}

def plan(part):
    c = []
    if part == "ord":
        for d in (50, 80, 110):
            for p in PITCHES:
                c.append(dict(id=f"M|Ord|{p}|{d}", token="V_Bn_1", ks=None, pitch=p, vel=64, dur=1.6, cc={"11": d}))
                c.append(dict(id=f"I|Ord|{p}|{d}", token="IR_Bn_Cls", ks=24, pitch=p, vel=100, dur=1.6, cc={"1": d}))
    else:
        tok, ts = KS[part]
        for tech, ks in ts:
            for p in PITCHES:
                if part == "trns" and p <= 34: continue   # A#0 = 34 is the Chromatic Scale keyswitch of the Transitions preset
                c.append(dict(id=f"I|{tech}|{p}|80", token=tok, ks=ks, pitch=p, vel=100, dur=1.6, cc={"1": 80}))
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
    res = {"levels": L, "ord": {}, "techniques": {}}
    for d in (50, 80, 110):
        rows = {p: (L.get(f"M|Ord|{p}|{d}"), L.get(f"I|Ord|{p}|{d}")) for p in PITCHES}
        diff = [i - m for m, i in rows.values() if m is not None and i is not None and m > -90 and i > -90]
        res["ord"][d] = {"per_pitch": {p: {"model": m, "ircam": i} for p, (m, i) in rows.items()}, "ircam_minus_model_mean": round(float(np.mean(diff)), 1) if diff else None}
    for tok, ts in KS.values():
        for tech, _ in ts:
            offs = []; rng = []
            for p in PITCHES:
                k = "short:" if tech in SHORT else ""; v = L.get(f"{k}I|{tech}|{p}|80"); o = L.get(f"I|Ord|{p}|80")
                if v is None or o is None or o < -90: continue
                if v > o - 30: rng.append(p); offs.append(v - o)
            if offs or f"I|{tech}|{PITCHES[0]}|80" in L:
                res["techniques"][tech] = {"offset_db": round(float(np.median(offs)), 1) if offs else None, "range": [min(rng), max(rng)] if rng else None, "n": len(offs)}
    json.dump(res, open(out, "w"), indent=1)
    for d, v in res["ord"].items(): print("CC", d, "IRCAM - model", v["ircam_minus_model_mean"])
    for k, v in res["techniques"].items(): print(k, v)

if __name__ == "__main__":
    if sys.argv[1] == "plan": json.dump(plan(sys.argv[2]), open(sys.argv[3], "w"))
    else: i = sys.argv.index("--"); analyse(sys.argv[2:i], sys.argv[i + 1])
