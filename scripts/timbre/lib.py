"""Shared helpers for the timbre matching scripts (needs numpy only)."""
import json, socket, struct
import numpy as np

class Engine:
    def __init__(self, path, timeout=300):
        self.s = socket.socket(socket.AF_UNIX); self.s.connect(path); self.s.settimeout(timeout); self.buf = b""
    def call(self, obj):
        self.s.sendall((json.dumps(obj) + "\n").encode())
        while b"\n" not in self.buf:
            self.buf += self.s.recv(1 << 20)
        line, self.buf = self.buf.split(b"\n", 1)
        r = json.loads(line)
        if not r.get("ok"):
            raise RuntimeError(f"{obj.get('cmd')}: {r}")
        return r

def read_wav(path):
    raw = open(path, "rb").read(); i = raw.find(b"data"); n = struct.unpack("<I", raw[i + 4:i + 8])[0]
    return np.frombuffer(raw[i + 8:i + 8 + n], dtype="<f4").reshape(-1, 2)

# neutral modelled-flute CCs (FLUTE_CONTROLS.md, preset values as CC): everything the plan does not override
V_BASE = {109: 127, 110: 0, 111: 2, 88: 64, 89: 64, 90: 64, 20: 78, 21: 13, 22: 76, 23: 64, 24: 64, 25: 13, 26: 13,
          27: 89, 28: 15, 29: 127, 30: 26, 31: 92, 14: 31, 15: 0, 16: 64, 17: 64, 18: 127, 1: 0}

def f0(midi): return 440.0 * 2 ** ((midi - 69) / 12)

def features(x, sr, midi, t0, t1, nh=20):
    """x mono. Window [t0,t1] s (use the same length for all cells). Absolute dB powers: partials 1..nh, noise 1/3-oct bands
    (500 Hz..16 kHz, bins away from partials), total level."""
    seg = x[int(t0 * sr):int(t1 * sr)]
    if len(seg) < 4096: return None
    w8 = np.hanning(len(seg)); n = 1 << (int(np.ceil(np.log2(len(seg)))) + 1)
    sp = np.abs(np.fft.rfft(seg * w8, n)) ** 2 / (np.sum(w8 ** 2) * len(seg)) * 2; fr = np.fft.rfftfreq(n, 1 / sr)
    f = f0(midi); part = []; mask = np.zeros(len(fr), bool)
    for k in range(1, nh + 1):
        c = f * k
        if c > sr / 2 - 200: part.append(1e-14); continue
        part.append(float(sp[(fr > c * 0.97) & (fr < c * 1.03)].sum() + 1e-14)); mask |= (fr > c * 0.92) & (fr < c * 1.08)
    edges = [500 * 2 ** (i / 3) for i in range(0, 16) if 500 * 2 ** (i / 3) < 16000]
    noise = []
    for a, b in zip(edges[:-1], edges[1:]):
        m = (fr >= a) & (fr < b) & ~mask
        noise.append(float(sp[m].sum() + 1e-14))
    be = [200 * 2 ** (i / 3) for i in range(0, 20) if 200 * 2 ** (i / 3) <= 16000]
    bands = [float(sp[(fr >= a) & (fr < b)].sum() + 1e-14) for a, b in zip(be[:-1], be[1:])]
    return {"partials": part, "noise": noise, "bands": bands, "level": float(10 * np.log10(np.sum(sp) + 1e-14))}
