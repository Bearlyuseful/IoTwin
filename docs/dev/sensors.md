# Sensors and Automation

Feature E2: a simulated ambient light sensor (`can_sensor`) feeds the light
ECU (`can_sim`), which runs an automatic mode with hysteresis. The chain is
the same as every other feature: bus -> ECU logic -> DBC -> visualizer ->
scenarios.

```
can_sensor --SENSOR_DATA 0x202, 300 ms--> LightECU (auto mode) -->LAMP_CMD 0x100--> lamp / visualizer / NUCLEO LED
```

## SENSOR_DATA (0x202)

Sent cyclically (default 300 ms) by the sensor node; Intel byte order
(see `data/dbc/iotwin.dbc`, message `SENSOR_DATA`, 3 bytes):

| Bytes | Signal | Meaning |
|-------|--------|---------|
| `data[0..1]` | `AmbientLux` | ambient light, 0..65535 lx, 1 lx per bit |
| `data[2]` bit 0 | `SensorOk` | 1 = sensor ok, 0 = sensor faulty |

A frame with fewer than 3 bytes, `SensorOk = 0` or no valid frame for more
than 5 s (`LIGHT_ECU_SENSOR_TIMEOUT_MS`) makes the ECU ignore the lux value
and fall back; the fallback sets DTC `B1004-11` (see
[Diagnostics](diagnostics.md)).

## can_sensor

`apps/can_sensor` is a bus node like `can_sim`: it sends `SENSOR_DATA`
cyclically and takes test-bench commands on its channel:

| Command | Effect |
|---------|--------|
| `lux <0..65535>` | set the ambient light immediately |
| `dusk [ms]` | ramp down to 0 lx (default 8000 ms) |
| `dawn [ms]` | ramp up to 800 lx (default 8000 ms) |
| `sensor fail` | `SensorOk = 0` from now on |
| `sensor ok` | back to ok |
| `status` | current lux, ok-bit, ramp state |
| `help` | command overview |

The cyclic period (default 300 ms), the start value and the bus endpoint are
set with `--period-ms`, `--lux`, `--host`, `--port` (see `can_sensor --help`).

`@*` broadcasts to every node, e.g. `@* sensor ok` recovers all sensors.
The unit tests in `tests/test_sensor_sim.cpp` cover the ramp, the ok-bit and
the frame contents without any bus (Catch2, same pattern as the ECU).

## Automatic mode of the light ECU

The logic lives in `apps/can_sim/light_ecu.c`, free of I/O and clocks, and is
covered by `tests/test_light_ecu.cpp`:

- **Hysteresis:** below 30 lx (`LIGHT_ECU_LUX_TURN_ON`) the lamp switches
  on, above 50 lx (`LIGHT_ECU_LUX_TURN_OFF`) it switches off again; between
  the two values the state is kept. Exactly 30 lx stays off, exactly 50 lx
  stays on.
- **Brightness:** `level = 100 - lux`, clamped to 20 % at 80 lx and above
  (`light_ecu_auto_level`). Dimming the room darker makes the lamp brighter.
- **Manual override:** `DIMMER_CMD` and `SWITCH_STATE` switch the automatic
  mode off (`auto_mode = false`); the automatic mode only runs again after
  `@ecu mode auto` (console/test bench).
- **Sensor failure:** `SensorOk = 0`, a malformed frame or a timeout of 5 s
  disables the automatic control until valid frames return; DTC `B1004-11`
  is set through the existing UDS error path.
- Blinking and automatic control conflict: enabling the automatic mode
  stops the blink phase.

## Visualizer

The sensor is data-driven everywhere:

- **Schematic view:** the node appears automatically from
  `data/systems/light-demo.json`; its activity line decodes the frames with
  the DBC ("SENSOR_DATA AmbientLux=500 lx SensorOk=1 (Ok)").
- **3D view:** the HUD simulation panel shows "Ambient: N lx sensor ok"
  (red "FAULTY" while the sensor reports a fault). The value is decoded by
  the schematic subsystem (`FSchematicSensorState`) from the live bus.
- Adjusting the "daylight" means sending commands to the sensor
  (`@sensor lux 5`, `@sensor dusk`) or running a scenario; the lamp and the
  HUD react within one sensor period.

## Data files

- `data/dbc/iotwin.dbc`: `SENSOR_DATA` with `AmbientLux` + `SensorOk`,
  VAL table, version 0.4.
- `data/systems/light-demo.json`: node `sensor` (program `can_sensor`),
  bus member, `SENSOR_DATA` produced by `sensor`, consumed by `ecu`.
- `data/components/sensors/generic-lux-sensor.json`: component entry with
  parameters and `verified` flags (generic part, no real datasheet yet).
- `tools/validate_data.py` (CTest) validates all of the above, including
  the new `lx` unit.

## Scenarios

- `dusk-auto.scn`: ramps the light from 80 lx down; checks the lamp turns on
  below 30 lx, the hysteresis edges (exactly 30/50 lx) and the dimming
  curve.
- `sensor-fail.scn`: `@sensor sensor fail` -> DTC `B1004-11` readable and
  clearable via UDS, `@* sensor ok` recovery; plus the timeout path (sensor
  silent for more than 5 s).

## Not included (yet)

- A real LDR on the NUCLEO (ADC): hardware step, later.
- More sensor types (motion, contact) and multi-sensor fusion: planned as
  part of E3/E4.
