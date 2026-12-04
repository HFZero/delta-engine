#!/usr/bin/env python3
"""bassoon_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised bassoon piece through the bassoon performer (model V_Bn_1 + IRCAM parts),
all IRCAM techniques, bassoonist-style writing (low pedal tones, the singing tenor register, wide comic leaps and dry staccato, a light vibrato on long tones).
Writes outdir/<part>.wav, master.wav (acoustics, if enabled), index.json. Same machinery as clarinet_improv.py.
Levels: IRCAM parts carry the per-technique trims of performers/bassoon_1.performer.json. Dynamics are raw part CCs: model CC11 (wind), IRCAM CC1.
Model: per-note level equalisation by CC11 (scripts/timbre/data/bassoon_pitch_dyn.json, bassoon_pitch_dyn.py), producer EQ kept, mic 1 only (close).
Ranges of the IRCAM techniques: see docs/BASSOON_HANDOFF.md (scan 2026-12-04)."""
import json, os, sys, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre")
from lib import Engine
PERF = "bassoon_1"
PART = {}
for t in ("Ord", "Leg", "Flz"): PART[t] = "V_Bn_1"
for t in ("Vib", "sfz", "sfp", "Stac", "Trill", "TrillMaj2"): PART[t] = "IR_Bn_Cls"
for t in ("MuteOrd", "QtrTone", "NH", "Mphon", "BlowNoReed"): PART[t] = "IR_Bn_Ext"
for t in ("OrdT", "cresc", "swell", "dim", "ThroatGlissDnSlow", "ThroatGlissDnMed", "ThroatGlissDnFast", "ThroatGlissUpSlow", "ThroatGlissUpMed", "ThroatGlissUpFast", "ChromScale"): PART[t] = "IR_Bn_Trns"
TOKENS = ["V_Bn_1", "IR_Bn_Cls", "IR_Bn_Ext", "IR_Bn_Trns"]
pp, p_, mp, mf, f_, ff = 28, 44, 60, 78, 96, 112     # dynamic marks as CC values (model CC11 before per-note equalisation, IRCAM CC1)
SETUP = {28: 25, 29: 70, 30: 40, 31: 70}            # vibrato shape (light, slow-ish), used on long tones
PD = json.load(open(HERE + "/../timbre/data/bassoon_pitch_dyn.json"))
def eq_cc(p, v):
    """model CC11 for dynamic CC v at pitch p, equalised per note (offset table on a CC grid of 8)"""
    t = PD["cc_offset"].get(str(int(p)))
    if t is None: return v
    g = sorted((int(k), o) for k, o in t.items()); off = float(np.interp(v, [k for k, _ in g], [o for _, o in g]))
    return float(np.clip(v + off, 1, 127))
def lane(spec, fr):
    if isinstance(spec, (int, float)): return float(spec)
    xs, ys = zip(*spec); return float(np.interp(fr, xs, ys))
NOTES = []; MARKS = []
def M(t, label): MARKS.append((round(t, 2), label))
def N(t, p, dur, tech="Ord", d=mf, vel=64, vib=0, **mod):
    """t s, pitch, dur s, technique, d = number or [(frac, d)] (CC scale), vib = model vibrato amount CC1, mod: model CCs (cc17=attack sharpness, cc24=tongue, cc15=flutter)"""
    NOTES.append(dict(t=t, p=p, dur=dur, tech=tech, d=d, vel=vel, vib=vib, mod={int(k[2:]): v for k, v in mod.items()}))
    return t + dur

