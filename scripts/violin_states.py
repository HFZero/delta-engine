# Builds the IRCAM Solo Instruments 2 violin engine states (IR_Vn_*) from the Owner's VEP template (read only: work on a copy).
# The template's AS_IR2_marzec.vep64 holds all 21 violin presets of "04 Violin" as UVI4 multis (Part 0 = the preset, parts 1-3 empty).
# Per preset: Part 0 MIDI channel 1 (MidiChannel 0, as the other performer states), reverb / EQ / maximizer off, expression CC1
# (template ships ModwheelCC 11; CC11 is the part gain that carries the level trims), Dynamic 1.0 (template 0.65; see violin_dyn_scan.py).
# The violin keyswitches (C0..B0 = 24..35, strings C1..D#1 = 36..39, transitions C1.. = 36..) all lie below the violin's G3 = 55: not moved.
#   python3 violin_states.py <copy of AS_IR2_marzec.vep64> <template UVI state.json> <out dir>
import html, json, os, re, sys, zlib
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U

TOKENS = {  # token -> preset (file name without .uvip), folder 04 Violin
    "IR_Vn_Cls": "_Violin Classical KS Wheel",
    "IR_Vn_Mute": "_Violin Muted KS Wheel",
    "IR_Vn_AH": "Violin Artificial Harmonic by String",
    "IR_Vn_AHTrem": "Violin Artificial Harmonic Tremolo by String",
    "IR_Vn_BB": "Violin Behind the Bridge Menu",
    "IR_Vn_CLB": "Violin Col Legno Battuto by String",
    "IR_Vn_CLT": "Violin Col Legno Tratto by String",
    "IR_Vn_Hit": "Violin Hit On Body",
    "IR_Vn_NHGl": "Violin Natural Harmonics Glissandi Menu",
    "IR_Vn_Pegs": "Violin On the Tuning Pegs",
    "IR_Vn_Bartok": "Violin Pizzicato Bartok by String",
    "IR_Vn_SP": "Violin Sul Ponticello by String",
    "IR_Vn_SPTrem": "Violin Sul Ponticello Tremolo by String",
    "IR_Vn_ST": "Violin Sul Tasto by String",
    "IR_Vn_Chrom": "Violin Chromatic Scale",
    "IR_Vn_Cresc": "Violin Cresc & Decrescendo KS",
    "IR_Vn_Press": "Violin Ord & Pressured KS",
    "IR_Vn_Pont": "Violin Ord & Sul Ponticello KS",
    "IR_Vn_Tasto": "Violin Ord & Sul Tasto KS",
    "IR_Vn_Trem": "Violin Ord & Tremolo KS",
    "IR_Vn_PoTa": "Violin Sul Ponticello & Sul Tasto KS",
}

def multis(vep):
    b = open(vep, "rb").read(); i = 0; out = {}
    while (i := b.find(b"UVI4", i)) >= 0:
        try:
            n = int.from_bytes(b[i + 8:i + 12], "little"); x = zlib.decompressobj().decompress(b[i + 12:])[:n].decode("utf-8")
            pp = re.findall(r'ProgramPath="([^"]*)"', x)
            if pp and "/04 Violin/" in pp[0]:
                out.setdefault(html.unescape(pp[0].rsplit("/", 1)[1][:-5]), x)
        except Exception:
            pass
        i += 4
    return out

def prepare(x):
    x = re.sub(r'(<Part Name="Part 0"[^>]*?MidiChannel=)"-?\d+"', r'\1"0"', x, count=1)
    x = x.replace('ReverbOnOff="1"', 'ReverbOnOff="0"').replace('EQOnOff="1"', 'EQOnOff="0"')
    x = re.sub(r'(<Maximizer Name="[^"]*" Bypass=)"0"', r'\1"1"', x)
    x = re.sub(r'ModwheelCC="\d+"', 'ModwheelCC="1"', x)
    return re.sub(r'Dynamic="[^"]*"', 'Dynamic="1.0"', x)

if __name__ == "__main__":
    vep, tpl, out = sys.argv[1:4]; m = multis(vep); os.makedirs(out, exist_ok=True)
    for tok, name in TOKENS.items():
        x = m[name]; U.build(tpl, prepare(x), f"{out}/{tok}.state.json", tok)
        ks = re.findall(r'<Layer Name="[^"]*"[^>]*DisplayName="([^"]*?)"', x)
        print(tok, name, len(x) // 1000, "kB,", len(ks), "layers")
