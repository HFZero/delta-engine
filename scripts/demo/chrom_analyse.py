#!/usr/bin/env python3
"""chrom_analyse.py <wav> [out.json]: segments the IRCAM chromatic scale into notes (f0 track, midi, cents), level envelope (RMS dB, 20 ms hop)."""
import sys, os, json, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../timbre"); from lib import read_wav
x = read_wav(sys.argv[1]).mean(1); sr = 48000; hop = int(.01 * sr); win = int(.06 * sr)
def f0_of(seg):
    seg = seg * np.hanning(len(seg)); n = 1 << 16; sp = np.abs(np.fft.rfft(seg, n)); fr = np.fft.rfftfreq(n, 1 / sr)
    # harmonic sum over candidates 200..2300 Hz
    cands = np.arange(220, 2300, 1.0); best = None; sc = []
    for f in cands:
        h = [sp[int(f * k / (sr / n))] for k in range(1, 6) if f * k < 10000]; sc.append(sum(np.log(h[i] + 1e-9) * (1.0 / (1 + .3 * i)) for i in range(len(h))))
    i = int(np.argmax(sc)); return cands[i]
T = []; L = []; F = []
for s in range(0, len(x) - win, hop):
    seg = x[s:s + win]; r = 20 * np.log10(max(np.sqrt(np.mean(seg ** 2)), 1e-9)); T.append(s / sr); L.append(r)
    F.append(f0_of(seg) if r > -75 else 0.0)
T = np.array(T); L = np.array(L); F = np.array(F)
on = np.where(L > -70)[0]; t_on, t_off = T[on[0]], T[on[-1]]
midi = np.where(F > 0, 69 + 12 * np.log2(np.maximum(F, 1) / 440), 0); mr = np.round(midi)
segs = []; cur = None
for i in range(len(T)):
    if F[i] == 0: continue
    if cur and mr[i] == cur['m'] : cur['e'] = T[i]; cur['i'].append(i)
    else:
        if cur and len(cur['i']) >= 3: segs.append(cur)
        cur = {'m': mr[i], 's': T[i], 'e': T[i], 'i': [i]}
if cur and len(cur['i']) >= 3: segs.append(cur)
out = []
for sg in segs:
    ii = sg['i']; cents = float(np.median((midi[ii] - sg['m']) * 100)); out.append(dict(midi=int(sg['m']), start=round(sg['s'], 3), end=round(sg['e'], 3), cents=round(cents, 1), peak_db=round(float(L[ii].max()), 1), mean_db=round(float(L[ii].mean()), 1)))
for o in out: print(o)
print('sound', round(t_on, 2), '->', round(t_off, 2), 'notes', len(out))
if len(sys.argv) > 2: json.dump({'segments': out, 't_on': float(t_on), 't_off': float(t_off), 't': T.tolist(), 'level': L.tolist(), 'f0': F.tolist()}, open(sys.argv[2], 'w'))
