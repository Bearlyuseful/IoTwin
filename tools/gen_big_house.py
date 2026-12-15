#!/usr/bin/env python3
"""Generate a 96-circuit house installation JSON (roadmap Phase D: scale).

One supply, a main breaker, then 96 branch circuits: every 4th circuit is a
socket (L/N/PE), the rest are lighting loads (L/N). Breakers alternate B10
(light) and B16 (socket). Deterministic: same output every run.

    python tools/gen_big_house.py > data/installations/big-house-96.json
"""

import json
import sys

CIRCUITS = 96


def main():
    cables = [{"id": "w-main", "type": "NYM-J 5x16", "cross_section": 16, "length": 5}]
    devices = [
        {"id": "intake", "type": "supply", "label": "House connection", "system": "TN-S",
         "voltage": 230, "frequency": 50, "loop_impedance": 0.35},
        {"id": "main", "type": "breaker", "component": "generic.mcb-b16", "label": "Main breaker",
         "room": "hall"},
    ]
    connections = [
        {"id": "c-main-l", "from": "intake:L1", "to": "main:in", "role": "L"},
    ]
    for i in range(1, CIRCUITS + 1):
        socket = i % 4 == 0
        rating = "b16" if socket else "b10"
        cs = 2.5 if socket else 1.5
        cables.append({"id": f"w-c{i}", "type": f"NYM-J 3x{cs}", "cross_section": cs, "length": 10 + i % 20})
        # Phase from the main breaker's out to every branch breaker's in.
        connections.append({"id": f"c{i}-feed", "from": "main:out", "to": f"f{i}:in", "role": "L"})
        devices.append({"id": f"f{i}", "type": "breaker", "component": f"generic.mcb-{rating}",
                        "label": f"F{i} circuit {i}", "room": f"room-{i % 12}"})
        if socket:
            devices.append({"id": f"s{i}", "type": "socket", "label": f"Socket {i}", "room": f"room-{i % 12}"})
            connections += [
                {"id": f"c{i}-l", "from": f"f{i}:out", "to": f"s{i}:L", "role": "L", "cable": f"w-c{i}"},
                {"id": f"c{i}-n", "from": f"intake:N", "to": f"s{i}:N", "role": "N"},
                {"id": f"c{i}-pe", "from": f"intake:PE", "to": f"s{i}:PE", "role": "PE"},
            ]
        else:
            devices.append({"id": f"l{i}", "type": "load", "component": "generic.lamp-60w",
                            "label": f"Light {i}", "room": f"room-{i % 12}"})
            connections += [
                {"id": f"c{i}-l", "from": f"f{i}:out", "to": f"l{i}:L", "role": "L", "cable": f"w-c{i}"},
                {"id": f"c{i}-n", "from": f"intake:N", "to": f"l{i}:N", "role": "N"},
            ]
    json.dump({"$schema": "../schema/installation.schema.json", "id": "big-house-96",
               "name": "Big house: 96 circuits", "description": "Generated scale test.",
               "cables": cables, "devices": devices, "connections": connections},
              sys.stdout, indent=2)
    sys.stdout.write("\n")


if __name__ == "__main__":
    main()
