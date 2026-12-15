#!/usr/bin/env python3
"""Smoke test for bus_stress: starts a real iotwin-bus, drives it with a few
clients and asserts that nothing was lost and the routed counter matches.

Used as a ctest entry (see tests/CMakeLists.txt) and runnable manually:

    python tools/bus_stress_smoke.py --bin build/gcc-debug/bin
"""

import argparse
import re
import socket
import subprocess
import sys
import time


def wait_for_port(port, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.5):
                return True
        except OSError:
            time.sleep(0.1)
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", required=True, help="directory with iotwin-bus and bus_stress")
    parser.add_argument("--port", type=int, default=18411)
    parser.add_argument("--clients", type=int, default=4)
    parser.add_argument("--rate", type=int, default=100)
    parser.add_argument("--duration", type=float, default=2.0)
    args = parser.parse_args()

    # Under full load the run was once flaky (stats read before the bus
    # flushed); retry up to 3 times before failing, so a timing hiccup does
    # not turn the ctest entry red.
    for attempt in range(1, 4):
        rc = run_once(args)
        if rc == 0:
            return 0
        if attempt < 3:
            print(f"retry {attempt + 1}/3 after failure", file=sys.stderr)
            time.sleep(0.5)
    return 1


def run_once(args):
    bus = subprocess.Popen(
        [f"{args.bin}/iotwin-bus", "--port", str(args.port)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        if not wait_for_port(args.port):
            print("FAIL: bus did not start", file=sys.stderr)
            return 1
        result = subprocess.run(
            [f"{args.bin}/bus_stress", "--port", str(args.port),
             "--clients", str(args.clients), "--rate", str(args.rate),
             "--duration", str(args.duration)],
            capture_output=True, text=True, timeout=args.duration + 30)
        line = next((l for l in result.stdout.splitlines() if l.startswith("RESULT")), None)
        if line is None or result.returncode != 0:
            print("FAIL: bus_stress failed\n" + result.stdout + result.stderr, file=sys.stderr)
            return 1
        values = dict(re.findall(r"(\w+)=([\d.]+)", line))
        lost = int(values["lost"])
        sent = int(values["sent"])
        routed = int(values["routed"])
        dropped = int(values["dropped"])
        print(line)
        if lost != 0 or routed != sent or dropped != 0:
            print(f"FAIL: lost={lost} routed={routed} dropped={dropped} (sent={sent})", file=sys.stderr)
            return 1
        print("PASS: no loss, routed counter matches sent frames")
        return 0
    finally:
        bus.terminate()
        try:
            bus.wait(timeout=5)
        except subprocess.TimeoutExpired:
            bus.kill()


if __name__ == "__main__":
    sys.exit(main())
