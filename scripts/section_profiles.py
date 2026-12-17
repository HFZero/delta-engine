# Generates the string-section profiles (Samplemodeling Ensemble and Chamber strings) and the five section performers.
# One performer per section (Violin I, Violin II, Viola, Cello, Bass), like a solo player: layers are parts.
#   leader  SM_En_<g>  Ensemble: plain tokens (Ord, Pizz, ...) and the section token Ens (Ens_Ord, ...)
#   parts   SM_Ch_A_<g>, SM_Ch_B_<g>, SM_Ch_C_<g>  Chamber lanes (separate instances): Ch_/SecA_, SecB_, SecC_ in front of the technique
# Samplemodeling Solo, Chamber and Ensemble Strings v2.0.4 share one script, so the keyswitch numbers and the controller-selected attacks
# are those of the verified solo profiles (profiles/sm_<instr>_solo.profile.json), limited to what the library profile
# sm_chamber_strings (delta-midi) lists. SecA/B/C are divisi lanes, each its own Chamber instance (Owner, 2026-12-08), so each lane can hold its own technique.
# Textures (Frozen, Intimate, Liikkuva) are not part of this generator yet.
import copy, json, os
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEEP = ["Ord", "Leg", "Det", "Trem", "Pizz", "CLeg", "Harm", "Spic", "Marc", "Mart"]   # solo entries that Chamber / Ensemble also have (manual)
INSTR = {"violin": ("Vln", ["Vln1", "Vln2"]), "viola": ("Vla", ["Vla"]), "cello": ("Vc", ["Vc"]), "contrabass": ("Cb", ["Db"])}
# Chamber divisi lanes A/B/C are separate instances (Owner, 2026-12-08); plain "Ch" goes to lane A.
LAYERS = {"En": ("Ens", ["Ens"], "Ensemble"), "ChA": ("Ch", ["Ch", "SecA"], "Chamber lane A"),
          "ChB": ("Ch", ["SecB"], "Chamber lane B"), "ChC": ("Ch", ["SecC"], "Chamber lane C")}
# Keyswitch base of the Ensemble / Chamber instances: in the Owner's template the keyswitch notes of these instances are moved
# down by stock Kontakt note-transformer scripts (used for Divisimate), so their reset keyswitch C sits at MIDI note 0 in every group,
# not where the manual / the solo instances have it (violin, viola C1 = 36; cello C0 = 24; bass solo 12). Measured 2026-12-08 on all 10
# instances (scan of C = 0..48, then E / F / F# / G at C = 0: tremolo, pizzicato, col legno, harmonics respond;
# DELTA-Agent-Lab/string-sections/section-demo/ks_confirm.txt). The solo keyswitch notes are moved by (KS_BASE - solo reset note).
KS_BASE = 0
UNVER = ["Keyswitch numbers come from the verified SOLO profile of the same script (v2.0.4), moved to the measured base KS_BASE (C = MIDI 0) of the Owner's Ensemble / Chamber instances; Ord / Trem / Pizz / CLeg / Harm checked on all 10 instances in the engine (2026-12-08), Leg / Det and the controller-selected attacks not.",
         "Techniques of the solo profile that Ensemble / Chamber may not have (Port, Poly, Leg_cresc) are left out; Stac is not offered (inferred only in the library profile).",
         "Contrabass: harmonics (G) changes the level but showed no octave jump at MIDI 43; to be checked by ear. MIDI note 33 is silent in both Db patches (40 and 47 play).",
         "Vibrato: CC1 as on the solo (Chamber); the vendor CC list gives CC99 for the Ensemble, not sent here.",
         "Level: at the same CC11 the Ensemble differs from the Chamber by +5.5 (Vln1) +0.8 (Vln2) -5.6 (Vla) +1.5 (Vc) -4.5 dB (Db), template settings; no per-part gain table yet."]

