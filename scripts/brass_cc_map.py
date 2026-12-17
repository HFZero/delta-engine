# Map the Acoustic Samples VHorns / VBrass script controls (UVI EventProcessor0) to the shared DELTA CC scheme inside a model engine state
# (alto saxophone V_ASax_1, trumpet V_Tpt_1, trombone V_Tbn_1; the horn V_Hn_1 was mapped 2026-12-03 with delta-m1 horn_cc_map.py, same table).
# Universal Acoustic Samples scheme (delta-m1 HORN_CONTROLS.md): CC11 airflow, CC1 vibrato (the presets ship them so), mics 1-4 on CC109-112,
# virtual space mics CC113, EQ CC88-90, the rest on CC14-18 / 20-31. Parameters a script lacks are skipped by the inject rule. Idempotent.
#   python3 brass_cc_map.py <in.state.json> <out.state.json>
import json, re, sys
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import horn_cc_map as H
import flute_cc_map as F
import uvi_state as U
F.MAP = H.F.MAP

if __name__ == "__main__":
    src, dst = sys.argv[1], sys.argv[2]
    xml = U.uvi_xml(U.split(src)[2]).decode()
    out = F.inject(xml)
    U.build(src, out, dst, json.load(open(src))["token"])
    got = sorted(int(c) for c in re.findall(r'Source="@MIDI CC (\d+)" Destination="(?:%s)"' % "|".join(p for p, _ in F.MAP.values()), out))
    print("mapped", len(got), got, "missing", sorted(set(F.MAP) - set(got)))
