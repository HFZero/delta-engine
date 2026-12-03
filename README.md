# Delta Engine

Delta Engine is a background process for the DELTA system. It is at once an **instrument server** (in the spirit of
Vienna Ensemble Pro) and an **audio engine**:

- hosts VST3 / AudioUnit instrument plugins, identified by DELTA Registry tokens (`V_Vc1`, `SM_Vc_Solo`, ...);
- plays them to the sound card, summed to the stereo output;
- is driven **only** by commands over a local Unix socket (protocol: [`contracts/engine-protocol-v0.md`](contracts/engine-protocol-v0.md));
- receives timestamped events (engine sample positions), never raw MIDI streams; audio never crosses process boundaries;
- owns the plugin GUI windows, which are opened and positioned by command.

A separate UI process (later milestone) sends the commands. Milestone **M0** (this repo state) proves the engine
core: socket protocol, plugin hosting, sample-accurate scheduling, lock-free hand-off, state save/restore, and a
built-in test instrument so everything is testable on Linux without third-party plugins.

> M0 status: built and unit/e2e tested **headless on Linux only** (no audio device, no third-party plugin, no macOS).
> Behaviour on macOS, with a real audio device and with real plugins (e.g. Samplemodeling) is verified by the manual
> trial in [`docs/M0_TRIAL.md`](docs/M0_TRIAL.md).

## Layout

| path | what |
|---|---|
| `src/core/` | `delta_engine_core` static library: `Engine` (real-time), `Controller` (instrument management), `Dispatcher` (protocol), `SocketServer`, `StateStore`, `PluginLoader`, `TestSineProcessor`, `RenderClock` |
| `src/app/` | `delta-engine`: `juce::JUCEApplication` with no main window, audio device, plugin editor windows |
| `src/ctl/` | `delta-engine-ctl`: tiny command line client |
| `tests/` | `delta-engine-tests` (Catch2), headless |
| `contracts/` | protocol v0 document + JSON Schema |
| `scripts/m0-trial.sh` | manual trial sequence with measurements |

## Build

DELTA Acoustics (optional): add `-DDELTA_ACOUSTICS_DIR=/path/to/delta-acoustics` to the configure line (turns `DELTA_WITH_ACOUSTICS` on);
start the engine with `--acoustics-dir /path/to/delta-acoustics`, then `delta-engine-ctl acoustics enable`. See
`contracts/engine-protocol-v0.md`, "DELTA Acoustics".

Master output: gain, zero-latency safety limiter (on, -0.3 dBFS) and meters on the final mix: `delta-engine-ctl master gain|meter|limiter`;
see "Master output" in the contract.

Setup sessions (computer-use tools cannot see a background agent): `delta-engine --regular-app` (or `DELTA_ENGINE_REGULAR_APP=1`) or at runtime `delta-engine-ctl appmode regular|accessory` (`engine.app.mode.set`) gives the engine a Dock icon and focusable windows (macOS only; no-op elsewhere; unverified on macOS).

Dependencies (JUCE 8.0.12 and Catch2 3.5.4) are fetched by CMake `FetchContent`; the first configure needs network access.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Outputs (Makefile/Ninja generators alike):

- `build/delta-engine_artefacts/Release/delta-engine` (on macOS: `delta-engine.app`, run `delta-engine.app/Contents/MacOS/delta-engine`)
- `build/delta-engine-ctl_artefacts/Release/delta-engine-ctl`
- `build/delta-engine-tests`

### macOS

```sh
xcode-select --install          # Xcode command line tools (compiler, frameworks)
brew install cmake ninja        # or any CMake >= 3.22; ninja is optional
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

AudioUnit hosting is enabled automatically on macOS (`JUCE_PLUGINHOST_AU`), VST3 everywhere.

### Linux (Debian / Ubuntu)

```sh
sudo apt-get install -y build-essential cmake git pkg-config \
  libasound2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev \
  libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libgl1-mesa-dev
