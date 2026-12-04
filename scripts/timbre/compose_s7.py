#!/usr/bin/env python3
"""compose_s7.py <run dir> <out dir>: phrases where the flute passes from the modelled V_Fl_1 into IRCAM techniques and back.
before = raw renders; after = model gain-matched to IRCAM Ord per pitch/dynamic (K-weighted LUFS of the note) + technique trims.
Writes mono mp3 + gains.json."""
import json, os, sys, subprocess, wave
import numpy as np
sys.path.insert(0, os.path.dirname(__file__)); from lib import read_wav
R, O = sys.argv[1:3]; os.makedirs(O, exist_ok=True); sr = 48000
res = json.load(open(f"{R}/r20/s7.json")); ix = {c["id"]: c for c in json.load(open(f"{R}/r20/index.json"))["cells"]}
W = {t: read_wav(f"{R}/r20/{t}.wav").mean(1) for t in ("V_Fl_1", "IR_Fl_Cls", "IR_Fl_Ext")}
TRIM = {"Aeol": -15.0, "KeyC": -2.0, "TongueRam": -2.0, "PlaySing": -4.0}   # level_trim_db of flute_1.performer.json
def seg(name, p, c, after, trim=True):
    cid = f"{name}|{p}|{c}"; cell = ix[cid]; w = W[cell["token"]]; x = w[cell["on"] - 480: cell["on"] + int(1.85 * sr)].copy()
    g = 0.0
    if after:
        if name == "MOD": g = res[f"Ord|{p}|{c}"]["lufs"] - res[cid]["lufs"]
        elif trim: g = TRIM.get(name, 0.0)
    n = len(x); x *= 10 ** (g / 20); x[-4800:] *= np.linspace(1, 0, 4800)
    return x, g
def phrase(notes, after, step=1.45, trim=True):
    out = np.zeros(int((len(notes) * step + 2.5) * sr)); gl = []
    for i, (nm, p, c) in enumerate(notes):
        x, g = seg(nm, p, c, after, trim); a = int(i * step * sr); out[a:a + len(x)] += x; gl.append(round(g, 1))
    return out, gl
P = {"A_mp": [("MOD", 60, 50), ("MOD", 67, 50), ("Flz", 72, 50), ("NH", 79, 50), ("MOD", 72, 50), ("Aeol", 67, 50), ("Aeol", 72, 50), ("MOD", 60, 50)],
     "B_f": [("MOD", 72, 100), ("MOD", 79, 100), ("KeyC", 72, 100), ("KeyC", 79, 100), ("TongueRam", 67, 100), ("Flz", 84, 100), ("MOD", 72, 100), ("PlaySing", 60, 100), ("MOD", 67, 100)]}
files = {}; info = {}
for k, notes in P.items():
    for tag, aft in (("before", False), ("after", True)): files[f"{k}_{tag}"], gl = phrase(notes, aft); info[f"{k}_{tag}"] = gl
    files[f"{k}_after_untrimmed"], _ = phrase(notes, True, trim=False)
G = 0.89 / max(np.abs(x).max() for x in files.values())
for k, x in files.items():
    fn = f"{O}/{k}"; pcm = (np.clip(x * G, -1, 1) * 32767).astype("<i2")
    with wave.open(fn + ".wav", "wb") as f: f.setnchannels(1); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", fn + ".wav", "-b:a", "128k", fn + ".mp3"], check=True); os.remove(fn + ".wav")
json.dump({"gain_db_per_note": info, "common_gain_db": float(20 * np.log10(G)), "trim": TRIM}, open(f"{O}/gains.json", "w"), indent=1); print(info, 20 * np.log10(G))
