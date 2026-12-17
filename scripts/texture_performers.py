#!/usr/bin/env python3
"""Generate the texture performers (Frozen Strings, Intimate Strings, Liikkuva Hi / Lo) from the DELTA texture library profiles.

usage: texture_performers.py <profiles-dir> <out-dir>

<profiles-dir> holds sfa_fstr_texture / sfa_istr_texture / lik_standalone_texture `.profile.json` (delta-midi
`packages/delta-registry/profiles`, Owner rule 2026-12-15, delta-midi PR 229). A texture library has one instrument per
technique (`select.method: patch`), so every patch is its own performer part with a one-technique profile. The engine
executes what the profile says about the output stage (docs/PERFORMER.md, "Output stage"): the library gain
(`level_offset_db`, per variant for Liikkuva), the Tree microphone (Spitfire: plugin parameters 8 / 9; Liikkuva: Kontakt
output pair 2), the width (`mix.width`) and the composer-to-CC1 range (`mix.dynamics_cc1_range`).

Mic CCs are not mapped: the rule fixes the microphone, so the composer mic scheme is left out of the generated profiles.
"""
import json, os, sys

SRC, OUT = sys.argv[1:3]


def load(name):
    with open(os.path.join(SRC, name)) as f:
        return json.load(f)


def part_profile(lib, tech, variant=None):
    """One-technique profile of a single patch: the library's rule fields are copied, everything else is dropped."""
    p = {
        "schema": lib["schema"],
        "profile_id": f'{lib["profile_id"]}.{tech["id"]}' + (f".{variant}" if variant else ""),
        "kind": "texture",
        "expression": {"dynamics": lib["expression"]["dynamics"], "vibrato": None},
        "mix": lib["mix"],
        "techniques": [{
            "id": tech["id"], "path": tech["path"], "support": tech.get("support", "native"),
            "overlap": "separate_part", "select": {"method": "always"},
        }],
    }
    if "level_offset_db" in lib and not isinstance(lib["level_offset_db"], dict):
        p["level_offset_db"] = lib["level_offset_db"]
    return p


# Kontakt / Spitfire expression (CC11) must be at full level: template states may carry a low value and the CC11 -> CC1 translation never
# sends CC11 (found on the Mac 2026-12-15: Liikkuva parts played about 40 dB too quiet).
INIT_CC = [{"controller": 11, "value": 127}]


# Gain in the hall per patch and register group (Owner 2026-12-15, variant C): scripts/texture_levels.json, derived from the
# in-hall measurement by scripts/make_texture_levels.py. It replaces the library gain. The low sections (cellos, basses) play
# their own Frozen / Intimate instances (performers frozen_strings_lo / intimate_strings_lo, tokens FS_Lo_* / IS_Lo_*, states copied from the
# FS_* / IS_* states); Liikkuva has its own High / Low patches.
LEVELS = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "texture_levels.json")))["groups"]


def hall_gain(group, parts):
    for part in parts:
        lv = LEVELS[group]["tokens"][part["token"]]
        part["level_offset_db"] = lv["level_offset_db"]
        if "velocity_curve" in lv:   # Intimate pizzicato: velocity map towards the SM pizzicato dynamics (docs/PERFORMER.md)
            part["velocity_curve"] = lv["velocity_curve"]
    return parts


def performer(name, parts, init):
    first = parts[0]["profile"]["techniques"][0]["path"]
    return {"name": name, "leader": parts[0]["token"], "channel": 1, "default": first, "parts": parts, "init": init}


def write(d):
    path = os.path.join(OUT, d["name"] + ".performer.json")
    with open(path, "w") as f:
        json.dump(d, f, indent=1)
        f.write("\n")
    print(path, len(d["parts"]), "parts")


# composer CC11 -> CC1 (dynamics) only; initial composer dynamics 90 (about the level of SM mf at CC11 70 in the measurements)
INIT = [{"controller": 11, "value": 90}]

for key, name in (("sfa_fstr", "frozen_strings"), ("sfa_istr", "intimate_strings")):
    lib = load(f"{key}_texture.profile.json")
    for group, suffix in (("hi", ""), ("lo", "_lo")):
        parts = []
        for t in lib["techniques"]:
            token = t["select"]["part"]
            if group == "lo":
                token = token[:3] + "Lo_" + token[3:]
            parts.append({"token": token, "profile": part_profile(lib, t), "init_cc": INIT_CC})
        write(performer(name + suffix, hall_gain(group, parts), INIT))
    if key == "sfa_istr":
        # Basses: their own Intimate pizzicato instance (Owner 2026-12-15): one patch cannot sit level with SM in cellos and basses.
        t = next(t for t in lib["techniques"] if t["select"]["part"] == "IS_Pizz")
        write(performer("intimate_strings_bs", hall_gain("bs", [{"token": "IS_Bs_Pizz", "profile": part_profile(lib, t), "init_cc": INIT_CC}]), INIT))

lik = load("lik_standalone_texture.profile.json")
for variant, name in (("Hi", "liikkuva_hi"), ("Lo", "liikkuva_lo")):
    parts = []
    for t in lik["techniques"]:
        token = t["select"]["part"].replace("{S}", variant)
        if f"LIK_{variant}_" not in token:
            continue  # a patch that exists in the other group only (Octv_Sweep is High only)
        pp = part_profile(lik, t, variant)
        pp["level_offset_db"] = lik["level_offset_db"][variant]
        parts.append({"token": token, "profile": pp, "init_cc": INIT_CC})
    write(performer(name, hall_gain(variant.lower(), parts), INIT))
