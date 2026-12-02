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
| `too_many_instruments` | all 64 instrument slots are in use |
| `queue_full` | event FIFO overflow, see `events.schedule` |
| `state_error` | state file missing, unreadable, or failing its checksum |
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
| `cpuLoad` | number | audio callback time / available time, smoothed (0..1+) |
| `anchor` | `{host_ns, position, sample_rate, speed}` | see Time model |
| `hostNowNs` | int | now, on the anchor clock |
| `tokens` | string[] | loaded instrument tokens |
| `counters` | object | `fifoOverflow`, `pendingOverflow`, `staleEvents`, `lateEvents` (cumulative) |

### `plugins.scan`

Request: `{"cmd":"plugins.scan","formats":["VST3"],"paths":["/Library/Audio/Plug-Ins/VST3", "/path/to/X.vst3"]}`

- `formats` (optional, default `["VST3"]`): which plugin formats to scan, from `VST3`, `AudioUnit` (alias `AU`).
  **AudioUnit is scanned only when it is listed explicitly.** A format that is not listed is never touched.
- `paths` (optional): plugin files/bundles or folders. When given, **only** those paths are scanned (an empty
  array scans nothing). When omitted, each requested format's standard system locations are scanned. For
  `AudioUnit` with `paths`, a path may be an identifier (`AudioUnit:Synths/aumu,...`), a `.component` bundle, or a
  folder searched for `.component` bundles; JUCE's own AU search is never used in that case because it enumerates
  every system AU regardless of the folder.
- To learn about one known plugin file use `plugins.describe` (below); to use it use `instrument.load`
  directly. A full scan is not a prerequisite for either.

Result: `{"plugins":[{"format","name","manufacturer","fileOrIdentifier","uid"}, ...]}`. The built-in
`delta.test.sine` (format `internal`) is always listed. Formats: `VST3`, `AudioUnit` (macOS), `internal`.

Scanning loads each candidate **in the engine process**: a crashing plugin takes the engine down, and an
AudioUnit scan can take minutes and gigabytes (measured on a Mac: 163 s, 61 MB to 3.1 GB). Out-of-process
scanning (a scanner subprocess with a timeout and a crash blacklist) is planned for milestone M7. Until then,
prefer `plugins.describe` / `instrument.load` with explicit paths. The scan runs on the engine's message thread
and blocks other message-thread commands while it runs.

### `plugins.describe`

Request: `{"cmd":"plugins.describe","format":"VST3","fileOrIdentifier":"/Library/Audio/Plug-Ins/VST3/Kontakt 8.vst3"}`

Returns `{"plugins":[{format,name,manufacturer,fileOrIdentifier,uid}, ...]}` for exactly that one file/bundle/identifier
(more than one entry only if the file is a multi-plugin shell). Nothing else is scanned. Fails with `load_failed`
if nothing is found there. `format` accepts `VST3`, `AudioUnit` (`AU`), `internal`.

### `instrument.load`

Request: `{"cmd":"instrument.load","token":"V_Vc1","plugin":{"fileOrIdentifier":"...","format":"VST3","name":"optional"}}`

`format` accepts `VST3`, `AudioUnit` (alias `AU`), `internal`. The plugin is located directly from
`fileOrIdentifier` (e.g. a `.vst3` bundle path); no prior `plugins.scan` is needed. `name` selects one plugin when the
file contains several. Result: `{"token","loadMs","plugin":{format,fileOrIdentifier,name,manufacturer,uid}}`.
`loadMs` covers locate + instantiate + prepare + publish to the audio graph. The instrument is created and
prepared on the message thread and only then published to the audio thread.

### `instrument.unload`, `instrument.list`

`{"cmd":"instrument.unload","token":"..."}` closes the editor window, unpublishes the instrument, waits (on the
message thread) until the audio callback cannot be using it, then destroys it. Events still queued for it are
discarded (`counters.staleEvents`). `instrument.list` → `{"instruments":[{token, plugin, onTop, loadedAt}]}`.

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

`{"cmd":"instrument.state.restore","token":"..."}` reads `<token>.state.json` (checksum verified, else
`state_error`), loads the described plugin if the token is not loaded, applies the state, then reads the
state back from the plugin. Result: `{"token","sha256" (of the read-back state),"savedSha256","identicalBytes","loaded" (true if
this call loaded it),"loadMs","savedAt"}`. `identicalBytes` is `sha256 == savedSha256`. It is **informational, not a
pass/fail check**: some plugins (Kontakt, for one) are not byte-stable, their state blob changes between saves and
across set/get even when the sound is identical. The meaningful check is that the plugin reloads without error and
sounds right. The file's own checksum (corruption check) is verified separately and is always strict. Any `window`
placement in the file is applied to the token.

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
- `type`: `noteOn` (`note` 0-127, `velocity` 0-127, default 100), `noteOff` (`note`, `velocity` default 0),
  `cc` (`controller` 0-127, `value` 0-127), `pitchBend` (`value` 0-16383, 8192 = centre).
- `channel` 1-16.
- Validation is all-or-nothing: if any event is invalid nothing is queued and the error names `events[i]`.
- The event is placed at sample offset `at - blockStart` inside the block it falls into. Events with the same
  `at` are applied in arrival order. Events with `at` already in the past are **still played**, at the start of the
  next block; their result carries `lateBySamples` (= position at receipt − `at`).
- Result: `{"accepted": N, "results":[{"accepted":true,"lateBySamples"?:n} | {"accepted":false,"error":"queue_full"}]}`.
  The socket → audio FIFO has a fixed capacity (8192 events). If it overflows mid-call, the remaining events are
  rejected with `queue_full` per event; if none fit, the whole reply is the `queue_full` error. Separately, the
  audio thread's pending (not-yet-due) buffer has a fixed capacity of 8192; when it overflows, new events are dropped
  and counted in `counters.pendingOverflow` (visible in `engine.status`, not in the reply, since the drop happens later on the audio thread).

### `engine.shutdown`

Replies `{"shuttingDown":true}`, then closes windows, unloads instruments, removes the socket file and exits.
