# Bus Protocol

All nodes connect to `iotwin-bus` via TCP (default `127.0.0.1:8080`) and
exchange CAN frames as text, **one frame per line** terminated by `\n`
(`\r\n` is accepted). The server forwards every valid frame to all other
connected nodes and drops invalid lines.

## Frame syntax

The syntax is the compact format of the Linux can-utils (`cansend`, `candump`):

| Example        | Meaning                                                      |
|----------------|--------------------------------------------------------------|
| `123#DEADBEEF` | Standard frame, 11-bit id (3 hex digits, max `7FF`), 4 bytes |
| `1F334455#11`  | Extended frame, 29-bit id (8 hex digits, max `1FFFFFFF`)     |
| `123#`         | Data frame without payload (DLC 0)                           |
| `123#R`        | Remote transmission request, `123#R4` with DLC 4             |
| `123#DE.AD.BE` | Optional `.` between bytes (input only)                      |

- Hex digits are case-insensitive on input; the bus always sends upper case
  without separators (`1ab#de.ad` arrives as `1AB#DEAD`).
- At most 8 data bytes (classic CAN). CAN FD (`##`) is not supported.
- Lines longer than 255 characters are discarded.

## Control lines and test bench

Lines that start with `!` or `@` are not CAN traffic:

| Line | Meaning |
|------|---------|
| `!name ecu` | name of the node in the bus log |
| `!testbench on` | the node wants to receive test bench lines |
| `!status` | counters and active faults: `!status nodes=3 routed=120 dropped=4 backpressure=0 ...` (`backpressure` = frames dropped because a client's 64 KiB send buffer was full; 0 with an older bus) |
| `!fault drop P [ID[/MASK]]`, `!fault delay MS [JITTER]`, `!fault silence MS`, `!fault seed N`, `!fault clear` | fault injection of the medium, see [Scenarios](scenarios.md#bus-faults) |
| `@<node> <command>` | test bench command, forwarded only to nodes with `!testbench on` |

The bus answers `!` commands only to their sender (`!ok`, `!error <reason>`,
`!status ...`). Nodes that never send `!` lines never see any of this, so
existing nodes (visualizer, `serial_bridge`) are not affected.

## Signals of the light demo

| Id    | Name           | Sender               | Payload                               |
|-------|----------------|----------------------|---------------------------------------|
| `100` | `LAMP_CMD`     | `can_sim` (light ECU)| `data[0]` bit 0: 1 = lamp on; `data[1]`: brightness 0..100 % |
| `101` | `LAMP_STATUS`  | `can_sim` (light ECU)| current, supply voltage, duty, flags ([Power](power.md#lamp_status-0x101)) |
| `111` | `FAN_STATUS`   | `can_sim` (light ECU)| motor current, supply voltage, speed %, flags ([Power](power.md#fan_status-0x111)) |
| `200` | `SWITCH_STATE` | Visualizer wall switch, NUCLEO gateway | `data[0]` bit 0: 1 = switch on; `data[2]`: event origin (0 = none, 1 = NUCLEO button, 2 = visualizer shortcut) |
| `201` | `DIMMER_CMD`   | Visualizer (mouse wheel) | `data[0]`: brightness 0..100 %    |
| `202` | `SENSOR_DATA`  | Sensor node (`can_sensor`) | `data[0..1]`: ambient light 0..65535 lx (1 lx/bit); `data[2]` bit 0: sensor ok |
| `203` | `SWITCH_FAN`   | console `fan on\|off` (`can_sim`) | `data[0]` bit 0: 1 = fan on |

The ECU sends `LAMP_CMD` on every change and cyclically (default every
500 ms), so a node that connects later learns the state within one cycle.

The fan output (E3) is a second switched output with an inductive motor
load: the console command `fan on|off` (or a `SWITCH_FAN` frame) commands
it, `FAN_STATUS` reports current, speed and flags every 200 ms. A stalled
rotor keeps the locked rotor current until the fan fuse blows
([Power](power.md#fan-motor-load-e3)).

`SENSOR_DATA` is sent cyclically (200–500 ms) by the sensor node and feeds
the automatic lamp mode of the ECU. Backwards compatibility: the ECU must
tolerate missing or faulty sensor frames — if no valid `SENSOR_DATA` arrives
within 5 s (or `SensorOk` = 0), the automatic mode keeps its fallback
behaviour and manual `SWITCH_STATE`/`DIMMER_CMD` always win.

## Serial side

Microcontroller nodes are attached through `serial_bridge`, which speaks
**SLCAN** (Lawicel) on the serial link and translates every frame 1:1 into the
bus format above, e.g. `t1002AA55` ↔ `100#AA55`. The commands are listed in
[Firmware](firmware.md#serial-protocol-slcan).

## Trying it by hand

```bash
iotwin-bus --log-frames
can_sim
# in a third terminal (any TCP client works):
nc 127.0.0.1 8080
200#01        <- type this: switch on, the ECU answers with 100#01
```

On Windows without `nc`, use `ncat` (Nmap) or PowerShell, or simply type
`send 200#01` into a second `can_sim` console.
