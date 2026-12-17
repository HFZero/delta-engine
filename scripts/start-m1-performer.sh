#!/bin/zsh
# Start the M1 Delta Engine on run/m1.sock and load every performer found in performers/.
# Follows delta-m1/start-m1-orchestra.sh (the live orchestra start), without its state-copy step.
#
# Usage: start-m1-performer.sh [buffer=128]
#   PERFORMERS_DIR=/path/to/dir  load performers from another directory (default: performers/ of the
#                                checkout this script lives in)
#   ENGINE_BIN=/path/to/binary   engine binary (default: the delta-engine-fallback build, engine PR 18)
#
# Loading: every part of every performer is loaded (winds, brass, strings: the Samplemodeling leader plus all IRCAM
# parts), so no technique falls back to ordinario. This needs an engine build with the 1024-instrument limit and
# 32 parts per performer (the default branch); set ENGINE_BIN to such a build.
# Set CORE_ONLY=1 to get the old reduced load for a build limited to 64 instruments: strings then load the
# Samplemodeling leader plus the 7 core IRCAM parts (CORE); other IRCAM string parts are not loaded and their
# techniques fall back to the best loaded part (engine PR 18; the note reply carries `unloaded`).
# ARTU_Pno_1 is retired; STE_Pno_1 is restored as a standalone instrument.
setopt NO_BG_NICE
B=${1:-128}  # 128 by default: 11 performers playing at 64 overrun (docs/CPU_LOAD.md)
E=/Users/work/DELTA-Agent-Lab/delta-engine-m0; S=$E/run/state; SOCK=$E/run/m1.sock
REPO=${0:A:h:h}
PDIR=${PERFORMERS_DIR:-$REPO/performers}
BIN=${ENGINE_BIN:-/Users/work/DELTA-Agent-Lab/delta-engine-fallback/build/delta-engine_artefacts/Release/delta-engine.app/Contents/MacOS/delta-engine}
STANDALONE=(STE_Pno_1)
CORE='_(Cls|CLB|SP|ST|Trem|AH|Bartok)$'
# Hall seat per performer (acoustics.source.set); performers not listed keep the default seat.
typeset -A SEAT; SEAT=(flute_1 flute oboe_1 oboe clarinet_1 clarinet bassoon_1 bassoon horn_1 horn_1 trombone_1 trombones
  violin_1 concertmaster viola_1 violas cello_1 cellos contrabass_1 basses asax_1 woodwinds
  section_vln1 violins_I section_vln2 violins_II section_vla violas section_vc cellos section_db basses)
# String sections sit on their seat as an extended source (a section of players, acoustics A21):
# "width depth emitters" in metres; stereoIn true. Start values, to be tuned by ear.
typeset -A EXTENT; EXTENT=(section_vln1 "3.5 2.5 3" section_vln2 "3 2.5 3" section_vla "2.5 2 2" section_vc "2.5 2 2" section_db "2 1.5 2")
# Texture performers (one source each, the leader carries the whole performer), in the Elbphilharmonie hall coordinates:
# "x y z az width depth widthAxis emitters"; stereoIn true. The high set (violins I / II, violas) spans those three sections
# (9.3 x 4.7 m, axis 90 deg), the low set (cellos, basses: frozen_strings_lo, intimate_strings_lo, liikkuva_lo) spans those two (4.9 x 3.0 m,
# axis 57 deg); together they cover the edges of the SM sections (Owner 2026-12-15). Spans from the section seats and extents above.
typeset -A TEXSEAT; TEXSEAT=(frozen_strings "19.83 21.25 1.1 0 9.3 4.7 90 6" intimate_strings "19.83 21.25 1.1 0 9.3 4.7 90 6"
  liikkuva_hi "19.83 21.25 1.1 0 9.3 4.7 90 6"
  intimate_strings_bs "22.505 28.31 1.2 0 2.0 1.5 90 2"
  frozen_strings_lo "21.84 27.29 0.95 0 4.9 3.0 57 4" intimate_strings_lo "21.84 27.29 0.95 0 4.9 3.0 57 4" liikkuva_lo "21.84 27.29 0.95 0 4.9 3.0 57 4")

