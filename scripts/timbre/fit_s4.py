#!/usr/bin/env python3
"""fit_s4.py <feat_ircam r16> <feat_model r10> <out.json> [alpha=0.5]
Stage 4: per-note correction of IRCAM Ord (C4..C6, CC1 grid) towards the modelled flute V_Fl_1 (natural: CC11 = CC1, default mic mix, no EQ).
 - level: gain table G[pitch][cc] (dB). Target T = (1-alpha)*IRCAM smoothed over pitch + alpha*model natural smoothed over pitch (model anchored to IRCAM's
   mean level at CC1 60..100). alpha=0 only removes IRCAM's per-note scatter, alpha=1 gives the model's full register tilt and dynamic range.
 - EQ: three fixed filters (low shelf 500 Hz, peak 2 kHz Q 0.9, high shelf 5 kHz), gain per CC1 grid point, fitted to the 1/3-octave shape difference
   model - IRCAM (offset removed), limited to +-9 dB. Fit on even semitones, checked on odd semitones (and on the second round-robin repeat).
 numpy only."""
import json, sys
import numpy as np
fi, fm, out = sys.argv[1:4]; ALPHA = float(sys.argv[4]) if len(sys.argv) > 4 else 0.5; HEAD = float(sys.argv[5]) if len(sys.argv) > 5 else 99.0   # max boost (dB) after anchoring; 99 = no shift
FI = json.load(open(fi)); FM = json.load(open(fm))
P = list(range(60, 85)); CC = [20, 60, 64, 68, 72, 88, 92, 96, 100, 127]; W = [15, 30, 60, 90, 127]; NB = 7
BC = np.array([200 * 2 ** (i + 0.5) for i in range(6)])   # band centres (bands = 200 Hz .. 16 kHz in 1/3 octaves)
def pw(f):
    b = np.array(f["bands"]); n = len(b) // 3 * 3; return b[:n].reshape(-1, 3).sum(1)   # octave bands from 200 Hz (shape is judged on octaves: 1/3-oct bands of one note ripple with its partials)
def db(x): return 10 * np.log10(np.asarray(x) + 1e-20)
# --- IRCAM: mean power over repeats
IRL = {}; IRB = {}; IRB_rep = {}
for p in P:
    for c in CC:
        ks = [f"IR|{p}|{c}|{r}" for r in (0, 1) if f"IR|{p}|{c}|{r}" in FI and FI[f"IR|{p}|{c}|{r}"]]
        IRL[p, c] = db(np.mean([10 ** (FI[k]["level"] / 10) for k in ks])); IRB[p, c] = db(np.mean([pw(FI[k]) for k in ks], 0))
        for r in (0, 1): IRB_rep[p, c, r] = (FI[f"IR|{p}|{c}|{r}"]["level"], db(pw(FI[f"IR|{p}|{c}|{r}"])))
# --- model natural, dB interpolated along wind
def mdl(p, c):
    c = min(127, max(15, c)); lv = [FM[f"C-mix|{p}|{w}"]["level"] for w in W]; bs = np.array([db(pw(FM[f"C-mix|{p}|{w}"])) for w in W])
    return float(np.interp(c, W, lv)), np.array([np.interp(c, W, bs[:, b]) for b in range(bs.shape[1])])
ML = {(p, c): mdl(p, c)[0] for p in P for c in CC}; MB = {(p, c): mdl(p, c)[1] for p in P for c in CC}
def smooth(vals, deg=2):  # polynomial over pitch
    x = np.array(P, float) - 72; co = np.polyfit(x, vals, deg); return np.polyval(co, x)
IRs = {c: smooth([IRL[p, c] for p in P]) for c in CC}; Ms = {c: smooth([ML[p, c] for p in P], 3) for c in CC}
def pav(y):   # isotonic (non-decreasing) regression, equal weights
    blocks = [[v, 1] for v in y]; i = 0
    while i < len(blocks) - 1:
        if blocks[i][0] > blocks[i + 1][0]:
            v = (blocks[i][0] * blocks[i][1] + blocks[i + 1][0] * blocks[i + 1][1]) / (blocks[i][1] + blocks[i + 1][1]); blocks[i] = [v, blocks[i][1] + blocks[i + 1][1]]; del blocks[i + 1]; i = max(i - 1, 0)
        else: i += 1
    return [b[0] for b in blocks for _ in range(b[1])]
# IRCAM's level is not monotone in CC1 (it falls by 1-2 dB from the layer border at CC 64 to CC 88 at most pitches): the target is made monotone
for i in range(len(P)):
    iso = pav([IRs[c][i] for c in CC])
    for c, v in zip(CC, iso): IRs[c][i] = v
