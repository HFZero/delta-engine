# Map the AS VWinds Bassoon V2 script controls (UVI EventProcessor0) to the shared DELTA CC scheme inside a V_Bn_1 engine state.
# Same scheme as delta-m1 flute_cc_map.py, oboe_cc_map.py, clarinet_cc_map.py: CC11 wind, CC1 vibrato (the bassoon preset already ships them so; set anyway),
# mics 1-3 on CC109-111 (the bassoon script has 3 mics: CC112 = mic 4 stays free), virtual space mics on CC113, EQ CC88-90,
# the rest on CC14-18 / 20-31. Parameters the bassoon script lacks (extra air, chiffs) are skipped by the inject rule. Idempotent.
#   python3 clarinet_cc_map.py <in.state.json> <out.state.json>
import json, re, sys
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import flute_cc_map as F
import uvi_state as U

F.MAP = {k: v for k, v in F.MAP.items() if k not in (22, 23)}  # extraAirVol, chiffsVol do not exist on the bassoon
F.MAP[23] = ("valveNoisesVol", "key noises")
F.MAP[113] = ("virtSpaceMicsVol", "virtual space mics level")

def set_cc_roles(xml):
    m = re.search(r'<ScriptProcessor Name="EventProcessor0"[^>]*>', xml)
    h = m.group(0)
    h2 = re.sub(r'windCC="\d+"', 'windCC="11"', h)
    h2 = re.sub(r'vibratoCC="\d+"', 'vibratoCC="1"', h2)
    return xml[:m.start()] + h2 + xml[m.end():]

if __name__ == "__main__":
    src, dst = sys.argv[1], sys.argv[2]
    xml = U.uvi_xml(U.split(src)[2]).decode()
    out = F.inject(set_cc_roles(xml))
    U.build(src, out, dst, json.load(open(src))["token"])
    print("mapped:", sorted(int(c) for c in re.findall(r'Source="@MIDI CC (\d+)" Destination="(?:%s)"' % "|".join(p for p, _ in F.MAP.values()), out)))
