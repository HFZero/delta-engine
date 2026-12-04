# Generates the oboe library profiles and performers/oboe_1.performer.json from the flute ones (same scheme, oboe keyswitch numbers).
# Keyswitch notes: IRCAM Solo Instruments 2 oboe preset layer names (C1 = 36, UVI naming), read from the loaded presets 2026-12-04.
import copy, json, os
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def load(n): return json.load(open(f"{R}/profiles/{n}.profile.json"))
def tech(id, path, note, extra=None):
    t = {"id": id, "path": path, "support": "native", "select": {"method": "keyswitch", "note": note}, "overlap": "global_state"}
    if extra: t["note"] = extra
    return t
P = "PROPOSED token (not in Master Registry v1.9.0)."
KS = {
 "cls": ("Cls", "Classical", [("ordinario","Ord",36,None),("vibrato","Vib",37,P),("sforzando","sfz",38,None),("staccato","Stac",39,None),
         ("flutter","Flz",40,None),("fortepiano","sfp",41,None),("trill_min2","Trill",42,None),("trill_maj2","TrillMaj2",43,P),
         ("fixed_0_5s","Fixed05",44,P+" fixed duration 0.5 s, not mapped in the performer"),("fixed_1s","Fixed1",45,P+" fixed duration 1 s, not mapped in the performer")]),
 "ext": ("Ext", "Extended", [("mute_ordinario","MuteOrd",36,P),("quartertones","QtrTone",37,None),("harmonic_fingering","NH",38,None),
         ("discolored_fingering","AltF",39,None),("double_trill_maj2","DblTrillMaj2",40,P),("double_trill_min2","DblTrillMin2",41,P),
         ("multiphonics","Mphon",42,P),("blow_without_reed","BlowNoReed",43,P),("kiss","Kiss",44,P),("key_click","KeyC",45,None)]),
 "trns": ("Trns", "Transitions", [("ordinario_t","OrdT",36,P),("crescendo","cresc",37,None),("crescendo_decrescendo","swell",38,None),
         ("decrescendo","dim",39,None),("lip_gliss_down_slow","LipGlissDnSlow",40,P),("lip_gliss_down_med","LipGlissDnMed",41,P),
         ("lip_gliss_down_fast","LipGlissDnFast",42,P),("chromatic","Chrom",43,None)]),
}
for k, (C, name, ts) in KS.items():
    d = load(f"ircam_solo2_flute_{k}")
    d["profile_id"] = f"ircam.solo2.oboe.{k}"; d["key"]["I"] = ["Ob"]
    d["label"] = f"IRCAM Solo Instruments 2, Oboe, {name} (UVI preset '_Oboe {name} KS Wheel')"
    d["expression"]["vibrato"]["note"] = "The oboe samples have no vibrato control. Composer CC1 (vibrato) is dropped for this part, because CC1 is its dynamics."
    d["techniques"] = [tech(*t) for t in ts if t[2] is not None]
    d["provenance"] = {"sources": ["IRCAM Solo Instruments 2 manual p.13-15", "layer names of the loaded presets (engine state IR_Ob_*, 2026-12-04)"], "verified_by_owner": False,
                       "unverified": ["Keyswitch numbers from the layer names (C1=36); heard-checked by level only."]}
    json.dump(d, open(f"{R}/profiles/ircam_solo2_oboe_{k}.profile.json", "w"), indent=2)
m = load("as_flute_modelled")
m["profile_id"] = "as.oboe.modelled"; m["key"]["I"] = ["Ob"]
m["label"] = "Acoustic Samples VWinds Oboe V2 (physically modelled, UVI Workstation), token V_Ob_1"
m["provenance"] = {"sources": ["V_Ob_1 state mapped with scripts/oboe_cc_map.py (2026-12-04)"], "verified_by_owner": False,
                   "unverified": ["CC map ranges measured only for CC88-90 (cut-only EQ shelves, CC127 = 0 dB); the rest assumed as on the flute."]}
m["expression"]["dynamics"]["note"] = "CC11 = wind of the script (windCC set to 11 by oboe_cc_map.py; the preset ships CC1)."
m["expression"]["vibrato"]["note"] = "CC1 = vibrato amount (vibratoCC set to 1 by oboe_cc_map.py)."
m["mics"]["note"] = "Mic 1-3 on CC109-111 (as the flute). Mic 4 and virtual space mics are not mapped on this state."
m["techniques"][1]["note"] = "Legato follows from overlapping notes in the script."
m["techniques"][2]["select"]["target"]["name"] = "flutter amount"
json.dump(m, open(f"{R}/profiles/as_oboe_modelled.profile.json", "w"), indent=2)
perf = {"name": "oboe_1", "leader": "V_Ob_1", "channel": 1, "default": "Ord",
        "parts": [{"token": "V_Ob_1", "profilePath": "../profiles/as_oboe_modelled.profile.json"},
                  {"token": "IR_Ob_Cls", "profilePath": "../profiles/ircam_solo2_oboe_cls.profile.json"},
                  {"token": "IR_Ob_Ext", "profilePath": "../profiles/ircam_solo2_oboe_ext.profile.json", "level_trim_db": {}},
                  {"token": "IR_Ob_Trns", "profilePath": "../profiles/ircam_solo2_oboe_trns.profile.json"}],
        "init": [{"controller": 11, "value": 80}]}
json.dump(perf, open(f"{R}/performers/oboe_1.performer.json", "w"), indent=2)

# Level trims (dB, <= 0) per technique, engine-owned. Rule: IRCAM Ord is ~10 dB louder than the modelled oboe at equal CC
# (measured 2026-12-04, producer EQ on: mean 14.8 / 11.1 / 9.7 dB at CC 50 / 80 / 110), so every IRCAM technique gets -10 dB;
# techniques measured louder than IRCAM Ord get the excess on top, quieter ones (air, clicks, stac) keep their natural softness.
GLOBAL = -10.0
OFF = json.load(open(f"{R}/scripts/timbre/data/oboe_tech_offsets.json"))
ID2TOKEN = {t[0]: t[1] for k in KS.values() for t in k[2]}
for part in perf["parts"]:
    if part["token"] == "V_Ob_1": continue
    k = {"IR_Ob_Cls": "cls", "IR_Ob_Ext": "ext", "IR_Ob_Trns": "trns"}[part["token"]]
    trims = {}
    for t in KS[k][2]:
        o = OFF.get(t[1])
        if o is None or t[1] in ("Fixed05", "Fixed1"): continue
        trims[t[0]] = round(2 * (GLOBAL - max(0.0, o))) / 2
    part["level_trim_db"] = trims
json.dump(perf, open(f"{R}/performers/oboe_1.performer.json", "w"), indent=2)
print("ok")
