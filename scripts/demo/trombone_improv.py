#!/usr/bin/env python3
"""trombone_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised trombone piece through trombone_1 (model V_Tbn_1 + IRCAM parts),
all IRCAM techniques, trombone-style writing (a broad chorale line, pedal tones (IRCAM), slide glissandi, mutes from the IRCAM Extended part).
Machinery: brass_play.py. IRCAM levels carry the trims of performers/trombone_1.performer.json. Ranges: docs/TROMBONE_HANDOFF.md (scan 2026-12-05)."""
from brass_play import *
setup("trombone")

def piece():
    t = 1.0
    M(t, "1 Chorale: broad long tones (model)")
    for p, dur, d in ((53, 1.6, mf), (55, 1.6, mf), (58, 2.4, f_), (57, 1.2, mf), (53, 3.0, mp)):
        N(t, p, dur + .04, "Leg", [(0, d - 10), (.4, d), (1, d - 12)], vel=60); t += dur
    t += .6; t = N(t, 46, 5.0, d=[(0, pp), (.55, f_), (1, p_)], vel=50) + 1.0
    M(t, "2 Lyrical melody in the tenor register, light vibrato (model)")
    ly = [(58, .6), (62, .6), (65, 1.5), (63, .5), (62, .5), (67, 2.0), (65, .5), (63, .5), (62, .5), (60, 1.4), (58, .6), (57, .6), (58, 2.8)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur in ly:
        fr = (acc + dur / 2) / tot; base = p_ + 38 * np.sin(np.pi * min(1, fr * 1.05)) ** 1.1 + 6
        N(tt, p, dur + .04, "Leg", [(0, base), (1, base + (6 if fr < .45 else -10))], vel=60, vib=[(0, 0), (.4, 25), (1, 40)] if dur > 1 else 0); tt += dur; acc += dur
    t = tt + 1.0
    M(t, "3 Marcato low notes, an arpeggio to the top, low E al niente (model)")
    for p in (41, 46, 41, 48, 46, 41): t = N(t, p, .45, d=f_, vel=110, cc17=110) + .15
    for i, p in enumerate([46, 50, 53, 58, 62, 65, 70, 72]): N(t + i * .13, p, .12, "Ord", mf + (ff - mf) * i / 7, vel=90, cc17=90)
    t += 8 * .13; t = N(t, 74, 2.2, d=[(0, ff), (.5, f_), (1, mf)], vel=100) + .5
    t = N(t, 40, 4.0, d=[(0, p_), (.5, f_), (1, pp)], vel=60) + 1.0
    M(t, "4 Staccato, sforzando, fortepiano (IRCAM Classical), fluttertongue (model)")
    for i, (p, d) in enumerate([(53, f_), (53, mf), (58, f_), (53, mp), (62, ff), (57, mf), (46, f_), (41, f_), (50, mf), (53, f_), (60, mp), (65, f_)]): N(t + i * .26, p, .16, "Stac", d)
    t += 12 * .26 + .4
    t = N(t, 50, 1.8, "sfz", ff) + .3; t = N(t, 57, 2.6, "sfp", f_) + .3; t = N(t, 45, 2.6, "sfp", f_) + .3
    t = N(t, 53, 2.8, "Flz", d=[(0, p_), (1, f_)], vel=50, cc15=110) + .8
    M(t, "5 Mutes: straight, harmon, wah-wah, cup, each also with fluttertongue (IRCAM Extended)")
    for tech, p in (("SordStraight", 55), ("SordStraight_Flz", 57), ("SordHarmon", 60), ("SordHarmon_Flz", 58), ("SordWahOpen", 55), ("SordWahClosed", 55),
                    ("SordWahOpen_Flz", 57), ("SordWahClosed_Flz", 57), ("SordWahClosedToOpen", 53), ("SordWahOpenToClosed", 53), ("SordCup", 52), ("SordCup_Flz", 55)):
        t = N(t, p, 2.0, tech, [(0, p_), (.5, mf), (1, mp)]) + .25
    t += .5
    M(t, "6 Cuivre, without mouthpiece, pedal tones, slap (IRCAM Extended)")
    t = N(t, 55, 2.4, "Cuivre", [(0, mf), (.5, ff), (1, f_)]) + .3; t = N(t, 65, 2.4, "NoMouthpiece", mf) + .3
    t = N(t, 38, 3.0, "PedTone", mf) + .3
    for i, p in enumerate((34, 38, 41, 46)): N(t + i * .45, p, .3, "SlapP", f_)
    t += 4 * .45 + .8
    M(t, "7 Transitions: to fluttertongue and to cuivre and back, cresc, swell, dim, slide glissando, chromatic scale (IRCAM)")
    t = N(t, 53, 2.6, "OrdT", mf) + .3
    for tech, p in (("OrdToFlz", 55), ("FlzToOrd", 55), ("OrdToCuivre", 53), ("CuivreToOrd", 53), ("cresc", 50), ("swell", 57), ("dim", 53), ("Gliss", 50)):
        t = N(t, p, 2.8, tech, mf) + .3
    t = N(t, 52, 3.0, "ChromScale", mf) + 1.0
    M(t, "8 Coda: the chorale softly, a low E al niente (model)")
    for p, dur in ((53, 1.4), (55, 1.4), (58, 2.6)): N(t, p, dur + .04, "Leg", [(0, mp - 8), (.4, mp), (1, p_)], vel=55); t += dur
    t += .3; t = N(t, 40, 7.0, d=[(0, p_), (.3, mp), (1, 3)], vel=40) + 3.0
    return t

if __name__ == "__main__": run(piece)
