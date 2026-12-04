#!/usr/bin/env python3
"""analyse_s3.py <renderdir> <out.json>: per-class metrics of the stage-3 cells (short, trns, air, flutter), IRCAM vs modelled variants."""
import json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))
from lib import read_wav, features
d, out = sys.argv[1:3]; ix = json.load(open(os.path.join(d, "index.json"))); sr = ix["sr"]; wav = {}; res = {}
def env(x, win):  # RMS envelope, dB
    n = int(win * sr); k = len(x) // n; return 10 * np.log10(np.mean(x[:k * n].reshape(k, n) ** 2, 1) + 1e-14)
def octb(f):
    b = np.array(f["bands"]); n = len(b) // 3 * 3; return 10 * np.log10(b[:n].reshape(-1, 3).sum(1))
for c in ix["cells"]:
    if c["token"] not in wav: wav[c["token"]] = read_wav(os.path.join(d, c["token"] + ".wav")).mean(axis=1)
    x = wav[c["token"]]; on = c["on"]; k = c["id"]; r = {"pitch": c["pitch"]}
    if k.startswith("S-"):
        seg = x[on - int(0.02 * sr):on + int(0.45 * sr)]; e = env(seg, 0.004); pk = e.max(); i0 = int(np.argmax(e > pk - 20)); i1 = int(np.argmax(e >= pk - 1))
        r["attack_ms"] = float((i1 - i0) * 4); r["f"] = features(x, sr, c["pitch"], on / sr, on / sr + 0.4)
    elif k.startswith("T-"):
        seg = x[on:on + int(c["dur"] * sr)]; r["env"] = env(seg, 0.1).tolist()
    elif k.startswith("A-") or k.startswith("F-"):
        t0 = on / sr + 0.5; r["f"] = features(x, sr, c["pitch"], t0, t0 + 1.8)
        if k.startswith("F-"):
            seg = x[int(t0 * sr):int((t0 + 1.8) * sr)]; e = np.sqrt(np.convolve(seg ** 2, np.ones(int(0.004 * sr)) / int(0.004 * sr), "same"))[::int(0.004 * sr)]
            e = e - e.mean(); S = np.abs(np.fft.rfft(e * np.hanning(len(e)), 2048)); fq = np.fft.rfftfreq(2048, 0.004); b = (fq >= 8) & (fq <= 45)
            r["am_rate_hz"] = float(fq[b][np.argmax(S[b])]); band = np.fft.rfft(e, 2048); band[~((fq >= 8) & (fq <= 45))] = 0
            r["am_depth"] = float(np.sqrt(2) * np.fft.irfft(band, 2048)[:len(e)].std() / (np.sqrt(np.mean(seg ** 2)) + 1e-12))
    res[k] = r
def shape(a, b):
    m, r_ = octb(a), octb(b); w = (r_ > r_.max() - 45).astype(float) + 1e-3; df = m - r_; return float(np.average(np.abs(df - np.average(df, weights=w)), weights=w))
def nhr(f): return float(10 * np.log10(sum(10 ** (v / 10) for v in [10 * np.log10(x) for x in f["noise"]]) / sum(f["partials"])))
rep = {}
def agg(prefix, ref, variants):
    for v in variants:
        rows = [(k, res[k]) for k in res if k.startswith(prefix + v + "|")]
        lv, sh, at, nh, am, rt = [], [], [], [], [], []
        for k, r in rows:
            ir = res[k.replace(prefix + v, ref)]
            lv.append(r["f"]["level"] - ir["f"]["level"]); sh.append(shape(r["f"], ir["f"])); nh.append(nhr(r["f"]) - nhr(ir["f"]))
            if "attack_ms" in r: at.append(r["attack_ms"] - ir["attack_ms"])
            if "am_depth" in r: am.append((r["am_depth"], ir["am_depth"])); rt.append((r["am_rate_hz"], ir["am_rate_hz"]))
        e = {"n": len(rows), "level_bias_db": float(np.mean(lv)), "level_abs_db": float(np.mean(np.abs(lv))), "shape_db": float(np.mean(sh)), "nhr_diff_db": float(np.mean(nh))}
        if at: e["attack_diff_ms"] = float(np.mean(at)); e["attack_abs_ms"] = float(np.mean(np.abs(at)))
        if am: e["am_depth_model_ir"] = [float(np.mean([a for a, _ in am])), float(np.mean([b for _, b in am]))]; e["am_rate_model_ir"] = [float(np.mean([a for a, _ in rt])), float(np.mean([b for _, b in rt]))]
        rep[prefix + v] = e; print(prefix + v, {k: (round(x, 2) if isinstance(x, float) else x) for k, x in e.items()})
agg("S-", "S-IR", ["base", "a100", "a127", "tongue"]); agg("A-", "A-IR", ["base", "air127", "air127x"]); agg("F-", "F-IR", ["base", "f64", "f127"])
for kind in ("cresc", "dim"):
    for v in ("V", "VN"):
        sp, er = [], []
        for p in (60, 72, 84):
            a, b = np.array(res[f"T-{v}-{kind}|{p}"]["env"]), np.array(res[f"T-IR-{kind}|{p}"]["env"]); n = min(len(a), len(b)); a, b = a[:n], b[:n]
            sp.append((a[-3:].mean() - a[:3].mean(), b[-3:].mean() - b[:3].mean())); er.append(np.mean(np.abs(a - b)))
        rep[f"T-{v}-{kind}"] = {"span_db_model_ir": [float(np.mean([s[0] for s in sp])), float(np.mean([s[1] for s in sp]))], "env_abs_diff_db": float(np.mean(er))}
        print(f"T-{v}-{kind}", rep[f"T-{v}-{kind}"])
json.dump({"cells": {k: {a: b for a, b in r.items() if a != "f"} for k, r in res.items()}, "report": rep}, open(out, "w"))
