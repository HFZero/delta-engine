#!/usr/bin/env python3
"""A/B plans. usage: plan_ab.py pairs|phrases out.json
pairs: per class/pitch/dynamic the cells IR, V-before, IR (again), V-after, each in its own slot with a long tail (so the wet tails of neighbours do not overlap).
phrases: 8-note alternating phrases (IRCAM, modelled, IRCAM, ...) in two dynamics; before = baseline modelled flute (CC11=d, default mics, flat EQ), after = rule."""
import json, sys, os
sys.path.insert(0, os.path.dirname(__file__)); import rule
mode, out = sys.argv[1:3]; cells = []; P = (60, 72, 84)
def ir(i, p, d, dur, ks=36, tok="IR_Fl_Cls", **kw): cells.append({"id": i, "token": tok, "ks": ks, "pitch": p, "dur": dur, "cc": {1: d}, **kw})
def vm(i, p, dur, cc, **kw): cells.append({"id": i, "token": "V_Fl_1", "pitch": p, "dur": dur, "cc": cc, **kw})
if mode == "pairs":
    for p in P:
        for d in (30, 80):
            for cls, dur, ks, before, after in (("long", 2.5, 36, {11: d}, rule.cc(p, d)), ("short", 0.15, 38, {11: d}, rule.short_cc(p, d)), ("flutter", 2.5, 39, {11: d, 15: 64}, rule.cc(p, d, **{"15": 80}))):
                for k in ("a", "b"): ir(f"{cls}|{p}|{d}|IR{k}", p, d, dur, ks)
                vm(f"{cls}|{p}|{d}|before", p, dur, before); vm(f"{cls}|{p}|{d}|after", p, dur, after)
        for kind, ks in (("cresc", 41), ("dim", 43)):
            for k in ("a", "b"): ir(f"{kind}|{p}|-|IR{k}", p, 80, 3.0, ks, tok="IR_Fl_Trns")
            vm(f"{kind}|{p}|-|before", p, 3.0, {}, ramp={"cc": 11, "from": 20 if kind == "cresc" else 120, "to": 120 if kind == "cresc" else 20})
            base, rp = rule.ramp(p, kind); vm(f"{kind}|{p}|-|after", p, 3.0, base, ramp=rp)
    for c in cells: c["cc"] = {int(k): v for k, v in c["cc"].items()}
    plan = {"cells": cells, "tail": 2.5, "master": True}
else:
    for name, d, mel in (("mf", 80, [72, 76, 79, 76, 74, 72, 67, 72]), ("p", 30, [79, 83, 81, 79, 76, 79, 81, 76])):
        for ver in ("before", "after"):
            for i, p in enumerate(mel):
                last = i == len(mel) - 1; sl = 3.8 if last else 0.75
                if i % 2 == 0: ir(f"{name}|{ver}|{i}|IR", p, d, 0.68, 36, slot=sl)
                else: vm(f"{name}|{ver}|{i}|V", p, 0.68, {11: d} if ver == "before" else rule.cc(p, d), slot=sl)
            cells.append({"id": f"{name}|{ver}|gap", "token": "V_Fl_1", "pitch": 60, "dur": 0.01, "cc": {}, "slot": 3.0, "silent": True})
    cells = [c for c in cells if not c.get("silent")]
    for c in cells: c["cc"] = {int(k): v for k, v in c["cc"].items()}
    plan = {"cells": cells, "tail": 1.0, "master": True}
json.dump(plan, open(out, "w")); print(mode, len(cells), "cells")
