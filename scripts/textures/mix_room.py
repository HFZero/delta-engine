#!/usr/bin/env python3
"""Mix room/ renders (render_room.py) into technique-switch files: SM ord, then the texture technique, in the hall.
Gains: FS +10.5 (Tree), IS +4 (Tree), Liikkuva Close HS +7 / LS -1.5 (the room only takes Liikkuva's main = Close output).
Writes ../listen/textures/room_*.mp3 and room.json; the page section is added by mix_listen.py."""
import json, os, subprocess, sys, wave
import numpy as np
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import read_wav
OUT = "/Users/work/DELTA-Agent-Lab/string-sections/listen/textures"
G = {"FS_Lng_Sup_ST": 10.5, "FS_Lng_CLTr": 10.5, "IS_Lng": -4.0, "LIIK_HS_ST_Close": 7.0, "LIIK_LS_ST_Close": -1.5}
db = lambda g: 10 ** (g / 20)
idx = json.load(open("room/index.json"))
def seg(hall, mat, g):
    r = next(x for x in idx if x["hall"] == hall and x["material"] == mat and x["group"] == g)
    p = r["dir"]; p = os.path.join(p, "master.wav") if os.path.isdir(p) else p
    x = read_wav(p).astype(np.float64)
    a = r["t0"] - int(0.2 * 48000); y = x[a:r["end"]].copy(); f = int(0.5 * 48000); y[-f:] *= np.linspace(1, 0, f)[:, None]
    return y * db(G.get(g, 0.0))
def add(*xs):
    n = max(len(x) for x in xs); o = np.zeros((n, 2))
    for x in xs: o[:len(x)] += x
    return o
TECH = [("fs_st", "Frozen Super Sul Tasto (Tree)", ["FS_Lng_Sup_ST"]), ("fs_cltr", "Frozen Col Legno Tratto (Tree)", ["FS_Lng_CLTr"]),
        ("liik_st", "Liikkuva Sul Tasto (Close)", ["LIIK_HS_ST_Close", "LIIK_LS_ST_Close"]), ("is", "Intimate Long (Tree)", ["IS_Lng"])]
rows = []
for hall in sorted({x["hall"] for x in idx}):
    for mat in ("swell", "chords"):
        sm = seg(hall, mat, "SM")
        for key, label, gs in TECH:
            rows.append((f"room_{hall}_{mat}_{key}", hall, mat, label, np.concatenate([sm, add(*[seg(hall, mat, g) for g in gs])])))
peak = max(np.max(np.abs(x)) for *_, x in rows); common = db(-3.0) / peak
meta = []
for f, hall, mat, label, x in rows:
    y = (x * common).astype(np.float32); wav = f"{OUT}/{f}.wav"
    with wave.open(wav, "wb") as h:
        h.setnchannels(2); h.setsampwidth(2); h.setframerate(48000); h.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())
    subprocess.run(["lame", "-q2", "-b", "256", "--silent", wav, f"{OUT}/{f}.mp3"], check=True); os.remove(wav)
    M = y.mean(axis=1); meta.append({"file": f + ".mp3", "hall": hall, "material": mat, "label": label,
        "peak": float(20 * np.log10(np.max(np.abs(y)))), "rms": float(10 * np.log10(np.mean(M ** 2) + 1e-20))})
json.dump({"gains_db": G, "common_gain_db": float(20 * np.log10(common)), "files": meta}, open(f"{OUT}/room.json", "w"), indent=1)
print("ok", len(meta), "common %.1f dB" % (20 * np.log10(common)))
