#!/usr/bin/env python3
"""Swan (Casals 1915) -> SM_Vc_Solo copy by analysis-by-synthesis on the live M1 engine. numpy only.
  ../delta-measure/.venv/bin/python swan_loop.py run [--iters 6]     render loop on M1 (notes, CC, pitch bend only; never restarts M1)
  python3 swan_loop.py sim [--iters 4]                               same loop against a built-in fake instrument (no engine)
Inputs next to this file: ref.npy (float32 mono 48 kHz, starts at ref time A), notes.json. Outputs in out/.
"""
import json, os, struct, sys, time
from pathlib import Path
import numpy as np

D = Path(__file__).resolve().parent
OUT = D / "out"
SR = 48000; HOP = 120; NWIN = 2048; NFFT = 16384; KB = 2400
FR = SR / HOP
TOK = "SM_Vc_Solo"
A = 4.8          # ref time of ref.npy[0]
LEAD = 1.5       # s of silence before ref time A in a render
GLO, GHI, GSTEP = 49.0, 76.5, 0.04
BAND = (250.0, 3200.0); NH = 12
BASE = {11: 60, 1: 0, 23: 0, 19: 64, 24: 0, 33: 0, 25: 0, 26: 64, 27: 64, 28: 0, 38: 64, 21: 64, 22: 0, 5: 40}
CC11_DB = 0.22   # dB per CC11 step (calibration 2026-12-16)


def m2hz(m): return 440.0 * 2 ** ((np.asarray(m, float) - 69) / 12)


