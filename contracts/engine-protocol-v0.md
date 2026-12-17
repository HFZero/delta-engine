# Delta Engine protocol v0

Status: draft, implemented by milestone M0. Machine-readable schema:
[`engine-protocol-v0.schema.json`](engine-protocol-v0.schema.json).

The engine is driven **only** by this protocol. Audio never leaves the engine process; MIDI/events
travel as timestamped commands (there is no raw MIDI or CC stream other than `events.schedule`).

## Transport and framing

- Unix domain stream socket. Path: `--socket`, else env `DELTA_ENGINE_SOCKET`, else
  `~/Library/Application Support/DELTA/engine/engine.sock` (macOS) or
  `$XDG_RUNTIME_DIR/delta-engine.sock` / `/tmp/delta-engine.sock` (elsewhere).
  The socket file is created with mode `0600`.
- One JSON object per line (UTF-8, `\n` terminated; `\r\n` tolerated, blank lines ignored). A
  line is limited to 1 MiB.
- Replies are single lines. Replies on one connection come back in request order. Several
  connections may be open at once; the engine handles them on separate threads.

## Envelope

Request: `{"id": <any JSON>, "cmd": "<name>", ...args}`

Success: `{"id": <same>, "ok": true, ...result}`

Failure: `{"id": <same>, "ok": false, "error": {"code": "<snake_case>", "message": "<text>"}}`

`id` is echoed verbatim (`null` if the request had none or could not be parsed). The engine never
uses `id` itself; it is only for the client's correlation.

### Error codes

