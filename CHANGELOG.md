# Changelog

## Unreleased

### New
- **Incremental solving** (`libs/elsim`): `el_model_step` reuses the last
  solution when an FNV-1a content checksum over all solver inputs is
  unchanged (also for direct field writes without `el_model_touch`); only
  heating/temperature and protection checks keep running. New counter
  `solves_skipped`.
- **CLI `stats`** in iotwin-sim (model size + `solves_skipped`).
- **UE**: `FOnMqttEvent` delegate on IoTwinElectricalSubsystem (MQTT bridge
  for the event feed); editor guide `docs/dev/ue-hud.md` (event-feed HUD,
  RCD test button, thermic bars). Plus `FOnMqttDeviceEvent` (DeviceId/Kind/
  Text) for a retained per-device PUBLISH.
- **Zenoh↔MQTT bridge**: `apps/zenoh_mqtt_bridge` (keyexpr → MQTT PUBLISH,
  IOTWIN_ZENOH-guarded; smoke-verified against apps/mqtt_broker).
- **MQTT QoS**: broker answers QoS-1 PUBLISH with PUBACK, QoS-2 with
  PUBREC/PUBCOMP; delivery uses min(pub-qos, sub-qos); codec adds
  mqtt_encode_puback/pubrec/pubrel/pubcomp + tests.
- **Perf**: elsim_bench prints `solves_skipped`; perf_suite parses it;
  CTest `perf_parse` guards the parser.
- **Incremental topology** (`libs/elsim`): `el_model_remove_device`,
  `el_model_remove_connection`, `el_model_remove_cable` — node slots stay
  stable, `plugged_into` is fixed up, cables in use refuse removal;
  CTest "Incremental removal". CLI `remove device|connection|cable <id>`.
- **MQTT broker** (`libs/mqtt/mqtt_broker`): minimal single-threaded broker
  (CONNACK/SUBACK/routing/retained, `+`/`#` filters) + tests; docs/dev/mqtt.md.
  TCP app `apps/mqtt_broker` + CTest `mqtt_broker_smoke` (real sockets).
- **iotwin-sim `--broker host:port`**: mqttpub/mqttevent senden jetzt echte
  Pakete an einen Broker; E2E im Smoke-Test. Fix: mqttevent addierte den
  Event-Publish nie zu `out.len`.

## 0.7.0 - 2026-12-15

Rule engine for the electrician-training product line
(`libs/elsim/el_rules.h/.c`, CLI `iotwin-sim rules`).

### New
- **`el_rules`**: six installation checks as data (`el_rules_table()`), run
  with `el_rules_run(model, rule_id, results, n)` — `protection-ratio`
  (breaker/fuse vs. cable ampacity, conservative in-house table: 1.5 mm² →
  13 A), `rcd-coverage` (warn), `pe-continuity`, `n-continuity`,
  `cable-overheat` (from the conductor-heating model), `protection-tripped`
  (warn, after a step). Structured results: id, verdict (pass/warn/fail/n/a),
  target, value, message.
- Deliberately consistent with `el_faultgen`: `wrong-breaker` (16 A on
  1.5 mm² lighting cable) now fails `protection-ratio`; the ampacity table
  caps 1.5 mm² at 13 A (lighting-circuit practice) so generator and rule
  engine never disagree.
- `iotwin-sim rules [rule_id]` runs all checks or one by id; interactive and
  scriptable. `tests/test_rules.cpp` (10 cases): healthy installation, every
  fault kind's expected rule, per-conductor breaks, message regression, the
  shipped `demo-flat.json` and generated houses.

Fault generator for the electrician-training product line
(`libs/elsim/el_faultgen.h/.c`, CLI `iotwin-sim faultgen`).

### New
- **`el_faultgen`**: applies eight typical installation errors to a healthy
  model — insulation fault L→PE (RCD should trip), short circuit L–N (breaker
  trips magnetically), interrupted L / N / PE, breaker rated above its
  downstream cable, N and PE swapped at a socket, extra consumer on a circuit.
  Targets are found with a BFS over the connection graph (device jumps via
  terminals), so "downstream of the RCD" works on any installation shape.
- **`el_faultgen_random(model, seed, …)`**: 1–3 random faults, xorshift32
  PRNG with Fisher-Yates shuffle; the same seed always produces the same
  faults, scenarios repeat exactly.
