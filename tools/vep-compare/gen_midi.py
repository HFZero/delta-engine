#!/usr/bin/env python3
"""Generate Standard MIDI Files that reproduce the DELTA CC smoke test scenarios (multicore-test/smoke.py)
without any engine socket, so the same load can be played into VEP/Cubase.

Source of truth: smoke.py (note and CC generation, same seeds, same RNG call order) and cc_gate.json
(here as the compact copy cc_gate.compact.json: {token: {cc: [class, verdict]}}).

Time model: smoke.py works in engine samples at 48000 Hz. Here every event keeps its sample position `at`; the SMF
uses 480 ppq at a constant 120 bpm (960 ticks/s), so one tick = 50 samples = 1.0417 ms. Events are rounded to the
nearest tick. A 2 s pre-roll (PRE_S) precedes t=0 of the scenario; the first modulation events of smoke.py start 0.3 s
before t=0 and therefore fall inside the pre-roll.

Notes on the source:
- play24same has DUR=16 s in smoke.py (only the *10 scenarios and ramp/burst are 24 s).
- In the engine, SM CC90-93 were sent with a "timbre" source tag. SMF has no such tag; it is ignored here.
- smoke.py resets modulated controllers after each cell (level != C0); an equivalent reset is written at the end.

Usage:
  python3 gen_midi.py --scenario ramp10 --level CR --out /path/ramp10_CR.mid
  python3 gen_midi.py --all --outdir /Users/work/DELTA-Agent-Lab/vep-compare/midi [--split-ports]
"""
import argparse, csv, json, math, os, random, sys, zlib

SR = 48000
PPQ = 480
TEMPO_US = 500000            # 120 bpm
TICKS_PER_S = PPQ * 2        # 960
SAMPLES_PER_TICK = SR // TICKS_PER_S  # 50
PRE_S = 2.0                  # pre-roll before scenario t=0
HERE = os.path.dirname(os.path.abspath(__file__))

NOTE = {"V_Fl_1": 74, "V_Ob_1": 69, "V_Cl_1": 62, "V_Bn_1": 50, "V_Hn_1": 55, "V_Tbn_1": 50, "SM_Vn_Solo": 67,
        "SM_Va_Solo": 60, "SM_Vc_Solo": 48, "SM_Cb_Solo": 40, "V_ASax_1": 63, "SM_En_Vln1": 74, "SM_Ch_A_Vln1": 76,
        "SM_Ch_B_Vln1": 79, "SM_Ch_C_Vln1": 81, "SM_En_Vln2": 69, "SM_Ch_A_Vln2": 71, "SM_Ch_B_Vln2": 72,
        "SM_Ch_C_Vln2": 74, "SM_En_Vla": 62, "SM_Ch_A_Vla": 64, "SM_Ch_B_Vla": 65, "SM_Ch_C_Vla": 67, "SM_En_Vc": 50}
SCALE = [0, 2, 4, 5, 7, 9, 11, 12, 11, 9, 7, 5, 4, 2]
SCENARIOS = ["play24same", "ramp10", "burst10", "split10", "split10b"]   # (run16/run32/runchord/ramp/burst/split16b exist in smoke.py; not needed here)
LEVELS = ["C0", "CR", "C2"]
CLS = {"R": (0.010, 0.3, 2.0), "S": (0.050, 0.1, 0.5), "EP": (0.050, 0, 0), "E": (0.005, 0.5, 3.0),
       "A": (0.020, 0.2, 1.0), "T": (0.040, 0.1, 0.5), "C3": (0.040, 0.1, 0.5)}
CR_WIND = [(11, "R"), (1, "R"), (7, "R"), (28, "S"), (29, "S"), (30, "S"), (31, "S")]
CR_SM = [(11, "R"), (1, "R"), (7, "R"), (19, "S"), (26, "S"), (28, "S"), (22, "EP"), (90, "S"), (91, "S")]


def load_gate(path=None):
    """Return {token: {cc(int): (class, verdict)}} from the compact copy or the original cc_gate.json."""
    cands = [path] if path else [os.path.join(HERE, "cc_gate.compact.json"),
                                 "/Users/work/DELTA-Agent-Lab/multicore-test/cc_gate.json"]
    for p in cands:
        if p and os.path.exists(p):
            raw = json.load(open(p))
            out = {}
            for tok, d in raw.items():
                out[tok] = {}
                for cc, x in d.items():
                    out[tok][int(cc)] = tuple(x) if isinstance(x, list) else (x["class"], x["verdict"])
            return out
    raise SystemExit("cc_gate not found")


