# Map the AS VWinds Oboe V2 script controls (UVI EventProcessor0) to the shared DELTA CC scheme inside a V_Ob_1 engine state.
# Same scheme as delta-m1 flute_cc_map.py. Differences: the oboe preset ships windCC=1 / vibratoCC=11 (flute: swapped by the owner
# to CC11 wind, CC1 vibrato), so this script sets windCC=11, vibratoCC=1 too. Parameters the oboe script lacks (chiffs, extra air,
# mic 4) are skipped by the inject rule. Idempotent.
#   python3 oboe_cc_map.py <in.state.json> <out.state.json>
import json, re, sys
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import flute_cc_map as F
import uvi_state as U

F.MAP = {k: v for k, v in F.MAP.items() if k not in (22, 23)}  # extraAirVol, chiffsVol do not exist on the oboe
F.MAP[23] = ("valveNoisesVol", "key noises")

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
    print("mapped:", len(re.findall(r'Source="@MIDI CC \d+" Destination="(?:%s)"' % "|".join(p for p, _ in F.MAP.values()), out)))
