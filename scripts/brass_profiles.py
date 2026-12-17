# Generates the library profiles and performers/<perf>.performer.json of a brass / saxophone performer (horn, asax, trumpet, trombone) from the
# oboe ones (same scheme), with the parts and keyswitches of scripts/brass_ks.py. Level trims come from scripts/timbre/data/<instr>_scan.json
# (scripts/demo/brass_scan.py), rule below.
#   python3 brass_profiles.py <instrument>
import json, os, sys
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); sys.path.insert(0, R + "/scripts")
from brass_ks import INSTR, ks_note
ins = sys.argv[1]; I = INSTR[ins]
def load(n): return json.load(open(f"{R}/profiles/{n}.profile.json"))
def tech(id, path, note, extra, ov="global_state"):
    t = {"id": id, "path": path, "support": "native", "overlap": ov,
         "select": {"method": "keyswitch", "note": note} if note is not None else {"method": "always"}}
    if extra: t["note"] = extra
    return t
perf = {"name": I["perf"], "leader": I["model"], "channel": 1, "default": "Ord",
        "parts": [{"token": I["model"], "profilePath": f"../profiles/as_{ins}_modelled.profile.json"}], "init": [{"controller": 11, "value": 80}]}
for tok, p in I["parts"].items():
    k = tok.split("_")[-1].lower()
    d = load(f"ircam_solo2_oboe_{p['C'].lower()}")
    d["profile_id"] = f"ircam.solo2.{ins}.{k}"; d["key"]["I"] = [I["I"]]; d["key"]["C"] = [p["C"]]
    d["label"] = f"IRCAM Solo Instruments 2, {I['name']}, preset '{p['preset'].rsplit('/', 1)[1][:-5]}', token {tok}"
    d["expression"]["vibrato"]["note"] = "Sampled vibrato or straight tone; no vibrato control. Composer CC1 (vibrato) is dropped for this part, because CC1 is its dynamics."
    moved = f" Keyswitches moved {p['move']} semitones in the engine state (scripts/ircam_ks_transpose.py, factory state kept as *.state.factory.json)." if p["move"] else ""
    d["provenance"] = {"sources": [f"IRCAM Solo Instruments 2 manual ({I['name']})", "program XML and layer names from the Owner's VEP template AS_IR2_marzec.vep64 (copy), scripts/brass_states.py"],
                       "verified_by_owner": False, "unverified": ["Keyswitch numbers from the layer names (C0 = 24); level scan only, not judged by ear." + moved]}
    d["techniques"] = [tech(t[0], t[1], ks_note(p, t[2]), t[3], "per_note" if t[2] is None else "global_state") for t in p["ks"]]
    json.dump(d, open(f"{R}/profiles/ircam_solo2_{ins}_{k}.profile.json", "w"), indent=2)
    perf["parts"].append({"token": tok, "profilePath": f"../profiles/ircam_solo2_{ins}_{k}.profile.json"})
m = load("as_oboe_modelled")
m["profile_id"] = f"as.{ins}.modelled"; m["key"]["I"] = [I["I"]]; m["label"] = I["model_label"]
m["provenance"] = {"sources": [f"{I['model']} state mapped with scripts/brass_cc_map.py (universal Acoustic Samples scheme, delta-m1 HORN_CONTROLS.md)"], "verified_by_owner": False,
                   "unverified": ["CC ranges assumed as on the flute / horn; EQ CC88-90 not measured on this instrument."]}
m["expression"]["dynamics"]["note"] = "CC11 = airflow (windCC 11, as the preset ships it)."
m["expression"]["vibrato"]["note"] = "CC1 = vibrato amount (vibratoCC 1, as the preset ships it); the script's glide control also listens to CC1 (glideCC 1, factory)."
m["mics"]["note"] = "Mic 1-4 on CC109-112, virtual space mics level on CC113 (kept 0). Mic mix of the preset as the Owner set it."
m["mics"]["channels"] = [{"name": f"Mic {i}", "composer_cc": 108 + i, "native": {"type": "cc", "number": 108 + i}} for i in (1, 2, 3, 4)]
m["load"]["note"] = f"Instrument state {I['model']}.state.json in the engine state directory."
for t in m["techniques"]:
    if t["path"] == "Flz": t["note"] = "CC15 flutter amount (DELTA CC map); CC15 = 0 for every other technique."
json.dump(m, open(f"{R}/profiles/as_{ins}_modelled.profile.json", "w"), indent=2)

# Level trims (dB, <= 0) per IRCAM technique, engine-owned. Rule (as the oboe / bassoon): every IRCAM technique gets GLOBAL = -(IRCAM Ord - model at
# CC 80, paired per note, rounded to 0.5 dB); techniques measured louder than IRCAM Ord at the same note get the excess on top, quieter ones keep
# their natural softness. EXTRA: per-technique corrections by ear (none so far).
EXTRA = {}
SCAN = f"{R}/scripts/timbre/data/{ins}_scan.json"
if os.path.exists(SCAN):
    sc = json.load(open(SCAN)); GLOBAL = min(0.0, -round(2 * sc["ord"]["80"]["ircam_minus_model_mean"]) / 2)   # trims only cut (CC11 part gain): an IRCAM quieter than the model stays so
    for part in perf["parts"][1:]:
        trims = {}
        for t in I["parts"][part["token"]]["ks"]:
            if t[1] in ("Fixed05", "Fixed1"): continue
            o = sc["techniques"].get(part["token"] + ":" + t[1], {}).get("offset_db")
            trims[t[0]] = round(2 * (GLOBAL - max(0.0, o if o is not None else 0.0) + EXTRA.get(t[1], 0.0))) / 2
        part["level_trim_db"] = trims
json.dump(perf, open(f"{R}/performers/{I['perf']}.performer.json", "w"), indent=2)
print("ok", ins, len(perf["parts"]), "parts")
