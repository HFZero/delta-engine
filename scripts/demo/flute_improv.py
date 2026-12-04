#!/usr/bin/env python3
"""flute_improv.py <socket> <outdir> [--dry-run]: improvised flute piece through the flute performer (model V_Fl_1 + IRCAM parts), all
IRCAM techniques and transitions, flautist-style dynamics/vibrato. Writes outdir/<part>.wav, master.wav (acoustics, if enabled), index.json.
Level plan: IRCAM parts carry a global trim (performer definition, -12 dB) so the model on its close mic only (CC109) can follow the IRCAM level per
note (scripts/timbre/rule.py tables, no mic mix, no EQ). Dynamics are sent as raw part CCs: model CC11 (wind from the table), IRCAM CC1."""
import json, os, sys, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE + "/../timbre")
from lib import Engine, V_BASE
DATA = HERE + "/../timbre/data"; L = json.load(open(f"{DATA}/level3.json")); DYN = L["dyn"]; G = -12.0
PART = {}
for t in ("Ord", "Leg", "Flz"): PART[t] = "V_Fl_1"
for t in ("Stac", "sfz", "sfp", "Trill", "TrillMaj", "Pizz"): PART[t] = "IR_Fl_Cls"
for t in ("AeolTone", "KeyC", "TongueRam", "NH", "AltF", "PlaySing", "AeolOrd", "QTone", "SingUni", "Mphon", "Jet"): PART[t] = "IR_Fl_Ext"
for t in ("cresc", "swell", "dim", "OrdAeol", "AeolToOrd", "OrdFlz", "FlzOrd", "Chrom"): PART[t] = "IR_Fl_Trns"
pp, p_, mp, mf, f_, ff = 30, 42, 56, 72, 90, 105     # IRCAM CC1 values of the dynamic marks (rule.py DYN = 30..105)
def target(p, d):
    """IRCAM-matching level (dB, dry mono) of the model at pitch p for IRCAM dynamic d, less the global IRCAM trim G"""
    c = L["curves"][str(min(84, max(60, int(round(p)))))]; cfg = c["cfg"]; w, lv = c["winds"], c["levels_" + cfg]
    tl = [float(np.interp(x, w, lv)) for x in L["table"][str(min(84, max(60, int(round(p)))))]]
    if d < DYN[0]: return tl[0] + 0.5 * (d - DYN[0]) + G
    return float(np.interp(min(d, DYN[-1]), DYN, tl)) + G
def wind(p, d):
    c = L["curves"][str(min(84, max(60, int(round(p)))))]
    return int(round(float(np.interp(target(p, d), c["levels_mix"], c["winds"]))))
def lane(spec, fr):
    if isinstance(spec, (int, float)): return float(spec)
    xs, ys = zip(*spec); return float(np.interp(fr, xs, ys))
NOTES = []; MARKS = []
def M(t, label): MARKS.append((round(t, 2), label))
def N(t, p, dur, tech="Ord", d=mf, vel=64, vib=0, **mod):
    """t s, pitch, dur s, technique, d = number or [(frac, d)] (IRCAM CC1 scale), vib = model vibrato amount CC1 (number or [(frac, v)]), mod: model CCs (cc17=, cc22=, cc20=, ...) number or [(frac, v)]"""
    NOTES.append(dict(t=t, p=p, dur=dur, tech=tech, d=d, vel=vel, vib=vib, mod={int(k[2:]): v for k, v in mod.items()}))
    return t + dur
def vibr(dur, depth, delay=0.35, rise=0.8):
    """flautist's vibrato: none at the attack, rises after `delay` s to `depth`, fades near the end"""
    a, b = min(0.9, delay / dur), min(0.95, (delay + rise) / dur); return [(0, 0), (a, 0), (b, depth), (max(b + .01, 1 - .12), depth * .8), (1, depth * .5)]

