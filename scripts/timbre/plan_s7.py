#!/usr/bin/env python3
"""Stage 7: IRCAM extended techniques (level/brightness/noise per technique) vs modelled Ord. usage: plan_s7.py out.json"""
import json, sys
T = [("IR_Fl_Cls", 36, "Ord"), ("IR_Fl_Cls", 39, "Flz"), ("IR_Fl_Cls", 38, "Stac"), ("IR_Fl_Cls", 42, "Pizz"),
     ("IR_Fl_Ext", 37, "Aeol"), ("IR_Fl_Ext", 45, "KeyC"), ("IR_Fl_Ext", 46, "TongueRam"), ("IR_Fl_Ext", 39, "NH"),
     ("IR_Fl_Ext", 40, "AltF"), ("IR_Fl_Ext", 41, "PlaySing")]
cells = []
for p in (60, 67, 72, 79, 84):
    for tok, ks, name in T:
        for c in (50, 100):
            cells.append({"id": f"{name}|{p}|{c}", "token": tok, "ks": ks, "pitch": p, "vel": 64, "dur": 1.5, "cc": {1: c}})
    for w in (50, 100):  # modelled Ord, same wind
        cells.append({"id": f"MOD|{p}|{w}", "token": "V_Fl_1", "pitch": p, "vel": 64, "dur": 1.5, "cc": {11: w}})
json.dump({"cells": cells, "tail": 0.5}, open(sys.argv[1], "w")); print(len(cells), "cells", len(cells) * 2.4 / 60, "min")
