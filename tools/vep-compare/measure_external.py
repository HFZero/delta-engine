#!/usr/bin/env python3
"""measure_external.py - sample CPU and thread counts of the external audio hosts once per second into a CSV.

Matches (case-insensitive substring of the executable path) VEP Server / Vienna Ensemble Pro, Cubase, coreaudiod,
Kontakt and UVI standalone hosts (add more with --match). Per second it writes one row per matching process plus one
'system' row (CPU user/sys/idle from `top`, load average). Read-only: it only calls `ps` and `top`.

NOT to be started while somebody else is working with the audio system unless that is the intention; it does not touch
any audio or MIDI port. Usage:
    python3 measure_external.py --duration 60 --out /path/measure.csv [--match "Some Host"]
"""
import argparse, csv, os, re, subprocess, sys, time

DEFAULT_MATCH = ["vienna ensemble pro server", "vepro", "vienna ensemble", "cubase", "coreaudiod", "kontakt", "uvi workstation", "uvi"]
HEADER = ["t_s", "wall", "kind", "pid", "name", "cpu_pct", "threads", "rss_mb", "sys_user_pct", "sys_sys_pct", "sys_idle_pct", "load1"]


def parse_ps(text, patterns, self_pid=None):
    """text: output of `ps -axo pid=,pcpu=,rss=,command=`. Returns [(pid, cpu, rss_kb, command)] for matches."""
    out = []
    for line in text.splitlines():
        m = re.match(r"\s*(\d+)\s+([\d.]+)\s+(\d+)\s+(.*)$", line)
        if not m: continue
        pid, cpu, rss, cmd = int(m.group(1)), float(m.group(2)), int(m.group(3)), m.group(4)
        if pid == self_pid: continue
        low = cmd.lower()
        if "measure_external" in low or "send_midi" in low: continue
        if any(p in low for p in patterns): out.append((pid, cpu, rss, cmd))
    return out


def parse_threads(text):
    """text: output of `ps -M -p a,b,c` (one line per thread; the first column of the first line of a process is USER,
    continuation lines start with blanks). Returns {pid: thread_count}."""
    counts = {}; cur = None
    for line in text.splitlines()[1:]:
        m = re.match(r"^\S+\s+(\d+)\s", line)          # first thread line: USER PID ...
        if m: cur = int(m.group(1)); counts[cur] = 1
        elif cur is not None and line.strip(): counts[cur] += 1
    return counts


def parse_top(text):
    """Last 'CPU usage: a% user, b% sys, c% idle' line of `top -l N -n 0`. Returns (user, sys, idle) or None."""
    last = None
    for line in text.splitlines():
        m = re.search(r"CPU usage:\s*([\d.]+)% user,\s*([\d.]+)% sys,\s*([\d.]+)% idle", line)
        if m: last = tuple(float(x) for x in m.groups())
    return last


def short(cmd):
    exe = cmd.split(" -")[0]
    m = re.search(r"/([^/]*?)(\.app)?/Contents/MacOS/([^/]+)", exe)
    return (m.group(3) if m else os.path.basename(exe.strip()))[:60]


def run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True, timeout=30).stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--duration", type=float, required=True, help="seconds to sample")
    ap.add_argument("--out", required=True); ap.add_argument("--interval", type=float, default=1.0)
    ap.add_argument("--match", action="append", default=[], help="extra process-name substring (repeatable)")
    ap.add_argument("--no-top", action="store_true", help="skip the system-wide `top` sample (it takes ~1 s per call)")
    a = ap.parse_args()
    pats = [p.lower() for p in DEFAULT_MATCH + a.match]
    t0 = time.monotonic(); n = 0
    with open(a.out, "w", newline="") as f:
        w = csv.writer(f); w.writerow(HEADER)
        while True:
            now = time.monotonic(); el = now - t0
            if el > a.duration: break
            wall = time.strftime("%Y-%m-%dT%H:%M:%S")
            procs = parse_ps(run(["ps", "-axo", "pid=,pcpu=,rss=,command="]), pats, os.getpid())
            thr = parse_threads(run(["ps", "-M", "-p", ",".join(str(p[0]) for p in procs)])) if procs else {}
            for pid, cpu, rss, cmd in procs:
                w.writerow([f"{el:.2f}", wall, "proc", pid, short(cmd), cpu, thr.get(pid, ""), f"{rss / 1024:.0f}", "", "", "", ""])
            top = None if a.no_top else parse_top(run(["top", "-l", "2", "-s", "1", "-n", "0"]))
            w.writerow([f"{el:.2f}", wall, "system", "", "", "", "", "", *(top or ("", "", "")), f"{os.getloadavg()[0]:.2f}"])
            f.flush(); n += 1
            nxt = t0 + n * a.interval
            if nxt > time.monotonic(): time.sleep(nxt - time.monotonic())   # absolute schedule, no drift
    print(f"wrote {n} samples to {a.out}")


if __name__ == "__main__":
    sys.exit(main())
