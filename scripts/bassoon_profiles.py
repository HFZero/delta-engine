# Generates the bassoon library profiles and performers/bassoon_1.performer.json from the oboe ones (same scheme, bassoon keyswitch numbers).
# Keyswitch notes: IRCAM Solo Instruments 2 "08 Bassoon" preset layer names, read from the loaded presets 2026-12-04 (= manual p.18-19). The bassoon keyswitches
# sit an octave lower than the other woodwinds: C0 = 24 (verified by render: D#0 = 27 selects staccato). A#0 = 34 (Transitions: chromatic scale) is also
# the bassoon's lowest note Bb1, so Bb1 cannot be played on the Transitions part.
# Level trims come from scripts/timbre/data/bassoon_scan.json (scripts/demo/bassoon_scan.py), see the rule below.
import json, os
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def load(n): return json.load(open(f"{R}/profiles/{n}.profile.json"))
def tech(id, path, note, extra=None):
    t = {"id": id, "path": path, "support": "native", "select": {"method": "keyswitch", "note": note}, "overlap": "global_state"}
    if extra: t["note"] = extra
    return t
P = "PROPOSED token (not in Master Registry v1.9.0)."
KS = {
 "cls": ("Cls", "Classical", [("ordinario","Ord",24,None),("vibrato","Vib",25,P+" Sampled vibrato (IRCAM 'Vibrato'); as on the oboe."),("sforzando","sfz",26,None),("staccato","Stac",27,None),
         ("flutter","Flz",28,"IRCAM 'Flatterzunge'."),("trill_min2","Trill",29,"Trill of a minor second."),("trill_maj2","TrillMaj2",30,P+" Trill of a major second."),
         ("fixed_0_5s","Fixed05",31,P+" fixed duration 0.5 s, not mapped in the performer"),("fixed_1s","Fixed1",32,P+" fixed duration 1 s, not mapped in the performer"),
         ("fortepiano","sfp",33,"IRCAM 'Fortepiano'.")]),
 "ext": ("Ext", "Extended", [("mute_ordinario","MuteOrd",24,P+" Muted ordinario (as on the oboe)."),("quartertones","QtrTone",25,"Quartertones ordinario."),
         ("harmonic_fingering","NH",26,"IRCAM 'Harmonic Fingering' (as on the oboe)."),("multiphonics","Mphon",27,P+" Multiphonics menu (the preset's default menu entry)."),
         ("blow_without_reed","BlowNoReed",28,P+" Blowing without the reed (as on the oboe).")]),
 "trns": ("Trns", "Transitions", [("ordinario_t","OrdT",24,P+" Ordinario of the Transitions preset."),("crescendo","cresc",25,None),("crescendo_decrescendo","swell",26,None),
         ("decrescendo","dim",27,None),
         ("throat_gliss_down_slow","ThroatGlissDnSlow",28,P+" Throat glissando down, slow (Gliss is in the registry, the throat/direction/speed variants are not)."),
         ("throat_gliss_down_med","ThroatGlissDnMed",29,P+" Throat glissando down, medium."),("throat_gliss_down_fast","ThroatGlissDnFast",30,P+" Throat glissando down, fast."),
         ("throat_gliss_up_slow","ThroatGlissUpSlow",31,P+" Throat glissando up, slow."),("throat_gliss_up_med","ThroatGlissUpMed",32,P+" Throat glissando up, medium."),
         ("throat_gliss_up_fast","ThroatGlissUpFast",33,P+" Throat glissando up, fast."),
         ("chromatic_scale","ChromScale",34,P+" Chromatic scale gesture (registry Chrom is a harmony token, not a technique). Keyswitch A#0 = 34 = Bb1.")]),
}
for k, (C, name, ts) in KS.items():
    d = load(f"ircam_solo2_oboe_{k}")
    d["profile_id"] = f"ircam.solo2.bassoon.{k}"; d["key"]["I"] = ["Bsn"]
    d["label"] = f"IRCAM Solo Instruments 2, Bassoon, {name} (UVI preset '_Bassoon {name} KS{'' if k == 'trns' else ' Wheel'}')"
    d["expression"]["vibrato"]["note"] = "The bassoon samples have no vibrato control (the Classical preset has a sampled 'Vibrato' layer, token Vib). Composer CC1 (vibrato) is dropped for this part, because CC1 is its dynamics."
    d["techniques"] = [tech(*t) for t in ts]
    d["provenance"] = {"sources": ["IRCAM Solo Instruments 2 manual p.18-19", "layer names of the loaded presets (engine state IR_Bn_*, 2026-12-04)"], "verified_by_owner": False,
                       "unverified": ["Keyswitch numbers from the layer names (C0=24, render-checked on Stac); others heard-checked by level only."]}
    json.dump(d, open(f"{R}/profiles/ircam_solo2_bassoon_{k}.profile.json", "w"), indent=2)
