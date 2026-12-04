#!/usr/bin/env python3
"""compose_s7w.py <run dir> <out dir>: wet (Elbphilharmonie, Decca, soloist_front) version of the stage 7 phrases. Each note rendered alone through the hall (r21 master),
gains applied afterwards (the hall is linear, so gain before/after is the same). Stereo mp3."""
import json, os, sys, subprocess, wave
import numpy as np
sys.path.insert(0, os.path.dirname(__file__)); from lib import read_wav
R, O = sys.argv[1:3]; os.makedirs(O, exist_ok=True); sr = 48000
res = json.load(open(f"{R}/r20/s7.json")); ix = {c["id"]: c for c in json.load(open(f"{R}/r21/index.json"))["cells"]}
M = read_wav(f"{R}/r21/master.wav"); TRIM = {"Aeol": -15.0, "KeyC": -2.0, "TongueRam": -2.0, "PlaySing": -4.0}   # level_trim_db of flute_1.performer.json
P = {"A_mp": [("MOD", 60, 50), ("MOD", 67, 50), ("Flz", 72, 50), ("NH", 79, 50), ("MOD", 72, 50), ("Aeol", 67, 50), ("Aeol", 72, 50), ("MOD", 60, 50)],
     "B_f": [("MOD", 72, 100), ("MOD", 79, 100), ("KeyC", 72, 100), ("KeyC", 79, 100), ("TongueRam", 67, 100), ("Flz", 84, 100), ("MOD", 72, 100), ("PlaySing", 60, 100), ("MOD", 67, 100)]}
def phrase(notes, after, trim=True, step=1.45):
    out = np.zeros((int((len(notes) * step + 5) * sr), 2))
    for i, (nm, p, c) in enumerate(notes):
        cell = ix[f"{nm}|{p}|{c}"]; x = M[cell["on"] - 480: cell["on"] + int(4.6 * sr)].copy(); g = 0.0
        if after: g = res[f"Ord|{p}|{c}"]["lufs"] - res[f"MOD|{p}|{c}"]["lufs"] if nm == "MOD" else (TRIM.get(nm, 0.0) if trim else 0.0)
        x *= 10 ** (g / 20); x[-9600:] *= np.linspace(1, 0, 9600)[:, None]; a = int(i * step * sr); out[a:a + len(x)] += x
    return out
files = {}
for k, notes in P.items():
    files[f"{k}_before"] = phrase(notes, False); files[f"{k}_after"] = phrase(notes, True)
    if k == "A_mp": files[f"{k}_after_untrimmed"] = phrase(notes, True, trim=False)
G = 0.89 / max(np.abs(x).max() for x in files.values()); print("common gain dB", 20 * np.log10(G))
for k, x in files.items():
    fn = f"{O}/W_{k}"; pcm = (np.clip(x * G, -1, 1) * 32767).astype("<i2")
    with wave.open(fn + ".wav", "wb") as f: f.setnchannels(2); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", fn + ".wav", "-b:a", "160k", fn + ".mp3"], check=True); os.remove(fn + ".wav")
