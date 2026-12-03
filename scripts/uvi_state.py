# Build / read DELTA engine state files for UVI Workstation (VST3) from UVI4 multi XML.
#   python3 uvi_state.py read  <state.json>                 -> prints the UVI4 XML
#   python3 uvi_state.py build <template.state.json> <multi.xml> <out.state.json> <token>
import base64, hashlib, json, re, struct, sys, zlib
from datetime import datetime, timezone

CH = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+"

def jb64_decode(s):
    size, data = s.split(".", 1); size = int(size); out = bytearray(size); bit = 0
    for c in data:
        v = CH.index(c)
        for i in range(6):
            if bit >= size * 8: break
            if v & (1 << i): out[bit >> 3] |= 1 << (bit & 7)
            bit += 1
    return bytes(out)

def jb64_encode(b):
    bits = len(b) * 8; out = []
    for start in range(0, bits, 6):
        v = 0
        for i in range(6):
            bit = start + i
            if bit < bits and b[bit >> 3] & (1 << (bit & 7)): v |= 1 << i
        out.append(CH[v])
    return f"{len(b)}." + "".join(out)

def split(state_json):
    d = json.load(open(state_json)); blob = base64.b64decode(d["stateBase64"])
    assert blob[:4] == b"VC2!"; xml = blob[8:].decode("utf-8")
    comp = jb64_decode(re.search(r"<IComponent>(.*?)</IComponent>", xml, re.S).group(1).strip())
    return d, xml, comp

def uvi_xml(comp):
    i = comp.find(b"UVI4"); n = struct.unpack("<I", comp[i + 8:i + 12])[0]
    return zlib.decompress(comp[i + 12:]) if False else zlib.decompressobj().decompress(comp[i + 12:])[:n]

def build(template, multi_xml, out, token):
    d, xml, comp = split(template)
    # VstW(16) + CcnK hdr: 'CcnK' size(BE) 'FBCh' ver fxID fxVer numProg future[128] chunkSize(BE) chunk ...
    ccnk = comp.find(b"CcnK"); hdr_end = ccnk + 8 + 4 + 4 + 4 + 4 + 4 + 128  # up to chunkSize field
    old_chunk_size = struct.unpack(">I", comp[hdr_end:hdr_end + 4])[0]
    old_chunk = comp[hdr_end + 4:hdr_end + 4 + old_chunk_size]
    tail = comp[hdr_end + 4 + old_chunk_size:]
    assert old_chunk[:4] == b"UVI4"
    raw = multi_xml.encode("utf-8")
    zo = zlib.decompressobj(); zo.decompress(old_chunk[12:]); trailer = zo.unused_data  # bytes after the zlib stream (kept)
    chunk = b"UVI4" + old_chunk[4:8] + struct.pack("<I", len(raw)) + zlib.compress(raw, 9) + trailer
    body = comp[ccnk + 8:hdr_end] + struct.pack(">I", len(chunk)) + chunk
    new_comp = comp[:ccnk] + b"CcnK" + struct.pack(">I", len(body) + len(tail)) + body + tail
    new_xml = re.sub(r"<IComponent>.*?</IComponent>", "<IComponent>" + jb64_encode(new_comp) + "</IComponent>", xml, flags=re.S)
    payload = new_xml.rstrip("\x00").encode("utf-8")
    blob = b"VC2!" + struct.pack("<I", len(payload)) + payload + b"\x00"
    d = dict(d); d["token"] = token; d["stateBase64"] = base64.b64encode(blob).decode(); d["sha256"] = hashlib.sha256(blob).hexdigest()
    d["savedAt"] = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.000Z")
    json.dump(d, open(out, "w"), indent=2)

if __name__ == "__main__":
    if sys.argv[1] == "read":
        print(uvi_xml(split(sys.argv[2])[2]).decode())
    elif sys.argv[1] == "build":
        build(sys.argv[2], open(sys.argv[3]).read(), sys.argv[4], sys.argv[5])
