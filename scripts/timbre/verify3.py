#!/usr/bin/env python3
"""verify3.py <feat_r1> <feat_r7> <feat_r8> <feat_r11> <s3_r11.json> <out.json>: final level rule vs IRCAM (sustained, all semitones) and vs stage-1 baseline."""
import json, sys
import numpy as np
F = {}
for a in sys.argv[1:5]: F.update(json.load(open(a)))
Tg = json.load(open(sys.argv[1].replace("r1/feat.json", "r10/level3.json")))["target"]; D = [30, 80, 105]
IRP = sorted({int(k.split("|")[1]) for k in F if k.startswith("IR|")}); P = range(60, 85)
FITS = {60, 67, 72, 79, 84}
rows = {}
for name, grp in (("all 25 semitones", list(P)), ("pitches with an IRCAM render, fit set", sorted(FITS)), ("pitches with an IRCAM render, others (not used to fit the rule's IRCAM target... see doc)", sorted(set(IRP) - FITS))):
    e_t = [F[f"VR|{p}|{d}"]["level"] - Tg[str(d)] for p in grp for d in D if f"VR|{p}|{d}" in F]
    e_i = [F[f"VR|{p}|{d}"]["level"] - F[f"IR|{p}|{d}"]["level"] for p in grp for d in D if f"VR|{p}|{d}" in F and f"IR|{p}|{d}" in F]
    rows[name] = {"abs_vs_target_db": float(np.mean(np.abs(e_t))), "max_vs_target_db": float(np.max(np.abs(e_t))), "n": len(e_t),
                  "abs_vs_ircam_db": float(np.mean(np.abs(e_i))) if e_i else None, "n_ircam": len(e_i)}
    print(name, rows[name])
for d in D: print("d%d level range over C4..C6: model after %.1f dB" % (d, np.ptp([F[f"VR|{p}|{d}"]["level"] for p in P])))
# the stage-1 baseline range: V-mix at CC11=d from r7 pitches
for d in D: print("d%d baseline (CC11=d, default mix) range over 9 pitches: %.1f dB; IRCAM range over %d pitches: %.1f dB" % (d, np.ptp([F[f"V-mix|{p}|{d}"]["level"] for p in (60, 64, 67, 69, 72, 76, 79, 81, 84)]), len(IRP), np.ptp([F[f"IR|{p}|{d}"]["level"] for p in IRP])))
json.dump(rows, open(sys.argv[6], "w"), indent=1)
