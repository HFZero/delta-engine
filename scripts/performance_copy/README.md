# Performance copy: a recorded performance reproduced on a modelled instrument

Analysis-by-synthesis loop that makes a modelled instrument in the M1 engine follow a recorded solo line:
pitch (intonation, vibrato, slides within ±1 semitone) through pitch bend, loudness through CC11, note timing through
note-on shifts. Built for the exposition of Saint-Saëns' "Le Cygne" played by Pablo Casals (Columbia, 1915) on
`SM_Vc_Solo` (2026-12-16).

## Files

- `performance_copy.py`: the loop. numpy only.
  - `python3 performance_copy.py sim --iters 4`: runs against a built-in fake instrument (no engine).
  - `<venv>/python performance_copy.py run --iters 7`: renders on the live M1 engine. It sends notes, CCs and pitch bend
    to `SM_Vc_Solo` with `events.schedule` and records with `capture.start`; it never restarts or reconfigures the engine.
    It imports `sm_attack.py` from `~/DELTA-Agent-Lab/sm-attack-measure` (engine socket helper), which is not in this repository.
- `swan_casals_1915.notes.json`: the note list (MIDI note, start s, end s on the reference time axis), re-attacked notes,
  target slide times. Checked against the cello part (IMSLP, Mandozzi edition): bars 2-9.
- `sm_cello_calibration.md`: what CC11, CC1, CC19, CC23, pitch bend and velocity do on `SM_Vc_Solo`, measured.

Inputs expected next to the script: `ref.npy` (float32 mono 48 kHz reference, starting at reference time `A` = 4.8 s) and
`notes.json`. The reference audio is not in the repository.

## Method

1. Reference: the record played 62 cents flat; speed-corrected by 1.0365 (pitch and time together).
2. Target: harmonic-sum salience and Viterbi tracking inside a corridor of ±0.9 semitone around each score note
   (the piano makes free tracking unusable). Frames where the cello is buried are replaced by the note pitch plus the
   note's own vibrato depth at 6 Hz. Level = energy of harmonics between 250 Hz and 3.2 kHz, smoothed over ~250 ms.
3. Loop: render, track the render with the same code, then
   - pitch command += gain x (target - render), shifted by the measured bend latency (22 ms);
   - CC11 += gain x level error / 0.22 dB, low-passed so it cannot follow vibrato-rate amplitude modulation;
   - note-ons shift by the error of the pitch crossing (or of the level onset after a rest);
   - the record's frequency response is estimated by least squares together with one gain per note (1/6 octave bins).
4. Result of the third series (7 iterations): pitch error median 1 cent, 90th percentile 4.4 cents; note timing 90th
   percentile 10 ms; level error 1.65 dB rms.

## Known limits

- The tracker confuses octaves on quiet long notes; the note list must be checked against the score (both phrase ends
  were first taken an octave low).
- Slides wider than a semitone are left to the instrument's legato. On `SM_Vc_Solo` they came out at 55-140 ms where
  Casals takes 100-180 ms; CC5 did not lengthen them (see the calibration note).
- Dynamics between notes are uncertain: the 1915 horn has strong resonances, and the estimate of its response is
  confounded with real dynamics.
- Vibrato is the tracked curve sent as pitch bend (CC1 = 0), so the instrument's own vibrato timbre modulation is absent.

## Owner's assessment (2026-12-16)

Compared the isolated Casals cello with the SM render filtered by the estimated record response and could not tell them
apart; the slides are different ("a detail"). The dry SM render alone was not assessed separately.