for i in range(len(P)):
    iso = pav([Ms[c][i] for c in CC])
    for c, v in zip(CC, iso): Ms[c][i] = v
ref = [c for c in CC if 60 <= c <= 100]; K = np.mean([IRs[c][i] - Ms[c][i] for c in ref for i in range(len(P))])
Tfull = {(p, c): Ms[c][i] + K for i, p in enumerate(P) for c in CC}; Tir = {(p, c): IRs[c][i] for i, p in enumerate(P) for c in CC}
def T(p, c, a=ALPHA): return (1 - a) * Tir[p, c] + a * Tfull[p, c]
# --- EQ basis (RBJ biquad magnitude in dB at band centres, unit gain 1 dB scaled linearly -> fit with 6 dB basis, response is near-linear in dB)
def biquad_db(kind, f0, gdb, q, f, sr=48000.0):
    A = 10 ** (gdb / 40); w0 = 2 * np.pi * f0 / sr; al = np.sin(w0) / (2 * q); cw = np.cos(w0)
    if kind == "peak": b = [1 + al * A, -2 * cw, 1 - al * A]; a = [1 + al / A, -2 * cw, 1 - al / A]
    else:
        s = 1.0; al = np.sin(w0) / 2 * np.sqrt((A + 1 / A) * (1 / s - 1) + 2); sq = 2 * np.sqrt(A) * al
        if kind == "low": b = [A * ((A + 1) - (A - 1) * cw + sq), 2 * A * ((A - 1) - (A + 1) * cw), A * ((A + 1) - (A - 1) * cw - sq)]; a = [(A + 1) + (A - 1) * cw + sq, -2 * ((A - 1) + (A + 1) * cw), (A + 1) + (A - 1) * cw - sq]
        else: b = [A * ((A + 1) + (A - 1) * cw + sq), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - sq)]; a = [(A + 1) - (A - 1) * cw + sq, 2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - sq]
    z = np.exp(-1j * 2 * np.pi * f / sr); H = (b[0] + b[1] * z + b[2] * z ** 2) / (a[0] + a[1] * z + a[2] * z ** 2); return 20 * np.log10(np.abs(H))
FILT = [("peak", 800.0, 0.8), ("peak", 2200.0, 1.0), ("high", 6000.0, 0.7)]
def resp(g, f=BC): return sum(biquad_db(k, f0, gi, q, f) for (k, f0, q), gi in zip(FILT, g))
BAS = np.array([biquad_db(k, f0, 6.0, q, BC) / 6.0 for k, f0, q in FILT]).T      # (bands, 3) dB per dB gain
LIM = 8.0
def shape_err(m, ir, g=(0, 0, 0)):
    x = ir + resp(g); w = ((ir > ir.max() - 40) & (m > m.max() - 40)).astype(float) + 1e-3; d = m - x; return float(np.average(np.abs(d - np.average(d, weights=w)), weights=w))
def fit(keys):
    rows = []; ys = []
    for (p, c) in keys:
        ir = IRB[p, c]; m = MB[p, c]; w = ((ir > ir.max() - 40) & (m > m.max() - 40)).astype(float) + 1e-3; sw = np.sqrt(w)
        d = m - ir; d = d - np.average(d, weights=w)
        A = BAS - np.average(BAS, axis=0, weights=w); rows.append(A * sw[:, None]); ys.append(d * sw)
    A = np.vstack(rows); y = np.concatenate(ys); g = np.linalg.lstsq(A, y, rcond=None)[0]; return np.clip(g, -LIM, LIM)
ODD = P[1::2]; EVEN = P[0::2]; EQ = {}; rep = []
for c in CC:
    g = fit([(p, c) for p in EVEN]); EQ[c] = [float(x) for x in g]
    tr = np.mean([shape_err(MB[p, c], IRB[p, c], g) for p in EVEN]); te = np.mean([shape_err(MB[p, c], IRB[p, c], g) for p in ODD])
    b0 = np.mean([shape_err(MB[p, c], IRB[p, c]) for p in EVEN]); b1 = np.mean([shape_err(MB[p, c], IRB[p, c]) for p in ODD])
    rep.append((c, g, b0, tr, b1, te))
