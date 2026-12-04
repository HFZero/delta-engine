#!/bin/zsh
# Violin scratch engine (run/violin, no audio device) ready for violin_improv.py: states restored, performer violin_1 loaded,
# acoustics Elbphilharmonie / Decca, concertmaster seat. The engine must already run with the SM_Vn_Solo / IR_Vn_* states (see docs/VIOLIN_HANDOFF.md).
S=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/violin; R=${0:A:h}/../..
c(){ python3 /tmp/dfl/ec.py $S/t.sock "$1" 300 | cut -c1-140; }
for t in SM_Vn_Solo $(cd $S/state; ls IR_Vn_*.state.json | sed "s/.state.json//"); do c "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}"; done
c '{"id":1,"cmd":"performer.load","name":"violin_1","path":"'$R'/performers/violin_1.performer.json"}'
c '{"id":1,"cmd":"acoustics.enable"}'
c '{"id":1,"cmd":"acoustics.hall.set","hall":"elbphilharmonie","mix":"decca","mode":"compose"}'
c '{"id":1,"cmd":"acoustics.balance.set","direct_db":-6,"early_db":-3,"late_db":-2,"wet_db":0}'
c '{"id":1,"cmd":"acoustics.source.set","token":"SM_Vn_Solo","position":"concertmaster"}'