- `iotwin-sim faultgen <kind>|random [seed]` applies and prints the fault
  plan; `tests/test_faultgen.cpp` (11 cases) checks the physical consequence
  of every kind (RCD trips, magnetic trip, open-PE invisible to overcurrent,
  8.5 A residual current from the N/PE swap, …) plus determinism per seed;
  `demo-flat.sim` runs four generated-fault sections.

Conductor heating and IEC 60898-1 trip curves in the electrical simulation
core (`libs/elsim`), on top of the reactive-load/motor work below.

### New
- **Conductor heating:** every cable is a thermal mass (copper 8960 kg/m³,
  385 J/(kg·K)) with `I²R(T)` losses over all its conductors and 0.12 W/(m·K)
  cooling — the steady-state rise is length-independent, as in reality.
  `R(T) = R20·(1 + 0.00393·ΔT)` feeds back into the loop impedance; above
  70 °C (PVC) a `cable overheating` event fires (reset at 65 °C).
  Resistance write-back has a 0.01 K deadband so a stable installation keeps
  its sparse factorization.
- **IEC 60898-1 breaker curves:** the thermal unit integrates
  `(I/In)^8.5` normalised to trip at `heat = 1`, calibrated to the standard's
  points — 1.13 × In holds ≥ 1 h, 1.45 × In trips within 1 h, 2.55 × In
  within 60 s; `thermal_limit` is the reference time (default 60 s), cooling
  below In with τ = 120 s.
- Snapshots carry `connection_temp_c` per connection (the cable's
  temperature; ambient for links without a cable) so clients can colour
  conductors; `iotwin-sim` prints the hottest conductor and marks
  overheated cables.
- Components `generic.mcb-b16`/`generic.mcb-b10`: `source: iec-60898-1`,
  `verified: true`; schema describes the new semantics.

### Changed
- Tests: trip-curve points (1.13/1.45/2.55 × In), continuous overload,
  24 A on 2.5 mm² → ~117 °C with an overheating event, short-circuit
  heating, session snapshot temperatures — full suite green (213 tests).

Reactive loads and a three-phase motor in the electrical simulation core
(`libs/elsim`).

### New
- Loads are complex impedances now: parameter `power_factor` (cos φ, default
  1) splits the rated impedance into R and X; every load reports `power_var`
  (reactive power, inductive positive) next to `power_w` and `current_a`.
- New device type `motor` (`EL_MOTOR`, terminals `L1 L2 L3 PE`): 400 V
  three-phase induction motor, star-connected with an internal star point;
  `power_w`/`power_var` are the sum over the three windings, `current_a` is
  the L1 line current.
- Component database: `generic.motor-750w` (750 W / 400 V / cos φ 0.8); the
  demo flat gained a ventilation motor behind three B16 breakers (one per
  phase) and cable `w-motor`.

### Changed
- Schema (`data/schema/installation.schema.json`): type `motor`, property
  `power_factor`; `tools/validate_data.py` knows both.
- Tests: reactive-load case (P/Q/S at cos φ 0.8 and 1), balanced three-phase
  motor case (equal currents 120° apart, switch-off), loader case for the
  demo-flat motor — full suite green (203 test cases).

## 0.6.0 - 2026-12-11

Fan and motor load (E3, part 1): the light ECU drives a second, inductive
load with an inrush-current power model, a stall DTC and its own fuse.

### New
- Power model extension: motor load with RPM ramp-up, back-EMF, inrush and
  stall current (`libs/power`, `step_motor` evaluates current every 20 ms
  substep so fuse and protection see RMS/peak correctly).
- Light ECU: second `PowerPath fan` (motor model), `SWITCH_FAN` input
  (0x203) and `FAN_STATUS` output (0x111, 200 ms period: current, voltage,
  RPM %, flags). DBC 0.5.
- Diagnostics: DTC `B1005-11` fan stall (200 ms debounce, latched; normal
  spin-up never triggers it), `B1006-13` fan fuse, DID `0x0108` fan flags.
- Test bench (`can_sim` console): `fan on|off`, `fuse replace fan`,
  `fault fan-stall on|off`; `status` shows the fan line.