# per-CC fits do not generalise (held-out gain 0..0.4 dB, erratic gains), so the final EQ is ONE global setting fitted on all pitches and CCs
_g = [float(x) for x in fit([(p, c) for p in P for c in CC])]; EQ_ALL = {c: _g for c in CC}
print("global EQ gains (peak 800 Hz, peak 2.2 kHz, high shelf 6 kHz):", np.round(_g, 1))
# --- final tables
def eq_level(p, c):   # broadband level change (dB) of the EQ on IRCAM's spectrum at p, c
    pwr = 10 ** (IRB[p, c] / 10); return float(db((pwr * 10 ** (resp(EQ_ALL[c]) / 10)).sum()) - db(pwr.sum()))
RAW = {(p, c): T(p, c) - (IRL[p, c] + eq_level(p, c)) for p in P for c in CC}; SHIFT = min(0.0, HEAD - max(RAW.values()))   # headroom: no boost above HEAD dB
GAIN = {p: {c: float(np.clip(RAW[p, c] + SHIFT, -20, 15)) for c in CC} for p in P}
def T(p, c, a=ALPHA, _T=T): return _T(p, c, a) + (SHIFT if a == ALPHA else 0.0)
GAIN0 = {p: {c: float(np.clip(T(p, c, 0) - IRL[p, c], -15, 15)) for c in CC} for p in P}
# --- verification: round-robin repeat (rep 1 was averaged in; use the per-repeat level, shows what a note-by-note table cannot correct)
res = []
for p in P:
    for c in CC:
        for r in (0, 1):
            lv, _ = IRB_rep[p, c, r]; res.append(lv + eq_level(p, c) + GAIN[p][c] - T(p, c))
shape_b = np.mean([shape_err(MB[p, c], IRB[p, c]) for p in P for c in CC]); shape_a = np.mean([shape_err(MB[p, c], IRB[p, c], EQ_ALL[c]) for p in P for c in CC])
span = lambda f: [float(f(p, 127) - f(p, 20)) for p in P]
dyn_ir = span(lambda p, c: IRL[p, c]); dyn_a = span(lambda p, c: IRL[p, c] + eq_level(p, c) + GAIN[p][c]); dyn_m = span(lambda p, c: ML[p, c])
reg = lambda f, c: float(f(84, c) - f(60, c))
print("alpha %.2f   anchor K (model->IRCAM) %.2f dB, headroom shift %.2f dB" % (ALPHA, K, SHIFT))
print("level error to target, per repeat: mean |e| %.2f dB, max %.2f (round-robin scatter that a table cannot remove)" % (np.mean(np.abs(res)), np.max(np.abs(res))))
print("IRCAM level scatter vs smooth target before: mean |e| %.2f dB" % np.mean([abs(IRL[p, c] - Tir[p, c]) for p in P for c in CC]))
print("shape distance to model (1/3-oct, level removed): before %.2f dB  after %.2f dB (fit on all pitches)" % (shape_b, shape_a))
print("EQ fit/held-out by CC: cc  gains(low500,peak2k,high5k)  even: before->after   odd(held): before->after")
for c, g, b0, tr, b1, te in rep: print("  %3d  %s   %.2f->%.2f   %.2f->%.2f" % (c, np.round(g, 1), b0, tr, b1, te))
print("dynamic span CC1 20->127 (median over pitches): IRCAM %.1f  corrected %.1f  model %.1f dB" % (np.median(dyn_ir), np.median(dyn_a), np.median(dyn_m)))
for c in (20, 60, 100, 127): print("register tilt C4->C6 at CC %3d: IRCAM %+.1f  corrected %+.1f  model %+.1f dB" % (c, reg(lambda p, c_: IRL[p, c_], c), reg(lambda p, c_: IRL[p, c_] + eq_level(p, c_) + GAIN[p][c_], c), reg(lambda p, c_: ML[p, c_], c)))
g = np.array([[GAIN[p][c] for c in CC] for p in P]); print("gain table dB: min %.1f max %.1f mean %.1f" % (g.min(), g.max(), g.mean()))
json.dump({"alpha": ALPHA, "anchor_K_db": K, "cc_grid": CC, "pitches": P, "gain_db": {str(p): GAIN[p] for p in P}, "gain_db_alpha0": {str(p): GAIN0[p] for p in P},
           "eq": {"filters": [{"type": k, "f0": f0, "q": q} for k, f0, q in FILT], "gains_db_by_cc": {str(c): EQ_ALL[c] for c in CC}},
           "ircam_level_db": {str(p): {str(c): IRL[p, c] for c in CC} for p in P}, "model_level_db": {str(p): {str(c): ML[p, c] for c in CC} for p in P},
           "target_db": {str(p): {str(c): T(p, c) for c in CC} for p in P}}, open(out, "w"), indent=1)
