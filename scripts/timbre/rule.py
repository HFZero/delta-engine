"""The fitted level/EQ rule for the modelled flute V_Fl_1 (stage 2): per-semitone level table (fit_level3.py -> level3.json) and global EQ (fit_eq.py -> eq.json).
cc(p, d) -> CC overrides for a note of pitch p (MIDI 60..84) at the IRCAM dynamic d (the CC1 value of the IRCAM instrument, 30..105)."""
import json, os
import numpy as np
DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data")
_L = json.load(open(f"{DATA}/" + os.environ.get("TIMBRE_LEVEL", "level3.json"))); _E = json.load(open(f"{DATA}/eq.json"))["global"]; DYN = _L["dyn"]
ALLM = {109: 127, 110: 127, 111: 127}; MIX = {109: 127, 110: 0, 111: 2}
def _p(p): return min(84, max(60, int(round(p))))
def mics(p): return ALLM if _L["curves"][str(_p(p))]["cfg"] == "all" else MIX
def cc11(p, d): return int(round(float(np.interp(min(DYN[-1], max(DYN[0], d)), DYN, _L["table"][str(_p(p))]))))
def cc_for_level(p, level_db, cfg=None):
    """wind CC giving the steady total-power level (dB, dry mono) at pitch p with mic config cfg ('mix'/'all', default the rule's); no extrapolation below the
    lowest calibrated wind (15): the wind response falls off steeply there"""
    c = _L["curves"][str(_p(p))]; cfg = cfg or c["cfg"]; w, y = c["winds"], c["levels_" + cfg]
    return int(round(float(np.interp(level_db, y, w))))
def cc(p, d, **over):
    r = {**mics(p), 11: cc11(p, d), 88: _E["cc88"], 90: _E["cc90"]}; r.update({int(k): v for k, v in over.items()}); return r
# short notes: IRCAM Stac level (0.4 s window) and the modelled short-minus-sustained offset (measured at CC17=100), per IRCAM dynamic.
# Residual error stays large (the modelled short note cannot go as quiet as IRCAM at low wind, see docs/TIMBRE_MATCH.md).
SHORT_T = {30: -30.2, 80: -25.5, 105: -23.9}; SHORT_D = {30: -0.8, 80: -3.9, 105: -5.2}
def short_cc(p, d):
    ks = sorted(SHORT_T); t = float(np.interp(d, ks, [SHORT_T[k] for k in ks])); o = float(np.interp(d, ks, [SHORT_D[k] for k in ks]))
    return cc(p, d, **{"11": cc_for_level(p, t - o), "17": 100})
# crescendo / diminuendo over 3 s as a linear CC11 ramp (chosen among 3 endpoint variants by envelope error against IRCAM Trns, plan_s3b.py)
def ramp(p, kind):
    """-> (cc dict without CC11, {"cc": 11, "from": a, "to": b}); cresc: wind of pp -> wind of f; dim: 127 -> wind of pp"""
    lo, hi = cc11(p, 30), cc11(p, 105); base = {k: v for k, v in cc(p, 80).items() if k != 11}
    return base, ({"cc": 11, "from": lo, "to": hi} if kind == "cresc" else {"cc": 11, "from": 127, "to": lo})
