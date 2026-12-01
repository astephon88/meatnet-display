#!/usr/bin/env python3
"""Which frames of a meatnet-trace --pack-test the node read.

    tools/pack_report.py pack.jsonl

For every request written (grouped by test: separate, packed3, split), shows
whether an answer with its request ID came back, and from which links, and
whether another node passed the request on (an echo with the same ID).
"""
import json
import sys

import meatnet_frames as mf


def main():
    lines = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
    t0 = lines[0]["t"]
    # A split frame is whole only in the joined bytes of its test.
    by_test = {}
    for e in lines:
        if e.get("ev") == "tx" and e.get("test"):
            by_test.setdefault(e["test"], b"")
            by_test[e["test"]] += bytes.fromhex(e["hex"])
    rids = {}
    for test, data in by_test.items():
        for f in mf.split(data)[0]:
            rids[f["rid"]] = test
    answers, echoes, rest = {}, {}, {}
    for e in lines:
        if e.get("ev") != "rx" or e.get("sub") != "uart":
            continue
        frames, rest[e["src"]] = mf.split(rest.get(e["src"], b"") + bytes.fromhex(e["hex"]))
        for f in frames:
            if f["rid"] in rids and f["type"] in (0x03, 0x42):
                (answers if f["resp"] else echoes).setdefault(f["rid"], []).append(
                    "%s@%.1fs" % (e["src"], (e["t"] - t0) / 1000))
    target = next((e["src"] for e in lines if e.get("ev") == "tx"), "?")
    print("Requests written to %s:" % target)
    for rid, test in rids.items():
        print("  %-9s rid %08x  answered: %-40s passed on: %s" % (
            test, rid, ", ".join(answers.get(rid, [])) or "NO", ", ".join(echoes.get(rid, [])) or "-"))
    ready = {}
    for e in lines:
        if e.get("ev") == "link":
            if e["state"] == "ready":
                ready[e["src"]] = ready.get(e["src"], 0) + 1
    print("times each link became ready (more than 1 = it dropped): %s" % ready)


if __name__ == "__main__":
    main()
