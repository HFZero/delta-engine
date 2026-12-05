# Builds the IRCAM Solo Instruments 2 double bass engine states (IR_Cb_*) from the Owner's VEP template (read only: work on a copy).
# The template's AS_IR2_marzec.vep64 holds all 22 contrabass presets of "01 Contrabass" as UVI4 multis (Part 0 = the preset, parts 1-3 empty).
# Per preset: Part 0 MIDI channel 1 (MidiChannel 0, as the other performer states), reverb / EQ / maximizer off, expression CC1
# (template ships ModwheelCC 11; CC11 is the part gain that carries the level trims), Dynamic 1.0 (template 0.65).
# Keyswitches from the layer names (printed per preset); see contrabass_ks.py for the ones moved out of the playing range.
#   python3 contrabass_states.py <copy of AS_IR2_marzec.vep64> <template UVI state.json> <out dir>
import html, json, os, re, sys, zlib
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U

TOKENS = {  # token -> preset (file name without .uvip), folder 01 Contrabass
    "IR_Cb_Cls": "_Contrabass Classical KS Wheel",
    "IR_Cb_Mute": "_Contrabass Muted KS Wheel",
    "IR_Cb_AH": "Contrabass Artificial Harmonic by String",
    "IR_Cb_AHTrem": "Contrabass Artificial Harmonic Tremolo by String",
    "IR_Cb_BB": "Contrabass Behind The Bridge",
    "IR_Cb_CLB": "Contrabass Col Legno Battuto by String",
    "IR_Cb_CLT": "Contrabass Col Legno Tratto by String",
    "IR_Cb_Hit": "Contrabass Hit On Body",
    "IR_Cb_NHGl": "Contrabass Natural Harmonics Glissandi Menu",
    "IR_Cb_Pegs": "Contrabass On The Tuning Pegs",
    "IR_Cb_Bartok": "Contrabass Pizzicato Bartok by String",
    "IR_Cb_SP": "Contrabass Sul Ponticello by String",
    "IR_Cb_SPTrem": "Contrabass Sul Ponticello Tremolo by String",
    "IR_Cb_ST": "Contrabass Sul Tasto by String",
    "IR_Cb_STTrem": "Contrabass Sul Tasto Tremolo by String",
    "IR_Cb_Chrom": "Contrabass Chromatic Scale",
    "IR_Cb_Cresc": "Contrabass Cresc & Decrescendo KS",
    "IR_Cb_Press": "Contrabass Ord & Pressured KS",
    "IR_Cb_Pont": "Contrabass Ord & Sul Ponticello KS",
    "IR_Cb_Tasto": "Contrabass Ord & Sul Tasto KS",
    "IR_Cb_Trem": "Contrabass Ord & Tremolo KS",
    "IR_Cb_PoTa": "Contrabass Sul Ponticello & Sul Tasto",
}

def multis(vep):
    b = open(vep, "rb").read(); i = 0; out = {}
    while (i := b.find(b"UVI4", i)) >= 0:
        try:
            n = int.from_bytes(b[i + 8:i + 12], "little"); x = zlib.decompressobj().decompress(b[i + 12:])[:n].decode("utf-8")
            pp = re.findall(r'ProgramPath="([^"]*)"', x)
            if pp and "/01 Contrabass/" in pp[0]:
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
        print(tok, name, len(x) // 1000, "kB,", len(ks), "layers:", ", ".join(ks))