- Tests: motor-model unit tests (16 in `test_power`) and 4 fan ECU tests
  (spin-up, `FAN_STATUS` layout/period, switch frame + DID, stall -> DTC ->
  fuse blow -> replace -> restart).
- Docs: [Power](docs/dev/power.md) "Fan (motor load)" section,
  [Protocol](docs/dev/protocol.md) signal tables, [Diagnostics](docs/dev/diagnostics.md).
- Component database: `generic.fan-12v` (actuator, motor parameters with
  sources) and `generic.fuse-fan-40a2s` (protection), light demo system
  extended with `FAN_STATUS`/`SWITCH_FAN`.
- Scenario `fan-stall.scn` (23 steps): inrush -> stall DTC B1005-11 -> fuse
  blow -> B1006-13 -> fuse replacement -> clean restart -> DTC memory clear.
- Fix: `can_sim` console command `fuse replace fan` parsed the wrong token
  and replaced the lamp fuse instead (scenario test caught it).
- Power model parameters from the component database: `can_sim --components`
  (default `data/components`) loads lamp, both fuses, the smart switch and the
  fan motor; the fan back-EMF is derived from the running current. Missing or
  invalid components fall back to the built-in defaults with a warning.
  New components: `generic.lamp-12v-21w`, `generic.fuse-lamp-3a`,
  `generic.hs-switch-12v`. Console command `params` shows the active values.
  Tests: 8 cases in `test_component_params` including a round trip that
  verifies the demo database reproduces the built-in model.

### UDS SecurityAccess and RoutineControl
- `libs/can/uds`: SecurityAccess (27) - odd seed / even key sub-function
  pairing (`27 01` seed, `27 02` key for the same level), built-in
  placeholder seed/key algorithm driven by `security_secret` or the
  `security_seed`/`security_key` application handlers, lockout after
  `security_max_attempts` (default 3) failed keys for `security_delay_ms`
  (default 10 s, NRC 35/36/37), re-lock when the session leaves extended.
- `libs/can/uds`: RoutineControl (31) start (01) / stop (02) /
  requestResults (03) with statusRecord, extended session only.
- Light ECU: routine `FF01` output self-test (lamp fuse, supply voltage,
  failed-DTC count, fan fuse as 4 status bytes) and security secret
  `LIGHT_ECU_SECURITY_SECRET`.
- `uds_client`: commands `security <level>`, `key <level> <hex bytes>`
  (sends the even key sub-function automatically) and
  `routine start|stop|results <RID>`.
- Tests: 4 cases in `test_uds` (built-in algorithm, lockout, application
  handlers, RoutineControl) and 1 light ECU case (security access +
  output self-test).
- Docs: [Diagnostics](docs/dev/diagnostics.md) section "SecurityAccess
  (27) and RoutineControl (31)".

### UDS firmware download (34/36/37)
- `libs/can/uds`: RequestDownload (34) / TransferData (36) /
  RequestTransferExit (37), programming session only (10 02 is now
  accepted): dataFormatIdentifier 0x01..0x06 (2/3/4-byte address and
  size), `74 <maxNumberOfBlockLength>` (SID + sequence counter + data),
  block sequence counter 0x00..0xFF with wrap, NRCs 72
  generalProgrammingFailure and 73 wrongBlockSequenceCounter, server-side
  byte counting, `download_begin`/`download_write`/`download_exit`
  handlers, `download_max_size` (0 = serviceNotSupported) and
  `download_max_block` (default 64, clamped to the request buffer). A
  session change aborts an in-progress download, a fresh 34 restarts it.
- Light ECU: 2048-byte RAM image at `0x08000000`, DID `0x0110` reports the
  bytes of the last completed download.
- `uds_client`: command `download <file> [address]` runs the whole flow
  (programming session, 34, blocks with progress, 37, back to default).
- Tests: "UDS firmware download (34/36/37)" in `test_uds` (session,
  formats, sequence errors, wrap at 0xFF, handler refusal, abort on
  session change) and a light ECU case (download + DID 0x0110).
- Docs: [Diagnostics](docs/dev/diagnostics.md) section "Firmware download
  (34/36/37)".

