#!/usr/bin/env python3
"""contrabass_body.py plan <out.json> | analyse <render dir> [<render dir> ...]
Body choice for the Samplemodeling double bass (CC100 "Ins Body", 8 steps of 16; the value sent is the step centre 8, 24, .. 120):
each body and IRCAM Classical Ordinario play the same pitches (48..84 step 6, CC 80, 2 s); per source the long-term spectrum of the notes
(0.3..1.8 s) is summed into 24 log bands 50 Hz..16 kHz, both curves are normalised to the same mean level, and the body with the smallest
rms band distance to IRCAM is the closest (same method as the violin, docs/VIOLIN_HANDOFF.md)."""
import json, os, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre")
PITCHES = list(range(28, 65, 6)); BODIES = [8 + 16 * i for i in range(8)]
EDGES = np.geomspace(50, 16000, 25)

def plan():
    c = []
    for b, v in enumerate(BODIES, 1):
        for p in PITCHES:
            c.append(dict(id=f"B{b}|{p}", token="SM_Cb_Solo", ks=None, pitch=p, vel=100, dur=2.0, cc={"11": 80, "1": 40, "100": v, "34": 0}))
    for p in PITCHES:
        c.append(dict(id=f"I|{p}", token="IR_Cb_Cls", ks=12, pitch=p, vel=100, dur=2.0, cc={"1": 80}))
    return {"cells": c, "base": "none", "tail": 0.8}

def bands(x, sr):
    f = np.fft.rfftfreq(len(x), 1 / sr); P = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    return np.array([P[(f >= a) & (f < b)].sum() + 1e-18 for a, b in zip(EDGES[:-1], EDGES[1:])])

def analyse(dirs):
    from lib import read_wav
    acc = {}
    for R in dirs:
        ix = json.load(open(R + "/index.json")); sr = int(ix["sr"]); W = {}
        for c in ix["cells"]:
            t = c["token"]
            if t not in W: W[t] = read_wav(f"{R}/{t}.wav").mean(1)
            x = W[t][c["on"] + int(.3 * sr):c["on"] + int(1.8 * sr)]; k = c["id"].split("|")[0]
            acc[k] = acc.get(k, 0) + bands(x, sr)
    ref = 10 * np.log10(acc["I"]); ref -= ref.mean(); res = {}
    for k in sorted(x for x in acc if x != "I"):
        d = 10 * np.log10(acc[k]); d -= d.mean(); res[k] = round(float(np.sqrt(np.mean((d - ref) ** 2))), 2)
    for k, v in sorted(res.items(), key=lambda kv: kv[1]): print(k, "CC100", BODIES[int(k[1:]) - 1], "rms band distance", v, "dB")
    return res

if __name__ == "__main__":
    if sys.argv[1] == "plan": json.dump(plan(), open(sys.argv[2], "w"))
    else: analyse(sys.argv[2:])
