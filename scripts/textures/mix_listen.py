#!/usr/bin/env python3
"""Mix the A/B listening files from the dry per-token renders (listen_template/, listen_tree/) and write the page.

Gains are the proposal from MEASURE_REPORT.md (one gain per library and mic variant, no EQ, no per-technique gain);
Liikkuva also narrowed to the template's VEP Stereo Pan width (side x 0.65). One common gain for every file
(the loudest peak at -3 dBFS), so the comparisons stay fair. -> ../listen/textures/*.mp3 + index.html
"""
import json, os, subprocess, sys
import numpy as np
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-engine-asax/scripts/timbre")
from lib import read_wav

OUT = "/Users/work/DELTA-Agent-Lab/string-sections/listen/textures"
SM = ["SM_En_Db", "SM_En_Vc", "SM_En_Vla", "SM_En_Vln2", "SM_En_Vln1"]
G = {"fs_t": 7.0, "fs_tree": 10.5, "is_t": 2.5, "is_tree": -4.0,
     "lh_close": 5.0, "ll_close": -4.5, "lh_tree": -1.5, "ll_tree": -6.5}
LIIK_WIDTH = 0.65
db = lambda g: 10 ** (g / 20)

def w(d, name): return read_wav(f"{d}/{name}.wav").astype(np.float64)
def narrow(x, k):
    m = (x[:, 0] + x[:, 1]) / 2; s = (x[:, 0] - x[:, 1]) / 2 * k
    return np.stack([m + s, m - s], axis=1)
def fit(xs):
    n = max(len(x) for x in xs); out = np.zeros((n, 2))
    for x in xs: out[:len(x)] += x
    return out

T, R = "listen_template", "listen_tree"
sm = fit([w(T, t) for t in SM])
liik_close = fit([narrow(w(T, "LIIK_HS_ST_Close"), LIIK_WIDTH) * db(G["lh_close"]), narrow(w(T, "LIIK_LS_ST_Close"), LIIK_WIDTH) * db(G["ll_close"])])
liik_tree = fit([narrow(w(T, "LIIK_HS_ST_Close.out2"), LIIK_WIDTH) * db(G["lh_tree"]), narrow(w(T, "LIIK_LS_ST_Close.out2"), LIIK_WIDTH) * db(G["ll_tree"])])
T0, DUR, SR = 120000, 192000, 48000
def seq(a, b):
    """SM chord, then the texture chord (each 4 s + 0.8 s tail, 0.3 s fade), for both chords: technique switch, no overlay."""
    parts = []
    for i in range(2):
        for x in (a, b):
            seg = x[T0 + i * DUR: T0 + i * DUR + DUR + int(0.8 * SR)].copy()
            f = int(0.3 * SR); seg[-f:] *= np.linspace(1, 0, f)[:, None]; parts.append(seg)
    return np.concatenate(parts)
fs_tree = w(R, "FS_Lng_Sup_ST") * db(G["fs_tree"]); cl_tree = w(R, "FS_Lng_CLTr") * db(G["fs_tree"])
is_tree = w(R, "IS_Lng") * db(G["is_tree"])
S = "listen_swell"; ST0, SOFF = 120000, 432000
def cut(x): 
    seg = x[ST0 - int(0.2 * SR): SOFF + int(1.5 * SR)].copy(); f = int(0.3 * SR); seg[-f:] *= np.linspace(1, 0, f)[:, None]; return seg
