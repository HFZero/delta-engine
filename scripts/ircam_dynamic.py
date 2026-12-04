# IRCAM Solo Instruments 2 UVI state: set the script's "Dynamic" (dynamic range of the expression CC) and make sure the expression CC is CC1.
# Clarinet: Dynamic 1.0 brings the IRCAM level span CC20..127 closest to the modelled clarinet (scripts/demo/clarinet_dyn_scan.py, 2026-12-04).
# Bassoon: Dynamic 1.0 as well (span CC20..127 18.3 dB vs model 17.0; scripts/demo/bassoon_dyn_scan.py, data scripts/timbre/data/bassoon_dyn.json).
#   python3 ircam_dynamic.py <in.state.json> <out.state.json> <dynamic 0..1>
import json, re, sys
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U
src, dst, dyn = sys.argv[1], sys.argv[2], float(sys.argv[3])
x = U.uvi_xml(U.split(src)[2]).decode()
x = re.sub(r'Dynamic="[^"]*"', f'Dynamic="{dyn}"', x)
x = re.sub(r'ModwheelCC="\d+"', 'ModwheelCC="1"', x)
U.build(src, x, dst, json.load(open(src))["token"]); print("Dynamic ->", dyn, dst)
