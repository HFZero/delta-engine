#!/usr/bin/env python3
"""compose_ab.py <run dir> <out dir>: build the A/B folder from the pair render (r13) and phrase render (r14) and the before/after class metrics.
Pairs: 'IRCAM note, 0.4 s, modelled note' as dry (part captures) and wet (engine master with acoustics), before and after the fit; the modelled note is
RMS-matched to the IRCAM note (gain printed). Phrases: alternating IRCAM/modelled notes. One global gain keeps all files below -1 dBFS (relative levels kept)."""
import json, os, sys, wave
import numpy as np
sys.path.insert(0, os.path.dirname(__file__))
from lib import read_wav, features
R, O = sys.argv[1:3]; os.makedirs(O + "/pairs", exist_ok=True); os.makedirs(O + "/phrases", exist_ok=True); sr = 48000
def load(r):
    ix = json.load(open(f"{R}/{r}/index.json")); w = {t: read_wav(f"{R}/{r}/{t}.wav") for t in {c["token"] for c in ix["cells"]}}; w["master"] = read_wav(f"{R}/{r}/master.wav"); return ix, w
ix13, w13 = load("r13"); ix14, w14 = load("r14"); C13 = {c["id"]: c for c in ix13["cells"]}; C14 = {c["id"]: c for c in ix14["cells"]}
def rms(x): return float(np.sqrt(np.mean(x ** 2) + 1e-20))
def db(x): return 20 * np.log10(x + 1e-20)
def seg(w, c, tok, pre=0.1, post=2.0):
    s = c["on"] - int(pre * sr); e = c["on"] + int((c["dur"] + post) * sr); return w[tok][s:e]
def body(w, c, tok):
    a = c["on"] + int(0.05 * sr); n = min(c["dur"], 1.0) if c["dur"] > 0.2 else 0.4
    return w[tok][a:a + int(n * sr)] if c["dur"] > 0.2 else w[tok][c["on"]:c["on"] + int(0.4 * sr)]
files = {}; meta = []
sil = np.zeros((int(0.4 * sr), 2), np.float32)
bases = sorted({k.rsplit("|", 1)[0] for k in C13})
for b in bases:
    cls, p, d = b.split("|"); ira = C13[b + "|IRa"]; irb = C13[b + "|IRb"]
    for ver in ("before", "after"):
        v = C13[f"{b}|{ver}"]; ir = ira if ver == "before" else irb; g = rms(body(w13, ir, ir["token"]).mean(1)) / rms(body(w13, v, "V_Fl_1").mean(1)); g = float(np.clip(g, 0.1, 10))
        for kind in ("dry", "wet"):
            irx = seg(w13, ir, ir["token"]) if kind == "dry" else seg(w13, ir, "master"); vx = (seg(w13, v, "V_Fl_1") if kind == "dry" else seg(w13, v, "master")) * g
            files[f"pairs/{cls}_{p}_{d}_{ver}_{kind}.wav"] = np.concatenate([irx, sil, vx])
        meta.append({"class": cls, "pitch": int(p), "dyn": d, "version": ver, "match_gain_db": float(db(g))})
def phr(name, ver):
    cs = [C14[k] for k in C14 if k.startswith(f"{name}|{ver}|")]; cs.sort(key=lambda c: c["on"]); a = cs[0]["on"] - int(0.3 * sr); e = cs[-1]["end"]
    ir = [c for c in cs if c["token"] != "V_Fl_1"]; vs = [c for c in cs if c["token"] == "V_Fl_1"]
    g = float(np.mean([rms(body(w14, c, c["token"]).mean(1)) for c in ir]) / np.mean([rms(body(w14, c, "V_Fl_1").mean(1)) for c in vs]))
    dry = sum(w14[t][a:e] for t in ("V_Fl_1", "IR_Fl_Cls") if len(w14[t][a:e])); dryv = w14["V_Fl_1"][a:e] * g + w14["IR_Fl_Cls"][a:e]
    return dry, dryv, w14["master"][a:e], g