def scenario_dur(scen):
    return {"ramp": 24.0, "burst": 24.0, "ramp10": 24.0, "burst10": 24.0, "split10": 24.0, "split10b": 24.0}.get(scen, 16.0)


def generate(scen, level, gate):
    """Return dict(notes={tok:[(at,n,v,L)]}, ccev={tok:[event dict]}, dur, ncc, nnotes, want=fn). `at` in samples from scenario t=0."""
    DUR = scenario_dur(scen)
    MAXR = 10.0 if scen.endswith(("10", "10b")) else 16.0
    T0 = 0
    TEND = T0 + int((DUR + 0.3) * SR)
    rng = random.Random(1)
    notes = {t: [] for t in NOTE}

    def onsets(sc):
        out = []
        if sc == "play24same":
            t = 0.0
            [out.append((k * 2.0, 2.0)) for k in range(int(DUR / 2) + 1)]
        elif sc in ("run16", "runchord"):
            r = 140 / 60 * 4
            out = [(k / r, 1 / r) for k in range(int(DUR * r) + 1)]
        elif sc == "run32":
            r = 16.0
            out = [(k / r, 1 / r) for k in range(int(DUR * r) + 1)]
        elif sc in ("ramp", "ramp10"):
            t = 0.0
            while t < 6.0:
                out.append((t, 2.0)); t += 2.0
            t = 6.0
            while t < DUR:
                if t < 18.0:
                    ioi = 2.0 * math.exp(math.log(1 / (2.0 * MAXR)) * (t - 6.0) / 12.0)
                else:
                    ioi = 1 / MAXR
                out.append((t, ioi)); t += ioi
        elif sc in ("burst", "burst10"):
            for c in range(3):
                b = c * 8.0
                out += [(b, 2.0), (b + 2.0, 2.0)]
                out += [(b + 4.0 + k / MAXR, 1 / MAXR) for k in range(int(4 * MAXR))]
        return [(t, i) for t, i in out if t < DUR]

    def decel():
        out = []; t = 0.0
        while t < DUR:
            if t < 6.0:
                ioi = 1 / MAXR
            elif t < 18.0:
                ioi = (1 / MAXR) * math.exp(math.log(2.0 * MAXR) * (t - 6.0) / 12.0)
            else:
                ioi = 2.0
            out.append((t, min(ioi, 2.0))); t += min(ioi, 2.0)
        return out

    if scen in ("split10", "split10b"):
        ONA = onsets("ramp10"); ONB = decel()
        GROUP = {t: ("A" if (i % 2 == 0) != (scen == "split10b") else "B") for i, t in enumerate(NOTE)}
        ONT = {t: (ONA if GROUP[t] == "A" else ONB) for t in NOTE}
    else:
        ON = onsets(scen); ONT = {t: ON for t in NOTE}
    for tok, base in NOTE.items():
        dyad = scen == "runchord" and tok.startswith(("SM_En_", "SM_Ch_"))
        for k, (t, ioi) in enumerate(ONT[tok]):
            held = ioi >= 2.0
            n = base if held and scen == "play24same" else base + SCALE[k % len(SCALE)]
            L = int((1.8 if held else min(1.8, 1.3 * ioi)) * SR); at = T0 + int(t * SR)
            v = 80 if scen == "play24same" else rng.randint(70, 100)
            notes[tok].append((at, n, v, L))
            if dyad:
                notes[tok].append((at, n + (4 if SCALE[k % len(SCALE)] in (0, 5, 7) else 3), v, L))

    def want(tok):
        if level == "CR":
            Ls = CR_WIND if tok.startswith("V_") else CR_SM
            return [(cc, c) for cc, c in Ls if cc == 7 or gate[tok].get(cc, ("", ""))[1] == "pass"]
        Ls = []
        if level == "C2U" and not tok.startswith("V_"): return Ls
        if level == "C2S" and tok.startswith("V_"): return Ls
        for cc, (c, verdict) in gate[tok].items():
            if verdict != "pass": continue
            if level == "C0": continue
            if level == "C1" and cc not in (1, 11): continue
            if level in ("C1", "C2", "C2U", "C2S") and c == "C3": continue
            Ls.append((cc, c))
        return Ls

    ccev = {t: [] for t in NOTE}; ncc = 0
    for tok in NOTE:
        for cc, c in want(tok):
            grid, flo, fhi = CLS[c]; r = random.Random(20261212 + zlib.crc32(f"{tok}:{cc}".encode()))
            f1 = r.uniform(flo, fhi); p1 = r.uniform(0, 2 * math.pi); p2 = r.uniform(0, 2 * math.pi)
            if c == "EP":
                step = int(grid * SR); last = None; t = T0 - int(0.3 * SR); nxt = r.uniform(1, 4); peak = r.randint(40, 80)
                while t < TEND:
                    x = (t - T0) / SR
                    if x > nxt + 0.4: nxt += r.uniform(3, 5); peak = r.randint(40, 80)
                    v = peak if nxt <= x <= nxt + 0.4 else 0
                    if v != last:
                        ccev[tok].append({"at": t, "type": "cc", "controller": cc, "value": v}); last = v; ncc += 1
                    t += step
                continue
            if cc == 11: cen, amp = 75, 35
            elif cc == 1: cen, amp = 50, 45
            elif cc == 15: cen, amp = 30, 30
            elif cc == 7: cen, amp = 100, 10
            elif level == "CR" and cc in (90, 91): cen, amp = 64, 8
            elif c == "A": cen, amp = 64, 30
            else: cen, amp = 64, 25
            step = int(grid * SR); last = None; t = T0 - int(0.3 * SR)
            while t < TEND:
                x = (t - T0) / SR; v = int(round(cen + amp * (0.7 * math.sin(2 * math.pi * f1 * x + p1) + 0.3 * math.sin(2 * math.pi * 2.7 * f1 * x + p2))))
                v = max(1, min(127, v))
                if v != last:
                    ccev[tok].append({"at": t, "type": "cc", "controller": cc, "value": v}); last = v; ncc += 1
                t += step
        if not any(cc == 11 for cc, _ in want(tok)):   # static CC11 = 90, CC1 = 64 before the notes
            ccev[tok] += [{"at": T0 - int(0.3 * SR), "type": "cc", "controller": 11, "value": 90},
                          {"at": T0 - int(0.3 * SR), "type": "cc", "controller": 1, "value": 64}]
        if level not in ("C0", "CR") and want(tok):   # pitch bend, 100 Hz
            r = random.Random(20261212 + zlib.crc32(f"{tok}:pb".encode())); f1 = r.uniform(0.5, 3.0); p1 = r.uniform(0, 6.28); p2 = r.uniform(0, 6.28)
            step = int(0.01 * SR); t = T0 - int(0.3 * SR)
            while t < TEND:
                x = (t - T0) / SR
                ccev[tok].append({"at": t, "type": "pitchBend", "value": int(8192 + 600 * (0.7 * math.sin(6.283 * f1 * x + p1) + 0.3 * math.sin(6.283 * 2.7 * f1 * x + p2)))}); t += step; ncc += 1
    nnotes = sum(len(v) for v in notes.values())
    return dict(notes=notes, ccev=ccev, dur=DUR, ncc=ncc, nnotes=nnotes, want=want, onsets={t: [o[0] for o in ONT[t]] for t in NOTE} if scen.startswith("split") else None)


