# Samplemodeling strings (Kontakt 8 VST3) engine state from the Owner's VEP template (read only: work on a copy).
# VEP stores each instance's VST3 component state as a raw block that starts with its own length (u32 LE) followed by
# 00000000 01000000 "hsin" (Kontakt's container); the instance title ("SM_So_Vln1_01") is the last "title" before it.
# The engine state is VC2! + <VST3PluginState><IComponent>jb64(component)</IComponent><IEditController>0.</IEditController>.
#   python3 sm_vep_state.py list <copy of SM_Strings.vep64>
#   python3 sm_vep_state.py build <copy of SM_Strings.vep64> <VEP title> <template Kontakt state.json> <out.state.json> <token>
import base64, hashlib, json, re, struct, sys
from datetime import datetime, timezone
sys.path.insert(0, "/Users/work/DELTA-Agent-Lab/delta-m1")
import uvi_state as U

MAGIC = b"\x00\x00\x00\x00\x01\x00\x00\x00hsin"

def blocks(vep):
    b = open(vep, "rb").read(); out = {}
    for m in re.finditer(re.escape(MAGIC), b):
        s = m.start() - 4; n = int.from_bytes(b[s:s + 4], "little")
        if not (1000 < n and s + n <= len(b)): continue
        t = re.findall(rb'"title":"([^"]+)"', b[max(0, s - 20000):s])
        if t and t[-1].decode() not in out: out[t[-1].decode()] = b[s:s + n]   # first (outermost) block after the title
    return out

def build(comp, template, dst, token):
    d = json.load(open(template))
    xml = ('<?xml version="1.0" encoding="UTF-8"?> <VST3PluginState><IComponent>' + U.jb64_encode(comp)
           + '</IComponent><IEditController>0.</IEditController></VST3PluginState>')
    payload = xml.encode(); blob = b"VC2!" + struct.pack("<I", len(payload)) + payload + b"\x00"
    d.update(token=token, stateBase64=base64.b64encode(blob).decode(), sha256=hashlib.sha256(blob).hexdigest(),
             savedAt=datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.000Z"))
    json.dump(d, open(dst, "w"), indent=2)

if __name__ == "__main__":
    if sys.argv[1] == "list":
        for k, v in blocks(sys.argv[2]).items(): print(k, len(v))
    else:
        vep, title, tpl, dst, tok = sys.argv[2:7]; c = blocks(vep)[title]; build(c, tpl, dst, tok); print(title, len(c), "->", dst)
