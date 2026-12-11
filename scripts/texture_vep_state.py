#!/usr/bin/env python3
"""Read-only extractor for the string texture instruments in the Owner's VEP template.

Covers Spitfire Originals Cinematic Frozen Strings (FS_*), Originals Intimate Strings (IS_*) and
Liikkuva (LIIK_*, Kontakt 8) as they sit in Template_marzec_network.vesp64. Never writes to the
template; pass the original or a copy, the file is only read.

File format (found by reading the file, VEP 7 server project):
  "VESP" header, then one block per VEP instance. Each block is a Qt QDataStream (big endian)
  QVariantMap, preceded by u32 0x00002b52 (format version). The map holds the mixer tree under
  "channels" (nested lists of channel maps with "title"). An instrument channel has "pluginData"
  (providerId, pluginName, pluginId, "chunk" = plugin state bytes), "midiPort"/"midiChannel",
  "output" (index of the bus it feeds), "inputChannelOutput" (which plugin output pair a
  secondary channel takes: -1 = main/first pair, 1 = second pair, 2 = third pair), VEP fader
  "parameters" (Volume 1.0 = 0 dB, Balance 0.5 = centre) and "postFxPlugins" (Vienna Stereo Pan).
  Fader values are QVariant type 135 (a double).

Spitfire state: the plugin chunk wraps "VC2!" + an XML document <SPITFIREAUDIO_ORIGINALS_*>:
  META (patch name), ARTIC/SETTING (trigger, i_* controller values, s_pan/s_width), MIX (per mic:
  m_<mic> level, e_<mic> enabled, b_<mic> bypass/solo flag), PARAMETERS/PARAM (value + MIDI CC map).
Kontakt state (Liikkuva): "hsin"/"DSIN" container, mostly compressed; only the size and a few
  plain strings are reported. Liikkuva mic signals leave Kontakt on separate output pairs and are
  split in VEP into *_Close / *_Tree / *_Amb channels; that routing and the VEP faders are readable.

Usage:
  python3 texture_vep_state.py summary <template.vesp64>
  python3 texture_vep_state.py json <template.vesp64> <out.json>
  python3 texture_vep_state.py xml <template.vesp64> <VEP channel title>   # raw Spitfire XML
  python3 texture_vep_state.py build <template.vesp64> <VEP channel title> <out.state.json> <token>

"build" writes a DELTA engine state file (instrument.state.restore) from the VEP plugin chunk:
  Spitfire: the VEP chunk is an fxb-like header ("VstW"/"CcnK"/"FBCh"), u32 BE size at 0xbc, then the
            VST3 component state (JUCE "VC2!" XML + JUCEPrivateData) - used as is.
  Kontakt:  16-byte header, then the component block (u32 LE size, 00000000 01000000 "hsin", ...).
The engine state is "VC2!" + <VST3PluginState><IComponent>jb64(component)</IComponent>...</VST3PluginState>.
"""
import base64
import hashlib
import json
import re
import struct
import sys
import xml.etree.ElementTree as ET

TEXTURE_RE = re.compile(r"^(FS|IS|LIIK)_")
VERSION = b"\x00\x00\x2b\x52"
FIRST_KEY = struct.pack(">I", 36) + "channelInputConfig".encode("utf-16-be")


