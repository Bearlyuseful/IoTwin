#!/usr/bin/env python3
"""Performance suite for the IoTwin core: bus throughput/latency scaling,
electrical-solver scaling and multi-ECU bus load.

Starts real processes (iotwin-bus, bus_stress, elsim_bench, can_sim), runs a
measurement matrix and writes results as JSON plus a Markdown report.

    python tools/perf_suite.py --bin build/gcc-debug/bin --out build/perf
    python tools/perf_suite.py --bin ... --quick
"""

import argparse
import json
import os
import re
import socket
import subprocess
import sys
import time

BUS_PORT_BASE = 18500


class Proc:
    """A child process we own; always terminated in finally blocks."""

    def __init__(self, argv):
        self.p = subprocess.Popen(argv, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)

    def terminate(self):
        if self.p.poll() is None:
            self.p.terminate()
            try:
                self.p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.p.kill()


def wait_for_port(port, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.5):
                return True
        except OSError:
            time.sleep(0.05)
    return False


def parse_result(line):
    """Parse a bus_stress RESULT line into a dict of numbers."""
    values = {}
    for key, raw in re.findall(r"(\w+)=([\d.]+)", line):
        values[key] = float(raw) if "." in raw else int(raw)
    return values


def run_bus_matrix(bin_dir, duration, log_frames_sets):
    """clients x rate through one bus each; log_frames variants separately."""
    results = []
    port = BUS_PORT_BASE
    for log_frames, client_list, rate_list in log_frames_sets:
        for clients in client_list:
            for rate in rate_list:
                bus = None
                stress = None
                try:
                    argv = [f"{bin_dir}/iotwin-bus", "--port", str(port), "--max-clients", "64"]
                    if log_frames:
                        argv.append("--log-frames")
                    bus = Proc(argv)
                    if not wait_for_port(port):
                        print(f"  bus failed to start (port {port})", file=sys.stderr)
                        continue
                    try:
                        stress = subprocess.run(
                            [f"{bin_dir}/bus_stress", "--port", str(port),
                             "--clients", str(clients), "--rate", str(rate),
                             "--duration", str(duration)],
                            capture_output=True, text=True, timeout=duration + 30)
                        out = stress.stdout
                    except subprocess.TimeoutExpired as exc:
                        # A saturated bus can wedge the client: that IS the measurement.
                        raw = exc.stdout or ""
                        out = raw if isinstance(raw, str) else raw.decode(errors="replace")
                        results.append({"log_frames": log_frames, "clients": clients,
                                        "rate_hz": rate, "total_fps": clients * rate,
                                        "error": "timeout: client did not finish (bus saturated)"})
                        print(f"  clients={clients:3d} rate={rate:4d} log={int(log_frames)} -> "
                              f"TIMEOUT (bus saturated)")
                        continue
                    line = next((l for l in out.splitlines() if l.startswith("RESULT")), None)
                    entry = {"log_frames": log_frames, "clients": clients, "rate_hz": rate}
                    if line:
                        entry.update(parse_result(line))
                        entry["total_rate_hz"] = round(entry["sent"] / entry.get("elapsed_s", duration), 1)
                    else:
                        entry["error"] = (stress.stdout + stress.stderr).strip()[-300:]
                    results.append(entry)
                    print(f"  clients={clients:3d} rate={rate:4d} log={int(log_frames)} -> "
                          f"sent={entry.get('sent')} lost={entry.get('lost')} "
                          f"lat_avg={entry.get('lat_avg_us')}us p99={entry.get('lat_p99_us')}us")
                finally:
                    if bus is not None:
                        bus.terminate()
                    port += 1
    return results


