#!/usr/bin/env python3
"""oboe_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised oboe piece through the oboe performer (model V_Ob_1 + IRCAM parts),
all IRCAM techniques, oboist-style dynamics/vibrato. Writes outdir/<part>.wav, master.wav (acoustics, if enabled), index.json.
Levels: IRCAM parts carry the per-technique trims of performers/oboe_1.performer.json (-10 dB and more). Dynamics are raw part CCs, same number for both
sources: model CC11 (wind), IRCAM CC1. The model keeps the producer's EQ (not touched), mic 1 only (preset). Model vibrato: CC1 amount, CC28-31 shape.
Ranges of the IRCAM techniques (scan 2026-12-04): Cls/Trns 58-91, NH 55-70, AltF 55-82, DblTrill 61-82, BlowNoReed 58-70, Kiss 58-67, KeyC 58-64."""
import json, os, sys, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre")
from lib import Engine
PERF = "oboe_1"
PART = {}
for t in ("Ord", "Leg", "Flz"): PART[t] = "V_Ob_1"
for t in ("Vib", "sfz", "sfp", "Stac", "Trill", "TrillMaj2"): PART[t] = "IR_Ob_Cls"
for t in ("MuteOrd", "QtrTone", "NH", "AltF", "DblTrillMaj2", "DblTrillMin2", "Mphon", "BlowNoReed", "Kiss", "KeyC"): PART[t] = "IR_Ob_Ext"
for t in ("OrdT", "cresc", "swell", "dim", "LipGlissDnSlow", "LipGlissDnMed", "LipGlissDnFast", "Chrom"): PART[t] = "IR_Ob_Trns"
TOKENS = ["V_Ob_1", "IR_Ob_Cls", "IR_Ob_Ext", "IR_Ob_Trns"]
pp, p_, mp, mf, f_, ff = 28, 44, 60, 78, 96, 112     # dynamic marks as CC values (model CC11, IRCAM CC1)
SETUP = {28: 45, 29: 100, 30: 60, 31: 92}            # oboe vibrato: mostly volume/intensity pulse, little pitch depth, ~5.5 Hz
def lane(spec, fr):
    if isinstance(spec, (int, float)): return float(spec)
    xs, ys = zip(*spec); return float(np.interp(fr, xs, ys))
NOTES = []; MARKS = []
def M(t, label): MARKS.append((round(t, 2), label))
def N(t, p, dur, tech="Ord", d=mf, vel=64, vib=0, **mod):
    """t s, pitch, dur s, technique, d = number or [(frac, d)] (CC scale), vib = model vibrato amount CC1 (number or [(frac, v)]), mod: model CCs (cc17=attack sharpness, cc24=tongue, cc20=air ...)"""
    NOTES.append(dict(t=t, p=p, dur=dur, tech=tech, d=d, vel=vel, vib=vib, mod={int(k[2:]): v for k, v in mod.items()}))
    return t + dur
def vibr(dur, depth, delay=0.5, rise=0.9):
    """oboist's vibrato: straight at the attack, rises after `delay` s to `depth`, relaxes near the end"""
    a, b = min(0.9, delay / dur), min(0.95, (delay + rise) / dur); return [(0, 0), (a, 0), (b, depth), (max(b + .01, 1 - .1), depth * .85), (1, depth * .4)]