m = load("as_oboe_modelled")
m["profile_id"] = "as.bassoon.modelled"; m["key"]["I"] = ["Bsn"]
m["label"] = "Acoustic Samples VWinds Bassoon V2 (physically modelled, UVI Workstation), token V_Bn_1"
m["provenance"] = {"sources": ["V_Bn_1 state mapped with scripts/bassoon_cc_map.py (2026-12-04)"], "verified_by_owner": False,
                   "unverified": ["CC ranges assumed as on the flute/oboe/clarinet; EQ CC88-90 not measured on the bassoon."]}
m["expression"]["dynamics"]["note"] = "CC11 = wind of the script (the bassoon preset ships windCC 11)."
m["expression"]["vibrato"]["note"] = "CC1 = vibrato amount (the bassoon preset ships vibratoCC 1). The preset's auto vibrato is on (autoVibOn 2); bassoonists use a light vibrato on long tones."
m["mics"]["note"] = "Mic 1-3 on CC109-111 (the bassoon script has 3 mics, CC112 free), virtual space mics level on CC113. Preset: mic 1 only (close). Producer EQ of the preset: low shelf eq1 -16.4 dB below 350 Hz."
json.dump(m, open(f"{R}/profiles/as_bassoon_modelled.profile.json", "w"), indent=2)
perf = {"name": "bassoon_1", "leader": "V_Bn_1", "channel": 1, "default": "Ord",
        "parts": [{"token": "V_Bn_1", "profilePath": "../profiles/as_bassoon_modelled.profile.json"},
                  {"token": "IR_Bn_Cls", "profilePath": "../profiles/ircam_solo2_bassoon_cls.profile.json"},
                  {"token": "IR_Bn_Ext", "profilePath": "../profiles/ircam_solo2_bassoon_ext.profile.json"},
                  {"token": "IR_Bn_Trns", "profilePath": "../profiles/ircam_solo2_bassoon_trns.profile.json"}],
        "init": [{"controller": 11, "value": 80}]}

# Level trims (dB, <= 0) per technique, engine-owned. Rule (as the oboe): every IRCAM technique gets GLOBAL = -(IRCAM Ord - model at CC 80, paired per note,
# rounded to 0.5 dB); techniques measured louder than IRCAM Ord at the same note get the excess on top, quieter ones (air, clicks, stac) keep their natural softness.
# EXTRA: per-technique corrections by ear (none so far; the bassoon has no key-click layer).
EXTRA = {}
SCAN = f"{R}/scripts/timbre/data/bassoon_scan.json"
if os.path.exists(SCAN):
    sc = json.load(open(SCAN)); GLOBAL = -round(2 * sc["ord"]["80"]["ircam_minus_model_mean"]) / 2
    for part in perf["parts"][1:]:
        k = {"IR_Bn_Cls": "cls", "IR_Bn_Ext": "ext", "IR_Bn_Trns": "trns"}[part["token"]]; trims = {}
        for t in KS[k][2]:
            o = sc["techniques"].get(t[1], {}).get("offset_db")
            if t[1] in ("Fixed05", "Fixed1"): continue
            trims[t[0]] = round(2 * (GLOBAL - max(0.0, o if o is not None else 0.0) + EXTRA.get(t[1], 0.0))) / 2
        part["level_trim_db"] = trims
json.dump(perf, open(f"{R}/performers/bassoon_1.performer.json", "w"), indent=2)
print("ok")
