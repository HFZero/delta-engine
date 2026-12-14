# Built-in sampler (`delta.sampler`) and the performer audio layer

Stage 1 of "freeze notes to audio" (delta-midi `a notes ... freeze`). The engine plays frozen sounds; DELTA (delta-midi) renders
and owns the audio files and their version tree. The engine owns no musical truth.

## Instrument

`instrument.load {token, plugin:{format:"internal", fileOrIdentifier:"delta.sampler"}}`. Stereo output, MIDI input only.
It is an ordinary instrument: capture per token, sleep, acoustics source, mix group all work.

A *sound* is an audio file (WAV / AIFF, mono or stereo, any rate, up to 600 s) read into memory on the socket thread and
published to the audio thread with an atomic pointer. 2048 *slots* = 16 channels x 128 notes. Loading a sound assigns the next
free slot; the reply says which MIDI channel and note play it.

## Commands

- `sampler.sound.load {token, id, path, gain_db?, semitones?, reverse?, start?, end?, attack_ms?, release_ms?}` — `id`
  `^[A-Za-z0-9_.-]{1,64}$`, `path` absolute. Existing `id`: the sound is replaced (old one stays alive until no voice uses it, at
  least 3 s), slot and settings are kept; given fields are merged. Reply: `{token, id, slot, channel, note, path, frames, sourceRate,
  seconds, engineRate, gain_db, semitones, reverse, start, end, attack_ms, release_ms}`. Errors: `not_loaded`, `invalid_field`
  (not a sampler, bad id / path / file), `too_many_instruments` (all slots used).
- `sampler.sound.set {token, id, <settings>}` — live; same reply. Gain is read every block (ramped); the rest applies to
  notes started afterwards.
- `sampler.sound.remove {token, id}`, `sampler.sound.list {token}` -> `{token, sounds:[...], activeVoices}`.

Settings: `gain_db` (-200..24), `semitones` (-48..48; tape-style varispeed: speed and pitch change together, Hermite
interpolation), `reverse`, `start` / `end` (source frames; `end` -1 = to the end), `attack_ms` / `release_ms` (fade in at the
start, fade out before the end of the region; 0 = none).

## Playing

MIDI on the sampler token: `noteOn` (channel, note) starts the slot's sound, one-shot, velocity scales amplitude linearly (127 =
unity), polyphony 32 (oldest stolen). `noteOff` with velocity >= 1 stops that sound with a fade (max(5 ms, release_ms));
`noteOff` with velocity 0 is ignored (bookkeeping for the engine's held-note count, which lets a silent sampler sleep).
CC 120 / 123 stop every voice of the channel (5 ms fade). The first output sample of a note at offset k is at offset k.

## Performer audio layer

A performer part with `"kind":"sampler"` (no profile) is the performer's audio layer. It is summed into the leader like every
part, so it is **the same acoustics source and track** as the performer's instrument parts. Composer controllers (CC, pitch bend)
and techniques never reach it. New event type for `performer.events.schedule`:

`{"type":"sound","at":N,"id":"<sound id>","part"?:"<sampler token>","gain_db"?:<=0,"velocity"?:1..127,"until"?:N}`

Resolved to `noteOn` on the slot of `id` (first sampler part unless `part`); `until` sends a stopping `noteOff` (velocity 1) at that
sample, otherwise the sound plays to its end. The routed reply entry is `{index, part, sound, channel, note, velocity}`.
`{"type":"soundStop","at":N,"id":"<sound id>","part"?}` sends only the stopping `noteOff` (velocity 1) for that sound (used by
the sequencer when a lane stops). Same errors.
Optional fields: `"offset":frames` on `sound` starts the sound that many output frames into itself (prerender: playback that begins
inside a segment; fades in over at least 7 ms); `"fade_ms":0.5..1000` on `sound` (with `until`) and `soundStop` sets the length of the
stopping fade of that event (default max(5 ms, release)), e.g. 3 ms for a splice.
Errors: `invalid_field` (no sampler part, unknown sound), `not_loaded`.

Not in stage 1: gate / loop modes, per-event pitch, effect slots, CDP / spectral processing (later stages, run offline by DELTA).
