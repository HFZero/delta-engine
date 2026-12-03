#!/bin/zsh
# Start the M1 Delta Engine (performer build) on run/m1.sock and restore the instruments, then the flute performer.
# Usage: start-m1-performer.sh [buffer=64]
setopt NO_BG_NICE
B=${1:-64}; E=/Users/work/DELTA-Agent-Lab/delta-engine-m0; R=/Users/work/DELTA-Agent-Lab/delta-engine-repo
BUILD=$E/build-performer
call(){ python3 /tmp/dfl/ec.py $E/run/m1.sock "$1" 300 | cut -c1-110; }
if [[ -f $E/run/engine-m1.pid ]] && kill -0 $(cat $E/run/engine-m1.pid) 2>/dev/null; then
  P=$(cat $E/run/engine-m1.pid); call '{"id":1,"cmd":"engine.shutdown"}' >/dev/null; for i in {1..100}; do kill -0 $P 2>/dev/null || break; sleep 0.1; done
fi
nohup $BUILD/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine --socket $E/run/m1.sock \
  --state-dir $E/run/state --sample-rate 48000 --buffer-size $B --acoustics-dir /Users/work/Documents/VSC/delta-acoustics > $E/run/engine-m1.log 2>&1 &
echo $! > $E/run/engine-m1.pid; sleep 3
for t in SM_Vc_Solo V_Fl_1 V_Hn_1 STE_Pno_1 ARTU_Pno_1 IR_Fl_Cls IR_Fl_Ext IR_Fl_Trns; do
  [[ -f $E/run/state/$t.state.json ]] && call "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}"
done
call "{\"id\":3,\"cmd\":\"performer.load\",\"name\":\"flute_1\",\"path\":\"$R/performers/flute_1.performer.json\"}"
call '{"id":4,"cmd":"performer.init","name":"flute_1"}'
call '{"id":5,"cmd":"events.schedule","token":"SM_Vc_Solo","events":[{"at":"now","type":"cc","channel":1,"controller":11,"value":70}]}' >/dev/null
call '{"id":6,"cmd":"acoustics.status"}'