# ---------------------------------------------------------------- QDataStream reader
class QReader:
    """Minimal QVariant reader for the types VEP writes (Qt 5 type ids)."""

    FIXED = {7: 2, 14: 4, 15: 4, 19: 16, 20: 32, 21: 8, 22: 16, 25: 8, 26: 16, 67: 11}  # raw kept as hex

    def __init__(self, data):
        self.b = data

    def u32(self, p):
        return struct.unpack(">I", self.b[p:p + 4])[0], p + 4

    def qstring(self, p):
        n, p = self.u32(p)
        if n == 0xFFFFFFFF:
            return None, p
        return self.b[p:p + n].decode("utf-16-be"), p + n

    def qbytes(self, p):
        n, p = self.u32(p)
        if n == 0xFFFFFFFF:
            return None, p
        return self.b[p:p + n], p + n

    def qmap(self, p):
        n, p = self.u32(p)
        out = {}
        for _ in range(n):
            k, p = self.qstring(p)
            out[k], p = self.variant(p)
        return out, p

    def variant(self, p):
        t, p = self.u32(p)
        p += 1  # isNull flag
        if t == 127:  # user type: name (u32 length incl. NUL) then the value
            n, p = self.u32(p)
            name = self.b[p:p + n].rstrip(b"\0").decode()
            p += n
            if name == "QUuid":
                return {"QUuid": self.b[p:p + 16].hex()}, p + 16
            raise ValueError("unknown user type %s at 0x%x" % (name, p))
        if t == 1:
            return self.b[p] != 0, p + 1
        if t == 2:
            return struct.unpack(">i", self.b[p:p + 4])[0], p + 4
        if t == 3:
            return struct.unpack(">I", self.b[p:p + 4])[0], p + 4
        if t in (4, 5):
            return struct.unpack(">q" if t == 4 else ">Q", self.b[p:p + 8])[0], p + 8
        if t in (6, 135):  # double; VEP stores fader / plugin parameters as type 135
            return struct.unpack(">d", self.b[p:p + 8])[0], p + 8
        if t == 38:
            return struct.unpack(">f", self.b[p:p + 4])[0], p + 4
        if t == 10:
            return self.qstring(p)
        if t == 12:
            return self.qbytes(p)
        if t in (8, 28):  # QVariantMap, QVariantHash
            return self.qmap(p)
        if t == 9:
            n, p = self.u32(p)
            out = []
            for _ in range(n):
                v, p = self.variant(p)
                out.append(v)
            return out, p
        if t == 11:
            n, p = self.u32(p)
            out = []
            for _ in range(n):
                v, p = self.qstring(p)
                out.append(v)
            return out, p
        if t in self.FIXED:
            n = self.FIXED[t]
            return {"qtype": t, "hex": self.b[p:p + n].hex()}, p + n
        raise ValueError("unknown QVariant type %d at 0x%x" % (t, p))


def instances(path):
    """Yield (offset, root map) for every VEP instance block in the project file."""
    data = open(path, "rb").read()
    if data[:4] != b"VESP":
        raise SystemExit("not a VEP server project: %s" % path)
    r = QReader(data)
    for m in re.finditer(re.escape(VERSION + b"\x00\x00\x00") + b"." + re.escape(FIRST_KEY), data, re.S):
        root, _ = r.qmap(m.start() + 4)
        yield m.start(), root


def walk(node, parents=()):
    """Yield (channel map, tuple of parent titles) for the whole mixer tree."""
    if isinstance(node, dict):
        t = node.get("title")
        here = parents + ((t.strip(),) if isinstance(t, str) else ())
        if isinstance(t, str):
            yield node, parents
        for v in node.get("channels", []) or []:
            yield from walk(v, here)


# ---------------------------------------------------------------- plugin state
def spitfire_xml(chunk):
    i = chunk.find(b"<?xml")
    if i < 0:
        return None
    return chunk[i:].split(b"\0")[0].decode("utf-8", "replace")


