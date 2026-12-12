#!/usr/bin/env python3
"""send_midi.py - play a generated SMF to one MIDI output port with absolute scheduling (no drift accumulation).

Every message gets an absolute due time = start + tick_time(abs_tick) computed from the file's tempo map; the loop
sleeps until ~2 ms before the due time and then spins, so error does not accumulate. All tracks are merged and sent
as-is (channels from the file).

  --list-ports                  list MIDI output names and exit (does not open any port)
  --port NAME                   open an existing output port whose name contains NAME
  --virtual NAME                create a virtual output port called NAME (so Cubase/VEP can use it as an input)
  --file FILE.mid
  --dry-run                     parse and print timing statistics only; never imports a MIDI backend, opens no port
  --lead SEC                    wait before the first message (default 1.0)
"""
import argparse, sys, time


def load_schedule(path):
    """Return (events, meta): events = [(due_seconds, mido.Message)] sorted, meta-only events dropped."""
    import mido
    mid = mido.MidiFile(path)
    merged = mido.merge_tracks(mid.tracks)           # delta ticks
    tempo = 500000; tick = 0; sec = 0.0; out = []
    for msg in merged:
        tick += msg.time; sec += mido.tick2second(msg.time, mid.ticks_per_beat, tempo)
        if msg.type == "set_tempo": tempo = msg.tempo
        if not msg.is_meta: out.append((sec, msg.copy(time=0)))
    return out, dict(ticks_per_beat=mid.ticks_per_beat, tracks=len(mid.tracks), length=sec)


def stats(events):
    from collections import Counter
    c = Counter(m.type for _, m in events); n = len(events); L = events[-1][0] if events else 0.0
    per_s = Counter(int(t) for t, _ in events); peak = max(per_s.values()) if per_s else 0
    # busiest 10 ms
    per_10 = Counter(int(t * 100) for t, _ in events); peak10 = max(per_10.values()) if per_10 else 0
    gaps = [b[0] - a[0] for a, b in zip(events, events[1:]) if b[0] > a[0]]
    return dict(messages=n, length_s=round(L, 3), by_type=dict(c), mean_msg_per_s=round(n / L, 1) if L else 0,
                peak_msg_per_s=peak, peak_msg_per_10ms=peak10, min_gap_ms=round(min(gaps) * 1000, 3) if gaps else None)


def play(events, out, lead=1.0, spin_s=0.002):
    start = time.monotonic() + lead; late = 0.0; late_n = 0; worst = 0.0
    for due, msg in events:
        t = start + due
        while True:
            rem = t - time.monotonic()
            if rem <= 0: break
            if rem > spin_s * 2: time.sleep(rem - spin_s)
        err = time.monotonic() - t
        if err > 0.001: late_n += 1
        worst = max(worst, err); late += max(err, 0)
        out.send(msg)
    return dict(worst_late_ms=round(worst * 1000, 3), late_over_1ms=late_n, messages=len(events))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--list-ports", action="store_true"); ap.add_argument("--port"); ap.add_argument("--virtual")
    ap.add_argument("--file"); ap.add_argument("--dry-run", action="store_true"); ap.add_argument("--lead", type=float, default=1.0)
    a = ap.parse_args()
    if a.list_ports:
        import mido; mido.set_backend("mido.backends.rtmidi")
        for n in mido.get_output_names(): print(n)
        return 0
    if not a.file: ap.error("--file is required")
    events, meta = load_schedule(a.file)
    s = stats(events)
    print(f"file {a.file}: {meta['tracks']} tracks, {meta['ticks_per_beat']} ppq")
    for k, v in s.items(): print(f"  {k}: {v}")
    if a.dry_run:
        print("dry run: no MIDI backend loaded, no port opened, nothing sent"); return 0
    import mido; mido.set_backend("mido.backends.rtmidi")
    if a.virtual: out = mido.open_output(a.virtual, virtual=True)
    elif a.port:
        names = [n for n in mido.get_output_names() if a.port.lower() in n.lower()]
        if len(names) != 1: sys.exit(f"--port must match exactly one output; matches: {names}")
        out = mido.open_output(names[0])
    else: ap.error("--port or --virtual is required unless --dry-run")
    try:
        print("playing ...", play(events, out, a.lead))
        for ch in range(16):   # all notes off at the end, in case a note-off was dropped
            out.send(mido.Message("control_change", channel=ch, control=123, value=0))
    finally:
        out.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
