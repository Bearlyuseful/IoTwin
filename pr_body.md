## Release 0.6.0 — sensors/automation (E2), fan & motor (E3), UDS extensions, bus reliability

22 commits since v0.4.0. All tests green: **200/200** (gcc-debug and gcc-release, ctest).

### E2 — Sensors and automation (0.5.0)
- New `apps/can_sensor`: bus node sending `SENSOR_DATA` (0x202) cyclically (300 ms), lux simulator + test-bench commands.
- Light ECU automatic mode: lamp on below 30 lx / off above 45 lx (hysteresis), dimming curve.
- Protocol: `SWITCH_STATE` (0x200) gained a third origin byte; new `SENSOR_DATA` message.
- Visualizer: `CanByteSignalComponent` (per-byte transmit), origin coloring, live "Ambient" lux line in HUD, benchmark hooks.
- Scenarios: `dusk-auto.scn`, `sensor-fail.scn`. Docs: `docs/dev/sensors.md`.

### E3 — Fan and motor load (0.6.0, part 1)
- Power model: motor load with RPM ramp-up, back-EMF, inrush and stall current (`step_motor`, 20 ms substeps so fuse/protection see RMS/peak correctly).
- Light ECU: second `PowerPath fan`, `SWITCH_FAN` input (0x203), `FAN_STATUS` output (0x111, 200 ms), DBC 0.5.
- Diagnostics: DTC `B1005-11` fan stall (200 ms debounce, latched), `B1006-13` fan fuse, DID `0x0108` fan flags.
- Component database now drives the power-model parameters (`can_sim --components`); new components: fan motor, fan/lamp fuses, smart switch, lamp.
- Scenario `fan-stall.scn` (23 steps): inrush -> stall DTC -> fuse blow -> replacement -> clean restart -> DTC memory clear.

### UDS extensions
- **SecurityAccess (27)**: odd seed / even key pairing, built-in placeholder algorithm or application handlers, lockout (NRC 35/36/37), re-lock on session change.
- **RoutineControl (31)**: start/stop/requestResults with statusRecord; light-ECU routine `FF01` output self-test.
- **Firmware download (34/36/37)**: programming-session gated, dataFormatIdentifier 0x01..0x06, block sequence 0x00..0xFF with wrap, NRC 72/73, server-side byte counting; `uds_client download <file>` runs the whole flow.
- `uds_client`: `security`, `key`, `routine start|stop|results` commands.

### Bus reliability and performance (PLAN D + perf study)
- ISO 11898-1 error confinement: TX error counter, error-active/error-passive/warning states, bus-off with recovery, error frames on `apps/bus` wire format.
- Backpressure cap + batched writes fix the saturation collapse found in the performance study (`apps/bus_stress`); see `docs/dev/performance.md` for the measurements and the solutions proposed.

### Versioning / packaging
- `CMakeLists.txt` -> `VERSION 0.6.0` (propagates as `IOTWIN_VERSION` to `can_sim`/`can_sensor`).
- `CHANGELOG.md` 0.6.0 entry, `tools/package.ps1` default version 0.6.0, `docs/roadmap.md` status updated.

### Testing
- 200/200 ctest (gcc-debug + gcc-release): motor model (16), fan ECU (4), UDS SecurityAccess/RoutineControl (5), firmware download (2), bus error confinement, component params (8), scenario tests incl. `fan-stall`, `dusk-auto`, `sensor-fail`.

### Docs
- Updated: `docs/dev/power.md` (fan/motor), `docs/dev/protocol.md` (signal tables), `docs/dev/diagnostics.md` (SecurityAccess, RoutineControl, firmware download), `docs/dev/performance.md`, `docs/dev/sensors.md`, `docs/roadmap.md`.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
