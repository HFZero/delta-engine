#!/usr/bin/env python3
"""Derive scripts/texture_levels.json (per-patch gain of the texture performers, per register group) from the in-hall
measurement on M1 2026-12-15 (docs/measurements/texture_levels_{hi,lo}_2026-12-15.json; DELTA-Agent-Lab
string-sections/textures-level/patches.py).

Measurement: master RMS in the hall (Elbphilharmonie), velocity 90, composer CC11 90. hi = section_vln1 triad G4-B4-D5,
lo = section_vc triad C3-E3-G3. Long patches are compared with the SM Ord triad, short ones with SM Spic, plucked ones
with SM Pizz (same arpeggio). Gains in force during the measurement: Frozen 10.5, Intimate -4, Liikkuva Hi -1.5, Lo -6.5.

Owner rule 2026-12-15 (variant C): a texture sits below the ordinary technique, about 9 dB under SM Ord (short: under SM
Spic); a plucked texture matches SM Pizz. Patches that are quiet by nature (harmonics, col legno shorts) keep their
distance to the library: they get the median gain of the other patches of the same kind instead of being pulled up.
"""
import json, os, statistics

HERE = os.path.dirname(os.path.abspath(__file__))
MEAS = os.path.join(HERE, "..", "docs", "measurements", "texture_levels_{}_2026-12-15.json")
GAIN_THEN = {"FS": 10.5, "IS": -4.0, "LIK_Hi": -1.5, "LIK_Lo": -6.5}
TARGET = {"long": -9.0, "short": -9.0, "pluck": 0.0}
KEEP = ("_Harm", "_Sht_CL")   # quiet by nature, token suffix: keep the library proportion (IS_Lng_Harm, LIK_*_Harm, FS_Sht_CL, IS_Sht_CL)
LIMIT = (-24.0, 24.0)


def lib(tok):
    return "LIK_Hi" if tok.startswith("LIK_Hi") else "LIK_Lo" if tok.startswith("LIK_Lo") else tok[:2]


def keep(tok):
    return tok.endswith(KEEP)


out = {"source": "docs/measurements/texture_levels_{hi,lo}_2026-12-15.json, scripts/make_texture_levels.py", "target_db": TARGET,
       "groups": {}}
for g in ("hi", "lo"):
    m = json.load(open(MEAS.format(g)))
    ref = {r["kind"]: r["rms"] for r in m["res"] if r["perf"] == "ref"}
    rows = [r for r in m["res"] if not r["perf"].startswith("ref")]
    gains = {}
    for r in rows:
        d = r["rms"] - ref[r["kind"]]
        gains[r["token"]] = {"kind": r["kind"], "measured_db": round(d, 1), "gain_then": GAIN_THEN[lib(r["token"])],
                             "level_offset_db": round(GAIN_THEN[lib(r["token"])] + TARGET[r["kind"]] - d, 1)}
    for tok, v in gains.items():
        if keep(tok) or v["measured_db"] < -60:   # silent in this register too
            sib = [w["level_offset_db"] for t, w in gains.items() if lib(t) == lib(tok) and w["kind"] == v["kind"] and not keep(t)
                   and w["measured_db"] > -60]
            v["level_offset_db"] = round(statistics.median(sib), 1)
            v["note"] = "kept library proportion (median gain of its kind)"
        lo, hi = LIMIT
        if not lo <= v["level_offset_db"] <= hi:
            v["note"] = f"clamped from {v['level_offset_db']}"
            v["level_offset_db"] = max(lo, min(hi, v["level_offset_db"]))
    # the low group plays its own Frozen / Intimate instances (tokens FS_Lo_*, IS_Lo_*); Liikkuva has its own Lo patches
    if g == "lo":
        gains = {(t[:3] + "Lo_" + t[3:] if lib(t) in ("FS", "IS") else t): v for t, v in gains.items()}
    out["groups"][g] = {"section": m["section"], "triad": m["triad"], "reference_rms": ref,
                        "tokens": {t: v for t, v in gains.items() if not (g == "hi" and t.startswith("LIK_Lo"))}}
