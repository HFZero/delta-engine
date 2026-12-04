#!/usr/bin/env python3
"""chrom_compare.py <ircam wav> <ircam.json> <model wav> <model.json> <outdir>: A/B audio (same gain) and per-note spectral comparison (centroid, band balance)."""
import sys, os, json, subprocess, wave, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../timbre"); from lib import read_wav
iw, ij, mw, mj, O = sys.argv[1:6]; os.makedirs(O, exist_ok=True); sr = 48000
A = json.load(open(ij)); M = json.load(open(mj)); xa = read_wav(iw); xm = read_wav(mw)
oa = A["t_on"]; om = M["t_on"]       # align the first sound
def seg(x, o, a, b): return x[int((o + a) * sr): int((o + b) * sr)]
ca = [s for s in A["segments"] if s["peak_db"] > -60]; cm = [s for s in M["segments"] if s["peak_db"] > -60]
def feat(x):
    x = x.mean(1) if x.ndim > 1 else x; n = 1 << 14; w = np.hanning(len(x)); sp = np.abs(np.fft.rfft(x * w, n)) ** 2; fr = np.fft.rfftfreq(n, 1 / sr)
    cen = float((sp * fr).sum() / sp.sum()); tot = sp.sum() + 1e-18
    bands = [(0, 1000), (1000, 3000), (3000, 6000), (6000, 12000), (12000, 20000)]
    return cen, [10 * np.log10(sp[(fr >= a) & (fr < b)].sum() / tot + 1e-12) for a, b in bands]
rows = []
for s in ca:
    k = [m for m in cm if m["midi"] == s["midi"]]
    if not k: continue
    m = k[0]; xs = xa[int((s["start"] + .02) * sr): int((s["end"] + .0) * sr)]; xmm = xm[int((m["start"] + .02) * sr): int((m["end"]) * sr)]
    if len(xs) < 1500 or len(xmm) < 1500: continue
    ca_, ba = feat(xs); cm_, bm = feat(xmm); rows.append({"midi": s["midi"], "centroid_ircam": round(ca_), "centroid_model": round(cm_), "band_diff_db": [round(b - a, 1) for a, b in zip(ba, bm)]})
bd = np.array([r["band_diff_db"] for r in rows]); summ = {"bands_hz": ["0-1k", "1-3k", "3-6k", "6-12k", "12-20k"], "mean_model_minus_ircam_db": [round(float(v), 1) for v in bd.mean(0)],
  "mean_abs_level_error_db": None, "centroid_ratio_median": round(float(np.median([r["centroid_model"] / r["centroid_ircam"] for r in rows])), 2)}
g = 10 ** (6 / 20)
def wav(x, fn):
    pcm = (np.clip(x * g, -1, 1) * 32767).astype("<i2")
    with wave.open(fn + ".wav", "wb") as f: f.setnchannels(2); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", fn + ".wav", "-b:a", "160k", fn + ".mp3"], check=True); os.remove(fn + ".wav")
a = seg(xa, oa, -.25, 3.6); m = seg(xm, om, -.25, 3.6); pk = max(abs(a).max(), abs(m).max()) * g; print("peak after +6 dB:", round(float(pk), 2))
gap = np.zeros((int(.8 * sr), 2), dtype=np.float32); wav(a, O + "/ircam"); wav(m, O + "/model"); wav(np.concatenate([a, gap, m, gap, a, gap, m]), O + "/ab")
json.dump({"rows": rows, "summary": summ}, open(O + "/compare.json", "w"), indent=1); print(json.dumps(summ)); print("centroids", [(r["midi"], r["centroid_ircam"], r["centroid_model"]) for r in rows[::4]])
