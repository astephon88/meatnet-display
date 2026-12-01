#!/usr/bin/env python3
"""Summarise a meatnet-trace log: what each node sends a linked node.

    tools/trace_report.py trace.jsonl [--frames]

Per source: frame types with counts, rates and intervals; frames per
notification and bytes per notification against the MTU (0 frames = a frame that continues in the
next notification); relayed frames
(origin != the node itself) with hop counts; link events and topology
answers. --frames lists every decoded frame.
"""
import collections
import json
import statistics
import sys

import meatnet_frames as mf


def stats(xs):
    if not xs:
        return "-"
    xs = sorted(xs)
    p95 = xs[min(len(xs) - 1, int(len(xs) * 0.95))]
    return "min %d  median %d  p95 %d  max %d ms" % (xs[0], statistics.median(xs), p95, xs[-1])


def main():
    path = sys.argv[1]
    show = "--frames" in sys.argv
    lines = [json.loads(l) for l in open(path) if l.strip()]
    if not lines:
        sys.exit("empty log")
    t0, t1 = lines[0]["t"], lines[-1]["t"]
    rest, mtu = collections.defaultdict(bytes), {}
    per_type = collections.defaultdict(list)            # (src, type, resp) -> [t]
    per_note = collections.defaultdict(collections.Counter)   # src -> frames per notification
    note_bytes = collections.defaultdict(list)
    note_times = collections.defaultdict(list)
    relays = collections.defaultdict(collections.Counter)    # src -> (type, origin, hops) count
    events, answers = [], []

    for e in lines:
        ev, src = e.get("ev"), e.get("src")
        if ev in ("start", "open", "link", "stop", "advert"):
            if ev == "link":
                mtu[src] = e.get("mtu", 23)
            if ev != "advert":
                events.append(e)
            continue
        if ev == "log":
            continue
        if ev != "rx" or e.get("sub") != "uart":
            continue
        data = bytes.fromhex(e["hex"])
        frames, rest[src] = mf.split(rest[src] + data)
        per_note[src][len(frames)] += 1
        note_bytes[src].append(len(data))
        note_times[src].append(e["t"])
        for f in frames:
            per_type[(src, f["type"], f["resp"])].append(e["t"])
            origin = f.get("origin")
            if origin and origin != src and f["type"] in (0x49, 0x45, 0x60, 0x70, 0x40, 0x41):
                relays[src][(f["type"], origin, f.get("hops"))] += 1
            if f["resp"]:
                answers.append((e["t"], src, f))
            if show:
                print("%8.1f %s %s%s rid=%08x len=%d %s" % (
                    (e["t"] - t0) / 1000, src, mf.name(f["type"]), " rsp" if f["resp"] else "", f["rid"],
                    f["len"], {k: v for k, v in f.items() if k in ("origin", "origin_type", "hops", "records")}))

    mins = max((t1 - t0) / 60000, 1e-9)
    print("Trace %s: %.1f min" % (path, mins))
    for e in events:
        if e["ev"] in ("start", "stop"):
            continue
        print("  %8.1f s  %s %s %s" % ((e["t"] - t0) / 1000, e.get("src", ""), e["ev"],
                                         " ".join(str(e[k]) for k in ("state", "params", "addr") if k in e)))
    for src in sorted(note_times):
        print("\n== %s (MTU %s)" % (src, mtu.get(src, "?")))
        print("  notifications: %d, gaps %s" % (len(note_times[src]),
                                               stats([b - a for a, b in zip(note_times[src], note_times[src][1:])])))
        print("  frames per notification: %s" % dict(sorted(per_note[src].items())))
        nb = note_bytes[src]
        print("  bytes per notification: median %d, max %d (MTU-3 = %s)" % (
            statistics.median(nb), max(nb), mtu.get(src, 23) - 3 if src in mtu else "?"))
        print("  frame types:")
        for (s, t, r), ts in sorted(per_type.items()):
            if s != src:
                continue
            gaps = [b - a for a, b in zip(ts, ts[1:])]
            print("    %-26s %5d  %6.1f/min  gaps %s" % (mf.name(t) + (" rsp" if r else ""), len(ts),
                                                       len(ts) / mins, stats(gaps)))
        if relays[src]:
            print("  frames about other devices (relayed or reported):")
            for (t, origin, hops), n in sorted(relays[src].items(), key=lambda kv: -kv[1]):
                print("    %-20s from %-12s hops %-4s %5d" % (mf.name(t), origin, hops, n))
    if answers:
        print("\n== responses (topology etc.)")
        for t, src, f in answers:
            info = {k: v for k, v in f.items() if k in ("nodes", "origin", "number", "inbound", "outbound")}
            print("  %8.1f s %s %s ok=%s %s" % ((t - t0) / 1000, src, mf.name(f["type"]), f.get("success"),
                                              info or f["payload"].hex()))
    print("\nNote: this host's links run at <= 50 ms (BlueZ limit), not the 500 ms nodes use"
          " with each other; per-notification packing may differ from a 500 ms link.")


if __name__ == "__main__":
    main()
