# Generates the double bass library profiles and performers/contrabass_1.performer.json (model SM_Cb_Solo + 22 IRCAM parts).
# Techniques: scripts/contrabass_ks.py. Level trims: scripts/timbre/data/contrabass_scan.json (scripts/demo/contrabass_scan.py), rule as on the woodwinds:
# every IRCAM technique gets GLOBAL = -(IRCAM Ord - model at CC 80, paired per note, rounded to 0.5 dB); techniques measured louder than
# IRCAM Ord at the same note get the excess on top; quieter ones keep their natural softness. EXTRA = per-technique corrections by ear.
import copy, json, os, sys
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, R + "/scripts")
from contrabass_ks import IRCAM, SM_TOKEN, SM_KS, SM_CC
TRNS = ("cresc", "press", "pont", "tasto", "trem", "pota", "chrom")  # IR_Cb_<Key> -> key
PROP = "PROPOSED token (not in technique_notation.json / Master Registry v1.9.0)."

def note_of(prop, note):
    s = " ".join(x for x in ((PROP if prop else None), note) if x)
    return s or None

base = json.load(open(f"{R}/profiles/ircam_solo2_bassoon_cls.profile.json"))
parts = [{"token": SM_TOKEN, "profilePath": "../profiles/sm_contrabass_solo.profile.json"}]
for tok, (preset, ts) in IRCAM.items():
    k = tok.split("_", 2)[2].lower(); d = copy.deepcopy(base)
    d["profile_id"] = f"ircam.solo2.contrabass.{k}"; d["key"]["I"] = ["Cb"]; d["key"]["C"] = ["Cls" if k in ("cls", "mute") else "Trns" if k in TRNS else "Ext"]
    d["label"] = f"IRCAM Solo Instruments 2, Contrabass, preset '{preset}' (01 Contrabass), token {tok}"
    d["provenance"] = {"sources": ["IRCAM Solo Instruments 2 manual (Contrabass)", "program XML and layer names from the Owner's VEP template AS_IR2_marzec.vep64 (copy), scripts/contrabass_states.py"],
                       "verified_by_owner": False, "unverified": ["Keyswitch numbers from the layer names (C0 = 24); level scan only, not judged by ear."]}
    d["expression"]["vibrato"]["note"] = "Sampled vibrato (Ord) or non vibrato layers; no vibrato control. Composer CC1 (vibrato) is dropped for this part, because CC1 is its dynamics."
    tl = []
    for tid, path, ks, prop, n in ts:
        t = {"id": tid, "path": path, "support": "native", "select": {"method": "keyswitch", "note": ks} if ks is not None else {"method": "always"},
             "overlap": "global_state" if ks is not None else "per_note"}
        nn = note_of(prop, n)
        if nn: t["note"] = nn
        tl.append(t)
    d["techniques"] = tl
    if "by String" in preset:
        d["techniques"][0]["note"] = (d["techniques"][0].get("note", "") + " The preset picks the string by pitch.").strip()
    json.dump(d, open(f"{R}/profiles/ircam_solo2_contrabass_{k}.profile.json", "w"), indent=2)
    parts.append({"token": tok, "profilePath": f"../profiles/ircam_solo2_contrabass_{k}.profile.json"})

m = json.load(open(f"{R}/profiles/as_bassoon_modelled.profile.json"))
m.update(profile_id="sm.contrabass.solo", kind="modelled", label="Samplemodeling Solo Strings v2.0.4, Double Bass Solo (Kontakt 8, nki 'Double Bass Solo v. 2.0.4'), token SM_Cb_Solo")
m["key"] = {"V": "SM", "L": "SCE", "I": ["Cb"], "S": ["Solo"]}
m["provenance"] = {"sources": ["Samplemodeling manual v2.0.4 p.19-23, 41-46; Controller (CC) list.pdf", "Kontakt state SM_So_DB_01 from the Owner's VEP template SM_Strings.vep64 (copy), scripts/sm_vep_state.py"],
                   "verified_by_owner": False, "unverified": ["Keyswitch latching and the reset-before rule checked by render only."]}
m["expression"]["dynamics"]["note"] = "CC11 = expression (pp..ff, Harmonic Alignment); 60-70 comfortable, 90-95 high. The instrument does not play before it has received CC11 (performer init)."
m["expression"]["vibrato"]["note"] = "CC1 = vibrato intensity; CC19 rate, CC23 delay (setup in scripts/violin_cc_map.py, same controllers for the double bass)."
m["mics"] = {"scheme": "none", "note": "Anechoic recording, no microphones: composer CC109-113 are dropped. The script's early reflections (CC29) give the radiation pattern. Do not send the scheme's EQ CC88-90: CC90 is the harmonics formant shift here.", "channels": []}
m["transpose"] = {"note": "Keys sound an octave lower than played in the factory instrument (manual: key range B0..E4, sounding B-1..E3). The state sets the script's Transpose knob (host parameter 3) to +12 st, so the keys are sounding pitch like the IRCAM parts; the keyswitches move with it to C-1 = 12."}
m["load"] = {"residency": "resident", "note": "Kontakt 8 state SM_Cb_Solo.state.json in the engine state directory; samples stream from Samples_4TB."}
tl = []
for tid, path, ks, prop, n in SM_KS:
    sel = {"method": "keyswitch", "note": ks, "velocity": 127}
    if ks != 12: sel["before"] = 12
    t = {"id": tid, "path": path, "support": "native", "select": sel, "overlap": "global_state"}
    nn = note_of(prop, n)
    if nn: t["note"] = nn
    tl.append(t)
for tid, path, cc, val, reset, prop, n in SM_CC:
    tl.append({"id": tid, "path": path, "support": "native", "select": {"method": "controller", "target": {"type": "cc", "number": cc, "name": "attack type"}, "value": val, "reset": reset},
               "overlap": "per_note", "note": note_of(prop, n)})
m["techniques"] = tl
json.dump(m, open(f"{R}/profiles/sm_contrabass_solo.profile.json", "w"), indent=2)

perf = {"name": "contrabass_1", "leader": SM_TOKEN, "channel": 1, "default": "Ord", "parts": parts, "init": [{"controller": 11, "value": 70}, {"controller": 1, "value": 40}]}
EXTRA = {}
SCAN = f"{R}/scripts/timbre/data/contrabass_scan.json"
if os.path.exists(SCAN):
    sc = json.load(open(SCAN)); g = sc["ord"]["80"]["ircam_minus_model_mean"]
    if g is not None:
        GLOBAL = -round(2 * g) / 2
        for part in perf["parts"][1:]:
            trims = {}
            for tid, path, *_ in IRCAM[part["token"]][1]:
                o = sc["techniques"].get(path, {}).get("offset_db")
                trims[tid] = min(0.0, round(2 * (GLOBAL - max(0.0, o if o is not None else 0.0) + EXTRA.get(path, 0.0))) / 2)
            part["level_trim_db"] = trims
json.dump(perf, open(f"{R}/performers/contrabass_1.performer.json", "w"), indent=2)
print("ok", len(parts), "parts")
