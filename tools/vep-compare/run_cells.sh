#!/bin/bash
# run_cells.sh BUFFER CELL... ; CELL = scenario_level (e.g. ramp10_CR). Plays each cell through Divisimate
# into the Cubase template while measure_external.py samples CPU. Output in ~/DELTA-Agent-Lab/vep-compare/runs/b$BUF/
BUF=$1; shift
D=~/DELTA-Agent-Lab/vep-compare/runs/b$BUF; mkdir -p $D
H=$(cd "$(dirname "$0")" && pwd)
for c in "$@"; do
  f=~/DELTA-Agent-Lab/vep-compare/midi/$c.mid
  dur=$(python3 -c "import mido;print(int(mido.MidiFile('$f').length)+4)")
  python3 $H/measure_external.py --duration $dur --out $D/$c.csv --no-top > $D/$c.measure.log 2>&1 &
  mp=$!
  python3 $H/send_divisimate.py --file $f > $D/$c.send.log 2>&1
  wait $mp
  echo "$c done $(tail -1 $D/$c.send.log)"
  sleep 4
done