| code | meaning |
|---|---|
| `parse_error` | line is not a JSON object |
| `invalid_request` | JSON object without a usable `cmd` |
| `unknown_command` | `cmd` is not defined in v0 |
| `missing_field` | a required field is absent |
| `invalid_field` | a field has the wrong type or is out of range (message names it; for events: `events[i]: ...`) |
| `invalid_token` | token does not match `^[A-Za-z0-9_]{1,64}$` |
| `not_loaded` | no instrument is loaded under this token |
| `already_loaded` | the token is already in use (`instrument.unload` first) |
| `load_failed` | the plugin could not be found / instantiated (message has the host's reason) |
| `too_many_instruments` | all 1024 instrument slots are in use |
| `queue_full` | event FIFO overflow, see `events.schedule` |
| `state_error` | state file missing, unreadable, or failing its checksum |
| `acoustics_unavailable` | an `acoustics.*` command on an engine built without DELTA Acoustics |
| `acoustics_error` | DELTA Acoustics refused: hall / mix not found, presets missing |
| `template_error` | template file missing, malformed, or of an unsupported version |
| `template_exists` | `template.save` would overwrite an existing template (pass `overwrite:true`) |
| `file_exists` | `capture.start` target file already exists (captures never overwrite) |
| `capture_active` | `capture.start` while a capture is already running |
| `capture_error` | a file could not be created, the engine is not rendering, or `capture.stop` with no capture running |
| `no_gui` | the engine runs without GUI support |
| `internal_error` | anything unexpected |

## Time model

- `position` is an **engine sample counter** (int64, starts at 0 when the engine starts, advances by
  the number of frames rendered). All event times (`at`) are in this domain.
- `engine.status.anchor` maps the counter to the host clock: at host time `host_ns`
  (nanoseconds on the engine machine's monotonic clock, `std::chrono::steady_clock`) the engine was
  at sample `position`. While `speed` is 1 the position at host time `t` is
  `position + (t - host_ns) * sample_rate / 1e9`. `speed` is 0 when no device or render clock is running.
  `hostNowNs` (same clock) is returned alongside so a client on the same machine can calibrate any
  clock-domain offset.
- `host_ns` is sampled at the start of the most recent processed block. It is jittery by the
  scheduling jitter of the audio callback; clients that need a smooth mapping should regress over
  several anchors. (M0 does not filter it.)

## Commands

### `engine.status`

Request: `{"cmd":"engine.status"}`

Result:

| field | type | note |
|---|---|---|
| `engine`, `protocol` | string, int | `"delta-engine"`, `0` |
| `sampleRate` | number | Hz |
| `blockSize` | int | device buffer size (or configured size with `--no-audio`) |
| `deviceName` | string | `"none (--no-audio)"` without a device |
| `outputLatencySamples` | int | as reported by the device driver (0 without a device) |
| `running` | bool | device or render clock is running |
| `capturing` | bool | a `capture.start` capture is running |
| `cpuLoad` | number | audio callback time / available time, smoothed (0..1+) |
| `anchor` | `{host_ns, position, sample_rate, speed}` | see Time model |
| `hostNowNs` | int | now, on the anchor clock |
| `tokens` | string[] | loaded instrument tokens |
| `acoustics` | object | `{available, enabled, hall, mode, sources, cpuLoad}`, see "DELTA Acoustics" |
| `appMode` | string | `"accessory"` (background agent: no Dock icon, no menu bar; the default) or `"regular"` (ordinary app: Dock icon, windows can be focused); see `engine.app.mode.set` |
| `master` | object | `{gainDb, muted, limiter:{enabled, ceilingDb, latencySamples, grMaxDb}, meter}`, see "Master output" |
| `sleep` | object | `{enabled, thresholdDb, holdMs, sleeping, instruments, sleeps, wakes}`: plugin sleep settings, `sleeping` = instruments not rendered in the most recent audio block, `instruments` = instruments loaded, `sleeps` / `wakes` cumulative; see `engine.sleep.set` |
| `render` | object | `{threads, parallelRuns, jobsOnWorkers, worstWaitUs, workgroupWorkers}`: multi-core render, see `engine.render.threads.set` |
| `counters` | object | `fifoOverflow`, `pendingOverflow`, `staleEvents`, `paramEventsStale`, `lateEvents`, `callbackOverruns` (cumulative; the last = audio callbacks that took longer than the buffer duration) |

### `engine.app.mode.set`

Request: `{"cmd":"engine.app.mode.set","mode":"regular"}` (`mode`: `"regular"` | `"accessory"`).

Switches the application's activation policy at runtime, on the message thread (the call blocks until done). The engine
starts as a background agent (`"accessory"`, `LSUIElement`), which computer-use tools cannot see and whose hosted plugin
editor windows they cannot click. `"regular"` (NSApplicationActivationPolicyRegular: Dock icon, windows can be
focused) is for setup sessions; switch back to `"accessory"` afterwards. The same switch at launch: `--regular-app` or
`DELTA_ENGINE_REGULAR_APP=1`. CLI: `delta-engine-ctl appmode regular|accessory`.

Result: `{"appMode":"regular"|"accessory","native":bool}`. `native` is true where the engine really changes the OS
activation policy (macOS, via `Process::setDockIconVisible`); elsewhere the switch is a no-op, `native` is false and only
the reported `appMode` changes. Errors: `missing_field`, `invalid_field` (any other `mode`, case-sensitive).

### `engine.cost`

Request: `{"cmd":"engine.cost"}`. Result: `{position, sampleRate, blockSize, threads, instruments:[{token, costNs}]}`.
`costNs` is the smoothed time one render chunk of the instrument takes (plugin render + sleep bookkeeping, ns; 0 while it
sleeps), kept for every thread count. `position` is the engine sample position when the reply was made, so a client that
polls during playback gets a load curve in the engine's own time (prerender automat, delta-workstation
`docs/specs/DELTA_WORKSTATION_PRERENDER_SPEC_20261213.md` 3.2). Load of the buffer ~ sum(costNs) / threads / (blockSize / sampleRate * 1e9).

### `engine.render.threads.set`

Request: `{"cmd":"engine.render.threads.set","threads":4}` (`threads` 1..16, required). Result: the `engine.status.render`
object `{threads, parallelRuns, jobsOnWorkers, worstWaitUs, workgroupWorkers}`.

Multi-core render (docs/MULTICORE_RENDER.md). `threads` is the total number of threads that render instruments, the audio
thread included; `1` (the default) is the serial path. With more, the plugin render of each awake instrument is a job
shared by the audio thread and `threads - 1` worker threads; event routing, latency probe, mix groups, acoustics and
master stay serial in the same order, so the output is bit-identical for every thread count. `parallelRuns` = chunks
rendered in parallel, `jobsOnWorkers` = instrument renders done by workers (cumulative); `worstWaitUs` = longest wait of
the audio thread for a worker since the previous `engine.status` / `engine.render.threads.set`; `workgroupWorkers` = workers currently joined to the device's audio workgroup (macOS; 0 elsewhere).

### `engine.audio.restart`

Request: `{"cmd":"engine.audio.restart"}`. Result: the `engine.status.render` object. Closes and reopens the audio device on the
message thread (blocks until done), so the engine goes through `audioDeviceAboutToStart` again: it re-prepares, and the render
workers rejoin the (new) device workgroup (`workgroupWorkers` returns to `threads - 1` shortly after). Audio drops out for the
duration of the restart. Meant for tests and for recovering a stalled device. Error `internal_error` with `--no-audio` or if
the device does not reopen.

### `engine.settings.get` / `engine.settings.set`

Machine-level engine settings that survive a restart (audio buffer, render threads); they belong to the computer, not to a
project. Stored in `<state dir>/engine-settings.json`; precedence at start: command-line flag (`--buffer-size`) > this file >
default (128 samples, 1 thread). Meant for a Settings > Audio screen.

`engine.settings.get` result: `{bufferSize, renderThreads, availableBufferSizes[], saved:{bufferSize?, renderThreads?}, file, restartRequired}`
(`bufferSize` = the running engine block, `availableBufferSizes` = what the open device offers, empty if unknown).

`engine.settings.set` request: `{"cmd":"engine.settings.set","bufferSize":256,"renderThreads":6}`, at least one field
(`bufferSize` 16..4096 and offered by the device, `renderThreads` 1..16). A changed `renderThreads` applies at once; a changed
`bufferSize` is only **saved** and takes effect at the next engine start (`restartRequired:true` in the result while it
differs from the running one), because reopening the device with real plugins loaded crashed Kontakt on the Mac (known bug,
under investigation). `"live":true` applies the buffer at once anyway (reopens the device on the message thread; experimental,
do not use on a running engine with plugins). The file is written in both cases; fields left out keep their
saved value. Result: the `engine.settings.get` object. Errors: `missing_field`, `invalid_field` (value outside the range or not
offered by the device), `internal_error` (the device refused the size; nothing is saved).

### `engine.sleep.set`

Request: `{"cmd":"engine.sleep.set","enabled":true,"thresholdDb":-90,"holdMs":1000}` (every field optional; a field
left out keeps its value; no field = just read). Result: the `engine.status.sleep` object.

Plugin sleep (on by default, -90 dBFS, 1000 ms). The audio thread skips an instrument's `processBlock` while it
sleeps; its output is exact silence. An instrument **falls asleep** when, for `holdMs` in a row, it had no held notes
(note on without its note off; CC 120 / 123 end held notes), received no MIDI or parameter event, and the peak of its
main output stayed at or below `thresholdDb` (so a release / sample tail is always rendered to the end). It **wakes**
in the very block of the first note, note off, channel-mode controller (120..127) or parameter event, which is
delivered at its exact sample offset. Controllers 0..119 and pitch bend wake a standalone instrument or a mix-group
leader too (some plugins smooth controllers, e.g. Sample Modeling CC11, and must receive them in real time), but **not**
a performer part (mix-group follower): for a part the latest value per channel and controller is kept and replayed at
offset 0 of the waking block, ahead of the waking event (so the part sees its CC11 / CC1 before the note). `played` records are emitted for deferred events as usual. Disabling wakes
every sleeping instrument (with the replay) from the next block. The acoustics (reverb) is always rendered.
Errors: `invalid_field` (`enabled` not a bool, `thresholdDb` outside -200..0, `holdMs` not an integer in 0..600000).
See `docs/PLUGIN_SLEEP.md`.

### `engine.latency`

Request: `{"cmd":"engine.latency","reset":false}` (`reset` optional: clear the probe after this reply).

Live-play latency probe. Every live `noteOn` (`events.schedule`, `velocity` > 0, `at` not in the future, e.g.
`"now"`) is followed through four host-clock stamps (the engine's steady clock, same as `hostNowNs`):
**receive** (the socket thread read the line), **enqueue** (written to the lock-free socket -> audio FIFO),
**render** (host time of the start of the audio block that rendered it plus its sample offset) and **onset**
(first sample after the note where that instrument's output exceeds -50 dBFS, so the plugin's own attack and
lookahead are included). The audio thread only writes atomics into a fixed ring (2048 notes, newest kept); nothing
allocates or locks there. A note is *masked* (not measured) when the instrument was already sounding in the
previous block or has an earlier unresolved note, and *noOnset* when it stayed below -50 dBFS for 1 s.

Result:

| field | type | note |
|---|---|---|
| `segments` | object | `receiveToEnqueue`, `enqueueToRender`, `renderToOnset`, `total` (receive -> onset); each `{count, medianMs, p95Ms, maxMs}`. Segments are clamped to be >= 0. |
| `notes`, `measured`, `masked`, `noOnset`, `pending` | int | notes recorded since the last reset and how they ended |
| `onsetThresholdDbfs` | int | `-50` |
| `device` | object | `name`, `sampleRate`, `bufferSamples`, `bufferMs`, `outputLatencySamples`, `outputLatencyMs`, `inputLatencySamples`, `inputLatencyMs` (device driver, e.g. CoreAudio; 0 without a device) |
| `instruments` | `[{token, latencySamples}]` | each plugin's `getLatencySamples()` |

`total` ends at the moment the block is handed to the driver; the sound reaches the DAC `device.outputLatencyMs`
later (not included in `total`). `delta-engine-ctl latency [--reset]` prints this as a short table.

### `plugins.scan`

Request: `{"cmd":"plugins.scan","formats":["VST3"],"paths":["/Library/Audio/Plug-Ins/VST3", "/path/to/X.vst3"],"timeoutMs":60000,"rescanBlocked":false,"pauseMs":50,"scanPriority":"background","timeoutOverrides":[{"pathContains":"Vienna","timeoutMs":120000}],"wait":false}`

- `formats` (optional, default `["VST3"]`): which plugin formats to scan, from `VST3`, `AudioUnit` (alias `AU`).
  **AudioUnit is scanned only when it is listed explicitly.** A format that is not listed is never touched.
- `paths` (optional): plugin files/bundles or folders. When given, **only** those paths are scanned (an empty
  array scans nothing). When omitted, each requested format's standard system locations are scanned. For
  `AudioUnit` with `paths`, a path may be an identifier (`AudioUnit:Synths/aumu,...`), a `.component` bundle, or a
  folder searched for `.component` bundles; JUCE's own AU search is never used in that case because it enumerates
  every system AU regardless of the folder.
- `timeoutMs` (optional, 100..3600000, default 60000): per-file limit for the scanner process (Vienna Instruments
  plugins need ~20 s; the default stays 60 s).
- `timeoutOverrides` (optional): array of `{"format"?, "pathContains"?, "timeoutMs"}` (timeoutMs 100..3600000). For each
  file the first entry whose `format` (if given) equals the file's format and whose `pathContains` (if given) is a
  substring of the path replaces `timeoutMs`. The engine has no built-in per-plugin exceptions; callers pass them.
  Also accepted by `plugins.describe`.
- `pauseMs` (optional, 0..60000, default 50): pause after each file that needed a scanner process, so the machine
  (and the audio callback) can breathe.
- `scanPriority` (optional, `"background"` (default) | `"normal"`): the scanner child lowers its own priority
  first thing (macOS `setpriority(PRIO_DARWIN_PROCESS, 0, PRIO_DARWIN_BG)`: CPU, I/O and network; Linux nice 19 and
  idle I/O class). Only one scanner process runs at a time, across all scans and `plugins.describe` calls. A change
  of priority between calls restarts the scanner.
- `rescanBlocked` (optional, default false): re-examine files recorded as blocked (see below).
- `wait` (optional, default false) and `waitTimeoutMs` (optional, default 300000): with `wait: true` the reply is held
  until the scan is done or `waitTimeoutMs` passes, and has the shape of `plugins.scan.status`
  (`state: "running"` if the wait timed out; the scan continues). For ctl / scripts.

**Scanning never runs inside the engine process.** Files are examined by a separate, long-lived
`delta-engine-scan --serve --priority background --idle-timeout-ms 30000` process. The engine writes one JSON request
per line to its stdin, `{"format":"VST3","file":"<path>"}`, and reads one JSON result line per request from its
stdout, `{"ok":true,"plugins":[...]}` or `{"ok":false,"error":"..."}` (plugin noise on stdout is discarded by the
scanner). One scanner process serves a whole scan and later `plugins.describe` / `instrument.load` lookups; it exits
by itself after 30 s without a request (or at EOF on stdin), and the engine then starts a new one on demand (a
request that races with such an exit is repeated once on a fresh process, it does not block the file).
The one-shot form `delta-engine-scan --format VST3 --file <path>` (one JSON line, then exit) remains for scripts.
The engine starts the scanner with `posix_spawn` (never `fork()`: forking the large multi-threaded engine stalls
the audio thread on macOS) and learns how it ended from `waitpid`. The scan runs on a background thread; the message
thread and the other socket clients are not affected. Without `wait`, the reply is immediate: `{"scanId":"scan-1"}`.

A file whose scanner exceeds the timeout (the scanner is killed with SIGKILL), crashes, or exits without a result is
**blocked**, and the engine starts a fresh scanner for the following files. It is recorded with `reason` `timeout`,
`crash` (the scanner was killed by a signal; `signal` holds the signal number) or `exit` (exited without a result;
`exitCode` set), and is skipped by later scans unless `rescanBlocked` is true or the file's modification time changed.
A file that is simply not a plugin is an `errors` entry (not blocked).

Results are cached in `<stateDir>/plugin-cache.json`, keyed by format + path and the file's modification time;
blocked files are cached too. The cache file is re-read whenever its modification time changed (a missing file means
an empty cache), before each scan file / `plugins.describe`, so deleting it forces a rescan. To learn about one known plugin file use `plugins.describe`; to use it use
`instrument.load` directly. A full scan is not a prerequisite for either.

### `plugins.scan.status`

Request: `{"cmd":"plugins.scan.status","scanId":"scan-1"}` (unknown id: `invalid_field`). Reply:

| field | type | meaning |
|---|---|---|
| `scanId`, `state` | string | `state` is `running` or `done` |
| `progress` | `{done, total, current}` | files examined / to examine (`total` is 0 until enumeration finished); `current` is the file in progress |
| `foundCount`, `blockedCount` | int | counts so far |
| `plugins` | `[{format,name,manufacturer,fileOrIdentifier,uid}]` | found so far; the built-in `delta.test.sine` (format `internal`) is always listed |
| `blocked` | `[{format,file,reason,exitCode,signal,message,cached}]` | `cached: true` = skipped because it was blocked earlier |
| `errors` | `[{format,file,message,...}]` | files that are not plugins / could not be examined |
| `elapsedMs` | int | |
| `callbackOverruns` | int | audio callback overruns the engine counted while this scan ran (`counters.callbackOverruns` delta) |

The last 16 scans are kept. Formats: `VST3`, `AudioUnit` (macOS), `internal`.

### `plugins.describe`

Request: `{"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":"/Library/Audio/Plug-Ins/VST3/Kontakt 8.vst3","timeoutMs":60000,"rescanBlocked":false}`

Returns `{"plugins":[{format,name,manufacturer,fileOrIdentifier,uid}, ...]}` for exactly that one file/bundle/identifier
(more than one entry only if the file is a multi-plugin shell). Nothing else is scanned. Uses the same scanner process,
timeout and cache as `plugins.scan`. Fails with `load_failed` if nothing is found, or the file is blocked (the message
says why). `format` accepts `VST3`, `AudioUnit` (`AU`), `internal`.

### `instrument.load`

Request: `{"cmd":"instrument.load","token":"V_Vc1","plugin":{"fileOrIdentifier":"...","format":"VST3","name":"optional"},"scanTimeoutMs":60000,"allowInProcessDescribe":false}`

`format` accepts `VST3`, `AudioUnit` (alias `AU`), `internal`. The plugin is located directly from
`fileOrIdentifier` (e.g. a `.vst3` bundle path); no prior `plugins.scan` is needed. Its description comes from the
scan cache or, on a miss, from a scanner process (on the calling socket thread, with `scanTimeoutMs`; a previously
blocked file is retried). A hanging or crashing plugin therefore fails with `load_failed` instead of hanging the
engine. `name` selects one plugin when the file contains several.
`allowInProcessDescribe` (optional, default false): when the caller names the file explicitly and the scanner
timed out / crashed / has the file blocked, the engine describes the file **in its own process on its message thread**
(which has a running event loop, needed by some plugins such as Vienna Instruments Pro) and loads it. Without the
flag a blocked file is refused as above. **Risk:** a hang there hangs the engine's message thread (audio and
non-message-thread commands keep working) until M7 isolation. The reply then has `"describedInProcess":true`.
A file that cannot be described in-process either fails with `load_failed`. Result:
`{"token","loadMs","plugin":{format,fileOrIdentifier,name,manufacturer,uid}}`.
`loadMs` covers locate + instantiate + prepare + publish to the audio graph. The instrument is created and
prepared on the message thread and only then published to the audio thread.

**Known limitation (until M7 isolation):** the instantiation itself runs in the engine process. If a plugin hangs
there, the message thread hangs (audio and other clients' non-message-thread commands such as `engine.status` and
`events.schedule` keep working; `instrument.unload` / `show` wait). `SIGTERM` / `SIGINT` still end the process: a
watchdog thread requests a clean shutdown and, if it has not completed within 5 s, removes the socket file and calls `_exit`.

### `instrument.unload`, `instrument.list`

`{"cmd":"instrument.unload","token":"..."}` closes the editor window, unpublishes the instrument, waits (on the
message thread) until the audio callback cannot be using it, then destroys it. Events still queued for it are
discarded (`counters.staleEvents`). `instrument.show` replies with the window frame too: `{token, onTop, shown, x, y, width, height, screen:{x,y,width,height}}`
(outer frame and usable display area in screen points, as in the `window` event). `instrument.list` → `{"instruments":[{token, plugin, onTop, loadedAt}]}`.

### `instrument.show`, `instrument.hide`

`{"cmd":"instrument.show","token":"...","onTop":true,"x":100,"y":80}`. Opens the plugin's editor (or JUCE's
generic editor if it has none) in a window owned by the engine process. `onTop` sets always-on-top; if omitted the
value remembered for this token is used (default `false`); the given value is remembered. `x`,`y` (screen
coordinates of the top-left corner) must be given together. Without them: a window that is currently open stays where
it is; a window that was hidden or closed reopens at the position it had (remembered per token in memory and in the
state file); only a token whose window was never positioned opens centred. Result `{"token","onTop","shown":true}`. `instrument.hide` closes the window
(`{"token","shown":false}`). The user closing the window with its close button is equivalent to `hide`.

