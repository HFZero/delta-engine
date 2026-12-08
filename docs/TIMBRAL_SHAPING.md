# Timbral Shaping (Sample Modeling strings): measurements, bar layout, CC ownership

Status: PROPOSAL (2026-12-08). Nothing here changes code or plugin states. Measurements: Mac, M1 running, dry, CC11 80,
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

## CC ownership: base + offset, one writer

- One writer of CC90-93 per SM part: a timbre resolver in delta-midi, next to the allocator. The engine gets a per-part CC drop list
  for 90-93 from every other source (open item in the violin hand-off). CC88-90 (Delta EQ) never reach SM parts.
- Per instrument and axis: `final = clamp(base + offset)`.
  - base: automaton (profile default, per technique, Performer). May change at any time.
  - offset: composer (XY position mapped through the instrument dictionary, +-depth in CC units, 0 = no change).
  - Nobody writes to the other layer. Optional explicit mode "take over": the finger sets the absolute value of an axis, released
    by a card touch (Remote preset model: tablet tweaks are temporary, HOLD keeps them).
- No jumps: touch-down starts from the current offset; release eases the offset to 0 over about 0.4 s unless HOLD; the resolver slews
  the final CC (about 30 Hz, bounded step); base changes at technique switches are ramped the same way. The plugin's 250 ms smoothing is on top.
- Remote sends only the XY position, rate limited (no raw CC, Remote rule). The recorded gesture is two curves (X, Y) replayed as offset.
- CC91 changes the level (up to about 6 dB between the ends): the dictionary carries a level compensation (CC11 or part trim).
- Open decisions for the Owner: base + offset versus composer-only ownership of CC90-93; default CC91 about 80 for the violin; XY component
  in the closed Remote catalogue.