### Bus scaling and reliability
- **Batch write per client**: the bus now flushes each client's send queue once
  per poll cycle instead of one `send()` per frame. The saturation collapse at
  ~16k frames/s is gone: 16 × 1000 Hz runs loss-free (was 116 450 lost frames,
  p99 8192 µs -> 0 lost, p99 203 µs) and 32 × 1000 Hz (~3 M deliveries/s) now
  completes with p99 436 µs where the bus used to time out
  (docs/dev/performance.md, `build/perf_batch`).
- **Backpressure cap per client**: bounded 64 KiB send buffer with drop-oldest
  per connection, so a client that stops reading can no longer stall the whole
  bus (CAN state messages are idempotent). `!status` reports the new
  `backpressure=` counter (docs/dev/protocol.md); the visualizer bus status
  parses it (`FramesBackpressureDropped`). New test: "Bus server protects fast
  nodes from a slow reader" (600k-frame flood, bus stays responsive).
- Fix: ring-wraparound in `outbuf_flush()` could call `net_send()` across the
  64 KiB buffer end (garbage bytes + loss) — caught by the new backpressure
  test, `net_send()` never scatters past the buffer end now.
- Fix: `test_component_params` used a fixed temp dir, so parallel CTest jobs
  could delete each other's scratch files (flaky "lamp parameters"); the dir
  is now unique per process.

### Bus-off and error frames (PLAN D)
- New library `libs/can/can_error`: ISO 11898-1 error confinement per node -
  TEC/REC counters (+8 per error frame, -1 per success), error passive from
  TEC 128, bus-off from TEC 256 with a recovery sequence. The virtual bus has
  no bit-level errors, so error events are injected per node; the recovery
  time is configurable (`--busoff-recovery-ms`, default 1000 ms instead of
  the real ~2.8 ms) so scenarios can observe it.
- `can_sim`: `fault busoff on|off` (force/clear bus-off), `fault
  buserror on|off` (every transmit ends in an error frame), TX suppression
  while bus-off (queued frames are lost, reception stays on), `status` shows
  the error state with TEC/REC, transitions logged, `fault clear` resets it.
- Tests: 9 cases in `test_can_error` (counters, passive/bus-off thresholds,
  recovery deadline not extended by further errors, forced bus-off/recovery)
  and scenario `busoff.scn` (silent during the recovery time, the periodic
  `LAMP_CMD` resumes afterwards).

### Compatibility
- DBC version 0.4 -> 0.5: new messages `FAN_STATUS` (0x111) and
  `SWITCH_FAN` (0x203). Receivers that do not know them are unaffected.

## 0.5.0 - 2026-12-11

Sensors and automation (feature E2): a simulated ambient light sensor feeds
the light ECU, which switches and dims the lamp automatically; plus a bus
fix, a bus stress tool and the origin-colored visualizer parts.

### Compatibility
- `SWITCH_STATE` (0x200) grew a third byte with the origin of the command
  (0x01 NUCLEO, 0x02 visualizer); senders that only send byte 0 still work
  (receivers treat a missing byte as no origin). `LAMP_CMD` unchanged.
- New message `SENSOR_DATA` (0x202, 3 bytes): `AmbientLux` (0..65535 lx,
  1 lx/bit) + `SensorOk`. DBC version 0.3 -> 0.4.
- The visualizer HUD shows an "Ambient" line while a sensor is on the bus.

### Sensors and automation (E2)
- `apps/can_sensor`: bus node that sends `SENSOR_DATA` cyclically (300 ms);
  test-bench commands `lux`, `dusk`/`dawn` (ramps), `sensor fail|ok`,
  `status`; `@*` broadcasts supported. Catch2 tests for ramp and frames.
- Light ECU automatic mode (`apps/can_sim`): lamp on below 30 lx, off above
  50 lx (hysteresis), brightness `100 - lux` clamped to 20 % at 80 lx;
  `DIMMER_CMD`/`SWITCH_STATE` override the automatic mode (`@ecu mode auto`
  re-enables); missing/malformed sensor frames or a 5 s timeout disable it
  and set DTC `B1004-11` via the existing UDS path. Covered by Catch2
  (hysteresis edges, timeout, override).
- Data: component `generic.lux-sensor` (category `sensor`), light-demo
  system with node `sensor` and `SENSOR_DATA` wiring, new `lx` unit in
  `tools/validate_data.py` and the component schema.
