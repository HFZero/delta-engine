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
