"""Vibrato measurement from the dry mono signal: track a harmonic (k*f0 near 1-2 kHz) with parabolic-interpolated STFT peaks, in cents.
vib(x, sr, midi, t0, t1) -> (rate_hz, depth_cents_peak, residual_cents_std). Depth = sqrt(2)*std of the detrended cents series in the band 3..9 Hz."""
import numpy as np
def vib(x, sr, midi, t0, t1, win=0.08, hop=0.01):
    f0 = 440.0 * 2 ** ((midi - 69) / 12); k = max(1, int(round(1500 / f0))); fk = f0 * k; n = int(win * sr); w = np.hanning(n); nfft = 1 << 15
    fr = np.fft.rfftfreq(nfft, 1 / sr); sel = (fr > fk * 0.94) & (fr < fk * 1.06); idx = np.where(sel)[0]; c = []
    for s in range(int(t0 * sr), int(t1 * sr) - n, int(hop * sr)):
        m = np.abs(np.fft.rfft(x[s:s + n] * w, nfft))[idx]; i = int(np.argmax(m))
        if 0 < i < len(m) - 1:
            a, b, g = np.log(m[i - 1] + 1e-12), np.log(m[i] + 1e-12), np.log(m[i + 1] + 1e-12); d = 0.5 * (a - g) / (a - 2 * b + g)
        else: d = 0.0
        c.append(1200 * np.log2((fr[idx[i]] + d * (fr[1] - fr[0])) / fk))
    c = np.array(c); t = np.arange(len(c)) * hop; c = c - np.polyval(np.polyfit(t, c, 2), t)
    sp = np.abs(np.fft.rfft(c * np.hanning(len(c)), 4096)); fq = np.fft.rfftfreq(4096, hop); b = (fq >= 3) & (fq <= 9)
    band = c.copy()
    # band-limited std via FFT mask
    S = np.fft.rfft(c, 4096); fq2 = np.fft.rfftfreq(4096, hop); S[~((fq2 >= 3) & (fq2 <= 9))] = 0; bl = np.fft.irfft(S, 4096)[:len(c)]
    return float(fq[b][np.argmax(sp[b])]), float(np.sqrt(2) * bl.std()), float(c.std())
