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


# Gain in the hall (2026-12-15, variant A of the in-hall level check, string-sections/textures-level): seated in the hall
# (start-m1-performer.sh TEXSEAT) the textures sat 10-19 dB below the SM Ord. One gain per performer, as the library rule says
# (no per-technique gain); it replaces the library gain. Frozen is held at the engine maximum (+12 dB). Part gains win over it:
# Intimate pizzicato +3 dB, a compromise between violins (level with SM) and cellos (7.5 dB below SM). To be judged by ear.
HALL_GAIN = {"tex_fs": 12.0, "tex_lik_hi": 6.5, "tex_lik_lo": -4.5}
HALL_PART_GAIN = {"IS_Pizz": -1.0}


def hall_gain(name, parts):
    for part in parts:
        db = HALL_PART_GAIN.get(part["token"], HALL_GAIN.get(name))
        if db is not None:
            part["level_offset_db"] = db
    return parts


def performer(name, parts, init):
    parts = hall_gain(name, parts)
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

for key, name in (("sfa_fstr", "tex_fs"), ("sfa_istr", "tex_is")):
    lib = load(f"{key}_texture.profile.json")
    parts = [{"token": t["select"]["part"], "profile": part_profile(lib, t), "init_cc": INIT_CC} for t in lib["techniques"]]
    write(performer(name, parts, INIT))

lik = load("lik_standalone_texture.profile.json")
for variant, name in (("Hi", "tex_lik_hi"), ("Lo", "tex_lik_lo")):
    parts = []
    for t in lik["techniques"]:
        token = t["select"]["part"].replace("{S}", variant)
        if f"LIK_{variant}_" not in token:
            continue  # a patch that exists in the other group only (Octv_Sweep is High only)
        pp = part_profile(lik, t, variant)
        pp["level_offset_db"] = lik["level_offset_db"][variant]
        parts.append({"token": token, "profile": pp, "init_cc": INIT_CC})
    write(performer(name, parts, INIT))
