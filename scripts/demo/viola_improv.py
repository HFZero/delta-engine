#!/usr/bin/env python3
"""viola_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised solo viola piece through the viola performer
(Samplemodeling Viola Solo SM_Va_Solo + 23 IRCAM parts), every mapped technique; the violin demo's writing a fifth lower (singing C-string line,
portamento, detache and spiccato runs, double-stop-free bariolage figures, high harmonics, colour changes sul pont. / sul tasto).
Writes outdir/<part>.wav, master.wav (acoustics, if enabled), index.json. Same machinery as bassoon_improv.py.
Levels: IRCAM parts carry the per-technique trims of performers/viola_1.performer.json. Dynamics are raw part CCs: model CC11, IRCAM CC1.
Model: body Vla S 5, the template's controller settings; per-note controllers: CC1 vibrato, CC38 attack type via the techniques Spic/Marc/Mart,
velocity = attack / legato speed (overlapped notes: 70-90 legato, < 40 portamento). Ranges of the IRCAM techniques: docs/VIOLA_HANDOFF.md."""
import json, os, sys, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre"); sys.path.insert(0, HERE + "/..")
from lib import Engine
from viola_ks import IRCAM, SM_TOKEN, SM_KS, SM_CC
PERF = "viola_1"; MOD = SM_TOKEN
PART = {p: MOD for _, p, *_ in SM_KS}; PART.update({x[1]: MOD for x in SM_CC})
for tok, (_, ts) in IRCAM.items():
    for _, p, *_ in ts: PART.setdefault(p, tok)
TOKENS = [MOD] + list(IRCAM)
pp, p_, mp, mf, f_, ff = 30, 45, 60, 75, 92, 108       # dynamic marks as CC values (model CC11, IRCAM CC1)
NOTES = []; MARKS = []
def M(t, label): MARKS.append((round(t, 2), label))
def lane(spec, fr):
    if isinstance(spec, (int, float)): return float(spec)
    xs, ys = zip(*spec); return float(np.interp(fr, xs, ys))
SHIFT = -7                 # the violin demo a fifth lower: G3 -> C3
KEYS = {"BB": [60, 63, 66], "BF": [60, 63, 66], "Pegs": [60, 66], "Hit": [60, 63]}   # IRCAM techniques that sound only on a few keys
KEYS.update({g: [48, 51, 54] for g in ("NH_Gliss_UpSlow", "NH_Gliss_DnSlow", "NH_Gliss_UpMed", "NH_Gliss_DnMed", "NH_Gliss_UpFast", "NH_Gliss_DnFast")})
# (keys cycled per technique; ranges from scripts/timbre/data/viola_scan.json). The lead mute sounds only from 63 up: those notes are kept there.
LEAD = {"Sord_Lead": 67, "Sord_Lead_NonVib": 65, "Sord_Lead_Trem": 64}
def N(t, p, dur, tech="Ord", d=mf, vel=100, vib=0):
    """t s, pitch (violin writing, moved by SHIFT), dur s, technique token path, d = number or [(frac, d)], vib = model vibrato CC1 (number or lane)"""
    if tech in KEYS: k = KEYS[tech]; p = k[sum(1 for n in NOTES if n["tech"] == tech) % len(k)]
    elif tech in LEAD: p = LEAD[tech]
    else: p = p + SHIFT
    NOTES.append(dict(t=t, p=p, dur=dur, tech=tech, d=d, vel=vel, vib=vib)); return t + dur
def line(t, notes, tech="Leg", d=mf, vel=80, vib=45, ov=0.05, curve=None):
    """legato line on the model: notes overlap by ov s (the script plays them legato), d may vary over the line via curve(frac)"""
    tot = sum(x[1] for x in notes); acc = 0.0
    for i, (p, dur, *v) in enumerate(notes):
        dd = curve(acc / tot) if curve else d; last = i == len(notes) - 1
        N(t, p, dur + (0 if last else ov), tech, dd, v[0] if v else vel, vib if dur > .5 else 20); t += dur; acc += dur
    return t