def piece():
    t = 1.0
    M(t, "1 Oddech: pp z szumem, cresc z szumem, dim w szum (flet modelowany)")
    # ---------- 1. breath: pp with a lot of air noise, then cresc with noise, then dim into the noise
    t = N(t, 67, 7.0, d=[(0, 24), (.5, 34), (1, 26)], vel=22, vib=[(0, 0), (.6, 0), (.9, 18), (1, 0)], cc20=127, cc22=127, cc21=60, cc17=20) + 0.6
    t = N(t, 69, 6.5, d=[(0, 28), (.35, 45), (1, 102)], vel=28, vib=[(0, 0), (.4, 0), (.7, 45), (1, 70)], cc22=[(0, 70), (1, 127)], cc20=[(0, 90), (1, 127)], cc17=30) + 0.2
    t = N(t, 76, 6.5, d=[(0, 100), (.4, 72), (1, 24)], vel=90, vib=[(0, 70), (.5, 40), (1, 0)], cc22=[(0, 100), (1, 127)], cc20=[(0, 100), (1, 127)]) + 1.2
    M(t, "2 Aeolian / whisper i przejścia aeolian (IRCAM)")
    # ---------- 2. aeolian / whisper tones and the aeolian transitions
    t = N(t, 74, 2.2, "AeolTone", p_) + 0.2
    t = N(t, 78, 2.4, "AeolTone", [(0, mp), (.5, mf), (1, p_)]) + 0.2
    t = N(t, 71, 3.0, "AeolOrd", mp) + 0.3
    t = N(t, 72, 3.0, "OrdAeol", mp) + 0.3
    t = N(t, 76, 3.0, "AeolToOrd", mp) + 0.2
    t = N(t, 75, 4.5, d=[(0, 30), (.7, 70), (1, 54)], vel=40, vib=vibr(4.5, 50, .6, 1.0), cc17=40) + 1.0
    M(t, "3 Pasaże, szybkie nuty, różne ataki, linia legato (model)")
    # ---------- 3. arpeggios and fast notes (model), cresc / dim, different attacks
    pitches = [60, 63, 67, 70, 74, 77, 81, 84]
    for i, p in enumerate(pitches): N(t + i * .12, p, .11, d=pp + (f_ - pp) * i / 7, vel=64, cc17=64)
    t += 8 * .12; t = N(t, 84, 2.2, d=[(0, f_), (1, p_)], vel=90, vib=vibr(2.2, 65, .3, .5)) + .4
    pat = [84, 81, 77, 74, 70, 67, 63, 60, 62, 65, 69, 72, 76, 79, 82]
    for i, p in enumerate(pat): N(t + i * .09, p, .085, d=f_ - (f_ - mp) * i / 14, vel=100, cc17=100, cc24=100)
    t += len(pat) * .09; t = N(t, 59.0 + 3, 1.5, d=[(0, mp), (1, pp)], vel=64, vib=vibr(1.5, 45)) + .6
    r = [72, 76, 79, 76, 72, 76, 79, 84, 79, 76, 72, 67, 72, 76, 79, 84, 88, 84, 79, 76]       # ricochet: alternating tongued
    for i, p in enumerate(r): N(t + i * .075, p, .07, d=mp + (ff - mp) * (i / 19) ** 1.5, vel=[110, 50][i % 2], cc17=[110, 40][i % 2], cc23=[110, 30][i % 2])
    t += len(r) * .075; t = N(t, 88, 2.0, d=[(0, ff), (.6, f_), (1, mp)], vel=110, cc17=120, vib=vibr(2.0, 75, .25, .4)) + 1.0
    # lyrical legato line, flautist's shaping (crescendo to the peak, dim at the end, vibrato on the long notes)
    ly = [(67, .5, .95), (71, .5, .95), (74, .5, .95), (79, 1.3, 1.0), (76, .5, .95), (74, .5, .95), (71, .5, .95), (72, 1.0, 1.0), (69, .5, .95), (67, 2.6, 1.0)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur, ov in ly:
        fr = (acc + dur / 2) / tot; dd = [(0, pp + 52 * np.sin(np.pi * min(1, fr * 1.1)) ** 1.2 + 6)] ; dd = [(0, dd[0][1]), (1, dd[0][1] + (8 if fr < .45 else -10))]
        N(tt, p, dur * ov + 0.04, "Leg", dd, vel=64, vib=vibr(dur, 25 + 40 * np.sin(np.pi * fr), .3, .5) if dur > .9 else 0); tt += dur; acc += dur
    t = tt + 1.2
    M(t, "4 Staccato, sforzando, fortepiano, pizzicato (IRCAM)")
    # ---------- 4. staccato, sforzando, fortepiano, tongue pizzicato
    for i, (p, d) in enumerate([(72, f_), (72, mf), (76, f_), (72, mp), (79, ff), (74, mf), (72, p_)]): N(t + i * .32, p, .18, "Stac", d)
    t += 7 * .32 + .4
    t = N(t, 67, 1.8, "sfz", ff) + .3; t = N(t, 74, 2.6, "sfp", f_) + .3; t = N(t, 79, 1.5, "sfz", f_) + .4
    for i, p in enumerate([72, 79, 76, 84, 79, 72]): N(t + i * .25, p, .12, "Pizz", mf)
    t += 6 * .25 + 1.0
    M(t, "5 Tryle, frullato (model) i przejścia frullato (IRCAM)")
    # ---------- 5. trills, frullato (model + transitions)
    t = N(t, 79, 2.4, "Trill", mf) + .3; t = N(t, 76, 2.4, "TrillMaj", mp) + .5
    t = N(t, 67, 3.2, "Flz", d=[(0, p_), (1, f_)], vel=50, cc17=50) + .3
    t = N(t, 84, 2.6, "Flz", d=[(0, mp), (.5, f_), (1, p_)], vel=64) + .3
    t = N(t, 74, 3.0, "OrdFlz", mf) + .2; t = N(t, 79, 3.0, "FlzOrd", mf) + .8
    M(t, "6 Techniki rozszerzone: flażolety, alt. palcowania, play & sing, multiphonics, jet whistle, ćwierćtony")
    # ---------- 6. extended techniques
    t = N(t, 67, 2.4, "NH", mp) + .2; t = N(t, 72, 2.4, "NH", mf) + .2; t = N(t, 65, 2.4, "AltF", mp) + .2; t = N(t, 70, 2.4, "AltF", mf) + .4
    t = N(t, 60, 2.4, "PlaySing", mp) + .2; t = N(t, 64, 2.4, "PlaySing", mf) + .2; t = N(t, 62, 2.6, "SingUni", mp) + .2; t = N(t, 67, 2.6, "SingUni", mf) + .5
    for p, d in ((66, mf), (72, mp), (77, mf)): t = N(t, p, 2.5, "Mphon", d) + .3
    for p, d in ((69, mp), (76, mf)): t = N(t, p, 1.8, "Jet", d) + .3
    for p in (62, 69, 75): t = N(t, p, 2.2, "QTone", mp) + .2
    t += .4
    M(t, "6b Tongue ram, key clicks")
    for i, p in enumerate([67, 67, 74, 67, 72, 67, 79, 67]): N(t + i * .3, p, .2, "TongueRam", mf)
    t += 8 * .3 + .6
    # key clicks: a rhythmic run, pp to mf with swells (CC1 only: IRCAM ignores velocity here)
    kc = [72, 74, 76, 72, 79, 76, 74, 72, 76, 79, 81, 79, 76, 74, 72, 67]
    for i, p in enumerate(kc): N(t + i * .17, p, .1, "KeyC", pp + (mf - pp) * np.sin(np.pi * i / 15) ** 1.3 + 4)
    t += len(kc) * .17 + 1.0
    M(t, "7 Przejścia: cresc, swell, dim, chromatic scale (IRCAM)")
    # ---------- 7. transitions bank: cresc, swell, dim, chromatic scale
    t = N(t, 74, 3.2, "cresc", mf) + .3; t = N(t, 76, 4.2, "swell", mf) + .3; t = N(t, 72, 3.2, "dim", mf) + .4; t = N(t, 67, 3.5, "Chrom", mf) + 1.0
    M(t, "8 Koda: cresc z szumem, rozpuszczenie w aeolian")
    # ---------- 8. coda: modelled flute with noise cresc, a high held tone dissolving into aeolian
    t = N(t, 72, 7.0, d=[(0, 26), (.5, 60), (.85, 100), (1, 34)], vel=30, vib=[(0, 0), (.45, 0), (.75, 60), (1, 20)], cc22=[(0, 60), (.8, 127), (1, 127)], cc20=[(0, 70), (1, 127)], cc17=20) + .2
    t = N(t, 79, 3.5, "AeolTone", [(0, mp), (1, pp)]) + .3
    t = N(t, 67, 5.0, "AeolTone", [(0, p_), (1, 22)]) + 3.0
    return t

def main():
    sock, out = sys.argv[1:3]; dry = "--dry-run" in sys.argv
    end = piece(); NOTES.sort(key=lambda n: n["t"])
    if "--only" in sys.argv:     # render only the modelled flute or only the IRCAM parts (for the wet EQ variants: wet = wet_model + EQ(wet_ircam))
        only = sys.argv[sys.argv.index("--only") + 1]; NOTES[:] = [n for n in NOTES if (PART[n["tech"]] == "V_Fl_1") == (only == "mod")]
    if dry: print("duration", round(end, 1), "s, notes", len(NOTES)); return
    os.makedirs(out, exist_ok=True)
    e = Engine(sock); sr = e.call({"cmd": "engine.status"})["sampleRate"]; tokens = ["V_Fl_1", "IR_Fl_Cls", "IR_Fl_Ext", "IR_Fl_Trns"]
    cap = e.call({"cmd": "capture.start", "path": out, "tokens": tokens, "master": True}); start = cap["startPosition"]
    now = e.call({"cmd": "engine.status"})["anchor"]["position"]; T0 = now + int(2.0 * sr)
    e.call({"cmd": "performer.init", "name": "flute_demo"})
    ev = []; A = lambda s: T0 + int(round(s * sr))
    def cc(s, part, k, v): ev.append({"at": A(s), "type": "cc", "channel": 1, "controller": k, "value": int(max(0, min(127, round(v)))), "part": part})
    state = dict(V_BASE); toggle = [0]
    for k, v in V_BASE.items(): cc(0.0, "V_Fl_1", k, v)
    for n in NOTES:
        t, p, dur, tech = n["t"], n["p"], n["dur"], n["tech"]; part = PART[tech]; mod = part == "V_Fl_1"; step = 0.02
        if mod:
            want = dict(V_BASE); want[1] = 0
            for k in n["mod"]: want[k] = lane(n["mod"][k], 0.0)
            want[1] = lane(n["vib"], 0.0)
            for k, v in want.items():
                if k not in (11,) and int(round(v)) != state.get(k): cc(t - 0.06, "V_Fl_1", k, v); state[k] = int(round(v))
        w0 = lane(n["d"], 0.0)
        pre = wind(p, w0) if mod else w0; toggle[0] ^= 1
        cc(t - 0.04, part, 11 if mod else 1, pre + (1 if toggle[0] and pre < 127 else -1))      # a repeat of the previous value is ignored by the script
        ev.append({"at": A(t), "type": "noteOn", "note": int(p), "velocity": int(n["vel"]), "technique": tech})
        ev.append({"at": A(t + dur), "type": "noteOff", "note": int(p)})
        for i in range(int(dur / step) + 1):
            fr = min(1.0, i * step / dur); d = lane(n["d"], fr); ts = t + max(0.03, i * step)
            cc(ts, part, 11 if mod else 1, wind(p, d) if mod else d)
            if mod:
                for k in n["mod"]:
                    v = int(round(lane(n["mod"][k], fr)))
                    if v != state.get(k): cc(ts, "V_Fl_1", k, v); state[k] = v
                if not isinstance(n["vib"], (int, float)) or n["vib"] != state.get(1):
                    v = int(round(lane(n["vib"], fr)))
                    if v != state.get(1): cc(ts, "V_Fl_1", 1, v); state[1] = v
    ev.sort(key=lambda x: (x["at"], 0 if x["type"] == "cc" else 1 if x["type"] == "noteOff" else 2))
    warn = []; routed = []; i = 0; end_s = int(T0 + (end + 2.5) * sr)
    while i < len(ev) or e.call({"cmd": "engine.status"})["anchor"]["position"] < end_s:
        pos = e.call({"cmd": "engine.status"})["anchor"]["position"]; j = i      # the engine FIFO holds 8192 events: feed 20 s ahead
        while j < len(ev) and j - i < 600 and ev[j]["at"] < pos + 20 * sr: j += 1
        if j > i:
            r = e.call({"cmd": "performer.events.schedule", "name": "flute_demo", "events": ev[i:j]}); warn += r.get("warnings", []) + r.get("errors", []); routed += r.get("routed", []); i = j
        else: time.sleep(1)
    print("events", len(ev), "warnings", len(warn), warn[:5]); fb = [x for x in routed if x.get("fallback") or x.get("dropped")]; print("fallback/dropped notes:", fb[:6], flush=True)
    st = e.call({"cmd": "capture.stop"})
    idx = [dict(t=n["t"], p=n["p"], dur=n["dur"], tech=n["tech"], part=PART[n["tech"]], on=T0 + int(n["t"] * sr) - start) for n in NOTES]
    json.dump({"marks": MARKS, "sr": sr, "t0": T0 - start, "dropped": st["droppedFrames"], "notes": idx, "duration": end}, open(f"{out}/index.json", "w"))
    print("rendered", round(end, 1), "s, dropped", st["droppedFrames"], "->", out)
if __name__ == "__main__": main()
