#!/usr/bin/env python3
"""Baseline plan: sustained notes, IRCAM Ord vs modelled (default mix and each mic alone). usage: plan_base.py out.json"""
import json, sys
P = [60, 67, 72, 79, 84]; D = [30, 55, 80, 105]; cells = []
MICS = {"mix": {}, "m1": {109: 127, 110: 0, 111: 0}, "m2": {109: 0, 110: 127, 111: 0}, "m3": {109: 0, 110: 0, 111: 127}}
for p in P:
    for d in D:
        cells.append({"id": f"IR|{p}|{d}", "token": "IR_Fl_Cls", "ks": 36, "pitch": p, "dur": 2.5, "cc": {1: d}})
        for m, cc in MICS.items():
            cells.append({"id": f"V-{m}|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": {**cc, 11: d}})
json.dump({"cells": cells, "tail": 1.0}, open(sys.argv[1], "w")); print(len(cells), "cells")
