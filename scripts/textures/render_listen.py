#!/usr/bin/env python3
"""Render the A/B listening material: SM Ensemble sections + texture layers on the same two chords (dry, per token).

usage: render_listen.py <socket> <outdir>     (env MIC=tree for the Spitfire Tree-only variant; PAIRS=3 for LIIK mics)
Chords G (43 55 59 62 67) then C (48 52 60 64 72), 4 s each. SM sections play one voice each (CC11 70, CC1 40, as in
REPORT.md); FS / IS play the whole chord (CC1 64, CC11 127); Liikkuva HS the upper three, LS the lower two notes.
"""
import json, os, sys, time
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import Engine

sock, out = sys.argv[1:3]
MIC = os.environ.get("MIC", ""); PAIRS = int(os.environ.get("PAIRS", "1"))
CHORDS = [[43, 55, 59, 62, 67], [48, 52, 60, 64, 72]]
SM = ["SM_En_Db", "SM_En_Vc", "SM_En_Vla", "SM_En_Vln2", "SM_En_Vln1"]
TEX = {"FS_Lng_Sup_ST": slice(0, 5), "FS_Lng_CLTr": slice(0, 5), "IS_Lng": slice(0, 5),
       "LIIK_HS_ST_Close": slice(2, 5), "LIIK_LS_ST_Close": slice(0, 2)}
TOK = SM + list(TEX)
e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
cap = e.call({"cmd": "capture.start", "path": out, "tokens": TOK, "master": False, "outputPairs": PAIRS}); start = cap["startPosition"]
t0 = e.call({"cmd": "engine.status"})["anchor"]["position"] + int(2.5 * sr)
dur = int(4.0 * sr); gap = int(0.05 * sr); ccat = t0 - int(0.5 * sr)
for tok in TOK:
    q = []
    if tok.startswith("SM_"):
        ccs = {11: 70, 1: 40}; notes = [[c[SM.index(tok)]] for c in CHORDS]
    else:
        ccs = {1: 64, 11: 127}; notes = [c[TEX[tok]] for c in CHORDS]
        if MIC == "tree" and tok.startswith(("FS_", "IS_")): ccs.update({22: 0, 23: 127})
    # CCs sent twice: right after a state restore some plugins (Spitfire, Kontakt) ignored the first CC in our runs.
    for at in (ccat - int(1.0 * sr), ccat):
        for k, v in ccs.items(): q.append({"at": at, "type": "cc", "channel": 1, "controller": k, "value": v})
    for i, ns in enumerate(notes):
        a = t0 + i * dur
        for n in ns:
            q.append({"at": a, "type": "noteOn", "channel": 1, "note": n, "velocity": 90})
            q.append({"at": a + dur - gap, "type": "noteOff", "channel": 1, "note": n})
    e.call({"cmd": "events.schedule", "token": tok, "events": sorted(q, key=lambda x: x["at"])})
end = t0 + len(CHORDS) * dur + int(3.0 * sr)
while e.call({"cmd": "engine.status"})["anchor"]["position"] < end: time.sleep(1)
st = e.call({"cmd": "capture.stop"})
json.dump({"sr": sr, "mic": MIC or "template", "t0": t0 - start, "end": end - start, "dropped": st["droppedFrames"]},
          open(os.path.join(out, "index.json"), "w"), indent=1)
print("dropped", st["droppedFrames"], "->", out)
