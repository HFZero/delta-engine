#!/usr/bin/env python3
"""analyse.py <renderdir> <out.json>: features (linear powers) of every sustained cell. optional: window start offset and length in s (default 0.5, 1.8)."""
import json, os, sys
sys.path.insert(0, os.path.dirname(__file__))
from lib import read_wav, features
d, out = sys.argv[1:3]; T0 = float(sys.argv[3]) if len(sys.argv) > 3 else 0.5; TL = float(sys.argv[4]) if len(sys.argv) > 4 else 1.8; ix = json.load(open(os.path.join(d, "index.json"))); sr = ix["sr"]
wav = {}; res = {}
for c in ix["cells"]:
    if c["token"] not in wav: wav[c["token"]] = read_wav(os.path.join(d, c["token"] + ".wav")).mean(axis=1)
    x = wav[c["token"]]; t0 = c["on"] / sr + T0
    res[c["id"]] = features(x, sr, c["pitch"], t0, t0 + TL)
json.dump(res, open(out, "w")); print(len(res), "cells ->", out)
