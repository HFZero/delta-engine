#!/usr/bin/env python3
"""Wide, richer chords spread over all 5 SM sections, dry and in DELTA halls (engine built with acoustics, --aux-outputs).

usage: render_voicings.py <socket> <outdir>     env HALLS (default elbphilharmonie,abbey_road_studio1)
One pass per source group (SM, each texture) per hall; each pass captures master (room) + the group's dry tokens
(outputPairs 2, so Liikkuva's Tree is there too). SM: up to two notes per section (bichords), CC1 40, CC11 70.
Textures: the whole chord (Liikkuva HS the notes >= 55, LS the rest), CC1 64, CC11 127. FS / IS must be Tree only.
"""
import json, os, sys, time
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import Engine

VOICINGS = [  # name, {section: notes}
    ("Cmaj9#11, wide", {"SM_En_Db": [36], "SM_En_Vc": [43, 52], "SM_En_Vla": [59, 66], "SM_En_Vln2": [74], "SM_En_Vln1": [79]}),
    ("Dm11, open fifths", {"SM_En_Db": [38], "SM_En_Vc": [45, 53], "SM_En_Vla": [60, 67], "SM_En_Vln2": [72], "SM_En_Vln1": [76]}),
    ("quartal stack E-A-D-G-C-F-Bb", {"SM_En_Db": [40], "SM_En_Vc": [45, 50], "SM_En_Vla": [55, 60], "SM_En_Vln2": [65], "SM_En_Vln1": [70]}),
    ("second cluster D-B over A1 / C3", {"SM_En_Db": [33], "SM_En_Vc": [48], "SM_En_Vla": [62, 64], "SM_En_Vln2": [65, 67], "SM_En_Vln1": [69, 71]}),
    ("Ab add9 #11, very wide", {"SM_En_Db": [32], "SM_En_Vc": [51, 56], "SM_En_Vla": [58, 62], "SM_En_Vln2": [72], "SM_En_Vln1": [87]}),
]
SM = ["SM_En_Db", "SM_En_Vc", "SM_En_Vla", "SM_En_Vln2", "SM_En_Vln1"]
SMPOS = {"SM_En_Db": "basses", "SM_En_Vc": "cellos", "SM_En_Vla": "violas", "SM_En_Vln2": "violins_II", "SM_En_Vln1": "violins_I"}
TEX = ["FS_Lng_Sup_ST", "FS_Lng_CLTr", "IS_Lng", "LIIK_HS_ST_Close", "LIIK_LS_ST_Close"]
GROUPS = {"SM": SM, **{t: [t] for t in TEX}}
TEXPLACE = {"LIIK_HS_ST_Close": "violins_II", "LIIK_LS_ST_Close": "cellos"}
DUR = 4.0

def notes_for(tok, v):
    if tok in v: return v[tok]
    allc = sorted(n for ns in v.values() for n in ns)
    if tok == "LIIK_HS_ST_Close": return [n for n in allc if n >= 55]
    if tok == "LIIK_LS_ST_Close": return [n for n in allc if n < 55]
    return allc

def events(tok, t0, sr):
    sm = tok.startswith("SM_"); cc1, cc11 = (40, 70) if sm else (64, 127)
    q = []
    for at in (t0 - int(1.5 * sr), t0 - int(0.5 * sr)):   # sent twice: first CC after restore can be ignored
        q += [{"at": at, "type": "cc", "channel": 1, "controller": 1, "value": cc1}, {"at": at, "type": "cc", "channel": 1, "controller": 11, "value": cc11}]
    d = int(DUR * sr)
    for i, (_, v) in enumerate(VOICINGS):
        a = t0 + i * d
        for n in notes_for(tok, v):
            q += [{"at": a, "type": "noteOn", "channel": 1, "note": n, "velocity": 90}, {"at": a + d - int(0.05 * sr), "type": "noteOff", "channel": 1, "note": n}]
    return sorted(q, key=lambda x: (x["at"], x["type"] != "noteOff")), t0 + len(VOICINGS) * d + int(5.0 * sr)

if __name__ == "__main__":
    sock, out = sys.argv[1:3]
    e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
    HALLS = os.environ.get("HALLS", "elbphilharmonie,abbey_road_studio1").split(",")
    idx = []
    for hall in HALLS:
        r = e.call({"cmd": "acoustics.enable", "hall": hall, "mix": "decca", "mode": "compose"}); assert r.get("enabled"), r
        e.call({"cmd": "acoustics.balance.set", "direct_db": -6, "early_db": -3, "late_db": -2, "wet_db": 0})
        for t, p in SMPOS.items():
            e.call({"cmd": "acoustics.source.set", "token": t, "position": p, "width": 3.0, "depth": 2.0, "stereoIn": True})
        for t in TEX:
            e.call({"cmd": "acoustics.source.set", "token": t, "position": TEXPLACE.get(t, "violas"), "width": 8.0, "depth": 3.0, "stereoIn": True})
        time.sleep(3)
        for g, toks in GROUPS.items():
            d = os.path.join(out, hall, g); os.makedirs(os.path.dirname(d), exist_ok=True)
            cap = e.call({"cmd": "capture.start", "path": d, "tokens": toks, "master": True, "outputPairs": 2}); start = cap["startPosition"]
            t0 = e.call({"cmd": "engine.status"})["anchor"]["position"] + int(2.0 * sr); end = t0
            for t in toks:
                q, end = events(t, t0, sr)
                for i in range(0, len(q), 200): e.call({"cmd": "events.schedule", "token": t, "events": q[i:i + 200]})
            while e.call({"cmd": "engine.status"})["anchor"]["position"] < end: time.sleep(0.5)
            st = e.call({"cmd": "capture.stop"})
            idx.append({"hall": hall, "group": g, "dir": d, "t0": t0 - start, "end": end - start, "dropped": st["droppedFrames"]})
            print(json.dumps(idx[-1]), flush=True)
    json.dump({"voicings": [n for n, _ in VOICINGS], "dur": DUR, "passes": idx}, open(os.path.join(out, "index.json"), "w"), indent=1)
