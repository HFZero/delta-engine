#!/usr/bin/env python3
"""Synthetic-signal tests for clicks.py. Run with a python that has numpy:
  /Users/work/DELTA-Agent-Lab/.venv-timbre/bin/python tools/vep-compare/tests/test_clicks.py -v"""
import os, sys, tempfile, unittest
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(HERE))
import clicks as C
SR = 48000


def mix(sec=10.0, seed=3):
    """Clean stereo 'orchestral-ish' mix: several sines with slow amplitude modulation + a little band-limited noise."""
    rng = np.random.default_rng(seed); n = int(sec * SR); t = np.arange(n) / SR; out = np.zeros((n, 2))
    for f, a, m in ((196, .12, .3), (440, .10, .5), (880, .08, .7), (1760, .05, .4), (3520, .03, .9), (6000, .015, .6)):
        am = 0.6 + 0.4 * np.sin(2 * np.pi * m * t)
        out[:, 0] += a * am * np.sin(2 * np.pi * f * t + rng.uniform(0, 6))
        out[:, 1] += a * am * np.sin(2 * np.pi * f * t + rng.uniform(0, 6))
    noise = rng.normal(0, 0.002, (n, 2)); k = np.ones(8) / 8
    out += np.stack([np.convolve(noise[:, c], k, "same") for c in range(2)], 1)   # low-passed
    return out


class T(unittest.TestCase):
    def test_clean_has_no_detections(self):
        x = mix(); r = C.analyse(x, SR); self.assertEqual(r["counts"], {"jump": 0, "zeros": 0, "hf": 0}, r["events"][:5])

    def test_clean_through_16bit_wav(self):
        x = mix(); p = os.path.join(tempfile.mkdtemp(), "c.wav"); C.write_wav(p, x, SR)
        y, sr = C.read_wav(p); self.assertEqual(sr, SR); self.assertEqual(y.shape, x.shape)
        self.assertEqual(C.analyse(y, sr)["counts"], {"jump": 0, "zeros": 0, "hf": 0})

    def test_injected_click(self):
        x = mix(); i = int(3.2 * SR); x[i, 0] += 0.5          # single-sample spike on L only
        r = C.analyse(x, SR); ev = [e for e in r["events"] if e["type"] == "jump"]
        self.assertEqual(len(ev), 1); self.assertEqual(ev[0]["ch"], 0); self.assertAlmostEqual(ev[0]["t"], 3.2, delta=0.005)
        self.assertEqual(r["counts"]["zeros"], 0)

    def test_injected_step(self):
        x = mix(); x[int(4.4 * SR):, 1] += 0.3  # DC step of 0.3 on R
        ev = [e for e in C.analyse(x, SR)["events"] if e["type"] == "jump"]
        self.assertEqual(len(ev), 1); self.assertAlmostEqual(ev[0]["t"], 4.4, delta=0.005)

    def test_zero_gap(self):
        x = mix(); i = int(5.5 * SR); x[i:i + 64, :] = 0
        r = C.analyse(x, SR); ev = [e for e in r["events"] if e["type"] == "zeros"]
        self.assertEqual(len(ev), 2)                              # both channels
        for e in ev: self.assertAlmostEqual(e["t"], 5.5, delta=0.005); self.assertEqual(e["samples"], 64)

    def test_digital_silence_is_not_a_dropout(self):
        x = mix(); x[int(2 * SR):int(3 * SR)] = 0                 # a real pause, 1 s of silence
        self.assertEqual(C.analyse(x, SR)["counts"]["zeros"], 0)

    def test_hf_burst(self):
        x = mix(); i = int(7.0 * SR); n = int(0.010 * SR); tt = np.arange(n) / SR
        x[i:i + n, 0] += 0.05 * np.sin(2 * np.pi * 18500 * tt) * np.hanning(n)
        r = C.analyse(x, SR); ev = [e for e in r["events"] if e["type"] == "hf"]
        self.assertEqual(len(ev), 1, ev); self.assertAlmostEqual(ev[0]["t"], 7.0, delta=0.012); self.assertEqual(ev[0]["ch"], 0)

    def test_multiple_events_timestamps(self):
        x = mix(); marks = [1.5, 6.1, 8.8]
        for m in marks: x[int(m * SR), 1] -= 0.4
        ev = [e["t"] for e in C.analyse(x, SR)["events"] if e["type"] == "jump"]
        self.assertEqual(len(ev), 3)
        for a, b in zip(ev, marks): self.assertAlmostEqual(a, b, delta=0.005)


if __name__ == "__main__":
    unittest.main()