def parse_elsim(text):
    """Extract node counts and the generic 'name value unit' metric lines."""
    entry = {}
    m = re.search(r"House:.*?: (\d+) devices, (\d+) nodes, (\d+) conductors", text)
    if m:
        entry["devices"], entry["nodes"], entry["conductors"] = (int(g) for g in m.groups())
    for name, value, unit in re.findall(r"^\s+(.+?)\s+([\d.]+)\s+(us|ms)\s*$", text, re.M):
        key = name.strip().lower().replace(" ", "_")[:60]
        microseconds = float(value) * (1000.0 if unit == "ms" else 1.0)
        entry[key + "_us"] = round(microseconds, 1)
    m = re.search(r"^\s+solves_skipped\s+(\d+)\s*$", text, re.M)
    if m:
        entry["solves_skipped"] = int(m.group(1))
    return entry


def run_elsim_matrix(bin_dir, configs):
    results = []
    for circuits, boxes, dense in configs:
        argv = [f"{bin_dir}/elsim_bench", "--circuits", str(circuits), "--boxes", str(boxes)]
        if dense:
            argv.append("--dense")
        proc = subprocess.run(argv, capture_output=True, text=True, timeout=300)
        entry = {"circuits": circuits, "boxes": boxes, "dense": dense, "returncode": proc.returncode}
        entry.update(parse_elsim(proc.stdout))
        results.append(entry)
        print(f"  circuits={circuits:3d} boxes={boxes:2d} dense={int(dense)} -> "
              f"nodes={entry.get('nodes')} first={entry.get('first_step_(ordering_+_factor)_us', '?')}us "
              f"steady={entry.get('steady_step,_mean_of_1000_us', '?')}us")
    return results


def bus_status(port, timeout=2.0):
    """Connect, send !status, return the parsed counters."""
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as sock:
        sock.sendall(b"!status\n")
        deadline = time.time() + timeout
        buf = b""
        while time.time() < deadline and b"\n" not in buf:
            try:
                data = sock.recv(4096)
            except socket.timeout:
                break
            if not data:
                break
            buf += data
    line = buf.split(b"\n")[0].decode(errors="replace")
    counters = {}
    for key, raw in re.findall(r"(\w+)=(\d+)", line):
        counters[key] = int(raw)
    return counters


def run_multi_ecu(bin_dir, configs, measure_s=5.0):
    """K can_sim ECUs on one bus: routed frames per second."""
    results = []
    port = BUS_PORT_BASE + 1000
    for ecus, tick_ms in configs:
        bus = None
        sims = []
        try:
            bus = Proc([f"{bin_dir}/iotwin-bus", "--port", str(port)])
            if not wait_for_port(port):
                print(f"  bus failed to start (port {port})", file=sys.stderr)
                continue
            for i in range(ecus):
                sims.append(Proc([f"{bin_dir}/can_sim", "--port", str(port), "--tick-ms", str(tick_ms),
                                  "--no-console", "--log-level", "error", "--name", f"ecu{i}"]))
            time.sleep(2.0)  # let the ECUs settle
            before = bus_status(port)
            time.sleep(measure_s)
            after = bus_status(port)
            routed = after.get("routed", 0) - before.get("routed", 0)
            entry = {"ecus": ecus, "tick_ms": tick_ms,
                     "routed_per_s": round(routed / measure_s, 1),
                     "bus_nodes": after.get("nodes", 0)}
            results.append(entry)
            print(f"  ecus={ecus:2d} tick={tick_ms:2d}ms -> {entry['routed_per_s']} frames/s routed")
        finally:
            for sim in sims:
                sim.terminate()
            if bus is not None:
                bus.terminate()
            port += 1
    return results


