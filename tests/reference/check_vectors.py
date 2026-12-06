#!/usr/bin/env python3
"""CTest helper: confirm the Python reference agrees with the vectors embedded
in tests/unit/test_config_ring_key.cpp (independent cross-implementation check)."""
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ring_reference import H, build_ring, owners  # noqa: E402


def main(root):
    cfg = json.load(open(os.path.join(root, "config", "cluster.host.json")))
    tokens = build_ring(cfg)
    src = open(os.path.join(root, "tests", "unit", "test_config_ring_key.cpp"), encoding="utf-8").read()
    pattern = re.compile(r'\{"([^"\\]*)", (0x[0-9a-f]{16})ULL, V\(\{([^}]*)\}\)\}')
    checked = 0
    for key, pos, own in pattern.findall(src):
        expect = [o.strip().strip('"') for o in own.split(",")]
        if H("file:" + key) != int(pos, 16):
            print(f"position mismatch for {key!r}")
            return 1
        if owners(tokens, key) != expect:
            print(f"owner mismatch for {key!r}: {owners(tokens, key)} vs {expect}")
            return 1
        checked += 1
    long_key = "x" * 512
    if H("file:" + long_key) != 0x2A7E5EBBFDC1FB47 or owners(tokens, long_key) != ["A", "C", "B"]:
        print("512-byte key vector mismatch")
        return 1
    if checked < 8:
        print(f"only {checked} vectors found; pattern broken?")
        return 1
    print(f"{checked + 1} placement vectors agree with the Python reference")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "."))
