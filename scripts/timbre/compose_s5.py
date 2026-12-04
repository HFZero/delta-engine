#!/usr/bin/env python3
"""compose_s5.py <run dir> <out dir>: attack/release A/B. Per note and dynamic: IRCAM Ord | model vel 100 (old) | model vel 64 | model with the per-pitch velocity table (envelope fit).
Each 1.9 s (1.5 s note + release), steady level (0.8-1.3 s) of every model note set to IRCAM's, so only the envelope/timbre differs. Mono mp3 via ffmpeg."""
import json, os, sys, subprocess, wave
import numpy as np
sys.path.insert(0, os.path.dirname(__file__)); from lib import read_wav
R, O = sys.argv[1:3]; os.makedirs(O, exist_ok=True); sr = 48000
fit = json.load(open(f"{R}/r17/fit_s5.json"))["cells"]; TAB = {60: 127, 64: 56, 72: 100, 76: 20, 84: 88}
ixI = {c["id"]: c for c in json.load(open(f"{R}/r16/index.json"))["cells"]}; ixM = {c["id"]: c for c in json.load(open(f"{R}/r17/index.json"))["cells"]}
wI = read_wav(f"{R}/r16/IR_Fl_Cls.wav").mean(1); wM = read_wav(f"{R}/r17/V_Fl_1.wav").mean(1); n = int(1.9 * sr)
def seg(w, c): return w[c["on"]:c["on"] + n].copy()
def steady(x): return np.sqrt(np.mean(x[int(.8 * sr):int(1.3 * sr)] ** 2))
files = []
for p in TAB:
    for cc in (60, 100):
        ir = seg(wI, ixI[f"IR|{p}|{cc}|0"]); w = fit[f"{p}|{cc}"]["wind_used"]; parts = [ir]
        for v in (100, 64, TAB[p]):
            m = seg(wM, ixM[f"M|{p}|{v}|{w}"]); parts.append(m * steady(ir) / steady(m))
        x = np.concatenate([np.concatenate([q, np.zeros(int(0.0 * sr))]) for q in parts]); files.append((p, cc, x))
G = 0.89 / max(np.abs(x).max() for _, _, x in files)
for p, cc, x in files:
    fn = f"{O}/Env_{p}_cc{cc}"; pcm = (np.clip(x * G, -1, 1) * 32767).astype("<i2")
    with wave.open(fn + ".wav", "wb") as f: f.setnchannels(1); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", fn + ".wav", "-b:a", "128k", fn + ".mp3"], check=True); os.remove(fn + ".wav")
print(len(files), "files ->", O)
