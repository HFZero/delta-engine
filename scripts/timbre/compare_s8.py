#!/usr/bin/env python3
"""compare_s8.py <run dir> <rdir> <out dir>: contour error, vibrato, timbre of the modelled replica vs the reference numbers, and the replica audio (stereo mp3, model only)."""
import json, os, sys, subprocess, wave
import numpy as np
sys.path.insert(0, os.path.dirname(__file__)); from lib import read_wav, features
from ref_levels_lib import load, kw
from f0track import vib
R, rd, O = sys.argv[1:4]; os.makedirs(O, exist_ok=True); sr = 48000
ref = json.load(open(f"{R}/ref_s8.json")); rt = np.array(ref["t"]); rL = np.array(ref["L"]); ix = {c["id"]: c for c in json.load(open(f"{rd}/index.json"))["cells"]}
M = read_wav(f"{rd}/master.wav"); D = read_wav(f"{rd}/V_Fl_1.wav").mean(1)
def kwl(x, rate=sr):
    y = kw(x, rate); h = int(0.02 * rate); n = int(0.06 * rate)
    return np.array([10 * np.log10(np.mean(y[i * h:i * h + n] ** 2) + 1e-12) - 0.691 for i in range((len(y) - n) // h)])
# gain: peak of the model wet master (stereo power) matched to the reference peak
Lw = {}; out = np.zeros((int(9.5 * sr), 2))
for nm, note in zip("AB", ref["notes"]):
    c = ix[nm]; a = c["on"]; seg = M[a:a + int((note["end"] - note["start"] + 4.5) * sr)]; Lw[nm] = kwl(seg.mean(1))
G = ref["Lmax"] - max(v[:int((note["end"] - note["start"]) / 0.02)].max() for v, note in zip(Lw.values(), ref["notes"])); print("replica gain (dB) to reference loudness:", round(G, 1))
for nm, note in zip("AB", ref["notes"]):
    c = ix[nm]; a = c["on"]; n = note["end"] - note["start"]; seg = M[a:a + int((n + 4.5) * sr)] * 10 ** (G / 20); s0 = int(note["start"] * sr); out[s0:s0 + len(seg)] += seg[:len(out) - s0]
    # contour error (wet model vs reference), 20 ms, over the note
    k = int(n / 0.02); m = Lw[nm][:k] + G; r = rL[int(note["start"] / 0.02):int(note["start"] / 0.02) + k]; e = m - r
    print(f"note {nm} pitch {note['pitch']}: contour error rms {np.sqrt(np.mean(e ** 2)):.1f} dB, mean {e.mean():+.1f}, model span {np.ptp(m):.0f} dB vs ref span {np.ptp(r):.0f} dB, corr {np.corrcoef(m, r)[0, 1]:.2f}")
    # vibrato of the dry model (steady middle part)
    mid0 = 0.3 + (0.2 * n); v = vib(D, sr, note["pitch"], (c["on"] / sr) + 0.5, (c["on"] / sr) + n - 0.3)
    print(f"   vibrato model: rate {v[0]:.1f} Hz depth {v[1]:.1f} cents (peak) resid {v[2]:.1f}")
G2 = 0.89 / np.abs(out).max(); pcm = (out * min(1, G2) * 32767).astype("<i2")
fn = f"{O}/replica_vertical"; w = wave.open(fn + ".wav", "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(sr); w.writeframes(pcm.tobytes()); w.close()
subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", fn + ".wav", "-b:a", "160k", fn + ".mp3"], check=True); os.remove(fn + ".wav")
# timbre: reference steady windows vs model (wet), octave-band shape and centroid, level removed
x, rsr = load(f"{R}/ref_dl/vertical.wav"); T0 = 174.4
def bands(sig, rate, p, t0, t1):
    f = features(sig, rate, p, t0, t1); b = np.array(f["bands"]); be = [200 * 2 ** (i / 3) for i in range(0, 20) if 200 * 2 ** (i / 3) <= 16000]
    cen = np.array([np.sqrt(a * c) for a, c in zip(be[:-1], be[1:])]); db = 10 * np.log10(b); return cen, db - db.max(), float((cen * b).sum() / b.sum())
for nm, note, (a, b) in zip("AB", ref["notes"], ((1.1, 1.8), (5.3, 6.1))):
    xr = x[int((T0 + note["start"]) * rsr):]; xm = M[ix[nm]["on"]:].mean(1)
    cr, dr, cenr = bands(xr, rsr, note["pitch"], a - note["start"], b - note["start"]); cm, dm, cenm = bands(xm, sr, note["pitch"], a - note["start"], b - note["start"])
    d3 = dm - dr
    print(f"note {nm} timbre: centroid ref {cenr:.0f} Hz, model {cenm:.0f} Hz; model-ref band shape (dB, 1/3 oct): " + ", ".join(f"{int(c)}:{v:+.0f}" for c, v in zip(cm[::2], d3[::2])))
