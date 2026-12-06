#!/usr/bin/env python3
"""Independent reference implementation of the placement rule (spec section 04).

Used to cross-check the C++ ring: the unit tests embed vectors produced by this
script, and tests/integration/t02_placement.sh compares `file-client locate`
output against it.

Usage:
  ring_reference.py <cluster.json> <key> [<key> ...]    -> "key<TAB>A,B,C"
  ring_reference.py --vectors <cluster.json>            -> C++ test-vector lines
"""
import bisect
import hashlib
import json
import sys


def H(text: str) -> int:
    return int.from_bytes(hashlib.sha256(text.encode("utf-8")).digest()[:8], "big")


def build_ring(cfg):
    tokens = []
    for node in cfg["nodes"]:
        for i in range(cfg.get("virtual_nodes", 64)):
            tokens.append((H(f"node:{node['id']}:{i}"), node["id"], i))
    tokens.sort()  # position, then node id, then index
    return tokens


def owners(tokens, key, rf=3):
    positions = [t[0] for t in tokens]
    start = bisect.bisect_left(positions, H("file:" + key))
    if start == len(tokens):
        start = 0
    out = []
    for step in range(len(tokens)):
        nid = tokens[(start + step) % len(tokens)][1]
        if nid not in out:
            out.append(nid)
            if len(out) == rf:
                break
    return out


def main(argv):
    if len(argv) >= 3 and argv[1] == "--vectors":
        cfg = json.load(open(argv[2]))
        tokens = build_ring(cfg)
        keys = ["reports/report.pdf", "a", "hello.txt", "photos/2024/cat.jpg", "Ünïcødé/κλειδί",
                "x" * 512, "data/0", "data/1", "data/2", "data/3"]
        for k in keys:
            shown = k if len(k) < 40 else k[:3] + "...(" + str(len(k)) + ")"
            print(f'  // {shown}')
            print(f'  {{"{k}", 0x{H("file:" + k):016x}ULL, {{"' + '", "'.join(owners(tokens, k)) + '"}},')
        print(f"  // H(\"node:A:0\") = 0x{H('node:A:0'):016x}")
        print(f"  // first token = 0x{tokens[0][0]:016x} {tokens[0][1]}:{tokens[0][2]}")
        print(f"  // last token  = 0x{tokens[-1][0]:016x} {tokens[-1][1]}:{tokens[-1][2]}")
        return 0
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    cfg = json.load(open(argv[1]))
    tokens = build_ring(cfg)
    for k in argv[2:]:
        print(k + "\t" + ",".join(owners(tokens, k, cfg.get("replication_factor", 3))))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