for name in ("mf", "p"):
    for ver in ("before", "after"):
        dry, dryv, wet, g = phr(name, ver); files[f"phrases/{name}_{ver}_dry.wav"] = dry; files[f"phrases/{name}_{ver}_wet.wav"] = wet
        if ver == "before": files[f"phrases/{name}_before_levelmatched_dry.wav"] = dryv
        meta.append({"phrase": name, "version": ver, "match_gain_db": float(db(g))})
peak = max(float(np.abs(x).max()) for x in files.values()); G = 0.89 / peak
for k, x in files.items():
    pcm = (np.clip(x * G, -1, 1) * 32767).astype("<i2")
    with wave.open(f"{O}/{k}", "wb") as f: f.setnchannels(2); f.setsampwidth(2); f.setframerate(sr); f.writeframes(pcm.tobytes())
# ---- metrics: before/after vs IRCAM per class from the dry captures
def octb(f):
    b = np.array(f["bands"]); n = len(b) // 3 * 3; return 10 * np.log10(b[:n].reshape(-1, 3).sum(1))
def shape(m, r):
    w = (r > r.max() - 45).astype(float) + 1e-3; d = m - r; return float(np.average(np.abs(d - np.average(d, weights=w)), weights=w))
def env(x, win): n = int(win * sr); m = len(x) // n; return 10 * np.log10(np.mean(x[:m * n].reshape(m, n) ** 2, 1) + 1e-14)
def amp(x, c):
    t0 = c["on"] + int(0.5 * sr); s = x[t0:t0 + int(1.8 * sr)]; h = int(0.004 * sr); e = np.sqrt(np.convolve(s ** 2, np.ones(h) / h, "same"))[::h]; e = e - e.mean()
    S = np.abs(np.fft.rfft(e * np.hanning(len(e)), 2048)); fq = np.fft.rfftfreq(2048, 0.004); m = (fq >= 8) & (fq <= 45); B = np.fft.rfft(e, 2048); B[~m] = 0
    return float(fq[m][np.argmax(S[m])]), float(np.sqrt(2) * np.fft.irfft(B, 2048)[:len(e)].std() / rms(s))
M = {}
for b in bases:
    cls, p, d = b.split("|"); ir = C13[b + "|IRa"]; x_ir = w13[ir["token"]].mean(1)
    for ver in ("before", "after"):
        v = C13[f"{b}|{ver}"]; x = w13["V_Fl_1"].mean(1); r = {}
        if cls in ("long", "flutter", "short"):
            def feat(c, xx):
                t0 = c["on"] / sr + (0.5 if cls != "short" else 0.0); return features(xx, sr, c["pitch"], t0, t0 + (1.8 if cls != "short" else 0.4))
            fa, fb = feat(v, x), feat(ir, x_ir); r = {"level_err_db": fa["level"] - fb["level"], "shape_db": shape(octb(fa), octb(fb))}
            if cls == "short":
                def att(c, xx):
                    e = env(xx[c["on"] - int(.02 * sr):c["on"] + int(.45 * sr)], .004); pk = e.max(); return (int(np.argmax(e >= pk - 1)) - int(np.argmax(e > pk - 20))) * 4
                r["attack_diff_ms"] = att(v, x) - att(ir, x_ir)
            if cls == "flutter": ra, da = amp(x, v); rb, db_ = amp(x_ir, ir); r.update({"am_rate_model": ra, "am_rate_ircam": rb, "am_depth_model": da, "am_depth_ircam": db_})
        else:
            a = env(x[v["on"]:v["on"] + int(3 * sr)], .3); bb = env(x_ir[ir["on"]:ir["on"] + int(3 * sr)], .3); n = min(len(a), len(bb)); r = {"env_abs_diff_db": float(np.mean(np.abs(a[:n] - bb[:n]))), "span_model_db": float(a[n - 1] - a[0]), "span_ircam_db": float(bb[n - 1] - bb[0])}
        M[f"{b}|{ver}"] = r