def piece():
    t = 1.0
    M(t, "1 Low register: pedal tones dal niente / al niente (model)")
    t = N(t, 34, 6.5, d=[(0, 4), (.5, mf), (.8, mp), (1, 6)], vel=40) + .4
    t = N(t, 41, 5.0, d=[(0, pp), (.55, f_), (1, p_)], vel=55) + .4
    t = N(t, 36, 6.0, d=[(0, 6), (.4, mp), (.7, f_), (1, 4)], vel=45) + 1.0
    M(t, "2 Singing tenor melody with a light vibrato on the long notes (model)")
    ly = [(50, .6), (53, .6), (57, 1.4), (55, .5), (53, .5), (58, 1.8), (57, .5), (55, .5), (53, .5), (52, 1.2), (50, .6), (48, .6), (45, 2.6)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur in ly:
        fr = (acc + dur / 2) / tot; base = p_ + 40 * np.sin(np.pi * min(1, fr * 1.05)) ** 1.1 + 6
        N(tt, p, dur + 0.04, "Leg", [(0, base), (1, base + (6 if fr < .45 else -10))], vel=64, vib=[(0, 0), (.35, 35), (1, 50)] if dur > 1 else 0); tt += dur; acc += dur
    t = tt + .8
    hi = [(62, .5), (64, .5), (65, 1.6), (64, .4), (62, .4), (60, .4), (64, 2.4)]
    for p, dur in hi:
        N(t, p, dur + .03, "Leg", [(0, mp), (1, mp - 6)], vel=60, vib=[(0, 0), (.3, 30), (1, 45)] if dur > 1 else 0); t += dur
    t += 1.0
    M(t, "3 Comic leaps, arpeggios and runs over the whole range (model)")
    for i, p in enumerate([34, 38, 41, 46, 50, 53, 58, 62, 65, 70]): N(t + i * .11, p, .1, d=pp + (f_ - pp) * i / 9, vel=64, cc17=64)
    t += 10 * .11; t = N(t, 70, 1.8, d=[(0, f_), (1, p_)], vel=90) + .4
    for i, (a, b) in enumerate([(36, 62), (34, 65), (39, 67), (41, 60)]):
        N(t, a, .3, d=mf, vel=90, cc17=100); N(t + .34, b, .8, d=[(0, f_), (1, mp)], vel=80); t += 1.3
    t += .3
    r = [46, 50, 53, 58, 53, 50, 46, 50, 53, 58, 62, 58, 53, 50, 53, 58, 62, 65, 70, 65]
    for i, p in enumerate(r): N(t + i * .085, p, .08, d=mp + (ff - mp) * (i / 19) ** 1.5, vel=[100, 50][i % 2], cc17=[100, 40][i % 2], cc24=[100, 40][i % 2])
    t += len(r) * .085; t = N(t, 70, 2.2, d=[(0, ff), (.6, f_), (1, mp)], vel=100, cc17=110) + 1.0
    M(t, "4 Staccato, sforzando, fortepiano, sampled vibrato (IRCAM Classical)")
    for i, (p, d) in enumerate([(46, f_), (46, mf), (53, f_), (46, mp), (58, ff), (50, mf), (41, p_), (34, f_), (38, mf), (46, f_), (53, mp), (58, f_)]): N(t + i * .28, p, .16, "Stac", d)
    t += 12 * .28 + .4
    t = N(t, 43, 1.8, "sfz", ff) + .3; t = N(t, 50, 2.6, "sfp", f_) + .3; t = N(t, 57, 1.5, "sfz", f_) + .3; t = N(t, 38, 2.6, "sfp", f_) + .6
    t = N(t, 55, 3.2, "Vib", [(0, p_), (.5, mf), (1, p_)]) + .3; t = N(t, 60, 3.2, "Vib", [(0, mp), (1, p_)]) + .8
    M(t, "5 Trills (IRCAM), flutter tongue (model)")
    t = N(t, 53, 2.4, "Trill", mf) + .3; t = N(t, 48, 2.4, "TrillMaj2", mp) + .3; t = N(t, 60, 2.4, "TrillMaj2", mf) + .5
    t = N(t, 41, 2.8, "Flz", d=[(0, pp), (1, mf)], vel=45, cc15=100) + .3   # token Flz routes to the model (the earlier part wins a tie), as on the oboe / clarinet
    t = N(t, 50, 3.0, "Flz", d=[(0, p_), (1, f_)], vel=50, cc15=127) + .3
    t = N(t, 58, 2.6, "Flz", d=[(0, mp), (.5, f_), (1, p_)], vel=64, cc15=127) + .8
    M(t, "6 Extended: muted, quartertones, harmonic fingering, multiphonics, blowing without reed (IRCAM Extended)")
    for p, d in ((43, mp), (50, mf)): t = N(t, p, 2.6, "MuteOrd", [(0, pp), (.5, d), (1, pp)]) + .3
    for p in (47, 54, 59): t = N(t, p, 2.2, "QtrTone", mp) + .2
    for p, d in ((62, mp), (67, mf)): t = N(t, p, 2.6, "NH", [(0, p_), (.5, d), (1, p_)]) + .3
    for p, d in ((45, mf), (52, mp)): t = N(t, p, 3.0, "Mphon", [(0, p_), (.6, d), (1, p_)]) + .3
    for p in (62, 65, 69): t = N(t, p, 1.6, "BlowNoReed", mf) + .2
    t += .8
    M(t, "7 Transitions: cresc, swell, dim, throat glissandi down / up, chromatic scale (IRCAM Transitions)")
    t = N(t, 50, 3.2, "cresc", mf) + .3; t = N(t, 55, 4.2, "swell", mf) + .3; t = N(t, 46, 3.2, "dim", mf) + .4
    for tech in ("ThroatGlissDnSlow", "ThroatGlissDnMed", "ThroatGlissDnFast"): t = N(t, 57, 2.4, tech, mf) + .3
    for tech in ("ThroatGlissUpSlow", "ThroatGlissUpMed", "ThroatGlissUpFast"): t = N(t, 50, 2.4, tech, mf) + .3
    t = N(t, 46, 3.0, "ChromScale", mf) + 1.0
    M(t, "8 Coda: high tone dal niente, low Bb al niente (model)")
    t = N(t, 67, 6.0, d=[(0, 4), (.5, mf), (.75, mp), (1, 10)], vel=35, vib=[(0, 0), (.4, 30), (1, 40)]) + .3
    t = N(t, 53, 3.0, "Leg", [(0, mp), (1, p_)], vel=50) + .1
    t = N(t, 34, 8.0, d=[(0, p_), (.3, mp), (1, 3)], vel=40) + 3.0
    return t

def main():
    sock, out = sys.argv[1:3]; dry = "--dry-run" in sys.argv
    end = piece(); NOTES.sort(key=lambda n: n["t"])
    if "--only" in sys.argv:
        only = sys.argv[sys.argv.index("--only") + 1]; NOTES[:] = [n for n in NOTES if (PART[n["tech"]] == "V_Bn_1") == (only == "mod")]
    if dry: print("duration", round(end, 1), "s, notes", len(NOTES)); return
    os.makedirs(out, exist_ok=True)
    e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
    cap = e.call({"cmd": "capture.start", "path": out, "tokens": TOKENS, "master": True}); start = cap["startPosition"]
    now = e.call({"cmd": "engine.status"})["anchor"]["position"]; T0 = now + int(2.0 * sr)
    e.call({"cmd": "performer.init", "name": PERF})
    ev = []; A = lambda s: T0 + int(round(s * sr))
    def cc(s, part, k, v): ev.append({"at": A(s), "type": "cc", "channel": 1, "controller": k, "value": int(max(0, min(127, round(v)))), "part": part})
    state = dict(SETUP); state[1] = 0; toggle = [0]
    for k, v in SETUP.items(): cc(0.0, "V_Bn_1", k, v)
    cc(0.0, "V_Bn_1", 1, 0)
    for n in NOTES:
        t, p, dur, tech = n["t"], n["p"], n["dur"], n["tech"]; part = PART[tech]; mod = part == "V_Bn_1"; step = 0.02
        if mod:
            for k in n["mod"]:
                v = int(round(lane(n["mod"][k], 0.0)))
                if v != state.get(k): cc(t - 0.06, "V_Bn_1", k, v); state[k] = v
            for k in [k for k in state if k in (15, 17, 24) and k not in n["mod"]]:    # per-note articulation CCs back to neutral
                neutral = {15: 0, 17: 64, 24: 56}[k]
                if state[k] != neutral: cc(t - 0.06, "V_Bn_1", k, neutral); state[k] = neutral
            v = int(round(lane(n["vib"], 0.0)))
            if v != state.get(1): cc(t - 0.06, "V_Bn_1", 1, v); state[1] = v
        w0 = lane(n["d"], 0.0); toggle[0] ^= 1
        w0 = eq_cc(p, w0) if mod else w0
        cc(t - 0.04, part, 11 if mod else 1, w0 + (1 if toggle[0] and w0 < 127 else -1))      # a repeat of the previous value is ignored by the script
        ev.append({"at": A(t), "type": "noteOn", "note": int(p), "velocity": int(n["vel"]), "technique": tech})
        ev.append({"at": A(t + dur), "type": "noteOff", "note": int(p)})
        for i in range(int(dur / step) + 1):
            fr = min(1.0, i * step / dur); d = lane(n["d"], fr); d = eq_cc(p, d) if mod else d; ts = t + max(0.03, i * step)
            cc(ts, part, 11 if mod else 1, d)
            if mod:
                for k in n["mod"]:
                    v = int(round(lane(n["mod"][k], fr)))
                    if v != state.get(k): cc(ts, "V_Bn_1", k, v); state[k] = v
                if not isinstance(n["vib"], (int, float)) or n["vib"] != state.get(1):
                    v = int(round(lane(n["vib"], fr)))
                    if v != state.get(1): cc(ts, "V_Bn_1", 1, v); state[1] = v
    ev.sort(key=lambda x: (x["at"], 0 if x["type"] == "cc" else 1 if x["type"] == "noteOff" else 2))
    warn = []; routed = []; i = 0; end_s = int(T0 + (end + 2.5) * sr)
    while i < len(ev) or e.call({"cmd": "engine.status"})["anchor"]["position"] < end_s:
        pos = e.call({"cmd": "engine.status"})["anchor"]["position"]; j = i      # the engine FIFO holds 8192 events: feed 20 s ahead
        while j < len(ev) and j - i < 600 and ev[j]["at"] < pos + 20 * sr: j += 1
        if j > i:
            r = e.call({"cmd": "performer.events.schedule", "name": PERF, "events": ev[i:j]}); warn += r.get("warnings", []) + r.get("errors", []); routed += r.get("routed", []); i = j
        else: time.sleep(1)
    print("events", len(ev), "warnings", len(warn), warn[:5]); fb = [x for x in routed if x.get("fallback") or x.get("dropped")]; print("fallback/dropped notes:", fb[:6], flush=True)
    st = e.call({"cmd": "capture.stop"})
    idx = [dict(t=n["t"], p=n["p"], dur=n["dur"], tech=n["tech"], part=PART[n["tech"]], on=T0 + int(n["t"] * sr) - start) for n in NOTES]
    json.dump({"marks": MARKS, "sr": sr, "t0": T0 - start, "dropped": st["droppedFrames"], "notes": idx, "duration": end}, open(f"{out}/index.json", "w"))
    print("rendered", round(end, 1), "s, dropped", st["droppedFrames"], "->", out)
if __name__ == "__main__": main()