def sseq(a, b): return np.concatenate([cut(a), cut(b)])
sw_sm = fit([w(S, t) for t in SM])
sw_lk = fit([narrow(w(S, "LIIK_HS_ST_Close.out2"), LIIK_WIDTH) * db(G["lh_tree"]), narrow(w(S, "LIIK_LS_ST_Close.out2"), LIIK_WIDTH) * db(G["ll_tree"])])
SWG = "Swell CC11 5 → 70 → 5 (3 s in, 3.5 s out): SM, then the technique (Tree)"
V = [  # (file, group, label, signal)
    ("30_swell_sm_fs_st", SWG, "SM ord → Frozen Super Sul Tasto (+10.5 dB)", sseq(sw_sm, w(S, "FS_Lng_Sup_ST") * db(G["fs_tree"]))),
    ("31_swell_sm_fs_cltr", SWG, "SM ord → Frozen Col Legno Tratto (+10.5 dB)", sseq(sw_sm, w(S, "FS_Lng_CLTr") * db(G["fs_tree"]))),
    ("32_swell_sm_liik_st", SWG, "SM ord → Liikkuva Sul Tasto (HS −1.5 / LS −6.5 dB)", sseq(sw_sm, sw_lk)),
    ("33_swell_sm_is", SWG, "SM ord → Intimate Long (−4 dB)", sseq(sw_sm, w(S, "IS_Lng") * db(G["is_tree"]))),
    ("20_seq_sm_fs_st", "SM ord → technique, one after another (Tree)", "SM ord → Frozen Super Sul Tasto (+10.5 dB)", seq(sm, fs_tree)),
    ("21_seq_sm_fs_cltr", "SM ord → technique, one after another (Tree)", "SM ord → Frozen Col Legno Tratto (+10.5 dB)", seq(sm, cl_tree)),
    ("22_seq_sm_liik_st", "SM ord → technique, one after another (Tree)", "SM ord → Liikkuva Sul Tasto (HS −1.5 / LS −6.5 dB)", seq(sm, liik_tree)),
    ("23_seq_sm_is", "SM ord → technique, one after another (Tree)", "SM ord → Intimate Long (−4 dB)", seq(sm, is_tree)),
    ("01_sm_alone", "SM", "SM Ensemble alone (CC11 70)", sm),
    ("02_fs_supst_template", "Frozen vs Liikkuva (no SM)", "Frozen Super Sul Tasto, template mics, +7 dB", w(T, "FS_Lng_Sup_ST") * db(G["fs_t"])),
    ("03_liik_st_close", "Frozen vs Liikkuva (no SM)", "Liikkuva Sul Tasto HS+LS, Close, HS +5 / LS −4.5 dB, width 0.65", liik_close),
    ("04_fs_supst_tree", "Frozen vs Liikkuva (no SM)", "Frozen Super Sul Tasto, Tree only, +10.5 dB", w(R, "FS_Lng_Sup_ST") * db(G["fs_tree"])),
    ("05_liik_st_tree", "Frozen vs Liikkuva (no SM)", "Liikkuva Sul Tasto HS+LS, Tree, HS −1.5 / LS −6.5 dB, width 0.65", liik_tree),
    ("06_fs_cltr_template", "Frozen vs Liikkuva (no SM)", "Frozen Col Legno Tratto, template mics, +7 dB (proportion check)", w(T, "FS_Lng_CLTr") * db(G["fs_t"])),
    ("07_sm_fs_template", "SM + texture, Close / template mics", "SM + Frozen Super Sul Tasto (+7 dB)", fit([sm, w(T, "FS_Lng_Sup_ST") * db(G["fs_t"])])),
    ("08_sm_fs_cltr_template", "SM + texture, Close / template mics", "SM + Frozen Col Legno Tratto (+7 dB)", fit([sm, w(T, "FS_Lng_CLTr") * db(G["fs_t"])])),
    ("09_sm_is_template", "SM + texture, Close / template mics", "SM + Intimate Long (+2.5 dB)", fit([sm, w(T, "IS_Lng") * db(G["is_t"])])),
    ("10_sm_liik_close", "SM + texture, Close / template mics", "SM + Liikkuva Sul Tasto Close", fit([sm, liik_close])),
    ("11_sm_fs_tree", "SM + texture, Tree", "SM + Frozen Super Sul Tasto Tree (+10.5 dB)", fit([sm, w(R, "FS_Lng_Sup_ST") * db(G["fs_tree"])])),
    ("12_sm_fs_cltr_tree", "SM + texture, Tree", "SM + Frozen Col Legno Tratto Tree (+10.5 dB)", fit([sm, w(R, "FS_Lng_CLTr") * db(G["fs_tree"])])),
    ("13_sm_is_tree", "SM + texture, Tree", "SM + Intimate Long Tree (−4 dB)", fit([sm, w(R, "IS_Lng") * db(G["is_tree"])])),
    ("14_sm_liik_tree", "SM + texture, Tree", "SM + Liikkuva Sul Tasto Tree", fit([sm, liik_tree])),
    ("15_is_tree_alone", "Intimate: how loud next to SM (Tree)", "Intimate Long Tree alone, −4 dB", w(R, "IS_Lng") * db(G["is_tree"])),
    ("16_sm_is_tree_0", "Intimate: how loud next to SM (Tree)", "SM + Intimate Tree, 0 dB", fit([sm, w(R, "IS_Lng")])),
    ("17_sm_is_tree_m4", "Intimate: how loud next to SM (Tree)", "SM + Intimate Tree, -4 dB", fit([sm, w(R, "IS_Lng") * db(-4.0)])),
]
peak = max(np.max(np.abs(x)) for *_, x in V); common = db(-3.0) / peak
rows = []
for f, grp, label, x in V:
    y = (x * common).astype(np.float32)
    L, Rr = y[:, 0], y[:, 1]; M, S = (L + Rr) / 2, (L - Rr) / 2
    st = {"peak": float(20 * np.log10(np.max(np.abs(y)) + 1e-12)), "rms": float(10 * np.log10(np.mean(M ** 2) + 1e-20)),
          "corr": float(np.sum(L * Rr) / np.sqrt(np.sum(L ** 2) * np.sum(Rr ** 2) + 1e-30)), "sm": float(10 * np.log10(np.mean(S ** 2) / max(np.mean(M ** 2), 1e-30)))}
    wav = f"{OUT}/{f}.wav"
    import wave
    with wave.open(wav, "wb") as h:
        h.setnchannels(2); h.setsampwidth(2); h.setframerate(48000)
        h.writeframes((np.clip(y, -1, 1) * 32767).astype("<i2").tobytes())
    subprocess.run(["lame", "-q2", "-b", "256", "--silent", wav, f"{OUT}/{f}.mp3"], check=True); os.remove(wav)
    rows.append((f, grp, label, st))
