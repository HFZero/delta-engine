# IRCAM Solo Instruments 2 UVI state: switch the expression mode to Modwheel (MidiModeMenu 2, CC1 = dynamics), as the "KS Wheel" presets ship it.
# Used when only the "KS Vel" variant of a preset was loaded (clarinet Extended, 2026-12-04).
#   python3 ircam_modwheel.py <in.state.json> <out.state.json>
import json, re, sys
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U
src, dst = sys.argv[1], sys.argv[2]
x = U.uvi_xml(U.split(src)[2]).decode()
x, n = re.subn(r'MidiModeMenu="\d+"', 'MidiModeMenu="2"', x)
U.build(src, x, dst, json.load(open(src))["token"]); print("MidiModeMenu -> 2 (", n, ")", dst)
