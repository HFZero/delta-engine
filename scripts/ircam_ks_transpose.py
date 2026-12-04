# IRCAM Solo Instruments 2 UVI state: move the keyswitches by N semitones.
# The IRCAM script takes each keyswitch note from the end of the layer's DisplayName ("Bassoon Ordinario C0", C0 = 24), so renaming the layers
# moves the keyswitches (verified on the bassoon Transitions part 2026-12-04: after -12, note 12 selects Ordinario and 13 Crescendo).
# Used for the bassoon, whose factory keyswitches C0..A#0 (24..34) reach into the playing range (A#0 = Bb1); -12 puts them at 12..22.
#   python3 ircam_ks_transpose.py <in.state.json> <out.state.json> <semitones>
import json, re, sys
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U
NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
src, dst, n = sys.argv[1], sys.argv[2], int(sys.argv[3])

def shift(m):
    k = NAMES.index(m.group(2)) + 12 * (int(m.group(3)) + 2) + n      # C-2 = 0, C0 = 24
    if not 0 <= k <= 127: raise SystemExit(f"keyswitch out of range: {m.group(0)}")
    return f'{m.group(1)}{NAMES[k % 12]}{k // 12 - 2}"'

x = U.uvi_xml(U.split(src)[2]).decode()
x, cnt = re.subn(r'(DisplayName="[^"]*? )([A-G]#?)(-?\d)"', shift, x)
U.build(src, x, dst, json.load(open(src))["token"])
print("keyswitch layers moved", n, "semitones:", cnt, dst)
