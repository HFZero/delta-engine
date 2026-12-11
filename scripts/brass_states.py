# Builds the IRCAM Solo Instruments 2 engine states (IR_*) for the brass and saxophone performers from a copy of the Owner's VEP template
# AS_IR2_marzec.vep64 (read only: work on a copy), and, for the saxophone / trumpet / trombone, the Acoustic Samples VHorns model state (V_*)
# from the same template. Per IRCAM preset: Part 0 MIDI channel 1 (MidiChannel 0, the template ships omni), reverb / EQ / maximizer off,
# expression CC1 (template ships ModwheelCC 11, the horn Transitions 10; CC11 is the part gain that carries the level trims), Dynamic 1.0.
# Model presets: Part 0 MIDI channel 1, everything else as the Owner set it in the template (mics, EQ, reverb sends); the DELTA CC map is
# applied afterwards with scripts/brass_cc_map.py. Parts with a keyswitch "move" (scripts/brass_ks.py) get it here (factory state kept).
#   python3 brass_states.py <instrument> <copy of AS_IR2_marzec.vep64> <UVI template state.json> <out dir>
import html, json, os, re, subprocess, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U
from brass_ks import INSTR

def multis(vep):
    b = open(vep, "rb").read(); i = 0; out = {}
    while (i := b.find(b"UVI4", i)) >= 0:
        try:
            n = int.from_bytes(b[i + 8:i + 12], "little"); x = zlib.decompressobj().decompress(b[i + 12:])[:n].decode("utf-8")
            pp = re.findall(r'ProgramPath="([^"]*)"', x)
            if pp: out.setdefault(html.unescape(pp[0]), x)
        except Exception:
            pass
        i += 4
    return out

def channel1(x): return re.sub(r'(<Part Name="Part 0"[^>]*?MidiChannel=)"-?\d+"', r'\1"0"', x, count=1)

def prepare_ircam(x):
    x = channel1(x).replace('ReverbOnOff="1"', 'ReverbOnOff="0"').replace('EQOnOff="1"', 'EQOnOff="0"')
    x = re.sub(r'(<Maximizer Name="[^"]*" Bypass=)"0"', r'\1"1"', x)
    x = re.sub(r'ModwheelCC="\d+"', 'ModwheelCC="1"', x)
    return re.sub(r'Dynamic="[^"]*"', 'Dynamic="1.0"', x)

if __name__ == "__main__":
    ins, vep, tpl, out = sys.argv[1:5]; I = INSTR[ins]; m = multis(vep); os.makedirs(out, exist_ok=True)
    if I.get("model_preset"):
        tok = I["model"]; x = m[I["model_preset"]]; U.build(tpl, channel1(x), f"{out}/{tok}.state.orig.json", tok)
        print(tok, I["model_preset"], len(x) // 1000, "kB")
    for tok, p in I["parts"].items():
        x = m[p["preset"]]; U.build(tpl, prepare_ircam(x), f"{out}/{tok}.state.json", tok)
        if p["move"]:   # keyswitches out of the playing range: factory state kept as *.state.factory.json
            os.replace(f"{out}/{tok}.state.json", f"{out}/{tok}.state.factory.json")
            subprocess.run([sys.executable, os.path.dirname(os.path.abspath(__file__)) + "/ircam_ks_transpose.py", f"{out}/{tok}.state.factory.json", f"{out}/{tok}.state.json", str(p["move"])], check=True)
        ks = re.findall(r'<Layer Name="[^"]*"[^>]*DisplayName="([^"]*?)"', x)
        print(tok, p["preset"].rsplit("/", 1)[1], len(x) // 1000, "kB,", len(ks), "layers:", ", ".join(ks))
