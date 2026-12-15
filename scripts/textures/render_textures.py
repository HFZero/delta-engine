#!/usr/bin/env python3
"""Render test material on the texture tokens in a scratch engine (dry, one capture per token, parallel timeline).

usage: render_textures.py <socket> <outdir> <plan> [tokens...]
plans:
  probe   - one 1.2 s note on MIDI channel 1..16 in turn (finds the channel a Kontakt instrument listens on)
  sm      - SM-style material (REPORT.md): long notes 4 s at the register pitches, a triad, a scale, short notes;
            Spitfire CC1 (dynamics) 64 / CC11 (expression) 127; Liikkuva the same CCs
  dyn     - long middle note with CC1 = 0/32/64/96/127 (CC11 127), then CC11 = 0/32/64/96/127 (CC1 127)
            (dynamics / expression curves; same for every token)
env: MIC=tree  -> Spitfire FS / IS with Close 0 (CC22 0) and Tree 1.0 (CC23 127) at the start of every cell
     PAIRS=3     -> capture.start outputPairs (engine started with --aux-outputs): <token>.out2.wav, .out3.wav
Writes outdir/<token>.wav (+ aux pairs) + index.json.
"""
import json, os, sys, time
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import Engine

sock, out, plan = sys.argv[1:4]; TOK = sys.argv[4:]
CH = json.loads(os.environ.get("CHANNELS", "{}"))   # token -> MIDI channel (1-based), default 1
MIC = os.environ.get("MIC", "")
PAIRS = int(os.environ.get("PAIRS", "1"))

def reg(tok):
    if tok.startswith("LIIK_LS"): return [36, 43, 50, 57]
    if tok.startswith("LIIK_HS"): return [62, 69, 76, 81]
    return [43, 50, 57, 62, 69, 81]          # FS / IS: whole string section, SM pitches (Vc..Vln1)

def cells(tok):
    p = reg(tok); c = []
    if plan == "probe":
        mid = p[len(p) // 2]
        return [{"id": f"ch{ch}", "ch": ch, "notes": [[mid, 0, 1.2]], "slot": 2.0, "cc": {1: 100, 11: 127}} for ch in range(1, 17)]
    if plan == "dyn":
        mid = p[len(p) // 2]
        # priming cell: the first CC1 after a restore was ignored by some Spitfire patches in the first run
        c.append({"id": "prime", "notes": [[mid, 0, 1.0]], "slot": 2.5, "cc": {1: 64, 11: 127}})
        for v in (0, 32, 64, 96, 127): c.append({"id": f"cc1_{v}", "notes": [[mid, 0, 4.0]], "slot": 5.5, "cc": {1: v, 11: 127}})
        for v in (0, 32, 64, 96, 127): c.append({"id": f"cc11_{v}", "notes": [[mid, 0, 4.0]], "slot": 5.5, "cc": {1: 127, 11: v}})
        return c
    base = {1: 64, 11: 127}
    for x in p: c.append({"id": f"long_{x}", "notes": [[x, 0, 4.0]], "slot": 5.5, "cc": base})
    m = p[len(p) // 2 - 1]
    c.append({"id": "chord", "notes": [[m, 0, 4.0], [m + 4, 0, 4.0], [m + 7, 0, 4.0]], "slot": 5.5, "cc": base})
    sc = [0, 2, 4, 5, 7, 9, 11, 12]
    c.append({"id": "scale", "notes": [[m + s, i * 0.3, 0.27] for i, s in enumerate(sc)], "slot": 4.0, "cc": base})
    c.append({"id": "short", "notes": [[m + s, i * 0.25, 0.12] for i, s in enumerate(sc)], "slot": 3.5, "cc": base})
    return c

e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
cap = e.call({"cmd": "capture.start", "path": out, "tokens": TOK, "master": False, "outputPairs": PAIRS}); start = cap["startPosition"]
t0 = e.call({"cmd": "engine.status"})["anchor"]["position"] + int(2.0 * sr)
index = {}; end = t0
for tok in TOK:
    t = t0; q = []; idx = []
    for c in cells(tok):
        ch = c.get("ch", CH.get(tok, 1))
        ccs = dict(c["cc"])
        if MIC == "tree" and tok.startswith(("FS_", "IS_")): ccs.update({22: 0, 23: 127})
        c["cc"] = ccs
        for k, v in ccs.items(): q.append({"at": t, "type": "cc", "channel": ch, "controller": k, "value": v})
        on = t + int(0.4 * sr)
        for n, dt, d in c["notes"]:
            a = on + int(dt * sr)
            q.append({"at": a, "type": "noteOn", "channel": ch, "note": n, "velocity": 90})
            q.append({"at": a + int(d * sr), "type": "noteOff", "channel": ch, "note": n})
        slot = int(c["slot"] * sr)
        idx.append({"id": c["id"], "on": on - start, "end": t + slot - start, "notes": c["notes"], "cc": c["cc"], "ch": ch})
        t += slot
    index[tok] = idx; end = max(end, t)
    for i in range(0, len(q), 800):
        e.call({"cmd": "events.schedule", "token": tok, "events": sorted(q[i:i + 800], key=lambda x: x["at"])})
while e.call({"cmd": "engine.status"})["anchor"]["position"] < end + int(0.5 * sr): time.sleep(1)
st = e.call({"cmd": "capture.stop"})
for tok in TOK:   # aux pairs share the token's cells (analyse_sections.py reads <name>.wav)
    for k in range(2, PAIRS + 1): index[f"{tok}.out{k}"] = index[tok]
json.dump({"sr": sr, "plan": plan, "mic": MIC or "template", "pairs": PAIRS, "tokens": index, "dropped": st["droppedFrames"]}, open(os.path.join(out, "index.json"), "w"), indent=1)
print("dropped", st["droppedFrames"], "->", out)
