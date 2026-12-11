#!/usr/bin/env python3
"""Texture analysis on top of the lab analyse_sections.py output (string-sections/scripts).

usage: analyse_textures.py   (run in string-sections/textures; needs dyn/ and sm/ with analysis.json, ../cap1/analysis.json)
Prints / writes measure.json:
  - dyn: per token, level of the middle long note vs CC1 and CC11 (steady RMS 0.5-3.5 s) and 'loud' = max 50 ms RMS
    in the note (for short / percussive patches, where the steady window is mostly decay)
  - sm: per token, median of the long notes (level, corr, S/M) and the normalised octave spectrum (band dB - total dB)
  - SM reference: same medians from ../cap1 (Chamber / Ensemble, all sections)
"""
import json, os, sys
import numpy as np
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import read_wav

OCT = ["125", "250", "500", "1000", "2000", "4000", "8000"]
db = lambda x: 10 * np.log10(max(float(x), 1e-20))

def loud(x, sr, a, b):
    m = x[a:b].mean(axis=1); w = int(0.05 * sr)
    if len(m) < w: return None
    e = np.convolve(m ** 2, np.ones(w) / w, mode="valid")
    return db(e.max())

out = {"dyn": {}, "sm": {}, "ref": {}}
ix = json.load(open("dyn/index.json")); sr = ix["sr"]; an = json.load(open("dyn/analysis.json"))
for tok, cells in ix["tokens"].items():
    x = read_wav(f"dyn/{tok}.wav"); r = {}
    for c in cells:
        if c["id"] == "prime": continue
        s = an[tok].get(c["id"])
        r[c["id"]] = {"steady": s["rms_db"] if s else None,
                      "loud": loud(x, sr, c["on"], c["on"] + int(c["notes"][0][2] * sr))}
    out["dyn"][tok] = r

def summarise(cells):
    longs = [v for k, v in cells.items() if k.startswith("long") and v]
    if not longs: return None
    md = lambda f: float(np.median([f(v) for v in longs]))
    return {"rms": md(lambda v: v["rms_db"]), "corr": md(lambda v: v["corr"]), "sm": md(lambda v: v["sm_db"]),
            "spec": {b: md(lambda v: v["oct"][b]["mid_db"] - v["rms_db"]) for b in OCT}, "n": len(longs),
            "tail": md(lambda v: v["tail_db"])}

for tok, cells in json.load(open("sm/analysis.json")).items():
    out["sm"][tok] = summarise(cells)
    ixs = json.load(open("sm/index.json")); x = read_wav(f"sm/{tok}.wav")
    sh = [c for c in ixs["tokens"][tok] if c["id"] in ("short", "scale")]
    out["sm"][tok]["short_loud"] = {c["id"]: loud(x, sr, c["on"], c["on"] + int(2.2 * sr)) for c in sh}
for tok, cells in json.load(open("../cap1/analysis.json")).items():
    out["ref"][tok] = summarise(cells)
json.dump(out, open("measure.json", "w"), indent=1)

def grp(d, pre):
    v = [s for t, s in d.items() if t.startswith(pre) and s and t.split("_")[1] in ("Lng", "Trem", "Harm", "Ch", "En", "HS", "LS")]
    if not v: return None
    return {"rms": np.median([s["rms"] for s in v]), "corr": np.median([s["corr"] for s in v]), "sm": np.median([s["sm"] for s in v]),
            "spec": {b: np.median([s["spec"][b] for s in v]) for b in OCT}, "n": len(v)}

print("group             n  level  corr   S/M | octave spectrum re total (125 .. 8k)")
for name, d, pre in (("SM Chamber", out["ref"], "SM_Ch"), ("SM Ensemble", out["ref"], "SM_En"), ("FS long", out["sm"], "FS_"),
                     ("IS long", out["sm"], "IS_"), ("LIIK HS Close", out["sm"], "LIIK_HS"), ("LIIK LS Close", out["sm"], "LIIK_LS")):
    g = grp(d, pre)
    print(f"{name:15s} {g['n']:3d} {g['rms']:6.1f} {g['corr']:5.2f} {g['sm']:5.1f} | " + " ".join(f"{g['spec'][b]:6.1f}" for b in OCT))
print()
print("dynamics (steady dB, middle note): CC1 0/32/64/96/127 @CC11 127 | CC11 0/32/64/96/127 @CC1 127 | loud(max 50ms) CC1 0 / 127")
for tok, r in out["dyn"].items():
    f = lambda k, m="steady": ("%6.1f" % r[k][m]) if r[k][m] is not None else "     -"
    print(f"{tok:20s} " + " ".join(f(f"cc1_{v}") for v in (0, 32, 64, 96, 127)) + " | " +
          " ".join(f(f"cc11_{v}") for v in (0, 32, 64, 96, 127)) + " | " + f("cc1_0", "loud") + f("cc1_127", "loud"))
