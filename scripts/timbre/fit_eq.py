#!/usr/bin/env python3
"""fit_eq.py <feat_r1> <feat_r7> <level2_final.json> <out.json>: minimal EQ of the modelled flute (CC88 low shelf, CC90 high shelf, each within +-6 dB;
CC89 is a broadband gain and stays at 64, level is set by CC11) fitted to IRCAM spectral shape (octave bands, offset removed) on the FIT pitches
and checked on HELD pitches. EQ transfer measured per band from the probe cells EQ<cc>=<v>|p|80 (r7), interpolated in CC value.
Model spectrum for a cell = rendered band powers at the level-rule CC11 (dB-interpolated between rendered winds)."""
import itertools, json, sys
import numpy as np
f1, f7, lv, out = sys.argv[1:5]
feat = {**json.load(open(f1)), **json.load(open(f7))}; rule = json.load(open(lv)); G = 3
FIT = [60, 67, 72, 79, 84]; HELD = [64, 69, 76, 81]; D = [30, 55, 80, 105]; C = [30, 55, 80, 105, 127]; SW = rule["switch_pitch"]
cfg = lambda p: "all" if p <= SW else "mix"
def ob(k):
    b = np.array(feat[k]["bands"]); n = len(b) // G * G; return 10 * np.log10(b[:n].reshape(-1, G).sum(1))
def octp(k):
    b = np.array(feat[k]["bands"]); n = len(b) // G * G; return b[:n].reshape(-1, G).sum(1)
# EQ transfer per octave band (dB), mean over probe pitches
def gain(k, v):
    return np.mean([10 * np.log10(octp(f"EQ{k}={v}|{p}|80") / octp(f"EQ0|{p}|80")) for p in (60, 72, 84)], 0)
VAL = [0, 32, 64, 96, 127]
EQ = {k: np.array([gain(k, v) if v != 64 else np.zeros(len(ob("IR|60|30"))) for v in VAL]) for k in (88, 90)}
def eqg(k, cc): return np.array([np.interp(cc, VAL, EQ[k][:, b]) for b in range(EQ[k].shape[1])])
def model(p, d):
    c = float(np.interp(p, rule["nodes"], [rule["cc11"][str(d)][str(q)] for q in rule["nodes"]]))
    ys = np.array([octp(f"V-{cfg(p)}|{p}|{x}") for x in C]); dB = 10 * np.log10(ys)
    return np.array([np.interp(c, C, dB[:, b]) for b in range(dB.shape[1])])
def cell(p, d):
    ir = ob(f"IR|{p}|{d}"); w = (ir > ir.max() - 45).astype(float) + 1e-3; return model(p, d), ir, w
def shape(m, ir, w):
    df = m - ir; off = np.average(df, weights=w); return float(np.average(np.abs(df - off), weights=w))
cells = {P: [(p, d) for p in PP for d in D] for P, PP in (("fit", FIT), ("held", HELD))}
data = {k: cell(*k) for v in cells.values() for k in v}
def score(e88, e90, keys, ccs=None):
    return np.mean([shape(data[k][0] + eqg(88, e88) + eqg(90, e90), data[k][1], data[k][2]) for k in keys])
G88 = [v for v in range(0, 128, 4) if abs(eqg(88, v)).max() <= 6.01]; G90 = [v for v in range(0, 128, 4) if abs(eqg(90, v)).max() <= 6.01]
best = min(((score(a, b, cells["fit"]), a, b) for a in G88 for b in G90))
print("shape (octave bands, dB mean abs): no EQ fit %.2f held %.2f" % (score(64, 64, cells["fit"]), score(64, 64, cells["held"])))
print("global EQ CC88=%d CC90=%d: fit %.2f held %.2f" % (best[1], best[2], best[0], score(best[1], best[2], cells["held"])))
perdyn = {}
for d in D:
    ks = [k for k in cells["fit"] if k[1] == d]; b = min(((score(a, c, ks), a, c) for a in G88 for c in G90))
    ho = [k for k in cells["held"] if k[1] == d]; perdyn[d] = (b[1], b[2])
    print("  d%3d: CC88=%3d CC90=%3d fit %.2f (noEQ %.2f)  held %.2f (noEQ %.2f)" % (d, b[1], b[2], b[0], score(64, 64, ks), score(b[1], b[2], ho), score(64, 64, ho)))
print("per-dyn EQ held overall: %.2f" % np.mean([shape(data[k][0] + eqg(88, perdyn[k[1]][0]) + eqg(90, perdyn[k[1]][1]), data[k][1], data[k][2]) for k in cells["held"]]))
json.dump({"global": {"cc88": best[1], "cc90": best[2]}, "per_dynamic": {str(d): {"cc88": a, "cc90": b} for d, (a, b) in perdyn.items()}}, open(out, "w"), indent=1)
