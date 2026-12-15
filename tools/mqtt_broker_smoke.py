#!/usr/bin/env python3
"""Smoke test for the TCP mqtt_broker: starts a real broker, connects three
raw-socket clients and asserts routing, retain and wildcard behaviour."""

import argparse
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time


def enc(varlen):
    out = b""
    while True:
        b = varlen % 128
        varlen //= 128
        if varlen:
            b |= 0x80
        out += bytes([b])
        if not varlen:
            return out


def packet(type_flags, body):
    return bytes([type_flags]) + enc(len(body)) + body


def connect(client_id):
    body = struct.pack("!H4sBBH", 4, b"MQTT", 4, 0, 60)
    body += struct.pack("!H%ds" % len(client_id), len(client_id), client_id.encode())
    return packet(0x10, body)


def subscribe(filter_, pid):
    return packet(0x82, struct.pack("!H", pid) + struct.pack("!H%dsB" % len(filter_), len(filter_), filter_.encode(), 0))


def publish(topic, payload, retain=0):
    return packet(0x30 | (8 if retain else 0),
                  struct.pack("!H%ds" % len(topic), len(topic), topic.encode()) + payload)


def read_packet(sock, timeout=2.0):
    sock.settimeout(timeout)
    hdr = sock.recv(1)
    if not hdr:
        return None
    varlen = 0
    mult = 1
    while True:
        b = sock.recv(1)[0]
        varlen += (b & 0x7F) * mult
        mult *= 128
        if not (b & 0x80):
            break
    body = b""
    while len(body) < varlen:
        body += sock.recv(varlen - len(body))
    return hdr[0] >> 4, hdr[0] & 0xF, body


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
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--bin", required=True)
    ap.add_argument("--port", type=int, default=18412)
    ap.add_argument("--sim", default=None, help="optional iotwin-sim executable for the --broker step")
    ap.add_argument("--data", default="data", help="data directory for the --sim step")
    args = ap.parse_args()

    broker = subprocess.Popen([f"{args.bin}/mqtt_broker", "--port", str(args.port)],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        if not wait_for_port(args.port):
            print("FAIL: broker did not start", file=sys.stderr)
            return 1

        # A subscribes to the wildcard, B publishes live + retained, C picks up
        # the retained message.
        a = socket.create_connection(("127.0.0.1", args.port))
        a.sendall(connect("a") + subscribe("iotwin/events/#", 1))
        assert read_packet(a)[0] == 2  # CONNACK
        assert read_packet(a)[0] == 9  # SUBACK

        b = socket.create_connection(("127.0.0.1", args.port))
        b.sendall(connect("b"))
        assert read_packet(b)[0] == 2
        b.sendall(publish("iotwin/events/f1/trip", b"trip"))
        typ, flags, body = read_packet(a)
        assert typ == 3 and not (flags & 8), (typ, flags)
        assert b"iotwin/events/f1/trip" in body and body.endswith(b"trip")

        b.sendall(publish("iotwin/events/f2/overheat", b"hot", retain=1))
        read_packet(a)  # live routing of the retained publish to A as well

        c = socket.create_connection(("127.0.0.1", args.port))
        c.sendall(connect("c") + subscribe("iotwin/events/#", 2))
        assert read_packet(c)[0] == 2
        typ, flags, body = read_packet(c)
        assert typ == 9  # SUBACK first
        typ, flags, body = read_packet(c)
        assert typ == 3 and (flags & 8), (typ, flags)  # retained delivery
        assert b"iotwin/events/f2/overheat" in body

        if args.sim:
            # iotwin-sim --broker publishes a real event packet to the broker.
            d = socket.create_connection(("127.0.0.1", args.port))
            d.sendall(connect("d") + subscribe("iotwin/events/#", 3))
            assert read_packet(d)[0] == 2
            assert read_packet(d)[0] == 9
            script_fh = tempfile.NamedTemporaryFile("w", suffix=".sim", delete=False)
            script_fh.write("mqttevent f1 trip tripped\n")
            script_fh.close()
            script = script_fh.name
            r = subprocess.run([args.sim, "--data", args.data, "--broker",
                                f"127.0.0.1:{args.port}", "--script", script],
                               capture_output=True, text=True, timeout=10)
            assert r.returncode == 0, r.stderr
            os.unlink(script)
            # D gets the retained f2/overheat message first, then the live f1/trip.
            pkt = read_packet(d)
            assert pkt[0] == 3 and b"iotwin/events/f2/overheat" in pkt[2]
            typ, flags, body = read_packet(d)
            assert typ == 3 and b"iotwin/events/f1/trip" in body, (typ, body)
            d.close()

        for s in (a, b, c):
            s.close()
        print("PASS")
        return 0
    finally:
        broker.terminate()
        broker.wait(timeout=5)


if __name__ == "__main__":
    sys.exit(main())