### `instrument.state.save`

`{"cmd":"instrument.state.save","token":"..."}` writes `<stateDir>/<token>.state.json`:

```json
{ "token": "V_Vc1",
  "plugin": {"format":"VST3","fileOrIdentifier":"...","name":"...","manufacturer":"...","uid":"..."},
  "window": {"x": 120, "y": 80, "onTop": true},
  "stateBase64": "...", "sha256": "<hex of the raw state bytes>", "savedAt": "2026-12-02T10:10:58.904Z" }
```

The write is atomic (temp file in the same directory, fsync, rename). An existing state file is never
overwritten silently: before the rename it is copied to `<token>.state.<UTC yyyymmddThhmmssmmmZ>.json`. `window`
is the last editor window position (`x`,`y` omitted if it was never positioned) and `onTop` of the token;
`instrument.state.restore` applies it, so the next `instrument.show` opens where the window was. Nothing
in the state directory is ever deleted by the engine. Result: `{"token","sha256","bytes","path","previousBackup"|null,"savedAt"}`.

### `instrument.state.restore`

`{"cmd":"instrument.state.restore","token":"...","allowInProcessDescribe":false}` reads `<token>.state.json` (checksum verified, else
`state_error`), loads the described plugin if the token is not loaded, applies the state, then reads the
state back from the plugin. Result: `{"token","sha256" (of the read-back state),"savedSha256","identicalBytes","loaded" (true if
this call loaded it),"loadMs","savedAt"}`. `identicalBytes` is `sha256 == savedSha256`. It is **informational, not a
pass/fail check**: some plugins (Kontakt, for one) are not byte-stable, their state blob changes between saves and
across set/get even when the sound is identical. The meaningful check is that the plugin reloads without error and
sounds right. The file's own checksum (corruption check) is verified separately and is always strict. Any `window`
placement in the file is applied to the token. `allowInProcessDescribe` (default false) has the same meaning and risk as in
`instrument.load` (used only when the token is not loaded yet); the reply carries `describedInProcess` (bool).

### Init events (`instrument.init.*`)

Some plugins (Kontakt / Samplemodeling libraries) do not reliably keep MIDI-controller values in their saved state.
DELTA therefore stores, per Registry token, a list of **init events** that the engine sends automatically after the
instrument is loaded or restored, so it always starts in the same configuration. The list lives in
`<stateDir>/<token>.init.json` (independent of the state file, so it can exist before any state was saved):

```json
{"format":"delta-engine-init","version":1,"token":"SM_Vc_Solo","delayMs":0,"savedAt":"...",
 "events":[{"type":"cc","channel":1,"controller":29,"value":0},{"type":"cc","channel":1,"controller":25,"value":127}]}
```