- Scenarios: `dusk-auto.scn` (hysteresis edges, dimming curve) and
  `sensor-fail.scn` (DTC set/clear, recovery broadcast, timeout path); the
  CTest scenario suite now runs 11 scenarios.

### Bus and visualizer
- Fix: `bus_server` drains the accept queue, so late-joining nodes never
  miss frames anymore (before, the first frame of a new client was dropped).
- New `apps/bus_stress`: N clients at R Hz with per-frame latency
  p50/p90/p99 and `!status` cross-check (CTest `bus_stress_smoke`).
- Visualizer: `CanByteSignalComponent` transmits only its own byte of an
  existing frame (fixes the overwritten switch byte on 0x200); origin-based
  lamp coloring (NUCLEO vs. visualizer); scene-scale and fps benchmark hooks
  (`-IoTwinSceneScale`, `IoTwinStats`, `-IoTwinQuitAfter`); live lux in the
  3D HUD and DBC decoding of sensor frames in the schematic view.

### Documentation
- New `docs/dev/sensors.md` (nav: "Sensors and Automation"),
  `docs/dev/performance.md` (bus saturation at ~16k frames/s is the dominant
  bottleneck, ranked solutions; elsim scales linearly; visualizer keeps
  >100 fps at 825 actors) and `docs/dev/origin-coloring.md`.
- `docs/roadmap.md` feature E extended (sensors done, open: fan/motor);
  `PLAN.md` E2 checked off.

## 0.4.0 - 2026-11-14

The electrical simulation of the installation: a core shared by the three
planned products, running inside the visualizer and fast enough for a whole
house within a 10 ms real-time step.

### Compatibility
- Visualizer: whether a device has power now comes from the electrical
  simulation. `UElectricalPortComponent::HasPower()` and `GetSupplyLevel()`
  report simulated values instead of searching the wiring; `SetSupplying()`
  only marks a supply output. A lamp stays dark when its breaker trips, even
  though the CAN relay is closed.
- `UElectricalDeviceComponent` no longer ticks: it is a load with
  `RatedPower` (default 60 W) and receives voltage, current and power.
- The release package contains `bin\iotwin-sim` and `data\installations`.

### Electrical simulation core
- ADR 0006: one core for three products (test platform, renovation game,
  electrician training); ADR 0007: the electrical simulation owns all
  electrical results, Unreal displays them.
- `libs/elsim`: installation model with devices, terminals, conductors and
  cables; network solver with complex phasors;
  supply in TN-S, TN-C-S and TT; circuit breakers (magnetic and thermal),
  fuses (I²t) and RCDs incl. test button; faults (impedance between any two
  terminals, interrupted conductors); measurements of voltage, loop
  impedance and insulation resistance (refused while live).
- `data/installations/demo-flat.json` with schema; new components: circuit
  breakers B10/B16, RCD 40 A / 30 mA, fuse gG 16 A, lamp, kettle.
  `tools/validate_data.py` checks installations as well.
- `libs/json`: small JSON reader for the C core.
- `iotwin-sim`: command line simulator, interactive or as a script with
  `expect` checks (CTest `electrical_demo`); included in the release package.

### Electrical simulation in the visualizer
- ADR 0008: transport-independent session interface (commands in, snapshots
  and events out), adapters per product - in-process first, Zenoh next.
- `libs/elsim/el_session`: lock-free, wait-free queues and triple-buffered
  snapshots between the simulation thread and the reader.
- The core is portable C99 (own phasor type instead of C99 complex numbers)
  and compiles with MSVC; the solver no longer allocates per step.
- New device types `junction` and `dimmer` (lossless series reactance: RMS
  current and power of a dimmed resistive load).
- Unreal: the core is compiled into the visualizer and runs in its own
  thread with 10 ms steps. Ports, power sources, cables and loads describe
  themselves to the model; the lamp, its brightness and the HUD show the
  simulated values (voltage, current, power, breaker F1). Unreal no longer
  decides "powered" itself.
- Keys F (short circuit at the lamp) and R (reset breakers); smoke-test
  options `-IoTwinShortCircuitAfter=<s>` and `-IoTwinElectricalDisabled`.

