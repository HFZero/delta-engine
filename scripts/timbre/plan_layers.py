#!/usr/bin/env python3
"""Verification of the layer-based level rule (data/level4.json, IRCAM targets at CC1 24/64/96/127): all semitones C4..C6. usage: plan_layers.py out.json"""
import json, sys, os
os.environ["TIMBRE_LEVEL"] = "level4.json"; sys.path.insert(0, os.path.dirname(__file__)); import rule
cells = [{"id": f"VR|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 2.5, "cc": rule.cc(p, d)} for p in range(60, 85) for d in (24, 64, 96, 127)]
json.dump({"cells": cells, "tail": 1.0}, open(sys.argv[1], "w")); print(len(cells))
