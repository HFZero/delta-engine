#!/usr/bin/env python3
"""Load measurement on a running engine: adds copies of loaded instruments (state file copied under a new token), each
placed as its own acoustics source and playing a sustained 3-note chord with re-triggers, and reports per step the
engine cpuLoad (audio callback time / buffer time), acoustics share, callback overruns, RAM.

usage: load_scale.py <socket> <stateDir> <enginePid> <steps> [types...]
  types default: SM_Vc_Solo V_Hn_1 STE_Pno_1 V_Fl_1  (one copy of each per step)
Master gain is set to -inf during the run and restored. All added tokens are unloaded at the end. Stops early when the
callback overruns grow or cpuLoad stays above 0.85.
"""
import json, os, shutil, socket, subprocess, sys, time, statistics

sock_path, state_dir, pid, steps = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
types = sys.argv[5:] or ["SM_Vc_Solo", "V_Hn_1", "STE_Pno_1", "V_Fl_1"]
chords = {"SM_Vc_Solo": [48, 52, 55], "V_Hn_1": [48, 52, 55], "STE_Pno_1": [60, 64, 67], "V_Fl_1": [72, 76, 79]}
positions = ["cellos", "horn_1", "concertmaster", "flute", "violas", "oboe", "clarinet", "bassoon", "trumpet", "harp", "choir", "organ", "horns", "violins_I", "violins_II", "woodwinds"]
s = socket.socket(socket.AF_UNIX); s.connect(sock_path); s.settimeout(600); buf = b""
def call(**o):
    global buf
    s.sendall((json.dumps(o) + "\n").encode())
    while b"\n" not in buf:
        buf += s.recv(1 << 22)
    line, buf = buf.split(b"\n", 1)
    return json.loads(line)
def ok(**o):
    r = call(**o)
    if not r.get("ok"): raise RuntimeError(f"{o.get('cmd')}: {r.get('error')}")
    return r
def footprint():
    out = subprocess.run(["footprint", "-p", pid], capture_output=True, text=True).stdout
    for l in out.splitlines():
        if l.strip().startswith("phys_footprint:"):
            v = l.split()[1:3]; return float(v[0]) * (1024 if v[1] == "GB" else 1)
    return -1.0

st = ok(cmd="engine.status")
gain0 = st["master"]["gainDb"]
print(f"engine: buffer {st['blockSize']} @ {st['sampleRate']:.0f} Hz, device {st['deviceName']}; already loaded {len(st['tokens'])}; acoustics sources {st['acoustics']['sources']}")
ok(cmd="master.gain.set", db="-inf")
added, rows, n_src = [], [], 0
def play(tokens, seconds):
    now = ok(cmd="engine.status")["anchor"]["position"]
    sr = st["sampleRate"]
    for idx, t in enumerate(tokens):
        base = t.split("_c")[0] if t not in chords else t
        ch = chords[base]
        ev = [{"at": "now", "type": "cc", "channel": 1, "controller": 11, "value": 70}]
        for k in range(int(seconds / 2) + 1):
            on = now + int((0.3 + 2 * k + (idx % 15) * 0.13) * sr) # onsets staggered: real parts do not all start on one sample
            for n in ch:
                ev.append({"at": on, "type": "noteOn", "channel": 1, "note": n, "velocity": 60})
                ev.append({"at": on + int(1.8 * sr), "type": "noteOff", "channel": 1, "note": n})
        ok(cmd="events.schedule", token=t, events=ev)
def measure(tokens, label):
    play(tokens, 26)
    time.sleep(6)
    c0 = ok(cmd="engine.status")["counters"]["callbackOverruns"]
    cpu, ac = [], []
    t_end = time.time() + 16
    while time.time() < t_end:
        d = ok(cmd="engine.status"); cpu.append(d["cpuLoad"]); ac.append(d["acoustics"]["cpuLoad"]); time.sleep(0.25)
    c1 = ok(cmd="engine.status")["counters"]["callbackOverruns"]
    row = dict(label=label, instruments=len(tokens), sources=ok(cmd="engine.status")["acoustics"]["sources"], cpu_mean=round(statistics.mean(cpu), 3), cpu_max=round(max(cpu), 3),
               acoustics_mean=round(statistics.mean(ac), 3), overruns=c1 - c0, ram_mb=round(footprint()))
    print(json.dumps(row)); rows.append(row); return row
try:
    base = [t for t in ["SM_Vc_Solo", "V_Hn_1", "STE_Pno_1", "V_Fl_1"] if t in st["tokens"]]
    if os.environ.get("SOLO") == "1":
        for t in base:
            measure([t], f"only {t} playing")
        measure([], "nothing playing (idle instruments loaded)")
    measure(base, "baseline (existing 4 playing)")
    for k in range(1, steps + 1):
        for t in types:
            new = f"{t}_c{k}"
            src = json.load(open(os.path.join(state_dir, t + ".state.json"))); src["token"] = new
            json.dump(src, open(os.path.join(state_dir, new + ".state.json"), "w"))
            ok(cmd="instrument.state.restore", token=new)
            added.append(new)
            ok(cmd="acoustics.source.set", token=new, position=positions[n_src % len(positions)]); n_src += 1
        time.sleep(8)
        r = measure(base + added, f"+{k * len(types)} copies")
        if r["overruns"] > 20 or r["cpu_mean"] > 0.85:
            print("stopping: limit reached"); break
finally:
    for t in added:
        try: ok(cmd="instrument.unload", token=t)
        except Exception as e: print("unload", t, e)
        p = os.path.join(state_dir, t + ".state.json")
        if os.path.exists(p): os.remove(p)
    ok(cmd="master.gain.set", db=gain0)
    time.sleep(3)
    print("restored master", gain0, "dB; after cleanup RAM MB", round(footprint()))
json.dump(rows, open("/tmp/load_scale_result.json", "w"), indent=1)
