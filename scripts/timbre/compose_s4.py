#!/usr/bin/env python3
"""compose_s4.py <run dir with r16, r10> <out dir>: A/B pairs for the per-note IRCAM correction (stage 4). Each file: IRCAM raw | IRCAM corrected (alpha 0.5, rule gain+EQ)
| IRCAM corrected (alpha 1) | modelled flute natural (CC11 = CC1, default mics, no EQ), 1.5 s each, 0.4 s gaps, dry mono->stereo. The model is shifted by the anchor K so that
all four share one level scale (IRCAM raw and the model differ by the real offset of the rule). One global gain keeps the loudest file at -1 dBFS. numpy only."""
import json, os, sys, wave
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))
from lib import read_wav
R, O = sys.argv[1:3]; os.makedirs(O, exist_ok=True); sr = 48000
a5 = json.load(open(f"{R}/r16/fit_s4_a0.5.json")); a1 = json.load(open(f"{R}/r16/fit_s4_a1.json"))
ixI = {c["id"]: c for c in json.load(open(f"{R}/r16/index.json"))["cells"]}; ixM = {c["id"]: c for c in json.load(open(f"{R}/r10/index.json"))["cells"]}
wI = read_wav(f"{R}/r16/IR_Fl_Cls.wav"); wM = read_wav(f"{R}/r10/V_Fl_1.wav"); FM = json.load(open(f"{R}/r10/feat.json"))
def biquad_db(kind, f0, gdb, q, f):
    A = 10 ** (gdb / 40); w0 = 2 * np.pi * f0 / sr; al = np.sin(w0) / (2 * q); cw = np.cos(w0)
    if kind == "peak": b = [1 + al * A, -2 * cw, 1 - al * A]; a = [1 + al / A, -2 * cw, 1 - al / A]
    else:
        al = np.sin(w0) / 2 * np.sqrt((A + 1 / A) * 0 + 2); sq = 2 * np.sqrt(A) * al
        b = [A * ((A + 1) + (A - 1) * cw + sq), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - sq)]; a = [(A + 1) - (A - 1) * cw + sq, 2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - sq]
    z = np.exp(-1j * 2 * np.pi * f / sr); return 20 * np.log10(np.abs((b[0] + b[1] * z + b[2] * z ** 2) / (a[0] + a[1] * z + a[2] * z ** 2)))
def apply(x, fit, p, cc):
    """x mono; level gain (table, linear in CC between grid points, in dB) + the fitted global EQ, applied zero-phase in the FFT domain"""
    G = fit["gain_db"][str(p)]; g = float(np.interp(cc, fit["cc_grid"], [G[str(c)] for c in fit["cc_grid"]])); eg = fit["eq"]["gains_db_by_cc"][str(fit["cc_grid"][0])]
    n = len(x); X = np.fft.rfft(x); f = np.fft.rfftfreq(n, 1 / sr); r = sum(biquad_db(k["type"], k["f0"], gi, k["q"], np.maximum(f, 1.0)) for k, gi in zip(fit["eq"]["filters"], eg))
    return np.fft.irfft(X * 10 ** ((r + g) / 20), n)
def seg(w, c, n=1.5): return w[c["on"]:c["on"] + int(n * sr)].mean(1)
Wn = [15, 30, 60, 90, 127]; sil = np.zeros(int(0.4 * sr)); files = {}; meta = []
for p in (60, 66, 72, 78, 84):
    for cc in (20, 60, 100, 127):
        ir = seg(wI, ixI[f"IR|{p}|{cc}|0"]); w = min(Wn, key=lambda v: abs(v - max(cc, 15))); m = seg(wM, ixM[f"C-mix|{p}|{w}"])
        lm_w = FM[f"C-mix|{p}|{w}"]["level"]; lm = a5["model_level_db"][str(p)][str(cc)]; mg = 10 ** ((lm - lm_w + a5["anchor_K_db"]) / 20)   # model at CC11 = CC1, anchored to the IRCAM scale
        files[f"Ord_{p}_cc{cc}.wav"] = np.concatenate([ir, sil, apply(ir, a5, p, cc), sil, apply(ir, a1, p, cc), sil, m * mg])
        meta.append({"pitch": p, "cc": cc, "ircam_level_db": a5["ircam_level_db"][str(p)][str(cc)], "target_a05_db": float(np.interp(cc, a5["cc_grid"], [a5["target_db"][str(p)][str(c)] for c in a5["cc_grid"]])),
                     "target_a1_db": float(np.interp(cc, a1["cc_grid"], [a1["target_db"][str(p)][str(c)] for c in a1["cc_grid"]])), "model_anchored_db": lm + a5["anchor_K_db"]})
peak = max(float(np.abs(x).max()) for x in files.values()); G = 0.89 / peak
for k, x in files.items():
    pcm = (np.clip(np.stack([x, x], 1) * G, -1, 1) * 32767).astype("<i2")
    with wave.open(f"{O}/{k}", "wb") as f: f.setnchannels(2); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
open(f"{O}/index.html", "w").write("<meta charset=utf-8><title>IRCAM per-note correction A/B</title><h3>Order in each file: IRCAM raw | corrected alpha 0.5 | corrected alpha 1 | modelled flute natural (1.5 s each)</h3>" +
    "".join(f"<p>{k}<br><audio controls src='{k}'></audio></p>" for k in sorted(files)))
json.dump(meta, open(f"{O}/meta.json", "w"), indent=1); print(len(files), "files, global gain %.2f dB ->" % (20 * np.log10(G)), O)
