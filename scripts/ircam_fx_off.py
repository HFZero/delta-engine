# IRCAM Solo Instruments 2 UVI state: switch off the factory preset's reverb, EQ and Maximizer (the Owner's VEP template has them off).
#   python3 ircam_fx_off.py <in.state.json> <out.state.json> [token]
import json, re, sys
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U
src, dst = sys.argv[1], sys.argv[2]
d = json.load(open(src)); tok = sys.argv[3] if len(sys.argv) > 3 else d["token"]
x = U.uvi_xml(U.split(src)[2]).decode()
x = re.sub(r'ReverbOnOff="1"', 'ReverbOnOff="0"', x)
x = re.sub(r'EQOnOff="1"', 'EQOnOff="0"', x)
x = re.sub(r'(<Maximizer Name="[^"]*" Bypass=)"0"', r'\1"1"', x)
U.build(src, x, dst, tok)
print("reverb/eq/maximizer off ->", dst)
