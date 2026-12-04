#!/usr/bin/env python3
"""Per-semitone level calibration of the modelled flute (its level is not smooth in pitch): every pitch C4..C6, wind in WINDS, mic configs 'mix' and 'all'.
Short sustains (1.5 s, analysed 0.4..1.3 s). usage: plan_cal.py out.json"""
import json, sys
ALLM = {109: 127, 110: 127, 111: 127}; MIX = {109: 127, 110: 0, 111: 2}; cells = []
for p in range(60, 85):
    for c in (15, 30, 60, 90, 127):
        for n, m in (("mix", MIX), ("all", ALLM)):
            cells.append({"id": f"C-{n}|{p}|{c}", "token": "V_Fl_1", "pitch": p, "dur": 1.5, "cc": {**m, 11: c}})
json.dump({"cells": cells, "tail": 0.5}, open(sys.argv[1], "w")); print(len(cells), "cells", len(cells) * 2.4 / 60, "min")
