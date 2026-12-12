# vep-compare: DELTA engine vs. Vienna Ensemble Pro + Cubase template

Offline tooling to put the same synthetic load (the multicore "CC smoke test" scenarios) through the Owner's
VEP + Cubase template on the same Mac and compare CPU and audio quality with the DELTA engine numbers.

Nothing here starts an audio engine, VEP, Cubase, or a MIDI port by itself. `gen_midi.py`, `clicks.py` and the
tests are offline. `send_midi.py` and `measure_external.py` are only run by the Owner during a measurement session.

## Files

| File | Purpose |
|---|---|
| `gen_midi.py` | Generates the scenarios as Standard MIDI Files (same seeds / event logic as `multicore-test/smoke.py`, no socket). |
| `cc_gate.compact.json` | Compact copy of `cc_gate.json` (`{token: {cc: [class, verdict]}}`), the CC gate used by the generator. |
| `mapping.tsv` | Our 24 tokens mapped to the Owner's template tracks / VEP instance / port / channel, with uncertainty marked. |
| `send_midi.py` | Plays an SMF to a MIDI output port with absolute (drift-free) scheduling. `--dry-run` only prints stats. |
| `measure_external.py` | Samples CPU % and thread count of VEP Server, Cubase, coreaudiod, Kontakt/UVI hosts once per second into a CSV. |
| `clicks.py` | Crackle / dropout detector for a recorded WAV (jumps, runs of zeros, >16 kHz bursts). |
| `tests/` | Offline tests (`test_gen_midi.py`, `test_clicks.py`, `test_tools.py`). |

Interpreters: system `python3` has `mido` + `rtmidi` (generator, sender, tests). `clicks.py` needs numpy:
`/Users/work/DELTA-Agent-Lab/.venv-timbre/bin/python`.

## Scenarios and files

Scenarios (`gen_midi.py --all` writes every scenario x level to `/Users/work/DELTA-Agent-Lab/vep-compare/midi/`):

- `play24same`: 24 tracks, long held notes every 2 s (16 s long, as in smoke.py).
- `ramp10`: notes accelerate from one per 2 s to 10 notes/s per track, then stay at 10/s (24 s).
- `burst10`: three bursts of 4 s at 10 notes/s separated by held notes (24 s).
- `split10` / `split10b`: half of the tracks play the ramp, the other half the reverse (fast to long notes); `b` swaps halves.

Levels:

- `C0`: no modulation; CC11 = 90 and CC1 = 64 set once before the notes.
- `CR`: the Owner's realistic profile, about 6173 CC events/s over all 24 tracks (CC11/1/7 at 100 Hz, others at 20 Hz, overtone episodes).
- `C2`: upper bound, every gate-passed CC plus pitch bend at 100 Hz, about 20440 events/s. Expect this to be far beyond realistic use.

Each file: SMF type 1, 480 ppq, constant 120 bpm (1 beat = 0.5 s, so ticks are 1/960 s), a conductor track plus one track per
token (track name = token), 2 s of pre-roll holding the initial values (CC7 = 100, CC11 = 90, CC1 = 64, pitch bend centre),
and a controller reset after the last note (levels other than C0), equivalent to smoke.py's reset.
Scenario time 0 is at 2.0 s in the file (a marker is written there).
SM CC90-93 were sent with a "timbre" source tag in the engine; SMF has no such tag, it makes no difference for VEP.

Default: one file, every token on channel 1 (Cubase routes by track). With `--split-ports` the tokens are written as
files of up to 16 tracks with channels 1..16 (`<scenario>_<level>_port1.mid`, `_port2.mid`) plus `<scenario>_<level>_channel_map.csv`;
use this to feed VEP ports directly (16 channels per VEP MIDI port). Pre-generated split files are in
`/Users/work/DELTA-Agent-Lab/vep-compare/midi_split/`.

Verified equivalence with the engine runs (`rows-real.jsonl`, b128-t6): note counts (192 / 2400 / 3024 / 2436), CC event counts
(CR 102476 / 151858, C2 339353 / 502833) and CC/s (CR 6173, C2 20443 / 20440) are identical; per-token CC lane counts match.

## Steps for the Owner

0. The Owner starts VEP and Cubase himself (remotely is fine) and gives the go-ahead. Nothing in this folder starts audio,
   VEP, Cubase or a MIDI port before that signal, and never while the Owner is working in the studio.
