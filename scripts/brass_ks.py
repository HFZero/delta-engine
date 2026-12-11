# Brass and saxophone performers (horn, alto saxophone, trumpet, trombone): model + IRCAM Solo Instruments 2 parts, presets and keyswitches.
# IRCAM keyswitch notes = the note names at the end of the preset layers' DisplayName (C-2 = 0, so C-1 = 12, C0 = 24, C1 = 36), read from the
# Owner's VEP template AS_IR2_marzec.vep64 (copy) 2026-12-05. KS lists: (technique id, token path, layer name note, PROPOSED note or None).
# "move" = semitones the engine states move that part's keyswitches (scripts/ircam_ks_transpose.py), 0 = factory.
P = "PROPOSED token (not in Master Registry v1.9.0)."
NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
def n(s):
    i = 2 if len(s) > 1 and s[1] == "#" else 1
    return NAMES.index(s[:i]) + 12 * (int(s[i:]) + 2)

IR = "$IRCAM Solo Instruments 2.ufs/Presets/"
INSTR = {
 "horn": {"I": "Hn", "name": "French Horn", "model": "V_Hn_1", "model_preset": None, "perf": "horn_1",
          "model_label": "Acoustic Samples VBrass French Horn 1 (physically modelled, UVI Workstation), token V_Hn_1",
          "parts": {
   "IR_Hn_Cls": {"preset": IR + "10 French Horn/French Horn Classical/_French Horn Classical KS Wheel.uvip", "C": "Cls", "move": 0, "ks": [
     ("ordinario", "Ord", "C-1", None), ("sforzando", "sfz", "C#-1", None), ("staccato", "Stac", "D-1", None), ("flutter", "Flz", "D#-1", "IRCAM 'Flatterzunge'."),
     ("trill_min2", "Trill", "E-1", "Trill of a minor second."), ("trill_maj2", "TrillMaj2", "F-1", P + " Trill of a major second."), ("fortepiano", "sfp", "F#-1", "IRCAM 'Fortepiano'."),
     ("fixed_0_5s", "Fixed05", "G-1", P + " fixed duration 0.5 s, not mapped in the performer"), ("fixed_1s", "Fixed1", "G#-1", P + " fixed duration 1 s, not mapped in the performer")]},
   "IR_Hn_Ext": {"preset": IR + "10 French Horn/French Horn Extended/_French Horn Extended KS.uvip", "C": "Ext", "move": -12, "ks": [
     ("mute_ordinario", "Sord", "C0", "Horn mute (registry Sord = playing with a mute)."), ("mute_flutter", "Sord_Flz", "C#0", "Muted fluttertongue."),
     ("stopped_ordinario", "Stopped", "D0", P + " Hand-stopped horn (registry Mut is string muting by hand)."), ("stopped_flutter", "Stopped_Flz", "D#0", P + " Hand-stopped fluttertongue."),
     ("cuivre", "Cuivre", "E0", None), ("slap_pitched", "SlapP", "F0", None)]},
   "IR_Hn_Trns": {"preset": IR + "10 French Horn/French Horn Transitions/_French Horn Transitions KS.uvip", "C": "Trns", "move": -12, "ks": [
     ("ordinario_t", "OrdT", "C0", P + " Ordinario of the Transitions preset."), ("ord_to_flutter", "OrdToFlz", "C#0", P + " Ordinario to fluttertongue (as the flute)."),
     ("flutter_to_ord", "FlzToOrd", "D0", P + " Fluttertongue to ordinario (as the flute)."), ("ord_to_cuivre", "OrdToCuivre", "D#0", P + " Ordinario to cuivre."),
     ("cuivre_to_ord", "CuivreToOrd", "E0", P + " Cuivre to ordinario."), ("open_to_stopped", "OpenToStopped", "F0", P + " Open to hand-stopped."),
     ("stopped_to_open", "StoppedToOpen", "F#0", P + " Hand-stopped to open."), ("chromatic_scale", "ChromScale", "G0", P + " Chromatic scale gesture (as the bassoon).")]}}},
 "asax": {"I": "ASax", "name": "Alto Saxophone", "model": "V_ASax_1", "model_preset": "$VHorns-AltoSaxophones.ufs/Presets/Alto Sax.uvip", "perf": "asax_1",
          "model_label": "Acoustic Samples VHorns Alto Sax (physically modelled, UVI Workstation), token V_ASax_1",
          "parts": {
   "IR_ASax_Cls": {"preset": IR + "09 Saxophone Alto in Eb/Saxophone Classical/_Saxophone Alto Classical KS Wheel.uvip", "C": "Cls", "move": 0, "ks": [
     ("ordinario", "Ord", "C1", None), ("fortepiano", "sfp", "C#1", "IRCAM 'Fortepiano'."), ("staccato", "Stac", "D1", None), ("flutter", "Flz", "D#1", "IRCAM 'Flatterzunge'."),
     ("trill_min2", "Trill", "E1", "Trill of a minor second."), ("trill_maj2", "TrillMaj2", "F1", P + " Trill of a major second.")]},
   "IR_ASax_Ext": {"preset": IR + "09 Saxophone Alto in Eb/Saxophone Extended/_Saxophone Alto Extended KS.uvip", "C": "Ext", "move": 0, "ks": [
     ("double_tonguing", "DblT", "C0", None), ("quartertones", "QtrTone", "C#0", "Quartertones ordinario."), ("discolored_fingering", "AltF", "D0", "IRCAM 'Discolored Fingering'."),
     ("harmonic_fingering", "NH", "D#0", "IRCAM 'Harmonic Fingering' (as the oboe)."), ("slap_pitched", "SlapP", "E0", None), ("slap_unpitched", "SlapU", "F0", None),
     ("exploding_slap", "SlapExpl", "F#0", P + " Exploding slap, pitched."), ("bell_down_up", "BellDnUp", "G0", P + " Bell movement down to up."),
     ("bell_left_right", "BellLR", "G#0", P + " Bell movement left to right."), ("bisbigliando", "Bisbig", "A0", None),
     ("play_sing_m2_up", "PlaySingM2Up", "A#0", P + " Play and sing a major second up."), ("play_sing_gliss", "PlaySingGliss", "B0", P + " Play and sing, glissando."),
     ("play_sing_unison", "PlaySing", "C1", "Play and sing in unison."), ("multiphonics", "Mphon", "C#1", P + " Multiphonics menu (the preset's default entry)."),
     ("backwards", "Backwards", "D1", P + " Reversed note."), ("key_click", "KeyC", "D#1", None), ("aeolian", "AeolTone", "E1", None),
     ("blow_without_reed", "BlowNoReed", "F1", P + " Blowing without the reed (as the oboe).")]},
   "IR_ASax_FX": {"preset": IR + "09 Saxophone Alto in Eb/Saxophone Extended/Saxophone Alto FX KS.uvip", "C": "Ext", "move": 0, "ks": [
     ("harmonics_glissando", "HarmGliss", "C0", P + " Harmonics glissando."), ("kiss", "Kiss", "C#0", P + " Kiss (lips on the mouthpiece).")]},
   "IR_ASax_Trns": {"preset": IR + "09 Saxophone Alto in Eb/Saxophone Transitions/_Saxophone Alto Transitions KS.uvip", "C": "Trns", "move": 0, "ks": [
     ("ordinario_t", "OrdT", "C1", P + " Ordinario of the Transitions preset."), ("ord_to_flutter", "OrdToFlz", "C#1", P + " Ordinario to fluttertongue."),
     ("flutter_to_ord", "FlzToOrd", "D1", P + " Fluttertongue to ordinario."), ("crescendo", "cresc", "D#1", None), ("crescendo_decrescendo", "swell", "E1", None),
     ("decrescendo", "dim", "F1", None), ("gliss_slow", "GlissSlow", "F#1", P + " Glissando menu, slow."), ("gliss_med", "GlissMed", "G1", P + " Glissando menu, medium."),
     ("gliss_fast", "GlissFast", "G#1", P + " Glissando menu, fast."), ("chromatic_scale", "ChromScale", "A1", P + " Chromatic scale gesture.")]}}},
 "trumpet": {"I": "Tpt", "name": "Trumpet", "model": "V_Tpt_1", "model_preset": "$VHorns-Trumpet.ufs/Presets/Trumpet 1.uvip", "perf": "trumpet_1",
          "model_label": "Acoustic Samples VHorns Trumpet 1 (physically modelled, UVI Workstation), token V_Tpt_1",
          "parts": {
   "IR_Tpt_Cls": {"preset": IR + "11 Trumpet in C/Trumpet Classical/_Trumpet Classical KS Wheel.uvip", "C": "Cls", "move": 0, "ks": [
     ("ordinario", "Ord", "C1", None), ("sforzando", "sfz", "C#1", None), ("staccato", "Stac", "D1", None), ("flutter", "Flz", "D#1", "IRCAM 'Flatterzunge'."),
     ("trill_min2", "Trill", "E1", "Trill of a minor second."), ("trill_maj2", "TrillMaj2", "F1", P + " Trill of a major second."), ("fortepiano", "sfp", "F#1", "IRCAM 'Fortepiano'."),
     ("fixed_0_5s", "Fixed05", "G1", P + " fixed duration 0.5 s, not mapped in the performer"), ("fixed_1s", "Fixed1", "G#1", P + " fixed duration 1 s, not mapped in the performer")]},
   "IR_Tpt_Ext": {"preset": IR + "11 Trumpet in C/Trumpet Extended/_Trumpet Extended KS.uvip", "C": "Ext", "move": 0, "ks": [
     ("straight_ord", "SordStraight", "C0", P + " Straight mute."), ("straight_flutter", "SordStraight_Flz", "C#0", P + " Straight mute, fluttertongue."),
     ("harmon_ord", "SordHarmon", "D0", P + " Harmon mute."), ("harmon_flutter", "SordHarmon_Flz", "D#0", P + " Harmon mute, fluttertongue."),
     ("wah_open", "SordWahOpen", "E0", P + " Wah-wah mute, open."), ("wah_closed", "SordWahClosed", "F0", P + " Wah-wah mute, closed."),
     ("wah_open_flutter", "SordWahOpen_Flz", "F#0", P + " Wah-wah mute open, fluttertongue."), ("wah_closed_to_open", "SordWahClosedToOpen", "G0", P + " Wah-wah closed to open."),
     ("wah_open_to_closed", "SordWahOpenToClosed", "G#0", P + " Wah-wah open to closed."), ("cup_ord", "SordCup", "A0", P + " Cup mute."),
     ("cup_flutter", "SordCup_Flz", "A#0", P + " Cup mute, fluttertongue."), ("cuivre", "Cuivre", "B0", None), ("pedal_tone", "PedTone", "C1", None),
     ("slap_pitched", "SlapP", "C#1", None), ("vocalize_harmonics", "VocalHarm", "D1", P + " Vocalize on harmonics."),
     ("increasing_intervals", "IncrIntervals", "D#1", P + " Increasing intervals, legato (gesture).")]},
   "IR_Tpt_Trns": {"preset": IR + "11 Trumpet in C/Trumpet Transitions/_Trumpet Transitions KS.uvip", "C": "Trns", "move": 0, "ks": [
     ("ordinario_t", "OrdT", "C1", P + " Ordinario of the Transitions preset."), ("ord_to_flutter", "OrdToFlz", "C#1", P + " Ordinario to fluttertongue."),
     ("flutter_to_ord", "FlzToOrd", "D1", P + " Fluttertongue to ordinario."), ("ord_to_cuivre", "OrdToCuivre", "D#1", P + " Ordinario to cuivre."),
     ("cuivre_to_ord", "CuivreToOrd", "E1", P + " Cuivre to ordinario."), ("crescendo", "cresc", "F1", None), ("crescendo_decrescendo", "swell", "F#1", None),
     ("decrescendo", "dim", "G1", None), ("gliss_half_valve", "GlissHalfValve", "G#1", P + " Glissando menu, half valve."),
     ("gliss_embouchure", "GlissEmb", "A1", P + " Glissando menu, embouchure."), ("gliss_harmonics", "GlissHarm", "A#1", P + " Glissando menu, harmonics.")]}}},
 "trombone": {"I": "Tbn", "name": "Trombone", "model": "V_Tbn_1", "model_preset": "$VHorns-Trombone.ufs/Presets/Trombone 1.uvip", "perf": "trombone_1",
          "model_label": "Acoustic Samples VHorns Trombone 1 (physically modelled, UVI Workstation), token V_Tbn_1",
          "parts": {
   "IR_Tbn_Cls": {"preset": IR + "12 Trombone/Trombone Classical/_Trombone Classical KS Wheel.uvip", "C": "Cls", "move": 0, "ks": [
     ("ordinario", "Ord", "C-1", None), ("sforzando", "sfz", "C#-1", None), ("flutter", "Flz", "D-1", "IRCAM 'Flatterzunge'."), ("fortepiano", "sfp", "D#-1", "IRCAM 'Fortepiano'."),
     ("staccato", "Stac", "E-1", None), ("fixed_0_5s", "Fixed05", "F-1", P + " fixed duration 0.5 s, not mapped in the performer"),
     ("fixed_1s", "Fixed1", "F#-1", P + " fixed duration 1 s, not mapped in the performer")]},
   "IR_Tbn_Ext": {"preset": IR + "12 Trombone/Trombone Extended/_Trombone Extended KS.uvip", "C": "Ext", "move": 0, "ks": [
     ("straight_ord", "SordStraight", "C-1", P + " Straight mute."), ("straight_flutter", "SordStraight_Flz", "C#-1", P + " Straight mute, fluttertongue."),
     ("harmon_ord", "SordHarmon", "D-1", P + " Harmon mute."), ("harmon_flutter", "SordHarmon_Flz", "D#-1", P + " Harmon mute, fluttertongue."),
     ("wah_open", "SordWahOpen", "E-1", P + " Wah-wah mute, open."), ("wah_closed", "SordWahClosed", "F-1", P + " Wah-wah mute, closed."),
     ("wah_open_flutter", "SordWahOpen_Flz", "F#-1", P + " Wah-wah mute open, fluttertongue."), ("wah_closed_flutter", "SordWahClosed_Flz", "G-1", P + " Wah-wah mute closed, fluttertongue."),
     ("wah_closed_to_open", "SordWahClosedToOpen", "G#-1", P + " Wah-wah closed to open."), ("wah_open_to_closed", "SordWahOpenToClosed", "A-1", P + " Wah-wah open to closed."),
     ("cup_ord", "SordCup", "A#-1", P + " Cup mute."), ("cup_flutter", "SordCup_Flz", "B-1", P + " Cup mute, fluttertongue."), ("cuivre", "Cuivre", "C0", None),
     ("no_mouthpiece", "NoMouthpiece", "C#0", P + " Played without the mouthpiece."), ("pedal_tone", "PedTone", "D0", None), ("slap_pitched", "SlapP", "D#0", None)]},
   "IR_Tbn_Trns": {"preset": IR + "12 Trombone/Trombone Transitions/_Trombone Transitions KS.uvip", "C": "Trns", "move": 0, "ks": [
     ("ordinario_t", "OrdT", "C-1", P + " Ordinario of the Transitions preset."), ("ord_to_flutter", "OrdToFlz", "C#-1", P + " Ordinario to fluttertongue."),
     ("flutter_to_ord", "FlzToOrd", "D-1", P + " Fluttertongue to ordinario."), ("ord_to_cuivre", "OrdToCuivre", "D#-1", P + " Ordinario to cuivre."),
     ("cuivre_to_ord", "CuivreToOrd", "E-1", P + " Cuivre to ordinario."), ("crescendo", "cresc", "F-1", None), ("crescendo_decrescendo", "swell", "F#-1", None),
     ("decrescendo", "dim", "G-1", None), ("glissando", "Gliss", "G#-1", "IRCAM 'Glissando Menu' (slide glissando, the preset's default entry).")]},
   "IR_Tbn_Chrom": {"preset": IR + "12 Trombone/Trombone Transitions/Trombone Chromatic Scale.uvip", "C": "Trns", "move": 0, "ks": [
     ("chromatic_scale", "ChromScale", None, P + " Chromatic scale gesture (preset without keyswitches).")]}}},
}
def ks_note(part, name):
    """keyswitch note in the engine state (factory note + the part's move), None = no keyswitch"""
    return None if name is None else n(name) + part["move"]
