#!/bin/zsh
# One pass for one string: measure the level change by (pitch x CC91), write the table, then check it on off-grid pitches.
# usage: timbre_level_run.sh <scratch socket> <token SM_Vn_Solo|SM_Va_Solo|SM_Vc_Solo|SM_Cb_Solo> <dictionary violin|viola|cello|contrabass> <out dir>
# The table goes to <out>/<dictionary>.json: copy it to delta-midi profiles/timbre_level/ (a PR, not by hand on the Mac).
set -e
D=$(dirname $0); SOCK=$1; TOKEN=$2; DICT=$3; OUT=$4; mkdir -p $OUT/grid $OUT/verify
python3 $D/timbre_level.py plan $TOKEN $OUT/grid.json --step 1
python3 $D/render.py $SOCK $OUT/grid.json $OUT/grid
python3 $D/timbre_level.py fit $OUT/grid.json $OUT/grid $OUT/$DICT.json --dictionary $DICT
python3 $D/timbre_level.py plan $TOKEN $OUT/verify.json --verify --step 1
python3 $D/render.py $SOCK $OUT/verify.json $OUT/verify
python3 $D/timbre_level.py verify $OUT/verify.json $OUT/verify $OUT/$DICT.json | tee $OUT/verify.txt
