# Builds the IRCAM Solo Instruments 2 viola engine states (IR_Va_*) from the Owner's VEP template (read only: work on a copy).
# The template's AS_IR2_marzec.vep64 holds all 23 viola presets of "03 Viola" as UVI4 multis (Part 0 = the preset, parts 1-3 empty).
# Per preset: Part 0 MIDI channel 1 (MidiChannel 0, as the other performer states), reverb / EQ / maximizer off, expression CC1
# (template ships ModwheelCC 11; CC11 is the part gain that carries the level trims), Dynamic 1.0 (template 0.65).
# The viola keyswitches (layer names, printed per preset) all lie below the viola's C3 = 48: not moved (see viola_ks.py).
#   python3 viola_states.py <copy of AS_IR2_marzec.vep64> <template UVI state.json> <out dir>
import html, json, os, re, sys, zlib
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U

TOKENS = {  # token -> preset (file name without .uvip), folder 03 Viola
    "IR_Va_Cls": "_Viola Classical KS Wheel",
    "IR_Va_Mute": "_Viola Muted KS Wheel",
    "IR_Va_AH": "Viola Artificial Harmonic by String",
    "IR_Va_AHTrem": "Viola Artificial Harmonic Tremolo by String",
    "IR_Va_BB": "Viola Behind the Bridge",
    "IR_Va_BF": "Viola Behind the Fingerboard",
    "IR_Va_CLB": "Viola Col Legno Battuto by String",
    "IR_Va_CLT": "Viola Col Legno Tratto by String",
    "IR_Va_Hit": "Viola Hit On Body",
    "IR_Va_NHGl": "Viola Natural Harmonics Glissandi Menu",
    "IR_Va_Pegs": "Viola On The Tuning Pegs",
    "IR_Va_Bartok": "Viola Pizzicato Bartok by String",
    "IR_Va_SP": "Viola Sul Ponticello by String",
    "IR_Va_SPTrem": "Viola Sul Ponticello Tremolo by String",
    "IR_Va_ST": "Viola Sul Tasto by String",
    "IR_Va_STTrem": "Viola Sul Tasto Tremolo by String",
    "IR_Va_Chrom": "Viola Chromatic Scale",
    "IR_Va_Cresc": "Viola Cresc & Decrescendo KS",
    "IR_Va_Press": "Viola Ord & Pressured KS",
    "IR_Va_Pont": "Viola Ord & Sul Ponticello KS",
    "IR_Va_Tasto": "Viola Ord & Sul Tasto KS",
    "IR_Va_Trem": "Viola Ord & Tremolo KS",
    "IR_Va_PoTa": "Viola Sul Ponticello & Sul Tasto KS",
}

def multis(vep):
    b = open(vep, "rb").read(); i = 0; out = {}
    while (i := b.find(b"UVI4", i)) >= 0:
        try:
            n = int.from_bytes(b[i + 8:i + 12], "little"); x = zlib.decompressobj().decompress(b[i + 12:])[:n].decode("utf-8")
            pp = re.findall(r'ProgramPath="([^"]*)"', x)
            if pp and "/03 Viola/" in pp[0]:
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
