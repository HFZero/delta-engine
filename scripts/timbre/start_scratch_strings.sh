#!/bin/zsh
# Scratch engine for the string level measurement: own socket + state dir, the given SM tokens only, no audio device. The live engine is untouched.
# usage: start_scratch_strings.sh SM_Vn_Solo [SM_Va_Solo ...]      (states are copied from the live state dir, so the Timbral Shaping bars set there are measured)
E=/Users/work/DELTA-Agent-Lab/delta-engine-m0; S=$E/run/timbre-strings; BIN=$E/build-performer/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine
mkdir -p $S/state; for t in "$@"; do cp -f $E/run/state/$t.state.json $S/state/; done
cp -n $E/run/state/plugin-cache.json $S/state/ 2>/dev/null
nohup $BIN --socket $S/t.sock --state-dir $S/state --sample-rate 48000 --buffer-size 128 --no-audio --acoustics-dir /Users/work/Documents/VSC/delta-acoustics > $S/engine.log 2>&1 &
echo $! > $S/engine.pid; sleep 4
for t in "$@"; do python3 $(dirname $0)/engine_call.py $S/t.sock "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}" | cut -c1-150; done
echo "socket: $S/t.sock   stop: kill \$(cat $S/engine.pid)"
