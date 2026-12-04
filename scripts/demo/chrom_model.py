#!/usr/bin/env python3
"""chrom_model.py <sock> <ircam analysis.json> <outdir> [iterations=4]: plays the IRCAM chromatic scale on the modelled flute V_Fl_1 (legato, close mic only,
no change of any model setting: neutral V_BASE, no EQ). Closed loop: per iteration the CC11 lane (50 Hz) and the note times are corrected from the
difference between the model's and IRCAM's level envelope / note starts. Writes outdir/it<N>.wav (V_Fl_1 dry) and outdir/plan.json (the final events)."""
import sys, os, json, time, subprocess, numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre"); from lib import Engine, V_BASE, read_wav
import importlib; fi = importlib.import_module("flute_improv")
sock, ana, out = sys.argv[1:4]; ITER = int(sys.argv[4]) if len(sys.argv) > 4 else 4; VB = dict(V_BASE); VB.update({int(k): v for k, v in json.loads(sys.argv[5]).items()} if len(sys.argv) > 5 else {}); os.makedirs(out, exist_ok=True)
A = json.load(open(ana)); T = np.array(A["t"]); L = np.array(A["level"]); segs = A["segments"]; sr = 48000
starts = np.array([s["start"] for s in segs[:-1]]) if segs[-1]["midi"] == 79 else np.array([s["start"] for s in segs])
segs = [s for s in segs if s["peak_db"] > -60]; starts = np.array([s["start"] for s in segs]); mid = [s["midi"] for s in segs]
t_end = A["t_off"]; END_NOTE = 3.92      # the last note is released here (IRCAM decays from 4.0 s)
def pitch_at(t):
    i = int(np.searchsorted(starts, t + 0.03, side="right") - 1); return mid[max(0, min(len(mid) - 1, i))]
def target_level(t): return float(np.interp(t, T, L))
def wind_for(p, level):
    c = fi.L["curves"][str(min(84, max(60, p)))]; return int(round(float(np.interp(level, c["levels_mix"], c["winds"]))))
e = Engine(sock); e.call({"cmd": "performer.init", "name": "flute_demo"})
corr_t = np.zeros(len(segs)); corr_l = lambda t: 0.0; lvl_corr = np.zeros(len(T))      # dB added to the target
def analyse(wav):
    r = subprocess.run([sys.executable, HERE + "/chrom_analyse.py", wav, wav + ".json"], capture_output=True, text=True); return json.load(open(wav + ".json"))
for it in range(ITER + 1):
    cap = e.call({"cmd": "capture.start", "path": f"{out}/it{it}.wav", "tokens": ["V_Fl_1"], "master": False}); st = cap["startPosition"]
    now = e.call({"cmd": "engine.status"})["anchor"]["position"]; B = now + int(1.5 * sr)       # B = file time 0 of the capture is st; ircam time t -> position B + ...
    base = B - st                                                                                  # file offset (samples) of the timeline origin
    ev = []; add = lambda t, k, v: ev.append({"at": B + int(round(t * sr)), "type": "cc", "channel": 1, "controller": k, "value": int(max(0, min(127, v))), "part": "V_Fl_1"})
    for k, v in VB.items(): add(-0.5, k, v)
    for i, s in enumerate(segs):
        t0 = s["start"] + corr_t[i] - 0.015; t1 = (segs[i + 1]["start"] + corr_t[i + 1] - 0.015 + 0.02) if i + 1 < len(segs) else END_NOTE
        add(t0 - 0.03, 11, wind_for(s["midi"], target_level(s["start"]) + lvl_corr[np.searchsorted(T, s["start"])]) + 1)
        ev.append({"at": B + int(round(t0 * sr)), "type": "noteOn", "note": s["midi"], "velocity": 64, "technique": "Leg"})
        ev.append({"at": B + int(round(t1 * sr)), "type": "noteOff", "note": s["midi"]})
    for k in range(int((t_end - 0.9) * 50)):
        t = 0.9 + k * 0.02; j = min(len(T) - 1, int(round(t / (T[1] - T[0]))))
        if t < END_NOTE: add(t + 0.03, 11, wind_for(pitch_at(t), target_level(t) + lvl_corr[j]))
    ev.sort(key=lambda x: (x["at"], 0 if x["type"] == "cc" else 1 if x["type"] == "noteOff" else 2))
    e.call({"cmd": "performer.events.schedule", "name": "flute_demo", "events": ev}); time.sleep(B / 1e9 if False else 0)
    while e.call({"cmd": "engine.status"})["anchor"]["position"] < B + int(6 * sr): time.sleep(.5)
    e.call({"cmd": "capture.stop"}); w = f"{out}/it{it}.wav"; M = analyse(w)
    # file time of the model: samples since st; model note-on file time = base/sr + t. Shift the model's times back to the ircam timeline
    off = base / sr; Tm = np.array(M["t"]) - off; Lm = np.array(M["level"]); ms = [m for m in M["segments"] if m["peak_db"] > -60]
    # note start errors (model start - ircam start) for notes found in both
    err = {}
    for m in ms:
        k = int(np.argmin(abs(starts - (m["start"] - off)))); 
        if m["midi"] == mid[k] and abs(starts[k] - (m["start"] - off)) < 0.1: err[k] = (m["start"] - off) - starts[k]
    e_t = np.array(list(err.values())); lv = np.interp(T, Tm, Lm, left=-90, right=-90); d = L - lv
    msk = (T > 0.95) & (T < 4.0); d[~msk] = 0
    print(f"it{it}: matched notes {len(err)}/{len(segs)}, start error median {np.median(e_t) * 1000 if len(e_t) else float('nan'):.0f} ms mean|.| {np.mean(abs(e_t)) * 1000 if len(e_t) else float('nan'):.0f} ms; level error mean|.| {np.mean(abs(d[msk])):.1f} dB (bias {np.mean(d[msk]):+.1f})", flush=True)
    for k, v in err.items(): corr_t[k] -= v
    ks = np.ones(9) / 9; lvl_corr = lvl_corr + np.convolve(d, ks, mode="same") * 0.9
json.dump({"corr_t": corr_t.tolist(), "lvl_corr": lvl_corr.tolist()}, open(out + "/plan.json", "w")); print("done ->", out)