def parse_spitfire(xml_text):
    root = ET.fromstring(xml_text)
    meta = root.find("META")
    out = {"format": root.tag, "patch": meta.get("name") if meta is not None else None,
           "patchVersion": meta.get("version") if meta is not None else None,
           "tags": meta.get("tags") if meta is not None else None,
           "modified": meta.get("modified") if meta is not None else None,
           "global": {}, "artics": [], "ccMap": {}, "paramValues": {}}
    artics = root.find("ARTICS")
    if artics is not None:
        for s in artics.findall("SETTING"):
            if s.get("id") in ("p_dynamicsVelocityMode", "p_velocityCurve", "p_midiChannel", "p_octave",
                               "p_dynamicSmooth", "p_voiceChoke", "p_syncToTempo", "p_shortRTMode"):
                out["global"][s.get("id")] = s.get("value")
        for a in artics.findall("ARTIC"):
            art = {"settings": {}, "mics": {}}
            for s in a.findall("SETTING"):
                k = s.get("id")
                if k.startswith(("a_name", "a_active", "a_odest", "t_", "r_", "i_", "s_")):
                    art["settings"][k] = s.get("value")
            mix = a.find("MIX")
            if mix is not None:
                for s in mix.findall("SETTING"):
                    kind, mic = s.get("id").split("_", 1)  # m_ level, e_ enabled, b_ bypass flag
                    d = art["mics"].setdefault(mic, {"micId": s.get("micId")})
                    d[{"m": "level", "e": "enabled", "b": "flag_b"}.get(kind, kind)] = float(s.get("value"))
            out["artics"].append(art)
    params = root.find("PARAMETERS")
    if params is not None:
        for p in params.findall("PARAM"):
            out["ccMap"][p.get("id")] = int(p.get("cc"))
            out["paramValues"][p.get("id")] = float(p.get("value"))
    return out


def parse_kontakt(chunk):
    strings = [m.group().decode() for m in re.finditer(rb"[\x20-\x7e]{6,}", chunk)]
    nki = [s for s in strings if ".nki" in s or "Samples_4TB" in s]
    return {"format": "Kontakt hsin/DSIN (compressed, not decoded)", "chunkBytes": len(chunk),
            "hsinBlocks": chunk.count(b"hsin"), "plainHints": nki[:4],
            "note": "mic levels, CC assignments and the loaded .nki live inside the compressed Kontakt/KSP state"}


# ---------------------------------------------------------------- extraction
def fader(ch):
    p = ch.get("parameters", {}) or {}
    pan = next((f for f in ch.get("postFxPlugins", []) or [] if f.get("pluginName") == "Vienna Stereo Pan"), None)
    out = {"volume": p.get("Volume"), "balance": p.get("Balance"), "mute": p.get("Mute"), "solo": p.get("Solo")}
    if pan:
        out["stereoPan"] = {"center": pan["parameters"].get("Center"), "width": pan["parameters"].get("Width")}
    inserts = [f.get("pluginName") for f in ch.get("fxPlugins", []) or [] if f.get("pluginName")]
    if inserts:
        out["inserts"] = inserts
    return out


def texture_group(title):
    if title.startswith("FS_"):
        return "FS"
    if title.startswith("IS_"):
        return "IS"
    if title.startswith("LIIK_HS"):
        return "LIIK_HS"
    if title.startswith("LIIK_LS"):
        return "LIIK_LS"
    return None


