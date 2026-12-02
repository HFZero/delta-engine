# M0 manual trial (macOS)

Goal: confirm on the owner's Mac, with a real audio device and a real plugin (Samplemodeling cello, VST3 and/or AU),
what the Linux-headless tests cannot show. Nothing in M0 has been run on macOS or with a real plugin before this trial.

Quick path: start the engine (step 1), then run `scripts/m0-trial.sh "<plugin path>"`. It performs steps 2-8 and
prints the numbers. The sections below say what each number means and what to look for.

## 0. Prerequisites

- Build as in the README (Release). Close other audio-heavy apps. Use the interface you actually compose with.
- Note the Mac model, macOS version, interface, buffer size, plugin name/version/format.

## 1. Start the engine

```sh
build/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine --buffer-size 128 --sample-rate 48000
```

Expect `delta-engine: listening on ...`. First launch may show a microphone / audio permission or a Gatekeeper prompt.
`engine.status` must report your interface in `deviceName` and `running: true`.

## 2. Scan

`plugins.scan` with the VST3 folder / the plugin bundle path (and the AU default scan). Check: the cello is listed with
sensible `name`, `manufacturer`, `fileOrIdentifier`. Note scan duration. (A crashing plugin takes the engine down in M0.)

## 3. Load time

Measure: `loadMs` of `instrument.load`, cold (first load after engine start) and warm (unload + load again).
Script: 3 cycles. Record cold / warm. Also note wall-clock feel from command to usable instrument (samples may stream in
after load; `loadMs` covers instantiate + prepare, not sample streaming inside the plugin).
Pass criteria for M0: no crash, token visible in `instrument.list` and `engine.status.tokens`, repeated load/unload stable.

## 4. Window behaviour: onTop vs not

1. `instrument.show` with `onTop:true`, `x`,`y`. The editor must open at that position. Click into another app: the window
   must stay above it. Click the plugin: it must take keyboard/mouse input normally.
2. `instrument.hide`, then `instrument.show` with `onTop:false`: the window should now go behind other apps when they are
   activated. Then `instrument.show` **without** `onTop`: the previous value (false) must be remembered per token.
3. Close with the red button: equivalent to hide; a later `show` must reopen it.
4. Note: does the engine get a Dock icon / menu bar? Does the window appear on the current Space? Full-screen apps?
   (Record observations; they decide whether the app bundle needs `LSUIElement` / activation-policy tweaks.)

## 5. Latency note-to-sound

What the engine can tell you (printed by the script, section 6):

- `blockSize` / buffer duration, `outputLatencySamples` as reported by the driver, and the IPC round trip of a
  command over the socket (typically a few hundred microseconds).
- A command with `at:"now"` is placed at the **start of the next block**, so engine-side latency is IPC + 0..1 buffer
  + device output latency: at 128 samples / 48 kHz that is 0-2.7 ms + `outputLatencySamples`.
- A command with `at` = a future sample position (e.g. `anchor.position` extrapolated + 4800 = 100 ms ahead) has no jitter at all
  from the socket: the note starts at that exact sample. This is the mode the UI should use; `lateBySamples` in the reply
  tells you if you were too late.

Acoustic check (optional, ±1-2 ms accuracy with a loopback; ±5 ms with a microphone):

1. Loopback: route the interface output into an input (or use a loopback device) and record it in a DAW / `rec` at 48 kHz.
2. Sample accuracy: schedule two noteOns exactly 48000 samples apart (`at:P` and `at:P+48000`). In the recording the onsets
   must be 48000 samples (1.000 s) apart ± the plugin's own onset variation. Repeat 10 times; the spread is the jitter
   attributable to everything after the engine's scheduler.
3. Absolute latency: send `delta-engine-ctl play` while recording a click that you trigger at the same moment from a
   second source (e.g. keyboard click or a metronome in the DAW); compare onsets. Expected = IPC + up to one buffer +
   output latency + the plugin's own attack. For a sample-based cello the attack is the dominant, plugin-dependent part;
   compare against `delta.test.sine` (`format:"internal"`, instant onset) to separate engine from plugin.

Record: buffer size, reported `outputLatencySamples`, measured onset delay for `now` (min/median/max over 10 runs),
spread for scheduled-ahead notes.

## 6. CPU at 128 buffer

Script section 7: ten simultaneous notes for 10 s; prints min/median/p95/max of `cpuLoad` (fraction of the callback
budget actually used, smoothed). Also watch Activity Monitor for the engine process (the plugin's sample streaming threads
are not in `cpuLoad`). Try 64 and 256 buffers (`--buffer-size`). Pass: `cpuLoad` well below 1.0 with no audible dropouts,
`counters.fifoOverflow` and `pendingOverflow` both 0.

## 7. State round trip

1. Change something audible in the plugin editor (e.g. a patch / articulation / mic mix).
2. `instrument.state.save` → note `sha256`, `path`. Save again → the first file must exist as `<token>.state.<timestamp>.json`.
3. `instrument.unload`, then `instrument.state.restore` → plugin reloads; compare `sha256` (read back from the plugin)
   with `savedSha256`; `match` should be true and the sound identical.
4. Restart the engine and restore again (state survives a process restart).
5. If `match` is false: record it. Some plugins do not return byte-identical state after set/get; that is a finding, not
   necessarily a bug (the compared bytes are the plugin's own `getStateInformation` output).

## 8. Stability checks

- Load/unload 20 times in a loop while playing notes on another token: no crash, no stuck notes, no audio glitches.
- `engine.shutdown` closes windows and exits; socket file removed. Kill -9 the engine, start it again: stale socket is replaced.
- Unplug / change the audio device while running (not handled in M0; note what happens).

## Results (fill in)

| item | value |
|---|---|
| Mac / macOS / interface | |
| plugin / format / version | |
| load time cold / warm (ms) | |
| window onTop / not: behaves as expected? | |
| buffer / reported output latency (samples) | |
| `now` command-to-sound (ms) | |
| scheduled-ahead onset spread (samples) | |
| cpuLoad median / max @128 | |
| state round trip `match` | |
| issues / surprises | |
