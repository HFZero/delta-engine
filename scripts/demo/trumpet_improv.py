#!/usr/bin/env python3
"""trumpet_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised trumpet piece through trumpet_1 (model V_Tpt_1 + IRCAM parts),
all IRCAM techniques, trumpet-style writing (a fanfare, a lyrical cantabile, tonguing runs, a high climax; mutes from the IRCAM Extended part).
Machinery: brass_play.py. IRCAM levels carry the trims of performers/trumpet_1.performer.json. Ranges: docs/TRUMPET_HANDOFF.md (scan 2026-12-05)."""
from brass_play import *
setup("trumpet")

def piece():
    t = 1.0
    M(t, "1 Fanfare: triads and repeated notes (model)")
    for p, dur, d in ((60, .3, f_), (64, .3, f_), (67, .3, f_), (72, 1.4, ff), (67, .25, f_), (67, .25, f_), (72, .25, f_), (76, 2.0, ff)):
        N(t, p, dur * .9, "Ord", [(0, d), (1, d - 8)], vel=100, cc17=100); t += dur
    t += .6; t = N(t, 67, 4.5, d=[(0, pp), (.55, f_), (1, p_)], vel=50) + 1.0
    M(t, "2 Cantabile with a light vibrato (model)")
    ly = [(64, .6), (67, .6), (72, 1.5), (71, .5), (69, .5), (74, 2.0), (72, .5), (71, .5), (69, .5), (67, 1.4), (65, .6), (64, .6), (60, 2.8)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur in ly:
        fr = (acc + dur / 2) / tot; base = p_ + 38 * np.sin(np.pi * min(1, fr * 1.05)) ** 1.1 + 6
        N(tt, p, dur + .04, "Leg", [(0, base), (1, base + (6 if fr < .45 else -10))], vel=60, vib=[(0, 0), (.4, 30), (1, 45)] if dur > 1 else 0); tt += dur; acc += dur
    t = tt + 1.0
    M(t, "3 Tonguing runs, a climb to high C, low register (model)")
    r = [60, 62, 64, 65, 67, 69, 71, 72, 74, 72, 71, 69, 67, 69, 71, 72, 74, 76, 77, 79]
    for i, p in enumerate(r): N(t + i * .1, p, .09, "Ord", mp + (f_ - mp) * i / 19, vel=[100, 60][i % 2], cc17=[100, 50][i % 2])
    t += len(r) * .1; t = N(t, 84, 2.2, d=[(0, ff), (.5, f_), (1, mf)], vel=110, cc17=110) + .5
    t = N(t, 55, 3.0, d=[(0, p_), (.5, mf), (1, pp)], vel=50) + 1.0
    M(t, "4 Staccato, sforzando, fortepiano, trills (IRCAM Classical), fluttertongue (model)")
    for i, (p, d) in enumerate([(67, f_), (67, mf), (72, f_), (67, mp), (76, ff), (71, mf), (64, f_), (60, f_), (65, mf), (69, f_), (72, mp), (77, f_)]): N(t + i * .22, p, .14, "Stac", d)
    t += 12 * .22 + .4
    t = N(t, 64, 1.8, "sfz", ff) + .3; t = N(t, 69, 2.6, "sfp", f_) + .3; t = N(t, 72, 2.4, "Trill", mf) + .3; t = N(t, 67, 2.4, "TrillMaj2", mf) + .3
    t = N(t, 65, 2.8, "Flz", d=[(0, p_), (1, f_)], vel=50, cc15=110) + .8
    M(t, "5 Mutes: straight, harmon, wah-wah, cup, each also with fluttertongue (IRCAM Extended)")
    for tech, p in (("SordStraight", 67), ("SordStraight_Flz", 69), ("SordHarmon", 72), ("SordHarmon_Flz", 71), ("SordWahOpen", 67), ("SordWahClosed", 67),
                    ("SordWahOpen_Flz", 69), ("SordWahClosedToOpen", 64), ("SordWahOpenToClosed", 64), ("SordCup", 65), ("SordCup_Flz", 67)):
        t = N(t, p, 2.0, tech, [(0, p_), (.5, mf), (1, mp)]) + .25
    t += .5
    M(t, "6 Cuivre, pedal tones, slap, vocalize on harmonics, increasing intervals (IRCAM Extended)")
    t = N(t, 67, 2.4, "Cuivre", [(0, mf), (.5, ff), (1, f_)]) + .3
    t = N(t, 48, 2.6, "PedTone", mf) + .3
    for i, p in enumerate((60, 64, 67, 72)): N(t + i * .45, p, .3, "SlapP", f_)
    t += 4 * .45 + .3; t = N(t, 64, 3.0, "VocalHarm", mf) + .3; t = N(t, 60, 3.0, "IncrIntervals", mf) + .8
    M(t, "7 Transitions: to fluttertongue and to cuivre and back, cresc, swell, dim, glissandi (IRCAM Transitions)")
    t = N(t, 67, 2.6, "OrdT", mf) + .3
    for tech, p in (("OrdToFlz", 69), ("FlzToOrd", 69), ("OrdToCuivre", 67), ("CuivreToOrd", 67), ("cresc", 64), ("swell", 72), ("dim", 67),
                    ("GlissHalfValve", 67), ("GlissEmb", 69), ("GlissHarm", 64)): t = N(t, p, 2.8, tech, mf) + .3
    t += .7
    M(t, "8 Coda: the fanfare softly, a held high tone al niente (model)")
    for p, dur in ((60, .4), (64, .4), (67, .4), (72, 2.4)): N(t, p, dur * .95, "Ord", [(0, mp), (1, mp - 8)], vel=60); t += dur
    t += .3; t = N(t, 76, 6.0, d=[(0, p_), (.3, mp), (1, 3)], vel=40, vib=[(0, 0), (.4, 25), (1, 35)]) + 3.0
    return t

if __name__ == "__main__": run(piece)
