#!/bin/zsh
# restore the extra IRCAM parts, then render verification (r8) and class (r9) plans sequentially on the scratch engine
cd $(dirname $0); PY=/Users/work/Documents/VSC/delta-acoustics/.venv/bin/python; R=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/timbre
for t in IR_Fl_Trns IR_Fl_Ext; do $PY -c "
import sys; sys.path.insert(0,'.'); from lib import Engine
print(str(Engine('$R/t.sock',600).call({'cmd':'instrument.state.restore','token':'$t'}))[:120])"; done
$PY render.py $R/t.sock $R/r8/plan.json $R/r8 > $R/render8.log 2>&1
$PY render.py $R/t.sock $R/r9/plan.json $R/r9 > $R/render9.log 2>&1
