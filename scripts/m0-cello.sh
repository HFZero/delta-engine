#!/usr/bin/env bash
# M0 cello workflow (Kontakt): set up once, then measure the "restore without clicks" path.
#
#   scripts/m0-cello.sh <token> [options]
#     --vst3 PATH        Kontakt VST3 bundle (needed only the first time, i.e. when no state exists yet).
#                        Default: $KONTAKT_VST3 or /Library/Audio/Plug-Ins/VST3/Kontakt.vst3
#     --engine PATH      engine binary (default: found under build/)
#     --engine-args STR  default: "--buffer-size 128"
#     --socket PATH      default: $DELTA_ENGINE_SOCKET or the platform default
#     --note N           first note of the phrase, default 48 (C2)
#
# 1. If <token> has a saved state: nothing to set up, the state is restored (no clicks in Kontakt).
#    Otherwise: Kontakt is loaded from --vst3, its window is shown, and YOU load the cello library
#    (.nki) inside the Kontakt window, then press Enter here; the state is saved under <token>.
# 2. Measurement: the engine is restarted, the state restored and timed, a short phrase is played at
#    velocity 60, and CPU and process RSS are reported.
#
# Kontakt libraries are never loaded by the engine itself; they live in the saved plugin state.
# Requires python3. Start nothing by hand: the script starts the engine when none is running.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(dirname "$here")"
token="" vst3="${KONTAKT_VST3:-/Library/Audio/Plug-Ins/VST3/Kontakt.vst3}" engine_bin="" engine_args="--buffer-size 128"
socket="${DELTA_ENGINE_SOCKET:-}" note=48
while [[ $# -gt 0 ]]; do
  case "$1" in
    --vst3) vst3="$2"; shift 2 ;;
    --engine) engine_bin="$2"; shift 2 ;;
    --engine-args) engine_args="$2"; shift 2 ;;
    --socket) socket="$2"; shift 2 ;;
    --note) note="$2"; shift 2 ;;
    -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
    *) token="$1"; shift ;;
  esac
done
[[ -n "$token" ]] || { echo "usage: $0 <token> [options]" >&2; exit 64; }
[[ "$token" =~ ^[A-Za-z0-9_]{1,64}$ ]] || { echo "token must match [A-Za-z0-9_]{1,64}" >&2; exit 64; }

find_exe() { for c in "$@"; do [[ -n "$c" && -x "$c" ]] && { echo "$c"; return 0; }; done; return 1; }
ctl="${DELTA_ENGINE_CTL:-$(find_exe "$root/build/delta-engine-ctl_artefacts/Release/delta-engine-ctl" \
        "$root/build/delta-engine-ctl_artefacts/delta-engine-ctl" "$(command -v delta-engine-ctl || true)")}" \
  || { echo "delta-engine-ctl not found; build first or set DELTA_ENGINE_CTL" >&2; exit 2; }
[[ -n "$engine_bin" ]] || engine_bin="$(find_exe \
  "$root/build/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine" \
  "$root/build/delta-engine_artefacts/Release/delta-engine" "$root/build/delta-engine_artefacts/delta-engine")" \
  || { echo "delta-engine not found; build first or pass --engine" >&2; exit 2; }

if [[ -z "$socket" ]]; then
  if [[ "$(uname)" == "Darwin" ]]; then socket="$HOME/Library/Application Support/DELTA/engine/engine.sock"
  else socket="${XDG_RUNTIME_DIR:-/tmp}/delta-engine.sock"; fi
fi
export DELTA_ENGINE_SOCKET="$socket"

