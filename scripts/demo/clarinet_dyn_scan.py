#!/usr/bin/env python3
"""clarinet_dyn_scan.py <socket> <state dir> <outdir>: which IRCAM "Dynamic" (script parameter, dynamic range of CC1) makes the IRCAM clarinet's level-vs-CC
curve follow the modelled clarinet's. Renders model Ord (CC11) and IRCAM Cls Ord (CC1) at CC 20/50/80/110/127 on pitches 55/67/79, the IRCAM part once per
Dynamic value (state copies of IR_Cl_Cls with Dynamic changed, restored in turn; the original state is restored at the end). Writes outdir/dyn.json:
per Dynamic the mean level per CC, and the model's; the fit = Dynamic whose span CC20..127 is closest to the model's."""
import json, os, re, subprocess, sys, shutil
import numpy as np
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1"); import uvi_state as U
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre"); from lib import Engine, read_wav
SOCK, SD, OUT = sys.argv[1:4]; os.makedirs(OUT, exist_ok=True); PY = sys.executable
CCS = (20, 50, 80, 110, 127); PS = (55, 67, 79); DYN = (0.5, 0.75, 1.0)
e = Engine(SOCK); orig = f"{SD}/IR_Cl_Cls.state.json"; keep = f"{OUT}/IR_Cl_Cls.orig.json"; shutil.copy(orig, keep)
def level(R, cid):
    ix = json.load(open(R + "/index.json")); sr = ix["sr"]; c = next(c for c in ix["cells"] if c["id"] == cid)
    x = read_wav(f"{R}/{c['token']}.wav").mean(1)[c["on"] + int(.3 * sr):c["on"] + int(1.3 * sr)]; return float(10 * np.log10(np.mean(x ** 2) + 1e-18))
res = {}
try:
    for k, dyn in enumerate(DYN):
        x = U.uvi_xml(U.split(keep)[2]).decode(); x = re.sub(r'Dynamic="[^"]*"', f'Dynamic="{dyn}"', x); U.build(keep, x, orig, "IR_Cl_Cls")
        e.call({"cmd": "instrument.state.restore", "token": "IR_Cl_Cls"})
        cells = [dict(id=f"I|{p}|{c}", token="IR_Cl_Cls", ks=36, pitch=p, vel=100, dur=1.6, cc={"1": c}) for c in CCS for p in PS]
        if k == 0: cells += [dict(id=f"M|{p}|{c}", token="V_Cl_1", ks=None, pitch=p, vel=64, dur=1.6, cc={"11": c}) for c in CCS for p in PS]
        R = f"{OUT}/d{dyn}"; json.dump({"cells": cells, "base": "none", "tail": .8}, open(R + ".plan.json", "w"))
        subprocess.run([PY, HERE + "/../timbre/render.py", SOCK, R + ".plan.json", R], check=True)
        res[str(dyn)] = {c: round(float(np.mean([level(R, f"I|{p}|{c}") for p in PS])), 1) for c in CCS}
        if k == 0: res["model"] = {c: round(float(np.mean([level(R, f"M|{p}|{c}") for p in PS])), 1) for c in CCS}
finally:
    shutil.copy(keep, orig); e.call({"cmd": "instrument.state.restore", "token": "IR_Cl_Cls"})
span = lambda d: d[127] - d[20]
res["fit"] = min(map(str, DYN), key=lambda k: abs(span(res[k]) - span(res["model"])))
json.dump(res, open(OUT + "/dyn.json", "w"), indent=1)
for k, v in res.items(): print(k, v)
