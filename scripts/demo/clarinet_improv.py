#!/usr/bin/env python3
"""clarinet_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised clarinet piece through the clarinet performer (model V_Cl_1 + IRCAM parts),
all IRCAM techniques, clarinettist-style dynamics (dal niente / al niente, wide leaps across the registers, no vibrato except one coloured moment).
Writes outdir/<part>.wav, master.wav (acoustics, if enabled), index.json. Same machinery as oboe_improv.py.
Levels: IRCAM parts carry the per-technique trims of performers/clarinet_1.performer.json (-9 dB and more). Dynamics are raw part CCs: model CC11 (wind),
IRCAM CC1. Model: per-note level equalisation by CC11 (scripts/timbre/data/clarinet_pitch_dyn.json, clarinet_pitch_dyn.py), producer EQ kept, mic 1 only (close).
Ranges of the IRCAM techniques (scan 2026-12-04): Cls/Trns/QtrTone 50-92, AeolTone_Ord 50-83, Mphon 50-89, KeyC 50-71, Gliss 50-83."""
import json, os, sys, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre")
from lib import Engine
PERF = "clarinet_1"
PART = {}
for t in ("Ord", "Leg", "Flz"): PART[t] = "V_Cl_1"
for t in ("sfz", "sfp", "Stac", "Trill", "TrillMaj2"): PART[t] = "IR_Cl_Cls"
for t in ("AeolTone_Ord", "QtrTone", "Mphon", "KeyC"): PART[t] = "IR_Cl_Ext"
for t in ("OrdT", "cresc", "swell", "dim", "GlissSlow", "GlissMed", "GlissFast"): PART[t] = "IR_Cl_Trns"
TOKENS = ["V_Cl_1", "IR_Cl_Cls", "IR_Cl_Ext", "IR_Cl_Trns"]
pp, p_, mp, mf, f_, ff = 28, 44, 60, 78, 96, 112     # dynamic marks as CC values (model CC11 before per-note equalisation, IRCAM CC1)
SETUP = {28: 30, 29: 90, 30: 40, 31: 80}            # vibrato shape, used only in the klezmer-coloured moment of section 2
PD = json.load(open(HERE + "/../timbre/data/clarinet_pitch_dyn.json"))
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
    M(t, "1 Chalumeau: long tones dal niente / al niente (model)")
    t = N(t, 53, 6.5, d=[(0, 4), (.5, mf), (.8, mp), (1, 6)], vel=40) + .4
    t = N(t, 58, 5.0, d=[(0, pp), (.55, f_), (1, p_)], vel=55) + .4
    t = N(t, 50, 6.0, d=[(0, 6), (.4, mp), (.7, f_), (1, 4)], vel=45) + 1.0
    M(t, "2 Legato line across the break, one klezmer-coloured phrase with vibrato (model)")
    ly = [(62, .5), (65, .5), (69, .5), (70, 1.2), (72, .5), (74, .5), (77, 1.6), (76, .4), (74, .4), (72, .4), (70, 1.0), (69, .5), (65, 2.4)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur in ly:
        fr = (acc + dur / 2) / tot; base = pp + 55 * np.sin(np.pi * min(1, fr * 1.05)) ** 1.1 + 8
        N(tt, p, dur + 0.04, "Leg", [(0, base), (1, base + (8 if fr < .45 else -12))], vel=64); tt += dur; acc += dur
    t = tt + .8
    kz = [(74, .35), (75, .35), (78, .35), (79, 1.4), (78, .3), (75, .3), (74, .3), (71, 2.2)]
    for p, dur in kz:
        N(t, p, dur + .03, "Leg", [(0, mf), (1, mf - 6)], vel=70, vib=[(0, 0), (.3, 50), (1, 70)] if dur > 1 else 0); t += dur
    t += 1.0
    M(t, "3 Runs, arpeggios and wide leaps over three registers (model)")
    for i, p in enumerate([50, 53, 57, 60, 64, 67, 71, 74, 77, 81, 84, 88]): N(t + i * .1, p, .095, d=pp + (f_ - pp) * i / 11, vel=64, cc17=64)
    t += 12 * .1; t = N(t, 88, 2.0, d=[(0, f_), (1, p_)], vel=90) + .4
    for i, (a, b) in enumerate([(52, 79), (55, 84), (50, 86), (57, 81)]):
        N(t, a, .35, d=mf, vel=80); N(t + .38, b, .9, d=[(0, f_), (1, mp)], vel=80); t += 1.45
    t += .3
    r = [64, 67, 71, 74, 71, 67, 64, 67, 71, 76, 79, 76, 71, 67, 71, 74, 79, 83, 86, 83]
    for i, p in enumerate(r): N(t + i * .08, p, .075, d=mp + (ff - mp) * (i / 19) ** 1.5, vel=[100, 50][i % 2], cc17=[100, 40][i % 2], cc24=[100, 40][i % 2])
    t += len(r) * .08; t = N(t, 86, 2.4, d=[(0, ff), (.6, f_), (1, mp)], vel=100, cc17=110) + 1.0
    M(t, "3b Slow low-register melody, pp, echo an octave and a twelfth up (model)")
    mel = [(55, 1.6), (58, .8), (57, .8), (53, 2.4), (52, .8), (55, .8), (58, 1.2), (60, 3.0)]
    for rep, (sh, dyn) in enumerate(((0, p_), (19, mp))):        # second time a twelfth up (the clarinet's overblown register)
        tt = t; tot = sum(x[1] for x in mel); acc = 0.0
        for p, dur in mel:
            fr = (acc + dur / 2) / tot; base = dyn - 10 + 16 * np.sin(np.pi * fr)
            N(tt, p + sh, dur + .04, "Leg", [(0, base), (1, base - 4)], vel=50); tt += dur; acc += dur
        t = tt + .9
    M(t, "4 Staccato, sforzando, fortepiano (IRCAM Classical)")
    for i, (p, d) in enumerate([(67, f_), (67, mf), (72, f_), (67, mp), (76, ff), (71, mf), (67, p_), (55, f_), (55, mf)]): N(t + i * .3, p, .18, "Stac", d)
    t += 9 * .3 + .4
    t = N(t, 62, 1.8, "sfz", ff) + .3; t = N(t, 69, 2.6, "sfp", f_) + .3; t = N(t, 79, 1.5, "sfz", f_) + .3; t = N(t, 55, 2.6, "sfp", f_) + .8
    M(t, "5 Trills (IRCAM), flutter tongue (model)")
    t = N(t, 74, 2.4, "Trill", mf) + .3; t = N(t, 71, 2.4, "TrillMaj2", mp) + .3; t = N(t, 81, 2.4, "TrillMaj2", mf) + .5
    t = N(t, 64, 2.8, "Flz", d=[(0, pp), (1, mf)], vel=45, cc15=100) + .3   # token Flz routes to the model (the earlier part wins a tie), as on the oboe
    t = N(t, 67, 3.0, "Flz", d=[(0, p_), (1, f_)], vel=50, cc15=127) + .3
    t = N(t, 79, 2.6, "Flz", d=[(0, mp), (.5, f_), (1, p_)], vel=64, cc15=127) + .8
    M(t, "6 Extended: aeolian, quartertones, multiphonics, key clicks (IRCAM Extended)")
    for p, d in ((55, mp), (62, mf), (69, p_)): t = N(t, p, 2.6, "AeolTone_Ord", [(0, pp), (.5, d), (1, pp)]) + .3
    for p in (63, 70, 77): t = N(t, p, 2.2, "QtrTone", mp) + .2
    for p, d in ((58, mf), (65, mp), (71, mf)): t = N(t, p, 3.0, "Mphon", [(0, p_), (.6, d), (1, p_)]) + .3
    t += .3
    kc = [55, 57, 59, 55, 58, 57, 60, 55, 57, 59, 58, 57, 55, 59, 57, 55]
    for i, p in enumerate(kc): N(t + i * .17, p, .1, "KeyC", pp + (mf - pp) * np.sin(np.pi * i / 15) ** 1.3 + 10)
    t += len(kc) * .17 + 1.0
    M(t, "7 Transitions: cresc, swell, dim, glissandi slow / medium / fast (IRCAM Transitions)")
    t = N(t, 70, 3.2, "cresc", mf) + .3; t = N(t, 74, 4.2, "swell", mf) + .3; t = N(t, 67, 3.2, "dim", mf) + .4
    for tech in ("GlissSlow", "GlissMed", "GlissFast"): t = N(t, 78, 2.6, tech, mf) + .3
    t += .7
    M(t, "8 Coda: high tone dal niente, chalumeau al niente (model)")
    t = N(t, 84, 7.0, d=[(0, 4), (.5, mf), (.75, mp), (1, 10)], vel=35) + .3
    t = N(t, 72, 3.0, "Leg", [(0, mp), (1, p_)], vel=50) + .1
    t = N(t, 50, 8.0, d=[(0, p_), (.3, mp), (1, 3)], vel=40) + 3.0
    return t

def main():
    sock, out = sys.argv[1:3]; dry = "--dry-run" in sys.argv
    end = piece(); NOTES.sort(key=lambda n: n["t"])
    if "--only" in sys.argv:
        only = sys.argv[sys.argv.index("--only") + 1]; NOTES[:] = [n for n in NOTES if (PART[n["tech"]] == "V_Cl_1") == (only == "mod")]
    if dry: print("duration", round(end, 1), "s, notes", len(NOTES)); return
    os.makedirs(out, exist_ok=True)
    e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
    cap = e.call({"cmd": "capture.start", "path": out, "tokens": TOKENS, "master": True}); start = cap["startPosition"]
    now = e.call({"cmd": "engine.status"})["anchor"]["position"]; T0 = now + int(2.0 * sr)
    e.call({"cmd": "performer.init", "name": PERF})
    ev = []; A = lambda s: T0 + int(round(s * sr))
    def cc(s, part, k, v): ev.append({"at": A(s), "type": "cc", "channel": 1, "controller": k, "value": int(max(0, min(127, round(v)))), "part": part})
    state = dict(SETUP); state[1] = 0; toggle = [0]
    for k, v in SETUP.items(): cc(0.0, "V_Cl_1", k, v)
    cc(0.0, "V_Cl_1", 1, 0)
    for n in NOTES:
        t, p, dur, tech = n["t"], n["p"], n["dur"], n["tech"]; part = PART[tech]; mod = part == "V_Cl_1"; step = 0.02
        if mod:
            for k in n["mod"]:
                v = int(round(lane(n["mod"][k], 0.0)))
                if v != state.get(k): cc(t - 0.06, "V_Cl_1", k, v); state[k] = v
            for k in [k for k in state if k in (15, 17, 24) and k not in n["mod"]]:    # per-note articulation CCs back to neutral
                neutral = {15: 0, 17: 64, 24: 56}[k]
                if state[k] != neutral: cc(t - 0.06, "V_Cl_1", k, neutral); state[k] = neutral
            v = int(round(lane(n["vib"], 0.0)))
            if v != state.get(1): cc(t - 0.06, "V_Cl_1", 1, v); state[1] = v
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
                    if v != state.get(k): cc(ts, "V_Cl_1", k, v); state[k] = v
                if not isinstance(n["vib"], (int, float)) or n["vib"] != state.get(1):
                    v = int(round(lane(n["vib"], fr)))
                    if v != state.get(1): cc(ts, "V_Cl_1", 1, v); state[1] = v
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
