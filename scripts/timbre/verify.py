#!/usr/bin/env python3
"""verify.py <feat_r1> <feat_r7> <feat_r8> <out.json>: before/after of the stage-2 rule (level + EQ) per pitch group.
Before = CC11 = d, default mic mix, flat EQ (V-mix cells of r7 for fit/held pitches, VB cells of r8 for new pitches); after = VR cells (r8).
Metrics per group: mean |level error| against the IRCAM cell of the same pitch/dynamic (dB, total power) and against the smooth target; shape distance
(octave bands within 45 dB of IRCAM's peak band, offset removed, mean |dB|)."""
import json, sys
import numpy as np
F = {}
for a in sys.argv[1:4]: F.update(json.load(open(a)))
G = 3; FIT = [60, 67, 72, 79, 84]; HELD = [64, 69, 76, 81]; NEW = [62, 65, 74, 77, 83]; D = [30, 55, 80, 105]
def ob(k):
    b = np.array(F[k]["bands"]); n = len(b) // G * G; return 10 * np.log10(b[:n].reshape(-1, G).sum(1))
def shape(k, ir):
    m, r = ob(k), ob(ir); w = (r > r.max() - 45).astype(float) + 1e-3; df = m - r; return float(np.average(np.abs(df - np.average(df, weights=w)), weights=w))
res = {}
for name, P in (("fit", FIT), ("heldout", HELD), ("new", NEW)):
    row = {}
    for tag, key in (("before", lambda p, d: f"V-mix|{p}|{d}" if name != "new" else f"VB|{p}|{d}"), ("after", lambda p, d: f"VR|{p}|{d}")):
        le = [F[key(p, d)]["level"] - F[f"IR|{p}|{d}"]["level"] for p in P for d in D]
        row[tag] = {"level_abs_db": float(np.mean(np.abs(le))), "level_bias_db": float(np.mean(le)), "level_max_db": float(np.max(np.abs(le))),
                    "shape_db": float(np.mean([shape(key(p, d), f"IR|{p}|{d}") for p in P for d in D]))}
    res[name] = row
    print(name, "before: level |%.2f| bias %+.2f max %.1f shape %.2f   after: level |%.2f| bias %+.2f max %.1f shape %.2f" % (
        row["before"]["level_abs_db"], row["before"]["level_bias_db"], row["before"]["level_max_db"], row["before"]["shape_db"],
        row["after"]["level_abs_db"], row["after"]["level_bias_db"], row["after"]["level_max_db"], row["after"]["shape_db"]))
# level spread across register at each dynamic (IRCAM vs model), the stage-1 headline
for d in D:
    allp = FIT + HELD + NEW
    print("d%3d level range over pitch: IRCAM %.1f dB, before %.1f dB, after %.1f dB" % (d,
        np.ptp([F[f"IR|{p}|{d}"]["level"] for p in allp]),
        np.ptp([F[f"V-mix|{p}|{d}"]["level"] for p in FIT + HELD]), np.ptp([F[f"VR|{p}|{d}"]["level"] for p in allp])))
json.dump(res, open(sys.argv[4], "w"), indent=1)
