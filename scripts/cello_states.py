# Builds the IRCAM Solo Instruments 2 cello engine states (IR_Vc_*) from the Owner's VEP template (read only: work on a copy).
# The template's AS_IR2_marzec.vep64 holds all 21 cello presets of "02 Cello" as UVI4 multis (Part 0 = the preset, parts 1-3 empty).
# Per preset: Part 0 MIDI channel 1 (MidiChannel 0, as the other performer states), reverb / EQ / maximizer off, expression CC1
# (template ships ModwheelCC 11; CC11 is the part gain that carries the level trims), Dynamic 1.0 (template 0.65).
# The cello keyswitches (layer names, printed per preset) that reach the cello's range (C2 = 36 and up) are moved down with ircam_ks_transpose.py (see cello_ks.py).
#   python3 cello_states.py <copy of AS_IR2_marzec.vep64> <template UVI state.json> <out dir>
import html, json, os, re, sys, zlib
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U

TOKENS = {  # token -> preset (file name without .uvip), folder 02 Cello
    "IR_Vc_Cls": "_Cello Classical KS Wheel",
    "IR_Vc_Mute": "_Cello Muted KS Wheel",
    "IR_Vc_AH": "Cello Artificial Harmonic by String",
    "IR_Vc_AHTrem": "Cello Artificial Harmonic Tremolo by String",
    "IR_Vc_CLB": "Cello Col Legno Battuto by String",
    "IR_Vc_CLT": "Cello Col Legno Tratto by String",
    "IR_Vc_Hit": "Cello Hit On Body",
    "IR_Vc_NHGl": "Cello Natural Harmonics Glissandi Menu",
    "IR_Vc_Pegs": "Cello On The Tuning Pegs",
    "IR_Vc_Bartok": "Cello Pizzicato Bartok by String",
    "IR_Vc_SP": "Cello Sul Ponticello by String",
    "IR_Vc_SPTrem": "Cello Sul Ponticello Tremolo by String",
    "IR_Vc_ST": "Cello Sul Tasto by String",
    "IR_Vc_STTrem": "Cello Sul Tasto Tremolo by String",
    "IR_Vc_Chrom": "Cello Chromatic Scale",
    "IR_Vc_Cresc": "Cello Cresc & Decrescendo KS",
    "IR_Vc_Press": "Cello Ord & Pressured KS",
    "IR_Vc_Pont": "Cello Ord & Sul Ponticello KS",
    "IR_Vc_Tasto": "Cello Ord & Sul Tasto KS",
    "IR_Vc_Trem": "Cello Ord & Tremolo KS",
    "IR_Vc_PoTa": "Cello Sul Ponticello & Sul Tasto KS",
}

def multis(vep):
    b = open(vep, "rb").read(); i = 0; out = {}
    while (i := b.find(b"UVI4", i)) >= 0:
        try:
            n = int.from_bytes(b[i + 8:i + 12], "little"); x = zlib.decompressobj().decompress(b[i + 12:])[:n].decode("utf-8")
            pp = re.findall(r'ProgramPath="([^"]*)"', x)
            if pp and "/02 Cello/" in pp[0]:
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
