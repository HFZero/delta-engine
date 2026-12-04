#!/usr/bin/env python3
"""fit_mics.py <feat.json> [out.json]: fit the modelled flute's mic mix (CC109-111) to IRCAM, per (pitch, dynamic).

Input: features of cells IR|p|d and V-<mix|m1|m2|m3>|p|d (analyse.py). Mics are modelled as an incoherent power sum,
P(g) = sum_m g_m^2 P_m with g = CC/127 (linear level assumed). Distance = mean |dB difference| over the 1/3-octave bands (200 Hz-16 kHz,
IRCAM bands within 45 dB of its strongest) (shape only; the mean offset is removed and reported).
Brute force over a CC grid (step 8), sparse solutions preferred (small penalty per active mic).
"""
import itertools, json, sys
import numpy as np

feat = json.load(open(sys.argv[1])); out = sys.argv[2] if len(sys.argv) > 2 else None
GRID = list(range(0, 128, 8)) + [127]
def vec(f): return np.array(f["bands"])
def dist(v, ir, w):
    d = 10 * np.log10(v / ir); off = float(np.average(d, weights=w)); return float(np.average(np.abs(d - off), weights=w)), off

cells = sorted({k.split("|", 1)[1] for k in feat if k.startswith("IR|")})
res = {}
for c in cells:
    ir = vec(feat["IR|" + c]); w = (10 * np.log10(ir) > 10 * np.log10(ir.max()) - 45).astype(float) + 1e-3
    mics = [vec(feat[f"V-m{i}|{c}"]) for i in (1, 2, 3)]
    base, boff = dist(vec(feat["V-mix|" + c]), ir, w)
    best = None
    for g in itertools.product(GRID, repeat=3):
        if max(g) == 0: continue
        p = sum((gi / 127) ** 2 * m for gi, m in zip(g, mics))
        d, off = dist(p, ir, w); sc = d + 0.15 * sum(1 for gi in g if gi > 0)
        if best is None or sc < best[0]: best = (sc, d, off, g)
    if best[3]:
        sc_ = 127 / max(best[3]); g = tuple(int(round(x * sc_)) for x in best[3]); best = (best[0], best[1], best[2], g)
    res[c] = {"baseline_dist": base, "baseline_offset_db": boff, "cc109_111": list(best[3]), "dist": best[1], "offset_db": best[2]}
    print(c, "base %.2f dB (off %+.1f)  fit %.2f dB (off %+.1f)  CC109-111 %s" % (base, boff, best[1], best[2], best[3]))
print("mean baseline %.2f  mean fit %.2f" % (np.mean([r["baseline_dist"] for r in res.values()]), np.mean([r["dist"] for r in res.values()])))
if out: json.dump(res, open(out, "w"), indent=1)
