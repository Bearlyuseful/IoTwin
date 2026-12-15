# Representing the simulation core in Unreal (plan)

Status: plan (2026-12-11); Phase A and the cable-temperature slice of Phase B
are implemented as code (2026-12-15, not yet compiled - no UE toolchain here).
The electrical core (`libs/elsim`) has grown well
past what the visualizer shows: fault generator, rule engine, conductor
heating, IEC 60898-1 trip curves, reactive loads and three-phase motors.
This document maps every core feature to a representation in Unreal and
orders the work into four independently shippable phases.

## What the visualizer already shows

The core runs **in process** ([ADR 0008](../adr/0008-simulation-interface.md)):
`UIoTwinElectricalSubsystem` builds the model from the scene, steps it on the
`IoTwinElectrical` thread (10 ms), and hands snapshots + events to the scene.

| Core concept | UE representation |
|---|---|
| Installation | scene actors: `APowerSourceActor` (TN-S 230 V, Ze 0.35 Ω, B10, relay/dimmer), `AElectricalCableActor` (3-core, default 1.5 mm²), `UElectricalDeviceComponent` (resistive load), `ALampActor`, `AWallSwitchActor` |
| Conductors L/N/PE | `UElectricalPortComponent` (symmetric port lists, saved with the level) |
| Device state | `FIoTwinElectricalState`: voltage, current, power, residual, level, on, tripped, powered |
| Events | text delegate (`FOnElectricalEvent`) |
| Interaction | **F** short at lamp, **R** reset breakers; wall switch via CAN 0x200 |

## Gap analysis — core features without a UE representation

| # | Core feature | Where | UE status |
|---|---|---|---|
| 1 | Fault generator (8 kinds, seeded random) | `el_faultgen` | CLI only |
| 2 | Rule engine (6 checks, structured results) | `el_rules` | CLI only |
| 3 | Conductor heating (I²R(T), 70 °C limit) | `elsim.c` | snapshot carries `connection_temp_c` — **not drawn** |
| 4 | IEC 60898-1 trip curves (thermal memory, 1.13/1.45/2.55 × In) | `elsim.c` | breaker trips, but no heat/curve feedback |
| 5 | Reactive loads, power factor, 400 V star motor | `elsim.c` | no motor/fan actor, no cos φ display |
| 6 | Measurements (U, Z, insulation R) | `el_model_measure_*` | no tool |
| 7 | RCD test button | `EL_CMD_PRESS_TEST` | command exists, no actor control |
| 8 | Fuse replacement (spares) | `el_model_reset` | reset exists, no inventory |
| 9 | Event semantics (trip / overheat / residual) | events | text only, no category/visual language |
| 10 | House generator (up to 96 circuits) | `el_generate` | no large scene |
| 11 | Installation JSON import | `el_install` | scene builds model, not the reverse |
| 12 | Schematic view | `Source/IoTwin/Schematic` | CAN systems only, no electrical state |

## Phase A — Adapter surface (core bridge, S)

Make the new core features callable from Blueprints; no new visuals yet.

- `UIoTwinElectricalSubsystem`: BlueprintCallable `RunRules(ruleId)`,
  `ApplyFault(kind, seed)`, `MeasureU/MeasureZ/MeasureRiso(a, b)`,
  `SetConnectionOpen(conn, open)`, `PressTest(rcd)` — all map 1:1 onto
  `el_rules_run`, `el_faultgen_apply`, `el_model_measure_*`, `el_session_send`.
- Expose per-connection temperature (snapshot already has it) as a Blueprint
  getter `GetCableTempC(connectionId)`.
- Event delegate gains a category enum (trip / overheat / residual / fault)
  instead of free text only.
- Tests: automation test that applies every faultgen kind through the
  subsystem and expects the matching event category; rules bridge returns the
  same verdicts as the CLI on `demo-flat`.

## Phase B — Visual language (M)

- **Cable temperature**: colour ramp on `AElectricalCableActor` (ambient →
  70 °C, emissive above 60 °C), tooltip/HUD readout in °C; overheat event
  flashes the cable.
- **Breaker/RCD**: thermal-memory bar (how close the IEC curve is to tripping,
  from the device's heat integral), trip-time readout; housing already amber
  when tripped. **RCD test button** actor interaction. **Fuse**: blown fuse
  turns dark, replacement from a spare inventory (count in HUD).
- **Event feed**: HUD list with categories and timestamps, click focuses the
  actor; replaces the raw text log.
- Tests: unattended run with `fault overload` — assert cable temp rises and
  the overheat event fires with category; screenshot diff of the colour ramp.

## Phase C — Training tools (M–L, product 3)

- **Fault panel**: pick kind + seed (deterministic!), apply, "reveal" toggle;
  the injected fault is part of the save so a training round can be replayed.
- **Rule inspector**: run all rules, list verdicts colour-coded
  (pass/warn/fail/n-a), click a result → focus target actor, live re-run after
  every wiring change.
- **Multimeter**: virtual device with two leads (drag to ports), reads
  U / Z / Riso; the five safety rules as a checklist gate before measuring.
- **Assessment**: score = faults found + fixes + measurements; seed and
  installation id recorded for reproducibility.
- Tests: scripted training round (apply seed 42, run rules, fix wrong-breaker,
  re-run → pass) as an automation test.

## Phase D — Scale and assets (L)

- **Motor/fan actors**: 400 V star motor (inrush, stall, cos φ readout),
  matching the ECU's fan path; reactive-load numbers in the state struct.
- **House generator scene**: load `el_generate_house` (96 circuits measured
  < 1 ms solver) as a whole-house level for training and perf.
- **Installation JSON import**: `el_install` → scene actors (the reverse of
  today's model builder), so `data/installations/*.json` become levels.
- **Schematic overlay**: electrical state (temp, tripped, residual) in the
  TAB schematic next to the CAN view.
- Tests: perf smoke (house scene, FPS + solver time), JSON round-trip
  (export scene → import → same verdicts).

## Order and dependencies

A → B → C → D; A unblocks B and C, C is the product-3 core, D is scale.
Each phase ends with its tests green and a demo scene that shows it.

## Open decisions

- Fault panel in the training product: diegetic (tool belt) or HUD?
- Multimeter leads: physical actors or a screen-space UI?
- House-generator scenes: one giant level or streaming worlds?
