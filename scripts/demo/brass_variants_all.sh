#!/bin/zsh
# Variant comparison of one brass / saxophone instrument (brass_variants.py): starts a scratch engine on run/<instrument>/state, renders the model Ord
# cells of every variant and the same dry phrase per variant and on the IRCAM Classical part, analyses against the IRCAM cells of the existing scan.
#   brass_variants_all.sh horn|asax|trumpet|trombone   (needs the variant states: brass_variants.py states ...; the scan: brass_scan_all.sh)
I=$1; PY=$HOME/Documents/VSC/delta-acoustics/.venv/bin/python3; D=${0:A:h}; E=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/$I; O=$E/variants; mkdir -p $O
BIN=/Users/work/DELTA-Agent-Lab/delta-engine-contrabass/build/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine
nohup $BIN --socket $E/t.sock --state-dir $E/state --sample-rate 48000 --buffer-size 128 --no-audio --acoustics-dir /Users/work/Documents/VSC/delta-acoustics > $E/engine.log 2>&1 &
EP=$!; sleep 5
T=($(python3 -c "import sys;sys.path.insert(0,'$D');from brass_variants import VARIANTS;print(' '.join(VARIANTS['$I']))"))
CLS=$(python3 -c "import sys;sys.path.insert(0,'$D/..');from brass_ks import INSTR;print(next(iter(INSTR['$I']['parts'])))")
for t in $T $CLS; do python3 /tmp/dfl/ec.py $E/t.sock "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}" 300 | cut -c1-60; done
for t in $T; do
  $PY $D/brass_variants.py plan $I $t $O/$t.plan.json && $PY $D/../timbre/render.py $E/t.sock $O/$t.plan.json $O/$t > $O/$t.log 2>&1
  rm -rf $O/m_$t; $PY $D/brass_variants.py merge $E/scan/ord $O/$t $O/m_$t
  $PY $D/brass_variants.py phrase $I $E/t.sock $t $O/phrase_$t | tail -1
done
$PY $D/brass_variants.py phrase $I $E/t.sock $CLS $O/phrase_$CLS | tail -1
$PY $D/brass_variants.py analyse $I $E/scan/ord ${T/#/$O/m_} -- $O/variants.json
kill $EP