Events have the shape of `events.schedule` events **without `at`**: `cc`, `pitchBend` and `param` only (no notes). At most
256 events. Validation is all-or-nothing (`invalid_field`, `events[i]: ...`).

- `instrument.init.set {token, events, delayMs?}`: replaces the token's list. The token need not be loaded. `delayMs`
  (0-60000, default 0) is how long after load/restore the events are sent; it is implemented by scheduling them at
  `position + delayMs` (no timer thread), so with Kontakt a delay gives the sampler time to finish loading. A previous
  file is kept as `<token>.init.<UTC timestamp>.json`. Reply `{token, count, delayMs, path, previousBackup|null, savedAt}`.
- `instrument.init.get {token}`: `{token, exists, events, delayMs, savedAt|null}` (`exists:false` and `events:[]` if none).
- `instrument.init.clear {token}`: moves the file to `<token>.init.<timestamp>.json` (never deleted). Reply
  `{token, cleared, previousBackup|null}`; `cleared:false` if there was none.
- `instrument.init.apply {token, delayMs?}`: re-sends the stored list now (`delayMs` overrides the stored delay). The
  token must be loaded (`not_loaded`). Reply `{token, exists, applied, failed, delayMs, errors?}`; with nothing stored
  `exists:false`, `applied:0`.

**When they are sent.** After `instrument.load` returns from the plugin, after `instrument.state.restore` has applied the
state (so init values win over the restored ones), and after a `template.load` entry (below). Both replies then carry
`"init":{"applied","failed","delayMs"}` (only when the token has init events). Events go through the normal event path
(`at:"now"`, or the delayed position), so they appear in the `played` stream (except `param`). Each event is sent on its
own: a `param` whose `id` does not exist counts as `failed` and the others still go out. A broken init file never turns
a successful load/restore into an error; it is reported as `failed:1`.

**Event.** `{"event":"initApplied","token","source":"load"|"restore"|"template"|"apply","applied","failed","delayMs"}` on
the `instruments` topic, published when the events have been scheduled (with `delayMs` > 0 that is before they are due).

**Templates.** `template.save` copies each token's init events into its template entry as
`"init":{"events":[...],"delayMs":N}` (omitted if the token has none). `template.load` applies, for every instrument it
loads, the template's `init` if present, otherwise the token's stored list, after the state restore and exactly once
(the load itself does not send them again). The template's copy does not overwrite the token's stored list. Instruments
skipped because they were already loaded are left untouched. The per-instrument status of `template.status` gains
`init: "applied"|"none"`; events that fail to send mark the entry failed (`reason` "loaded, but init events not applied ...").

### `events.schedule`

```json
{"cmd":"events.schedule","token":"V_Vc1","events":[
  {"at": 123456, "type":"noteOn",  "channel":1, "note":60, "velocity":100},
  {"at": 130000, "type":"noteOff", "channel":1, "note":60},
  {"at":"now",   "type":"cc",      "channel":1, "controller":1, "value":64},
  {"at": 130000, "type":"pitchBend","channel":1, "value":8192}]}
```

- `at`: int64 engine sample position ≥ 0, or `"now"` (= the engine position when the command is processed;
  never reported late).
- `type`: `noteOn` (`note` 0-127, `velocity` 0-127, default 100; optional stream tags `technique`, `path`, `fallback`, `ks`, see `engine.subscribe`), `noteOff` (`note`, `velocity` default 0),
  `cc` (`controller` 0-127, `value` 0-127), `pitchBend` (`value` 0-16383, 8192 = centre),
  `param` (`id` = parameter id as in `instrument.params.list`, `value` 0..1 normalised; no `channel`), see below.
- `channel` 1-16 (required for every type except `param`).
- Thread path: the socket connection thread parses the line and pushes straight into the lock-free audio FIFO; `noteOn`/`noteOff`/`cc`/`pitchBend` never touch the JUCE message thread, so a busy plugin GUI cannot delay them. A `param` event reads the parameter table published for the audio thread, and only hops to the message thread when the plugin reported a parameter-info change that has not been rebuilt yet.
- Validation is all-or-nothing: if any event is invalid nothing is queued and the error names `events[i]`.
- The event is placed at sample offset `at - blockStart` inside the block it falls into. Events with the same
  `at` are applied in arrival order. Events with `at` already in the past are **still played**, at the start of the
  next block; their result carries `lateBySamples` (= position at receipt − `at`).
- Result: `{"accepted": N, "results":[{"accepted":true,"lateBySamples"?:n} | {"accepted":false,"error":"queue_full"}]}`.
  The socket → audio FIFO has a fixed capacity (8192 events). If it overflows mid-call, the remaining events are
  rejected with `queue_full` per event; if none fit, the whole reply is the `queue_full` error. Separately, the
  audio thread's pending (not-yet-due) buffer has a fixed capacity of 8192; when it overflows, new events are dropped
  and counted in `counters.pendingOverflow` (visible in `engine.status`, not in the reply, since the drop happens later on the audio thread).

#### `param` events: sample-accurate parameter changes

`{"at": 130000, "type":"param", "id":"cutoff", "value":0.25}` sets the plugin parameter `id` to the normalised value
at engine sample `at`. Lists may be dense (hundreds per second per parameter).

- **Granularity: exact sample.** The audio thread splits the processing chunk at the offsets of the `param` events in
  it: the plugin's `processBlock` is called once per sub-block, the parameter is set (`AudioProcessorParameter::setValue`)
  immediately before the sub-block that starts at its sample, and MIDI events are re-based into the sub-blocks they
  fall in. A `param` and a MIDI event at the same sample: the parameter is set first, so a note at `at` already
  sees the new value. Plugins that only read parameters per block (most do) still see a step at the sub-block start.
- **Bound:** at most 32 sub-blocks per chunk. If a chunk holds more distinct `param` offsets, the remaining `param`
  events of that chunk are applied together at the start of the 32nd sub-block (earlier than scheduled, by less than one chunk).
  A chunk is at most the engine block size (the device buffer size).
- Late events (`at` in the past) apply at the start of the next block, like all events (`lateBySamples`).
- Everything is preallocated: scheduling, the pending buffer (shared with MIDI events, capacity 8192), the per-instrument
  list (1024 events per chunk, shared with the MIDI bound) and sub-block rendering do not allocate on the audio thread.
- `param` events do not appear in the `played` stream. An unknown `id` is `invalid_field` (`events[i]: ...`) and nothing is queued.
- The parameter is addressed internally by its index at scheduling time; after a parameter-set change
  (`paramsChanged`) re-list before scheduling again.

### Parameters (`instrument.params.*`)

Every parameter the plugin exposes through the host interface (VST3 `IEditController` parameters, AU parameters).
`id` is the VST3 parameter id / AU parameter id as a string (the index as a string if the plugin provides none); it is
stable across sessions for a given plugin, the index is not.

#### `instrument.params.list`

`{"cmd":"instrument.params.list","token":"T","refresh":false}` →

```json
{"token":"T","count":4,"params":[
 {"index":0,"id":"gain","name":"Gain","label":"","defaultValue":0.5,"value":0.5,"text":"0.50","numSteps":2147483647,
  "isDiscrete":false,"isBoolean":false,"automatable":true,"category":"generic"}]}
```

`label` is the unit; `text` is the current value as the plugin displays it; `numSteps` is JUCE's `getNumSteps()` (a huge
number for continuous parameters); `category` is `generic`, `inputGain`, `outputGain`, `inputMeter`, `outputMeter`,
`compressorLimiterGainReductionMeter`, `expanderGateGainReductionMeter`, `analysisMeter` or `otherMeter`.
With `refresh:true` the engine asks the plugin to re-read its parameter list (`AudioProcessor::refreshParameterList`)
and rebuilds the id table: some plugins (UVI Workstation) change their parameter set when a preset / instrument is loaded.
Runs on the message thread (`text` is produced by the plugin).

Parameter tables are immutable snapshots with a generation, published to the audio thread by an atomic swap. A
`param` event is resolved against the snapshot current when it is scheduled and carries its generation; if the table was
replaced before the event is applied (refresh, or a plugin-reported parameter-info change, which is acted on at once),
the event is dropped and counted in `counters.paramEventsStale`. During `refresh:true` the engine first retracts the
snapshot from the audio thread and waits for it to leave its block, so parameter objects the plugin destroys are never
touched. A plugin that rebuilds its list on its own can only be reacted to after the fact (best effort).

#### `instrument.params.get`