def piece():
    t = 1.0
    M(t, "1 Opening: C-string dal niente, singing line with vibrato and portamento (model)")
    t = N(t, 55, 6.0, "Ord", [(0, 6), (.55, mf), (.85, mp), (1, 20)], vel=30, vib=[(0, 0), (.35, 30), (.7, 60), (1, 40)]) + .5
    t = line(t, [(62, .8), (67, .8), (71, 1.6), (69, .5), (67, .5), (74, 2.2, 25), (72, .6), (71, .6), (69, .6), (67, 2.6)],
             curve=lambda fr: p_ + 45 * np.sin(np.pi * min(1, fr * 1.05)))           # vel 25 on the leap to D5 = portamento
    t += .8
    t = line(t, [(79, 1.0), (83, .7), (81, .5), (79, .5), (76, 1.6, 20), (74, .6), (72, .6), (71, 2.4)], curve=lambda fr: mf - 25 * fr, vib=55) + 1.0
    M(t, "2 Virtuoso: detache runs, spiccato, marcato, martele, legato-crescendo (model)")
    sc = [67, 69, 71, 72, 74, 76, 78, 79, 81, 83, 84, 86, 88, 86, 84, 83, 81, 79, 78, 76, 74, 72, 71, 69]
    for i, p in enumerate(sc): N(t + i * .12, p, .13, "Det", mp + (f_ - mp) * np.sin(np.pi * i / 23), vel=[96, 70][i % 2])
    t += len(sc) * .12 + .4
    for i, p in enumerate([67, 74, 79, 83, 79, 74, 67, 74, 79, 83, 86, 83]): N(t + i * .16, p, .08, "Spic", mf, vel=95)
    t += 12 * .16 + .3
    for i, p in enumerate([76, 76, 79, 79, 83, 83, 88]): N(t + i * .4, p, .3, "Marc", f_, vel=110)
    t += 7 * .4 + .2
    for i, p in enumerate([91, 88, 84, 79, 76, 72]): N(t + i * .32, p, .22, "Mart", ff, vel=120)
    t += 6 * .32 + .4
    t = line(t, [(69, .9), (71, .9), (72, .9), (74, 2.0)], tech="Leg_cresc", d=mp, vel=80, vib=50) + .8
    M(t, "3 Model techniques: tremolo, pizzicato, col legno, harmonics")
    t = N(t, 64, 3.0, "Trem", [(0, pp), (.7, f_), (1, mp)]) + .3
    for i, p in enumerate([55, 62, 69, 76, 74, 67, 62, 55]): N(t + i * .35, p, .3, "Pizz", 70, vel=[90, 70, 80, 115][i % 4])
    t += 8 * .35 + .5
    for i, p in enumerate([71, 71, 74, 71, 67, 71]): N(t + i * .3, p, .2, "CLeg", mf, vel=100)
    t += 6 * .3 + .5
    t = N(t, 76, 3.5, "Harm", [(0, p_), (.5, mp), (1, pp)], vel=60, vib=20) + .3       # sounds E6
    t = N(t, 79, 3.0, "Harm", [(0, pp), (.5, mp), (1, 10)], vel=50, vib=15) + 1.0
    M(t, "4 IRCAM Classical: non vibrato, sforzando, fortepiano, staccato, pizzicato secco, trills, fixed lengths")
    t = N(t, 72, 3.0, "NonVib", [(0, p_), (.5, mf), (1, p_)]) + .3
    t = N(t, 67, 1.8, "sfz", ff) + .3; t = N(t, 74, 2.6, "sfp", f_) + .4
    for i, (p, d) in enumerate([(79, f_), (76, mf), (79, f_), (83, mf), (84, f_), (79, mf), (76, mf), (72, f_)]): N(t + i * .25, p, .15, "Stac", d)
    t += 8 * .25 + .4
    for i, p in enumerate([60, 64, 67, 72, 76, 72]): N(t + i * .3, p, .25, "PizzSecco", mf)
    t += 6 * .3 + .4
    t = N(t, 76, 2.4, "Trill", mf) + .3; t = N(t, 81, 2.4, "TrillMaj2", f_) + .4
    for i, p in enumerate([67, 71, 74, 79]): N(t + i * .6, p, .5, "Fixed05", mf)
    t += 4 * .6 + .2; t = N(t, 83, 1.2, "Fixed1", mp) + .8
    M(t, "5 Con sordino: lead mute and mute, ordinario, non vibrato, tremolo (IRCAM Muted)")
    t = N(t, 67, 2.6, "Sord", [(0, pp), (.5, mp), (1, pp)]) + .2; t = N(t, 71, 2.6, "Sord_NonVib", [(0, pp), (.5, p_), (1, pp)]) + .2
    t = N(t, 64, 2.4, "Sord_Trem", [(0, pp), (.6, mf), (1, pp)]) + .3
    t = N(t, 74, 2.6, "Sord_Lead", [(0, pp), (.5, p_), (1, pp)]) + .2; t = N(t, 72, 2.4, "Sord_Lead_NonVib", p_) + .2
    t = N(t, 69, 2.4, "Sord_Lead_Trem", [(0, pp), (.5, mp), (1, pp)]) + .8
    M(t, "6 Colours: sul ponticello, sul tasto, ponticello / tasto tremolo, behind the fingerboard, artificial harmonics, col legno tratto, Bartok pizzicato (IRCAM Extended)")
    t = N(t, 64, 2.6, "SP", [(0, p_), (.5, mf), (1, p_)]) + .2; t = N(t, 71, 2.6, "ST", [(0, pp), (.5, mp), (1, pp)]) + .2
    t = N(t, 76, 2.6, "SP_Trem", [(0, pp), (.7, f_), (1, mp)]) + .3
    t = N(t, 69, 2.6, "ST_Trem", [(0, pp), (.5, mp), (1, pp)]) + .3
    t = N(t, 67, 2.4, "AH", mp) + .2; t = N(t, 74, 2.4, "AH_Trem", [(0, p_), (1, mf)]) + .3
    t = N(t, 62, 2.4, "CLeg_Trtt", mf) + .3
    for i, p in enumerate([55, 62, 67, 74]): N(t + i * .5, p, .3, "PizzBartok", f_)
    t += 4 * .5 + .8
    M(t, "7 Transitions: cresc, swell, dim; ord -> sul pont. / sul tasto / tremolo / pressure and back; pont <-> tasto; chromatic scale (IRCAM)")
    t = N(t, 69, 3.2, "cresc", mf) + .2; t = N(t, 74, 4.0, "swell", mf) + .2; t = N(t, 67, 3.0, "dim", mf) + .3
    for a, b, p in (("OrdToSP", "SPToOrd", 72), ("OrdToST", "STToOrd", 69), ("OrdToTrem", "TremToOrd", 76), ("OrdToPress", "PressToOrd", 64), ("SPToST", "STToSP", 71)):
        t = N(t, p, 2.6, a, mf) + .15; t = N(t, p, 2.6, b, mf) + .3
    t = N(t, 67, 3.0, "ChromScale", mf) + .8
    M(t, "8 Effects: behind the bridge, on the tuning pegs, hit on the body, natural harmonic glissandi (IRCAM, on their keys)")
    t = N(t, 61, 2.0, "BB", mf) + .2; t = N(t, 64, 2.0, "BB", mp) + .3
    t = N(t, 61, 2.0, "BF", mf) + .2; t = N(t, 64, 2.0, "BF", mp) + .3
    t = N(t, 61, 2.0, "Pegs", mf) + .2; t = N(t, 67, 2.0, "Pegs", mp) + .3
    for i in range(3): N(t + i * .45, 61, .3, "Hit", f_)
    t += 1.6
    for g, p in (("NH_Gliss_UpSlow", 61), ("NH_Gliss_DnSlow", 64), ("NH_Gliss_UpMed", 67), ("NH_Gliss_DnMed", 61), ("NH_Gliss_UpFast", 64), ("NH_Gliss_DnFast", 67)):
        t = N(t, p, 2.2, g, mf) + .2
    t += .8
    M(t, "9 Coda: high line with portamento, low C al niente (model)")
    t = line(t, [(88, 1.6), (86, .6), (83, .6), (79, 2.0, 22), (76, .8), (74, 2.4)], curve=lambda fr: mp - 20 * fr, vib=50) + .3
    t = N(t, 55, 8.0, "Ord", [(0, p_), (.3, mp), (1, 3)], vel=40, vib=[(0, 20), (.4, 45), (1, 10)]) + 3.0
    return t

