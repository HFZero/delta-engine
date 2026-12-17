#!/usr/bin/env python3
"""brass_mix_variants.py <instrument> <model-only render> <ircam-only render> <eq.json> <outdir>: wet (master) and dry (sum of parts) variants with the matching EQ on the IRCAM
signal only, at 0 / 50 / 100 / 160 % of the fitted gains: wet = wet_model + EQ(wet_ircam) (the acoustics are linear for a fixed source), dry likewise.
All files are brought to -20 LUFS integrated (ffmpeg ebur128)."""
import sys, os, json, subprocess, re, wave, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../timbre"); sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lib import read_wav; import eq_apply as ea
INS, RM, RI, EQ, O = sys.argv[1:6]; os.makedirs(O, exist_ok=True); sr = 48000
ix = json.load(open(RM + "/index.json")); t0 = int(ix["t0"]) + int(0.5 * sr)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/.."); from brass_ks import INSTR; I = INSTR[INS]; parts = [I["model"]] + list(I["parts"])
wm = read_wav(RM + "/master.wav"); wi = read_wav(RI + "/master.wav")
dm = read_wav(f"{RM}/{I['model']}.wav"); di = sum(read_wav(f"{RI}/{p}.wav") for p in parts)
n = min(len(wm), len(wi), len(dm), len(di)); wm, wi, dm, di = wm[:n], wi[:n], dm[:n], di[:n]
E = json.load(open(EQ))
def scaled(k):
    e = json.loads(json.dumps(E)); [s.__setitem__("gain_db", s["gain_db"] * k) for s in e["sections"]]; json.dump(e, open(f"{O}/_eq.json", "w")); return ea.load_eq(f"{O}/_eq.json")
def lufs(fn):
    r = subprocess.run(["ffmpeg", "-i", fn, "-af", "ebur128=peak=true", "-f", "null", "-"], capture_output=True, text=True).stderr; return float(re.findall(r"I:\s+(-?[\d.]+) LUFS", r)[-1])
def out(x, name):
    x = x[t0:]; y = x / max(1e-9, np.abs(x).max()) * 0.5; tmp = f"{O}/_t.wav"; ea.write_wav(tmp, y.astype("<f4"))
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", tmp, "-c:a", "pcm_s16le", f"{O}/_t16.wav"]); l = lufs(f"{O}/_t16.wav"); y = y * 10 ** ((-20.0 - l) / 20); pk = np.abs(y).max()
    if pk > .97: y *= .97 / pk
    pcm = (np.clip(y, -1, 1) * 32767).astype("<i2")
    with wave.open(f"{O}/_o.wav", "wb") as f: f.setnchannels(2); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", f"{O}/_o.wav", "-b:a", "160k", f"{O}/{name}.mp3"], check=True)
for tag, k in (("orig", 0.0), ("soft", 0.5), ("current", 1.0), ("strong", 1.6)):
    m = scaled(k) if k else (lambda fr: np.ones(len(fr)))
    out(wm + ea.apply(wi, m), f"wet_{tag}"); out(dm + ea.apply(di, m), f"dry_{tag}"); print(tag, "done", flush=True)
for f in os.listdir(O):
    if f.startswith("_"): os.remove(f"{O}/{f}")