`{"cmd":"instrument.params.get","token":"T","ids":["gain","mute"]}` → `{"token","values":[{"id","value","text"}]}`.
Reads the plugin's current value (up to 4096 ids; unknown id: `invalid_field`). A value just sent with `params.set`
is visible after the audio thread has applied it (start of the next block).

#### `instrument.params.set`

`{"cmd":"instrument.params.set","token":"T","values":[{"id":"gain","value":0.8},{"id":"octave","text":"Up 1"}]}` →
`{"token","accepted":N,"at":<engine position>}` (plus `"error":"queue_full"` if only a prefix fitted; nothing fitted: `queue_full` error reply).
Validation is all-or-nothing (`values[i]: ...`). An entry has `value` (0..1) or `text` (converted with the plugin's
`getValueForText`, clamped to 0..1). The values do **not** touch the plugin from the socket thread: they travel through the
same lock-free FIFO as `events.schedule`, as `param` events at `"now"`, and are applied on the audio thread at the start of
the next block, in order with notes scheduled before them. Setting from the engine does not produce a `param` stream event.

#### `instrument.params.fromText`

`{"cmd":"instrument.params.fromText","token":"T","items":[{"id":"detune","text":"25 cents"}]}` →
`{"token","values":[{"id","value":0.625,"text":"25.0 cents"}]}`. Conversion only, nothing is changed. `text` in the reply is the
plugin's own rendering of the converted value.

### Capture (`capture.start`, `capture.stop`, `capture.status`)

Records what the engine renders to WAV files, sample-aligned with the engine position, so `played` events can be
overlaid on the audio exactly. Format: **32-bit float, stereo, at the engine sample rate**. **File frame `k` is engine
position `startPosition + k`** in every file, so a `played` event with `at` sits at frame `at - startPosition`.
Only one capture runs at a time per slot (the user's slot and the background slot, see `background`). Files are **never overwritten** (and never deleted, except the empty files of a start
that failed because the engine was not rendering). Writers are flushed about once per second, so a crash leaves
playable files. The audio thread only copies frames into preallocated rings; a writer thread does the I/O.

#### `capture.start`

`{"cmd":"capture.start","path":"/abs/path","master":true,"tokens":["A","B"],"at":480000}`

- `path` (required, absolute): with exactly one source it is the WAV file. With several sources it is a directory
  (created if missing) that receives `master.wav` and `<token>.wav` per token.
- `master` (optional bool): the stereo master output exactly as the device receives it (after acoustics and the
  master bus: gain, mute, limiter; see "Master output"). Default `true` when `tokens`
  is absent, `false` when it is present.
- `tokens` (optional): instruments to capture separately (each its own stereo file, the instrument's dry output, before
  acoustics and the master bus); each must be loaded (`not_loaded`). If an instrument is unloaded during the capture, its file
  continues as silence. Nothing to capture (`master:false`, no tokens) is `invalid_field`.
- `at` (optional, int64 >= 0): engine position where the capture starts (mid-block is exact). Default: the start of the
  next block. An `at` already in the past starts at the next block.
- `sums` (optional): `[{"name":"flute_1","tokens":["A","B"]}]`: each entry is one more file, `<name>.wav`, holding the **sum of the dry
  outputs of those instruments** (stereo, before acoustics; the sampler layer of a performer is simply left out of `tokens`). Every token
  must be loaded (`not_loaded`); `name` must not equal another source. Counts as a source for the "nothing to capture" rule and the
  one-file/directory rule. An unloaded instrument contributes silence.
- `background` (optional bool, default false): a **second, independent capture slot** used by DELTA's playback layer (prerender
  recording, delta-workstation `docs/specs/DELTA_WORKSTATION_PRERENDER_SPEC_20261213.md`). It runs at the same time as the user's
  capture and neither blocks nor stops the other: `capture_active` refers to the slot of the same kind. `capture.stop` and
  `capture.status` take `background:true` for it. `engine.status` carries `backgroundCapturing`. Everything else (format, alignment,
  never overwriting, ring, `droppedFrames`) is identical. Both slots stop on shutdown.
- `outputPairs` (optional, 1..8, default 1): for every token also capture the instrument's stereo output pairs 2..n
  as sources `"<token>.out<k>"` (files `<token>.out<k>.wav`), e.g. Kontakt's Tree / Amb outputs. Aux pairs exist only
  when the engine runs with `--aux-outputs` (instruments loaded after start enable all their output buses as stereo;
  aux buses are never mixed to the master). A pair the plugin does not have is captured as silence.
- Errors: `file_exists` (any target exists; nothing is created), `capture_active`, `capture_error` (path not writable;
  or, when the engine is not rendering and the start was not at a future `at`, after 2 s: `"engine is not rendering"`).