1. Open `mapping.tsv`. For each of the 24 rows load the instrument named in `template_track_name` (VEP instance, port, channel given).
   Owner's answers (2026-12-12): the four soloists are the `*_p01` tracks; the AS wind models are the `V_*` tracks (match by
   track name, the instance name is uncertain); Chamber SecA/SecB sharing one VEP input is probably deliberate; SecC's
   instance is uncertain but does not matter for the measurement; none of the 24 instruments is on the second PC (only
   percussion and VSL harmonium/organ), so the second PC can stay off. Use the same libraries and the same instrument count
   as the engine (24 instruments).
2. Make one Cubase project (a copy, never the original template) where the 24 tracks send to those VEP ports/channels. Keep reverbs/sends
   as in the template, and note which are active (see fairness below).
3. Choose the audio buffer: test 128, 256 and 512 samples (same sample rate 48 kHz as the engine runs). Note VEP's own buffer
   setting (and whether "Preserve buffer" / multi-processing are on).
4. Play a file, one of:
   - Cubase: import `<scenario>_<level>.mid` (File > Import > MIDI File, "Import to separate tracks"; the track names are the tokens),
     then route each track by mapping.tsv and play from the project start.
   - `send_midi.py`: `python3 send_midi.py --list-ports`, then `python3 send_midi.py --virtual DELTA_VEP --file ramp10_CR.mid`
     (creates a virtual port that Cubase or VEP can use as MIDI input; all 24 tracks are on channel 1 in the default files, so use the
     `--split-ports` files when routing straight to VEP ports and channels). Check first with `--dry-run`.
5. Record the main output as stereo WAV (48 kHz, 24 bit): from Cubase (Export Audio Mixdown is not realtime, so use a realtime
   path: loopback recorder or a Cubase audio-in track recording the main out). Analyse:
   `/Users/work/DELTA-Agent-Lab/.venv-timbre/bin/python clicks.py out.wav --json out.json`
   It prints counts and timestamps of jumps, zero runs (dropouts) and high-frequency bursts. Compare the counts across buffer sizes.
6. In parallel, during the playback: `python3 measure_external.py --duration 40 --out measure_<scenario>_<level>_<buffer>.csv`
   (one row per matching process per second: CPU %, thread count, RSS; plus a system row with CPU user/sys/idle and load average;
   `top` takes about 1 s per sample).
7. Repeat per scenario (`play24same`, `ramp10`, `burst10`, `split10`) and per level (`C0`, `CR`; `C2` once as upper bound) at 128/256/512.
   Also record Cubase's own performance meter and VEP's CPU meter if visible. Run each cell twice.

## What we compare against

Our engine, multicore render stage 2 (6 threads, R = realistic CC profile), `docs/MULTICORE_RENDER.md` on branch
`claude/project-thread-sqq9hy`:

| Buffer | cpuLoad (play24same / split10 / ramp10 / burst10) | Callback overruns per 24 s |
|---|---|---|
| 128 | 0.58 / 0.65 / 0.66 / 0.67 | 18 to 300 |
| 256 | 0.48 to 0.54 | 0 to 4 |
| 512 | 0.40 to 0.46 | 0 |

cpuLoad is the engine's callback time divided by the buffer period (1.0 = deadline). The external hosts do not report the same quantity:
use VEP's/Cubase's load meters for the closest analogue, and `measure_external.py` CPU % (percent of one core, so a process may exceed 100)
as a cross-check. Audible dropouts / the `clicks.py` counts are the common ground: an overrun in our engine is a dropout, so
compare "overruns per 24 s" with "click/zero-run events per 24 s".

## Fairness caveats

- Same libraries: only the rows with `same_library = yes` are verified by name. The four solo strings and all SM section rows are unknown/assumed.
- Same instrument count: the engine runs exactly 24 instruments; the template may have many more loaded (idle instruments still cost
  memory and sometimes CPU). Test with only the 24 loaded and, separately, with the full template.
- Reverb: our engine runs its own acoustics reverb on the master path; the template has its own reverbs (per section VRB/DLY/MOD groups).
  Compare with template reverbs bypassed, then with them on; do not attribute the difference to the instruments alone.
- VEP on the second PC: instruments on the networked PC cost Mac CPU only for the network audio return, and are subject to network latency/jitter. Mark
  rows by host and do not mix single-machine and two-machine runs. The analysis marks the instance-to-slot order as assumed.
- MIDI path: `send_midi.py` through a virtual port adds scheduling jitter of the Python process (reported at the end of the run, typically below 1 ms);
  a Cubase import has no such jitter. Use the same method in every cell.
- Buffer meaning: the engine's block size and Cubase's ASIO/CoreAudio buffer are the same notion, VEP adds its own buffering (latency buffer count 2 in the instance state).
- Recording the output itself loads the Mac; keep the recorder identical across cells.
