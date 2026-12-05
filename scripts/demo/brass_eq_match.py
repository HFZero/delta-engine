#!/usr/bin/env python3
"""brass_eq_match.py <instrument> <render dir with index.json> <out.json>: global matching EQ IRCAM Ord -> modelled instrument (cells I|..., M|... of brass_scan.py ord) (same pitch and dynamic cells).
Per note: power spectrum 0.3..1.8 s after the onset, 1/3-octave bands (80 Hz..16 kHz), dB re total; mean over notes per instrument; target H = model - IRCAM.
Then fits a 6-section RBJ biquad cascade (low shelf, 4 peaks, high shelf; gains by least squares on the cascade's own response) and reports the residual."""
import sys, os, json, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../timbre"); from lib import read_wav
INS, R, OUT = sys.argv[1:4]; LOW = {"horn": (100, 55), "asax": (200, 130), "trumpet": (250, 165), "trombone": (100, 55)}[INS]   # low shelf Hz, lowest fitted band Hz (below the lowest fundamental)
ix = json.load(open(R + "/index.json")); sr = int(ix["sr"]); W = {}
cen = 1000 * 2 ** (np.arange(-13, 13) / 3.0)      # ~50 Hz .. 16 kHz
def bands(x):
    n = 1 << 16; w = np.hanning(len(x)); sp = np.abs(np.fft.rfft(x * w, n)) ** 2; fr = np.fft.rfftfreq(n, 1 / sr); tot = sp[(fr > 60) & (fr < 20000)].sum()
    return np.array([10 * np.log10(sp[(fr >= c / 2 ** (1 / 6)) & (fr < c * 2 ** (1 / 6))].sum() / tot + 1e-14) for c in cen])
S = {"IR": [], "MOD": []}
for c in ix["cells"]:
    kind = "IR" if c["id"].startswith(("I_", "I|")) else "MOD"; tok = c["token"]
    if tok not in W: W[tok] = read_wav(f"{R}/{tok}.wav").mean(1)
    a = c["on"] + int(.3 * sr); x = W[tok][a:a + int(1.0 * sr)]
    if np.mean(x ** 2) < 1e-9: continue   # silent cell (outside the IRCAM range)
    S[kind].append(bands(x))
ir = np.mean(S["IR"], 0); md = np.mean(S["MOD"], 0); H = md - ir
print("band Hz   IRCAM  model  model-IRCAM")
for c, a, b in zip(cen, ir, md): print(f"{c:7.0f} {a:7.1f} {b:7.1f} {b - a:7.1f}")
# biquad cascade (fitted from LOW[1] Hz; gains limited to +-12 dB)
def bq(kind, f0, g, q, fs=sr):
    A = 10 ** (g / 40); w0 = 2 * np.pi * f0 / fs; al = np.sin(w0) / (2 * q); cw = np.cos(w0)
    if kind == "peak": b = [1 + al * A, -2 * cw, 1 - al * A]; a = [1 + al / A, -2 * cw, 1 - al / A]
    elif kind == "low": s = 2 * np.sqrt(A) * al; b = [A * ((A + 1) - (A - 1) * cw + s), 2 * A * ((A - 1) - (A + 1) * cw), A * ((A + 1) - (A - 1) * cw - s)]; a = [(A + 1) + (A - 1) * cw + s, -2 * ((A - 1) + (A + 1) * cw), (A + 1) + (A - 1) * cw - s]
    else: s = 2 * np.sqrt(A) * al; b = [A * ((A + 1) + (A - 1) * cw + s), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - s)]; a = [(A + 1) - (A - 1) * cw + s, 2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - s]
    return np.array(b) / a[0], np.array(a) / a[0]
def resp(secs, freqs):
    z = np.exp(-1j * 2 * np.pi * freqs / sr); out = np.zeros(len(freqs))
    for b, a in secs: out += 20 * np.log10(abs((b[0] + b[1] * z + b[2] * z ** 2) / (a[0] + a[1] * z + a[2] * z ** 2)))
    return out
layout = [("low", LOW[0], .7), ("peak", 350, .9), ("peak", 1000, .9), ("peak", 3000, .9), ("peak", 7000, .9), ("high", 11000, .7)]
w = np.where((cen < 13000) & (cen >= LOW[1]), 1.0, 0.0)     # above 13 kHz the IRCAM samples are band-limited (and the model has ultrasonic content): do not chase it
gains = np.zeros(len(layout))
for _ in range(6):                      # Gauss-Newton on gains (response is almost linear in dB)
    J = np.stack([resp([bq(k, f, 1.0, q)], cen) for k, f, q in layout], 1); cur = resp([bq(k, f, g, q) for (k, f, q), g in zip(layout, gains)], cen)
    d = np.linalg.lstsq(J * w[:, None], (H - cur) * w, rcond=None)[0]; gains = np.clip(gains + d, -12, 12)
fit = resp([bq(k, f, g, q) for (k, f, q), g in zip(layout, gains)], cen)
print("fit", [(k, f, round(float(g), 1)) for (k, f, q), g in zip(layout, gains)]); print("rms residual dB (<14k): before", round(float(np.sqrt(np.mean(((H) ** 2)[cen < 14000]))), 2), "after", round(float(np.sqrt(np.mean(((H - fit) ** 2)[cen < 14000]))), 2))
json.dump({"centers": cen.tolist(), "ircam": ir.tolist(), "model": md.tolist(), "target": H.tolist(), "fit": fit.tolist(), "sections": [{"type": k, "f": f, "q": q, "gain_db": round(float(g), 2)} for (k, f, q), g in zip(layout, gains)]}, open(OUT, "w"), indent=1)
