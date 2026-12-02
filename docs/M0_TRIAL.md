# M0 manual trial (macOS)

Goal: confirm on the owner's Mac, with a real audio device and a real plugin (Samplemodeling cello, VST3 and/or AU),
what the Linux-headless tests cannot show. Nothing in M0 has been run on macOS or with a real plugin before this trial.

Quick path for the cello (Kontakt): `scripts/m0-cello.sh <token>`, see "Kontakt workflow" below. For any other plugin:
start the engine (step 1), then run `scripts/m0-trial.sh "<plugin path>"`, which performs steps 2-8 and prints the numbers. The sections below say what each number means and what to look for.

## 0. Prerequisites

- Build as in the README (Release). Close other audio-heavy apps. Use the interface you actually compose with.
- Note the Mac model, macOS version, interface, buffer size, plugin name/version/format.

## Kontakt workflow (the cello)

Kontakt libraries (`.nki`) are **not** loaded by the engine. The model is:

1. **Once**: the engine loads the Kontakt VST3 under a token, you open its window and load the cello `.nki` inside Kontakt
   yourself, then `instrument.state.save` stores Kontakt's state (which includes the loaded library) under the token.
2. **From then on**: `instrument.state.restore` brings the instrument back, library included, without any clicks.

`scripts/m0-cello.sh <token> [--vst3 "/Library/Audio/Plug-Ins/VST3/Kontakt 8.vst3"]` does exactly this: it restores the state
if a state file exists; otherwise it loads Kontakt from the given VST3 path (no scan needed), shows the window, waits for
you to load the `.nki` and press Enter, and saves the state. It then restarts the engine, times the restore from state,
plays a short phrase at velocity 60 and reports engine CPU and process RSS (`ps`). Record those numbers in Results.

You do not need `plugins.scan` for this: `plugins.describe` / `instrument.load` take the file path. Scanning is out of
process (`delta-engine-scan --serve`, one long-lived process for the whole scan, started with posix_spawn, killed and restarted after 60 s on one file, background priority, exits after 30 s idle; hangs/crashes are listed under `blocked` and skipped next time);
`plugins.scan` is VST3-only by default, AudioUnit only if you list `AudioUnit` in `formats`. `instrument.load` itself still
instantiates the plugin inside the engine (known limitation until M7); SIGTERM always ends the engine within ~5 s.

`identicalBytes` in the restore reply is informational: Kontakt's state blob is not byte-stable. The meaningful check is that
the instrument reloads (library present, patch sounds right), not that the hash matches.

## 1. Start the engine

```sh
build/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine --buffer-size 128 --sample-rate 48000
```

Expect `delta-engine: listening on ...`. First launch may show a microphone / audio permission or a Gatekeeper prompt.
`engine.status` must report your interface in `deviceName` and `running: true`.

## 2. Scan

`plugins.describe` with the plugin bundle path (`format` VST3). Check: it returns sensible `name`, `manufacturer`,
`fileOrIdentifier`. `instrument.load` also works directly from that path. Optionally `plugins.scan` with `paths` pointing at
a folder or the system VST3 folder (`"wait":true`, or poll `plugins.scan.status`); note the duration, the `blocked` list
(for example Vienna Instruments should now appear there with `timeout` instead of hanging the engine) and that a second
scan is answered from `<stateDir>/plugin-cache.json`. Check that `engine.status` and audio keep working during the scan, and that `callbackOverruns` in the scan reply stays at (or near) 0 now that the engine no longer forks (previously ~1 overrun per scanned file on macOS). Vienna Instruments Pro needs more than 60 s: pass `"timeoutOverrides":[{"pathContains":"Vienna","timeoutMs":180000}]`.
**Vienna Instruments Pro check** (`/Library/Audio/Plug-Ins/VST3/Vienna Instruments Pro.vst3`, also `Vienna Instruments.vst3`):
the scanner now runs a message loop, so `plugins.describe` should return in seconds, repeatedly (run it 10+ times with
`"rescanBlocked":true`; earlier builds hung ~20 of 21 runs). Record: success count, seconds, whether a Dock icon or
window appeared for `delta-engine-scan` (it must not). If it still hangs, retry
`instrument.load` with `"allowInProcessDescribe":true` (and a short `scanTimeoutMs`, e.g. 5000): the engine then describes
the file in-process on its message thread. Note the result; a hang there hangs the engine (kill it).
Scan AudioUnits only if you need to (`"formats":["AudioUnit"]`). The scanner is `delta-engine-scan`, copied into
`delta-engine.app/Contents/MacOS` by the build (override: `--scanner`). Also check `kill -TERM <pid>` ends the engine.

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
4. Position memory: move the window, `instrument.hide`, `instrument.show` without `x`/`y`: it must reopen where you left it
   (not centred). Save state, restart the engine, `instrument.state.restore`, `instrument.show`: same position.
5. Background-agent app (`LSUIElement`, bundle id `com.delta.engine`): the engine must have **no Dock icon and no menu bar**.
   Not verified on macOS yet. Verify: (a) the plugin window comes to the front when shown, even when another app is active;
   (b) clicking into it gives it keyboard focus (type in a Kontakt text field / use the computer keyboard to play, whichever
   Kontakt supports); (c) it appears on the current Space and next to full-screen apps; (d) `Cmd-Tab` does not list the engine
   (expected for agent apps). If (a) or (b) fail, the app needs an explicit `NSApp activateIgnoringOtherApps` on show; do not
   switch to `Process::makeForegroundProcess()`, it makes the Dock icon appear.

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
   with `savedSha256` (`identicalBytes`); the sound must be identical (the hash may differ for Kontakt, see above).
4. Restart the engine and restore again (state survives a process restart).
5. If `identicalBytes` is false: record it, but do not treat it as a failure. Some plugins (Kontakt) do not return
   byte-identical state after set/get or between saves; the compared bytes are the plugin's own `getStateInformation`
   output. The pass criterion is that the plugin reloads correctly and sounds the same.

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
| state restore: reloads correctly / sounds same (`identicalBytes` for info) | |
| restore from state: load time (ms), RSS (MB) | |
| Dock icon / window focus (section 4) | |
| Vienna Instruments Pro: describe via scanner n/N ok, in-process fallback needed? | |
| issues / surprises | |
