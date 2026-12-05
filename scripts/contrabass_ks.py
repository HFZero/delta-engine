# Double bass performer techniques: one table for profiles (contrabass_profiles.py), level scan (demo/contrabass_scan.py) and the demo (demo/contrabass_improv.py).
# IRCAM Solo Instruments 2 "01 Contrabass": keyswitch notes from the layer names of the template presets (C0 = 24, UVI naming; printed by
# contrabass_states.py). IRCAM plays at sounding pitch (E1 = 28 is the low E string). Classical / Muted sit at C-1..B-1 (12..23); the menus /
# transitions at C0.. (24..29) reach the low E (28): those presets were moved -12 to C-1.. (12..17) with ircam_ks_transpose.py
# (engine states before: *.state.ks24.json).
# Tokens: technique_notation.json tokens (delta-midi PR 82) where one fits, Master Registry v1.9.0 D_Set for dynamics shapes,
# otherwise PROPOSED (marked in the profile notes).
# Each row: (technique id, token path, keyswitch note or None, proposed?, note)
P = True
IRCAM = {
 "IR_Cb_Cls": ("Contrabass Classical KS Wheel", [
    ("ordinario", "Ord", 12, False, "IRCAM Ordinario (vibrato)."),
    ("non_vibrato", "NonVib", 13, P, "Ordinario non vibrato."),
    ("tremolo", "Trem", 14, False, "Bowed (unmeasured) tremolo."),
    ("fortepiano", "sfp", 15, False, "IRCAM 'Fortepiano'."),
    ("sforzando", "sfz", 16, False, None),
    ("staccato", "Stac", 17, False, None),
    ("pizzicato", "Pizz", 18, False, None),
    ("pizzicato_secco", "PizzSecco", 19, P, "Dry, damped pizzicato."),
    ("trill_maj2", "TrillMaj2", 20, P, "Trill of a major second (as on the woodwinds)."),
    ("trill_min2", "Trill", 21, False, "Trill of a minor second."),
    ("fixed_0_5s", "Fixed05", 22, P, "Fixed duration 0.5 s (manual 'Durations')."),
    ("fixed_1s", "Fixed1", 23, P, "Fixed duration 1 s.")]),
 "IR_Cb_Mute": ("Contrabass Muted KS Wheel", [
    ("mute_ordinario", "Sord", 12, False, "Con sordino, ordinario."),
    ("mute_non_vibrato", "Sord_NonVib", 13, P, "Con sordino, non vibrato."),
    ("mute_tremolo", "Sord_Trem", 14, False, "Con sordino, tremolo.")]),
 "IR_Cb_AH": ("Contrabass Artificial Harmonic by String", [("artificial_harmonic", "AH", None, False, "Sounding pitch; string chosen by the preset.")]),
 "IR_Cb_AHTrem": ("Contrabass Artificial Harmonic Tremolo by String", [("artificial_harmonic_tremolo", "AH_Trem", None, False, None)]),
 "IR_Cb_BB": ("Contrabass Behind The Bridge", [("behind_the_bridge", "BB", None, P, "Registry T_Set BB; not in technique_notation.")]),
 "IR_Cb_CLB": ("Contrabass Col Legno Battuto by String", [("col_legno_battuto", "CLeg", None, False, "Col legno battuto (struck); technique_notation CLeg = c.l.b.")]),
 "IR_Cb_CLT": ("Contrabass Col Legno Tratto by String", [("col_legno_tratto", "CLeg_Trtt", None, P, "Col legno tratto (drawn); Trtt = registry A_Set Tratto.")]),
 "IR_Cb_Hit": ("Contrabass Hit On Body", [("hit_on_body", "Hit", None, P, "Registry A_Set Hit (hand on the body); not in technique_notation.")]),
 "IR_Cb_NHGl": ("Contrabass Natural Harmonics Glissandi Menu", [
    ("nh_gliss_up_slow", "NH_Gliss_UpSlow", 12, P, "Natural harmonics glissando up, slow."),
    ("nh_gliss_down_slow", "NH_Gliss_DnSlow", 13, P, None), ("nh_gliss_up_med", "NH_Gliss_UpMed", 14, P, None),
    ("nh_gliss_down_med", "NH_Gliss_DnMed", 15, P, None), ("nh_gliss_up_fast", "NH_Gliss_UpFast", 16, P, None),
    ("nh_gliss_down_fast", "NH_Gliss_DnFast", 17, P, None)]),
 "IR_Cb_Pegs": ("Contrabass On The Tuning Pegs", [("on_the_pegs", "Pegs", None, P, "Bowing on the tuning pegs.")]),
 "IR_Cb_Bartok": ("Contrabass Pizzicato Bartok by String", [("pizzicato_bartok", "PizzBartok", None, False, "technique_notation PizzBartok (registry A_Set Bartok).")]),
 "IR_Cb_SP": ("Contrabass Sul Ponticello by String", [("sul_ponticello", "SP", None, False, None)]),
 "IR_Cb_SPTrem": ("Contrabass Sul Ponticello Tremolo by String", [("sul_ponticello_tremolo", "SP_Trem", None, False, None)]),
 "IR_Cb_ST": ("Contrabass Sul Tasto by String", [("sul_tasto", "ST", None, False, None)]),
 "IR_Cb_STTrem": ("Contrabass Sul Tasto Tremolo by String", [("sul_tasto_tremolo", "ST_Trem", None, False, None)]),
 "IR_Cb_Chrom": ("Contrabass Chromatic Scale", [("chromatic_scale", "ChromScale", None, P, "Chromatic scale gesture (as on the bassoon).")]),
 "IR_Cb_Cresc": ("Contrabass Cresc & Decrescendo KS", [
    ("crescendo", "cresc", 12, False, None), ("crescendo_decrescendo", "swell", 13, False, None), ("decrescendo", "dim", 14, False, None)]),
 "IR_Cb_Press": ("Contrabass Ord & Pressured KS", [
    ("ord_to_pressured", "OrdToPress", 12, P, "Ordinario to pressured (overpressure) bow."), ("pressured_to_ord", "PressToOrd", 13, P, None)]),
 "IR_Cb_Pont": ("Contrabass Ord & Sul Ponticello KS", [("ord_to_sp", "OrdToSP", 12, P, None), ("sp_to_ord", "SPToOrd", 13, P, None)]),
 "IR_Cb_Tasto": ("Contrabass Ord & Sul Tasto KS", [("ord_to_st", "OrdToST", 12, P, None), ("st_to_ord", "STToOrd", 13, P, None)]),
 "IR_Cb_Trem": ("Contrabass Ord & Tremolo KS", [("ord_to_trem", "OrdToTrem", 12, P, None), ("trem_to_ord", "TremToOrd", 13, P, "Layer C#0 'Tremolo to Ordinario'.")]),
 "IR_Cb_PoTa": ("Contrabass Sul Ponticello & Sul Tasto", [("sp_to_st", "SPToST", 12, P, None), ("st_to_sp", "STToSP", 13, P, None)]),
}
# Samplemodeling Double Bass Solo v2.0.4 (Kontakt): keys sound an octave lower than played (manual: key range B0..E4, sounding B-1..E3); the script's Transpose knob
# (host parameter 3 'Transp') is set to +12 st in the state, so keys = sounding pitch like IRCAM, and the keyswitches move with it from C0 = 24 to C-1 = 12. Velocity 127 latches; every articulation
# keyswitch is preceded by C-1 (reset to solo mode, select.before) because two latched articulations must never be active together.
SM_TOKEN = "SM_Cb_Solo"
SM_KS = [
    ("ordinario", "Ord", 12, False, "Solo mode (C-1, also the reset keyswitch). Legato / portamento / detache by overlapping notes and velocity."),
    ("legato", "Leg", 12, False, "Overlapping notes: velocity 70-90 legato, lower = portamento (manual p.42)."),
    ("portamento", "Port", 12, False, "Overlapping notes with low velocity (< 40); duration also CC26 / CC5."),
    ("detache", "Det", 14, False, "D-1: bow change / detache mode (or CC64)."),
    ("legato_crescendo", "Leg_cresc", 15, P, "D#-1: expressive crescendo on each legato note."),
    ("tremolo", "Trem", 16, False, "E-1: automated tremolo, rate CC19."),
    ("pizzicato", "Pizz", 17, False, "F-1: dynamics by velocity, slap above 110."),
    ("col_legno", "CLeg", 18, False, "F#-1: col legno."),
    ("harmonics", "Harm", 19, False, "G-1: natural / artificial harmonics, sounding one octave higher than the played key."),
    ("poly", "Poly", 13, P, "C#-1: poly (arpeggio) mode, chords."),
]
SM_CC = [  # techniques selected by a controller (CC38 attack type, manual p.20)
    ("spiccato", "Spic", 38, 100, 64, False, "CC38 >= 75 spiccato attack (100 = the former maximum, above = harder); velocity > 40."),
    ("marcato", "Marc", 38, 20, 64, False, "CC38 <= 53 marcato attack (20 = the former maximum, below = harder); velocity > 40."),
    ("martele", "Mart", 38, 8, 64, False, "Martele as the strongest marcato attack (CC38 8) on short detached notes."),
]
