#!/usr/bin/env python3
"""compose_s6.py <run dir> <out dir>: flute 1 vs flute 2 (UVI modelled) vs IRCAM Ord, C4 and G4, p/mf/f. Models: vel 64, CC1 0, close mic only (CC109 127, others 0), Virtual Space off.
Model wind picked per dynamic so that the steady level (0.5-1.3 s) is nearest to IRCAM's, then gain-matched exactly. Prints level/centroid/partial balance. mono mp3."""
import json, os, sys, subprocess, wave
import numpy as np
sys.path.insert(0, os.path.dirname(__file__)); from lib import read_wav, features
R, O = sys.argv[1:3]; os.makedirs(O, exist_ok=True); sr = 48000; n = int(1.9 * sr)
ixI = {c["id"]: c for c in json.load(open(f"{R}/r16/index.json"))["cells"]}; ixM = {c["id"]: c for c in json.load(open(f"{R}/r19/index.json"))["cells"]}
wI = read_wav(f"{R}/r16/IR_Fl_Cls.wav").mean(1); W = {t: read_wav(f"{R}/r19/{t}.wav").mean(1) for t in ("V_Fl_1", "V_Fl_2")}
def seg(w, c): return w[c["on"]:c["on"] + n].copy()
def lvl(x): return 20 * np.log10(np.sqrt(np.mean(x[int(.5 * sr):int(1.3 * sr)] ** 2)) + 1e-9)
def cen(x, p):
    f = features(x, sr, p, 0.5, 1.3); b = f["partials"]; pw = np.array(b); k = np.arange(1, len(pw) + 1); return float((pw * k).sum() / pw.sum()), [round(10 * np.log10(v / b[0]), 1) for v in b[1:4]]
files = []; rows = []
for p in (60, 67):
    for cc, nm in ((20, "p"), (60, "mf"), (100, "f")):
        ir = seg(wI, ixI[f"IR|{p}|{cc}|0"]); li = lvl(ir); parts = [ir]; row = {"pitch": p, "dyn": nm, "ircam": cen(ir, p)}
        for t in ("V_Fl_1", "V_Fl_2"):
            best = min((30, 50, 70, 90, 110, 127), key=lambda w: abs(lvl(seg(W[t], ixM[f"{t}|{p}|{w}"])) - li)); m = seg(W[t], ixM[f"{t}|{p}|{best}"])
            row[t] = {"wind": best, "level_err_db": round(lvl(m) - li, 1), "cen": cen(m, p)}; parts.append(m * 10 ** ((li - lvl(m)) / 20))
        rows.append(row); files.append((p, nm, np.concatenate(parts)))
G = 0.89 / max(np.abs(x).max() for *_, x in files)
for p, nm, x in files:
    fn = f"{O}/F2_{p}_{nm}"; pcm = (np.clip(x * G, -1, 1) * 32767).astype("<i2")
    with wave.open(fn + ".wav", "wb") as f: f.setnchannels(1); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
    subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-i", fn + ".wav", "-b:a", "128k", fn + ".mp3"], check=True); os.remove(fn + ".wav")
for r in rows: print(r["pitch"], r["dyn"], "IR cen %.2f h2-4 %s" % r["ircam"], "| F1 w%d err %.1f cen %.2f %s" % (r["V_Fl_1"]["wind"], r["V_Fl_1"]["level_err_db"], *r["V_Fl_1"]["cen"]), "| F2 w%d err %.1f cen %.2f %s" % (r["V_Fl_2"]["wind"], r["V_Fl_2"]["level_err_db"], *r["V_Fl_2"]["cen"]))
pass
