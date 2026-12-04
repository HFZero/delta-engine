# Generates the clarinet library profiles and performers/clarinet_1.performer.json from the oboe ones (same scheme, clarinet keyswitch numbers).
# Keyswitch notes: IRCAM Solo Instruments 2 "07 Clarinet in Bb" preset layer names (C1 = 36), read from the loaded presets 2026-12-04 (= manual p.16-17).
# Level trims come from scripts/timbre/data/clarinet_scan.json (scripts/demo/clarinet_scan.py), see the rule below.
import json, os
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def load(n): return json.load(open(f"{R}/profiles/{n}.profile.json"))
def tech(id, path, note, extra=None):
    t = {"id": id, "path": path, "support": "native", "select": {"method": "keyswitch", "note": note}, "overlap": "global_state"}
    if extra: t["note"] = extra
    return t
P = "PROPOSED token (not in Master Registry v1.9.0)."
KS = {
 "cls": ("Cls", "Classical", [("ordinario","Ord",36,None),("sforzando","sfz",37,None),("staccato","Stac",38,None),("flutter","Flz",39,"IRCAM 'Flatterzunge'."),
         ("trill_min2","Trill",40,"Trill of a minor second."),("trill_maj2","TrillMaj2",41,P+" Trill of a major second."),
         ("fixed_0_5s","Fixed05",42,P+" fixed duration 0.5 s, not mapped in the performer"),("fixed_1s","Fixed1",43,P+" fixed duration 1 s, not mapped in the performer"),
         ("fortepiano","sfp",44,"IRCAM 'Fortepiano'.")]),
 "ext": ("Ext", "Extended", [("aeolian_ordinario","AeolTone_Ord",36,P+" Aeolian & Ordinario: breath tone blended with ordinario (AeolTone + Ord)."),
         ("quartertones","QtrTone",37,"Quartertones ordinario."),("multiphonics","Mphon",38,P+" Multiphonics menu (the preset's default menu entry; 35 multiphonics in the menu)."),
         ("key_click","KeyC",39,None)]),
 "trns": ("Trns", "Transitions", [("ordinario_t","OrdT",36,P+" Ordinario of the Transitions preset."),("crescendo","cresc",37,None),("crescendo_decrescendo","swell",38,None),
         ("decrescendo","dim",39,None),("gliss_slow","GlissSlow",40,P+" Glissando slow (menu: target interval; Gliss is in the registry, the speed variants are not)."),
         ("gliss_med","GlissMed",41,P+" Glissando medium (menu)."),("gliss_fast","GlissFast",42,P+" Glissando fast (menu).")]),
}
for k, (C, name, ts) in KS.items():
    d = load(f"ircam_solo2_oboe_{k}")
    d["profile_id"] = f"ircam.solo2.clarinet.{k}"; d["key"]["I"] = ["BbCl"]
    d["label"] = f"IRCAM Solo Instruments 2, Clarinet in Bb, {name} (UVI preset '_Clarinet {name} KS Wheel')"
    d["expression"]["vibrato"]["note"] = "The clarinet samples have no vibrato control. Composer CC1 (vibrato) is dropped for this part, because CC1 is its dynamics."
    d["techniques"] = [tech(*t) for t in ts]
    d["provenance"] = {"sources": ["IRCAM Solo Instruments 2 manual p.16-17", "layer names of the loaded presets (engine state IR_Cl_*, 2026-12-04)"], "verified_by_owner": False,
                       "unverified": ["Keyswitch numbers from the layer names (C1=36); heard-checked by level only."]}
    json.dump(d, open(f"{R}/profiles/ircam_solo2_clarinet_{k}.profile.json", "w"), indent=2)
m = load("as_oboe_modelled")
m["profile_id"] = "as.clarinet.modelled"; m["key"]["I"] = ["BbCl"]
m["label"] = "Acoustic Samples VWinds Bb Clarinet V2 (physically modelled, UVI Workstation), token V_Cl_1"
m["provenance"] = {"sources": ["V_Cl_1 state mapped with scripts/clarinet_cc_map.py (2026-12-04)"], "verified_by_owner": False,
                   "unverified": ["CC ranges assumed as on the flute/oboe; EQ CC88-90 not measured on the clarinet."]}
m["expression"]["dynamics"]["note"] = "CC11 = wind of the script (the clarinet preset ships windCC 11)."
m["expression"]["vibrato"]["note"] = "CC1 = vibrato amount (the clarinet preset ships vibratoCC 1). The preset's auto vibrato is on (autoVibOn 2): a classical clarinet plays without vibrato, keep CC1 at 0 unless wanted."
m["mics"]["note"] = "Mic 1-3 on CC109-111 (the clarinet script has 3 mics, CC112 free), virtual space mics level on CC113. Preset: mic 1 only (close)."
json.dump(m, open(f"{R}/profiles/as_clarinet_modelled.profile.json", "w"), indent=2)
perf = {"name": "clarinet_1", "leader": "V_Cl_1", "channel": 1, "default": "Ord",
        "parts": [{"token": "V_Cl_1", "profilePath": "../profiles/as_clarinet_modelled.profile.json"},
                  {"token": "IR_Cl_Cls", "profilePath": "../profiles/ircam_solo2_clarinet_cls.profile.json"},
                  {"token": "IR_Cl_Ext", "profilePath": "../profiles/ircam_solo2_clarinet_ext.profile.json"},
                  {"token": "IR_Cl_Trns", "profilePath": "../profiles/ircam_solo2_clarinet_trns.profile.json"}],
        "init": [{"controller": 11, "value": 80}]}

# Level trims (dB, <= 0) per technique, engine-owned. Rule (as the oboe): every IRCAM technique gets GLOBAL = -(IRCAM Ord - model at CC 80, paired per note,
# rounded to 0.5 dB); techniques measured louder than IRCAM Ord at the same note get the excess on top, quieter ones (air, clicks, stac) keep their natural softness.
# EXTRA: KeyC peaks only ~8 dB under the sustained Ord (scan); key clicks in the flute reference recordings sit ~15 dB under the tone
# (docs/TIMBRE_MATCH.md stage 7b), so -7 dB more. Estimate, to be judged by ear.
EXTRA = {"KeyC": -7.0}
SCAN = f"{R}/scripts/timbre/data/clarinet_scan.json"
if os.path.exists(SCAN):
    sc = json.load(open(SCAN)); GLOBAL = -round(2 * sc["ord"]["80"]["ircam_minus_model_mean"]) / 2
    for part in perf["parts"][1:]:
        k = {"IR_Cl_Cls": "cls", "IR_Cl_Ext": "ext", "IR_Cl_Trns": "trns"}[part["token"]]; trims = {}
        for t in KS[k][2]:
            o = sc["techniques"].get(t[1], {}).get("offset_db")
            if t[1] in ("Fixed05", "Fixed1"): continue
            trims[t[0]] = round(2 * (GLOBAL - max(0.0, o if o is not None else 0.0) + EXTRA.get(t[1], 0.0))) / 2
        part["level_trim_db"] = trims
json.dump(perf, open(f"{R}/performers/clarinet_1.performer.json", "w"), indent=2)
print("ok")