### Sparse solver for whole houses
- Nodal analysis with a sparse LDLᵀ factorization (`el_sparse`): minimum-degree
  ordering once per topology, numeric factorization only when values change,
  otherwise only a substitution per step; no memory allocation after the first
  solution. Dense modified nodal analysis stays as the reference.
- Supplies as Norton equivalents (no ideal voltage sources); open contacts
  stay in the network as zero admittances, so switching keeps the topology.
- `el_generate`: reproducible synthetic houses (three-phase, RCD groups,
  lighting and socket circuits); `elsim_bench` times them.
- House with 1202 nodes: steady step about 40 µs (dense: 21 ms), a light
  switched 70 µs, short circuit with trip 0.7 ms.

## 0.3.0 - 2026-11-13

Next phase, features A-E: component database, 2D schematic view, UDS
diagnostics, scenarios with fault injection, power model and dimming.

### Compatibility
- `LAMP_CMD` has two bytes (brightness in byte 1); receivers treat a missing
  byte as 100 %, so older senders still work.
- The release package contains `data/` (DBC, components, systems,
  scenarios) instead of `config/`.
- The bus protocol accepts control (`!`) and test bench (`@`) lines; nodes
  that never send them are not affected.

### Component database
- STM32G0B1: USART, LPUART, SPI, I2C, UCPD and USB instances verified from
  the ST device header.
- `data/components/`: parts with characteristics for simulation (value or
  min/typ/max, unit, source, verified flag), interfaces, ports and contained
  parts; first entries: STM32G0B1RET6 and NUCLEO-G0B1RE.
- `data/systems/light-demo.json`: nodes, buses, links and messages of the
  demo - the input for the planned schematic view.
- JSON schemas for editor support and `tools/validate_data.py` (CTest).

### Schematic view (visualizer)
- TAB switches between the 3D scene and a 2D schematic built from
  `data/systems/light-demo.json`: nodes, CAN bus with members, USB link.
- Live traffic: every frame decoded with the DBC (value tables, Intel and
  Motorola signals) at the node that sent it, animated from producer to
  consumers, node status, frame rate and message log.
- Detail panel per node incl. characteristics from the component database
  (unverified values marked).
- The release package now contains the whole `data/` folder (replaces `config/`).
- Automation tests for DBC reader, system description and component catalog.

### UDS diagnostics
- `libs/can/uds`: ISO 14229-1 server on ISO-TP, portable C without heap (host
  and STM32): session control, ECU reset, read/write data by identifier,
  read/clear DTCs, tester present; functional addressing (0x7DF), suppress
  positive response, S3 timeout.
- Light ECU (`can_sim`, 0x7E0/0x7E8): identification, live data, writable
  cycle and blink time; console command `fault short|open|supply on|off`
  injects faults that the ECU detects as DTCs (a short switches the output off).
- Gateway firmware (0x7E1/0x7E9): identification incl. STM32 unique id, CAN
  error and frame counters, uptime, DTC U0073-88 bus off, soft/hard reset.
- `uds_client`: tester for iotwin-bus, one-shot (`scan`, `read`, `write`,
  `dtc`, `clear`, `reset`, `raw`, chained with `+`) or interactive with
  automatic TesterPresent.
- `serial_bridge` configures the adapter again after the board was reset.
- Diagnostic messages in the DBC and the system description
  (`"protocol": "uds"`); the schematic view decodes them and shows the tester.

### Scenarios and faults
- `iotwin-bus` fault injection of the medium, controlled with `!fault`
  lines: frame loss (optionally by id, reproducible with a seed), delay
  with jitter (no reordering), silence; `!status` with counters.
- Test bench channel: `@<node> <command>` reaches only registered nodes;
  `can_sim` registers as `ecu` and runs e.g. `fault short on`.
- `can_monitor --log` records in candump -L format, `can_replay` plays such
  logs (also from can-utils) with the original timing, speed factor, loop
  and id filter.
- `can_scenario` runs scripts with `send`, `expect`, `expect-not`, `wait`,
  `bench`, `bus`, `uds`; seven scenarios of the light demo run as CTest
  `scenarios` (fresh bus and ECU each, Linux and Windows).
- Visualizer: the schematic shows injected bus faults (red bus, fault text,
  lost and delayed frames); it registers on the bus as `visualizer`.

