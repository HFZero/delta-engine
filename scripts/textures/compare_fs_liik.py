#!/usr/bin/env python3
"""Frozen vs Liikkuva, technique by technique, in the same register and with the same CCs (CC1 64, CC11 127).

Close variant: FS template mics (close 1.0 / tree 0.6, sm/) vs LIIK Close (sm_liik/<tok>.wav).
Tree variant:  FS Close 0 / Tree 1.0 (sm_tree/) vs LIIK Tree (sm_liik/<tok>.out2.wav). Amb: LIIK .out3 only.
HS register = pitches 62 69 81 (FS and LIIK HS share them), LS = 43 50 57.
Output: compare_fs_liik.json + table.
"""
import json
import numpy as np

PAIRS = [("sul tasto", "FS_Lng_Sup_ST", "ST"), ("sul pont", "FS_Lng_ST2SP", "SP"), ("trem sul pont", "FS_Trem_CS_SP", None),
         ("flautando", "FS_Lng_Flt_CS", "MFlt"), ("flautando (ST>Flt)", "FS_Lng_ST2Flt", "MFlt"),
         ("harmonics", "FS_Harm_Trem", "Harm"), ("col legno tratto", "FS_Lng_CLTr", None), ("no rosin", "FS_Lng_NRos", None)]
LTREM = {"HS": "MSP_BTrem", "LS": "MSP_Trem"}
REG = {"HS": (62, 69, 81), "LS": (43, 50, 57)}
fs = {"close": json.load(open("sm/analysis.json")), "tree": json.load(open("sm_tree/analysis.json"))}
lk = json.load(open("sm_liik/analysis.json"))
dfs = json.load(open("dyn/analysis.json")); dlk = json.load(open("dyn_liik/analysis.json"))

def med(cells, pit):
    v = [cells.get(f"long_{p}") for p in pit]; v = [x for x in v if x]
    if not v: return None
    m = lambda f: float(np.median([f(x) for x in v]))
    return {"level": m(lambda x: x["rms_db"]), "corr": m(lambda x: x["corr"]), "sm": m(lambda x: x["sm_db"]),
            "hf": m(lambda x: x["oct"]["4000"]["mid_db"] - x["rms_db"]), "n": len(v)}

def rng(d, tok):
    c = d.get(tok, {})
    return (c["cc1_127"]["rms_db"] - c["cc1_0"]["rms_db"]) if c.get("cc1_127") and c.get("cc1_0") else None

out = []
for name, ftok, ltech in PAIRS:
    for reg in ("HS", "LS"):
        lt = ltech or (LTREM[reg] if name.startswith("trem") else None)
        ltok = f"LIIK_{reg}_{lt}_Close" if lt else None
        row = {"technique": name, "register": reg, "fs": ftok, "liik": ltok}
        for mic, suffix in (("close", ""), ("tree", ".out2")):
            row[f"fs_{mic}"] = med(fs[mic][ftok], REG[reg])
            row[f"liik_{mic}"] = med(lk[ltok + suffix], REG[reg]) if ltok and ltok + suffix in lk else None
        row["liik_amb"] = med(lk[ltok + ".out3"], REG[reg]) if ltok else None
        row["fs_cc1_range"] = rng(dfs, ftok); row["liik_cc1_range"] = rng(dlk, ltok) if ltok else None
        out.append(row)
json.dump(out, open("compare_fs_liik.json", "w"), indent=1)
f = lambda d, k, fmt="%6.1f": (fmt % d[k]) if d else "     -"
print("technique          reg | FS close: lvl corr  S/M  4k | LIIK close: lvl corr  S/M  4k | FS tree: lvl  S/M | LIIK tree: lvl  S/M | LIIK amb lvl | CC1 range FS/LIIK")
for r in out:
    print(f"{r['technique']:18s} {r['register']} | " + " ".join([f(r['fs_close'], 'level'), f(r['fs_close'], 'corr', '%5.2f'), f(r['fs_close'], 'sm'), f(r['fs_close'], 'hf')]) + " | "
          + " ".join([f(r['liik_close'], 'level'), f(r['liik_close'], 'corr', '%5.2f'), f(r['liik_close'], 'sm'), f(r['liik_close'], 'hf')]) + " | "
          + " ".join([f(r['fs_tree'], 'level'), f(r['fs_tree'], 'sm')]) + " | " + " ".join([f(r['liik_tree'], 'level'), f(r['liik_tree'], 'sm')]) + " | "
          + f(r['liik_amb'], 'level') + " | " + (("%5.1f" % r['fs_cc1_range']) if r['fs_cc1_range'] else "  -") + " / " + (("%5.1f" % r['liik_cc1_range']) if r['liik_cc1_range'] else "-"))
