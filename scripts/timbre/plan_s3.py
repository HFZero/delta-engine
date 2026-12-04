#!/usr/bin/env python3
"""Stage 3 class plan: short/percussive, crescendo/diminuendo, air (aeolian), flutter. Modelled cells use the stage-2 level+EQ rule."""
import json, sys, os
sys.path.insert(0, os.path.dirname(__file__)); import rule
P = [60, 72, 84]; D = [30, 80, 105]; cells = []
def V(i, p, d, dur, **over): cells.append({"id": i, "token": "V_Fl_1", "pitch": p, "dur": dur, "cc": rule.cc(p, d, **over)})
for p in P:
    for d in D:   # short: IRCAM Stac vs attack sharpness CC17, tongue/chiff CC23/24
        cells.append({"id": f"S-IR|{p}|{d}", "token": "IR_Fl_Cls", "ks": 38, "pitch": p, "dur": 0.15, "cc": {1: d}})
        V(f"S-base|{p}|{d}", p, d, 0.15); V(f"S-a100|{p}|{d}", p, d, 0.15, **{"17": 100}); V(f"S-a127|{p}|{d}", p, d, 0.15, **{"17": 127})
        V(f"S-tongue|{p}|{d}", p, d, 0.15, **{"23": 110, "24": 110, "17": 100})
for p in P:       # cresc / dim over 3 s: IRCAM Trns vs CC11 ramp between the rule's pp and ff winds
    lo, hi = rule.cc11(p, 30), rule.cc11(p, 105)
    for kind, ks, a, b in (("cresc", 41, lo, hi), ("dim", 43, hi, lo)):
        cells.append({"id": f"T-IR-{kind}|{p}", "token": "IR_Fl_Trns", "ks": ks, "pitch": p, "dur": 3.0, "cc": {1: 80}})
        cells.append({"id": f"T-V-{kind}|{p}", "token": "V_Fl_1", "pitch": p, "dur": 3.0, "cc": {k: v for k, v in rule.cc(p, 80).items() if k != 11}, "ramp": {"cc": 11, "from": a, "to": b}})
        cells.append({"id": f"T-VN-{kind}|{p}", "token": "V_Fl_1", "pitch": p, "dur": 3.0, "cc": {}, "ramp": {"cc": 11, "from": 20 if kind == "cresc" else 120, "to": 120 if kind == "cresc" else 20}})
for p in P:       # air: IRCAM aeolian tone vs Air CC20 / extra air CC22
    for d in (30, 80):
        cells.append({"id": f"A-IR|{p}|{d}", "token": "IR_Fl_Ext", "ks": 37, "pitch": p, "dur": 2.5, "cc": {1: d}})
        V(f"A-base|{p}|{d}", p, d, 2.5); V(f"A-air127|{p}|{d}", p, d, 2.5, **{"20": 127}); V(f"A-air127x|{p}|{d}", p, d, 2.5, **{"20": 127, "22": 127})
        cells.append({"id": f"F-IR|{p}|{d}", "token": "IR_Fl_Cls", "ks": 39, "pitch": p, "dur": 2.5, "cc": {1: d}})   # flutter
        V(f"F-base|{p}|{d}", p, d, 2.5); V(f"F-f64|{p}|{d}", p, d, 2.5, **{"15": 64}); V(f"F-f127|{p}|{d}", p, d, 2.5, **{"15": 127})
for c in cells: c["cc"] = {int(k): v for k, v in c["cc"].items()}
json.dump({"cells": cells, "tail": 1.0}, open(sys.argv[1], "w")); print(len(cells), "cells")
