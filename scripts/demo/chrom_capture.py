#!/usr/bin/env python3
"""chrom_capture.py <sock> <outdir> [pitch=67] [d=72] [hold=16]: plays the IRCAM chromatic scale sample (Trns keyswitch 44) through the flute_demo performer
(global trim -12 dB as in the demo piece) and captures IR_Fl_Trns dry."""
import sys, os, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/../timbre"); from lib import Engine
sock, out = sys.argv[1:3]; p = int(sys.argv[3]) if len(sys.argv) > 3 else 67; d = int(sys.argv[4]) if len(sys.argv) > 4 else 72; hold = float(sys.argv[5]) if len(sys.argv) > 5 else 16
e = Engine(sock); sr = int(e.call({"cmd": "engine.status"})["sampleRate"]); e.call({"cmd": "performer.init", "name": "flute_demo"})
cap = e.call({"cmd": "capture.start", "path": out, "tokens": ["IR_Fl_Trns"], "master": False}); now = e.call({"cmd": "engine.status"})["anchor"]["position"]; T = now + sr
e.call({"cmd": "performer.events.schedule", "name": "flute_demo", "events": [
  {"at": T - 5000, "type": "cc", "channel": 1, "controller": 1, "value": d + 1, "part": "IR_Fl_Trns"},
  {"at": T, "type": "noteOn", "note": p, "velocity": 100, "technique": "Chrom"}, {"at": T + 100, "type": "cc", "channel": 1, "controller": 1, "value": d, "part": "IR_Fl_Trns"},
  {"at": T + int(hold * sr), "type": "noteOff", "note": p}]})
time.sleep(hold + 3); e.call({"cmd": "capture.stop"}); print("ok", T)
