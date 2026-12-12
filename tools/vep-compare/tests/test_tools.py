#!/usr/bin/env python3
"""Tests for the parsing helpers of measure_external.py and the dry-run statistics of send_midi.py (no process or port access)."""
import os, subprocess, sys, unittest
HERE = os.path.dirname(os.path.abspath(__file__)); TOOLS = os.path.dirname(HERE); sys.path.insert(0, TOOLS)
import measure_external as M

PS = """  101   3.2  250000 /Applications/Vienna Ensemble Pro/Vienna Ensemble Pro Server.app/Contents/MacOS/Vienna Ensemble Pro Server
  202  45.0 9000000 /Applications/Cubase 14.app/Contents/MacOS/Cubase 14
  303   1.1   10000 /usr/sbin/coreaudiod
  404   0.0    1000 /bin/zsh
  505   9.0    1000 python3 measure_external.py --duration 5
"""
PSM = """USER   PID   TT   %CPU STAT PRI     STIME     UTIME COMMAND
work   101   ??    1.0 S    31T   0:00.01   0:00.10 vep
       101         0.5 S    31T   0:00.01   0:00.10
       101         0.5 S    31T   0:00.01   0:00.10
root   303   ??    0.1 S    31T   0:00.01   0:00.10 coreaudiod
       303         0.0 S    31T   0:00.01   0:00.10
"""
TOP = "Processes: 500\nCPU usage: 12.00% user, 5.00% sys, 83.00% idle\nCPU usage: 20.50% user, 7.25% sys, 72.25% idle\n"


class T(unittest.TestCase):
    def test_ps(self):
        r = M.parse_ps(PS, [p for p in M.DEFAULT_MATCH], 9999)
        self.assertEqual([x[0] for x in r], [101, 202, 303])
        self.assertEqual(M.short(r[1][3]), "Cubase 14")
    def test_threads(self): self.assertEqual(M.parse_threads(PSM), {101: 3, 303: 2})
    def test_top(self): self.assertEqual(M.parse_top(TOP), (20.5, 7.25, 72.25))


class DryRun(unittest.TestCase):
    def test_dry_run_stats(self):
        f = os.environ.get("MIDI", "/Users/work/DELTA-Agent-Lab/vep-compare/midi/ramp10_CR.mid")
        if not os.path.exists(f): self.skipTest("generate midi first")
        o = subprocess.run([sys.executable, os.path.join(TOOLS, "send_midi.py"), "--file", f, "--dry-run"], capture_output=True, text=True)
        self.assertEqual(o.returncode, 0, o.stderr); self.assertIn("dry run", o.stdout); self.assertIn("messages", o.stdout)
        print(o.stdout)


if __name__ == "__main__":
    unittest.main()
