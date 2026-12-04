#!/usr/bin/env python3
"""Stage 4: IRCAM Ord, every semitone C4..C6, 10 CC1 values (layer centres + dense around the layer borders 64-72 and 88-96), 2 repeats (round robin).
usage: plan_s4.py out.json"""
import json, sys
CCS = [20, 60, 64, 68, 72, 88, 92, 96, 100, 127]; cells = []
for rep in range(2):
    for p in range(60, 85):
        for c in CCS:
            cells.append({"id": f"IR|{p}|{c}|{rep}", "token": "IR_Fl_Cls", "ks": 36, "pitch": p, "dur": 1.5, "cc": {1: c}})
json.dump({"cells": cells, "tail": 0.5}, open(sys.argv[1], "w")); print(len(cells), "cells", len(cells) * 2.4 / 60, "min")
