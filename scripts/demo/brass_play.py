#!/usr/bin/env python3
"""Shared machinery of the brass / saxophone improvisation demos (horn_improv.py, asax_improv.py, trumpet_improv.py, trombone_improv.py),
taken from bassoon_improv.py: notes with a technique token, dynamics as raw part CCs (model CC11 airflow, IRCAM CC1), model articulation CCs,
fed to performer.events.schedule 20 s ahead while the engine captures every part and the master.
A piece module calls setup(instrument), writes notes with N() / marks with M(), and ends with run(piece)."""
import json, os, sys, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre"); sys.path.insert(0, HERE + "/..")
from lib import Engine
from brass_ks import INSTR
pp, p_, mp, mf, f_, ff = 28, 44, 60, 78, 96, 112     # dynamic marks as CC values (model CC11, IRCAM CC1)
NOTES = []; MARKS = []; CFG = {}
NEUTRAL = {15: 0, 16: 0, 17: 64, 24: 56}             # per-note model CCs back to neutral after use: flutter, half valve, attack sharpness, tongue noise

def setup(ins, vib_setup=None, model_techs=("Ord", "Leg", "Flz")):
    I = INSTR[ins]; CFG.update(I=I, model=I["model"], perf=I["perf"], setup=vib_setup or {28: 25, 29: 70, 30: 40, 31: 70})
    part = {t: I["model"] for t in model_techs}
    for tok, P in I["parts"].items():
        for t in P["ks"]: part.setdefault(t[1], tok)
    CFG["part"] = part; CFG["tokens"] = [I["model"]] + list(I["parts"])

def M(t, label): MARKS.append((round(t, 2), label))
def N(t, p, dur, tech="Ord", d=mf, vel=64, vib=0, **mod):
    """t s, pitch, dur s, technique token path, d = number or [(frac, d)] (CC scale), vib = model vibrato CC1, mod: model CCs (cc17=attack, cc24=tongue, cc15=flutter, cc16=half valve)"""
    NOTES.append(dict(t=t, p=p, dur=dur, tech=tech, d=d, vel=vel, vib=vib, mod={int(k[2:]): v for k, v in mod.items()}))
    return t + dur
def lane(spec, fr):
    if isinstance(spec, (int, float)): return float(spec)
    xs, ys = zip(*spec); return float(np.interp(fr, xs, ys))

def run(piece):
    sock, out = sys.argv[1:3]; dry = "--dry-run" in sys.argv; PART = CFG["part"]; MOD = CFG["model"]; PERF = CFG["perf"]
    end = piece(); NOTES.sort(key=lambda n: n["t"])
    if "--only" in sys.argv:
        only = sys.argv[sys.argv.index("--only") + 1]; NOTES[:] = [n for n in NOTES if (PART[n["tech"]] == MOD) == (only == "mod")]
    if dry:
        used = sorted({n["tech"] for n in NOTES}); print("duration", round(end, 1), "s, notes", len(NOTES), "techniques", len(used), used); return
    os.makedirs(out, exist_ok=True)
    e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
    cap = e.call({"cmd": "capture.start", "path": out, "tokens": CFG["tokens"], "master": True}); start = cap["startPosition"]
    now = e.call({"cmd": "engine.status"})["anchor"]["position"]; T0 = now + int(2.0 * sr)
    e.call({"cmd": "performer.init", "name": PERF})
    ev = []; A = lambda s: T0 + int(round(s * sr))
    def cc(s, part, k, v): ev.append({"at": A(s), "type": "cc", "channel": 1, "controller": k, "value": int(max(0, min(127, round(v)))), "part": part})
    state = dict(CFG["setup"]); state[1] = 0; toggle = [0]
    for k, v in CFG["setup"].items(): cc(0.0, MOD, k, v)
    if MOD in CFG["tokens"]: cc(0.0, MOD, 1, 0)
    for n in NOTES:
        t, p, dur, tech = n["t"], n["p"], n["dur"], n["tech"]; part = PART[tech]; mod = part == MOD; step = 0.02
        if mod:
            for k in n["mod"]:
                v = int(round(lane(n["mod"][k], 0.0)))
                if v != state.get(k): cc(t - 0.06, MOD, k, v); state[k] = v
            for k in [k for k in state if k in NEUTRAL and k not in n["mod"]]:
                if state[k] != NEUTRAL[k]: cc(t - 0.06, MOD, k, NEUTRAL[k]); state[k] = NEUTRAL[k]
            v = int(round(lane(n["vib"], 0.0)))
            if v != state.get(1): cc(t - 0.06, MOD, 1, v); state[1] = v
        w0 = lane(n["d"], 0.0); toggle[0] ^= 1
        cc(t - 0.04, part, 11 if mod else 1, w0 + (1 if toggle[0] and w0 < 127 else -1))      # a repeat of the previous value is ignored by the script
        ev.append({"at": A(t), "type": "noteOn", "note": int(p), "velocity": int(n["vel"]), "technique": tech})
        ev.append({"at": A(t + dur), "type": "noteOff", "note": int(p)})
        for i in range(int(dur / step) + 1):
            fr = min(1.0, i * step / dur); d = lane(n["d"], fr); ts = t + max(0.03, i * step)
            cc(ts, part, 11 if mod else 1, d)
            if mod:
                for k in n["mod"]:
                    v = int(round(lane(n["mod"][k], fr)))
                    if v != state.get(k): cc(ts, MOD, k, v); state[k] = v
                if not isinstance(n["vib"], (int, float)) or n["vib"] != state.get(1):
                    v = int(round(lane(n["vib"], fr)))
                    if v != state.get(1): cc(ts, MOD, 1, v); state[1] = v
    ev.sort(key=lambda x: (x["at"], 0 if x["type"] == "cc" else 1 if x["type"] == "noteOff" else 2))
    warn = []; routed = []; i = 0; end_s = int(T0 + (end + 2.5) * sr)
    while i < len(ev) or e.call({"cmd": "engine.status"})["anchor"]["position"] < end_s:
        pos = e.call({"cmd": "engine.status"})["anchor"]["position"]; j = i      # the engine FIFO holds 8192 events: feed 20 s ahead
        while j < len(ev) and j - i < 600 and ev[j]["at"] < pos + 20 * sr: j += 1
        if j > i:
            r = e.call({"cmd": "performer.events.schedule", "name": PERF, "events": ev[i:j]}); warn += r.get("warnings", []) + r.get("errors", []); routed += r.get("routed", []); i = j
        else: time.sleep(1)
    print("events", len(ev), "warnings", len(warn), warn[:5]); fb = [x for x in routed if x.get("fallback") or x.get("dropped")]; print("fallback/dropped notes:", len(fb), fb[:6], flush=True)
    st = e.call({"cmd": "capture.stop"})
    idx = [dict(t=n["t"], p=n["p"], dur=n["dur"], tech=n["tech"], part=PART[n["tech"]], on=T0 + int(n["t"] * sr) - start) for n in NOTES]
    json.dump({"marks": MARKS, "sr": sr, "t0": T0 - start, "dropped": st["droppedFrames"], "notes": idx, "duration": end}, open(f"{out}/index.json", "w"))
    print("rendered", round(end, 1), "s, dropped", st["droppedFrames"], "->", out)
