#!/usr/bin/env python3
"""Plays one note per technique through a performer and reports, per part, the dry output level of every note.

usage: performer_probe.py <socket> <performer> [technique ...]      (needs numpy; engine must be rendering)
The probe note is 72, or the environment variable PROBE_NOTE (e.g. 48 for the double bass).
It captures the dry output of every part of the performer (capture.start with tokens) into a new directory, schedules
the notes on the engine clock through performer.events.schedule, and prints the RMS (dBFS) of each part in four
windows per note (0-0.25 s, 0.25-0.75 s, 0.75-1.25 s after note-on, 0.3 s after note-off). A part that holds the
technique shows signal; the others stay silent. This is a measurement script, not a test.
"""
import json, os, socket, struct, sys, time
import numpy as np
NOTE = int(os.environ.get("PROBE_NOTE", "72"))

sock_path, name = sys.argv[1], sys.argv[2]
techs = sys.argv[3:] or ["Ord", "Stac", "Flz", "KeyC", "cresc", "sfz"]

s = socket.socket(socket.AF_UNIX); s.connect(sock_path); s.settimeout(120); buf = b""
def call(obj):
    global buf
    s.sendall((json.dumps(obj) + "\n").encode())
    while b"\n" not in buf:
        buf += s.recv(1 << 20)
    line, buf = buf.split(b"\n", 1)
    r = json.loads(line)
    if not r.get("ok"):
        raise SystemExit(f"{obj['cmd']}: {r}")
    return r

d = call({"cmd": "performer.describe", "name": name})
tokens = [p["token"] for p in d["parts"]]
sr = call({"cmd": "engine.status"})["sampleRate"]
out = f"/tmp/performer-probe-{int(time.time())}"
cap = call({"cmd": "capture.start", "path": out, "tokens": tokens, "master": True})
start = cap["startPosition"]
now = call({"cmd": "engine.status"})["anchor"]["position"]
t0 = now + int(1.0 * sr)
events = [{"at": "now", "type": "cc", "controller": 11, "value": 100}]
span = int(2.5 * sr)
for i, t in enumerate(techs):
    on = t0 + i * span
    events += [{"at": on, "type": "noteOn", "note": NOTE, "velocity": 100, "technique": t},
               {"at": on + int(1.25 * sr), "type": "noteOff", "note": NOTE}]
r = call({"cmd": "performer.events.schedule", "name": name, "events": events})
for x in r["routed"]:
    print("route", x["index"], x["path"], "->", x["part"], "exact" if x["exact"] else "FALLBACK" if x["fallback"] else "partial", x["dropped"])
for w in r.get("warnings", []): print("warning:", w)
for e in r.get("errors", []): print("ERROR:", e)
time.sleep((t0 + len(techs) * span - now) / sr + 1.5)
stop = call({"cmd": "capture.stop"})
print("dropped frames:", stop["droppedFrames"])

def rd(path):
    raw = open(path, "rb").read()
    i = raw.find(b"data"); n = struct.unpack("<I", raw[i + 4:i + 8])[0]
    return np.frombuffer(raw[i + 8:i + 8 + n], dtype="<f4").reshape(-1, 2)
def db(x): return round(20 * np.log10(max(float(np.sqrt(np.mean(x ** 2))) if len(x) else 0, 1e-9)), 1)
wins = [(0, .25), (.25, .75), (.75, 1.25), (1.25, 1.55)]
print("\nRMS dBFS per window after note-on (A 0-.25  B .25-.75  C .75-1.25  D release .3 s)")
print("%-8s" % "tech" + "".join("%-26s" % t for t in tokens + ["master"]))
wav = {t: rd(os.path.join(out, t + ".wav")) for t in tokens + ["master"]}
tokens = tokens + ["master"]
for i, t in enumerate(techs):
    on = t0 + i * span - start
    row = "%-8s" % t
    for tok in tokens:
        a = wav[tok]
        row += "%-26s" % " ".join("%6.1f" % db(a[on + int(x * sr):on + int(y * sr)]) for x, y in wins)
    print(row)
print("files:", out)
