#!/usr/bin/env python3
"""setup_acoustics.py <socket>: switch the scratch engine's acoustics on (Abbey Road Studio 1, Decca, compose, balance -6/-3/-2, wet 0, as docs/HANDOFF.md) and place all flute parts at the 'flute' position."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__)); from lib import Engine
e = Engine(sys.argv[1], 300)
print(str(e.call({"cmd": "acoustics.enable"}))[:80]); print(str(e.call({"cmd": "acoustics.hall.set", "hall": "abbey_road_studio1", "mix": "decca", "mode": "compose"}))[:120])
print(str(e.call({"cmd": "acoustics.balance.set", "direct_db": -6, "early_db": -3, "late_db": -2, "wet_db": 0}))[:80])
for t in ("V_Fl_1", "IR_Fl_Cls", "IR_Fl_Trns"): print(str(e.call({"cmd": "acoustics.source.set", "token": t, "position": "flute"}))[:80])
st = e.call({"cmd": "acoustics.status"}); print({k: st[k] for k in ("enabled", "hall", "mix", "mode", "balance", "lastError")}, [s for s in st["sources"]])