### Power and dimming
- `libs/power`: electrical model of a switched output: supply with internal
  resistance, slow fuse (I2t), smart high-side switch with PWM, current limit
  and restart, resistive load.
- Light ECU: brightness 0..100 % (`DIMMER_CMD` 0x201, console `dim`, DID
  0105), `LAMP_CMD` carries it in byte 1; `LAMP_STATUS` (0x101) with current,
  supply voltage, duty and flags every 200 ms; DIDs 0106 current, 0107 fuse.
- The existing faults act on the circuit; new fault `overload`: overcurrent
  DTC `B1001-19`, the 3 A fuse blows after about 2 s (`B1003-13`),
  `fuse replace`.
- Gateway firmware: LD4 dimmed with TIM2 PWM; DID 0204 compares commanded
  and measured brightness (verified on the NUCLEO).
- Visualizer: mouse wheel dims, the lamp follows the brightness, the HUD
  shows current and voltage.
- Scenarios `dimmer` and `overload-fuse`; `can_scenario` expectations also
  see reactions that arrive while an action is still running.

### Repository
- Flat layout: `libs/` (shared C libraries), `apps/` (programs), `firmware/`,
  `visualizer/` (Unreal project, was `src/ue/IoTwin`), `data/` (was `config/`),
  see ADR 0005. User-specific Rider `.idea` files are no longer tracked.

## 0.2.0 - 2026-11-13

Roadmap steps 1-3: a real microcontroller on the virtual bus.

### Firmware (NUCLEO-G0B1RE)
- Bare-metal on CMSIS headers: startup code and vector table in C, linker
  script, 64 MHz PLL clock, interrupt driven USART2 with ring buffers.
- FDCAN1 driver on register level: message RAM, run-time bit timing,
  Tx FIFO, Rx FIFO 0 interrupt, bus-off recovery; normal, internal loopback
  and bus monitoring mode.
- SLCAN adapter (incl. extensions `l` loopback and `Q` statistics), echo
  suppression in loopback mode, user button = wall switch, LED = lamp.

### Core
- `serial_bridge`: SLCAN adapter <-> iotwin-bus, auto-reconnect on both sides.
- Portable serial port layer (Win32 / termios).
- Shared, host-tested code: SLCAN codec, CAN bit timing calculation.
- Tests: gateway logic, SLCAN, bit timing, bridge, PTY serial port and an
  end-to-end test with the real bridge process (Linux).

### CAN tools (roadmap steps 4 and 5)
- DBC reader (messages, signals, multiplexing, value tables, extended ids)
  and a signal codec for Intel/Motorola layouts, sign, factor and offset.
- `can_monitor`: live view of the bus, decoded with `config/can/iotwin.dbc`.
- ISO-TP (ISO 15765-2) library: segmentation, flow control with block size
  and STmin, WAIT/OVFLW, N_Bs/N_Cr timeouts, padding - portable, no heap.
- `socketcan_bridge` (Linux): any SocketCAN interface <-> iotwin-bus.

### Repository
- Unreal assets (`*.uasset`, `*.umap`) are stored with Git LFS.

### Tooling
- CI builds the firmware; `tools/flash-firmware.ps1`; release package with
  firmware and `start-demo-hardware.bat`.

## 0.1.0 - 2026-11-13

First runnable version: the light demo end to end.

### Core (C)
- `iotwin-bus`: virtual CAN bus over TCP, forwards frames between all nodes,
  validates and normalises the `candump`-style text protocol.
- `can_sim`: simulated light ECU with a drift-free cyclic control loop,
  automatic reconnect and an interactive console.
- Platform layer for Linux (real-time: `SCHED_FIFO`, CPU pinning, `mlockall`,
  wake-up latency statistics) and Windows (MSYS2 GCC, best effort).
- 36 Catch2 tests including socket integration tests; CI on Linux and Windows.

### Visualizer (Unreal Engine 5.6)
- Bus subsystem with background connection, CAN signal component and
  Blueprint helpers.
- Electrical model: persistent symmetric wiring, cycle-safe power search,
  CAN-controlled relay, visible cable, lamp bulb, clickable wall switch.
- Light demo scene generated at runtime, status HUD with recent bus traffic.

### Tooling
- `tools/package.ps1` builds the Windows release, `tools/run-dev.ps1` and
  `tools/run-core.sh` start the system for development.
