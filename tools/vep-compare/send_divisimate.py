#!/usr/bin/env python3
"""send_divisimate.py - play a default (one track per token, channel 1) scenario SMF into the Owner's
Cubase template through the Divisimate virtual ports. Each token track is re-channelled and sent to the
Divisimate port/channel that the template track listens on (record-enabled tracks in Cubase forward it to VEP).

SecC: the template's three SecC tracks (Vln1/Vln2/Vla) all listen on Port 17 ch 4, so only the SM_Ch_C_Vln1
stream is sent there (it then drives all three SecC instruments); the Vln2/Vla SecC streams are dropped.
SecA and SecB of one section feed the same VEP instrument (same VEP input/channel) in the template.

Absolute scheduling like send_midi.py. Prints timing error stats at the end.
"""
import argparse, time, sys
import mido

ROUTE = {
    'V_Fl_1': (1, 3), 'V_Ob_1': (2, 1), 'V_Cl_1': (3, 1), 'V_Bn_1': (4, 1), 'V_ASax_1': (5, 3),
    'V_Hn_1': (6, 1), 'V_Tbn_1': (8, 1),
    'SM_Vn_Solo': (23, 5), 'SM_Va_Solo': (27, 5), 'SM_Vc_Solo': (29, 5), 'SM_Cb_Solo': (31, 5),
    'SM_En_Vln1': (23, 1), 'SM_Ch_A_Vln1': (23, 2), 'SM_Ch_B_Vln1': (23, 3), 'SM_Ch_C_Vln1': (17, 4),
    'SM_En_Vln2': (25, 1), 'SM_Ch_A_Vln2': (25, 2), 'SM_Ch_B_Vln2': (25, 3),
    'SM_En_Vla': (27, 1), 'SM_Ch_A_Vla': (27, 2), 'SM_Ch_B_Vla': (27, 3),
    'SM_En_Vc': (29, 1),
}
DROP = {'SM_Ch_C_Vln2', 'SM_Ch_C_Vla'}


def load(path):
    mf = mido.MidiFile(path)
    tempo = 500000
    # tempo map from conductor (constant in generated files, but honour the first set_tempo)
    for msg in mf.tracks[0]:
        if msg.type == 'set_tempo':
            tempo = msg.tempo
            break
    ev = []
    for tr in mf.tracks[1:]:
        tok = tr.name
        if tok in DROP:
            continue
        if tok not in ROUTE:
            sys.exit(f'unmapped token {tok}')
        port, ch = ROUTE[tok]
        t = 0
        for msg in tr:
            t += msg.time
            if msg.is_meta or not hasattr(msg, 'channel'):
                continue
            b = msg.copy(channel=ch - 1).bytes()
            ev.append((mido.tick2second(t, mf.ticks_per_beat, tempo), port, b))
    ev.sort(key=lambda e: e[0])
    return ev


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--file', required=True)
    ap.add_argument('--lead', type=float, default=1.0)
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    ev = load(a.file)
    print(f'{len(ev)} events, {ev[-1][0]:.1f} s, ports {sorted({e[1] for e in ev})}')
    if a.dry_run:
        return
    import rtmidi
    names = rtmidi.MidiOut().get_ports()
    outs = {}
    for p in sorted({e[1] for e in ev}):
        o = rtmidi.MidiOut(); o.open_port(names.index(f'Divisimate Port {p:02d}')); outs[p] = o
    start = time.perf_counter() + a.lead
    late = []
    for due, p, b in ev:
        target = start + due
        rem = target - time.perf_counter()
        if rem > 0.004:
            time.sleep(rem - 0.002)
        while time.perf_counter() < target:
            pass
        late.append(time.perf_counter() - target)
        outs[p].send_message(b)
    late.sort()
    print(f'late ms: median {late[len(late)//2]*1e3:.3f} p99 {late[int(len(late)*.99)]*1e3:.3f} max {late[-1]*1e3:.3f}')


if __name__ == '__main__':
    main()
