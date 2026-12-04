#!/usr/bin/env python3
"""Verification plan: modelled flute with the stage-2 rule (level + EQ) vs baseline (CC11=d, default mix, flat EQ) at fit, held-out and NEW pitches; IRCAM at new pitches."""
import json, sys, os
sys.path.insert(0, os.path.dirname(__file__)); import rule
FIT = [60, 67, 72, 79, 84]; HELD = [64, 69, 76, 81]; NEW = [62, 65, 74, 77, 83]; D = [30, 55, 80, 105]; cells = []
for p in sorted(FIT + HELD + NEW):
    for d in D: cells.append({"id": f"VR|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": rule.cc(p, d)})
for p in NEW:
    for d in D:
        cells.append({"id": f"VB|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": {11: d}})
        cells.append({"id": f"IR|{p}|{d}", "token": "IR_Fl_Cls", "ks": 36, "pitch": p, "dur": 2.5, "cc": {1: d}})
json.dump({"cells": cells, "tail": 1.0}, open(sys.argv[1], "w")); print(len(cells), "cells")
