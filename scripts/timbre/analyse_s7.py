#!/usr/bin/env python3
"""Stage 7 analysis: per cell K-weighted loudness (BS.1770, FFT filter, absolute-gated), peak, centroid, tilt, noise-to-harmonic.
usage: analyse_s7.py <rdir> <out.json>"""
import json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))
from lib import read_wav, features
rd, out = sys.argv[1:3]
idx = json.load(open(os.path.join(rd, "index.json"))); sr = idx["sr"]
def kw_resp(n, sr):
    f = np.fft.rfftfreq(n, 1 / sr); w = 2 * np.pi * f / sr; z = np.exp(-1j * w)
    def bq(b, a): return (b[0] + b[1] * z + b[2] * z ** 2) / (1 + a[0] * z + a[1] * z ** 2)
    # BS.1770 coefficients @48 kHz
    h1 = bq([1.53512485958697, -2.69169618940638, 1.19839281085285], [-1.69065929318241, 0.73248077421585])
    h2 = bq([1.0, -2.0, 1.0], [-1.99004745483398, 0.99007225036621])
    return h1 * h2
def lufs(x):
    n = 1 << int(np.ceil(np.log2(len(x) + 1)))
    y = np.fft.irfft(np.fft.rfft(x, n) * kw_resp(n, sr), n)[:len(x)]
    blk = int(0.4 * sr); hop = int(0.1 * sr); ms = []
    for i in range(0, max(1, len(y) - blk + 1), hop): ms.append(np.mean(y[i:i + blk] ** 2))
    ms = np.array(ms); l = -0.691 + 10 * np.log10(ms + 1e-14); g = ms[l > -70]
    return float(-0.691 + 10 * np.log10(g.mean())) if len(g) else -99.0, float(-0.691 + 10 * np.log10(ms.max() + 1e-14))
res = {}
data = {}
for c in idx["cells"]:
    tok = c["token"]
    if tok not in data: data[tok] = read_wav(os.path.join(rd, tok + ".wav"))
    st = data[tok][c["on"]:c["end"]]; x = st.mean(1)
    # stereo power sum = BS.1770 for L+R: sum channel energies
    l_int, l_max = lufs(st[:, 0]); r_int, r_max = lufs(st[:, 1])
    lu = 10 * np.log10(10 ** (l_int / 10) + 10 ** (r_int / 10)); lm = 10 * np.log10(10 ** (l_max / 10) + 10 ** (r_max / 10))
    pk = float(20 * np.log10(np.abs(st).max() + 1e-9))
    p = c["pitch"]; ft = features(x, sr, p, 0.3, 1.1)
    if ft:
        b = np.array(ft["bands"]); be = [200 * 2 ** (i / 3) for i in range(0, 20) if 200 * 2 ** (i / 3) <= 16000]
        cen = np.array([np.sqrt(a * bb) for a, bb in zip(be[:-1], be[1:])])
        centroid = float((cen * b).sum() / b.sum()); hi = 10 * np.log10(b[cen > 4000].sum()); lo = 10 * np.log10(b[cen < 2000].sum())
        nhr = 10 * np.log10(np.sum(10 ** (np.array(ft["noise"]) / 10 * 0 + np.log10(np.array(ft["noise"])))) / np.sum(ft["partials"]))
        res[c["id"]] = {"lufs": lu, "lufs_max": lm, "peak": pk, "centroid": centroid, "tilt_hi_lo": float(hi - lo), "nhr": float(nhr), "steady": float(ft["level"])}
    else:
        res[c["id"]] = {"lufs": lu, "lufs_max": lm, "peak": pk}
json.dump(res, open(out, "w"), indent=0)