def prof(instr, layer):
    ab, secs, word = LAYERS[layer]
    solo = json.load(open(f"{R}/profiles/sm_{instr}_solo.profile.json")); short = INSTR[instr][0]
    d = copy.deepcopy(solo)
    d["profile_id"] = f"sm.{instr}.{layer.lower()}"; d["key"] = {"V": "SM", "L": "SCE", "I": [short], "S": [ab]}
    d["label"] = f"Samplemodeling {word} Strings v2.0.4, {instr} (Kontakt 8), section tokens {'/'.join(secs)}"
    d["provenance"] = {"sources": ["Samplemodeling manual v2.0.4 (Solo, Chamber & Ensemble Strings), Controller (CC) list.pdf",
                                   "delta-midi packages/delta-registry/profiles/sm_chamber_strings.profile.json",
                                   "engine states from the Owner's VEP template Template_marzec_network.vesp64 (copy), scripts/sm_vep_state.py",
                                   "Chamber vs Ensemble measurement 2026-12-08 (DELTA-Agent-Lab/string-sections/REPORT.md)"],
                       "verified_by_owner": False, "unverified": UNVER}
    d["roles"] = {"standalone": True, "layer_of": []}
    d["load"] = {"residency": "resident", "note": "Kontakt 8 state SM_En_<group> / SM_Ch_<A|B|C>_<group> (the three lanes share the Chamber state) in the engine state directory."}
    src = {t["path"]: t for t in solo["techniques"]}
    shift = KS_BASE - src["Ord"]["select"]["note"]   # Ord = reset keyswitch C of the solo layout
    for t in src.values():
        sel = t.get("select", {})
        if sel.get("method") == "keyswitch":
            sel["note"] += shift
            if "before" in sel: sel["before"] += shift
    tl = []
    for s in secs:
        for p in KEEP:
            t = copy.deepcopy(src[p]); t["path"] = f"{s}_{p}"; t["id"] = f"{s.lower()}_{t['id']}"
            if layer == "En" and s == "Ens": pass
            tl.append(t)
    if layer == "En":   # plain tokens go to the Ensemble (leader)
        for p in KEEP: tl.append(copy.deepcopy(src[p]))
    d["techniques"] = tl
    return d

parts_done = {}
for instr, (short, groups) in INSTR.items():
    for layer in LAYERS:
        json.dump(prof(instr, layer), open(f"{R}/profiles/sm_{layer.lower()}_{instr}.profile.json", "w"), indent=2)
        parts_done[(instr, layer)] = True
    for g in groups:
        name = f"section_{g.lower()}"
        XPOSE = {"contrabass": 12}   # the SM bass sounds an octave lower than written and the template states have Transpose 0 (solo bass: +12 in Kontakt); notes are shifted in the performer, keyswitches are not
        perf = {"name": name, "leader": f"SM_En_{g}", "channel": 1, "default": "Ord",
                "parts": [{"token": f"SM_En_{g}", "profilePath": f"../profiles/sm_en_{instr}.profile.json"}] + [{"token": f"SM_Ch_{x}_{g}", "profilePath": f"../profiles/sm_ch{x.lower()}_{instr}.profile.json"} for x in "ABC"],
                "init": [{"controller": 11, "value": 70}, {"controller": 1, "value": 40}, {"controller": 14, "value": 0}, {"controller": 34, "value": 0}]}  # CC14 distance 0 as on the solos (template Ensemble/Chamber state has 45); CC34 reverb wet 0 (Vln1 states have 64): the room comes from Delta
        # Texture performers extend the section's techniques automatically (docs/PERFORMER.md, "Extensions"); Liikkuva High for violins and
        # violas, Low for cellos and basses (assumption from the template's HS / LS groups, not confirmed by the Owner)
        perf["extensions"] = ["frozen_strings", "intimate_strings", "liikkuva_hi"] if instr in ("violin", "viola") else ["frozen_strings_lo", "intimate_strings_lo", "liikkuva_lo"]
        # Cellos and basses use their own Frozen / Intimate instances with low-register gains (Owner 2026-12-15, variant C: level per technique and per section)
        if instr == "contrabass":   # the basses' own Intimate pizzicato first (the first extension holding a technique wins)
            perf["extensions"] = ["intimate_strings_bs"] + perf["extensions"]
        if instr in XPOSE:
            for part in perf["parts"]: part["transpose"] = XPOSE[instr]
        json.dump(perf, open(f"{R}/performers/{name}.performer.json", "w"), indent=2)
        print(name)