def stft_mag(x):
    x = np.concatenate([x[NWIN // 2:0:-1], x, x[-2:-NWIN // 2 - 2:-1]]).astype(np.float32)
    n = 1 + (len(x) - NWIN) // HOP
    w = (0.5 - 0.5 * np.cos(2 * np.pi * np.arange(NWIN) / NWIN)).astype(np.float32)
    S = np.empty((KB, n), np.float32)
    idx = np.arange(NWIN)[None, :] + HOP * np.arange(n)[:, None]
    for i in range(0, n, 512):
        S[:, i:i + 512] = np.abs(np.fft.rfft(x[idx[i:i + 512]] * w, NFFT, axis=1))[:, :KB].T
    return S


def salience(S):
    grid = np.arange(GLO, GHI, GSTEP); f = m2hz(grid); bh = SR / NFFT
    R = np.sqrt(S); sal = np.zeros((len(grid), S.shape[1]), np.float32)
    for h in range(1, 11):
        i1 = np.round(h * f / bh).astype(int); ok = i1 < KB
        sal[ok] += (0.85 ** (h - 1)) * R[i1[ok]]
        i2 = np.round((h - 0.5) * f / bh).astype(int); ok = i2 < KB
        sal[ok] -= 0.5 * (0.85 ** (h - 1)) * R[i2[ok]]
    return grid, sal


def viterbi(grid, sal, lo, hi, pen=0.006, maxj=14):
    G, T = sal.shape
    s = sal / (np.percentile(sal, 99) + 1e-9)
    s = np.where((grid[:, None] < lo[None, :]) | (grid[:, None] > hi[None, :]), -1e3, s)
    Dv = s[:, 0].copy(); B = np.zeros((G, T), np.int8)
    for t in range(1, T):
        best = np.full(G, -1e9, np.float32); arg = np.zeros(G, np.int8)
        for o in range(-maxj, maxj + 1):
            c = np.roll(Dv, o) - pen * abs(o)
            if o > 0: c[:o] = -1e9
            elif o < 0: c[o:] = -1e9
            k = c > best; best[k] = c[k]; arg[k] = o
        B[:, t] = arg; Dv = best + s[:, t]
    p = np.zeros(T, int); p[-1] = int(np.argmax(Dv))
    for t in range(T - 1, 0, -1): p[t - 1] = p[t] - B[p[t], t]
    return grid[p], sal[p, np.arange(T)]


def corridor(T, notes, bounds, W=0.9, E=0.14, ends=None):
    """notes: midi list, bounds: len(notes)+1 times (s, on the ref axis). Returns lo, hi, active."""
    t = A + np.arange(T) / FR
    lo = np.full(T, GLO); hi = np.full(T, GHI - GSTEP); act = np.zeros(T, bool)
    for i, n in enumerate(notes):
        k = (t >= bounds[i]) & (t < ends[i]); lo[k] = n - W; hi[k] = n + W; act |= k
    for i in range(len(notes) - 1):
        if bounds[i + 1] - ends[i] > 0.05: continue
        k = (t >= bounds[i + 1] - E) & (t < bounds[i + 1] + E)
        lo[k] = min(notes[i], notes[i + 1]) - W; hi[k] = max(notes[i], notes[i + 1]) + W
    return lo, hi, act


def harm(S, m):
    """per-harmonic energy (NH x T) along the f0 track m, and the harmonic frequencies."""
    bh = SR / NFFT; f0 = m2hz(m); T = len(m); H = np.zeros((NH, T)); F = np.zeros((NH, T)); ar = np.arange(T)
    for h in range(1, NH + 1):
        fh = h * f0; idx = np.round(fh / bh).astype(int); ok = (fh > BAND[0]) & (fh < BAND[1]) & (idx < KB - 5)
        e = np.zeros(T)
        for d in range(-4, 5): e[ok] += S[np.clip(idx[ok] + d, 0, KB - 1), ar[ok]] ** 2
        H[h - 1] = e; F[h - 1] = np.where(ok, fh, 0)
    return H, F


def smooth(x, n):
    if n < 2: return x
    k = np.ones(n) / n
    return np.convolve(np.pad(x, (n // 2, n - 1 - n // 2), mode="edge"), k, mode="valid")


def level(H, F, Rcurve=None):
    Hh = H.copy()
    if Rcurve is not None:
        fc, rd = Rcurve
        g = np.interp(np.log(np.maximum(F, 1.0)), np.log(fc), rd)
        Hh = Hh * 10 ** (g / 10) * (F > 0)
    return 10 * np.log10(Hh.sum(0) + 1e-12)


def analyze(x, notes, bounds, extra=None, ends=None):
    S = stft_mag(x); T = S.shape[1]
    lo, hi, act = corridor(T, notes, bounds, ends=ends)
    if extra: extra(lo, hi, A + np.arange(T) / FR)
    grid, sal = salience(S)
    m, sv = viterbi(grid, sal, lo, hi)
    H, F = harm(S, m)
    return {"m": m, "ms": smooth(smooth(m, 9), 9), "sv": sv, "H": H, "F": F, "act": act, "T": T}


def crossings(ms, notes, bounds, w=0.25):
    """time at which the pitch track crosses the midpoint between consecutive notes (nan if none)."""
    t = A + np.arange(len(ms)) / FR; out = [np.nan]
    for i in range(1, len(notes)):
        mid = (notes[i - 1] + notes[i]) / 2; sg = np.sign(notes[i] - notes[i - 1])
        k = np.where((t >= bounds[i] - w) & (t < bounds[i] + w))[0]
        c = np.where(sg * (ms[k] - mid) > 0)[0]
        # last upward crossing run start: first index after which it stays across
        if len(c) == 0 or len(c) == len(k): out.append(np.nan); continue
        j = len(k) - 1
        while j >= 0 and sg * (ms[k[j]] - mid) > 0: j -= 1
        out.append(float(t[k[min(j + 1, len(k) - 1)]]))
    return np.array(out)


# ------------------------------------------------------------------ rendering

def read_wav(path):
    b = Path(path).read_bytes(); pos = 12; fmt = None
    while pos + 8 <= len(b):
        cid, sz = b[pos:pos + 4], struct.unpack("<I", b[pos + 4:pos + 8])[0]
        if cid == b"fmt ":
            tag, ch, sr, _, _, bits = struct.unpack("<HHIIHH", b[pos + 8:pos + 24])
            if tag == 0xFFFE: tag = struct.unpack("<H", b[pos + 32:pos + 34])[0]
            fmt = (tag, ch, sr, bits)
        elif cid == b"data":
            tag, ch, sr, bits = fmt; raw = b[pos + 8:pos + 8 + sz] if sz and pos + 8 + sz <= len(b) else b[pos + 8:]
            if tag == 3 and bits == 32: x = np.frombuffer(raw[:len(raw) // 4 * 4], "<f4")
            elif tag == 1 and bits == 16: x = np.frombuffer(raw[:len(raw) // 2 * 2], "<i2") / 32768.0
            elif tag == 1 and bits == 24:
                a = np.frombuffer(raw[:len(raw) // 3 * 3], np.uint8).reshape(-1, 3).astype(np.int32)
                x = ((a[:, 0] | (a[:, 1] << 8) | (a[:, 2] << 16)) << 8 >> 8) / 8388608.0
            else: raise SystemExit(f"wav format {fmt}")
            assert sr == SR, sr
            return x[:len(x) // ch * ch].reshape(-1, ch).mean(1).astype(np.float32)
        pos += 8 + sz + (sz & 1)
    raise SystemExit("no data chunk")


def write_wav(path, x):
    x = np.clip(x, -1, 1); d = (x * 32767).astype("<i2").tobytes()
    Path(path).write_bytes(b"RIFF" + struct.pack("<I", 36 + len(d)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, SR, SR * 2, 2, 16) + b"data" + struct.pack("<I", len(d)) + d)


def build_events(st, dur):
    """st: state dict. Event times in ms from render start (ref time A is at LEAD s)."""
    ev = []; tms = lambda tr: (tr - A + LEAD) * 1000.0
    ev.append((0.0, {"type": "noteOn", "note": 24, "velocity": 100})); ev.append((15.0, {"type": "noteOff", "note": 24}))
    for c, v in BASE.items(): ev.append((60.0, {"type": "cc", "controller": c, "value": v}))
    ev.append((60.0, {"type": "pitchBend", "value": 8192}))
    notes, on, off, vel, cc5 = st["notes"], st["on"], st["off"], st["vel"], st["cc5"]
    for i, n in enumerate(notes):
        ev.append((tms(on[i]) - 4.0, {"type": "cc", "controller": 5, "value": int(cc5[i])}))
        v = int(vel[i]); pc = st.get("pcfg")
        if pc and i in st.get("porta", {}):
            v = pc["vel"]
            for c in (26, 25):
                if pc[f"cc{c}"] != BASE[c]:
                    ev.append((tms(on[i]) - 6.0, {"type": "cc", "controller": c, "value": pc[f"cc{c}"]})); ev.append((tms(on[i]) + 450.0, {"type": "cc", "controller": c, "value": BASE[c]}))
        ev.append((tms(on[i]), {"type": "noteOn", "note": int(n), "velocity": v}))
        ev.append((tms(off[i]), {"type": "noteOff", "note": int(n)}))
    T = len(st["P"]); t = A + np.arange(T) / FR
    cur = np.full(T, float(notes[0]))
    for i, n in enumerate(notes): cur[t >= on[i] + st["lagN"]] = n
    bend = np.clip(st["P"] - cur, -0.98, 0.98)
    for i, (a, b) in st.get("porta", {}).items():   # big-interval slides belong to the instrument's own portamento (CC5)
        sw = on[i] + st["lagN"]; ka = int(np.searchsorted(t, a)); kb = min(T - 1, int(np.searchsorted(t, b))); ks = int(np.searchsorted(t, sw))
        ks = min(max(ks, ka), kb); bend[ka:ks] = bend[max(ka - 1, 0)]; bend[ks:kb] = bend[kb]
    bv = np.round(8192 + bend * 8191).astype(int); last = None
    for k in range(0, T, 2):
        if bv[k] != last: ev.append((tms(t[k]), {"type": "pitchBend", "value": int(bv[k])})); last = bv[k]
    cv = np.clip(np.round(st["C"]), 1, 127).astype(int); last = None
    for k in range(0, T, 4):
        if cv[k] != last: ev.append((tms(t[k]), {"type": "cc", "controller": 11, "value": int(cv[k])})); last = cv[k]
    end = dur * 1000.0
    ev.append((end, {"type": "cc", "controller": 123, "value": 0})); ev.append((end, {"type": "pitchBend", "value": 8192}))
    ev.sort(key=lambda e: e[0])
    return ev, bend


def render_engine(ev, dur, wav):
    sys.path.insert(0, str(Path.home() / "DELTA-Agent-Lab/sm-attack-measure"))
    import sm_attack as sa
    e = sa.eng()
    if Path(wav).exists(): os.remove(wav)
    r = e.call({"cmd": "capture.start", "path": str(wav), "tokens": [TOK]})
    if not r.get("capturing"): raise SystemExit(f"capture.start failed: {r}")
    try:
        Spos = int(r["startPosition"]); p0 = e.position_now() + int(0.7 * SR)
        i = 0
        while i < len(ev):
            now = e.position_now(); horizon = (now - p0) / SR * 1000.0 + 2500.0
            j = i
            while j < len(ev) and ev[j][0] < horizon and j - i < 300: j += 1
            if j > i:
                batch = [{"at": int(round(p0 + a / 1000.0 * SR)), "channel": 1, **x} for a, x in ev[i:j]]
                rr = e.call({"cmd": "events.schedule", "token": TOK, "events": batch})
                if not rr.get("ok") or rr.get("accepted", len(batch)) != len(batch): raise SystemExit(f"events.schedule: {rr}")
                i = j
            else: time.sleep(0.15)
        while (e.position_now() - p0) / SR < dur + 1.0: time.sleep(0.2)
    finally:
        st = e.call({"cmd": "capture.stop"})
        e.call({"cmd": "events.schedule", "token": TOK, "events": [{"at": "now", "type": "pitchBend", "channel": 1, "value": 8192}]})
        sa.reset(TOK, e)
    print("  capture", {k: st.get(k) for k in ("seconds", "droppedFrames", "error")}, flush=True)
    x = read_wav(wav); o = p0 - Spos + int(LEAD * SR)
    return x[o:], st.get("droppedFrames")


def render_sim(ev, dur, wav):
    """Fake instrument: legato glide 45 ms after a 30 ms latency, bend lag 8 ms, level lag 25 ms, 8 harmonics."""
    n = int(dur * SR); t = np.arange(n) / SR; note = np.zeros(n); bend = np.zeros(n); cc = np.full(n, 60.0); gate = np.zeros(n); held = set()
    for a, x in ev:
        k = int(a / 1000 * SR)
        if k >= n: continue
        if x["type"] == "noteOn" and x["note"] > 30: note[k + int(0.03 * SR):] = x["note"]; held.add(x["note"]); gate[k:] = 1
        elif x["type"] == "noteOff" and x["note"] > 30:
            held.discard(x["note"])
            if not held: gate[k:] = 0
        elif x["type"] == "pitchBend": bend[min(n - 1, k + int(0.008 * SR)):] = (x["value"] - 8192) / 8191
        elif x["type"] == "cc" and x["controller"] == 11: cc[min(n - 1, k + int(0.025 * SR)):] = x["value"]
    note[note == 0] = note[note > 0][0]
    p = smooth(note, int(0.045 * SR)) + bend; lv = smooth(10 ** ((CC11_DB * cc - 50) / 20) * gate, int(0.03 * SR))
    ph = 2 * np.pi * np.cumsum(m2hz(p)) / SR
    x = sum(np.sin(h * ph) / h ** 1.3 for h in range(1, 9)) * lv
    write_wav(wav, x * 0.5)
    return (x * 0.5).astype(np.float32)[int(LEAD * SR):], 0


def probe_porta():
    """Which note-on velocity / CC26 / CC25 make SM_Vc_Solo glide on an overlapped note (CC5 = 100, F#4 -> B3)?"""
    variants = [(50, 64, 0), (85, 64, 0), (85, 127, 0), (85, 64, 127), (85, 127, 127), (25, 64, 0), (115, 64, 0), (85, 127, 0, 120)]
    ev = [(0.0, {"type": "noteOn", "note": 24, "velocity": 100}), (15.0, {"type": "noteOff", "note": 24})]
    for c, v in BASE.items(): ev.append((60.0, {"type": "cc", "controller": c, "value": v}))
    ev.append((60.0, {"type": "cc", "controller": 11, "value": 85})); ev.append((60.0, {"type": "pitchBend", "value": 8192}))
    tt = 500.0; marks = []
    for var in variants:
        vel, c26, c25 = var[:3]; c5 = var[3] if len(var) > 3 else 100
        ev += [(tt, {"type": "cc", "controller": 26, "value": c26}), (tt, {"type": "cc", "controller": 25, "value": c25}), (tt, {"type": "cc", "controller": 5, "value": c5}),
               (tt + 50, {"type": "noteOn", "note": 66, "velocity": 85}), (tt + 1050, {"type": "noteOn", "note": 59, "velocity": vel}), (tt + 1080, {"type": "noteOff", "note": 66}),
               (tt + 2900, {"type": "noteOff", "note": 59})]
        marks.append(tt + 1050); tt += 3500
    for c in (26, 25, 5): ev.append((tt, {"type": "cc", "controller": c, "value": BASE[c]}))
    ev.sort(key=lambda e: e[0]); dur = tt / 1000 + 0.5
    global LEAD
    keep = LEAD; LEAD = 0.0
    try: y, _ = render_engine(ev, dur, OUT / "probe.wav")
    finally: LEAD = keep
    S = stft_mag(y); grid, sal = salience(S); T = S.shape[1]
    m, sv = viterbi(grid, sal, np.full(T, 57.5), np.full(T, 67.5)); m = smooth(m, 9); tf = np.arange(T) / FR; res = []
    for var, mk in zip(variants, marks):
        k = np.where((tf >= mk / 1000 - 0.05) & (tf < mk / 1000 + 1.7))[0]
        lv = np.where(m[k] < 65.6)[0]; ar = np.where(m[k] < 59.4)[0]
        sl = (tf[k[ar[0]]] - tf[k[lv[0]]]) * 1000 if len(lv) and len(ar) else float("nan"); lat = (tf[k[lv[0]]] - mk / 1000) * 1000 if len(lv) else float("nan")
        res.append((var, sl, lat)); print(f"  probe vel/cc26/cc25[/cc5] {var}: slide {sl:.0f} ms, latency {lat:.0f} ms", flush=True)
    good = [r for r in res[:7] if np.isfinite(r[1]) and r[1] > 150]
    if not good: return None
    var = min(good, key=lambda r: abs(r[1] - 370))[0]
    return {"vel": var[0], "cc26": var[1], "cc25": var[2]}


# ------------------------------------------------------------------ loop

def valid_prev(rn, act):
    return rn["sv"] > 0.25 * np.median(rn["sv"][act])


def xcorr_lag(cmd, out, mask, lo_ms, hi_ms):
    best = (-9, 0.0)
    for lag in range(int(lo_ms / 1000 * FR), int(hi_ms / 1000 * FR) + 1):
        a = cmd[:len(cmd) - lag] if lag >= 0 else cmd[-lag:]
        b = out[lag:] if lag >= 0 else out[:lag]
        k = (mask[:len(mask) - lag] if lag >= 0 else mask[-lag:]) & (mask[lag:] if lag >= 0 else mask[:lag])
        if k.sum() < 200: continue
        aa = a[k] - a[k].mean(); bb = b[k] - b[k].mean()
        c = float((aa * bb).sum() / (np.sqrt((aa ** 2).sum() * (bb ** 2).sum()) + 1e-12))
        if c > best[0]: best = (c, lag / FR)
    return best


def shift(x, lag_s):
    """y(t) = x(t + lag)"""
    k = int(round(lag_s * FR))
    if k == 0: return x.copy()
    return np.concatenate([x[k:], np.full(k, x[-1])]) if k > 0 else np.concatenate([np.full(-k, x[0]), x[:k]])


def main():
    mode = sys.argv[1]; iters = int(sys.argv[sys.argv.index("--iters") + 1]) if "--iters" in sys.argv else 6
    OUT.mkdir(exist_ok=True)
    nj = json.loads((D / "notes.json").read_text())
    notes = [n for n, s, e in nj["notes"]]; bounds = [s for n, s, e in nj["notes"]] + [nj["notes"][-1][2]]
    ends = [e for n, s, e in nj["notes"]]; gap = [False] + [bounds[i] - ends[i - 1] > 0.05 for i in range(1, len(notes))]
    reattack = set(nj["reattack"]); slide = nj["slide_ms"]
    ref = np.load(D / "ref.npy")

    def slidein(lo, hi, t):
        for a, b, v in nj.get("corridor_low", []): lo[(t >= a) & (t < b)] = v
    tg = analyze(ref, notes, bounds, slidein, ends=ends); T = tg["T"]; t = A + np.arange(T) / FR
    act = tg["act"]; tm = tg["ms"].copy()
    # unreliable target frames (cello buried under the piano): note pitch + the note's own vibrato, no tracked noise
    svs = smooth(tg["sv"], 81); thr = 0.45 * np.median(svs[act]); nfill = 0
    for i, n in enumerate(notes):
        k = np.where((t >= bounds[i] + 0.10) & (t < ends[i] - 0.06))[0]
        if len(k) < 40: continue
        good = svs[k] >= thr
        if good.all(): continue
        base = np.median(tm[k][good]) if good.sum() > 40 else float(n)
        if good.sum() > 160:
            d = tm[k][good] - smooth(tm[k][good], 81); depth = float(np.clip((np.percentile(d, 92) - np.percentile(d, 8)) / 2, 0.05, 0.25))
        else: depth = 0.14
        bad = k[~good]; tm[bad] = base + depth * np.sin(2 * np.pi * 6.0 * t[bad]); nfill += len(bad)
    tm = smooth(tm, 9); print(f"target frames replaced by model vibrato: {nfill} of {int(act.sum())}", flush=True)
    print("target per-note cents:", " ".join(f"{n}:{100 * np.median(tm[(t >= bounds[i] + .12) & (t < ends[i] - .08)] - n):+.0f}" for i, n in enumerate(notes)), flush=True)
    tcross = crossings(tm, notes, bounds)
    Lt0 = smooth(smooth(level(tg["H"], tg["F"]), 65), 41)
    # state
    N = len(notes)
    on = np.array(bounds[:-1], float) - 0.05; off = np.array(bounds[1:], float) - 0.02
    def set_off():
        for i in range(N):
            if i == N - 1 or gap[i + 1]: off[i] = ends[i]
            elif (i + 1) in reattack: off[i] = on[i + 1] - 0.03
            else: off[i] = on[i + 1] + 0.03
    set_off()
    vel = np.array([64 if (i in reattack or i == 0) else 50 for i in range(N)])
    cc5 = np.array([int(np.interp(slide[i], [0, 60, 160, 250, 330, 430], [20, 55, 80, 88, 96, 104])) for i in range(N)])
    med = np.median(Lt0[act])
    C = np.clip(72 + (np.maximum(Lt0, med - 26) - med) / CC11_DB, 10, 125); C[~act] = 10
    C = smooth(C, 41)
    porta = {}
    for i in range(1, N):
        if abs(notes[i] - notes[i - 1]) > 2 and slide[i] >= 70 and i not in reattack and not gap[i]:
            porta[i] = (bounds[i] - slide[i] / 2000.0 - 0.06, bounds[i] + slide[i] / 2000.0 + 0.06)
    pmask = np.ones(T)
    for i, (a, b) in porta.items(): pmask[(t >= a - 0.02) & (t < b + 0.02)] = 0.0
    def slide_ms(ms_, b_, i):
        sg = np.sign(notes[i] - notes[i - 1]); k = np.where((t >= b_ - 0.35) & (t < b_ + 0.35))[0]
        lv = np.where(sg * (ms_[k] - notes[i - 1]) > 0.4)[0]; ar = np.where(sg * (notes[i] - ms_[k]) < 0.4)[0]
        if len(lv) == 0 or len(ar) == 0: return float("nan")
        return float((t[k[ar[0]]] - t[k[lv[0]]]) * 1000.0) if ar[0] > lv[0] else 0.0
    tslide = {i: slide_ms(tm, bounds[i], i) for i in porta}
    print("portamento targets ms:", {i: round(v) for i, v in tslide.items()}, flush=True)
    st = {"porta": porta, "notes": notes, "on": on, "off": off, "vel": vel, "cc5": cc5, "P": tm.copy(), "C": C, "lagN": 0.06}
    if mode == "run":
        st["pcfg"] = probe_porta(); print("portamento config:", st["pcfg"], flush=True)
        if st["pcfg"]:
            for i in porta: cc5[i] = int(np.interp(slide[i], [60, 120, 250, 330, 430, 590], [64, 76, 88, 96, 104, 112]))
    lagB, lagC, Rcurve, loff = 0.010, 0.030, None, None
    dur = LEAD + T / FR + 1.5
    render = render_engine if mode == "run" else render_sim
    hist = []
    for it in range(iters):
        ev, bend = build_events(st, dur)
        wav = OUT / f"it{it}.wav"
        print(f"iteration {it}: {len(ev)} events", flush=True)
        y, dropped = render(ev, dur, wav)
        y = y[:len(ref)] if len(y) >= len(ref) else np.concatenate([y, np.zeros(len(ref) - len(y), np.float32)])
        rb = np.concatenate([[bounds[0]], (on[1:] + st["lagN"]), [bounds[-1]]])
        rn = analyze(y, notes, rb, ends=[min(ends[i], rb[i + 1]) if (i == N - 1 or gap[i + 1]) else rb[i + 1] for i in range(N)]); rm = rn["ms"]
        if it in (0, 2):
            fc = 250 * 2 ** (np.arange(0, 23) / 6.0); nb = len(fc)
            dref = 10 * np.log10(tg["H"] + 1e-12); dren = 10 * np.log10(rn["H"] + 1e-12)
            rows = []; ys = []
            for i in range(N):
                k = act & valid_prev(rn, act) & (t >= bounds[i] + 0.08) & (t < ends[i] - 0.05)
                if k.sum() < 30: continue
                for h in range(NH):
                    f = np.median(tg["F"][h][k])
                    if f <= 0 or np.median(rn["F"][h][k]) <= 0: continue
                    b = int(np.argmin(np.abs(np.log(fc) - np.log(f)))); r = np.zeros(nb + N); r[b] = 1; r[nb + i] = 1
                    rows.append(r); ys.append(np.median((dref - dren)[h][k]))
            for b in range(nb - 1):   # smoothness
                r = np.zeros(nb + N); r[b] = 0.7; r[b + 1] = -0.7; rows.append(r); ys.append(0.0)
            r = np.zeros(nb + N); r[:nb] = 1.0; rows.append(r); ys.append(0.0)
            for b in range(nb):
                r = np.zeros(nb + N); r[b] = 0.25; rows.append(r); ys.append(0.0)
            sol = np.linalg.lstsq(np.array(rows), np.array(ys), rcond=None)[0]; rd = sol[:nb] + (0 if Rcurve is None else np.interp(np.log(fc), np.log(Rcurve[0]), Rcurve[1]) * 0)
            rd = np.clip(rd, -20, 20)
            Rcurve = (fc, rd); print("  record response dB @Hz:", " ".join(f"{f:.0f}:{r:+.0f}" for f, r in zip(fc, rd)), flush=True)
        if False:
            # channel response of the 1915 record relative to the SM render, third-octave bins
            fc = 250 * 2 ** (np.arange(0, 12) / 3.0); rd = np.zeros(len(fc))
            dref = 10 * np.log10(tg["H"] + 1e-12); dren = 10 * np.log10(rn["H"] + 1e-12)
            good = act[None, :] & (tg["F"] > 0) & (rn["F"] > 0) & (dren > np.percentile(dren[rn["F"] > 0], 30))
            for b in range(len(fc)):
                k = good & (tg["F"] >= fc[b] / 2 ** (1 / 6)) & (tg["F"] < fc[b] * 2 ** (1 / 6))
                pass
        Lt = Lt0; Lr = smooth(smooth(level(rn["H"], rn["F"], Rcurve), 65), 41)
        valid = act & (rn["sv"] > 0.25 * np.median(rn["sv"][act]))
        ep = np.where(valid, tm - rm, 0.0)
        if loff is None or it == 2: loff = float(np.median((Lt - Lr)[valid]))
        el = np.where(act, np.maximum(Lt, med - 26) - (Lr + loff), 0.0)
        rcross = crossings(rm, notes, rb)
        dn = rcross - tcross
        for i in range(N):
            if i == 0 or gap[i]:
                def onset(L, s0):
                    k = np.where((t >= s0 - 0.3) & (t < s0 + 0.45))[0]; ref_l = np.median(L[(t >= s0 + 0.25) & (t < s0 + 0.6)])
                    c = np.where(L[k] >= ref_l - 8.0)[0]
                    return float(t[k[c[0]]]) if len(c) else np.nan
                dn[i] = onset(Lr + (loff or 0.0), bounds[i]) - onset(Lt, bounds[i])
        rec = {"it": it, "pitch_rms_c": float(100 * np.sqrt(np.mean(ep[valid] ** 2))), "pitch_p90_c": float(100 * np.percentile(np.abs(ep[valid]), 90)),
               "level_rms_db": float(np.sqrt(np.mean(el[act] ** 2))), "valid": float(valid.mean() / max(act.mean(), 1e-9)),
               "note_dt_ms_med": float(1000 * np.nanmedian(dn)), "note_dt_ms_p90": float(1000 * np.nanpercentile(np.abs(dn), 90)),
               "bend_sat": float(np.mean(np.abs(bend[act]) > 0.97)), "cc_sat": float(np.mean((st["C"][act] > 126) | (st["C"][act] < 2))), "dropped": dropped}
        if it == 0:
            hp = lambda v: v - smooth(v, 161)
            inner = np.zeros(T, bool)
            for i in range(N): inner |= (t >= rb[i] + 0.2) & (t < min(rb[i + 1], ends[i]) - 0.15)
            cb, lb = xcorr_lag(hp(st["P"]), hp(rm), inner & valid, -10, 80); 
            if cb > 0.5: lagB = lb
            ccx, lc = xcorr_lag(hp(st["C"]), hp(Lr), inner & valid, 0, 150)
            if ccx > 0.4: lagC = lc
            rec.update({"lagB_ms": 1000 * lagB, "lagB_corr": cb, "lagC_ms": 1000 * lagC, "lagC_corr": ccx})
        hist.append(rec); print("  " + json.dumps({k: (round(v, 2) if isinstance(v, float) else v) for k, v in rec.items()}), flush=True)
        np.savez(OUT / f"it{it}.npz", t=t, tm=tm, rm=rm, Lt=Lt, Lr=Lr + loff, P=st["P"], C=st["C"], bend=bend, on=st["on"], off=st["off"], valid=valid, act=act, dn=dn)
        (OUT / f"it{it}_events.json").write_text(json.dumps(ev))
        if it == iters - 1: break
        # updates
        if it < 3:
            d = np.where(np.isfinite(dn), np.clip(dn, -0.2, 0.2), 0.0)
            st["on"] = st["on"] - 0.8 * d
            on[:] = st["on"]; set_off(); st["off"] = off
        g = 0.7 if it < 3 else 0.5
        rs = {i: slide_ms(rm, rb[i], i) for i in porta}
        for i in porta:
            if np.isfinite(rs[i]) and np.isfinite(tslide[i]): st["cc5"][i] = int(np.clip(st["cc5"][i] + 0.08 * np.clip(tslide[i] - rs[i], -150, 150), 0, 127))
        print("  portamento ms target/render/cc5:", " ".join(f"{i}:{tslide[i]:.0f}/{rs[i]:.0f}/{st['cc5'][i]}" for i in porta), flush=True)
        st["P"] = st["P"] + g * pmask * shift(smooth(np.clip(ep, -1.5, 1.5), 7), lagB)
        st["C"] = np.clip(smooth(st["C"] + g * shift(smooth(np.clip(el, -15, 15), 41), lagC) / CC11_DB, 33), 1, 122)
    (OUT / "report.json").write_text(json.dumps({"history": hist, "lagB": lagB, "lagC": lagC, "level_offset_db": loff,
                                                  "record_response": [list(map(float, Rcurve[0])), list(map(float, Rcurve[1]))]}, indent=1))
    print("done", flush=True)


if __name__ == "__main__":
    main()
