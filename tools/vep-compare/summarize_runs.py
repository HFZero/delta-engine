#!/usr/bin/env python3
"""summarize_runs.py RUNDIR... - mean/max CPU (% of one core) of VEP and Cubase per cell CSV from measure_external.py."""
import csv, sys, glob, os, statistics as st
for d in sys.argv[1:]:
    for f in sorted(glob.glob(os.path.join(d, '*.csv'))):
        rows = list(csv.DictReader(open(f)))
        out = []
        for n in ('Vienna Ensemble Pro', 'Cubase 15'):
            v = [float(r['cpu_pct']) for r in rows if r['kind'] == 'proc' and r['name'] == n and r['cpu_pct']]
            v = v[2:] if len(v) > 4 else v  # skip lead-in
            out.append(f"{n.split()[0]} mean {st.mean(v):6.1f} max {max(v):6.1f}" if v else f"{n} -")
        tot = [float(r['cpu_pct']) for r in rows if r['kind'] == 'proc' and r['name'] in ('Vienna Ensemble Pro', 'Cubase 15')]
        print(f"{os.path.basename(d)} {os.path.basename(f)[:-4]:16s} " + ' | '.join(out))
