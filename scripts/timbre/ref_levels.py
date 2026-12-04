#!/usr/bin/env python3
"""ref_levels.py <wav>...: local level analysis of reference recordings (no audio leaves the machine). Frames 50 ms (K-weighted energy), tonality (normalised autocorr peak),
spectral flatness. Classes: tonal (sustained pitched), noisy-sustained (aeolian/whisper-like), percussive events (onset >= 12 dB in 100 ms, low tonality, short).
Prints level of each class re the median of the tonal frames (dB, K-weighted, 50 ms)."""
import sys, subprocess, wave, numpy as np
def load(p):
    w = wave.open(p); sr = w.getframerate(); n = w.getnchannels(); x = np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(float) / 32768
    return (x.reshape(-1, n).mean(1) if n > 1 else x), sr
def kw(x, sr):
    f = np.fft.rfftfreq(len(x), 1 / sr); w = 2 * np.pi * f / sr; z = np.exp(-1j * w)
    # BS.1770 coefficients are for 48k; for 44.1k approximate with the same (error < 0.3 dB in band of interest)
    h1 = (1.53512485958697 - 2.69169618940638 * z + 1.19839281085285 * z ** 2) / (1 - 1.69065929318241 * z + 0.73248077421585 * z ** 2)
    h2 = (1 - 2 * z + z ** 2) / (1 - 1.99004745483398 * z + 0.99007225036621 * z ** 2)
    return np.fft.irfft(np.fft.rfft(x) * h1 * h2, len(x))
for p in sys.argv[1:]:
    x, sr = load(p); y = kw(x, sr); H = int(0.05 * sr); N = len(x) // H
    L = np.array([10 * np.log10(np.mean(y[i * H:(i + 1) * H] ** 2) + 1e-12) - 0.691 for i in range(N)])
    ton = np.zeros(N); flat = np.zeros(N)
    for i in range(N):
        s = x[i * H:(i + 1) * H] * np.hanning(H)
        if L[i] < -60: continue
        sp = np.abs(np.fft.rfft(s, 4096)) ** 2 + 1e-18; fr = np.fft.rfftfreq(4096, 1 / sr); b = (fr > 200) & (fr < 8000)
        flat[i] = np.exp(np.mean(np.log(sp[b]))) / np.mean(sp[b])
        ac = np.fft.irfft(sp, 4096); ac /= ac[0] + 1e-18; lo, hi = int(sr / 2000), int(sr / 250); ton[i] = ac[lo:hi].max()
    act = L > L.max() - 45
    # smooth 3-frame
    tonal = act & (ton > 0.75) & (flat < 0.02)
    noisy = act & (ton < 0.5) & (flat > 0.08)
    ons = np.zeros(N, bool)
    for i in range(2, N - 3):
        if L[i] - L[i - 2] >= 12 and L[i] > L.max() - 45 and ton[i:i + 3].mean() < 0.6 and L[i + 3] < L[i] - 3: ons[i] = True
    ref = np.median(L[tonal]) if tonal.any() else np.nan
    q = lambda m: (np.percentile(L[m] - ref, [10, 50, 90]).round(1).tolist(), int(m.sum())) if m.sum() > 3 else None
    print(p, f"dur {len(x) / sr:.0f}s tonal-median {ref:.1f} LUFS(50ms) tonal p10/50/90 {q(tonal)}")
    print("   noisy-sustained re tonal (p10/50/90, frames):", q(noisy)); print("   percussive events re tonal:", q(ons))
