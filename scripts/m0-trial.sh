#!/usr/bin/env bash
# M0 manual trial: runs the ctl sequence against a RUNNING engine for one plugin and prints measurements.
#
#   scripts/m0-trial.sh <plugin-path-or-AU-identifier> [options]
#     --format VST3|AudioUnit   default: VST3 (AudioUnit if the path does not end in .vst3)
#     --token  TOKEN            default: M0_Trial
#     --note   N                MIDI note for the audible test, default 48 (C2, cello range)
#     --socket PATH             default: $DELTA_ENGINE_SOCKET or the platform default
#     --no-gui                  skip the show/hide steps
#
# For Kontakt (library loaded once inside the plugin window, then restored from state) use scripts/m0-cello.sh.
# Start the engine first, e.g.  build/delta-engine_artefacts/Release/delta-engine --buffer-size 128
# (plugins.describe / instrument.load use the out-of-process scanner delta-engine-scan, found next to the engine executable.)
# Requires python3 (ships with the Xcode command line tools).
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(dirname "$here")"
ctl="${DELTA_ENGINE_CTL:-}"
if [[ -z "$ctl" ]]; then
  for c in "$root/build/delta-engine-ctl_artefacts/Release/delta-engine-ctl" \
           "$root/build/delta-engine-ctl_artefacts/delta-engine-ctl" "$(command -v delta-engine-ctl || true)"; do
    [[ -n "$c" && -x "$c" ]] && { ctl="$c"; break; }
  done
fi
[[ -x "${ctl:-}" ]] || { echo "delta-engine-ctl not found; build first or set DELTA_ENGINE_CTL" >&2; exit 2; }

plugin="" fmt="" token="M0_Trial" note=48 gui=1 socket="${DELTA_ENGINE_SOCKET:-}"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --format) fmt="$2"; shift 2 ;;
    --token) token="$2"; shift 2 ;;
    --note) note="$2"; shift 2 ;;
    --socket) socket="$2"; shift 2 ;;
    --no-gui) gui=0; shift ;;
    -h|--help) sed -n '2,12p' "$0"; exit 0 ;;
    *) plugin="$1"; shift ;;
  esac
done
[[ -n "$plugin" ]] || { echo "usage: $0 <plugin-path> [options]" >&2; exit 64; }
[[ -n "$fmt" ]] || { [[ "$plugin" == *.vst3 ]] && fmt=VST3 || fmt=AudioUnit; }

if [[ -z "$socket" ]]; then
  if [[ "$(uname)" == "Darwin" ]]; then socket="$HOME/Library/Application Support/DELTA/engine/engine.sock"
  else socket="${XDG_RUNTIME_DIR:-/tmp}/delta-engine.sock"; fi
fi
export DELTA_ENGINE_SOCKET="$socket"

send() { "$ctl" "$1"; }
jget() { python3 -c 'import json,sys; d=json.load(sys.stdin)
for k in sys.argv[1].split("."): d=d[int(k)] if k.isdigit() else d[k]
print(d)' "$1"; }
section() { printf '\n== %s\n' "$*"; }

section "1. engine status"
send '{"id":1,"cmd":"engine.status"}' | python3 -m json.tool
dev_sr=$(send '{"id":1,"cmd":"engine.status"}' | jget sampleRate)

section "2. describe ($plugin) - this one file only, no scan"
send "{\"id\":2,\"cmd\":\"plugins.describe\",\"format\":\"$fmt\",\"fileOrIdentifier\":\"$plugin\"}" | python3 -c '
import json,sys
r=json.load(sys.stdin)
for p in r.get("plugins",[]): print("  %-10s %-32s %s" % (p["format"],p["name"],p["manufacturer"]))'

plugin_json="{\"format\":\"$fmt\",\"fileOrIdentifier\":\"$plugin\"}"

section "3. load time (3 cold/warm load+unload cycles, then keep loaded)"
for i in 1 2 3; do
  r=$(send "{\"id\":3,\"cmd\":\"instrument.load\",\"token\":\"$token\",\"plugin\":$plugin_json}") || { echo "$r"; exit 1; }
  echo "  load #$i: $(echo "$r" | jget loadMs) ms"
  if [[ $i -lt 3 ]]; then send "{\"id\":3,\"cmd\":\"instrument.unload\",\"token\":\"$token\"}" >/dev/null; fi
done
echo "  loaded plugin: $(send '{"id":3,"cmd":"instrument.list"}' | jget instruments.0.plugin.name)"

if [[ $gui -eq 1 ]]; then
  section "4. window behaviour (watch the screen)"
  echo "  show onTop=true: the window should stay above other apps when you click elsewhere"
  send "{\"id\":4,\"cmd\":\"instrument.show\",\"token\":\"$token\",\"onTop\":true,\"x\":80,\"y\":80}"
  read -r -p "  press Enter to continue (try clicking another app first)... " _
  echo "  show onTop=false:"
  send "{\"id\":4,\"cmd\":\"instrument.show\",\"token\":\"$token\",\"onTop\":false}"
  read -r -p "  press Enter to continue (click another app: window may now go behind)... " _
  send "{\"id\":4,\"cmd\":\"instrument.hide\",\"token\":\"$token\"}"
fi

section "5. audible test: three notes (note $note, +7, +12), 800 ms each"
for n in "$note" $((note + 7)) $((note + 12)); do
  "$ctl" play "$token" "$n" 100 800 | jget accepted | sed 's/^/  accepted events: /'
  sleep 1.2
done

section "6. latency figures and anchor consistency"
python3 "$here/m0_measure.py" "$socket" latency

section "7. CPU: 10 simultaneous notes for 10 s"
python3 "$here/m0_measure.py" "$socket" cpu "$token" 10

section "8. state round trip"
a=$(send "{\"id\":8,\"cmd\":\"instrument.state.save\",\"token\":\"$token\"}")
echo "  save #1: sha256 $(echo "$a" | jget sha256)  ($(echo "$a" | jget bytes) bytes)"
echo "           file $(echo "$a" | jget path)"
b=$(send "{\"id\":8,\"cmd\":\"instrument.state.save\",\"token\":\"$token\"}")
echo "  save #2: sha256 $(echo "$b" | jget sha256)  previous kept as: $(echo "$b" | jget previousBackup)"
send "{\"id\":8,\"cmd\":\"instrument.unload\",\"token\":\"$token\"}" >/dev/null
r=$(send "{\"id\":8,\"cmd\":\"instrument.state.restore\",\"token\":\"$token\"}")
echo "  restore (plugin was unloaded, so it is loaded again): loadMs=$(echo "$r" | jget loadMs)"
echo "           read-back sha256 $(echo "$r" | jget sha256)"
echo "           saved sha256     $(echo "$r" | jget savedSha256)   identicalBytes=$(echo "$r" | jget identicalBytes) (informational; not byte-stable for e.g. Kontakt)"
"$ctl" play "$token" "$note" 100 800 >/dev/null; sleep 1.2
echo "  (the restored instrument just played a note: check it sounds like the saved patch)"

section "9. final status, unload"
send '{"id":9,"cmd":"engine.status"}' | python3 -m json.tool
send "{\"id\":9,\"cmd\":\"instrument.unload\",\"token\":\"$token\"}"
echo; echo "done. Record the numbers above in docs/M0_TRIAL.md section 'Results'."
