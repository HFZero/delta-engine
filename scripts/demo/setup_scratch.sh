#!/bin/zsh
# Clean scratch engine for the flute demo: restart, performer flute_demo, Elbphilharmonie / Decca, solo flute 5 m behind the tree.
S=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/timbre; H=${0:A:h}; D=$S/demo
c(){ python3 /tmp/dfl/ec.py $S/t.sock "$1" 300 | cut -c1-120; }
if [[ -f $S/engine.pid ]] && kill -0 $(cat $S/engine.pid) 2>/dev/null; then c '{"id":1,"cmd":"engine.shutdown"}' >/dev/null; for i in {1..100}; do kill -0 $(cat $S/engine.pid) 2>/dev/null || break; sleep 0.1; done; fi
zsh $H/../timbre/start_scratch.sh | cut -c1-60
python3 $D/build_perf.py > /dev/null
c '{"id":1,"cmd":"performer.load","name":"flute_demo","path":"'$D'/perf/flute_demo.performer.json"}'
c '{"id":1,"cmd":"acoustics.enable"}' >/dev/null
c '{"id":1,"cmd":"acoustics.hall.set","hall":"elbphilharmonie","mix":"decca","mode":"compose"}' >/dev/null
c '{"id":1,"cmd":"acoustics.balance.set","direct_db":-6,"early_db":-3,"late_db":-2,"wet_db":0}' >/dev/null
c '{"id":1,"cmd":"acoustics.source.set","token":"V_Fl_1","x":19.0,"y":21.4,"z":1.6,"az":0,"el":0}'
