#!/usr/bin/env python3
"""asax_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised alto saxophone piece through asax_1 (model V_ASax_1 + IRCAM parts),
all IRCAM techniques, saxophone-style writing (a lyrical ballad line with vibrato, bebop-like runs, low honks, growl-free classical colours).
Machinery: brass_play.py. IRCAM levels carry the trims of performers/asax_1.performer.json. Ranges: docs/ASAX_HANDOFF.md (scan 2026-12-05)."""
from brass_play import *
setup("asax")

def piece():
    t = 1.0
    M(t, "1 Ballad: long tones with vibrato, dal niente (model)")
    t = N(t, 61, 5.0, d=[(0, 6), (.5, mf), (1, p_)], vel=45, vib=[(0, 0), (.4, 45), (1, 60)]) + .4
    ly = [(64, .6), (66, .6), (68, 1.5), (66, .5), (64, .5), (71, 2.0), (69, .5), (68, .5), (66, .5), (64, 1.4), (61, .6), (59, .6), (61, 2.8)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur in ly:
        fr = (acc + dur / 2) / tot; base = p_ + 38 * np.sin(np.pi * min(1, fr * 1.05)) ** 1.1 + 6
        N(tt, p, dur + .04, "Leg", [(0, base), (1, base + (6 if fr < .45 else -10))], vel=60, vib=[(0, 0), (.35, 40), (1, 60)] if dur > 1 else 0); tt += dur; acc += dur
    t = tt + 1.0
    M(t, "2 Runs over the whole range, low honks, a high tone (model)")
    r = [61, 64, 68, 71, 73, 71, 68, 64, 66, 69, 73, 76, 78, 76, 73, 69, 71, 73, 76, 80]
    for i, p in enumerate(r): N(t + i * .09, p, .085, "Leg", mp + (f_ - mp) * i / 19, vel=[90, 60][i % 2], cc17=[90, 50][i % 2])
    t += len(r) * .09; t = N(t, 80, 2.0, d=[(0, f_), (1, mp)], vel=90, vib=[(0, 0), (.4, 50), (1, 60)]) + .5
    for p in (49, 52, 49, 54): t = N(t, p, .5, d=f_, vel=110, cc17=110) + .15
    t = N(t, 49, 3.0, d=[(0, ff), (.4, mf), (1, pp)], vel=100) + 1.0
    M(t, "3 Staccato, fortepiano, trills (IRCAM Classical), fluttertongue (model)")
    for i, (p, d) in enumerate([(61, f_), (64, mf), (68, f_), (64, mp), (71, ff), (66, mf), (59, f_), (56, f_), (61, mf), (64, f_), (68, mp), (73, f_)]): N(t + i * .24, p, .15, "Stac", d)
    t += 12 * .24 + .4
    t = N(t, 64, 2.6, "sfp", f_) + .3; t = N(t, 57, 2.6, "sfp", f_) + .3
    t = N(t, 68, 2.4, "Trill", mf) + .3; t = N(t, 64, 2.4, "TrillMaj2", mp) + .3
    t = N(t, 61, 2.8, "Flz", d=[(0, p_), (1, f_)], vel=50, cc15=110) + .8
    M(t, "4 Extended I: double tonguing, quartertones, discoloured and harmonic fingering, slaps, bell movements (IRCAM Extended)")
    for i in range(8): N(t + i * .12, 64, .1, "DblT", mf)
    t += 8 * .12 + .3
    for p in (62, 66, 69): t = N(t, p, 1.8, "QtrTone", mp) + .2
    for p in (52, 56): t = N(t, p, 2.2, "AltF", mf) + .2
    t = N(t, 76, 2.2, "NH", mp) + .3
    for tech in ("SlapP", "SlapU", "SlapExpl", "SlapP"): t = N(t, 57, .35, tech, f_) + .25
    t = N(t, 66, 2.6, "BellDnUp", mf) + .3; t = N(t, 66, 2.6, "BellLR", mf) + .5
    M(t, "5 Extended II: bisbigliando, play and sing, multiphonics, backwards, key clicks, aeolian, blowing without reed, kiss, harmonics glissando (IRCAM)")
    t = N(t, 68, 2.6, "Bisbig", mp) + .3
    for tech, p in (("PlaySing", 55), ("PlaySingM2Up", 59), ("PlaySingGliss", 61)): t = N(t, p, 2.4, tech, mf) + .3
    t = N(t, 59, 3.0, "Mphon", [(0, p_), (.6, mf), (1, p_)]) + .3; t = N(t, 64, 2.4, "Backwards", mf) + .3
    for i, p in enumerate((61, 64, 68, 70, 66)): N(t + i * .3, p, .2, "KeyC", mf)
    t += 1.8; t = N(t, 61, 2.4, "AeolTone", mp) + .3; t = N(t, 66, 2.0, "BlowNoReed", mf) + .3
    for p in (64, 69): t = N(t, p, .6, "Kiss", mf) + .3
    t = N(t, 61, 3.0, "HarmGliss", mf) + .8
    M(t, "6 Transitions: to fluttertongue and back, cresc, swell, dim, glissandi, chromatic scale (IRCAM Transitions)")
    t = N(t, 64, 2.6, "OrdT", mf) + .3
    for tech, p in (("OrdToFlz", 66), ("FlzToOrd", 66), ("cresc", 61), ("swell", 68), ("dim", 64), ("GlissSlow", 61), ("GlissMed", 64), ("GlissFast", 66)): t = N(t, p, 2.8, tech, mf) + .3
    t = N(t, 61, 3.0, "ChromScale", mf) + 1.0
    M(t, "7 Coda: the ballad line again, a low Db al niente (model)")
    for p, dur in ((64, .6), (66, .6), (68, 2.4)): N(t, p, dur + .03, "Leg", [(0, mp), (1, mp - 8)], vel=55, vib=[(0, 0), (.4, 40), (1, 55)] if dur > 1 else 0); t += dur
    t += .3; t = N(t, 49, 7.0, d=[(0, p_), (.3, mp), (1, 3)], vel=40) + 3.0
    return t

if __name__ == "__main__": run(piece)