def extract(path):
    result = {"source": path, "instances": [], "channels": []}
    for off, root in instances(path):
        name = root.get("name") or root.get("title")
        allch = list(walk(root))
        by_index = {c.get("index"): c for c, _ in allch if isinstance(c.get("index"), int)}
        texture = [(c, par) for c, par in allch if TEXTURE_RE.match(c["title"].strip())]
        result["instances"].append({"offset": off, "name": name, "channels": len(allch), "textureChannels": len(texture)})
        for c, parents in texture:
            title = c["title"].strip()
            bus = by_index.get(c.get("output"))
            row = {"instance": name, "title": title, "group": texture_group(title), "parents": list(parents),
                   "vepIndex": c.get("index"), "midiPort": c.get("midiPort"), "midiChannel": c.get("midiChannel"),
                   "midiPortName": c.get("midiPortName"), "midiTranspose": c.get("midiTranspose"),
                   "keyRanges": c.get("keyRanges"),
                   "outputBus": bus["title"].strip() if bus else c.get("output"),
                   "outputBusFader": fader(bus) if bus else None,
                   "pluginOutputPair": c.get("inputChannelOutput"),
                   "fader": fader(c)}
            pd = c.get("pluginData")
            if pd:
                chunk = pd.get("chunk") or b""
                row["plugin"] = {"name": pd.get("pluginName"), "vendor": pd.get("manufacturerName"),
                                 "provider": pd.get("providerId"), "id": pd.get("pluginId"),
                                 "outChCfg": pd.get("outChCfg"), "chunkBytes": len(chunk)}
                xml_text = spitfire_xml(chunk)
                row["state"] = parse_spitfire(xml_text) if xml_text else parse_kontakt(chunk)
            else:
                row["plugin"] = None
                src = by_index.get(c.get("input")) if (c.get("input") or -1) >= 0 else None
                if src is not None:
                    row["kind"] = "mic"  # takes another plugin output pair of the instrument channel
                    row["fedBy"] = src["title"].strip()
                elif "channels" in c:
                    row["kind"] = "folder"
                else:
                    row["kind"] = "bus"  # group/bus channel fed by the instrument and mic channels
                    row["vepOutput"] = c.get("output")
            if pd:
                row["kind"] = "instrument"
            result["channels"].append(row)
    return result


# ---------------------------------------------------------------- report
def fmt(v, nd=2):
    return "-" if v is None else (("%." + str(nd) + "f") % v if isinstance(v, float) else str(v))


def summary(res):
    lines = []
    for inst in res["instances"]:
        lines.append("instance %r: %d channels, %d texture channels" % (inst["name"], inst["channels"], inst["textureChannels"]))
    for row in res["channels"]:
        st = row.get("state") or {}
        if st.get("artics"):
            a = st["artics"][0]
            mics = " ".join("%s=%s%s" % (k, fmt(v.get("level")), "" if v.get("enabled") else "(off)") for k, v in a["mics"].items())
            s = a["settings"]
            lines.append("%-24s %-7s port %s ch %s | %s | mics %s | dyn %s expr %s rev %s | cc %s" % (
                row["title"], row["group"], row["midiPort"], row["midiChannel"], st["patch"], mics,
                fmt(float(s.get("i_dynamics", "nan"))), fmt(float(s.get("i_expression", "nan"))),
                fmt(float(s.get("i_reverb", "nan"))),
                ",".join("%s:%d" % (k, v) for k, v in st["ccMap"].items() if v >= 0)))
        elif row.get("plugin"):
            lines.append("%-24s %-7s port %s ch %s | %s %d B (Kontakt, compressed) -> bus %s" % (
                row["title"], row["group"], row["midiPort"], row["midiChannel"], row["plugin"]["name"],
                row["plugin"]["chunkBytes"], row["outputBus"]))
        elif row["kind"] == "folder":
            continue
        elif row["kind"] == "bus":
            sp = row["fader"].get("stereoPan") or {}
            lines.append("%-24s %-7s bus -> VEP output %s | vol %s pan centre %s width %s" % (
                row["title"], row["group"], row["vepOutput"], fmt(row["fader"]["volume"]),
                fmt(sp.get("center")), fmt(sp.get("width"))))
        else:
            sp = row["fader"].get("stereoPan") or {}
            lines.append("%-24s %-7s mic channel <- %s pair %s -> bus %s | vol %s pan c %s w %s" % (
                row["title"], row["group"], row["fedBy"], row["pluginOutputPair"], row["outputBus"],
                fmt(row["fader"]["volume"]), fmt(sp.get("center")), fmt(sp.get("width"))))
    return "\n".join(lines)


