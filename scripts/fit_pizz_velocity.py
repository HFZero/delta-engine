#!/usr/bin/env python3
"""Fit the Intimate pizzicato velocity curve and gain per register group against SM pizzicato.

usage: fit_pizz_velocity.py docs/measurements/is_pizz_velocity_2026-12-15.json <tag>   (writes cap/fit_<tag>.json; numpy)

Input: test-engine measurement (DELTA-Agent-Lab string-sections/textures-level/velpz.py), single notes in three registers per group,
velocities 20/40/64/90/110/127, three takes, RMS through the hall. Intimate pizzicato spans only 4-5 dB of velocity (SM: 18-27 dB),
so no curve reaches +-2 dB everywhere. The fit spends the whole Intimate range on v64..127 (minimax error there: the gain puts
v64 and v127 at equal and opposite errors) and holds the floor below v64, where Intimate stays louder than SM.
"""
import json,sys,numpy as np
res=json.load(open(sys.argv[1])); V=[20,40,64,90,110,127]
L=lambda g,l,v:10*np.log10(np.mean([10**(r["rms"]/10) for r in res if r["g"]==g and r["lib"]==l and r["vel"]==v]))
out={}
for g in ("hi","lo","bs"):
    sm=np.maximum.accumulate(np.array([L(g,"sm",v) for v in V])); is_=np.maximum.accumulate(np.array([L(g,"is",v) for v in V]))
    gain=(sm[2]+sm[-1]-is_[0]-is_[-1])/2; pts=[]; pred=[]
    for i,v in enumerate(V):
        T=sm[i]-gain
        if T<=is_[0]: u=V[0]; li=is_[0]
        elif T>=is_[-1]: u=V[-1]; li=is_[-1]
        else:
            j=int(np.searchsorted(is_,T)); x0,x1=V[j-1],V[j]; y0,y1=is_[j-1],is_[j]; u=x0+(x1-x0)*(T-y0)/max(y1-y0,1e-6); li=T
        pts.append([v,int(round(u))]); pred.append(round(float(li+gain-sm[i]),1))
    # keep only the points that shape the curve: drop leading points that sit on the floor except the last of them
    while len(pts)>2 and pts[1][1]==pts[0][1]: pts.pop(0)
    out[g]={"gain_shift_db":round(float(gain),1),"velocity_curve":pts,"predicted_is_minus_sm":dict(zip(map(str,V),pred))}
    print(g,out[g])
json.dump(out,open("cap/fit_"+sys.argv[2]+".json","w"),indent=1)