```

`JUCE_WEB_BROWSER=0` and `JUCE_USE_CURL=0` are set, so WebKit and libcurl are not needed. The X11 packages are needed to
*compile* JUCE's GUI module; the test binary needs no display and no audio device. Running the app itself needs a display
if you use `instrument.show` (use `xvfb-run` on a headless box).

## Tests

```sh
build/delta-engine-tests          # or: ctest --test-dir build --output-on-failure
```

Covers: protocol parsing/validation; scheduler sample offsets across block boundaries, block-size independence, late
events; offline render of the test instrument through the same `Engine::process()` the audio callback calls (first
non-zero sample == scheduled sample); proof that the render path performs zero heap allocations; FIFO and pending-buffer
overflow; load/unload racing a rendering thread; state round trip by sha256; atomic state write keeping the previous
file; a real Unix-socket end-to-end test with the timer-driven render clock.

## Run

```
delta-engine [--socket PATH] [--state-dir DIR] [--sample-rate 48000] [--buffer-size 128] [--no-audio] [--template NAME]
```

- Socket: `--socket`, else env `DELTA_ENGINE_SOCKET`, else `~/Library/Application Support/DELTA/engine/engine.sock` on
  macOS, `$XDG_RUNTIME_DIR/delta-engine.sock` or `/tmp/delta-engine.sock` elsewhere.
- State dir: `--state-dir`, else `state/` next to the socket.
- `--template NAME`: load `<state dir>/templates/NAME.template.json` in the background after start-up.
- `--no-audio`: no device is opened; a timer-driven render clock advances the engine position (for testing / CI).
- `SIGINT` / `SIGTERM` or the `engine.shutdown` command stop it cleanly (the socket file is removed).

`delta-engine-ctl`:

```sh
delta-engine-ctl '{"id":1,"cmd":"engine.status"}'      # one request line in, reply line out (exit 0 iff "ok":true)
delta-engine-ctl play V_Vc1 48 100 1500                 # note 48, velocity 100, 1500 ms (noteOn "now", noteOff scheduled)
delta-engine-ctl --socket /tmp/other.sock '{...}'
delta-engine-ctl watch                                       # subscribe to "played" + "instruments", print event lines until Ctrl-C
```

### Example M0 session on a Mac (Samplemodeling cello)

Terminal 1:

```sh
build/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine --buffer-size 128
```

Terminal 2 (`ctl=build/delta-engine-ctl_artefacts/Release/delta-engine-ctl`):

```sh
# 1. look at one plugin (no scan; instrument.load below also works without it).
#    A full scan is VST3-only by default; AudioUnit only if you list it in "formats".
#    Scans run out of process (delta-engine-scan, 60 s per file by default, one long-lived scanner, background priority) in the background:
#    $ctl '{"id":1,"cmd":"plugins.scan","wait":true,"paths":["/Library/Audio/Plug-Ins/VST3"]}'  (or poll plugins.scan.status)
$ctl '{"id":1,"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":"/Library/Audio/Plug-Ins/VST3/SM Cello.vst3"}'

# 2. load (use a fileOrIdentifier from the scan reply; loadMs is in the reply)
$ctl '{"id":2,"cmd":"instrument.load","token":"SM_Vc_Solo","plugin":{"format":"VST3","fileOrIdentifier":"/Library/Audio/Plug-Ins/VST3/SM Cello.vst3"}}'
#    AudioUnit: "format":"AudioUnit","fileOrIdentifier":"AudioUnit:Synths/aumu,Xxxx,Yyyy"  (copy the string from the scan reply)

# 3. open the editor, always on top
$ctl '{"id":3,"cmd":"instrument.show","token":"SM_Vc_Solo","onTop":true,"x":100,"y":100}'

# 4. play notes
$ctl play SM_Vc_Solo 48 100 1500
$ctl '{"id":4,"cmd":"events.schedule","token":"SM_Vc_Solo","events":[
  {"at":"now","type":"cc","channel":1,"controller":1,"value":90},
  {"at":"now","type":"noteOn","channel":1,"note":55,"velocity":96}]}'

# 4b. init events: controller values re-sent after every load / restore / template load (stored under the token)
$ctl init SM_Vc_Solo set cc:29=0 cc:34=0 cc:14=0 cc:10=64 cc:31=64 cc:25=127   # ch=N and delay=MS are optional
$ctl init SM_Vc_Solo get        # also: clear | apply

# 5. save / restore state (a second save keeps the first as <token>.state.<timestamp>.json)
$ctl '{"id":5,"cmd":"instrument.state.save","token":"SM_Vc_Solo"}'
$ctl '{"id":6,"cmd":"instrument.unload","token":"SM_Vc_Solo"}'
$ctl '{"id":7,"cmd":"instrument.state.restore","token":"SM_Vc_Solo"}'   # reloads the plugin + applies state; "identicalBytes" is informational only (see protocol)