def piece():
    t = 1.0
    M(t, "1 Wstęp: długie dźwięki z vibratem, rozwinięcie frazy (model)")
    t = N(t, 69, 6.0, d=[(0, pp), (.45, mf), (.8, mp), (1, p_)], vel=60, vib=vibr(6.0, 55, 1.2, 1.5)) + .5
    t = N(t, 74, 5.0, d=[(0, p_), (.5, f_), (1, mp)], vel=70, vib=vibr(5.0, 65, .8, 1.0)) + .4
    t = N(t, 65, 5.5, d=[(0, mp), (.4, ff), (.75, mf), (1, pp)], vel=90, vib=vibr(5.5, 70, .7, 1.0)) + 1.0
    M(t, "2 Linia legato, kształtowanie frazy (model)")
    ly = [(65, .6), (67, .6), (70, .6), (74, 1.5), (72, .6), (70, .6), (67, .6), (69, 1.2), (65, .6), (62, 2.8)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur in ly:
        fr = (acc + dur / 2) / tot; base = pp + 58 * np.sin(np.pi * min(1, fr * 1.05)) ** 1.1 + 8
        N(tt, p, dur + 0.04, "Leg", [(0, base), (1, base + (8 if fr < .45 else -12))], vel=64, vib=vibr(dur, 30 + 40 * np.sin(np.pi * fr), .35, .5) if dur > .9 else 0); tt += dur; acc += dur
    t = tt + 1.2
    M(t, "3 Pasaże, szybkie nuty, różne ataki (model)")
    for i, p in enumerate([60, 63, 67, 70, 74, 77, 81, 84]): N(t + i * .12, p, .11, d=pp + (f_ - pp) * i / 7, vel=64, cc17=64)
    t += 8 * .12; t = N(t, 84, 2.2, d=[(0, f_), (1, p_)], vel=90, vib=vibr(2.2, 65, .3, .5)) + .4
    pat = [84, 81, 77, 74, 70, 67, 63, 60, 62, 65, 69, 72, 76, 79, 82]
    for i, p in enumerate(pat): N(t + i * .09, p, .085, d=f_ - (f_ - mp) * i / 14, vel=100, cc17=100, cc24=100)
    t += len(pat) * .09; t = N(t, 62, 1.6, d=[(0, mp), (1, pp)], vel=64, vib=vibr(1.6, 45)) + .6
    r = [72, 76, 79, 76, 72, 76, 79, 84, 79, 76, 72, 67, 72, 76, 79, 84, 88, 84, 79, 76]
    for i, p in enumerate(r): N(t + i * .075, p, .07, d=mp + (ff - mp) * (i / 19) ** 1.5, vel=[110, 50][i % 2], cc17=[110, 40][i % 2], cc24=[110, 40][i % 2])
    t += len(r) * .075; t = N(t, 88, 2.2, d=[(0, ff), (.6, f_), (1, mp)], vel=110, cc17=120, vib=vibr(2.2, 75, .3, .4)) + 1.0
    M(t, "4 Staccato, sforzando, fortepiano, vibrato IRCAM (Classical)")
    for i, (p, d) in enumerate([(72, f_), (72, mf), (76, f_), (72, mp), (79, ff), (74, mf), (72, p_)]): N(t + i * .32, p, .18, "Stac", d)
    t += 7 * .32 + .4
    t = N(t, 67, 1.8, "sfz", ff) + .3; t = N(t, 74, 2.6, "sfp", f_) + .3; t = N(t, 79, 1.5, "sfz", f_) + .4
    t = N(t, 72, 3.0, "Vib", [(0, mp), (1, f_)]) + .3; t = N(t, 77, 3.0, "Vib", mf) + .8
    M(t, "5 Tryle, frullato (model)")
    t = N(t, 79, 2.4, "Trill", mf) + .3; t = N(t, 76, 2.4, "TrillMaj2", mp) + .3; t = N(t, 83, 2.4, "TrillMaj2", mf) + .5
    t = N(t, 70, 3.2, "Flz", d=[(0, p_), (1, f_)], vel=50, cc15=127) + .3
    t = N(t, 82, 2.6, "Flz", d=[(0, mp), (.5, f_), (1, p_)], vel=64, cc15=127) + .8
    M(t, "6 Techniki rozszerzone: tłumik, ćwierćtony, flażolety, alt. palcowania, podwójne tryle, multiphonics")
    for p in (64, 71): t = N(t, p, 2.4, "MuteOrd", [(0, p_), (1, mf)]) + .3
    for p in (66, 73, 79): t = N(t, p, 2.4, "QtrTone", mp) + .2
    t = N(t, 62, 2.4, "NH", mp) + .2; t = N(t, 68, 2.4, "NH", mf) + .2; t = N(t, 65, 2.4, "AltF", mp) + .2; t = N(t, 78, 2.4, "AltF", mf) + .3
    t = N(t, 66, 2.2, "DblTrillMaj2", mf) + .2; t = N(t, 74, 2.2, "DblTrillMin2", mf) + .2; t = N(t, 78, 2.2, "DblTrillMaj2", mp) + .4
    for p, d in ((66, mf), (72, mp), (77, mf)): t = N(t, p, 2.6, "Mphon", d) + .3
    t += .4
    M(t, "6b Dźwięki powietrza: blow without reed, kiss, key click")
    for p in (60, 66, 62): t = N(t, p, 2.2, "BlowNoReed", f_) + .3
    for p in (60, 64, 62): t = N(t, p, 1.6, "Kiss", f_) + .3
    t += .3
    kc = [60, 62, 64, 60, 63, 62, 64, 60, 62, 64, 63, 62, 60, 64, 62, 60]
    for i, p in enumerate(kc): N(t + i * .17, p, .1, "KeyC", pp + (mf - pp) * np.sin(np.pi * i / 15) ** 1.3 + 10)
    t += len(kc) * .17 + 1.0
    M(t, "7 Przejścia: cresc, swell, dim, lip glissando, chromatic scale (IRCAM Transitions)")
    t = N(t, 74, 3.2, "cresc", mf) + .3; t = N(t, 76, 4.2, "swell", mf) + .3; t = N(t, 72, 3.2, "dim", mf) + .4
    for tech in ("LipGlissDnSlow", "LipGlissDnMed", "LipGlissDnFast"): t = N(t, 79, 2.6, tech, mf) + .3
    t = N(t, 67, 3.5, "Chrom", mf) + 1.0
    M(t, "8 Koda: długi dźwięk z vibratem, rozpuszczenie")
    t = N(t, 72, 8.0, d=[(0, pp), (.4, f_), (.7, mf), (1, 18)], vel=40, vib=vibr(8.0, 75, 1.0, 1.5)) + .3
    t = N(t, 79, 4.0, "Vib", [(0, mp), (1, pp)]) + .3
    t = N(t, 69, 6.0, d=[(0, mp), (1, 14)], vel=50, vib=vibr(6.0, 50, 1.0, 1.5)) + 3.0
    return t

def main():
    sock, out = sys.argv[1:3]; dry = "--dry-run" in sys.argv
    end = piece(); NOTES.sort(key=lambda n: n["t"])
    if "--only" in sys.argv:
        only = sys.argv[sys.argv.index("--only") + 1]; NOTES[:] = [n for n in NOTES if (PART[n["tech"]] == "V_Ob_1") == (only == "mod")]
    if dry: print("duration", round(end, 1), "s, notes", len(NOTES)); return
    os.makedirs(out, exist_ok=True)
    e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
    cap = e.call({"cmd": "capture.start", "path": out, "tokens": TOKENS, "master": True}); start = cap["startPosition"]
    now = e.call({"cmd": "engine.status"})["anchor"]["position"]; T0 = now + int(2.0 * sr)
    e.call({"cmd": "performer.init", "name": PERF})
    ev = []; A = lambda s: T0 + int(round(s * sr))
    def cc(s, part, k, v): ev.append({"at": A(s), "type": "cc", "channel": 1, "controller": k, "value": int(max(0, min(127, round(v)))), "part": part})
    state = dict(SETUP); state[1] = 0; toggle = [0]
    for k, v in SETUP.items(): cc(0.0, "V_Ob_1", k, v)
    cc(0.0, "V_Ob_1", 1, 0)
    for n in NOTES:
        t, p, dur, tech = n["t"], n["p"], n["dur"], n["tech"]; part = PART[tech]; mod = part == "V_Ob_1"; step = 0.02
        if mod:
            for k in n["mod"]:
                v = int(round(lane(n["mod"][k], 0.0)))
                if v != state.get(k): cc(t - 0.06, "V_Ob_1", k, v); state[k] = v
            for k in [k for k in state if k in (15, 17, 24) and k not in n["mod"]]:    # per-note articulation CCs back to neutral
                neutral = {15: 0, 17: 64, 24: 56}[k]
                if state[k] != neutral: cc(t - 0.06, "V_Ob_1", k, neutral); state[k] = neutral
            v = int(round(lane(n["vib"], 0.0)))
            if v != state.get(1): cc(t - 0.06, "V_Ob_1", 1, v); state[1] = v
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
                    if v != state.get(k): cc(ts, "V_Ob_1", k, v); state[k] = v
                if not isinstance(n["vib"], (int, float)) or n["vib"] != state.get(1):
                    v = int(round(lane(n["vib"], fr)))
                    if v != state.get(1): cc(ts, "V_Ob_1", 1, v); state[1] = v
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
