# Status (delta-engine, branch claude/flute-performer)

Timbre matching modelled flute (`V_Fl_1`) to IRCAM (`IR_Fl_*`), updated 2026-12-04:
- Stage 1 (mics, level problem): done, see `docs/TIMBRE_MATCH.md`.
- Stage 2 (level rule per semitone, EQ CC88=24/CC90=80, classes, A/B set): done; level error 11 dB -> 1.8 dB on long notes, spectral shape about 1-1.5 dB worse,
  short notes unresolved (+9 dB), crescendo/diminuendo and flutter improved. Accepted fit only for level (long, flutter, cresc, dim) and EQ; shapes and shorts open.
- A/B set for listening: `delta-engine-m0/run/timbre/ab_stage2/index.html` (not in the repo). Judgement of the sound is the Owner's.
- Scratch engine for renders: `scripts/timbre/start_scratch.sh` (own socket, live engine untouched); stopped after stage 2.
- Not merged to main.
