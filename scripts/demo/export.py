#!/usr/bin/env python3
"""export.py <render dir> <out dir>: dry (sum of the part captures) and wet (master with acoustics) as stereo mp3, loudness matched
(same integrated LUFS, ffmpeg ebur128; no limiter, so peaks stay as rendered), plus marks.json (section start times)."""
import json, os, subprocess, sys, wave, re
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre"); sys.path.insert(0, HERE)
from lib import read_wav
import importlib.util
R, O = sys.argv[1:3]; os.makedirs(O, exist_ok=True)
ix = json.load(open(R + "/index.json")); sr = int(ix["sr"]); t0 = int(ix["t0"]) + int(0.5 * sr)   # piece time 0 = index t0; first note at 1.0 s -> file starts 0.5 s before it
dry = sum(read_wav(f"{R}/{p}.wav") for p in ("V_Fl_1", "IR_Fl_Cls", "IR_Fl_Ext", "IR_Fl_Trns")); wet = read_wav(R + "/master.wav")
def wav(x, fn):
    pcm = (np.clip(x, -1, 1) * 32767).astype("<i2")
    with wave.open(fn, "wb") as f: f.setnchannels(2); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
def lufs(fn):
    r = subprocess.run(["ffmpeg", "-i", fn, "-af", "ebur128=peak=true", "-f", "null", "-"], capture_output=True, text=True).stderr
    return float(re.findall(r"I:\s+(-?[\d.]+) LUFS", r)[-1])
res = {}
for name, x in (("dry", dry), ("wet", wet)):
    x = x[max(0, t0):]; tmp = f"{O}/{name}_tmp.wav"; wav(np.clip(x / max(1e-9, np.abs(x).max()) * 0.5, -1, 1), tmp); res[name] = (x, lufs(tmp)); os.remove(tmp)
target = min(v[1] for v in res.values()) + 0   # loudness of the quieter one; the louder is brought down to it
peak = {}
for name, (x, l) in res.items():
    g = 10 ** (((-20.0) - l - 20 * np.log10(0.5 / 1) * 0) / 20)       # base: -20 LUFS integrated
    y = x / max(1e-9, np.abs(x).max()) * 0.5; y = y * 10 ** ((-20.0 - l) / 20)
    pk = float(np.abs(y).max()); peak[name] = pk
    if pk > 0.97: y *= 0.97 / pk
    fn = f"{O}/flute_{name}"; wav(y, fn + ".wav"); subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", fn + ".wav", "-b:a", "160k", fn + ".mp3"], check=True); os.remove(fn + ".wav")
marks = ix.get("marks")
if not marks:
    spec = importlib.util.spec_from_file_location("fi", HERE + "/flute_improv.py"); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); m.piece(); marks = m.MARKS
marks = [[round(t - 0.5, 2), l] for t, l in marks]
json.dump({"marks": marks, "duration": ix["duration"], "peaks": peak, "lufs_in": {k: v[1] for k, v in res.items()}}, open(O + "/marks.json", "w"), ensure_ascii=False, indent=1)
print(peak, {k: v[1] for k, v in res.items()})
