#!/usr/bin/env python3
"""eq_apply.py <eq.json> <in.wav> <out.wav>: applies the fitted biquad cascade's magnitude response (zero phase, whole file FFT) to a stereo float wav."""
import sys, os, json, struct, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../timbre"); from lib import read_wav
import importlib.util
def load_eq(path, sr=48000):
    E = json.load(open(path)); sec = E["sections"]
    def bq(kind, f0, g, q):
        A = 10 ** (g / 40); w0 = 2 * np.pi * f0 / sr; al = np.sin(w0) / (2 * q); cw = np.cos(w0); s = 2 * np.sqrt(A) * al
        if kind == "peak": b = [1 + al * A, -2 * cw, 1 - al * A]; a = [1 + al / A, -2 * cw, 1 - al / A]
        elif kind == "low": b = [A * ((A + 1) - (A - 1) * cw + s), 2 * A * ((A - 1) - (A + 1) * cw), A * ((A + 1) - (A - 1) * cw - s)]; a = [(A + 1) + (A - 1) * cw + s, -2 * ((A - 1) + (A + 1) * cw), (A + 1) + (A - 1) * cw - s]
        else: b = [A * ((A + 1) + (A - 1) * cw + s), -2 * A * ((A - 1) + (A + 1) * cw), A * ((A + 1) + (A - 1) * cw - s)]; a = [(A + 1) - (A - 1) * cw + s, 2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - s]
        return np.array(b) / a[0], np.array(a) / a[0]
    secs = [bq(s["type"], s["f"], s["gain_db"], s["q"]) for s in sec]
    def mag(fr):
        z = np.exp(-1j * 2 * np.pi * fr / sr); out = np.ones(len(fr))
        for b, a in secs: out *= abs((b[0] + b[1] * z + b[2] * z ** 2) / (a[0] + a[1] * z + a[2] * z ** 2))
        return out
    return mag
def apply(x, mag, sr=48000):
    n = len(x); N = 1 << int(np.ceil(np.log2(n + 1)));  X = np.fft.rfft(x, N, axis=0); fr = np.fft.rfftfreq(N, 1 / sr)
    return np.fft.irfft(X * mag(fr)[:, None], N, axis=0)[:n].astype(np.float32)
def write_wav(path, x, sr=48000):
    d = x.astype("<f4").tobytes(); h = b"RIFF" + struct.pack("<I", 36 + len(d)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 3, 2, sr, sr * 8, 8, 32) + b"data" + struct.pack("<I", len(d)); open(path, "wb").write(h + d)
if __name__ == "__main__":
    mag = load_eq(sys.argv[1]); write_wav(sys.argv[3], apply(read_wav(sys.argv[2]), mag))
