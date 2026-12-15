#!/usr/bin/env python3
"""CTest guard for perf_suite.parse_elsim: runs elsim_bench and checks that
the solves_skipped counter and the house metrics survive the parse."""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from perf_suite import parse_elsim

def main(argv):
    bench = argv[1]
    out = subprocess.run([bench, "--steps", "3"], capture_output=True, text=True,
                         timeout=120).stdout
    entry = parse_elsim(out)
    assert entry.get("devices", 0) > 0, "house metrics missing"
    skipped = entry.get("solves_skipped")
    assert isinstance(skipped, int) and skipped >= 1, f"solves_skipped not parsed: {entry}"
    print(f"perf_parse ok: devices={entry['devices']} solves_skipped={skipped}")
    return 0

if __name__ == "__main__":
    sys.exit(main(sys.argv))
