#!/usr/bin/env python3
"""Stage 2 plan: level grid (modelled, default mix and all mics 127, wind 30..127, 9 pitches), IRCAM at 4 held-out pitches,
EQ probe (CC88/89/90 swept at 3 pitches). usage: plan_s2.py out.json"""
import json, sys
FIT = [60, 67, 72, 79, 84]; HELD = [64, 69, 76, 81]; ALL = sorted(FIT + HELD); cells = []
ALLM = {109: 127, 110: 127, 111: 127}
for p in ALL:
    for c in [30, 55, 80, 105, 127]:
        cells.append({"id": f"V-mix|{p}|{c}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": {11: c}})
        cells.append({"id": f"V-all|{p}|{c}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": {**ALLM, 11: c}})
for p in HELD:
    for d in [30, 55, 80, 105]:
        cells.append({"id": f"IR|{p}|{d}", "token": "IR_Fl_Cls", "ks": 36, "pitch": p, "dur": 2.5, "cc": {1: d}})
for p in [60, 72, 84]:
    for k in (88, 89, 90):
        for v in (0, 32, 96, 127):
            cells.append({"id": f"EQ{k}={v}|{p}|80", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": {**ALLM, 11: 80, k: v}})
    cells.append({"id": f"EQ0|{p}|80", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": {**ALLM, 11: 80}})
json.dump({"cells": cells, "tail": 1.0}, open(sys.argv[1], "w")); print(len(cells), "cells", len(cells) * 3.9 / 60, "min")
