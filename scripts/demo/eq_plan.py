import json, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); import flute_improv as fi
cells = []
for p in (60, 64, 67, 71, 74, 77, 81, 84, 88, 91):
    for d in (40, 72, 100):
        cells.append({"id": f"IR|{p}|{d}", "token": "IR_Fl_Cls", "ks": 36, "pitch": p, "vel": 100, "dur": 2.0, "cc": {1: d}})
        cells.append({"id": f"MOD|{p}|{d}", "token": "V_Fl_1", "ks": None, "pitch": p, "vel": 64, "dur": 2.0, "cc": {11: fi.wind(p, d)}})
json.dump({"cells": cells, "tail": 0.6}, open(sys.argv[1], "w"))
