#!/usr/bin/env python3
"""Final verification plan for the stage-2/3 rules: sustained at all semitones C4..C6 (3 dynamics), shorts, cresc/dim lanes, flutter CC15=80. usage: plan_final.py out.json"""
import json, sys, os
sys.path.insert(0, os.path.dirname(__file__)); import rule
cells = []
for p in range(60, 85):
    for d in (30, 80, 105): cells.append({"id": f"VR|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": rule.cc(p, d)})
for p in (60, 72, 84, 65, 77):
    for d in (30, 80, 105):
        cells.append({"id": f"S-new|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 0.15, "cc": rule.short_cc(p, d)})
        if p in (65, 77): cells.append({"id": f"S-IR|{p}|{d}", "token": "IR_Fl_Cls", "ks": 38, "pitch": p, "dur": 0.15, "cc": {1: d}})
    for kind, ks in (("cresc", 41), ("dim", 43)):
        cells.append({"id": f"T-V-{kind}|{p}", "token": "V_Fl_1", "pitch": p, "dur": 3.0, "cc": {k: v for k, v in rule.cc(p, 80).items() if k != 11}, "lane": {"cc": 11, "values": rule.lane(p, kind)}})
        if p in (65, 77): cells.append({"id": f"T-IR-{kind}|{p}", "token": "IR_Fl_Trns", "ks": ks, "pitch": p, "dur": 3.0, "cc": {1: 80}})
for p in (60, 72, 84):
    for d in (30, 80): cells.append({"id": f"F-f80|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": rule.cc(p, d, **{"15": 80})})
json.dump({"cells": cells, "tail": 1.0}, open(sys.argv[1], "w")); print(len(cells), "cells")