json.dump({"gains_db": G, "liik_width": LIIK_WIDTH, "common_gain_db": float(20 * np.log10(common)),
           "files": [{"file": f + ".mp3", "group": g, "label": l, **s} for f, g, l, s in rows]}, open(f"{OUT}/renders.json", "w"), indent=1)
css = (":root{color-scheme:light dark;--bg:light-dark(#fff,#16171a);--ink:light-dark(#1d1d1f,#ececef);--mute:light-dark(#555,#a8a8b0);--line:light-dark(#e4e4e8,#34353a)}"
       ":root[data-theme=light]{color-scheme:light}:root[data-theme=dark]{color-scheme:dark}"
       "body{font:15px -apple-system,sans-serif;max-width:900px;margin:2em auto;padding:0 1em;background:var(--bg);color:var(--ink);overflow-x:hidden}"
       "h2{margin-top:1.4em;border-bottom:1px solid var(--line)}table{border-collapse:collapse;width:100%}td,th{padding:.35em .5em;text-align:left;"
       "border-bottom:1px solid var(--line);vertical-align:middle}th{font-weight:600;color:var(--mute);font-size:13px}td.n{font-variant-numeric:tabular-nums;"
       "white-space:nowrap}audio{height:32px;width:260px;max-width:100%}small{color:var(--mute)}")
h = [f"<!DOCTYPE html><html lang='pl'><head><meta charset='utf-8'><title>Tekstury smyczkowe A/B</title><meta name='viewport' content='width=device-width'><meta name='claude:search' content='A/B listening page for string texture libraries layered under a sampled string ensemble. Each row has an audio player with level and stereo width figures; variants compare close and tree microphone mixes.'><style>{css}</style></head><body>",
     "<h1>Tekstury smyczkowe: Frozen, Intimate, Liikkuva i SM (A/B)</h1>",
     "<p><small>Tekstury to rozszerzenie technik, nie warstwa pod SM: najważniejsza jest pierwsza sekcja (SM ord, potem ta sama harmonia techniką z tekstury). Dalsze sekcje z nakładaniem są tylko dla porównania. Dwa akordy (G, potem C), po 4 s. SM Ensemble: każda sekcja gra jeden głos (CC11 70, CC1 40). Frozen i Intimate grają cały akord, "
     "Liikkuva wysokie smyczki trzy górne dźwięki, niskie dwa dolne (CC1 64, CC11 127). Nagrania suche, bez sali DELTA. "
     "Wzmocnienia to propozycja z raportu: jedno na bibliotekę i wariant mikrofonów, bez EQ i bez osobnych zmian dla technik. "
     "Liikkuva zwężona jak w szablonie VEP (szerokość 0.65). Wszystkie pliki mają tę samą wspólną głośność (najgłośniejszy szczyt −3 dBFS).</small></p>"]
