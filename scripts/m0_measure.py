#!/usr/bin/env python3
"""Measurement helpers for scripts/m0-trial.sh. Talks to the engine socket directly (one
persistent connection) so timings are not dominated by process start-up of delta-engine-ctl.

  m0_measure.py <socket> latency
  m0_measure.py <socket> cpu <token> <seconds> [note ...]
"""
import json
import os
import socket
import statistics
import sys
import time


class Engine:
    def __init__(self, path):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(path)
        self.f = self.s.makefile("rwb", buffering=0)
        self.n = 0

    def call(self, cmd, **args):
        self.n += 1
        self.f.write((json.dumps({"id": self.n, "cmd": cmd, **args}) + "\n").encode())
        reply = json.loads(self.f.readline())
        if not reply.get("ok"):
            raise SystemExit(f"{cmd} failed: {reply}")
        return reply


def stats(label, values, unit):
    values = sorted(values)
    p95 = values[min(len(values) - 1, int(len(values) * 0.95))]
    print(f"  {label:<34} n={len(values):<4} min={values[0]:.3f} median={statistics.median(values):.3f} "
          f"p95={p95:.3f} max={values[-1]:.3f} {unit}")


def latency(e):
    st = e.call("engine.status")
    sr, block, dev = st["sampleRate"], st["blockSize"], st["outputLatencySamples"]
    print(f"device: {st['deviceName']}  {sr:.0f} Hz  buffer {block}  reported output latency {dev} samples")
    print(f"  buffer duration                    {block / sr * 1000:.3f} ms")
    print(f"  reported device output latency     {dev / sr * 1000:.3f} ms")
    print(f"  expected command->sound (analytic) {(dev) / sr * 1000:.3f} ms + IPC + 0..{block / sr * 1000:.3f} ms "
          f"(event waits for the next block start)")

    rtt = []
    for _ in range(200):
        t = time.perf_counter()
        e.call("engine.status")
        rtt.append((time.perf_counter() - t) * 1000)
    stats("socket round trip (engine.status)", rtt, "ms")

    # Anchor consistency: position extrapolated from the anchor must track the host clock.
    err = []
    first = None
    for _ in range(100):
        st = e.call("engine.status")
        a = st["anchor"]
        if a["speed"] == 0:
            print("  engine is not running (speed 0); skipping anchor test")
            break
        pos_now = a["position"] + (st["hostNowNs"] - a["host_ns"]) * a["sample_rate"] / 1e9
        if first is None:
            first = (pos_now, st["hostNowNs"], a["sample_rate"])
        else:
            expected = first[0] + (st["hostNowNs"] - first[1]) * first[2] / 1e9
            err.append(abs(pos_now - expected))
        time.sleep(0.01)
    if err:
        stats("anchor extrapolation error", err, "samples")
    return st


def cpu(e, token, seconds, notes):
    notes = notes or [36, 43, 48, 52, 55, 60, 64, 67, 72, 76]
    st = e.call("engine.status")
    sr = st["sampleRate"]
    now = st["anchor"]["position"] + (st["hostNowNs"] - st["anchor"]["host_ns"]) * sr / 1e9
    start = int(now + 0.2 * sr)
    stop = int(start + seconds * sr)
    events = [{"at": start, "type": "noteOn", "channel": 1, "note": n, "velocity": 100} for n in notes]
    events += [{"at": stop, "type": "noteOff", "channel": 1, "note": n} for n in notes]
    r = e.call("events.schedule", token=token, events=events)
    print(f"scheduled {r['accepted']} events: {len(notes)} simultaneous notes for {seconds:.0f} s "
          f"(buffer {st['blockSize']} @ {sr:.0f} Hz)")
    samples = []
    t_end = time.time() + seconds + 0.5
    time.sleep(0.2)
    while time.time() < t_end:
        samples.append(e.call("engine.status")["cpuLoad"] * 100)
        time.sleep(0.25)
    stats("engine cpuLoad while playing", samples, "%")
    end = e.call("engine.status")
    print(f"  counters: {end['counters']}")
    print("  (cpuLoad = audio-callback time / available time per block, smoothed; >100% means dropouts)")


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    e = Engine(sys.argv[1])
    if sys.argv[2] == "latency":
        latency(e)
    elif sys.argv[2] == "cpu":
        cpu(e, sys.argv[3], float(sys.argv[4]), [int(x) for x in sys.argv[5:]])
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
