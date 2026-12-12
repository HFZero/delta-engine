#!/usr/bin/env python3
"""Offline tests for gen_midi.py: generation vs recorded real runs, and SMF round trip (needs mido).
Run: python3 -m unittest discover -s tools/vep-compare/tests -p 'test_gen*.py' -v   (system python3 has mido)
Set ROWS_REAL to the rows-real.jsonl of the multicore test to enable the equivalence check."""
import json, os, sys, tempfile, unittest
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(HERE))
import gen_midi as G
ROWS = os.environ.get("ROWS_REAL", "/Users/work/DELTA-Agent-Lab/multicore-test/rows-real.jsonl")
GATE = G.load_gate()


def real_rows():
    rows = {}
    if os.path.exists(ROWS):
        for l in open(ROWS).read().splitlines():
            r = json.loads(l)
            if r["label"].startswith("b128-t6-") and r["label"].endswith("-r1"):
                rows[(r["scenario"], r["level"])] = r
    return rows


class Equivalence(unittest.TestCase):
    def test_counts_vs_real_runs(self):
        rows = real_rows()
        if not rows: self.skipTest("rows-real.jsonl not found")
        checked = 0
        for scen in G.SCENARIOS:
            for lvl in G.LEVELS:
                r = rows.get((scen, lvl))
                if not r: continue
                g = G.generate(scen, lvl, GATE)
                self.assertEqual(g["nnotes"], r["notes"], (scen, lvl))
                self.assertEqual(g["ncc"], r["cc_events"], (scen, lvl))
                self.assertEqual(round(g["ncc"] / (g["dur"] + 0.6)), r["cc_per_s"], (scen, lvl))
                for t, n in r["ccs_per_token"].items():
                    self.assertEqual(len(g["want"](t)), n, (scen, lvl, t))
                checked += 1
        self.assertEqual(checked, 15)


class SmfRoundTrip(unittest.TestCase):
    def test_roundtrip(self):
        import mido
        for scen in G.SCENARIOS:
            for lvl in ("C0", "CR"):
                g = G.generate(scen, lvl, GATE)
                with tempfile.TemporaryDirectory() as d:
                    p = os.path.join(d, "x.mid"); G.write_smf(p, list(G.NOTE), g, lvl)
                    mid = mido.MidiFile(p)
                    self.assertEqual(mid.type, 1); self.assertEqual(mid.ticks_per_beat, 480)
                    self.assertEqual(len(mid.tracks), 25)
                    self.assertEqual([t.name for t in mid.tracks[1:]], list(G.NOTE))
                    tot_notes = tot_cc = 0; end = 0.0
                    for tr in mid.tracks[1:]:
                        t = 0; ons = []
                        for m in tr:
                            t += m.time
                            if m.type == "note_on": ons.append(t / 960.0); tot_notes += 1
                            elif m.type in ("control_change", "pitchwheel"): tot_cc += 1
                            self.assertTrue(m.is_meta or m.channel == 0)
                        end = max(end, t / 960.0)
                        # max 10 notes/s for the *10 scenarios (sliding window of 1 s over onsets; 1-tick rounding tolerance)
                        if scen.endswith(("10", "10b")):
                            for i in range(len(ons)):
                                n = sum(1 for o in ons[i:i + 12] if o < ons[i] + 1.0 - 2 / 960.0)
                                self.assertLessEqual(n, 10, (scen, tr.name))
                    self.assertEqual(tot_notes, g["nnotes"])
                    dur = G.scenario_dur(scen)
                    self.assertGreater(end, G.PRE_S + dur - 0.5); self.assertLess(end, G.PRE_S + dur + 2.5)
                    init = 4 * 24
                    reset = 0 if lvl == "C0" else sum(len(G.reset_events(t, g["want"], 0)) for t in G.NOTE)
                    static = sum(2 for t in G.NOTE if not any(c == 11 for c, _ in g["want"](t)))   # static CC11/CC1 at -0.3 s
                    self.assertEqual(tot_cc, g["ncc"] + init + reset + static)

    def test_split_ports(self):
        import mido
        g = G.generate("ramp10", "CR", GATE); toks = list(G.NOTE)
        with tempfile.TemporaryDirectory() as d:
            for i in range(0, 24, 16):
                grp = toks[i:i + 16]; ch = {t: j + 1 for j, t in enumerate(grp)}
                p = os.path.join(d, f"p{i}.mid"); G.write_smf(p, grp, g, "CR", ch)
                mid = mido.MidiFile(p); self.assertEqual(len(mid.tracks), len(grp) + 1)
                for j, tr in enumerate(mid.tracks[1:]):
                    chans = {m.channel for m in tr if not m.is_meta}
                    self.assertEqual(chans, {j})


if __name__ == "__main__":
    unittest.main()
