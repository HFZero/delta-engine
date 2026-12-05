#!/bin/zsh
# Brass / saxophone scratch engine (run/<instrument>, no audio device) ready for <instrument>_improv.py: states restored, performer loaded,
# acoustics Elbphilharmonie / Decca, the instrument's seat. The engine must already run with the instrument's states (docs/<INSTR>_HANDOFF.md).
#   setup_brass.sh horn|asax|trumpet|trombone
I=$1; S=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/$I; R=${0:A:h}/../..
typeset -A PERF SEAT MODEL
PERF=(horn horn_1 asax asax_1 trumpet trumpet_1 trombone trombone_1); MODEL=(horn V_Hn_1 asax V_ASax_1 trumpet V_Tpt_1 trombone V_Tbn_1)
SEAT=(horn horn_1 asax clarinet trumpet trumpet trombone trombones)   # hall positions (the alto saxophone sits in the clarinet seat)
c(){ python3 /tmp/dfl/ec.py $S/t.sock "$1" 300 | cut -c1-140; }
for t in $(python3 -c "import json;print(' '.join(p['token'] for p in json.load(open('$R/performers/${PERF[$I]}.performer.json'))['parts']))"); do c "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}"; done
c '{"id":1,"cmd":"performer.load","name":"'${PERF[$I]}'","path":"'$R'/performers/'${PERF[$I]}'.performer.json"}'
c '{"id":1,"cmd":"acoustics.enable"}'
c '{"id":1,"cmd":"acoustics.hall.set","hall":"elbphilharmonie","mix":"decca","mode":"compose"}'
c '{"id":1,"cmd":"acoustics.balance.set","direct_db":-6,"early_db":-3,"late_db":-2,"wet_db":0}'
c '{"id":1,"cmd":"acoustics.source.set","token":"'${MODEL[$I]}'","position":"'${SEAT[$I]}'"}'
