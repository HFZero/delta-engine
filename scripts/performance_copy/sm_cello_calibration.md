# SM_Vc_Solo control calibration (M1 engine, 2026-12-16)

Measured on the live M1 engine with engine capture (48 kHz, 0 dropped frames), 142 notes, CC25 = 127 unless noted.
Capture script: `~/DELTA-Agent-Lab/swan/calib.py` on the Owner's Mac (uses the lab's `sm-attack-measure/sm_attack.py`).

| control | result |
|---|---|
| CC11 (dynamics) | about 0.22 dB per step in the usable range, about 25 dB from CC11 5 to 127; brighter spectrum above CC11 ~85 |
| CC1 (vibrato depth) | about 0.28 cent per step: 15 -> ±5 c, 60 -> ±18 c, 127 -> ±35 c; does not depend on CC11; amplitude modulation 1-4 dB comes with it |
| CC19 (vibrato rate) | 0 -> 4.2 Hz, 64 -> 5.9 Hz, 127 -> 7.8 Hz, close to linear |
| CC23 (vibrato delay) | 0 immediate, 40 -> about 0.4 s, 80 -> about 0.8 s, 127 -> about 1.2 s |
| pitch bend | exactly ±100 cents at full scale, linear |
| velocity | 10-90: no change of level or attack (t50 about 35 ms); 110 -> +2.5 dB attack peak, 127 -> +7 dB (CC25 127); with CC25 0: +1.3 / +3.9 dB |
| legato transition | 45-80 ms whatever CC5 / CC26 / CC25 are (probe F#4 -> B3, CC5 100 and 120); only a low velocity lengthens it a little (velocity 25: 78 ms). This differs from the portamento calibration of 2026-12-03 (`calib3`), which measured 250-1200 ms for CC5 88-127 on the earlier cello state. Not explained yet. |

Not heard by the Owner as separate items; numbers only.
