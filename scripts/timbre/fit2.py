#!/usr/bin/env python3
"""fit2.py <feat.json> [out.json]: joint fit of CC11 (wind) and mic mix (CC109-111) of the modelled flute to IRCAM, per (pitch, IRCAM dynamic).

Cells: IR|p|d (IRCAM, CC1=d) and V-<mix|m1|m2|m3>|p|c for every rendered wind value c. Mics = incoherent power sum with
linear gain CC/127 (checked against the V-mix cells). Objective = mean |band dB diff| (shape, offset removed) +
LEVEL_W * |level offset| + 0.15 per active mic. Prints the additivity check first.
"""
import itertools, json, sys
import numpy as np
LEVEL_W = 0.5
feat = json.load(open(sys.argv[1])); out = sys.argv[2] if len(sys.argv) > 2 else None
GRID = [0, 24, 48, 72, 96, 127]
import os
GROUP = int(os.environ.get("BAND_GROUP", "3"))  # 3 = octave bands (1/3-octave bands are dominated by where single partials fall)
def bands(k):
    b = np.array(feat[k]["bands"]); n = len(b) // GROUP * GROUP
    return b[:n].reshape(-1, GROUP).sum(1)
pitches = sorted({int(k.split("|")[1]) for k in feat if k.startswith("IR|")})
irdyn = sorted({int(k.split("|")[2]) for k in feat if k.startswith("IR|")})
winds = sorted({int(k.split("|")[2]) for k in feat if k.startswith("V-m1|")})
def cmix(p, c, g): return sum((gi / 127) ** 2 * bands(f"V-m{i + 1}|{p}|{c}") for i, gi in enumerate(g))
errs = [abs(10 * np.log10(cmix(p, c, (127, 0, 2)).sum() / bands(f"V-mix|{p}|{c}").sum())) for p in pitches for c in winds if f"V-mix|{p}|{c}" in feat]
print("additivity check (default mix 127/0/2): mean |level err| %.2f dB, max %.2f dB" % (np.mean(errs), np.max(errs)))
res = {}
for p in pitches:
    for d in irdyn:
        ir = bands(f"IR|{p}|{d}"); w = (10 * np.log10(ir) > 10 * np.log10(ir.max()) - 45).astype(float) + 1e-3; best = None
        for c in winds:
            for g in itertools.product(GRID, repeat=3):
                if max(g) == 0: continue
                v = cmix(p, c, g); df = 10 * np.log10(v / ir); off = float(np.average(df, weights=w))
                sc = float(np.average(np.abs(df - off), weights=w)) + LEVEL_W * abs(10 * np.log10(v.sum() / ir.sum())) + 0.15 * sum(1 for x in g if x)
                if best is None or sc < best[0]: best = (sc, c, g, float(np.average(np.abs(df - off), weights=w)), 10 * np.log10(v.sum() / ir.sum()))
        res[f"{p}|{d}"] = {"cc11": best[1], "cc109_111": list(best[2]), "shape_db": best[3], "level_diff_db": best[4]}
        print(f"p{p} ir{d}: CC11 {best[1]:3d} mics {best[2]}  shape {best[3]:.2f} dB  level {best[4]:+.1f} dB")
print("mean shape %.2f dB, mean |level| %.2f dB" % (np.mean([r["shape_db"] for r in res.values()]), np.mean([abs(r["level_diff_db"]) for r in res.values()])))
if out: json.dump(res, open(out, "w"), indent=1)
