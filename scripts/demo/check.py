import json, sys, numpy as np
sys.path.insert(0, '/Users/work/DELTA-Agent-Lab/delta-engine-repo/scripts/timbre'); from lib import read_wav
R = sys.argv[1]; ix = json.load(open(R + '/index.json')); sr = ix['sr']
W = {p: read_wav(f'{R}/{p}.wav').mean(1) for p in ('V_Fl_1', 'IR_Fl_Cls', 'IR_Fl_Ext', 'IR_Fl_Trns')}
db = lambda x: 20 * np.log10(max(float(np.sqrt(np.mean(x ** 2))), 1e-9))
bad = []
for n in ix['notes']:
    a = n['on']; seg = {p: db(W[p][a + int(.05 * sr): a + int(min(n['dur'], 1.2) * sr)]) for p in W}
    own = seg[n['part']]; oth = max(v for p, v in seg.items() if p != n['part'])
    flag = '  SILENT' if own < -70 else ('  LEAK' if oth > own - 25 and oth > -70 else '')
    print(f"{n['t']:6.1f} {n['tech']:9} p{int(n['p']):3} {n['part']:10} {own:6.1f} dB  other {oth:6.1f}{flag}")
