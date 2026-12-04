#!/usr/bin/env python3
"""clarinet_pitch_dyn.py <clarinet_scan.json> <out.json>: per-note level equalisation of the modelled clarinet (V_Cl_1) by its wind CC.
The model's level at equal CC11 varies strongly with pitch (scan 2026-12-04, CC 80: about -36 dB at D3 to -19 dB at D6; the register breaks are audible
as level steps). The engine has no per-note gain stage, so the equalisation is done the way a player does it: per pitch, CC11 is offset so the note
reaches the level of the model's median note at the asked CC. Levels are smoothed over neighbouring scanned pitches (3-point), inverted by
interpolation between CC 50 / 80 / 110 (extrapolated with the end slopes), the offset is limited to +-MAXOFF CC. Output: {"cc_offset": {pitch: {cc: offset}}}."""
import json, sys
import numpy as np
MAXOFF = 30
sc = json.load(open(sys.argv[1])); CCS = (50, 80, 110)
ps = sorted(int(p) for p in sc["ord"]["80"]["per_pitch"])
lev = np.array([[sc["ord"][str(c)]["per_pitch"][str(p)]["model"] for c in CCS] for p in ps])   # pitch x cc
sm = lev.copy()
for i in range(len(ps)): sm[i] = lev[max(0, i - 1):i + 2].mean(0)
ref = np.median(sm, 0)
def level(row, c):   # level at CC c from the 3 points, linear with end-slope extrapolation
    return float(np.interp(c, CCS, row)) if CCS[0] <= c <= CCS[-1] else float(row[0] + (row[1] - row[0]) / 30 * (c - 50)) if c < 50 else float(row[2] + (row[2] - row[1]) / 30 * (c - 110))
out = {}
for p in range(ps[0] - 2, ps[-1] + 3):
    row = np.array([np.interp(p, ps, sm[:, j]) for j in range(3)]); out[p] = {}
    for c in range(0, 128, 8):
        target = float(np.interp(c, CCS, ref)) if CCS[0] <= c <= CCS[-1] else level(ref, c)
        grid = np.arange(0, 128); lv = np.array([level(row, g) for g in grid]); best = int(grid[np.argmin(abs(lv - target))])
        out[p][c] = int(np.clip(best - c, -MAXOFF, MAXOFF))
json.dump({"ref_levels_db": dict(zip(map(str, CCS), ref.round(1).tolist())), "cc_step": 8, "max_offset": MAXOFF, "cc_offset": out}, open(sys.argv[2], "w"), indent=0)
for p in ps: print(p, out[p][48], out[p][80], out[p][112])
