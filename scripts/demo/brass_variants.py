#!/usr/bin/env python3
"""brass_variants.py: compare the model presets of one instrument in the Owner's VEP template (AS_IR2_marzec.vep64) against its IRCAM Classical part,
to pick the variant that needs the least correction (Owner's request 2026-12-05: all four French horns, both alto saxophones, trumpets, trombones).
  states  <instrument> <copy of AS_IR2_marzec.vep64> <UVI state> <state dir>  -> <token>.state.json per variant (Part 0 channel 1, DELTA CC map;
          preset as the Owner set it in the template: mics, EQ)
  plan    <instrument> <token> <out.json>                                       -> model Ord cells of brass_scan.py (CC11 50/80/110, same pitches)
  merge   <ircam ord render> <variant render> <out dir>                         -> render dir with the IRCAM cells of the scan and the variant's model
          cells (symlinked wavs), input of brass_eq_match.py
  analyse <instrument> <ircam ord render> <merged dir>... -- <out.json>         -> per variant: IRCAM - model level per CC (paired per note), matching EQ
          (brass_eq_match.py) gains and residual over the fitted bands, total correction (sum of |gain|)
  phrase  <instrument> <socket> <token> <out dir>                                -> the same dry phrase played by one token (a model variant or the IRCAM
          Classical part), through a one-part performer defined on the fly"""
import json, os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); R = os.environ.get("BRASS_REPO") or os.path.dirname(os.path.dirname(HERE));
sys.path.insert(0, HERE + "/.."); sys.path.insert(0, HERE)   # R / BRASS_REPO: worktree holding the instrument's profiles (phrase)
from brass_ks import INSTR
PY = sys.executable
VARIANTS = {   # token -> template preset (ProgramPath); "M1" = the state already in the live engine (horn only)
 "horn": {"V_Hn_1": "M1", "V_Hn_T1": "$VBrass-FrenchHorn-1.ufs/Presets/French Horn 1.uvip", "V_Hn_T2": "$VBrass-FrenchHorn-2.ufs/Presets/French Horn 2.uvip",
          "V_Hn_T3": "$VBrass-FrenchHorn-3.ufs/Presets/French Horn 3.uvip", "V_Hn_T4": "$VBrass-FrenchHorn-4.ufs/Presets/French Horn 4.uvip",
          "V_Hn_Trpl": "$VBrass-TripleHorn.ufs/Presets/Triple Horn.uvip"},
 "asax": {"V_ASax_T1": "$VHorns-AltoSaxophones.ufs/Presets/Alto Sax.uvip", "V_ASax_T2": "$VHorns-AltoSaxophones.ufs/Presets/Alto Sax 2.uvip"},
 "trumpet": {"V_Tpt_T1": "$VHorns-Trumpet.ufs/Presets/Trumpet 1.uvip", "V_Tpt_T2": "$VHorns-Trumpet.ufs/Presets/Trumpet 2.uvip"},
 "trombone": {"V_Tbn_T1": "$VHorns-Trombone.ufs/Presets/Trombone 1.uvip", "V_Tbn_T2": "$VHorns-Trombone.ufs/Presets/Trombone 2.uvip",
              "V_Tbn_Valve": "$VHorns-ValveTrombone.ufs/Presets/Valve Trombone.uvip"},
}
PHRASE = {"horn": 53, "asax": 61, "trumpet": 64, "trombone": 53}   # phrase tonic

def states(ins, vep, tpl, sd):
    import brass_states as B
    sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1"); import uvi_state as U
    m = B.multis(vep)
    for tok, pre in VARIANTS[ins].items():
        if pre == "M1": continue
        x = B.channel1(m[pre]); U.build(tpl, x, f"{sd}/{tok}.state.orig.json", tok)
        subprocess.run([PY, f"{R}/scripts/brass_cc_map.py", f"{sd}/{tok}.state.orig.json", f"{sd}/{tok}.state.json"], check=True)
        h = re.search(r'<ScriptProcessor Name="EventProcessor0"[^>]*>', x).group(0)
        print(tok, pre.rsplit("/", 1)[1], dict(re.findall(r' (micvols\d|eq\d|autoVibOn|reverbAmount)="([^"]*)"', h)))

def merge(ir, var, out):
    os.makedirs(out, exist_ok=True); a = json.load(open(ir + "/index.json")); b = json.load(open(var + "/index.json"))
    cells = [c for c in a["cells"] if c["id"].startswith("I|")] + [c for c in b["cells"] if c["id"].startswith("M|")]
    for d, k in ((ir, "I|"), (var, "M|")):      # each token's wav from the render its cells come from (the M1 horn token exists in both)
        for t in {c["token"] for c in cells if c["id"].startswith(k)}:
            if not os.path.exists(f"{out}/{t}.wav"): os.symlink(f"{d}/{t}.wav", f"{out}/{t}.wav")
    json.dump(dict(a, cells=cells), open(out + "/index.json", "w"))