PLUGINS = {
    "Originals - Cinematic Frozen Strings": {
        "format": "VST3", "fileOrIdentifier": "/Library/Audio/Plug-Ins/VST3/Originals - Cinematic Frozen Strings.vst3",
        "name": "Originals - Cinematic Frozen Strings", "manufacturer": "Spitfire Audio",
        "uid": "VST3-Originals - Cinematic Frozen Strings-276a6405-a804e805"},
    "Originals - Intimate Strings": {
        "format": "VST3", "fileOrIdentifier": "/Library/Audio/Plug-Ins/VST3/Originals - Intimate Strings.vst3",
        "name": "Originals - Intimate Strings", "manufacturer": "Spitfire Audio",
        "uid": "VST3-Originals - Intimate Strings-80b70569-afa025b6"},
    "Kontakt 8": {
        "format": "VST3", "fileOrIdentifier": "/Library/Audio/Plug-Ins/VST3/Kontakt 8.vst3", "name": "Kontakt 8",
        "manufacturer": "Native Instruments", "uid": "VST3-Kontakt 8-8f613ba1-f852a294"},
}
JB64 = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+"  # JUCE MemoryBlock::toBase64Encoding


def jb64_encode(b):
    bits = len(b) * 8
    out = []
    for start in range(0, bits, 6):
        v = 0
        for i in range(6):
            bit = start + i
            if bit < bits and b[bit >> 3] & (1 << (bit & 7)):
                v |= 1 << i
        out.append(JB64[v])
    return "%d.%s" % (len(b), "".join(out))


def component_state(plugin_name, chunk):
    if chunk[0xc0:0xc4] == b"VC2!":  # Spitfire (JUCE) plugin
        n = struct.unpack(">I", chunk[0xbc:0xc0])[0]
        return chunk[0xc0:0xc0 + n]
    if chunk[28:32] == b"hsin":  # Kontakt
        n = struct.unpack("<I", chunk[16:20])[0]
        return chunk[16:16 + n]
    raise ValueError("unknown chunk layout for %s" % plugin_name)


def build_state(path, title, dst, token):
    for _, root in instances(path):
        for c, _ in walk(root):
            if c["title"].strip() == title and c.get("pluginData"):
                pd = c["pluginData"]
                comp = component_state(pd["pluginName"], pd.get("chunk") or b"")
                xml = ('<?xml version="1.0" encoding="UTF-8"?> <VST3PluginState><IComponent>' + jb64_encode(comp)
                       + "</IComponent><IEditController>0.</IEditController></VST3PluginState>")
                payload = xml.encode()
                blob = b"VC2!" + struct.pack("<I", len(payload)) + payload + b"\x00"
                d = {"token": token, "plugin": PLUGINS[pd["pluginName"]],
                     "stateBase64": base64.b64encode(blob).decode(), "sha256": hashlib.sha256(blob).hexdigest(),
                     "savedAt": "1970-01-01T00:00:00.000Z", "source": {"vep": path, "channel": title}}
                json.dump(d, open(dst, "w"), indent=2)
                return len(comp)
    raise SystemExit("channel not found: %s" % title)


def _bytes_safe(o):
    if isinstance(o, bytes):
        return {"bytes": len(o)}
    raise TypeError(type(o))


if __name__ == "__main__":
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    cmd, path = sys.argv[1], sys.argv[2]
    if cmd == "xml":
        for off, root in instances(path):
            for c, _ in walk(root):
                if c["title"].strip() == sys.argv[3] and c.get("pluginData"):
                    print(spitfire_xml(c["pluginData"].get("chunk") or b"") or "(no Spitfire XML)")
                    raise SystemExit(0)
        raise SystemExit("channel not found: %s" % sys.argv[3])
    if cmd == "build":
        n = build_state(path, sys.argv[3], sys.argv[4], sys.argv[5])
        print("%s component %d B -> %s" % (sys.argv[3], n, sys.argv[4]))
        raise SystemExit(0)
    res = extract(path)
    if cmd == "json":
        json.dump(res, open(sys.argv[3], "w"), indent=1, default=_bytes_safe)
        print("%d texture channels -> %s" % (len(res["channels"]), sys.argv[3]))
    else:
        print(summary(res))