def reset_events(tok, want, at):
    """Equivalent of smoke.py's post-cell reset (level != C0): PB centre, CC11=90, CC1=64, others neutral."""
    ev = [{"at": at, "type": "pitchBend", "value": 8192}, {"at": at, "type": "cc", "controller": 11, "value": 90},
          {"at": at, "type": "cc", "controller": 1, "value": 64}]
    for cc, c in want(tok):
        if cc in (1, 11): continue
        ev.append({"at": at, "type": "cc", "controller": cc, "value": 0 if cc in (15, 22) else 100 if cc == 7 else 64})
    return ev


def build_track_events(tok, g, level, preroll_init=True):
    """List of (abs_tick, prio, msg_dict) for one token, pre-roll applied. prio: noteOff 0, cc/pb 1, noteOn 2."""
    pre = int(PRE_S * SR)
    out = []
    tick = lambda at: (at + pre + SAMPLES_PER_TICK // 2) // SAMPLES_PER_TICK
    if preroll_init:   # initial values held through the pre-roll (before the first modulation events at -0.3 s)
        a = int(0.1 * SR) - pre   # file time 0.1 s
        out.append((tick(a), 1, dict(type="pitchBend", value=8192)))
        for cc, v in ((7, 100), (11, 90), (1, 64)):
            out.append((tick(a), 1, dict(type="cc", controller=cc, value=v)))
    for e in g["ccev"][tok]:
        m = {k: v for k, v in e.items() if k != "at"}
        out.append((tick(e["at"]), 1, m))
    last_off = 0
    for at, n, v, L in g["notes"][tok]:
        out.append((tick(at), 2, dict(type="note_on", note=n, velocity=v)))
        out.append((tick(at + L), 0, dict(type="note_off", note=n, velocity=0)))
        last_off = max(last_off, at + L)
    if level != "C0":
        rat = max(last_off, int((g["dur"] + 0.3) * SR)) + int(0.1 * SR)
        for e in reset_events(tok, g["want"], rat):
            m = {k: v for k, v in e.items() if k != "at"}; out.append((tick(rat), 1, m))
    out.sort(key=lambda x: (x[0], x[1]))
    return out


def write_smf(path, tokens, g, level, channels=None):
    import mido
    mid = mido.MidiFile(type=1, ticks_per_beat=PPQ)
    cond = mido.MidiTrack(); cond.append(mido.MetaMessage("track_name", name="conductor", time=0))
    cond.append(mido.MetaMessage("set_tempo", tempo=TEMPO_US, time=0))
    cond.append(mido.MetaMessage("time_signature", numerator=4, denominator=4, time=0))
    cond.append(mido.MetaMessage("marker", text="scenario t=0", time=int(PRE_S * TICKS_PER_S)))
    cond.append(mido.MetaMessage("end_of_track", time=1)); mid.tracks.append(cond)
    for i, tok in enumerate(tokens):
        ch = (channels[tok] - 1) if channels else 0
        tr = mido.MidiTrack(); tr.append(mido.MetaMessage("track_name", name=tok, time=0))
        prev = 0
        for tk, _, m in build_track_events(tok, g, level):
            m = dict(m); typ = m.pop("type")
            if typ == "cc": msg = mido.Message("control_change", channel=ch, control=m["controller"], value=m["value"], time=tk - prev)
            elif typ == "pitchBend": msg = mido.Message("pitchwheel", channel=ch, pitch=m["value"] - 8192, time=tk - prev)
            else: msg = mido.Message(typ, channel=ch, note=m["note"], velocity=m["velocity"], time=tk - prev)
            tr.append(msg); prev = tk
        tr.append(mido.MetaMessage("end_of_track", time=1)); mid.tracks.append(tr)
    mid.save(path)
    return os.path.getsize(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--scenario", choices=SCENARIOS + ["run16", "ramp", "burst"]); ap.add_argument("--level", choices=LEVELS + ["C1", "C2U", "C2S"])
    ap.add_argument("--out", help="output .mid (single scenario)")
    ap.add_argument("--all", action="store_true", help="all scenarios x levels C0, CR, C2")
    ap.add_argument("--outdir", default="/Users/work/DELTA-Agent-Lab/vep-compare/midi")
    ap.add_argument("--split-ports", action="store_true",
                    help="one file per group of 16 tracks, channels 1..16 (+ channel map CSV); default: one file, all tracks on channel 1")
    ap.add_argument("--gate", help="cc_gate json (default: compact copy next to this script)")
    a = ap.parse_args()
    gate = load_gate(a.gate)
    jobs = [(s, l) for s in SCENARIOS for l in LEVELS] if a.all else [(a.scenario, a.level)]
    if not a.all and not (a.scenario and a.level): ap.error("give --scenario and --level, or --all")
    toks = list(NOTE)
    for scen, level in jobs:
        g = generate(scen, level, gate)
        base = os.path.join(a.outdir, f"{scen}_{level}") if a.all else (a.out[:-4] if a.out and a.out.endswith(".mid") else (a.out or f"{scen}_{level}"))
        os.makedirs(os.path.dirname(os.path.abspath(base)), exist_ok=True)
        if a.split_ports:
            rows = []
            for p in range(0, len(toks), 16):
                grp = toks[p:p + 16]; chm = {t: i + 1 for i, t in enumerate(grp)}
                path = f"{base}_port{p // 16 + 1}.mid"; sz = write_smf(path, grp, g, level, chm)
                rows += [(os.path.basename(path), p // 16 + 1, chm[t], t) for t in grp]
                print(path, sz, "bytes")
            with open(base + "_channel_map.csv", "w", newline="") as f:
                w = csv.writer(f); w.writerow(["file", "port_index", "channel", "token"]); w.writerows(rows)
        else:
            path = base + ".mid"; sz = write_smf(path, toks, g, level)
            print(path, sz, "bytes", "notes", g["nnotes"], "cc_events", g["ncc"], "cc_per_s", round(g["ncc"] / (g["dur"] + 0.6)))


if __name__ == "__main__":
    main()
