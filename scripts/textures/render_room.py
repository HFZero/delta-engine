#!/usr/bin/env python3
"""Textures and SM in a DELTA hall (engine built with acoustics). One pass per source group, master captured, so the
groups can be mixed offline with per-library gains (the room is linear). Same balance as the Vln1 room test.

usage: render_room.py <socket> <outdir>     env HALLS (default elbphilharmonie,abbey_road_studio1)
Material: 'chords' (G then C, 4 s each, as render_listen.py) and 'swell' (G, CC11 5 -> 70 in 3 s -> 5 in 3.5 s).
SM sections one voice each (CC1 40, CC11 70 / swell); textures whole chord (Liikkuva HS upper three, LS lower two),
CC1 64, CC11 127 / swell. FS / IS must already be set to Tree only; Liikkuva plays its main (Close) output, because the
room only takes an instrument's main output.
"""
import json, os, sys, time
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import Engine

sock, out = sys.argv[1:3]
e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
CH = [[43, 55, 59, 62, 67], [48, 52, 60, 64, 72]]
SM = ["SM_En_Db", "SM_En_Vc", "SM_En_Vla", "SM_En_Vln2", "SM_En_Vln1"]
SMPOS = {"SM_En_Db": "basses", "SM_En_Vc": "cellos", "SM_En_Vla": "violas", "SM_En_Vln2": "violins_II", "SM_En_Vln1": "violins_I"}
TEX = {"FS_Lng_Sup_ST": slice(0, 5), "FS_Lng_CLTr": slice(0, 5), "IS_Lng": slice(0, 5),
       "LIIK_HS_ST_Close": slice(2, 5), "LIIK_LS_ST_Close": slice(0, 2)}
GROUPS = {"SM": SM, **{t: [t] for t in TEX}}
TEXPLACE = {"LIIK_HS_ST_Close": "violins_II", "LIIK_LS_ST_Close": "cellos"}   # textures span the section: extended, stereo in
HALLS = os.environ.get("HALLS", "elbphilharmonie,abbey_road_studio1").split(",")

def events(tok, mat, t0):
    sm = tok.startswith("SM_")
    q, cc1 = [], 40 if sm else 64
    if mat == "chords":
        cc11 = 70 if sm else 127; dur = int(4.0 * sr)
        notes = [[(c[SM.index(tok)],) if sm else tuple(c[TEX[tok]]), t0 + i * dur, t0 + (i + 1) * dur - int(0.05 * sr)] for i, c in enumerate(CH)]
        curve = []; end = t0 + 2 * dur + int(3.0 * sr)
    else:
        cc11 = 5; off = t0 + int(6.5 * sr)
        notes = [[(CH[0][SM.index(tok)],) if sm else tuple(CH[0][TEX[tok]]), t0, off]]
        curve = [(t0 + int(i * 0.02 * sr), round(5 + 65 * i / 150)) for i in range(151)] + \
                [(t0 + int((3.0 + i * 0.02) * sr), round(70 - 65 * i / 175)) for i in range(1, 176)]
        end = off + int(3.0 * sr)
    for at in (t0 - int(1.5 * sr), t0 - int(0.5 * sr)):   # sent twice: first CC after restore can be ignored
        q += [{"at": at, "type": "cc", "channel": 1, "controller": 1, "value": cc1}, {"at": at, "type": "cc", "channel": 1, "controller": 11, "value": cc11}]
    q += [{"at": a, "type": "cc", "channel": 1, "controller": 11, "value": v} for a, v in curve]
    for ns, a, b in notes:
        for n in ns: q += [{"at": a, "type": "noteOn", "channel": 1, "note": n, "velocity": 90}, {"at": b, "type": "noteOff", "channel": 1, "note": n}]
    return sorted(q, key=lambda x: (x["at"], x["type"] != "noteOff")), end

idx = []
for hall in HALLS:
    r = e.call({"cmd": "acoustics.enable", "hall": hall, "mix": "decca", "mode": "compose"}); assert r.get("enabled"), r
    e.call({"cmd": "acoustics.balance.set", "direct_db": -6, "early_db": -3, "late_db": -2, "wet_db": 0})
    pos = set(e.call({"cmd": "acoustics.status"})["positions"])
    for t, p in SMPOS.items():
        r = e.call({"cmd": "acoustics.source.set", "token": t, "position": p if p in pos else "violins_I", "width": 3.0, "depth": 2.0, "stereoIn": True}); assert r.get("token"), r
    for t in TEX:
        p = TEXPLACE.get(t, "violas")
        r = e.call({"cmd": "acoustics.source.set", "token": t, "position": p if p in pos else sorted(pos)[0], "width": 8.0, "depth": 3.0, "stereoIn": True}); assert r.get("token"), r
    time.sleep(3)
    for mat in ("chords", "swell"):
        for g, toks in GROUPS.items():
            d = os.path.join(out, hall, mat, g); os.makedirs(os.path.dirname(d), exist_ok=True)
            cap = e.call({"cmd": "capture.start", "path": d, "tokens": [], "master": True}); start = cap["startPosition"]
            t0 = e.call({"cmd": "engine.status"})["anchor"]["position"] + int(2.0 * sr); end = t0
            for t in toks:
                q, end = events(t, mat, t0)
                for i in range(0, len(q), 200): e.call({"cmd": "events.schedule", "token": t, "events": q[i:i + 200]})
            end += int(2.0 * sr)   # longer tail for the hall
            while e.call({"cmd": "engine.status"})["anchor"]["position"] < end: time.sleep(0.5)
            st = e.call({"cmd": "capture.stop"})
            idx.append({"hall": hall, "material": mat, "group": g, "dir": d, "t0": t0 - start, "end": end - start, "dropped": st["droppedFrames"]})
            print(json.dumps(idx[-1]))
json.dump(idx, open(os.path.join(out, "index.json"), "w"), indent=1)
