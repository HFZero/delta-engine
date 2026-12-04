#!/bin/zsh
# Clarinet scratch engine (run/clarinet, no audio device) ready for clarinet_improv.py: states restored, performer clarinet_1 loaded,
# acoustics Elbphilharmonie / Decca, clarinet seat. The engine must already run with the V_Cl_1 / IR_Cl_* states (see docs/CLARINET_HANDOFF.md).
S=/Users/work/DELTA-Agent-Lab/delta-engine-m0/run/clarinet; R=${0:A:h}/../..
c(){ python3 /tmp/dfl/ec.py $S/t.sock "$1" 300 | cut -c1-140; }
for t in V_Cl_1 IR_Cl_Cls IR_Cl_Ext IR_Cl_Trns; do c "{\"id\":2,\"cmd\":\"instrument.state.restore\",\"token\":\"$t\"}"; done
c '{"id":1,"cmd":"performer.load","name":"clarinet_1","path":"'$R'/performers/clarinet_1.performer.json"}'
c '{"id":1,"cmd":"acoustics.enable"}'
c '{"id":1,"cmd":"acoustics.hall.set","hall":"elbphilharmonie","mix":"decca","mode":"compose"}'
c '{"id":1,"cmd":"acoustics.balance.set","direct_db":-6,"early_db":-3,"late_db":-2,"wet_db":0}'
c '{"id":1,"cmd":"acoustics.source.set","token":"V_Cl_1","position":"clarinet"}'
