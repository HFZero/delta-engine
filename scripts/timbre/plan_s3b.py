#!/usr/bin/env python3
"""Second class plan: shorts with the closest-mic mix; crescendo ramp endpoint variants (wide 15->127, rule-lo->127, dim variants). usage: plan_s3b.py out.json"""
import json, sys, os
sys.path.insert(0, os.path.dirname(__file__)); import rule
cells = []
for p in (60, 72, 84):
    for d in (30, 80, 105): cells.append({"id": f"S-mix|{p}|{d}", "token": "V_Fl_1", "pitch": p, "dur": 0.15, "cc": rule.short_cc(p, d)})
    lo30, hi105 = rule.cc11(p, 30), rule.cc11(p, 105); base = {k: v for k, v in rule.cc(p, 80).items() if k != 11}
    for name, a, b in (("wide", 15, 127), ("lohi127", lo30, 127), ("rule", lo30, hi105)):
        cells.append({"id": f"T-{name}-cresc|{p}", "token": "V_Fl_1", "pitch": p, "dur": 3.0, "cc": base, "ramp": {"cc": 11, "from": a, "to": b}})
    for name, a, b in (("wide", 127, 15), ("hi127lo", 127, lo30), ("rule", hi105, lo30)):
        cells.append({"id": f"T-{name}-dim|{p}", "token": "V_Fl_1", "pitch": p, "dur": 3.0, "cc": base, "ramp": {"cc": 11, "from": a, "to": b}})
json.dump({"cells": cells, "tail": 1.0}, open(sys.argv[1], "w")); print(len(cells), "cells")
