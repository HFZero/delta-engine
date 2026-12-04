#!/bin/zsh
# Scratch engine for timbre matching: own socket + state dir, flute states only, no audio device. Live engine untouched.
E=/Users/work/DELTA-Agent-Lab/delta-engine-m0; S=$E/run/timbre; BIN=$E/build-performer/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine
mkdir -p $S/state; for t in V_Fl_1 IR_Fl_Cls IR_Fl_Ext IR_Fl_Trns; do cp -n $E/run/state/$t.state.json $S/state/; done
cp -n $E/run/state/plugin-cache.json $S/state/ 2>/dev/null
nohup $BIN --socket $S/t.sock --state-dir $S/state --sample-rate 48000 --buffer-size 128 --no-audio --acoustics-dir /Users/work/Documents/VSC/delta-acoustics > $S/engine.log 2>&1 &
echo $! > $S/engine.pid; sleep 4
for t in V_Fl_1 IR_Fl_Cls IR_Fl_Trns IR_Fl_Ext; do python3 /tmp/dfl/ec.py $S/t.sock "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}" 300 | cut -c1-150; done
# acoustics (optional, for wet renders): python3 setup_acoustics.py $S/t.sock
