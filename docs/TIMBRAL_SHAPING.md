# Timbral Shaping (Sample Modeling strings): measurements, bar layout, CC ownership

Status: ownership DECIDED by the Owner 2026-12-08 (composer only, section below); bar layout accepted, bars not set yet. No code or plugin state changes. Measurements: Mac, M1 running, dry, CC11 80,
7 pitches per instrument, median of harmonics 2..10 against CC 64, noise about +-0.3 dB.

## Measured

- Violin: only CC91 acts (the Owner's bars 3-9 form one group). Linear over 0..127, 64 neutral. CC91 0: H5 -7.3, H6 -12.4, H7 -7.8 dB;
  127: H4 +3.0, H5 +6.7, H6 +11.7, H7 +7.2 dB, spectral centroid +43 %. The level moves too (127: RMS -2.1 dB, 0: +3.0 dB).
  CC92 / CC93 inert. CC90 (formant shift) reshapes: with CC91 127, CC90 0 gives H3 +14.5 dB, CC90 127 gives H10 +7.6 dB.
- Viola, cello, double bass: CC90-93 have no effect (< 0.7 dB). Bars are zero in the engine states and in every solo instance of
  the Owner's template (`SM_Strings.vep64`), so there is no state to extract.
- Kontakt exposes only Hrm Shft and Hrm Lvl 1-3 to the host (= CC90-93); the bars themselves are not parameters and the state is
  compressed, so bars can only be set in the Kontakt window.
- A CC jump 0 -> 127 is smoothed by the plugin over 250-265 ms (starts after about 10 ms), no sample discontinuity. A CC sent to a
  sleeping part acts the same as on an awake one.
- Senders of CC90-93 today: only the xypad prototype (`delta-m1/xypad`). Performer init sends CC11 and CC1 only.
- Not measured: vibrato on, other dynamics, legato transitions, ensemble / chamber instances, by ear.

## Proposed bar layout: three independent groups

Zero bars between groups make CC91 / CC92 / CC93 three separate knobs (today all bars form one group, so CC92 / CC93 do nothing):

| Control | Bars | Character |
|---|---|---|
| CC91 | H2-H3 | warmth |
| CC92 | H5-H7 | nasality, presence |
| CC93 | H9-H10 | brilliance, ponticello |
| (none) | H4, H8 | zero |

Procedure per instrument (viola, cello, double bass; violin preset #2 needs reworking): open the Kontakt window of the part,
Timbral Shaping page, set the three groups, save as a Timbral Shaping preset, then the engine state is re-saved
(`instrument.state.save`), and the measurement (CC 0 / 64 / 127 per CC, 7 pitches) is repeated. Needs the Owner at the Mac.

## CC ownership: composer only (Owner decision 2026-12-08)

- CC90-93 belong to the composer (XY field of Delta Remote, recorded as automation). Performer init, profiles, the humanizer and
  any other module never send them. The four `sm_*_solo` profiles state this in `expression.timbre` (`owner: composer`).
  Today this already holds: the only sender is the xypad prototype (`delta-m1/xypad`).
- One writer per SM part. If a module ever needs to add timbre movement, it is an offset summed with the composer's value in one
  place (engine or bridge) and sent by that one place, never a second sender alternating with the composer.
- The XY maps are split: a "timbre" map (CC90-93 only) for the composer, and a "life" map (CC21 bow noise, CC22 overtones, CC24,
  CC28, CC33) for Performer. Today `map-sm-strings.json` mixes both in its corners.
- No jumps: the plugin itself smooths CC90-93 over about 250 ms (measured), so the XY can send its values directly; rate limit the
  Remote (position, not raw CC streams).
- CC91 changes the level (127: -2.1 dB, 0: +3.0 dB median; up to about 6 dB on one note): the XY dictionary may compensate it
  (CC7 or part trim), to be decided by ear.
- CC88-90 (Delta EQ scheme) never reach SM parts (CC90 is the formant shift there).
- Still open: the bars themselves (Owner at the Mac, procedure above), default CC91 about 80 for the violin, the XY component in
  the closed Remote catalogue.

## Level compensation by pitch (table)

CC91 changes the level of a Sample Modeling string, and by how much depends on the pitch (violin: A4 +3.9..-2.7 dB, E4 +2.8..0 across
CC91 0..127). The timbre resolver (delta-midi) compensates it with `instrument.trim.set`. A single curve leaves up to about 2 dB
between pitches, so the compensation is a table of (pitch x CC91) per instrument, in delta-midi `profiles/timbre_level/<dictionary>.json`
(`violin`, `viola`, `cello`, `contrabass`). The resolver follows the sounding pitch of the (monophonic) part: the bridge calls it with
every note-on before the note leaves, the trim goes out at once and the engine ramps it. No table, or no note played yet: the old curve.

Measurement, one pass per instrument, on a scratch engine (never the live one), tokens `SM_Vn_Solo`, `SM_Va_Solo`, `SM_Vc_Solo`, `SM_Cb_Solo`:

    scripts/timbre/start_scratch_strings.sh SM_Vn_Solo SM_Va_Solo SM_Vc_Solo SM_Cb_Solo   # states copied from the live state dir
    scripts/timbre/timbre_level_run.sh <scratch socket> SM_Vc_Solo cello <out dir>        # grid 3 semitones x CC91 0/32/64/96/127, fit, check

The check renders pitches and CC values that are not on the grid and reports the spread of the level after compensation (target <= 1 dB).
Viola, cello and bass give a flat table (about 0 dB) until their Timbral Shaping bars are set in Kontakt and the state is saved: set the
bars first, then run the pass once. `python3 scripts/timbre/timbre_level.py selftest` checks the fit and interpolation without an engine.
