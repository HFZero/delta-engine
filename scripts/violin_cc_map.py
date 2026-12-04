# Samplemodeling Solo Strings v2.0.4 violin (Kontakt 8, token SM_Vn_Solo): CC table and the performer's setup values.
# Unlike the Acoustic Samples UVI models, the Samplemodeling Kontakt script has fixed, vendor-defined controllers (manual "Controller (CC) list.pdf");
# they cannot be re-learned the way scripts/*_cc_map.py re-learn the UVI script parameters. What matches the Owner's universal scheme:
#   CC11 = dynamics (expression), CC1 = vibrato intensity -> composer CC11 / CC1 pass through unchanged.
# What does not match:
#   - no microphones (anechoic recording + "early reflections" IR, CC29): composer CC109-113 are dropped (profile mics.channels empty);
#   - CC90-93 = timbral shaping of harmonics (CC90 = pseudo-formant shift) -> the scheme's EQ CC88-90 must NOT be sent to this part
#     (CC88/89 are unused by the script, CC90 would shift the formant). Open item: engine per-part CC drop list.
#   - CC14-38 are string controls (bow noise, attack, release, ...), not the wind script parameters of the UVI scheme.
# This script (a) prints / writes the table as JSON, (b) with a socket, sends the setup values raw to the loaded part and saves its state:
#   python3 violin_cc_map.py table <out.json>
#   python3 violin_cc_map.py apply <socket> [token]
import json, sys

CC = {
    1: ("vibrato intensity", "composer CC1"),
    5: ("portamento time (weight vs velocity, see menu)", None),
    7: ("volume", None),
    10: ("pan", None),
    11: ("expression = dynamics pp..ff (60-70 comfortable, 90-95 high)", "composer CC11"),
    14: ("distance", None),
    19: ("vibrato rate / tremolo rate", None),
    21: ("bow noise (+-6 dB, 64 = as recorded)", None),
    22: ("overtones (out-of-Helmholtz)", None),
    23: ("vibrato delay", None),
    24: ("dynamics-to-pitch modulation (solo 30-50)", None),
    25: ("initial dynamics ramp (127 = automatic attack ramp)", None),
    26: ("attack duration / marcato duration", None),
    27: ("release type (>64 off the string, <64 on the string)", None),
    28: ("attack detuning (solo 40-50)", None),
    29: ("early reflections (radiation pattern IR), default 90", None),
    31: ("early reflections pre-delay", None),
    33: ("dynamic modulation (solo ~35)", None),
    34: ("reverb level", None),
    35: ("reverb IR length", None),
    36: ("reverb pre-delay", None),
    38: ("attack type: 54-74 sustain, 75-127 spiccato, 0-53 marcato (velocity > 40)", "technique Spic / Marc (controller select)"),
    64: ("sustain pedal = bow change / detache mode", None),
    90: ("harmonics formant shift", None),
    91: ("harmonic group 1 gain", None),
    92: ("harmonic group 2 gain", None),
    93: ("harmonic group 3 gain", None),
    98: ("reverb IR select", None),
    100: ("body IR select", None),
}
# Keyswitches of the solo violin (manual p.45-46, middle C = C3 = 60, so C1 = 36). Velocity > 86 latches the keyswitch, lower is momentary.
KS = {35: "B0 microtuning", 36: "C1 solo mode (default, reset)", 37: "C#1 poly (arpeggio)", 38: "D1 bow change / detache", 39: "D#1 legato-crescendo",
      40: "E1 tremolo", 41: "F1 pizzicato", 42: "F#1 col legno", 43: "G1 harmonics (sound an octave higher)", 44: "G#1 open strings",
      45: "A1 low positions (default)", 46: "A#1 higher positions", 47: "B1 reserved", 48: "C2 highest positions (violin only)"}
# Setup sent once to the part and saved into its state. The Owner's template instance (SM_So_Vln1_01) already carries its own settings,
# read back as host parameters 2026-12-04: CC19 vib rate 77, CC23 vib delay 35, CC24 dyn-to-pitch 35, CC27 release 115, CC28 attack detune 35,
# CC29 early reflections 80, CC31 predelay 63, CC33 dyn mod 35, CC34 reverb 0, CC38 64 (sustain). Those are kept; only the body changes:
# CC100 selects the body IR, 8 steps of 16: Vln S 1..7 = 0..111, Vln S Sord = 112..127 (step centres 8, 24, ... 120).
# Vln S 2 (CC100 24) is spectrally closest to IRCAM Ordinario (scripts/demo/violin_body.py). Reverb forced off (DELTA Acoustics is the room).
SETUP = {100: 24, 34: 0}
BODIES = {f"Vln S {k + 1}": 16 * k + 8 for k in range(7)} | {"Vln S Sord": 120}

if __name__ == "__main__":
    if sys.argv[1] == "table":
        json.dump({"cc": {k: {"function": f, "delta": d} for k, (f, d) in CC.items()}, "keyswitches": KS, "setup": SETUP}, open(sys.argv[2], "w"), indent=1)
        print("written", sys.argv[2])
    elif sys.argv[1] == "apply":
        sys.path.insert(0, __file__.rsplit("/", 1)[0] + "/timbre")
        from lib import Engine
        e = Engine(sys.argv[2]); tok = sys.argv[3] if len(sys.argv) > 3 else "SM_Vn_Solo"
        pos = e.call({"cmd": "engine.status"})["anchor"]["position"] + 4800
        ev = [{"at": pos, "type": "cc", "channel": 1, "controller": k, "value": v} for k, v in SETUP.items()]
        print(e.call({"cmd": "events.schedule", "token": tok, "events": ev}))
        import time; time.sleep(1.0)
        print(e.call({"cmd": "instrument.state.save", "token": tok}))
