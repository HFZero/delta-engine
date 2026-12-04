import json, os
R='/Users/work/DELTA-Agent-Lab/delta-engine-repo'; O=os.path.dirname(os.path.abspath(__file__))+'/perf'
G=-12.0   # IRCAM global trim: the model on its close mic only reaches ~12 dB under IRCAM f at C4 (no mic mix, no EQ)
def prof(n): return json.load(open(f'{R}/profiles/{n}.profile.json'))
def addt(p, extra):
    for tid,path,note in extra:
        p['techniques'].append({"id":tid,"path":path,"support":"native","select":{"method":"keyswitch","note":note},"overlap":"global_state"})
cls=prof('ircam_solo2_flute_cls'); ext=prof('ircam_solo2_flute_ext'); trn=prof('ircam_solo2_flute_trns')
addt(cls,[("trill_maj2","TrillMaj",41)])
addt(ext,[("aeolian_ordinario","AeolOrd",36),("quartertones","QTone",38),("sing_unison","SingUni",42),("multiphonics","Mphon",43),("jet_whistle","Jet",44)])
addt(trn,[("ord_to_aeol","OrdAeol",37),("aeol_to_ord","AeolToOrd",38),("ord_to_flz","OrdFlz",39),("flz_to_ord","FlzOrd",40),("chromatic","Chrom",44)])
for n,p in (("cls",cls),("ext",ext),("trns",trn)): json.dump(p,open(f'{O}/{n}.profile.json','w'),indent=1)
json.dump(prof('as_flute_modelled'),open(f'{O}/mod.profile.json','w'),indent=1)
extra=json.load(open(O+'/../trims.json')) if os.path.exists(O+'/../trims.json') else {}
def trims(p, spec):   # id -> offset re Ord in dB (default 0); total = G + offset
    return {t['id']: round(min(0.0, G+spec.get(t['id'],0.0)),1) for t in p['techniques']}
SP={"aeolian":-15,"key_click":-4.5,"tongue_ram":-2,"play_and_sing":-4,"aeolian_ordinario":-3,"sing_unison":-4,"jet_whistle":-2}; SP.update(extra)
d={"name":"flute_demo","leader":"V_Fl_1","channel":1,"default":"Ord","init":[],
 "parts":[{"token":"V_Fl_1","profilePath":"mod.profile.json"},
  {"token":"IR_Fl_Cls","profilePath":"cls.profile.json","level_trim_db":trims(cls,SP)},
  {"token":"IR_Fl_Ext","profilePath":"ext.profile.json","level_trim_db":trims(ext,SP)},
  {"token":"IR_Fl_Trns","profilePath":"trns.profile.json","level_trim_db":trims(trn,SP)}]}
json.dump(d,open(f'{O}/flute_demo.performer.json','w'),indent=1); print(json.dumps({p['token']:p.get('level_trim_db') for p in d['parts']},indent=0)[:1500])
