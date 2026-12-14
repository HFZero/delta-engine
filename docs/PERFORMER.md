# Performer (flute_1)

A performer is several instrument parts that play as one musician. It is the engine's executor for DELTA library profiles
(`delta.library_profile/v1`, delta-midi `docs/delta-system/LIBRARY_PROFILES.md`). The engine owns no musical truth: tokens,
techniques and CC numbers come from the profiles; the engine routes and translates.

## What it does

- **Technique per note.** `performer.events.schedule` takes `noteOn` events with `technique` (a token path such as `Stac` or
  `Molto_SP_Trem`, or an array of tokens). The note goes to the part whose profile holds the technique: exact token set first,
  then the largest subset (extra tokens are reported as `dropped`), then the performer's default technique with
  `fallback:true`. Nothing is silent: every note's reply says part, technique, `exact`, `fallback`, `dropped`.
  Only loaded parts are candidates: when the part that holds the technique has no instrument loaded (the engine's
  instrument limit), the note plays the best loaded alternative by the same rules and the reply adds `unloaded:"<token>"`
  plus a warning. Only when no part of the performer is loaded does the note go to the unloaded part (error `not_loaded`).
  A profile technique may carry `range: {low, high}` (MIDI notes it sounds on; the library is silent outside it, e.g. IRCAM trombone
  slap and pedal tone only exist in the low register). A note outside the range is routed as if the technique were not in the
  profile (the default technique, `fallback:true`) and the reply adds `out_of_range:"<technique id>"` plus a warning, instead of a silent note.
  A `{"type":"technique"}` event sets the standing technique for later notes without their own.
- **All parts resident, switching is instant.** Every part stays loaded. A switch only changes the target part, plus a
  keyswitch note when the part's keyswitch differs (`select.method: keyswitch`), or a CC when it does (`controller`, with
  `value` and `reset`). No load, no wait. A keyswitch that changes while notes of that part sound is reported as a warning
  (`overlap: global_state`: such techniques should live on their own part).
- **noteOff follows its noteOn** to the same part (per channel and note, in receive order).
- **Composer controllers are translated per part** (profile fields):
  - dynamics: composer CC11 -> `expression.dynamics.translate.to_cc` (IRCAM 11 -> 1, `forward_original:false`);
  - vibrato: composer CC1 -> `expression.vibrato.target` (IRCAM: `null`, CC1 is its dynamics, so CC1 is dropped there);
  - mics: composer CC109-113 -> `mics.channels[].native` (`null` or absent = dropped);
  - all of these go to every part, so every part is always in step; any other CC and pitch bend go to every part unchanged;
    a `cc` event with `part:"TOKEN"` goes raw to that part only.
- **One sound source.** All parts are summed into the leader's output (`Engine::setMixInto`) before acoustics, so the
  performer is one acoustics source: place the leader token with `acoustics.source.set`. Per-token capture still sees every
  part dry. Reverbs of the instruments are off (IRCAM scripts: `ReverbOnOff=0`; UVI aux sends 0).

## Commands

`performer.define` (inline definition, saved as `<stateDir>/<name>.performer.json`, previous kept with a timestamp),
`performer.load {name, path?}`, `performer.remove`, `performer.list`, `performer.describe`, `performer.init`
(re-sends the definition's `init` composer CCs and resets run state; call it after reloading instruments),
`performer.events.schedule {name, events}`.

Definition: `{name, leader, channel, default, parts:[{token, profile | profilePath}], init:[{controller,value}]}`.
Relative `profilePath` resolves against `baseDir` (set automatically by `performer.load` with a `path`).
Profile fields used per part: `expression.dynamics.translate`, `expression.vibrato.target`, `mics.channels`, and
`techniques[]` (`id`, `path`, `support`, `select{method: always|keyswitch|controller, note [velocity, before] | target+value+reset}`, `overlap`).
Keyswitch `velocity` (default 127) is the keyswitch note's velocity; `before` is an optional note pressed (on/off) right before the
keyswitch when the part's keyswitch changes and the current one is not already `before`: latching scripts (Samplemodeling strings latch
every articulation keyswitch at velocity > 86 and must not have two latched) use their reset keyswitch here. Up to 32 parts per performer.
Anything else the engine cannot execute (`patch`, `velocity`) is reported as a warning and treated as unsupported.

## flute_1

`performers/flute_1.performer.json`; profiles in `profiles/` (validated against the Master Registry v1.9.0 with
`validateProfile`; to be moved to delta-midi `packages/delta-registry/profiles` when the Owner wants them there).

