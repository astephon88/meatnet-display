"""MeatNet node UART frames, decoded the way core/src/protocol.cpp does.

Shared by trace_report.py (notifications logged by meatnet-trace) and
sniff_report.py (ATT payloads from a sniffer capture).

Frame: CA FE, CRC16-CCITT (LE, over the rest), type (0x80 = response),
request ID (u32 LE), [response ID (u32), success (u8)], payload length (u8),
payload.
"""
import struct

SYNC = b"\xca\xfe"
NAMES = {
    0x40: "device connected", 0x41: "device disconnected", 0x42: "read node list",
    0x43: "read topology", 0x44: "read probe list", 0x45: "probe status",
    0x46: "probe firmware", 0x47: "probe hardware", 0x48: "probe model",
    0x49: "heartbeat", 0x4A: "associate node", 0x4B: "sync thermometer list",
    0x60: "gauge status", 0x61: "gauge 0x61", 0x62: "gauge logs", 0x70: "engine status",
    0x73: "read linked devices", 0x74: "read unlinked devices", 0x75: "link device",
    0x76: "unlink device", 0x77: "device linked", 0x78: "device unlinked",
    0x79: "set proximity linking", 0x7A: "read proximity linking", 0x7B: "sync link table",
    0x80: "display status",
}
PRODUCTS = {1: "probe", 2: "node", 3: "gauge", 4: "display", 5: "booster", 6: "engine"}


def crc16(data, crc=0xFFFF):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def serial10(b):
    raw = b.split(b"\0", 1)[0]
    return raw.decode() if raw and all(0x20 <= c < 0x7F for c in raw) else b.hex()


def probe_serial(b4):
    return "%08X" % struct.unpack("<I", b4)[0]


def split(buf):
    """(frames, rest): complete CRC-valid frames from a byte stream."""
    frames, i, n = [], 0, len(buf)
    while True:
        i = buf.find(SYNC, i)
        if i < 0:
            return frames, (buf[-1:] if buf.endswith(b"\xca") else b"")
        if i + 5 > n:
            break
        mtype = buf[i + 4]
        resp = bool(mtype & 0x80)
        hdr = 15 if resp else 10
        if i + hdr > n:
            break
        end = i + hdr + buf[i + hdr - 1]
        if end > n:
            break
        if crc16(buf[i + 4:end]) != struct.unpack_from("<H", buf, i + 2)[0]:
            i += 1
            continue
        f = {"type": mtype & 0x7F, "resp": resp, "rid": struct.unpack_from("<I", buf, i + 5)[0],
             "len": end - i, "payload": buf[i + hdr:end]}
        if resp:
            f["success"] = buf[i + 13] != 0
        f.update(describe(f))
        frames.append(f)
        i = end
    return frames, buf[i:]


def describe(f):
    """Who a frame is about, and its hop count, where the type carries them."""
    p, t = f["payload"], f["type"]
    if f["resp"]:
        if t == 0x42 and len(p) >= 4:      # page, pages, total, count, then (number, type, serial10)
            nodes = []
            for k in range(p[3]):
                off = 4 + 12 * k
                if off + 12 <= len(p):
                    nodes.append("#%d %s %s" % (p[off], PRODUCTS.get(p[off + 1], p[off + 1]),
                                                serial10(p[off + 2:off + 12])))
            return {"nodes": nodes}
        if t == 0x43 and len(p) >= 22:     # number, type, serial10, inbound and outbound (n, 4 x (number, rssi))
            def conns(off):
                n = p[off]
                return ["#%d %ddBm" % (p[off + 1 + 2 * k], struct.unpack("b", p[off + 2 + 2 * k:off + 3 + 2 * k])[0])
                        for k in range(min(n, 4))]
            return {"origin": serial10(p[2:12]), "number": p[0], "origin_type": PRODUCTS.get(p[1], p[1]),
                    "inbound": conns(12), "outbound": conns(21)}
        return {}
    if t == 0x49 and len(p) >= 19:
        recs = []
        for k in range(4):
            off = 19 + 13 * k
            if off + 13 <= len(p) and p[off + 11] & 1:
                pt = p[off + 10]
                s = probe_serial(p[off:off + 4]) if pt == 1 else serial10(p[off:off + 10])
                recs.append("%s:%s" % (PRODUCTS.get(pt, pt), s))
        return {"origin": serial10(p[0:10]), "origin_type": PRODUCTS.get(p[16], p[16]), "hops": p[17],
                "inbound": bool(p[18]), "records": recs}
    if t == 0x45 and len(p) >= 99:
        return {"origin": probe_serial(p[0:4]), "hops": (p[52] & 3) + 1}
    if t in (0x60, 0x70) and len(p) >= 10:
        return {"origin": serial10(p[0:10])}
    if t in (0x40, 0x41) and len(p) >= 15:
        pt = p[0]
        return {"origin": probe_serial(p[1:5]) if pt == 1 else serial10(p[5:15]),
                "origin_type": PRODUCTS.get(pt, pt)}
    if t == 0x4B and len(p) >= 6:
        return {"origin": p[0:6].hex()}
    return {}


def name(t):
    return NAMES.get(t, "0x%02X" % t)
