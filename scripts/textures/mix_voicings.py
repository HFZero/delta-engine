#!/usr/bin/env python3
"""Technique-switch files for the wide voicings (render_voicings.py): for each chord SM ord, then the texture.
Dry (FS/IS Tree, Liikkuva Tree narrowed 0.65) and in each hall (Liikkuva Close, the room takes the main output only).
Gains: FS +10.5, Liikkuva Tree HS +0.5 / LS -3.5 (room Close HS +7 / LS -1.5), Intimate in two variants 0 and -4 dB.
Level vs SM ord per chord (steady 0.5-3.5 s, mid RMS). -> ../listen/textures/vc_*.mp3, voicings.json, MEASURE table."""
import json, os, subprocess, sys, wave
import numpy as np
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import read_wav
OUT = "/Users/work/DELTA-Agent-Lab/string-sections/listen/textures"; SR = 48000
db = lambda g: 10 ** (g / 20)
ix = json.load(open("voicings/index.json")); P = ix["passes"]; NV = len(ix["voicings"]); D = int(ix["dur"] * SR)
HALLS = list(dict.fromkeys(p["hall"] for p in P))
def pas(h, g): return next(p for p in P if p["hall"] == h and p["group"] == g)
def rd(path): return read_wav(path).astype(np.float64)
def narrow(x, k=0.65):
    m = (x[:, 0] + x[:, 1]) / 2; s = (x[:, 0] - x[:, 1]) / 2 * k; return np.stack([m + s, m - s], axis=1)
def add(*xs):
    n = max(len(x) for x in xs); o = np.zeros((n, 2))
    for x in xs: o[:len(x)] += x
    return o
def sig(where, g):
    """(signal, t0): where = 'dry' or a hall."""
    if where == "dry":
        p = pas(HALLS[0], g)
        if g == "SM": return add(*[rd(f"{p['dir']}/{t}.wav") for t in ["SM_En_Db", "SM_En_Vc", "SM_En_Vla", "SM_En_Vln2", "SM_En_Vln1"]]), p["t0"]
        if g.startswith("LIIK"): return narrow(rd(f"{p['dir']}/{g}.out2.wav")), p["t0"]
        return rd(f"{p['dir']}/{g}.wav"), p["t0"]
    p = pas(where, g); return rd(f"{p['dir']}/master.wav"), p["t0"]
GAIN = {"dry": {"FS_Lng_Sup_ST": 10.5, "FS_Lng_CLTr": 10.5, "LIIK_HS_ST_Close": -1.5, "LIIK_LS_ST_Close": -6.5},
        "room": {"FS_Lng_Sup_ST": 10.5, "FS_Lng_CLTr": 10.5, "LIIK_HS_ST_Close": 5.0, "LIIK_LS_ST_Close": -4.5}}
VAR = [("fs_st", "Frozen Super Sul Tasto", ["FS_Lng_Sup_ST"], None), ("fs_cltr", "Frozen Col Legno Tratto", ["FS_Lng_CLTr"], None),
       ("liik_st", "Liikkuva Sul Tasto", ["LIIK_HS_ST_Close", "LIIK_LS_ST_Close"], None),
       ("is_0", "Intimate Long, 0 dB", ["IS_Lng"], 0.0), ("is_m4", "Intimate Long, −4 dB", ["IS_Lng"], -4.0)]
def chord(x, t0, i, tail=0.8):
    y = x[t0 + i * D: t0 + i * D + D + int(tail * SR)].copy(); f = int(0.3 * SR); y[-f:] *= np.linspace(1, 0, f)[:, None]; return y
def lvl(y): m = y[int(0.5 * SR): int(3.5 * SR)].mean(axis=1); return 10 * np.log10(np.mean(m ** 2) + 1e-20)
rows, table = [], []
for where in ["dry"] + HALLS:
    gk = "dry" if where == "dry" else "room"
    sm, s0 = sig(where, "SM")
    for key, label, gs, isg in VAR:
        parts = []
        for g in gs:
            x, t0 = sig(where, g); gain = isg if isg is not None else GAIN[gk][g]; parts.append((x * db(gain), t0))
        segs, diffs = [], []
        for i in range(NV):
            a = chord(sm, s0, i); b = add(*[chord(x, t0, i) for x, t0 in parts])
            segs += [a, b]; diffs.append(lvl(b) - lvl(a))
        rows.append((f"vc_{where}_{key}", where, label, np.concatenate(segs)))
        table.append({"where": where, "variant": key, "label": label, "per_chord_db": [round(d, 1) for d in diffs], "median_db": round(float(np.median(diffs)), 1)})
peak = max(np.max(np.abs(x)) for *_, x in rows)
meta = []
for f, where, label, x in rows:
    # one common gain per place (dry vs each hall), so dry and room are each loud enough
    pk = max(np.max(np.abs(z)) for _, w, _, z in rows if w == where); y = (x * db(-3.0) / pk).astype(np.float32)
    wav = f"{OUT}/{f}.wav"
    with wave.open(wav, "wb") as h:
        h.setnchannels(2); h.setsampwidth(2); h.setframerate(SR); h.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())
    subprocess.run(["lame", "-q2", "-b", "256", "--silent", wav, f"{OUT}/{f}.mp3"], check=True); os.remove(wav)
    meta.append({"file": f + ".mp3", "where": where, "label": label})
json.dump({"voicings": ix["voicings"], "files": meta, "levels": table}, open(f"{OUT}/voicings.json", "w"), indent=1)
for t in table: print(f"{t['where']:20s} {t['variant']:8s} median {t['median_db']:6.1f}  per chord {t['per_chord_db']}")
