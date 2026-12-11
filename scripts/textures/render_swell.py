#!/usr/bin/env python3
"""Render a swell on chord G (43 55 59 62 67): CC11 5 -> 70 in 3 s, then 70 -> 5 in 3.5 s (a CC every 20 ms).

usage: render_swell.py <socket> <outdir>   (PAIRS=2 to get Liikkuva Tree). SM sections one voice each at CC1 40;
textures the whole chord (Liikkuva HS upper three, LS lower two) at CC1 64. Same CC11 curve for all.
"""
import json, os, sys, time
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import Engine

sock, out = sys.argv[1:3]; PAIRS = int(os.environ.get("PAIRS", "1"))
CH = [43, 55, 59, 62, 67]
SM = ["SM_En_Db", "SM_En_Vc", "SM_En_Vla", "SM_En_Vln2", "SM_En_Vln1"]
TEX = {"FS_Lng_Sup_ST": slice(0, 5), "FS_Lng_CLTr": slice(0, 5), "IS_Lng": slice(0, 5),
       "LIIK_HS_ST_Close": slice(2, 5), "LIIK_LS_ST_Close": slice(0, 2)}
TOK = SM + list(TEX)
e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
cap = e.call({"cmd": "capture.start", "path": out, "tokens": TOK, "master": False, "outputPairs": PAIRS}); start = cap["startPosition"]
t0 = e.call({"cmd": "engine.status"})["anchor"]["position"] + int(2.5 * sr)
tin, tout, step = 3.0, 3.5, 0.02
curve = []
n = int(tin / step)
for i in range(n + 1): curve.append((t0 + int(i * step * sr), round(5 + 65 * i / n)))
m = int(tout / step)
for i in range(1, m + 1): curve.append((t0 + int((tin + i * step) * sr), round(70 - 65 * i / m)))
off = t0 + int((tin + tout) * sr)
for tok in TOK:
    cc1 = 40 if tok.startswith("SM_") else 64
    notes = [CH[SM.index(tok)]] if tok.startswith("SM_") else CH[TEX[tok]]
    q = []
    for at in (t0 - int(1.5 * sr), t0 - int(0.5 * sr)):  # sent twice: first CC after restore can be ignored
        q += [{"at": at, "type": "cc", "channel": 1, "controller": 1, "value": cc1},
              {"at": at, "type": "cc", "channel": 1, "controller": 11, "value": 5}]
    q += [{"at": a, "type": "cc", "channel": 1, "controller": 11, "value": v} for a, v in curve]
    for k in notes:
        q.append({"at": t0, "type": "noteOn", "channel": 1, "note": k, "velocity": 90})
        q.append({"at": off, "type": "noteOff", "channel": 1, "note": k})
    q.sort(key=lambda x: x["at"])
    for i in range(0, len(q), 200): e.call({"cmd": "events.schedule", "token": tok, "events": q[i:i + 200]})
end = off + int(3.0 * sr)
while e.call({"cmd": "engine.status"})["anchor"]["position"] < end: time.sleep(1)
st = e.call({"cmd": "capture.stop"})
json.dump({"sr": sr, "t0": t0 - start, "off": off - start, "end": end - start, "dropped": st["droppedFrames"]},
          open(os.path.join(out, "index.json"), "w"), indent=1)
print("dropped", st["droppedFrames"], "->", out)