# Pass 2: the textures measured again in a test engine with these gains and the split seats (high set over violins I / II and
# violas, low set over cellos and basses; start-m1-performer.sh TEXSEAT). Each patch is moved by the remaining error.
SEATED = os.path.join(HERE, "..", "docs", "measurements", "texture_levels_{}_seated1_2026-12-15.json")
for g in ("hi", "lo"):
    if not os.path.exists(SEATED.format(g)):
        continue
    m = json.load(open(SEATED.format(g)))
    ref = {r["kind"]: r["rms"] for r in m["res"] if r["perf"] == "ref"}
    toks = out["groups"][g]["tokens"]
    for r in m["res"]:
        v = toks.get(r["token"])
        if r["perf"].startswith("ref") or v is None:
            continue
        d = r["rms"] - ref[r["kind"]]
        v["seated1_db"] = round(d, 1)
        if "note" not in v:
            v["level_offset_db"] = round(max(-24.0, min(24.0, v["level_offset_db"] + TARGET[r["kind"]] - d)), 1)
    for tok, v in toks.items():
        if v.get("note", "").startswith("kept"):
            sib = [w["level_offset_db"] for t, w in toks.items() if lib(t) == lib(tok) and w["kind"] == v["kind"] and "note" not in w]
            if sib:
                v["level_offset_db"] = round(statistics.median(sib), 1)
# Pass 3 (Owner 2026-12-15 after the variant C page: "cellos, IS pizz too quiet"): docs/measurements/is_lo_pizz_{a,b}_2026-12-15.json,
# SM vs Intimate low pizzicato in the test engine, single notes v64 / 90 / 110 and an arpeggio, two takes. Cellos at v90: Intimate
# -1.4 (page take) to +2.1 dB against SM, the arpeggio takes vary by 3.5 dB (round robins); SM grows faster with velocity (v110:
# Intimate 2.5 dB under). +2 dB puts the quietest cello take at about +0.5 dB; basses are then about 9 dB over SM (one patch
# serves both sections).
ADJUST = {"lo": {"IS_Lo_Pizz": 2.0}}
for g, adj in ADJUST.items():
    for tok, db in adj.items():
        v = out["groups"][g]["tokens"][tok]
        v["level_offset_db"] = round(v["level_offset_db"] + db, 1)
        v["adjust_db"] = db
# Basses' own Intimate pizzicato (IS_Bs_Pizz, performer intimate_strings_bs): starts from the cello value minus the measured 10 dB excess
# (docs/measurements/is_lo_pizz_after_2026-12-15.json: basses +10.4 dB over SM at v90).
lo_pizz = out["groups"]["lo"]["tokens"]["IS_Lo_Pizz"]
out["groups"]["bs"] = {"section": "section_db", "tokens": {"IS_Bs_Pizz": {"kind": "pluck", "level_offset_db": round(lo_pizz["level_offset_db"] - 10.0, 1),
                                                                        "note": "from IS_Lo_Pizz - 10 dB (measured excess in the basses)"}}}
# Pass 4 (Owner 2026-12-15, card "velocity curve"): Intimate pizzicato velocity curve and gain per group, fitted by
# scripts/fit_pizz_velocity.py from docs/measurements/is_pizz_velocity_2026-12-15.json (gains above were in force then).
FIT = json.load(open(os.path.join(HERE, "..", "docs", "measurements", "is_pizz_velocity_fit_2026-12-15.json")))
for g, tok in (("hi", "IS_Pizz"), ("lo", "IS_Lo_Pizz"), ("bs", "IS_Bs_Pizz")):
    v = out["groups"][g]["tokens"][tok]
    v["level_offset_db"] = round(v["level_offset_db"] + FIT[g]["gain_shift_db"], 1)
    v["velocity_curve"] = FIT[g]["velocity_curve"]
    v["predicted_is_minus_sm_db"] = FIT[g]["predicted_is_minus_sm"]
# Pass 5: measured again with the curves (docs/measurements/is_pizz_velocity_curve_2026-12-15.json, 3 takes): at v90 Intimate sat
# 1.0-2.5 dB under SM in all three groups; +2 dB puts v90 at about level (Owner: cello pizzicato must not be quieter).
for g, tok in (("hi", "IS_Pizz"), ("lo", "IS_Lo_Pizz"), ("bs", "IS_Bs_Pizz")):
    v = out["groups"][g]["tokens"][tok]
    v["level_offset_db"] = round(v["level_offset_db"] + 2.0, 1)
with open(os.path.join(HERE, "texture_levels.json"), "w") as f:
    json.dump(out, f, indent=1)
    f.write("\n")
for g, d in out["groups"].items():
    for t, v in d["tokens"].items():
        print(g, f"{t:38s} {v['kind']:5s} {v.get('measured_db', float('nan')):+7.1f} -> {v['level_offset_db']:+5.1f}", v.get("note", ""))
