#!/bin/zsh
# Viola scratch engine (run/viola, no audio device) ready for viola_improv.py: states restored, performer viola_1 loaded,
# acoustics Elbphilharmonie / Decca, seat "violas". The engine must already run with the SM_Va_Solo / IR_Va_* states (see docs/VIOLA_HANDOFF.md).
S=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/viola; R=${0:A:h}/../..
c(){ python3 /tmp/dfl/ec.py $S/t.sock "$1" 300 | cut -c1-140; }
for t in SM_Va_Solo $(cd $S/state; ls IR_Va_*.state.json | sed "s/.state.json//"); do c "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}"; done
c '{"id":1,"cmd":"performer.load","name":"viola_1","path":"'$R'/performers/viola_1.performer.json"}'
c '{"id":1,"cmd":"acoustics.enable"}'
c '{"id":1,"cmd":"acoustics.hall.set","hall":"elbphilharmonie","mix":"decca","mode":"compose"}'
c '{"id":1,"cmd":"acoustics.balance.set","direct_db":-6,"early_db":-3,"late_db":-2,"wet_db":0}'
c '{"id":1,"cmd":"acoustics.source.set","token":"SM_Va_Solo","position":"violas"}'
