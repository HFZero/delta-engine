#!/usr/bin/env python3
"""horn_improv.py <socket> <outdir> [--dry-run] [--only mod|ircam]: improvised horn piece through the horn performer horn_1 (model V_Hn_1 + IRCAM
parts), all IRCAM techniques, horn-style writing (calls in fourths and fifths, a broad singing legato, low pedal tones, lip slurs over the harmonic
series, no vibrato as horn players play). Machinery: brass_play.py. IRCAM levels carry the trims of performers/horn_1.performer.json.
Ranges of the IRCAM techniques: docs/HORN_HANDOFF.md (scan 2026-12-05)."""
from brass_play import *
setup("horn")

def piece():
    t = 1.0
    M(t, "1 Horn call: fourths and fifths, long tones (model)")
    for p, dur, d in ((53, .45, mf), (58, .45, mf), (62, 1.6, f_), (60, .35, mf), (58, .35, mf), (65, 2.4, f_)):
        N(t, p, dur + .03, "Leg", [(0, d), (1, d - 6)], vel=90, cc17=90); t += dur
    t += .6
    t = N(t, 46, 5.0, d=[(0, pp), (.55, f_), (1, p_)], vel=50) + .4
    t = N(t, 53, 5.5, d=[(0, 6), (.45, mf), (.75, f_), (1, 6)], vel=40) + 1.0
    M(t, "2 Singing legato melody in the middle register (model)")
    ly = [(53, .7), (57, .7), (60, 1.6), (58, .5), (57, .5), (62, 2.0), (60, .5), (58, .5), (57, .5), (55, 1.3), (53, .7), (52, .7), (53, 2.8)]
    tt = t; tot = sum(x[1] for x in ly); acc = 0.0
    for p, dur in ly:
        fr = (acc + dur / 2) / tot; base = p_ + 38 * np.sin(np.pi * min(1, fr * 1.05)) ** 1.1 + 6
        N(tt, p, dur + .04, "Leg", [(0, base), (1, base + (6 if fr < .45 else -10))], vel=60); tt += dur; acc += dur
    t = tt + 1.0
    M(t, "3 Lip slurs over the harmonic series, low pedal tones, a rip to the top (model)")
    for rep in range(2):
        for i, p in enumerate([41, 48, 53, 57, 60, 64, 65, 64, 60, 57, 53, 48]): N(t + i * .16, p, .15, "Leg", mf + 8 * np.sin(i / 11 * np.pi), vel=64)
        t += 12 * .16 + .4
    t = N(t, 36, 3.5, d=[(0, p_), (.5, f_), (1, mp)], vel=60, cc17=70) + .3
    t = N(t, 34, 3.5, d=[(0, mp), (.6, f_), (1, p_)], vel=60) + .5
    for i, p in enumerate([53, 55, 57, 58, 60, 62, 64, 65, 67, 69, 70]): N(t + i * .055, p, .055, "Leg", mf + (ff - mf) * i / 10, vel=80)
    t += 11 * .055; t = N(t, 72, 2.4, d=[(0, ff), (.5, f_), (1, mf)], vel=100, cc17=110) + 1.2
    M(t, "4 Staccato, sforzando, fortepiano, trills (IRCAM Classical), fluttertongue (model)")
    for i, (p, d) in enumerate([(53, f_), (53, mf), (58, f_), (53, mp), (62, ff), (57, mf), (48, f_), (46, f_), (50, mf), (53, f_), (60, mp), (65, f_)]): N(t + i * .26, p, .16, "Stac", d)
    t += 12 * .26 + .4
    t = N(t, 50, 1.8, "sfz", ff) + .3; t = N(t, 57, 2.6, "sfp", f_) + .3; t = N(t, 62, 1.6, "sfz", f_) + .3; t = N(t, 45, 2.6, "sfp", f_) + .6
    t = N(t, 60, 2.4, "Trill", mf) + .3; t = N(t, 62, 2.4, "TrillMaj2", mp) + .3; t = N(t, 67, 2.4, "TrillMaj2", mf) + .5
    t = N(t, 50, 2.8, "Flz", d=[(0, p_), (1, f_)], vel=50, cc15=110) + .3     # token Flz routes to the model (the earlier part wins a tie)
    t = N(t, 58, 2.6, "Flz", d=[(0, mp), (.5, f_), (1, p_)], vel=64, cc15=127) + .8
    M(t, "5 Mute, hand-stopped, cuivre, slap (IRCAM Extended)")
    for p, d in ((53, mp), (60, mf)): t = N(t, p, 2.6, "Sord", [(0, pp), (.5, d), (1, pp)]) + .3
    t = N(t, 57, 2.4, "Sord_Flz", mf) + .3
    for p, d in ((55, mf), (62, f_)): t = N(t, p, 2.4, "Stopped", [(0, p_), (.6, d), (1, mp)]) + .3
    t = N(t, 58, 2.4, "Stopped_Flz", f_) + .3
    for p, d in ((50, f_), (57, ff)): t = N(t, p, 2.4, "Cuivre", [(0, mf), (.5, d), (1, f_)]) + .3
    for i, p in enumerate((48, 53, 55, 60)): N(t + i * .45, p, .3, "SlapP", f_)
    t += 4 * .45 + .8
    M(t, "6 Transitions: to fluttertongue and back, to cuivre and back, open to stopped and back, chromatic scale (IRCAM Transitions)")
    t = N(t, 53, 3.0, "OrdT", [(0, p_), (.5, mf), (1, p_)]) + .3
    for tech, p in (("OrdToFlz", 57), ("FlzToOrd", 57), ("OrdToCuivre", 55), ("CuivreToOrd", 55), ("OpenToStopped", 60), ("StoppedToOpen", 60)): t = N(t, p, 2.8, tech, mf) + .3
    t = N(t, 53, 3.0, "ChromScale", mf) + 1.0
    M(t, "7 Coda: the call again, a soft high tone and a low pedal al niente (model)")
    for p, dur in ((53, .5), (58, .5), (65, 2.2)): N(t, p, dur + .03, "Leg", [(0, mp), (1, mp - 8)], vel=60); t += dur
    t += .4
    t = N(t, 67, 5.0, d=[(0, 4), (.5, mp), (.75, p_), (1, 8)], vel=35) + .3
    t = N(t, 41, 7.0, d=[(0, p_), (.3, mp), (1, 3)], vel=40) + 3.0
    return t

if __name__ == "__main__": run(piece)
