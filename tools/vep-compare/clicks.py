#!/usr/bin/env python3
"""clicks.py - crackle / dropout detector for a recorded stereo (or mono) WAV of an instrument-host output.

Three detectors, all reporting timestamps (seconds) and per-type counts:
  jump  : sample-to-sample step |x[n]-x[n-1]| above RATIO x the RMS of the neighbouring steps (default 6, 10 ms) and an absolute floor
  zeros : run of MINRUN..50 ms exact zeros inside a non-silent passage (local RMS 50 ms before and after both above SILENCE)
  hf    : energy above 16 kHz in 10 ms windows above RATIO x its moving median (default 8, +-0.5 s) and above an absolute floor

Needs numpy (e.g. /Users/work/DELTA-Agent-Lab/.venv-timbre/bin/python). Reads 16/24/32-bit PCM and 32-bit float WAV.
Usage: clicks.py recording.wav [--json out.json] [--ratio 6] [--minrun 16] ...
"""
import argparse, json, struct, sys, wave
import numpy as np


def read_wav(path):
    """Return (float32 array [n, ch], samplerate). Handles PCM 16/24/32 and IEEE float via a minimal RIFF parser."""
    with open(path, "rb") as fh: d = fh.read()
    if d[:4] not in (b"RIFF", b"RF64") or d[8:12] != b"WAVE": raise ValueError("not a WAV file")
    pos = 12; fmt = None; data = None
    while pos + 8 <= len(d):
        cid = d[pos:pos + 4]; sz = struct.unpack("<I", d[pos + 4:pos + 8])[0]
        if cid == b"fmt ": fmt = struct.unpack("<HHIIHH", d[pos + 8:pos + 24])
        elif cid == b"data":
            if sz == 0xFFFFFFFF or pos + 8 + sz > len(d): sz = len(d) - pos - 8
            data = d[pos + 8:pos + 8 + sz]; break
        pos += 8 + sz + (sz & 1)
    if fmt is None or data is None: raise ValueError("fmt/data chunk missing")
    tag, ch, sr, _, _, bits = fmt
    if tag == 0xFFFE: tag = 3 if bits == 32 and b"\x03\x00\x00\x00" in d[pos:pos + 64] else 1  # extensible: best effort
    if tag == 3: x = np.frombuffer(data[:len(data) // 4 * 4], "<f4").astype(np.float32)
    elif bits == 16: x = np.frombuffer(data[:len(data) // 2 * 2], "<i2").astype(np.float32) / 32768.0
    elif bits == 24:
        b = np.frombuffer(data[:len(data) // 3 * 3], np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16); v = np.where(v & 0x800000, v - (1 << 24), v); x = v.astype(np.float32) / 8388608.0
    elif bits == 32: x = np.frombuffer(data[:len(data) // 4 * 4], "<i4").astype(np.float32) / 2147483648.0
    else: raise ValueError(f"unsupported bits {bits}")
    n = len(x) // ch
    return x[:n * ch].reshape(n, ch), sr


def write_wav(path, x, sr):
    """Write float array [n, ch] as 16-bit PCM (used by the tests)."""
    x = np.atleast_2d(x.T).T if x.ndim == 1 else x
    pcm = np.clip(np.round(x * 32767), -32768, 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(pcm.shape[1]); w.setsampwidth(2); w.setframerate(sr); w.writeframes(pcm.tobytes())


def _moving_mean(a, n):
    c = np.cumsum(np.concatenate([[0.0], a.astype(np.float64)])); n = max(1, int(n))
    out = np.empty(len(a)); h = n // 2
    idx = np.arange(len(a)); lo = np.clip(idx - h, 0, len(a)); hi = np.clip(idx + n - h, 0, len(a))
    return (c[hi] - c[lo]) / np.maximum(hi - lo, 1)


def _merge(idx, gap):
    """Merge sorted sample indices closer than gap into events; return list of (first, last)."""
    ev = []
    for i in idx:
        if ev and i - ev[-1][1] <= gap: ev[-1][1] = i
        else: ev.append([i, i])
    return ev


def detect_jumps(x, sr, ratio=6.0, floor=0.01, win_ms=10.0, gap=2):
    """A step is a click when it exceeds `ratio` x the RMS of the neighbouring sample steps (measured in a 10 ms window
    before and after the step, excluding `gap` samples next to it, so the click does not inflate its own reference) and
    the absolute floor. Smooth tonal material has small steps, so a discontinuity of only a fraction of the signal
    amplitude is still found; dense high-frequency material raises the reference and is correspondingly less sensitive."""
    x = x.astype(np.float64); d = np.abs(np.diff(x, prepend=x[0])); n = len(d); W = max(8, int(sr * win_ms / 1000))
    c = np.concatenate([[0.0], np.cumsum(d * d)]); idx = np.arange(n)
    b_lo = np.clip(idx - gap - W, 0, n); b_hi = np.clip(idx - gap, 0, n)
    a_lo = np.clip(idx + gap + 1, 0, n); a_hi = np.clip(idx + gap + 1 + W, 0, n)
    mb = (c[b_hi] - c[b_lo]) / np.maximum(b_hi - b_lo, 1); ma = (c[a_hi] - c[a_lo]) / np.maximum(a_hi - a_lo, 1)
    ref = np.sqrt(np.maximum(mb, ma))
    hit = np.nonzero((d > floor) & (d > ratio * np.maximum(ref, 1e-6)))[0]
    return [(a / sr, float(d[a:b + 1].max())) for a, b in _merge(hit, int(sr * 0.005))]


def detect_zero_runs(x, sr, minrun=16, silence=1e-3, ctx_ms=50.0, maxrun_ms=50.0):
    z = (x == 0).astype(np.int8); dz = np.diff(np.concatenate([[0], z, [0]]))
    starts = np.nonzero(dz == 1)[0]; ends = np.nonzero(dz == -1)[0]; ctx = int(sr * ctx_ms / 1000); out = []
    for s, e in zip(starts, ends):
        if e - s < minrun or e - s > sr * maxrun_ms / 1000: continue   # longer gaps are pauses, not dropouts
        a, b = x[max(0, s - ctx):s], x[e:e + ctx]
        if len(a) < ctx // 2 or len(b) < ctx // 2: continue   # at file start/end
        if np.sqrt(np.mean(a.astype(np.float64) ** 2)) > silence and np.sqrt(np.mean(b.astype(np.float64) ** 2)) > silence:
            out.append((s / sr, int(e - s)))
    return out


def detect_hf_bursts(x, sr, ratio=8.0, floor=1e-4, fc=16000.0, win_ms=10.0, med_s=1.0):
    if sr / 2 <= fc * 1.05: return []
    n = int(sr * win_ms / 1000); nw = len(x) // n
    if nw < 5: return []
    fr = x[:nw * n].astype(np.float64).reshape(nw, n) * np.hanning(n)
    sp = np.abs(np.fft.rfft(fr, axis=1)) ** 2; f = np.fft.rfftfreq(n, 1 / sr)
    e = np.sqrt(sp[:, f >= fc].sum(axis=1)) / (n / 2)       # approx band amplitude
    k = max(3, int(med_s / (win_ms / 1000)) | 1); h = k // 2
    pad = np.pad(e, h, mode="edge")
    med = np.median(np.lib.stride_tricks.sliding_window_view(pad, k), axis=1)
    hit = np.nonzero((e > floor) & (e > ratio * np.maximum(med, 1e-9)))[0]
    return [(a * n / sr, float(e[a:b + 1].max())) for a, b in _merge(hit, 1)]


def analyse(x, sr, ratio=6.0, minrun=16, hf_ratio=8.0, hf_floor=1e-4, floor=0.01, maxrun_ms=50.0):
    """x: [n, ch]. Returns dict with per-channel events for each detector."""
    res = {"samplerate": sr, "seconds": len(x) / sr, "channels": x.shape[1], "events": []}
    for c in range(x.shape[1]):
        ch = x[:, c]
        for t, v in detect_jumps(ch, sr, ratio, floor): res["events"].append(dict(type="jump", t=round(t, 4), ch=c, step=round(v, 4)))
        for t, n in detect_zero_runs(ch, sr, minrun, maxrun_ms=maxrun_ms): res["events"].append(dict(type="zeros", t=round(t, 4), ch=c, samples=n))
        for t, v in detect_hf_bursts(ch, sr, hf_ratio, hf_floor): res["events"].append(dict(type="hf", t=round(t, 4), ch=c, amp=round(v, 5)))
    res["events"].sort(key=lambda e: e["t"])
    res["counts"] = {k: sum(1 for e in res["events"] if e["type"] == k) for k in ("jump", "zeros", "hf")}
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("wav"); ap.add_argument("--json"); ap.add_argument("--ratio", type=float, default=6.0)
    ap.add_argument("--floor", type=float, default=0.01, help="absolute minimum step for the jump detector")
    ap.add_argument("--minrun", type=int, default=16); ap.add_argument("--maxrun-ms", type=float, default=50.0, help="longer runs of zeros count as pauses"); ap.add_argument("--hf-ratio", type=float, default=8.0)
    ap.add_argument("--hf-floor", type=float, default=1e-4)
    ap.add_argument("--max-print", type=int, default=50)
    a = ap.parse_args()
    x, sr = read_wav(a.wav)
    r = analyse(x, sr, a.ratio, a.minrun, a.hf_ratio, a.hf_floor, a.floor, a.maxrun_ms)
    print(f"{a.wav}: {r['seconds']:.2f} s, {sr} Hz, {r['channels']} ch; counts {r['counts']}")
    for e in r["events"][:a.max_print]: print("  ", e)
    if len(r["events"]) > a.max_print: print(f"   ... {len(r['events']) - a.max_print} more")
    if a.json: json.dump(r, open(a.json, "w"), indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