def main():
    sock, out = sys.argv[1:3]; dry = "--dry-run" in sys.argv
    end = piece(); NOTES.sort(key=lambda n: n["t"])
    if "--only" in sys.argv:
        only = sys.argv[sys.argv.index("--only") + 1]; NOTES[:] = [n for n in NOTES if (PART[n["tech"]] == MOD) == (only == "mod")]
    if dry:
        used = sorted({n["tech"] for n in NOTES}); missing = sorted(set(PART) - set(used))
        print("duration", round(end, 1), "s, notes", len(NOTES), "techniques", len(used), "missing", missing); return
    os.makedirs(out, exist_ok=True)
    e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]
    cap = e.call({"cmd": "capture.start", "path": out, "tokens": TOKENS, "master": True}); start = cap["startPosition"]
    now = e.call({"cmd": "engine.status"})["anchor"]["position"]; T0 = now + int(2.0 * sr)
    e.call({"cmd": "performer.init", "name": PERF})
    ev = []; A = lambda s: T0 + int(round(s * sr))
    def cc(s, part, k, v): ev.append({"at": A(s), "type": "cc", "channel": 1, "controller": k, "value": int(max(0, min(127, round(v)))), "part": part})
    state = {1: -1}; toggle = [0]
    cc(0.0, MOD, 11, 40); cc(0.0, MOD, 1, 0)        # the Samplemodeling script does not play before it has received CC11
    for n in NOTES:
        t, p, dur, tech = n["t"], n["p"], n["dur"], n["tech"]; part = PART[tech]; mod = part == MOD; step = 0.02
        if mod:
            v = int(round(lane(n["vib"], 0.0)))
            if v != state[1]: cc(t - 0.05, MOD, 1, v); state[1] = v
        w0 = lane(n["d"], 0.0); toggle[0] ^= 1
        cc(t - 0.04, part, 11 if mod else 1, w0 + (1 if toggle[0] and w0 < 127 else -1))   # a repeat of the previous value is ignored by the scripts
        ev.append({"at": A(t), "type": "noteOn", "note": int(p), "velocity": int(n["vel"]), "technique": tech})
        ev.append({"at": A(t + dur), "type": "noteOff", "note": int(p)})
        for i in range(int(dur / step) + 1):
            fr = min(1.0, i * step / dur); ts = t + max(0.03, i * step)
            cc(ts, part, 11 if mod else 1, lane(n["d"], fr))
            if mod and not isinstance(n["vib"], (int, float)):
                v = int(round(lane(n["vib"], fr)))
                if v != state[1]: cc(ts, MOD, 1, v); state[1] = v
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
