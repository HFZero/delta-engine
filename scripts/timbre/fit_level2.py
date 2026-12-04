#!/usr/bin/env python3
"""fit_level2.py <feat_r1.json> <feat_r7.json> <out.json>: smooth level rule. Target T(d) = mean IRCAM level over the FIT pitches
(IRCAM per-pitch levels scatter by several dB between layers/round-robins, fitting them per pitch would be fitting noise).
Rule: mics 'all' (CC109-111=127) for pitch <= SWITCH, default mix above; CC11(p,d) = inverse of the rendered level curve at the
FIT pitches, linearly interpolated (and clamped) in pitch within a mic config. Held-out error is computed on the rendered
held-out curves (no extra render): level(interp CC11) - T(d)."""
import json, sys
import numpy as np
f1 = json.load(open(sys.argv[1])); f7 = json.load(open(sys.argv[2])); feat = {**f1, **f7}
FIT = [60, 67, 72, 79, 84]; HELD = [64, 69, 76, 81]; D = [30, 55, 80, 105]; C = [30, 55, 80, 105, 127]; SWITCH = 75
cfg = lambda p: "all" if p <= SWITCH else "mix"
L = lambda k: feat[k]["level"]
T = {d: float(np.mean([L(f"IR|{p}|{d}") for p in FIT])) for d in D}
def curve(p): return np.array([L(f"V-{cfg(p)}|{p}|{c}") for c in C])
def inv(y, t):
    if t < y[0]: return C[0] + (t - y[0]) / max((y[1] - y[0]) / 25, 0.2)
    return float(np.interp(t, y, C)) if t <= y[-1] else 127.0
tab = {d: {p: min(127.0, max(0.0, inv(curve(p), T[d]))) for p in FIT} for d in D}
def cc11(p, d):
    ps = [q for q in FIT if cfg(q) == cfg(p)]
    return float(np.interp(p, ps, [tab[d][q] for q in ps]))
rep = {}
for name, P in (("fit", FIT), ("heldout", HELD)):
    errs = []
    for p in P:
        for d in D:
            c = cc11(p, d); lv = float(np.interp(c, C, curve(p))); errs.append(lv - T[d])
            rep[f"{p}|{d}"] = {"cfg": cfg(p), "cc11": round(c), "model_level": lv, "target": T[d], "err_db": lv - T[d]}
    print(name, "mean|err| %.2f dB  max %.2f" % (np.mean(np.abs(errs)), np.max(np.abs(errs))))
# baseline: same CC11 = d, default mix (stage-1 state)
base = {name: np.mean([abs(L(f"V-mix|{p}|{d}") - T[d]) for p in P for d in D]) for name, P in (("fit", FIT), ("heldout", HELD))}
# only meaningful where V-mix at CC11 == d exists (d in C)
print("baseline (CC11=d, default mix) mean|err|:", {k: round(v, 2) for k, v in base.items()})
print("target T(d):", {d: round(v, 1) for d, v in T.items()})
for p in FIT: print(p, cfg(p), [round(tab[d][p]) for d in D])
json.dump({"target": T, "table_cc11": {str(d): tab[d] for d in D}, "switch_pitch": SWITCH, "report": rep}, open(sys.argv[3], "w"), indent=1)
# final rule: the modelled level curve needs no IRCAM render, so all 9 rendered pitches are used as nodes (validated afterwards by a fresh render at new pitches)
ALL = sorted(FIT + HELD)
Tm = dict(T); Tm[55] = Tm[80] = (T[55] + T[80]) / 2  # IRCAM level is not monotone in CC1 (layer scatter); target made monotone
final = {d: {p: min(127.0, max(0.0, inv(curve(p), Tm[d]))) for p in ALL} for d in D}
json.dump({"target": Tm, "nodes": ALL, "switch_pitch": SWITCH, "cc11": {str(d): {str(p): round(v, 1) for p, v in final[d].items()} for d in D}},
          open(sys.argv[3].replace(".json", "_final.json"), "w"), indent=1)
print("final target", {d: round(v, 1) for d, v in Tm.items()})
for p in ALL: print(p, cfg(p), [round(final[d][p]) for d in D])