send() { "$ctl" "$1"; }
jget() { python3 -c 'import json,sys; d=json.load(sys.stdin)
for k in sys.argv[1].split("."): d=d[int(k)] if k.isdigit() else d[k]
print(d)' "$1"; }
ok() { python3 -c 'import json,sys; sys.exit(0 if json.load(sys.stdin).get("ok") else 1)'; }
section() { printf '\n== %s\n' "$*"; }
now_ms() { python3 -c 'import time; print(int(time.monotonic()*1000))'; }

engine_up() { "$ctl" '{"id":0,"cmd":"engine.status"}' >/dev/null 2>&1; }
engine_pid=""
start_engine() {
  # shellcheck disable=SC2086
  "$engine_bin" --socket "$socket" $engine_args >/tmp/delta-engine-m0-cello.log 2>&1 &
  engine_pid=$!
  for _ in $(seq 1 100); do engine_up && return 0; sleep 0.1; done
  echo "engine did not come up; see /tmp/delta-engine-m0-cello.log" >&2; exit 1
}

section "1. engine"
if engine_up; then echo "  engine already running"; else start_engine; echo "  started engine (pid $engine_pid)"; fi

section "2. state for token $token"
r=$(send "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$token\"}" || true)
if echo "$r" | ok 2>/dev/null; then
  echo "  state exists: restored with no clicks (loadMs=$(echo "$r" | jget loadMs), loaded=$(echo "$r" | jget loaded))"
elif [[ "$r" == *"no saved state"* ]]; then
  echo "  no saved state yet: one-time setup"
  [[ -e "$vst3" ]] || { echo "Kontakt VST3 not found at '$vst3' (use --vst3)" >&2; exit 1; }
  d=$(send "{\"id\":2,\"cmd\":\"plugins.describe\",\"format\":\"VST3\",\"fileOrIdentifier\":\"$vst3\"}")
  echo "  plugin: $(echo "$d" | jget plugins.0.name) / $(echo "$d" | jget plugins.0.manufacturer)"
  l=$(send "{\"id\":2,\"cmd\":\"instrument.load\",\"token\":\"$token\",\"plugin\":{\"format\":\"VST3\",\"fileOrIdentifier\":\"$vst3\"}}")
  echo "$l" | ok || { echo "load failed: $l" >&2; exit 1; }
  echo "  loaded Kontakt in $(echo "$l" | jget loadMs) ms"
  send "{\"id\":2,\"cmd\":\"instrument.show\",\"token\":\"$token\",\"onTop\":true,\"x\":80,\"y\":80}" >/dev/null
  echo "  >>> In the Kontakt window: load the cello library (.nki) now, set it up the way you want it."
  read -r -p "  >>> Press Enter when the cello is loaded and playable... " _
  send "{\"id\":2,\"cmd\":\"instrument.state.save\",\"token\":\"$token\"}" | python3 -c '
import json,sys
r=json.load(sys.stdin)
if not r.get("ok"): sys.exit("save failed: %s" % r)
print("  state saved: %s (%d bytes, sha256 %s)" % (r["path"], r["bytes"], r["sha256"][:16]))'
else
  echo "  restore failed: $r" >&2; exit 1
fi

section "3. restart the engine and time the restore"
send "{\"id\":3,\"cmd\":\"instrument.unload\",\"token\":\"$token\"}" >/dev/null 2>&1 || true
send '{"id":3,"cmd":"engine.shutdown"}' >/dev/null 2>&1 || true
for _ in $(seq 1 100); do engine_up || break; sleep 0.1; done
engine_up && { echo "engine did not shut down" >&2; exit 1; }
[[ -z "$engine_pid" ]] || wait "$engine_pid" 2>/dev/null || true
start_engine
echo "  engine restarted (pid $engine_pid)"
t0=$(now_ms)
r=$(send "{\"id\":3,\"cmd\":\"instrument.state.restore\",\"token\":\"$token\"}")
t1=$(now_ms)
echo "$r" | ok || { echo "restore failed: $r" >&2; exit 1; }
echo "  restore from state: wall clock $((t1 - t0)) ms, engine-reported loadMs $(echo "$r" | jget loadMs) ms"
echo "  (identicalBytes=$(echo "$r" | jget identicalBytes): informational only, Kontakt state is not byte-stable;"
echo "   what matters is that it reloaded and sounds right)"

section "4. phrase at velocity 60 (C minor line from note $note)"
python3 - "$ctl" "$socket" "$token" "$note" "$engine_pid" <<'PY'
import json, os, socket as S, statistics, subprocess, sys, threading, time
ctl, sock, token, note, pid = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5]
env = dict(os.environ, DELTA_ENGINE_SOCKET=sock)
def status():
    c = S.socket(S.AF_UNIX, S.SOCK_STREAM); c.connect(sock)
    c.sendall(b'{"id":1,"cmd":"engine.status"}\n')
    buf = b""
    while not buf.endswith(b"\n"): buf += c.recv(65536)
    c.close(); return json.loads(buf)
def rss_mb():
    out = subprocess.run(["ps", "-o", "rss=", "-p", pid], capture_output=True, text=True).stdout.strip()
    return int(out) / 1024 if out else float("nan")
cpu, rss, stop = [], [], threading.Event()
def poll():
    while not stop.is_set():
        cpu.append(status()["cpuLoad"] * 100); rss.append(rss_mb()); time.sleep(0.1)
rss_before = rss_mb()
t = threading.Thread(target=poll); t.start()
for n, ms in [(0, 700), (3, 700), (7, 700), (5, 700), (3, 700), (0, 1400)]:
    subprocess.run([ctl, "play", token, str(note + n), "60", str(ms)], env=env, capture_output=True)
    time.sleep(ms / 1000.0 + 0.05)
time.sleep(1.0)  # tail
stop.set(); t.join()
st = status()
print("  engine cpuLoad during phrase: median %.1f%%  max %.1f%%  (audio-callback share; >100%% = dropouts)"
      % (statistics.median(cpu), max(cpu)))
print("  engine process RSS: before phrase %.0f MB, after %.0f MB, peak %.0f MB" % (rss_before, rss[-1], max(rss)))
c = st["counters"]
print("  counters: fifoOverflow=%d pendingOverflow=%d lateEvents=%d" % (c["fifoOverflow"], c["pendingOverflow"], c["lateEvents"]))
PY

section "5. done"
echo "  The engine (pid $engine_pid) is still running with '$token' loaded. Stop it with:"
echo "    $ctl '{\"id\":9,\"cmd\":\"engine.shutdown\"}'"
echo "  Record the numbers in docs/M0_TRIAL.md, section 'Results'."