def analyse(ins, ir, dirs, out):
    import numpy as np
    sys.path.insert(0, HERE + "/../timbre"); from lib import read_wav
    def levels(d):
        ix = json.load(open(d + "/index.json")); sr = ix["sr"]; W = {}; L = {}
        for c in ix["cells"]:
            if c["token"] not in W: W[c["token"]] = read_wav(f"{d}/{c['token']}.wav").mean(1)
            x = W[c["token"]][c["on"] + int(.3 * sr):c["on"] + int(1.3 * sr)]; L[c["id"]] = float(10 * np.log10(np.mean(x ** 2) + 1e-18))
        return L
    res = {}
    for d in dirs:
        L = levels(d); tok = next(c["token"] for c in json.load(open(d + "/index.json"))["cells"] if c["id"].startswith("M|"))
        lv = {}
        for cc in (50, 80, 110):
            pr = [(L[k], L[k.replace("M|", "I|", 1)]) for k in L if k.startswith("M|") and k.endswith(f"|{cc}") and k.replace("M|", "I|", 1) in L]
            pr = [(m, i) for m, i in pr if m > -90 and i > -90]; lv[cc] = round(float(np.mean([i - m for m, i in pr])), 1)
        eqf = d + "/eq.json"; subprocess.run([PY, HERE + "/brass_eq_match.py", ins, d, eqf], check=True, capture_output=True)
        e = json.load(open(eqf)); cen = np.array(e["centers"]); lo = {"horn": 55, "asax": 130, "trumpet": 165, "trombone": 55}[ins]; w = (cen >= lo) & (cen < 13000)
        H = np.array(e["target"]); F = np.array(e["fit"])
        span = round(float(np.mean([L[k] for k in L if k.startswith("M|") and k.endswith("|110") and L[k] > -90]) - np.mean([L[k] for k in L if k.startswith("M|") and k.endswith("|50") and L[k] > -90])), 1)
        res[tok] = {"ircam_minus_model": lv, "model_span_50_110": span, "eq": e["sections"], "eq_total_abs_db": round(sum(abs(s["gain_db"]) for s in e["sections"]), 1),
                    "residual_before": round(float(np.sqrt(np.mean(H[w] ** 2))), 2), "residual_after": round(float(np.sqrt(np.mean((H - F)[w] ** 2))), 2),
                    "bands": {f"{c:.0f}": round(float(h), 1) for c, h in zip(cen, H)}}
        print(tok, lv, "span", span, "EQ sum", res[tok]["eq_total_abs_db"], "residual", res[tok]["residual_before"], "->", res[tok]["residual_after"])
    json.dump(res, open(out, "w"), indent=1)

def phrase(ins, sock, tok, out):
    import brass_play as BP
    from brass_play import N, M, mp, mf, f_, p_, pp
    BP.setup(ins); I = INSTR[ins]; c = PHRASE[ins]
    prof = json.load(open(f"{R}/profiles/" + (f"as_{ins}_modelled.profile.json" if tok.startswith("V_") else f"ircam_solo2_{ins}_cls.profile.json")))
    from lib import Engine
    Engine(sock).call({"cmd": "performer.define", "name": "varcmp", "leader": tok, "channel": 1, "default": "Ord", "parts": [{"token": tok, "profile": prof}],
                       "init": [{"controller": 11, "value": 80}]})
    BP.CFG.update(model=tok if tok.startswith("V_") else "_none_", perf="varcmp", tokens=[tok])
    if not tok.startswith("V_"): BP.CFG["setup"] = {}; BP.CFG["part"] = {"Ord": tok}
    def piece():
        t = .5
        for k, (dp, dur) in enumerate([(0, .6), (4, .6), (7, 1.4), (5, .5), (4, .5), (9, 1.8), (7, .5), (5, .5), (4, .5), (2, 1.2), (0, 2.4)]):
            N(t, c + dp, dur + .04, "Ord", [(0, mp + 8 * (k < 6)), (1, mp + 4 * (k < 6))], vel=64); t += dur
        t += .6; t = N(t, c + 7, 4.0, "Ord", [(0, pp), (.6, f_), (1, p_)], vel=50) + .4
        for k, dp in enumerate((0, 4, 7, 12, 7, 4, 0)): N(t + k * .25, c + dp, .2, "Ord", f_, vel=100, cc17=100)
        return t + 7 * .25 + 1.5
    sys.argv = [sys.argv[0], sock, out]; BP.run(piece)

if __name__ == "__main__":
    a = sys.argv
    if a[1] == "states": states(*a[2:6])
    elif a[1] == "plan":
        import brass_scan as S; p = S.plan(a[2], "ord"); p["cells"] = [dict(c, token=a[3]) for c in p["cells"] if c["id"].startswith("M|")]; json.dump(p, open(a[4], "w"))
    elif a[1] == "merge": merge(*a[2:5])
    elif a[1] == "analyse": i = a.index("--"); analyse(a[2], a[3], a[4:i], a[i + 1])
    elif a[1] == "phrase": phrase(*a[2:6])