call(){ python3 /tmp/dfl/ec.py $SOCK "$1" 300 | cut -c1-120; }
toks(){ python3 -c "import json,sys;print(' '.join(p['token'] for p in json.load(open(sys.argv[1]))['parts']))" $1; }
# Parts that are actually loaded: all of them, or with CORE_ONLY=1 leaders (SM_/V_), every wind/brass IRCAM part, core IRCAM string parts.
live(){ if [[ -n $CORE_ONLY ]]; then toks $1 | tr ' ' '\n' | grep -E "^(SM_|V_)|^IR_(Fl|Ob|Cl|Bn|Hn|Tbn|ASax)_|$CORE" | tr '\n' ' '; else toks $1; fi; }
LIMIT=1024; [[ -n $CORE_ONLY ]] && LIMIT=64

[[ -x $BIN ]] || { echo "engine binary not found: $BIN"; exit 1; }
FILES=($PDIR/*.performer.json(N))
(( ${#FILES} )) || { echo "no performers in $PDIR"; exit 1; }

# Stop a running M1 engine, then start a new one.
P=$(pgrep -f "delta-engine .*--socket $SOCK"); if [[ -n $P ]]; then call '{"id":1,"cmd":"engine.shutdown"}' >/dev/null; for i in {1..150}; do kill -0 $P 2>/dev/null || break; sleep 0.1; done; fi
nohup $BIN --socket $SOCK --state-dir $S --sample-rate 48000 --buffer-size $B \
  --acoustics-dir /Users/work/Documents/VSC/delta-acoustics > $E/run/engine-m1.log 2>&1 &
echo $! > $E/run/engine-m1.pid; sleep 4

N=0
for t in $STANDALONE; do [[ -f $S/$t.state.json ]] && { call "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}"; (( N++ )); }; done
for f in $FILES; do p=${${f:t}%.performer.json}
  # Restore the loaded parts (only failures are printed), then load, init and seat the performer.
  for t in $(live $f); do
    [[ -f $S/$t.state.json ]] || { echo "$p: no state file for $t"; continue; }
    call "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}" | grep -v '"ok": true'; (( N++ ))
  done
  call "{\"id\":3,\"cmd\":\"performer.load\",\"name\":\"$p\",\"path\":\"${f:A}\"}"
  call "{\"id\":4,\"cmd\":\"performer.init\",\"name\":\"$p\"}"
  L=$(live $f | cut -d' ' -f1)
  if [[ -n ${TEXSEAT[$p]} ]]; then X=(${=TEXSEAT[$p]})
    call "{\"id\":5,\"cmd\":\"acoustics.source.set\",\"token\":\"$L\",\"x\":$X[1],\"y\":$X[2],\"z\":$X[3],\"az\":$X[4],\"width\":$X[5],\"depth\":$X[6],\"widthAxis\":$X[7],\"emitters\":$X[8],\"stereoIn\":true}"
  elif [[ -n ${EXTENT[$p]} ]]; then X=(${=EXTENT[$p]})
    call "{\"id\":5,\"cmd\":\"acoustics.source.set\",\"token\":\"$L\",\"position\":\"${SEAT[$p]}\",\"width\":$X[1],\"depth\":$X[2],\"emitters\":$X[3],\"stereoIn\":true}"
  elif [[ -n ${SEAT[$p]} ]]; then call "{\"id\":5,\"cmd\":\"acoustics.source.set\",\"token\":\"$L\",\"position\":\"${SEAT[$p]}\"}"; fi
done
(( N > LIMIT )) && echo "warning: $N instruments requested, engine limit is $LIMIT"
call '{"id":6,"cmd":"engine.status"}'
