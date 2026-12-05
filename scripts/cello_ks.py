# Cello performer techniques: one table for profiles (cello_profiles.py), level scan (demo/cello_scan.py) and the demo (demo/cello_improv.py).
# IRCAM Solo Instruments 2 "02 Cello": keyswitch notes from the layer names of the template presets (C0 = 24, UVI naming; printed by cello_states.py).
# The factory cello presets already put Classical / Muted at C-1..B-1 (12..23) and the menus / transitions at C0.. (24..29):
# all below the cello's lowest note C2 = 36, none moved.
# Tokens: technique_notation.json tokens (delta-midi PR 82) where one fits, Master Registry v1.9.0 D_Set for dynamics shapes,
# otherwise PROPOSED (marked in the profile notes).
# Each row: (technique id, token path, keyswitch note or None, proposed?, note)
P = True
IRCAM = {
 "IR_Vc_Cls": ("Cello Classical KS Wheel", [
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
 "IR_Vc_Mute": ("Cello Muted KS Wheel", [
    ("lead_mute_ordinario", "Sord_Lead", 12, P, "Heavy (practice / lead) mute, ordinario. Sord is a token; the Lead qualifier is proposed."),
    ("lead_mute_non_vibrato", "Sord_Lead_NonVib", 13, P, "Lead mute, non vibrato."),
    ("lead_mute_tremolo", "Sord_Lead_Trem", 14, P, "Lead mute, tremolo."),
    ("mute_ordinario", "Sord", 15, False, "Con sordino, ordinario."),
    ("mute_non_vibrato", "Sord_NonVib", 16, P, "Con sordino, non vibrato."),
    ("mute_tremolo", "Sord_Trem", 17, False, "Con sordino, tremolo.")]),
 "IR_Vc_AH": ("Cello Artificial Harmonic by String", [("artificial_harmonic", "AH", None, False, "Sounding pitch; string chosen by the preset.")]),
 "IR_Vc_AHTrem": ("Cello Artificial Harmonic Tremolo by String", [("artificial_harmonic_tremolo", "AH_Trem", None, False, None)]),
 "IR_Vc_CLB": ("Cello Col Legno Battuto by String", [("col_legno_battuto", "CLeg", None, False, "Col legno battuto (struck); technique_notation CLeg = c.l.b.")]),
 "IR_Vc_CLT": ("Cello Col Legno Tratto by String", [("col_legno_tratto", "CLeg_Trtt", None, P, "Col legno tratto (drawn); Trtt = registry A_Set Tratto.")]),
 "IR_Vc_Hit": ("Cello Hit On Body", [("hit_on_body", "Hit", None, P, "Registry A_Set Hit (hand on the body); not in technique_notation.")]),
 "IR_Vc_NHGl": ("Cello Natural Harmonics Glissandi Menu", [
    ("nh_gliss_up_slow", "NH_Gliss_UpSlow", 24, P, "Natural harmonics glissando up, slow."),
    ("nh_gliss_down_slow", "NH_Gliss_DnSlow", 25, P, None), ("nh_gliss_up_med", "NH_Gliss_UpMed", 26, P, None),
    ("nh_gliss_down_med", "NH_Gliss_DnMed", 27, P, None), ("nh_gliss_up_fast", "NH_Gliss_UpFast", 28, P, None),
    ("nh_gliss_down_fast", "NH_Gliss_DnFast", 29, P, None)]),
 "IR_Vc_Pegs": ("Cello On The Tuning Pegs", [("on_the_pegs", "Pegs", None, P, "Bowing on the tuning pegs.")]),
 "IR_Vc_Bartok": ("Cello Pizzicato Bartok by String", [("pizzicato_bartok", "PizzBartok", None, False, "technique_notation PizzBartok (registry A_Set Bartok).")]),
 "IR_Vc_SP": ("Cello Sul Ponticello by String", [("sul_ponticello", "SP", None, False, None)]),
 "IR_Vc_SPTrem": ("Cello Sul Ponticello Tremolo by String", [("sul_ponticello_tremolo", "SP_Trem", None, False, None)]),
 "IR_Vc_ST": ("Cello Sul Tasto by String", [("sul_tasto", "ST", None, False, None)]),
 "IR_Vc_STTrem": ("Cello Sul Tasto Tremolo by String", [("sul_tasto_tremolo", "ST_Trem", None, False, None)]),
 "IR_Vc_Chrom": ("Cello Chromatic Scale", [("chromatic_scale", "ChromScale", None, P, "Chromatic scale gesture (as on the bassoon).")]),
 "IR_Vc_Cresc": ("Cello Cresc & Decrescendo KS", [
    ("crescendo", "cresc", 24, False, None), ("crescendo_decrescendo", "swell", 25, False, None), ("decrescendo", "dim", 26, False, None)]),
 "IR_Vc_Press": ("Cello Ord & Pressured KS", [
    ("ord_to_pressured", "OrdToPress", 24, P, "Ordinario to pressured (overpressure) bow."), ("pressured_to_ord", "PressToOrd", 25, P, None)]),
 "IR_Vc_Pont": ("Cello Ord & Sul Ponticello KS", [("ord_to_sp", "OrdToSP", 24, P, None), ("sp_to_ord", "SPToOrd", 25, P, None)]),
 "IR_Vc_Tasto": ("Cello Ord & Sul Tasto KS", [("ord_to_st", "OrdToST", 24, P, None), ("st_to_ord", "STToOrd", 25, P, None)]),
 "IR_Vc_Trem": ("Cello Ord & Tremolo KS", [("ord_to_trem", "OrdToTrem", 24, P, None), ("trem_to_ord", "TremToOrd", 25, P, "Layer C#0 'Tremolo to Ordinario'.")]),
 "IR_Vc_PoTa": ("Cello Sul Ponticello & Sul Tasto KS", [("sp_to_st", "SPToST", 24, P, None), ("st_to_sp", "STToSP", 25, P, None)]),
}
# Samplemodeling Cello Solo v2.0.4 (Kontakt): keyswitches C0 = 24 (manual 'The Keyswitches': cellos B-1..B0; middle C = C3 = 60). Velocity 127 latches; every articulation
# keyswitch is preceded by C0 (reset to solo mode, select.before) because two latched articulations must never be active together.
SM_TOKEN = "SM_Vc_Solo"
SM_KS = [
    ("ordinario", "Ord", 24, False, "Solo mode (C0, also the reset keyswitch). Legato / portamento / detache by overlapping notes and velocity."),
    ("legato", "Leg", 24, False, "Overlapping notes: velocity 70-90 legato, lower = portamento (manual p.42)."),
    ("portamento", "Port", 24, False, "Overlapping notes with low velocity (< 40); duration also CC26 / CC5."),
    ("detache", "Det", 26, False, "D0: bow change / detache mode (or CC64)."),
    ("legato_crescendo", "Leg_cresc", 27, P, "D#0: expressive crescendo on each legato note."),
    ("tremolo", "Trem", 28, False, "E0: automated tremolo, rate CC19."),
    ("pizzicato", "Pizz", 29, False, "F0: dynamics by velocity, slap above 110."),
    ("col_legno", "CLeg", 30, False, "F#0: col legno."),
    ("harmonics", "Harm", 31, False, "G0: natural / artificial harmonics, sounding one octave higher than the played key."),
    ("poly", "Poly", 25, P, "C#0: poly (arpeggio) mode, chords."),
]
SM_CC = [  # techniques selected by a controller (CC38 attack type, manual p.20)
    ("spiccato", "Spic", 38, 100, 64, False, "CC38 >= 75 spiccato attack (100 = the former maximum, above = harder); velocity > 40."),
    ("marcato", "Marc", 38, 20, 64, False, "CC38 <= 53 marcato attack (20 = the former maximum, below = harder); velocity > 40."),
    ("martele", "Mart", 38, 8, 64, False, "Martele as the strongest marcato attack (CC38 8) on short detached notes."),
]