# 6. read status (device, cpuLoad, anchor, tokens, counters)
$ctl '{"id":8,"cmd":"engine.status"}'
```

The whole sequence with measurements is automated by `scripts/m0-trial.sh <plugin-path>`; the checklist of what to
measure and how is in [`docs/M0_TRIAL.md`](docs/M0_TRIAL.md).

## Templates (M2: "one template as data")

A template (`<stateDir>/templates/<name>.template.json`) lists Registry tokens and how to load each. The engine loads it
in the background and keeps the instruments across client sessions:

```sh
$ctl '{"id":1,"cmd":"template.save","name":"film"}'              # from the loaded instruments; never overwrites without "overwrite":true
$ctl '{"id":2,"cmd":"template.load","name":"film"}'              # -> {"jobId":"tpl-1",...} at once
$ctl '{"id":3,"cmd":"template.status","jobId":"tpl-1"}'          # done/total/current/failed, loadMs + rssBytes per instrument
$ctl '{"id":4,"cmd":"template.list"}'
delta-engine --template film                                     # same load at start-up
```

Subscribe to `template` (progress) and `windows` (shown / hidden / moved / closed, with frame and display bounds) via
`engine.subscribe`. Details in `contracts/engine-protocol-v0.md`.

## Design notes (real-time safety)

- The audio callback (`Engine::process`) does not allocate, lock, wait or do I/O. `MidiBuffer`s and scratch buffers are
  preallocated per instrument; the per-block MIDI count is capped (1024 / instrument) so they never grow; tests assert
  zero allocations on the render path.
- Events: socket threads → `juce::AbstractFifo` (8192 events, preallocated). Producers serialise on a mutex that the
  audio thread never touches. The audio thread drains the FIFO into a preallocated min-heap (8192) ordered by
  (`at`, arrival), pops everything due before the end of the block, and places each event at `at - blockStart`.
  Past-due events play at sample 0 of the next block. Overflow of either buffer is counted atomically and reported.
- Plugin add/remove: an `Instrument` is created and prepared on the message thread, then published into a fixed slot
  array with an atomic pointer store. On unload the pointer is nulled, the message thread waits until the callback
  counter shows the audio thread has left any in-flight block, and only then destroys the instrument (never in the callback).
  Per-slot generation numbers stop stale queued events from reaching a later instrument in the same slot.

## Known M0 limitations

- Plugin **scanning** is out of process (`delta-engine-scan --serve`: one long-lived scanner for a whole scan, started with posix_spawn, restarted after a hang or crash, exits after 30 s idle; background priority, timeout 60 s default with `timeoutOverrides`, results and blocked
  files cached in `<stateDir>/plugin-cache.json`). Plugin **instantiation** (`instrument.load`) is still in the engine
  process until M7 isolation: a plugin that hangs or crashes there hangs or crashes the engine. SIGTERM/SIGINT still
  end the process (watchdog: clean shutdown, `_exit` after 5 s). The engine finds `delta-engine-scan` next to its own
  executable (the build copies it into `delta-engine.app/Contents/MacOS`) or in the build artefacts dir; override with
  `--scanner <path>`.
- `delta-engine-scan` is a JUCE application with a running message loop (no windows, no Dock icon via
  `Process::setDockIconVisible(false)`; it is a plain executable launched by posix_spawn, so no `LSUIElement`).
  Requests are read on a background thread and executed on the message thread via `MessageManager::callAsync`.
  Reason: some plugins (Vienna Instruments / Pro, Qt inside) hang in a bare console process that has no main event
  loop. Headless on Linux (no display needed). Unverified on macOS until the Mac trial.
- Opt-in in-process describe: `instrument.load` and `instrument.state.restore` accept `allowInProcessDescribe: true`
  (default false). If the scanner times out / crashes / has blocked the file, the engine describes it in its own
  process on its message thread (which has a running event loop) and loads it. **Risk: a hang there hangs the
  engine** (message thread; audio keeps running; known until M7 isolation). Reply carries `describedInProcess: true`.
- The engine is a background agent app (no Dock icon, bundle id `com.delta.engine`); see `docs/M0_TRIAL.md` section 4
  for what to verify about plugin windows on macOS.
- Message-thread commands (`instrument.load`, `unload`, `show`, ...) are serialised and block each other; scans and
  `plugins.describe` do not use the message thread.
- Multi-output / sidechain plugins: only the main output bus is mixed (to stereo).
- AudioUnit v3 instantiation (async only) is untested; v2 AUs and VST3 use JUCE's synchronous path.
- `anchor.host_ns` is unfiltered (see the protocol doc).
