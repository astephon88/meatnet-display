#!/usr/bin/env python3
"""Summarise MeatNet traffic in an nRF Sniffer capture (see docs/sniffing.md).

    tools/sniff_report.py capture.pcapng [--frames]

Runs tshark, then per connection and direction reports:
  - connection parameters from CONNECT_IND / updates,
  - ATT: write commands vs requests, notifications, reads; payload sizes;
    MeatNet frames per write/notification and frame types with intervals,
  - link layer: data packets per connection event, retransmissions (the
    same SN sent again because the peer didn't acknowledge it), and runs of
    retransmissions longer than 1 s ("stalls") with what was sent just before.

Field names are those of Wireshark's nordic_ble and btle dissectors; check
them against `tshark -G fields` if a column comes back empty.
"""
import collections
import statistics
import subprocess
import sys

import meatnet_frames as mf

FIELDS = [
    "frame.time_relative", "btle.access_address", "nordic_ble.direction", "nordic_ble.event_counter",
    "btle.data_header.llid", "btle.data_header.sequence_number", "btle.data_header.next_expected_sequence_number",
    "btle.data_header.more_data", "btle.data_header.length", "btatt.opcode", "btatt.handle", "btatt.value",
    "btle.control_opcode", "btle.advertising_header.pdu_type", "btle.initiator_address",
    "btle.advertising_address", "btle.link_layer_data.access_address", "btle.link_layer_data.interval",
    "btle.link_layer_data.latency", "btle.link_layer_data.timeout",
]
ATT = {0x52: "write cmd", 0x12: "write req", 0x13: "write rsp", 0x1B: "notify", 0x1D: "indicate",
       0x0A: "read req", 0x0B: "read rsp", 0x02: "mtu req", 0x03: "mtu rsp", 0x01: "error"}


def num(s, base=10):
    s = s.split(",")[0]
    if not s:
        return None
    try:
        return int(s, 16) if s.startswith("0x") else int(s, base)
    except ValueError:
        return None


def gaps_text(ts):
    g = sorted(int((b - a) * 1000) for a, b in zip(ts, ts[1:]))
    if not g:
        return "-"
    return "min %d  median %d  max %d ms" % (g[0], statistics.median(g), g[-1])


def main():
    cap = sys.argv[1]
    show = "--frames" in sys.argv
    cmd = ["tshark", "-r", cap, "-T", "fields", "-E", "separator=\t", "-E", "occurrence=a"]
    for f in FIELDS:
        cmd += ["-e", f]
    rows = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout.splitlines()

    conns = {}                          # access address -> info
    Dir = lambda: {"att": collections.Counter(), "sizes": [], "per_write": collections.Counter(),
                   "types": collections.defaultdict(list), "rest": b"", "retx": 0, "data": 0,
                   "last": None, "retx_since": None, "stalls": [], "recent": collections.deque(maxlen=5)}
    for r in rows:
        v = dict(zip(FIELDS, r.split("\t") + [""] * len(FIELDS)))
        t = float(v["frame.time_relative"] or 0)
        if v["btle.link_layer_data.access_address"]:             # CONNECT_IND
            aa = v["btle.link_layer_data.access_address"].split(",")[0]
            conns[aa] = {"central": v["btle.initiator_address"], "peripheral": v["btle.advertising_address"],
                         "params": "interval %s (x1.25 ms), latency %s, timeout %s (x10 ms)" % (
                             v["btle.link_layer_data.interval"], v["btle.link_layer_data.latency"],
                             v["btle.link_layer_data.timeout"]),
                         "events": collections.defaultdict(lambda: [0, 0]), "dirs": collections.defaultdict(Dir),
                         "updates": []}
            continue
        aa = v["btle.access_address"].split(",")[0]
        if aa not in conns or not v["btle.data_header.llid"]:
            continue
        c = conns[aa]
        to_periph = v["nordic_ble.direction"] in ("1", "True", "true")
        d = c["dirs"]["central->peripheral" if to_periph else "peripheral->central"]
        if v["btle.control_opcode"]:
            c["updates"].append((t, v["btle.control_opcode"]))
        length = num(v["btle.data_header.length"]) or 0
        sn = num(v["btle.data_header.sequence_number"])
        ev = num(v["nordic_ble.event_counter"])
        if length:
            d["data"] += 1
            if ev is not None:
                c["events"][ev][0 if to_periph else 1] += 1
            # The same SN with data again = a retransmission: the peer didn't acknowledge it.
            if d["last"] is not None and sn == d["last"]:
                d["retx"] += 1
                if d["retx_since"] is None:
                    d["retx_since"] = t
            else:
                if d["retx_since"] is not None and t - d["retx_since"] > 1.0:
                    d["stalls"].append((d["retx_since"], t, list(d["recent"])))
                d["retx_since"] = None
            d["last"] = sn
        op = num(v["btatt.opcode"], 16)
        if op is None:
            continue
        d["att"][ATT.get(op, "0x%02X" % op)] += 1
        value = bytes.fromhex(v["btatt.value"].replace(":", "")) if v["btatt.value"] else b""
        if op in (0x52, 0x12, 0x1B) and value:
            d["sizes"].append(len(value))
            frames, d["rest"] = mf.split(d["rest"] + value)
            d["per_write"][len(frames)] += 1
            for f in frames:
                d["types"][(f["type"], f["resp"])].append(t)
                d["recent"].append("%s%s" % (mf.name(f["type"]), " rsp" if f["resp"] else ""))
                if show:
                    print("%9.3f %s %s %s%s rid=%08x %s" % (t, aa, ATT.get(op), mf.name(f["type"]),
                                                          " rsp" if f["resp"] else "", f["rid"],
                                                          {k: f[k] for k in ("origin", "hops") if k in f}))
        elif op == 0x0A:
            d["recent"].append("ATT read")

    for aa, c in conns.items():
        print("\n== connection %s: central %s -> peripheral %s" % (aa, c["central"], c["peripheral"]))
        print("  CONNECT_IND: %s; %d LL control PDUs (opcodes %s)" % (
            c["params"], len(c["updates"]), sorted({u[1] for u in c["updates"]})))
        per_ev = collections.Counter(tuple(x) for x in c["events"].values())
        print("  data packets per connection event (to peripheral, to central): %s" %
              dict(per_ev.most_common(8)))
        for name, d in c["dirs"].items():
            print("  -- %s: %d data packets, %d retransmitted" % (name, d["data"], d["retx"]))
            print("     ATT: %s" % dict(d["att"]))
            if d["sizes"]:
                print("     payload bytes: median %d, max %d" % (statistics.median(d["sizes"]), max(d["sizes"])))
                print("     MeatNet frames per write/notification: %s" % dict(sorted(d["per_write"].items())))
            for (ft, resp), ts in sorted(d["types"].items()):
                print("     %-26s %5d  gaps %s" % (mf.name(ft) + (" rsp" if resp else ""), len(ts), gaps_text(ts)))
            for a, b, recent in d["stalls"]:
                print("     STALL %.1f-%.1f s (%.1f s retransmitting); before it: %s" % (a, b, b - a, recent))


if __name__ == "__main__":
    main()