cur = None
for f, grp, label, st in rows:
    if grp != cur:
        if cur: h.append("</table>")
        h.append(f"<h2>{grp}</h2><table><tr><th>Wariant</th><th>Odsłuch</th><th>Szczyt</th><th>RMS</th><th>Korel.</th><th>S/M</th></tr>"); cur = grp
    h.append(f"<tr><td>{label}</td><td><audio controls preload='none' src='{f}.mp3'></audio></td><td class='n'>{st['peak']:.1f}</td>"
             f"<td class='n'>{st['rms']:.1f}</td><td class='n'>{st['corr']:.2f}</td><td class='n'>{st['sm']:.1f}</td></tr>")
h.append("</table>")
if os.path.exists(f"{OUT}/voicings.json"):
    vj = json.load(open(f"{OUT}/voicings.json")); WN = {"dry": "na sucho", "elbphilharmonie": "Elbphilharmonie", "abbey_road_studio1": "Abbey Road Studio 1"}
    h.append("<h2>Szerokie współbrzmienia: SM ord, potem technika</h2><p><small>Pięć akordów po 4 s, każdy najpierw SM ord (CC11 70, CC1 40, do dwóch dźwięków na sekcję), "
             "zaraz potem ten sam akord techniką z tekstury (CC1 64, CC11 127, Tree): " + "; ".join(vj["voicings"]) + ". "
             "Δ = poziom techniki względem SM ord (mediana z 5 akordów). Intimate w dwóch wariantach wzmocnienia. "
             "W sali Liikkuva gra z Close. Każde miejsce (na sucho, każda sala) ma własną wspólną głośność.</small></p>")
    lv = {(x["where"], x["variant"]): x for x in vj["levels"]}
    for where in dict.fromkeys(x["where"] for x in vj["files"]):
        h.append(f"<h3>{WN.get(where, where)}</h3><table><tr><th>Technika</th><th>Odsłuch</th><th>Δ dB</th></tr>")
        for x in vj["files"]:
            if x["where"] == where:
                k = x["file"][len(f"vc_{where}_"):-4]
                h.append(f"<tr><td>SM → {x['label']}</td><td><audio controls preload='none' src='{x['file']}'></audio></td><td class='n'>{lv[(where, k)]['median_db']:+.1f}</td></tr>")
        h.append("</table>")
if os.path.exists(f"{OUT}/room.json"):
    HN = {"elbphilharmonie": "Elbphilharmonie", "abbey_road_studio1": "Abbey Road Studio 1"}; MN = {"swell": "swell", "chords": "akordy"}
    rm = json.load(open(f"{OUT}/room.json"))
    for hall in dict.fromkeys(x["hall"] for x in rm["files"]):
        h.append(f"<h2>W sali DELTA: {HN.get(hall, hall)} (SM ord, potem technika)</h2><table><tr><th>Wariant</th><th>Odsłuch</th><th>Szczyt</th><th>RMS</th></tr>")
        for x in rm["files"]:
            if x["hall"] == hall:
                h.append(f"<tr><td>{MN[x['material']]}: SM → {x['label']}</td><td><audio controls preload='none' src='{x['file']}'></audio></td>"
                         f"<td class='n'>{x['peak']:.1f}</td><td class='n'>{x['rms']:.1f}</td></tr>")
        h.append("</table>")
    h.append("<p><small>Sala: mix decca, tryb compose, balans direct −6 / early −3 / late −2 dB. Sekcje SM na swoich miejscach, tekstury jako szeroka sekcja. "
             "Liikkuva w sali gra z Close, bo sala bierze tylko główne wyjście instrumentu (Tree Liikkuvy to wyjście dodatkowe). Wspólna głośność dla plików w sali.</small></p>")
h.append("<p><small>Korel. = korelacja lewy/prawy (niżej = szerzej). S/M = bok/środek w dB (wyżej = szerzej).</small></p></body></html>")
open(f"{OUT}/index.html", "w").write("\n".join(h))
print("ok", len(rows), "files, common gain %.1f dB" % (20 * np.log10(common)))
for f, g, l, s in rows: print(f"{f:26s} peak {s['peak']:6.1f} rms {s['rms']:6.1f} corr {s['corr']:5.2f} S/M {s['sm']:5.1f}")
