#!/usr/bin/env python3
"""Render a plan of cells through a scratch engine and capture the dry output of the parts.

usage: render.py <socket> <plan.json> <outdir>
plan: {"cells":[{"id","token","ks":null|midi note,"pitch","vel","dur","cc":{num:val},"ramp":{"cc":11,"from":20,"to":120}}],"tail":1.0}
Each cell gets its own slot; the modelled part gets V_BASE then the cell's cc overrides; every cell writes its CCs at the
slot start. Optional: plan "master": true also writes master.wav (the engine mix incl. acoustics when enabled); cell "slot": slot length in s (phrases).
Output: outdir/<token>.wav (one file per token, cells back to back) and outdir/index.json (cell -> frame range).
"""
import json, os, sys, time
sys.path.insert(0, os.path.dirname(__file__))
from lib import Engine, V_BASE

sock, planp, out = sys.argv[1:4]
plan = json.load(open(planp)); cells = plan["cells"]; tail = plan.get("tail", 1.0)
e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
tokens = sorted({c["token"] for c in cells})
cap = e.call({"cmd": "capture.start", "path": out, "tokens": tokens, "master": bool(plan.get("master")) or len(tokens) == 1}); start = cap["startPosition"]
now = e.call({"cmd": "engine.status"})["anchor"]["position"]
t = now + int(1.5 * sr); index = []; ev = {tok: [] for tok in tokens}
for c in cells:
    tok = c["token"]; q = ev[tok]; ch = 1; dur = c["dur"]; slot = int((c["slot"] if "slot" in c else dur + tail + 0.4) * sr); s0 = t
    ccs = dict(V_BASE) if tok.startswith("V_") and plan.get("base", "flute") == "flute" else {}
    ccs.update({int(k): v for k, v in c.get("cc", {}).items()})
    # the script does not always apply a CC11 sent before the note (a repeat of the previous value is ignored, the note-off
    # resets the wind), so dynamics CCs are also sent right after the note-on, like a played wind lane
    for k, v in ccs.items():
        q.append({"at": s0, "type": "cc", "channel": ch, "controller": k, "value": (v + 1 if v < 127 else v - 1) if k in (11, 1) else v})
    on = s0 + int(0.3 * sr)
    if c.get("ks") is not None:
        q += [{"at": on - int(0.15 * sr), "type": "noteOn", "channel": ch, "note": c["ks"], "velocity": 100},
              {"at": on - int(0.10 * sr), "type": "noteOff", "channel": ch, "note": c["ks"]}]
    q.append({"at": on, "type": "noteOn", "channel": ch, "note": c["pitch"], "velocity": c.get("vel", 100)})
    for k in (11, 1):
        if k in ccs and not c.get("ramp") and not c.get("lane"): q.append({"at": on + int(0.03 * sr), "type": "cc", "channel": ch, "controller": k, "value": ccs[k]})
    q.append({"at": on + int(dur * sr), "type": "noteOff", "channel": ch, "note": c["pitch"]})
    ln = c.get("lane")   # explicit CC lane: {"cc": n, "values": [...]} at 50 Hz from the note-on
    if ln:
        for i, v in enumerate(ln["values"]):
            q.append({"at": on + int(i / 50 * sr), "type": "cc", "channel": ch, "controller": ln["cc"], "value": int(v)})
    r = c.get("ramp")
    if r:
        n = int(dur * 50)
        for i in range(n + 1):
            q.append({"at": on + int(i / 50 * sr), "type": "cc", "channel": ch, "controller": r["cc"],
                      "value": int(round(r["from"] + (r["to"] - r["from"]) * i / n))})
    index.append({"id": c["id"], "token": tok, "on": on - start, "dur": dur, "pitch": c["pitch"], "end": s0 + slot - start})
    t += slot
for tok, q in ev.items():
    for i in range(0, len(q), 800):
        e.call({"cmd": "events.schedule", "token": tok, "events": sorted(q[i:i + 800], key=lambda x: x["at"])})
while e.call({"cmd": "engine.status"})["anchor"]["position"] < t + int(0.5 * sr): time.sleep(1)
st = e.call({"cmd": "capture.stop"})
json.dump({"sr": sr, "cells": index, "dropped": st["droppedFrames"]}, open(os.path.join(out, "index.json"), "w"))
print("rendered", len(cells), "cells, dropped", st["droppedFrames"], "->", out)
