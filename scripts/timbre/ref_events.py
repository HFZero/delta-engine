#!/usr/bin/env python3
"""ref_events.py <wav>...: percussive-event candidates and their 400 ms momentary loudness re the median 400 ms momentary loudness of tonal passages (same metric as IRCAM lufs_max)."""
import sys, numpy as np
from ref_levels_lib import load, kw
for p in sys.argv[1:]:
    x, sr = load(p); y = kw(x, sr); H = int(0.05 * sr); N = len(x) // H
    L = np.array([10 * np.log10(np.mean(y[i * H:(i + 1) * H] ** 2) + 1e-12) - 0.691 for i in range(N)])
    M = np.array([10 * np.log10(np.mean(y[i * H:i * H + 8 * H] ** 2) + 1e-12) - 0.691 for i in range(N - 8)])  # 400 ms momentary starting at frame i
    ton = np.zeros(N)
    for i in range(N):
        if L[i] < -70: continue
        s = x[i * H:(i + 1) * H] * np.hanning(H); sp = np.abs(np.fft.rfft(s, 4096)) ** 2 + 1e-18; ac = np.fft.irfft(sp, 4096); ac /= ac[0] + 1e-18
        ton[i] = ac[int(sr / 2000):int(sr / 250)].max()
    # tonal reference: momentary windows where all 8 frames tonal
    tw = np.array([ton[i:i + 8].min() > 0.75 and L[i:i + 8].min() > L.max() - 50 for i in range(N - 8)])
    ref = np.median(M[tw]); r10, r90 = np.percentile(M[tw], [10, 90])
    ev = []
    for i in range(2, N - 10):
        if L[i] - L[i - 2] >= 10 and L[i] > L.max() - 45 and ton[i - 2] > 0.7 or (L[i] - L[i - 2] >= 14 and L[i] > L.max() - 50):
            if ton[i] < 0.6 and L[i + 3] < L[i] - 3 and (not ev or i - ev[-1] > 6): ev.append(i)
    d = [M[i] - ref for i in ev]
    print(p.split('/')[-1], f"tonal windows {int(tw.sum())}, momentary tonal median {ref:.1f} LUFS (p10 {r10 - ref:+.1f}, p90 {r90 - ref:+.1f}); events {len(ev)}")
    if ev: print("  events re tonal median: p10/50/90", np.percentile(d, [10, 50, 90]).round(1).tolist(), "times(s):", [round(i * 0.05, 1) for i in ev][:25])
