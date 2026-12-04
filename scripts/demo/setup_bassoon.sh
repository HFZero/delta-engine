#!/bin/zsh
# Bassoon scratch engine (run/bassoon, no audio device) ready for bassoon_improv.py: states restored, performer bassoon_1 loaded,
# acoustics Elbphilharmonie / Decca, bassoon seat. The engine must already run with the V_Bn_1 / IR_Bn_* states (see docs/BASSOON_HANDOFF.md).
S=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/bassoon; R=${0:A:h}/../..
c(){ python3 /tmp/dfl/ec.py $S/t.sock "$1" 300 | cut -c1-140; }
for t in V_Bn_1 IR_Bn_Cls IR_Bn_Ext IR_Bn_Trns; do c "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}"; done
c '{"id":1,"cmd":"performer.load","name":"bassoon_1","path":"'$R'/performers/bassoon_1.performer.json"}'
c '{"id":1,"cmd":"acoustics.enable"}'
c '{"id":1,"cmd":"acoustics.hall.set","hall":"elbphilharmonie","mix":"decca","mode":"compose"}'
c '{"id":1,"cmd":"acoustics.balance.set","direct_db":-6,"early_db":-3,"late_db":-2,"wet_db":0}'
c '{"id":1,"cmd":"acoustics.source.set","token":"V_Bn_1","position":"bassoon"}'