| part (token) | what | holds |
|---|---|---|
| `V_Fl_1` (leader) | Acoustic Samples modelled flute, UVI Workstation | Ord, Leg, Flz (CC15) |
| `IR_Fl_Cls` | IRCAM Solo Instruments 2 flute, preset `_Flute Classical KS Wheel` | Ord, sfp, sfz, Stac, Flz, Trill, Pizz |
| `IR_Fl_Ext` | `_Flute Extended KS Wheel` | AeolTone, KeyC, TongueRam, NH, AltF, PlaySing |
| `IR_Fl_Trns` | `_Flute Transitions KS Wheel` | cresc, swell, dim |

Ties go to the earlier part, so `Ord` and `Flz` play on the modelled flute. IRCAM parts use the Owner's template settings
(read from the VEP project, read only): expression mode Modwheel, `ModwheelCC` 1, reverb off; Part 0 set to omni.
Keyswitch notes follow the manual with C1 = 36 (UVI naming). Heard check on the Mac (probe below): Stac is short and decays,
sfz and cresc sustain, KeyC is a click, so the numbers are right at least for those.
Mapped 2026-12-04 (checked live on M1 with `performer_probe.py`, each sounds on exactly its part): `TrillMaj2`, `AeolTone_Ord`, `QtrTone`, `SingUni`, `Mphon`, `JetWh`,
`OrdToAeol`, `AeolToOrd`, `OrdToFlz`, `FlzToOrd`, `Chrom`. `QtrTone`, `Chrom`, `AeolTone`, `Ord` exist in Master Registry v1.9.0; the rest are PROPOSED tokens (marked in the technique notes).
Not mapped: fixed durations 0.5 s / 1 s.

Building the IRCAM states: `scripts/uvi_state.py build <template.state.json> <multi.xml> <out.state.json> <token>` with the
program XML taken from a UVI4 chunk of the VEP template (Part 0 `MidiChannel` set to 0). States live in
`~/DELTA-Agent-Lab/delta-engine-m0/run/state/IR_Fl_*.state.json`.

## Measured on the Owner's Mac (2026-12-04, engine buffer 64 @ 48 kHz, EVO16)

- RAM (`phys_footprint`, scratch engine, one part at a time): `V_Fl_1` 0.18 GB, `IR_Fl_Cls` 0.46, `IR_Fl_Ext` 0.47,
  `IR_Fl_Trns` 0.17; **one flute performer = 1.29 GB**. The whole live engine with cello, flute performer, horn, two pianos:
  3.4 GB.
- `scripts/performer_probe.py <socket> flute_1 [technique...]` plays one note per technique and prints the dry level of every
  part and the master: each technique sounds on exactly one part (others at -180 dBFS), master carries the IRCAM parts through
  acoustics (leader mix), 0 dropped capture frames. At buffer 64 the engine ran with `cpuLoad` about 0.14 with all instruments.

## Check list for the Owner (listening)

1. Stac / sfz / KeyC / cresc on `IR_Fl_*` sound like their names (keyswitch numbers are from the manual).
2. Is the CC11 -> CC1 dynamics curve on IRCAM right next to the modelled flute at equal CC11? (`Dynamic`, `VelocityCurve` are the template's.)
3. IRCAM Trill (min 2 only) and Pizz tokens are approximate; the profile says so.

### Per-technique level trim (`level_trim_db`)

A part of a performer definition may carry `level_trim_db: {"<technique id>": dB}` (dB <= 0; engine-owned, not part of the library profile). When a note selects a technique of that part,
the engine first sends the trim as CC11 to that part (`round(127 * 10^(dB/20))`, only when the value changes; reset on `performer.init`). On the IRCAM parts CC11 is the part gain
(linear in amplitude, 127 = 0 dB; dynamics are CC1), so it works as a trim without a gain stage. Parts whose dynamics CC is CC11 (the modelled flute) ignore it.
`performers/flute_1.performer.json`: IR_Fl_Ext `aeolian` -15, `key_click` -4.5 (was -2; Owner found it still too loud, 2026-12-04), `tongue_ram` -2, `play_and_sing` -4 (estimates from the reference recordings, see TIMBRE_MATCH.md stage 7; to be judged by ear).
Measured with `performer_probe.py` (dry, one note per technique): aeolian -15.0 dB, tongue ram -2.0, play & sing -4.0, key click -4.0 (key click varies by note), harmonic fingering unchanged.


## `partGain` (output gain ramp of the instrument parts)

`{"type":"partGain","at":N,"gain_db":-120..12 | null | "-inf","ramp_ms":0..1000,"part":"<token>"?}`: sample-accurate output gain ramp of
the performer's instrument parts (every part except the sampler layer; with `part` only that part, which may be the sampler).
It is the engine's `gain` event (`contracts/engine-protocol-v0.md`, "Events") routed per part. DELTA's prerender layer uses it for the
splice: the plugin is faded out over a few milliseconds where the recorded sound takes over, and faded in again where the performance
returns to the plugin. An asleep part jumps to the target at once and is not woken.