def markdown_report(data, out_path):
    lines = ["# Performance measurement results", "",
             f"Generated by `tools/perf_suite.py` on {time.strftime('%Y-%m-%d %H:%M')} "
             f"(host: {os.name}).", ""]

    lines += ["## Bus: throughput and latency vs. node count and rate", "",
              "`lat_*` = end-to-end frame latency in microseconds (sender -> bus -> receiver, loopback).", "",
              "| clients | rate/Hz | total frames/s | lost | lat avg | lat p50 | lat p90 | lat p99 | lat max | log-frames |",
              "|---:|---:|---:|---:|---:|---:|---:|---:|---:|:--|"]
    for e in data["bus"]:
        if "sent" not in e:
            continue
        lines.append(
            f"| {e['clients']} | {e['rate_hz']} | {e.get('total_rate_hz', '?')} | {e['lost']} | "
            f"{e['lat_avg_us']} | {e['lat_p50_us']} | {e['lat_p90_us']} | {e['lat_p99_us']} | "
            f"{e['lat_max_us']} | {'yes' if e['log_frames'] else 'no'} |")

    lines += ["", "## Electrical simulation: house size vs. solver time", "",
              "| circuits | boxes | nodes | dense | first step (us) | steady mean (us) | switch off (us) | short circuit (us) |",
              "|---:|---:|---:|:--|---:|---:|---:|---:|"]
    for e in data["elsim"]:
        lines.append(
            f"| {e['circuits']} | {e['boxes']} | {e.get('nodes', '?')} | {'yes' if e['dense'] else 'no'} | "
            f"{e.get('first_step_(ordering_+_factor)_us', '?')} | {e.get('steady_step,_mean_of_1000_us', '?')} | "
            f"{e.get('switch_off_(refactorization_only)_us', '?')} | {e.get('short_circuit_(new_element),_trip_us', '?')} |")

    lines += ["", "## Multi-ECU bus load (can_sim instances on one bus)", "",
              "| ECUs | tick ms | frames/s routed |",
              "|---:|---:|---:|"]
    for e in data["multi_ecu"]:
        lines.append(f"| {e['ecus']} | {e['tick_ms']} | {e['routed_per_s']} |")

    with open(out_path, "w", encoding="utf-8") as handle:
        handle.write("\n".join(lines) + "\n")
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", required=True, help="directory with the binaries")
    parser.add_argument("--out", default="build/perf", help="output directory")
    parser.add_argument("--quick", action="store_true", help="reduced matrix")
    parser.add_argument("--duration", type=float, default=3.0, help="seconds per bus measurement")
    args = parser.parse_args()

    bin_dir = args.bin.replace("\\", "/")
    os.makedirs(args.out, exist_ok=True)

    if args.quick:
        log_sets = [(False, [4, 32], [100, 1000]), (True, [16], [500])]
        elsim_configs = [(24, 6, False), (96, 6, True)]
        ecu_configs = [(1, 10), (8, 10)]
    else:
        log_sets = [
            (False, [2, 4, 8, 16, 32], [10, 100, 500, 1000]),
            (True, [8, 16, 32], [100, 500, 1000]),
        ]
        elsim_configs = [(6, 3, False), (12, 3, False), (24, 6, False), (48, 6, False),
                         (96, 6, False), (24, 6, True), (96, 6, True)]
        ecu_configs = [(1, 10), (4, 10), (8, 10), (8, 1)]

    print("== bus matrix ==")
    bus_results = run_bus_matrix(bin_dir, args.duration, log_sets)
    print("== elsim matrix ==")
    elsim_results = run_elsim_matrix(bin_dir, elsim_configs)
    print("== multi-ECU ==")
    ecu_results = run_multi_ecu(bin_dir, ecu_configs)

    data = {"bus": bus_results, "elsim": elsim_results, "multi_ecu": ecu_results,
            "meta": {"date": time.strftime("%Y-%m-%dT%H:%M:%S"), "duration_s": args.duration,
                     "quick": args.quick}}
    json_path = os.path.join(args.out, "perf_results.json")
    md_path = os.path.join(args.out, "perf_results.md")
    with open(json_path, "w", encoding="utf-8") as handle:
        json.dump(data, handle, indent=2)
    markdown_report(data, md_path)
    print(f"\nwrote {json_path}")
    print(f"wrote {md_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