- Reply: `{"capturing":true,"startPosition":S,"sampleRate":48000,"channels":2,"format":"wav-float32","files":[{"source":"master"|"<token>","path":"..."}]}`.
  If `at` is at least one block (the engine's maximum block size) ahead of the current position the reply is immediate
  with `startPosition = at`; otherwise the reply waits (up to 2 s) for the audio thread to start and returns the actual
  start. Always use the returned `startPosition`.
- If the writer ever falls behind (rings hold 4 s), the audio thread never blocks: the frames that did not fit are
  replaced by silence so the timeline stays aligned, and counted in `droppedFrames`.

#### `capture.stop`

Reply: `{"capturing":false,"startPosition":S,"endPosition":E,"frames":E-S,"seconds":(E-S)/sampleRate,"droppedFrames":N,"sampleRate","channels","format","files":[{"source","path","frames"}],"error"?:"..."}`.
`error` is present only if a write failed. `droppedFrames` (sum over files) should be 0. With no capture running:
`capture_error` `"no capture is running"`. Files are finalised (WAV header complete) before the reply.

#### `capture.status`

Idle: `{"capturing":false}`. Running: the `capture.stop` fields with `capturing:true`, `endPosition` = the end of what
has been captured so far, and per-file `frames` omitted. The engine also stops a running capture on shutdown.

### Events: `gain`, sampler `offset` and `fade_us`

Three additions to the `events.schedule` event objects (all sample-accurate, all inside the normal event stream):

- `{"type":"gain","at":N,"gain_db":-120..12 | null | "-inf","ramp":frames}` (no `channel`): the instrument's **output gain**. Linear ramp
  from the gain at sample `at` to the target over `ramp` samples (0 = step; sample `at + j` is scaled by `g0 + (target - g0) * (j + 1) / ramp`, so the last ramp sample is exactly the target), applied after the output trim; the instrument's dry
  capture sees it. It never wakes a sleeping instrument (an asleep instrument jumps to the target at once). Not MIDI: no `played`
  event. At most 8 gain events per instrument and block (later ones overwrite the last).
- `noteOn` `"offset":frames` (0..2^28-1): **built-in sampler only**: the sound starts that many output frames into itself (region start
  plus the offset at the playback speed; reverse: from the end backwards). A start inside the sound always fades in over at least 7 ms.
- `noteOff` `"fade_us":500..1000000` with velocity >= 1: **built-in sampler only**: length of the stopping fade (default max(5 ms,
  the sound's release)).

Both sampler fields travel as a 9-byte sysex marker (`F0 7D 44|45 <28 bit> 00 F7`) ahead of the note at the same sample.

### `engine.subscribe`, `engine.unsubscribe`

```json
{"id":1,"cmd":"engine.subscribe","topics":["played","instruments"]}
→ {"id":1,"ok":true,"topics":["played","instruments"]}
```

Topics: `played`, `instruments`, `template`, `windows`, `params`, `meter`, `acoustics`. Replies carry the connection's resulting topic list (`engine.unsubscribe` takes the
same `topics` array and removes them). Subscriptions belong to the socket connection; closing it ends them.
An unknown topic is `invalid_field`.

After subscribing, the connection also receives **unsolicited event lines**: objects with an `event` member and no
`id`/`ok`. Whole lines only; a reply and an event never interleave mid-line.

- `{"event":"played","token":"SM_Vc_Solo","at":123456,"type":"noteOn","channel":1,"note":48,"velocity":60}`
  One line per MIDI event actually delivered to an instrument by the audio thread, whoever scheduled it.
  `at` is the engine sample where it was rendered (int64; equals the scheduled `at` unless the event was late, then
  the start of the block it was played in). `type` is `noteOn`/`noteOff` (`note`, `velocity`), `cc` (`controller`,
  `value`) or `pitchBend` (`value` 0-16383); `channel` is 1-16. Events whose instrument was unloaded before they
  played are not reported.
  **Technique tags (additive).** A `noteOn` line may carry `"technique":"<id>"` (the profile technique id, e.g. `stac`; note: not the token
  path), `"path":"<token path>"` (e.g. `Stac`, omitted when unknown) and, only together with `technique`, `"fallback":true` when the performer
  substituted its default technique. `"ks":true` marks a keyswitch note the performer added before a note, on **both** its `noteOn` and its own
  `noteOff` (which arrives after the music note's `noteOn`, and may arrive after that note's `noteOff`); keyswitch lines carry no `technique`.
  A consumer that drops `ks` lines drops both. `cc` and `pitchBend` lines never carry tags; a music `noteOff` carries none. To replay a recorded
  note through `performer.events.schedule`, send `path` as its `technique`; raw replay of the recorded lines (keyswitches included) to the
  token sounds the same. Set by `performer.events.schedule`; a note scheduled with `events.schedule` has none, unless the sender passes the
  optional members `technique` (non-empty string, else `invalid_field`), `path`, `fallback`, `ks` (booleans, else `invalid_field`; `ks` also on
  `noteOff`) on it: stream tags only, nothing is routed or validated. At most 65535 distinct (technique, path) pairs per engine run; beyond that
  the tags are silently omitted. Late events share the block-start `at`, so line order is authoritative. A client that does not know the members
  ignores them. The audio thread only copies a 16-bit tag and a flags byte into the record (no allocation); the hub thread turns the tag into text.
- `{"event":"instruments","tokens":[{"token":"SM_Vc_Solo","name":"Delta Test Sine","format":"internal"}]}`
  Sent once right after the subscribe reply and whenever an instrument is loaded, unloaded or restored (the list is
  always the full current set).
- `{"event":"acoustics","version":12,"change":"source.set","status":{...},"master":{...}}`
  Topic `acoustics`. Sent after every successful `acoustics.enable`, `disable`, `hall.set` (including the remapping it does),
  `source.set`, `source.remove`, `balance.set`, `mic.set`, `mic.reset`, `scene.load` and after `master.gain.set` /
  `master.limiter.set`, whoever sent the command (chat, ctl, a GUI). `change` names the command (`"hall.set"`, `"master.gain.set"`, ...).
  The event carries the **full state**, not a delta: `status` is the whole `acoustics.status` body taken right after the change
  (without `remapped`, which stays in the command's own reply) and `master`
  is the master summary of `engine.status`. A client applies it as "replace what I know". `version` is the same counter as
  `acoustics.status.version`: it increases by 1 per announced change within one engine run (it restarts at 0 when the engine starts),
  events reach one connection in version order, and `status.version` of the event equals `version`. A client that sees a gap
  (or, on a bounded buffer overflow, a `dropped` line) calls `acoustics.status` and continues from its `version`. A command that
  changes nothing still counts (e.g. `balance.set` with the same values). Not announced: changes that are not acoustics / master
  commands (instrument load / unload re-attaching a source, `template.load`, a library hand-over finishing); use the `instruments` and
  `template` topics and re-read `acoustics.status` for those.
- `{"event":"dropped","count":N}`: `N` `played` lines were lost for this connection (the audio-to-hub FIFO of 16384
  records overflowed, or this client's bounded outgoing buffer, 1 MiB, was full because it reads too slowly). Sent when
  the connection can take it, before later events. A slow client never delays the audio thread, the engine or other clients.

Implementation note: the audio thread writes compact records into a preallocated lock-free SPSC FIFO (only while at
least one connection subscribes to `played`) and never allocates or blocks; a separate hub thread formats and writes the lines.

- `{"event":"param","token":"V_Fl","id":"1234","value":0.37,"source":"plugin"}`
  Topic `params`. A parameter changed from the plugin's own side (the user turned a knob in its window, or the plugin
  moved it): `AudioProcessorParameter::Listener` callbacks feed a preallocated table; every 20 ms the engine sends one line
  per changed id with its latest value, so at most 50 lines per second per id (intermediate values are coalesced).
  `source` is `"plugin"`; `"host"` is reserved (changes made through `instrument.params.set` / `param` events are not echoed,
  the sender knows them). No line is sent for ids unknown to the id table (after `paramsChanged`, re-list).
- `{"event":"paramsChanged","token":"V_Fl"}`
  Topic `params`. The plugin reported a parameter-info change (`AudioProcessorListener::audioProcessorChanged` with
  `parameterInfoChanged`: parameter set, names or ranges changed, e.g. after loading a preset). Re-run
  `instrument.params.list` (the id table is rebuilt on the next `instrument.params.*` / `events.schedule` call).
- `{"event":"template","jobId":"tpl-1","state":"running","done":1,"total":3,"current":"SM_Vc_Solo","failed":[{"token":"X","reason":"..."}]}`
  Topic `template`. One line when a template job starts (`done` 0, `current` = first token) and after every instrument
  (`done` counts instruments finished, loaded / skipped / failed alike; `current` is the next token, `null` at the end);
  the last line has `"state":"done"`.
- `{"event":"window","token":"SM_Vc_Solo","visible":true,"onTop":false,"x":100,"y":50,"width":1010,"height":700,"screen":{"x":0,"y":0,"width":1920,"height":1055}}`
  Topic `windows`. Sent when a plugin window is shown, hidden (`instrument.hide`, unload, or the user's close button),
  or moved by the user (debounced: after the window has been still for ~200 ms; `visible` is true). `x`,`y`,`width`,`height`
  are the window's outer frame in screen points; `screen` is the usable area of the display the window is on (same units),
  so a client can place windows without guessing sizes. For a hidden window the values are those at the moment it closed.

### Templates ("one template as data")

A template is a named list of Registry tokens with how to load each, stored at
`<stateDir>/templates/<name>.template.json` (`name`: `^[A-Za-z0-9_-]{1,64}$`):

```json
{"format":"delta-engine-template","version":1,"name":"film","savedAt":"...",
 "instruments":[{"token":"SM_Vc_Solo","plugin":{"format":"VST3","fileOrIdentifier":"/Library/Audio/Plug-Ins/VST3/SM Cello.vst3","name":"SM Cello"},
                 "state":"SM_Vc_Solo","onTop":true,
                 "init":{"events":[{"type":"cc","channel":1,"controller":29,"value":0}],"delayMs":0}}]}
```

`state` (optional) names a token whose `<token>.state.json` is applied after loading, if that file exists and was saved
for the same plugin. `onTop` (optional) sets the token's always-on-top flag. `init` (optional) holds init events, see "Init events".

- `template.save {"name","tokens"?,"overwrite"?}`: writes the template from the currently loaded instruments (or only
  `tokens`, in that order; `not_loaded` if one is not loaded). `state` is set for tokens that have a state file. An
  existing template is never replaced without `overwrite:true` (`template_exists`); when replaced, the previous file is
  kept as `<name>.template.<timestamp>.json`. Reply: `{name, path, instruments, previousBackup|null, savedAt}`.
- `template.load {"name"}`: returns at once `{jobId, name, total}` (`template_error` if the file is missing/invalid).
  A worker loads the instruments one by one; each load takes the message thread only for its own duration, so other
  clients are served and audio keeps running. A token already loaded with the same plugin (format + fileOrIdentifier) is
  skipped; a token loaded with a different plugin is reported failed. A failed entry never stops the others.
- `template.status {"jobId"}`: `{jobId, name, state:"running"|"done", done, total, current|null, failed:[{token,reason}],
  elapsedMs, rssBytes, instruments:[{token, status:"loaded"|"skipped"|"failed", loadMs, rssBytes, state?:"applied"|"none", reason?}]}`.
  `loadMs` covers load plus state restore; `rssBytes` is the process resident memory right after that instrument
  (macOS `task_info`, Linux `/proc/self/statm`; 0 if unknown). A state that cannot be applied marks the entry failed
  (`reason` starts with "loaded, but") although the instrument stays loaded. Jobs are kept in memory (last 64).
- `template.list`: `{templates:[{name, path, valid, instruments, savedAt}]}` (backups are not listed).
- `delta-engine --template <name>` starts that load at startup (socket already serving); a missing template is a
  warning on stderr, the engine keeps running.

### DELTA Acoustics (`acoustics.*`)

DELTA Acoustics is our own reverb / room engine (library `delta-acoustics`, live facade `dacoust_live`). It is linked into the engine
when the engine is built with `-DDELTA_ACOUSTICS_DIR=<checkout>` (CMake option `DELTA_WITH_ACOUSTICS`, default ON when that
directory is given, OFF otherwise). Without it the engine is unchanged and every `acoustics.*` command except `acoustics.status`
fails with `acoustics_unavailable`.

Model: one hall, one mic mix, one mode and one shared late field (tail); each loaded instrument (token) can be a **source** at a
place in the hall. The engine renders every instrument into its own buffer; instruments that are sources are **not** mixed dry,
the library returns the stereo mic mix (direct + early + late) of all of them, which goes to the master. Instruments that are not
sources, and everything when acoustics is disabled, mix dry exactly as before. Zero added latency; the audio thread does not
allocate, lock or wait (the library's `process` is single-threaded in the audio callback). Everything below runs on the socket
thread / the engine's control side, never on the audio thread; building a hall or a source scene takes milliseconds to about a second.

Engine start options: `--acoustics-dir <dir>` (the delta-acoustics checkout; presets are read from `<dir>/presets`; default = the
directory the engine was built with) and `--acoustics-presets <dir>` (presets elsewhere).

- `acoustics.status` -> `{available, enabled, version, libVersion, hall, mix, mode, presetsDir, balance:{direct_db,early_db,late_db,wet_db},
  micsFile, mics:{<name>:{x,y,z,az,el}} (the mic overrides), positions:[stage position names of the current hall],
  sources:[{token, placement, loaded, attached, id?, pendingMove?}], cpuLoad, lastError|null}`. `cpuLoad` is the share of the buffer time spent in the library (smoothed, 0 when disabled).
  `attached` = the source is live in the library; `loaded` = the token's instrument is loaded. `version` is the change counter of the
  `acoustics` event (0 until the first announced change after the engine starts); `libVersion` is the library's version string
  (this was `version` before the counter was added: renamed).
- `acoustics.enable {hall?, mix?, mode?}`: creates the hall and starts routing. Defaults: hall `abbey_road_studio1`, mix = the
  mic file's `decca`, mode `compose` (`"compose"` FDN 16 / order 1, for playing live; `"mix"`; `"render"`, heavy). Values given
  here (or stored earlier) are kept. Already enabled: with parameters it behaves like `acoustics.hall.set`, without it is a no-op.
  Errors: `acoustics_error` (unknown hall / mix, presets not found), `invalid_field`. Reply: the `acoustics.status` body.
- `acoustics.disable`: withdraws the sink and frees the library object (the tail is dropped); everything is dry again. The stored
  placements, hall and balance are kept. Reply: status body.
- `acoustics.hall.set {hall, mix?, mode?, micsFile?}`: switches hall / mix / mode. Enabled: a complete new state is built, then the audio
  thread **cross-fades** old to new over 50 ms (about twice the CPU for 50 ms; the old tail is not cut); on error (`acoustics_error`) the
  old hall keeps running. Disabled: only stored (used at the next enable). `hall` may also be a path ending in `.json`.
  `micsFile` is an **absolute** path of a mic file used instead of the hall's own (`""` = the hall's own; omitted = keep the current
  one while the hall stays the same, drop it on a hall change); a relative path is `invalid_field`. The mic overrides (`acoustics.mic.set`)
  survive a switch only while hall and mic file stay the same; otherwise they are dropped (as the library does). A hand-over the library
  reports as still pending is retried inside the command (every 20 ms, for at most 5 s) instead of failing.
  **Sources are never the reason a switch fails.** Each stored placement is fitted to the new hall (hall file: `event_region` and
  `stage_positions`): a source placed by a named position keeps the name when the new hall has it, otherwise it moves to the new hall's
  *nearest* position (to the old position's coordinates; the hall's default position, the one nearest the middle of the source region,
  if the old coordinates are unknown); a source with coordinates stays when inside the new hall's source region, otherwise its x, y, z are
  **clamped** into the region (`az` kept). The stored placement is replaced by the remapped one, and the reply carries it:
  `remapped:[{token, from:<placement>, to:<placement>, reason}]` (empty array when every source fitted) next to the status body.
  If the library still refuses a source ("outside the hall") every source is put on the default position and the switch is retried once.
  While a switch is built, sources that do not fit are briefly taken out of the library (dry for up to a second) and re-attached at
  their remapped placement.
- `acoustics.mic.list` -> `{hall, mix, micsFile, mics:[{name, x, y, z, az, el, pattern, overridden}]}`: the mics of the current mix (in
  `compose` only the main layer), metres / degrees in hall coordinates, overrides shown. Needs acoustics enabled (`acoustics_error`).
- `acoustics.mic.set {name, x, y, z, az?, el?}`: moves / turns one mic (the pattern is unchanged); `az`, `el` omitted = its current values
  (`el` -90..90). A complete new state is built and cross-faded like a hall switch (up to a second or more with many sources); on error
  the old mic set keeps running. Unknown mic: `invalid_field`. Not enabled: `acoustics_error`. Reply: the `acoustics.mic.list` body.
- `acoustics.mic.reset`: drops all mic overrides (also stored ones when acoustics is disabled). Reply: the `acoustics.mic.list` body
  (`mics:[]` when disabled).
- `acoustics.positions.list` -> `{hall, sourceRegion:{min:{x,y,z}, max:{x,y,z}}|null, positions:[{name, x, y, z, az, el, instrument,
  directivity}]}`: the stage positions of the current hall, read from the hall file (works while disabled).
- `acoustics.scene.save {name}` / `acoustics.scene.load {name}` / `acoustics.scene.list`: named snapshots of the sound of the room: hall,
  mix, mode, micsFile, mic overrides, balance (with wet) and the source placements (not the enabled state). `name`: 1..64 characters of
  `A-Z a-z 0-9 _ -`. Stored as `<stateDir>/acoustics-scenes/<name>.json` (`{"format":"delta-acoustics-scene","version":1,"name","savedAt",
  ...}`, written atomically). Saving over an existing scene never loses it: the old file is first copied to
  `<name>.<YYYYMMDDTHHMMSS>[-N].bak` in the same directory; scenes are never deleted. Save reply: `{name, path, savedAt, overwritten,
  backup|null, sources}`. List reply: `{scenes:[{name, savedAt, hall, mode, sources}]}` (backups are not listed). Load: switches hall (with
  the remapping above) and applies mic overrides, balance and placements; placements the scene does not contain are dropped
  (the instrument plays dry; the scene is a snapshot). Reply: the status body plus `scene`, `remapped`, `removed:[tokens]`,
  `problems:[strings]` (a part that could not be applied; the rest is). Unknown / damaged scene: `acoustics_error`.
- `acoustics.source.set {token, position | x, y, z, az?, el?}`: places the token's instrument in the hall. `position` is a stage
  position name of the current hall (`positions` in the status, e.g. `"cellos"`, which also sets direction and directivity);
  otherwise `x`,`y`,`z` in metres (hall coordinates: x towards the stage end, z up) and `az` degrees (0 = +x, default 0). Exactly one
  form (else `invalid_field`; an unknown position is `invalid_field` too and nothing is stored). The placement is stored per token
  even if the token is not loaded yet or acoustics is disabled; it takes effect when both are true (`attached` in the reply).
  Moving an attached source hands the new scene over with a 50 ms cross-fade; if the library reports the previous hand-off still
  pending (also right after a source was added, or while no audio runs) the reply is still `ok` with `pendingMove:true` and the
  engine retries every 20 ms (newest target wins, up to 10 s; a failure ends up in `lastError`). Reply:
  `{token, placement, attached, pendingMove, enabled, elApplied}`.
  Optional `el` (elevation, degrees, -90..90, default 0) for the `x,y,z` form only (`invalid_field` together with `position`, or out
  of range): stored, persisted (state file, scenes, templates), returned in `placement` and the status. **The elevation is rendered**:
  the engine passes it to the library (`dacoust_live_add_source_ex` / `dacoust_live_move_source_ex`, dacoust_live >= 1.2.0, which the
  engine now requires) and the reply carries `elApplied: true` (also for `el` 0 and for named positions, whose elevation comes from
  the hall file).
  Optional section extent, for both forms (dacoust_live >= 1.4, `dacoust_live_add_source_ext`): `width`, `depth`, `height` (metres, 0..40; all below
  0.5 = a point, bit-identical to a plain source), `widthAxis` (degrees, azimuth from +x towards +y, default 90), `emitters` (0..8, 0 = automatic, one per
  about 1.8 m of extent), `stereoIn` (bool: the left half of the section is fed from the left input of the source, the right half from the right input,
  instead of the (L+R)/2 mono sum). A string section is placed this way (`acoustics.source.set {token, position:"violins_I", width:3.5, depth:2.5,
  stereoIn:true}`). Stored, persisted and returned in `placement` like the rest. Changing the extent of an attached source adds the source again
  (like a named position); moving a coordinate placement with the same extent keeps it. Cost: about `emitters` point sources in Direct and Early.
- `acoustics.source.remove {token}`: the instrument becomes dry again, the placement is forgotten. Reply `{token, removed}`.
- `acoustics.balance.set {direct_db, early_db, late_db, wet_db?}`: gains in dB (-200..60; <= -120 = off) on the direct, early and
  late buses and, optionally, on the whole acoustics output; ramped linearly per block (no zipper noise). Reply: status body.

A source follows its token: unloading the instrument detaches the source, loading it again re-attaches it (within 20 ms); a changed
sample rate (device switch) rebuilds the library object.

Persistence: every change is written to `<stateDir>/acoustics.json` (`{"format":"delta-acoustics-state","version":1,"enabled","hall",
"mix","mode","micsFile","mics":{"<name>":{"x","y","z","az","el"}},"balance":{...},"sources":{"<token>":{"position"}|{"x","y","z","az","el"}}}`), and `delta-engine` reads it at startup, so a
restart restores the hall, the placements, the balance and (if it was enabled) the running state. A damaged file is reported on
stderr and in `lastError`; defaults are used. **Templates** carry the same block: `template.save` writes `"acoustics":{...}` (only
the saved tokens' placements; omitted when acoustics is disabled and no source is placed) and `template.load` applies it after the
instruments are loaded, before the job is `done` (`template.status.acoustics`: `"applied"` or `"failed: <reason>"`; a block that does not
validate makes the template invalid, `template_error`).

CLI: `delta-engine-ctl acoustics status | enable [hall] [mix=M] [mode=X] | disable | hall <hall> [mix=M] [mode=X] | source <token>
<position> | source <token> <x> <y> <z> [az] [el] | remove <token> | balance <direct_db> <early_db> <late_db> [wet_db]
| mic list | mic set <name> <x> <y> <z> [az] [el] | mic reset | positions | scene save <name> | scene load <name> | scene list`
(`hall` also takes `mics=/absolute/mics.json`).

Error codes added: `acoustics_unavailable` (built without the library), `acoustics_error` (the library refused: hall / mix not found,
presets missing).

### Performer (`performer.*`)

Several loaded instruments that play as one musician, with profile-driven technique routing and controller translation;
full description in `docs/PERFORMER.md`. Commands: `performer.define {name, leader?, channel?, default?, parts:[{token, profile|profilePath}], init?}`,
`performer.load {name, path?}`, `performer.remove {name}`, `performer.list`, `performer.describe {name}`, `performer.init {name}`,
`performer.events.schedule {name, events}` (events: `noteOn` with `technique`, `noteOff`, `cc`, `pitchBend`, `technique`, `partGain` (output gain ramp of the instrument parts, see docs/PERFORMER.md), `sound` (audio layer, see Sampler; `offset`, `fade_ms`); reply
`{accepted, routed:[{index, part, technique, path, support, exact, fallback, dropped}], keyswitches, warnings?, errors?}`).
Errors: `invalid_field` (unknown performer, bad definition), `missing_field`, `state_error` (`performer.load`).


### Sampler (`sampler.*`) and the performer audio layer

Built-in instrument `delta.sampler` (`instrument.load` with `format:"internal"`) that plays frozen sounds (audio files) triggered by
MIDI notes, and a `sound` event for `performer.events.schedule` (part `kind:"sampler"`). Commands: `sampler.sound.load {token, id, path,
gain_db?, semitones?, reverse?, start?, end?, attack_ms?, release_ms?}`, `sampler.sound.set`, `sampler.sound.remove {token, id}`,
`sampler.sound.list {token}`. Full description: `docs/SAMPLER.md`. Errors: `not_loaded`, `invalid_field`, `too_many_instruments` (no free
sampler slot).

### Master output (`master.*`)

The last stage of the engine output, after the instruments and DELTA Acoustics have been summed: gain, then the safety limiter, with
meters. Real-time safe (lock-free atomics, no allocation, no locks). The meter and clip counter work with or without acoustics.

- `master.gain.set {db}`: master gain, `db` a number in -100..+24, or `null` / `"-inf"` for silence. Smoothed linearly across each
  audio block (no zipper noise). Default 0 dB. Reply: the `engine.status.master` body.
- `master.limiter.set {enabled, ceilingDb?}`: safety limiter, **on by default**, ceiling default **-0.3 dBFS** (range -24..0; omitted
  = keep). Reply: the `engine.status.master` body.
- `master.meter {reset?}`: `{channels, peakDb[], rmsDb[], clipCount, limiterGrMaxDb}`. Levels are dBFS of the master output (after
  the limiter), per channel, floored at -150, covering everything since the last `reset:true` (peak = hold, RMS over the whole
  interval). `clipCount` = samples (counted per channel) above 0 dBFS after the gain and **before** the limiter, cumulative since the
  last reset. `limiterGrMaxDb` = largest limiter gain reduction (dB, >= 0) since the last reset. `reset:true` returns the
  values and starts a new interval (zeroes all of them). `engine.status` reads the same accumulators without resetting.
- Topic `meter`: about 10 Hz `{"event":"meter","channels":2,"peakDb":[..],"rmsDb":[..],"clipCount":N,"limiterGrMaxDb":x}` with the peak /
  RMS / gain reduction **of the last ~100 ms** (its own window; independent of `master.meter` resets), `clipCount` cumulative.
- Limiter: **zero latency** (`latencySamples` = 0 in `engine.status.master.limiter`; nothing is added to live playing). Without
  lookahead it is a peak limiter with instant attack and a 50 ms exponential release, linked across channels: the gain drops at once to
  `ceiling / |peak|` of the current sample, so the output never exceeds the ceiling. It is a safety net: a signal far above the
  ceiling is audibly distorted by the instant gain change; mix to leave headroom. Non-finite samples are replaced by silence while
  it is on. Disabled: nothing is limited or clamped (the clip counter still counts).
- Persistence: every change is written to `<stateDir>/master.json` (`{"format":"delta-engine-master-state","version":1,"gainDb",
  "limiter":{"enabled","ceilingDb"}}`) and restored at start. Templates carry the same block: `template.save` writes `"master":{gainDb,
  limiter}`, `template.load` applies it before the job is `done` (`template.status.master`: `"applied"` or `"failed: <reason>"`; an
  invalid block makes the template invalid, `template_error`). Templates saved before this have no block and leave the master unchanged.

CLI: `delta-engine-ctl master gain <db|-inf> | meter [--reset] | limiter on|off [ceilingDb]`.

### `engine.shutdown`

Replies `{"shuttingDown":true}`, then closes windows, unloads instruments, removes the socket file and exits.


### `instrument.cc.drop.set`: one writer of CC90-93 (Timbral Shaping)

Request: `{"cmd":"instrument.cc.drop.set","token":"...","controllers":[90,91,92,93]}`. Sets the part's controller drop list
(replaces it; `[]` clears it). A `cc` event for that part whose controller is in the list is accepted and silently dropped
(counted), unless it carries `"source":"timbre"` (only `cc` events accept this field; the one writer is the timbre resolver in
delta-midi, docs/TIMBRAL_SHAPING.md). Applies to every path, including Performer composer CCs and init. The list is cleared
when the slot is unloaded. A performer part whose profile says `expression.timbre.owner = "composer"` gets `[90,91,92,93]`
automatically when the performer syncs. Result: `{"token","controllers":[...],"dropped":<total dropped since start>}`.

### `instrument.trim.set`: output trim of one instrument

Request: `{"cmd":"instrument.trim.set","token":"...","db":-2.5}` (`db` -24..24, 0 = unity; up to +24 since 2026-12-15 for texture libraries seated in the hall). The audio thread ramps the instrument's
output gain linearly across each block to the target, so there are no clicks; it runs before mix groups and acoustics routing and
needs no allocation. A new load starts at 0 dB. Used by the timbre resolver to compensate the level change of CC91.
Result: `{"token","db"}`.

### `instrument.output.set`: output pair and stereo width of one instrument

Request: `{"cmd":"instrument.output.set","token":"...","pair":2,"width":0.65}`; `pair` (1..16) and `width` (0..2) are both optional, at least one
is required. `pair` selects which stereo output of the plugin feeds the mix, the mix group and the acoustics source: 1 = main output
(default), 2.. = the plugin's auxiliary output pairs (Kontakt `st.2`, `st.3`, ...). Auxiliary pairs exist only when the engine runs with
`--aux-outputs`; without them (or when the plugin has no such pair) the main output is used, which the result says (`active`). `width` is
the stereo width of the selected output: mid/side with side x `width` (1 = unchanged, 0 = mono). Both are applied on the audio thread
after trim and gain; the instrument also counts the selected pair when it decides whether it may sleep. A new load starts at pair 1,
width 1 (`performer.init` re-applies a part's `output_pair` / `width`). Result: `{"token","pair","width","active"}`.
