#!/usr/bin/env python3
"""Stage 5: modelled flute V_Fl_1, velocity x wind (CC11) x pitch (even semitones C4..C6), V_BASE otherwise. usage: plan_s5.py out.json"""
import json, sys
cells = []
for p in range(60, 85, 4):
    for v in (20, 40, 56, 64, 72, 88, 100, 127):
        for w in (30, 60, 90, 127):
            cells.append({"id": f"M|{p}|{v}|{w}", "token": "V_Fl_1", "pitch": p, "vel": v, "dur": 1.5, "cc": {11: w}})
json.dump({"cells": cells, "tail": 0.5}, open(sys.argv[1], "w")); print(len(cells), "cells", len(cells) * 2.4 / 60, "min")
