#!/usr/bin/env python3
"""verify3b.py <run dir>: shape (EQ) and class metrics of the final rule (r11) against IRCAM, with the stage-1 baseline for the shape and the r9 variants for the classes."""
import json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))
from lib import read_wav, features
R = sys.argv[1]; F = {}
for r in ("r1", "r7", "r8", "r11"): F.update(json.load(open(f"{R}/{r}/feat.json")))
def ob(k):
    b = np.array(F[k]["bands"]); n = len(b) // 3 * 3; return 10 * np.log10(b[:n].reshape(-1, 3).sum(1))
def sh(a, b):
    m, r = ob(a), ob(b); w = (r > r.max() - 45).astype(float) + 1e-3; d = m - r; return float(np.average(np.abs(d - np.average(d, weights=w)), weights=w))
IRP = sorted({int(k.split("|")[1]) for k in F if k.startswith("IR|")}); FITS = {60, 67, 72, 79, 84}; out = {}
for nm, P in (("fit pitches", sorted(FITS)), ("other pitches", sorted(set(IRP) - FITS))):
    a = np.mean([sh(f"V-mix|{p}|{d}", f"IR|{p}|{d}") for p in P for d in (30, 80, 105) if f"V-mix|{p}|{d}" in F]); b = np.mean([sh(f"VR|{p}|{d}", f"IR|{p}|{d}") for p in P for d in (30, 80, 105)])
    out["shape " + nm] = [a, b]; print("sustain shape", nm, "before %.2f after %.2f dB" % (a, b))
# classes from r9 (old level rule, same CC at the 3 pitches) and r11 (new rule)
ix = {r: json.load(open(f"{R}/{r}/index.json")) for r in ("r9", "r11")}; W = {}
def wav(r, tok):
    if (r, tok) not in W: W[(r, tok)] = read_wav(f"{R}/{r}/{tok}.wav").mean(1)
    return W[(r, tok)]
def cell(r, k):
    c = next(c for c in ix[r]["cells"] if c["id"] == k); return c, wav(r, c["token"]), ix[r]["sr"]
def env(x, sr, win):
    n = int(win * sr); m = len(x) // n; return 10 * np.log10(np.mean(x[:m * n].reshape(m, n) ** 2, 1) + 1e-14)
def short(r, k):
    c, x, sr = cell(r, k); on = c["on"]; f = features(x, sr, c["pitch"], on / sr, on / sr + 0.4); e = env(x[on - int(.02 * sr):on + int(.45 * sr)], sr, .004); pk = e.max()
    return f, float((int(np.argmax(e >= pk - 1)) - int(np.argmax(e > pk - 20))) * 4)
res = {"before": [], "after": []}
for p in (60, 72, 84, 65, 77):
    for d in (30, 80, 105):
        ir = short("r9" if p in (60, 72, 84) else "r11", f"S-IR|{p}|{d}"); aft = short("r11", f"S-new|{p}|{d}")
        row = [aft[0]["level"] - ir[0]["level"], sh_ := 0, aft[1] - ir[1]]
        b = short("r9", f"S-base|{p}|{d}") if p in (60, 72, 84) else None
        res["after"].append((aft[0]["level"] - ir[0]["level"], aft[1] - ir[1]))
        if b: res["before"].append((b[0]["level"] - ir[0]["level"], b[1] - ir[1]))
for t in ("before", "after"):
    a = np.array(res[t]); print("short", t, "(n=%d)" % len(a), "level err |%.1f| bias %+.1f dB, attack diff |%.0f| ms" % (np.mean(np.abs(a[:, 0])), a[:, 0].mean(), np.mean(np.abs(a[:, 1]))))
out["short"] = {t: np.mean(np.abs(np.array(res[t])), 0).tolist() for t in res}
# cresc / dim envelope vs IRCAM (absolute dB, 0.3 s)
for kind in ("cresc", "dim"):
    for tag, r, pitches, ref in (("old-rule ramp", "r9", (60, 72, 84), "r9"), ("naive CC11 20-120", "r9", (60, 72, 84), "r9"), ("lane rule", "r11", (60, 72, 84, 65, 77), None)):
        er, sp = [], []
        for p in pitches:
            v = {"old-rule ramp": f"T-V-{kind}|{p}", "naive CC11 20-120": f"T-VN-{kind}|{p}", "lane rule": f"T-V-{kind}|{p}"}[tag]
            iref = "r9" if p in (60, 72, 84) else "r11"
            c, x, sr = cell(r, v); a = env(x[c["on"]:c["on"] + int(3 * sr)], sr, .3); c2, x2, _ = cell(iref, f"T-IR-{kind}|{p}"); b = env(x2[c2["on"]:c2["on"] + int(3 * sr)], sr, .3)
            er.append(np.mean(np.abs(a - b))); sp.append((a[-1] - a[0], b[-1] - b[0]))
        sp = np.array(sp); print(kind, tag, "envelope |diff| %.1f dB, span model %.1f vs IRCAM %.1f dB" % (np.mean(er), sp[:, 0].mean(), sp[:, 1].mean())); out[f"{kind} {tag}"] = [float(np.mean(er)), float(sp[:, 0].mean()), float(sp[:, 1].mean())]
# flutter CC15=80 vs IRCAM (r9 F-IR) : level, shape, AM depth
def am(r, k):
    c, x, sr = cell(r, k); t0 = c["on"] / sr + 0.5; seg = x[int(t0 * sr):int((t0 + 1.8) * sr)]; h = int(.004 * sr)
    e = np.sqrt(np.convolve(seg ** 2, np.ones(h) / h, "same"))[::h]; e = e - e.mean(); S = np.abs(np.fft.rfft(e * np.hanning(len(e)), 2048)); fq = np.fft.rfftfreq(2048, .004); b = (fq >= 8) & (fq <= 45)
    B = np.fft.rfft(e, 2048); B[~b] = 0; return float(fq[b][np.argmax(S[b])]), float(np.sqrt(2) * np.fft.irfft(B, 2048)[:len(e)].std() / np.sqrt(np.mean(seg ** 2))), features(x, sr, c["pitch"], t0, t0 + 1.8)
rows = []
for p in (60, 72, 84):
    for d in (30, 80):
        a = am("r11", f"F-f80|{p}|{d}"); i = am("r9", f"F-IR|{p}|{d}"); rows.append((a[0], i[0], a[1], i[1], a[2]["level"] - i[2]["level"]))
rows = np.array(rows); print("flutter CC15=80: AM rate model %.1f vs IRCAM %.1f Hz, depth %.2f vs %.2f, level |diff| %.1f dB" % (rows[:, 0].mean(), rows[:, 1].mean(), rows[:, 2].mean(), rows[:, 3].mean(), np.abs(rows[:, 4]).mean()))
out["flutter"] = rows.mean(0).tolist(); json.dump(out, open(f"{R}/r11/verify3b.json", "w"), indent=1)
