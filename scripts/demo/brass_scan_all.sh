#!/bin/zsh
# Level / range scan of a brass / saxophone performer on its scratch engine: plans (brass_scan.py), renders (render.py), analysis
# -> scripts/timbre/data/<instrument>_scan.json.   brass_scan_all.sh horn|asax|trumpet|trombone [python with numpy]
I=$1; PY=${2:-$HOME/Documents/VSC/delta-acoustics/.venv/bin/python3}; R=${0:A:h}/../..; S=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/$I/scan; mkdir -p $S
P=(ord $(python3 -c "import sys;sys.path.insert(0,'$R/scripts');from brass_ks import INSTR;print(' '.join(INSTR['$I']['parts']))"))
for p in $P; do $PY $R/scripts/demo/brass_scan.py plan $I $p $S/$p.plan.json && $PY $R/scripts/timbre/render.py ${S:h}/t.sock $S/$p.plan.json $S/$p > $S/$p.log 2>&1 || exit 1; echo done $p; done
$PY $R/scripts/demo/brass_scan.py analyse $I ${P/#/$S/} -- $R/scripts/timbre/data/${I}_scan.json