json.dump({"metrics": M, "match_gains": meta, "global_gain_db": float(db(G))}, open(O + "/metrics.json", "w"), indent=1)
agg = {}
for k, r in M.items():
    cls = k.split("|")[0]; ver = k.rsplit("|", 1)[1]
    for m, v in r.items(): agg.setdefault((cls, ver, m), []).append(v)
print("class version metric: mean (|abs| for errors)")
for (cls, ver, m), v in sorted(agg.items()):
    print(f"  {cls:7s} {ver:6s} {m:18s} {np.mean(np.abs(v)) if m.endswith(('err_db', 'diff_db', 'diff_ms')) else np.mean(v):8.2f}  (n={len(v)})")
# ---- index.html
rows = []
for cls, title in (("long", "Long notes (IRCAM Ord)"), ("short", "Short notes (IRCAM Stac)"), ("flutter", "Flutter (IRCAM Flz)"), ("cresc", "Crescendo (IRCAM Trns cresc)"), ("dim", "Diminuendo (IRCAM Trns dim)")):
    rows.append(f"<h2>{title}</h2><table><tr><th>pitch / dyn</th><th>before, dry</th><th>after, dry</th><th>before, with acoustics</th><th>after, with acoustics</th></tr>")
    for b in [b for b in bases if b.startswith(cls + "|")]:
        _, p, d = b.split("|"); g = {m["version"]: m["match_gain_db"] for m in meta if m.get("class") == cls and m.get("pitch") == int(p) and m.get("dyn") == d}
        cell = lambda ver, kind: f'<audio controls preload="none" src="pairs/{cls}_{p}_{d}_{ver}_{kind}.wav"></audio>'
        rows.append(f"<tr><td>MIDI {p} / {d}<br><small>model gain {g['before']:+.1f} / {g['after']:+.1f} dB</small></td><td>{cell('before','dry')}</td><td>{cell('after','dry')}</td><td>{cell('before','wet')}</td><td>{cell('after','wet')}</td></tr>")
    rows.append("</table>")
rows.append("<h2>Alternating phrases (IRCAM, model, IRCAM, ...)</h2><table><tr><th>phrase</th><th>before, dry</th><th>before, dry, level-matched</th><th>after, dry</th><th>before, with acoustics</th><th>after, with acoustics</th></tr>")
for name, lab in (("mf", "mf, C5 region"), ("p", "p, G5 region")):
    a = lambda f: f'<audio controls preload="none" src="phrases/{f}.wav"></audio>'
    rows.append(f"<tr><td>{lab}</td><td>{a(name+'_before_dry')}</td><td>{a(name+'_before_levelmatched_dry')}</td><td>{a(name+'_after_dry')}</td><td>{a(name+'_before_wet')}</td><td>{a(name+'_after_wet')}</td></tr>")
rows.append("</table>")
html = f"""<!doctype html><meta charset=utf-8><title>Flute timbre match, stage 2: A/B</title>
<style>body{{font:15px system-ui;margin:24px;max-width:1100px}}td,th{{padding:4px 10px;text-align:left;vertical-align:top}}table{{border-collapse:collapse;margin-bottom:18px}}tr:nth-child(even){{background:#f4f4f4}}audio{{height:32px}}</style>
<h1>Modelled flute (V_Fl_1) vs IRCAM flute, stage 2</h1>
<p>Each row: the IRCAM note, 0.4 s of silence, then the modelled note. <b>Before</b> = stage-1 state (wind CC11 = dynamic, default mic mix, flat EQ, default articulation CCs).
<b>After</b> = level table per semitone (wind + mics), EQ CC88=24 / CC90=80, short-note and crescendo/diminuendo settings, flutter CC15=80. In the pair files the modelled note is
RMS-matched to the IRCAM note (the applied gain is printed), so only timbre and envelope differ. Phrases are not level-matched in the with-acoustics files (one mix); the level-matched version exists dry only.
With acoustics = Abbey Road Studio 1, Decca, balance -6/-3/-2, both instruments at the "flute" position. Not a judgement of how it sounds; that is for listening.</p>
{''.join(rows)}"""
open(O + "/index.html", "w").write(html); print("folder", O, len(files), "wav files, global gain %.1f dB" % db(G))
