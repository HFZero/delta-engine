# Viola performer techniques: one table for profiles (viola_profiles.py), level scan (demo/viola_scan.py) and the demo (demo/viola_improv.py).
# IRCAM Solo Instruments 2 "03 Viola": keyswitch notes from the layer names of the template presets (C0 = 24, UVI naming; printed by viola_states.py).
# All keyswitches (24..41) lie below the viola's lowest note C3 = 48: none moved.
# Tokens: technique_notation.json tokens (delta-midi PR 82) where one fits, Master Registry v1.9.0 D_Set for dynamics shapes,
# otherwise PROPOSED (marked in the profile notes).
# Each row: (technique id, token path, keyswitch note or None, proposed?, note)
P = True
IRCAM = {
 "IR_Va_Cls": ("Viola Classical KS Wheel", [
    ("ordinario", "Ord", 24, False, "IRCAM Ordinario (vibrato)."),
    ("non_vibrato", "NonVib", 25, P, "Ordinario non vibrato."),
    ("tremolo", "Trem", 26, False, "Bowed (unmeasured) tremolo."),
    ("fortepiano", "sfp", 27, False, "IRCAM 'Fortepiano'."),
    ("sforzando", "sfz", 28, False, None),
    ("staccato", "Stac", 29, False, None),
    ("pizzicato", "Pizz", 30, False, None),
    ("pizzicato_secco", "PizzSecco", 31, P, "Dry, damped pizzicato."),
    ("trill_maj2", "TrillMaj2", 32, P, "Trill of a major second (as on the woodwinds)."),
    ("trill_min2", "Trill", 33, False, "Trill of a minor second."),
    ("fixed_0_5s", "Fixed05", 34, P, "Fixed duration 0.5 s (manual 'Durations')."),
    ("fixed_1s", "Fixed1", 35, P, "Fixed duration 1 s.")]),
 "IR_Va_Mute": ("Viola Muted KS Wheel", [
    ("mute_ordinario", "Sord", 24, False, "Con sordino, ordinario."),
    ("mute_non_vibrato", "Sord_NonVib", 25, P, "Con sordino, non vibrato."),
    ("mute_tremolo", "Sord_Trem", 26, False, "Con sordino, tremolo."),
    ("lead_mute_ordinario", "Sord_Lead", 27, P, "Heavy (practice / lead) mute, ordinario. Sord is a token; the Lead qualifier is proposed."),
    ("lead_mute_non_vibrato", "Sord_Lead_NonVib", 28, P, "Lead mute, non vibrato."),
    ("lead_mute_tremolo", "Sord_Lead_Trem", 29, P, "Lead mute, tremolo.")]),
 "IR_Va_AH": ("Viola Artificial Harmonic by String", [("artificial_harmonic", "AH", None, False, "Sounding pitch; string chosen by the preset.")]),
 "IR_Va_AHTrem": ("Viola Artificial Harmonic Tremolo by String", [("artificial_harmonic_tremolo", "AH_Trem", None, False, None)]),
 "IR_Va_BB": ("Viola Behind the Bridge", [("behind_the_bridge", "BB", None, P, "Registry T_Set BB; not in technique_notation.")]),
 "IR_Va_BF": ("Viola Behind the Fingerboard", [("behind_the_fingerboard", "BF", None, P, "Bowing between the fingerboard and the nut side (behind the fingerboard).")]),
 "IR_Va_CLB": ("Viola Col Legno Battuto by String", [("col_legno_battuto", "CLeg", None, False, "Col legno battuto (struck); technique_notation CLeg = c.l.b.")]),
 "IR_Va_CLT": ("Viola Col Legno Tratto by String", [("col_legno_tratto", "CLeg_Trtt", None, P, "Col legno tratto (drawn); Trtt = registry A_Set Tratto.")]),
 "IR_Va_Hit": ("Viola Hit On Body", [("hit_on_body", "Hit", None, P, "Registry A_Set Hit (hand on the body); not in technique_notation.")]),
 "IR_Va_NHGl": ("Viola Natural Harmonics Glissandi Menu", [
    ("nh_gliss_up_slow", "NH_Gliss_UpSlow", 36, P, "Natural harmonics glissando up, slow."),
    ("nh_gliss_down_slow", "NH_Gliss_DnSlow", 37, P, None), ("nh_gliss_up_med", "NH_Gliss_UpMed", 38, P, None),
    ("nh_gliss_down_med", "NH_Gliss_DnMed", 39, P, None), ("nh_gliss_up_fast", "NH_Gliss_UpFast", 40, P, None),
    ("nh_gliss_down_fast", "NH_Gliss_DnFast", 41, P, None)]),
 "IR_Va_Pegs": ("Viola On The Tuning Pegs", [("on_the_pegs", "Pegs", None, P, "Bowing on the tuning pegs.")]),
 "IR_Va_Bartok": ("Viola Pizzicato Bartok by String", [("pizzicato_bartok", "PizzBartok", None, False, "technique_notation PizzBartok (registry A_Set Bartok).")]),
 "IR_Va_SP": ("Viola Sul Ponticello by String", [("sul_ponticello", "SP", None, False, None)]),
 "IR_Va_SPTrem": ("Viola Sul Ponticello Tremolo by String", [("sul_ponticello_tremolo", "SP_Trem", None, False, None)]),
 "IR_Va_ST": ("Viola Sul Tasto by String", [("sul_tasto", "ST", None, False, None)]),
 "IR_Va_STTrem": ("Viola Sul Tasto Tremolo by String", [("sul_tasto_tremolo", "ST_Trem", None, False, None)]),
 "IR_Va_Chrom": ("Viola Chromatic Scale", [("chromatic_scale", "ChromScale", None, P, "Chromatic scale gesture (as on the bassoon).")]),
 "IR_Va_Cresc": ("Viola Cresc & Decrescendo KS", [
    ("crescendo", "cresc", 36, False, None), ("crescendo_decrescendo", "swell", 37, False, None), ("decrescendo", "dim", 38, False, None)]),
 "IR_Va_Press": ("Viola Ord & Pressured KS", [
    ("ord_to_pressured", "OrdToPress", 36, P, "Ordinario to pressured (overpressure) bow."), ("pressured_to_ord", "PressToOrd", 37, P, None)]),
 "IR_Va_Pont": ("Viola Ord & Sul Ponticello KS", [("ord_to_sp", "OrdToSP", 36, P, None), ("sp_to_ord", "SPToOrd", 37, P, None)]),
 "IR_Va_Tasto": ("Viola Ord & Sul Tasto KS", [("ord_to_st", "OrdToST", 36, P, None), ("st_to_ord", "STToOrd", 37, P, None)]),
 "IR_Va_Trem": ("Viola Ord & Tremolo KS", [("ord_to_trem", "OrdToTrem", 36, P, None), ("trem_to_ord", "TremToOrd", 37, P, "Layer C#1 is named 'Ordinario to Tremolo' in the factory preset too; presumably the reverse gesture (unverified).")]),
 "IR_Va_PoTa": ("Viola Sul Ponticello & Sul Tasto KS", [("sp_to_st", "SPToST", 36, P, None), ("st_to_sp", "STToSP", 37, P, None)]),
}
# Samplemodeling Viola Solo v2.0.4 (Kontakt): keyswitches C1 = 36 (manual p.45-46, middle C = C3 = 60). Velocity 127 latches; every articulation
# keyswitch is preceded by C1 (reset to solo mode, select.before) because two latched articulations must never be active together.
SM_TOKEN = "SM_Va_Solo"
SM_KS = [
    ("ordinario", "Ord", 36, False, "Solo mode (C1, also the reset keyswitch). Legato / portamento / detache by overlapping notes and velocity."),
    ("legato", "Leg", 36, False, "Overlapping notes: velocity 70-90 legato, lower = portamento (manual p.42)."),
    ("portamento", "Port", 36, False, "Overlapping notes with low velocity (< 40); duration also CC26 / CC5."),
    ("detache", "Det", 38, False, "D1: bow change / detache mode (or CC64)."),
    ("legato_crescendo", "Leg_cresc", 39, P, "D#1: expressive crescendo on each legato note."),
    ("tremolo", "Trem", 40, False, "E1: automated tremolo, rate CC19."),
    ("pizzicato", "Pizz", 41, False, "F1: dynamics by velocity, slap above 110."),
    ("col_legno", "CLeg", 42, False, "F#1: col legno."),
    ("harmonics", "Harm", 43, False, "G1: natural / artificial harmonics, sounding one octave higher than the played key."),
    ("poly", "Poly", 37, P, "C#1: poly (arpeggio) mode, chords."),
]
SM_CC = [  # techniques selected by a controller (CC38 attack type, manual p.20)
    ("spiccato", "Spic", 38, 100, 64, False, "CC38 >= 75 spiccato attack (100 = the former maximum, above = harder); velocity > 40."),
    ("marcato", "Marc", 38, 20, 64, False, "CC38 <= 53 marcato attack (20 = the former maximum, below = harder); velocity > 40."),
    ("martele", "Mart", 38, 8, 64, False, "Martele as the strongest marcato attack (CC38 8) on short detached notes."),
]
