# Power and Dimming

The light ECU (`can_sim`) has a dimmable lamp output with an electrical model,
so current, voltage, a fuse and electrical faults behave like on a real
control unit. The NUCLEO gateway dims its LED with PWM accordingly.

```
supply 12.6 V, Ri 50 mOhm -- fuse 3 A slow -- smart high-side switch (PWM) -- 20 mOhm -- 21 W bulb -- GND
```

## Dimming

| Source | How |
|--------|-----|
| Visualizer | mouse wheel: `DIMMER_CMD` in 10 % steps |
| Any node, scenario | `send 201#32` (`DIMMER_CMD`, data[0] = 0..100 %) |
| `can_sim` console / test bench | `dim 50` |
| UDS | `uds_client session extended + write 0105 32` |

The ECU sends the brightness in `LAMP_CMD` byte 1 (`LampLevel`). The
visualizer's lamp and the gateway's LED (TIM2 PWM, 1 kHz) follow it. Senders
that only send byte 0 still work: receivers treat a missing byte as 100 %.

## Electrical model (`libs/power`)

`PowerPath` is a quasi-static model that is advanced every control step:

- **Supply:** open-circuit voltage and internal resistance; the terminal
  voltage drops with the current.
- **Fuse (3 A, slow blow):** I²t model. While the RMS current is above the
  rating, the excess `(I² - In²) * t` heats it up. It blows at 40 A²s and
  cools down at 5 A²s/s below the rating.
- **Smart high-side switch:** PWM, current sense, shutdown above 15 A and a
  retry every 100 ms (thermal restart). Switching the output off resets it.
- **Load:** resistive, `R = U² / P` (21 W at 12 V gives 6.86 Ω, about 1.82 A
  at 12.6 V), or an inductive motor load (E3, see below).

With PWM the average current is `duty * I_on`, and the fuse sees the RMS
value `sqrt(duty) * I_on`. The motor current is continuous (winding
inductance); the fuse sees its mean square, the switch protection its peak.

## Fan (motor load, E3)

The second output of the ECU drives a 12 V fan (`power_path_init_motor`):

- **Motor:** quasi-static DC motor, `I = (duty·U − back-EMF·n) / R_winding`
  with the speed `n` in per unit (1.0 = nominal). Demo parameters: winding
  1.68 Ω, back-EMF 10.08 V, mechanical time constant 1 s.
- **Inrush:** at standstill the back-EMF is 0, so the locked rotor current
  flows: about 7.2 A (5× the running current of 1.44 A). The rotor
  accelerates, the back-EMF grows, the current decays to the running value
  within about 0.5 s. The 3 A slow fuse survives a normal start.
- **Fan load:** the torque grows with the square of the speed; at 50 % duty
  the equilibrium speed is about 55 %.
- **Coast-down:** while the output is off the rotor keeps spinning (no
  regenerative braking); restarting from a spinning rotor needs no inrush.
- **Stall:** a blocked rotor keeps the locked rotor current; the stall
  monitor (200 ms debounce, so a normal start never triggers it) sets
  `B1005-11`, and the fuse blows after about 0.93 s (`B1006-13`).

Console: `fan on|off`, `fault fan-stall on|off`, `fuse replace fan`.

## Parameters from the component database (E3)

`can_sim` loads the power model parameters at startup from the component
database (`--components DIR`, default `data/components`) instead of using the
built-in defaults of `libs/power`:

| Part | Component id | File | Parameters |
|------|--------------|------|------------|
| lamp | `generic.lamp-12v-21w` | `appliances/` | `rated_power`, `rated_voltage`, `power_factor` |
| lamp fuse | `generic.fuse-lamp-3a` | `protection/` | `rated_a`, `melting_i2t`, `cooling_i2t` |
| smart switch | `generic.hs-switch-12v` | `switches/` | `current_limit_a`, `restart_time` |
| fan motor | `generic.fan-12v` | `actuators/` | `winding_ohm`, `spin_up_time_s`, `running_current` (or `rated_power`/`rated_voltage`) |
| fan fuse | `generic.fuse-fan-40a2s` | `protection/` | `melting_i2t` (plus optionally `rated_a`, `cooling_i2t`) |

Details:

- The component file is found by id: dots become dashes, the file is searched
  directly under the directory and in its category subdirectories.
- The fan back-EMF is not a database parameter: it follows from the running
  current and the loop resistance (`U − I_running·(R_winding + R_supply + R_wire)`),
  so changing `winding_ohm` or `running_current` keeps the model consistent.
- A missing or invalid component keeps the built-in default and logs a warning;
  the simulator never fails to start because of data.
- Console `params` shows the active values and the component file of each part.
- The unit test `test_component_params` verifies that the demo database
  reproduces the built-in demo model exactly, so the scenario timings do not
  change when the parameters come from the database.

## Faults and what the ECU sees

Faults change the circuit. The ECU's monitors only use measured values
(current sense, supply voltage), like real software:

| Fault (`fault ... on`) | Circuit | Reaction | DTC |
|-------------------------|---------|----------|-----|
| `short` | load resistance 0 | switch shuts down, retries every 100 ms | `B1001-11` |
| `open` | no load | no current although on | `B1001-13` |
| `overload` | bulb with 3x power (63 W, 5.3 A) | overcurrent after 200 ms; fuse blows after about 2 s, lamp dark | `B1001-19`, then `B1003-13` |
| `supply` | 9.8 V source | supply below 10.5 V | `B1002-16` |
| `fan-stall` | fan rotor blocked (speed 0) | locked rotor current 7.2 A; stall DTC after 200 ms, fan fuse blows after about 0.93 s | `B1005-11`, then `B1006-13` |

A blown fuse stays blown until `fuse replace` (console or `bench ecu fuse replace`);
the fan fuse with `fuse replace fan`.
Removing the overload alone does not bring the lamp back.

## LAMP_STATUS (0x101)

Sent by the ECU every 200 ms, Intel byte order (see `data/dbc/iotwin.dbc`):

| Bytes | Signal | Unit |
|-------|--------|------|
| 0-1 | `LampCurrent` | mA (factor 0.001 A) |
| 2-3 | `SupplyVoltage` | mV (factor 0.001 V) |
| 4 | `OutputDuty` | % |
| 5 bit 0 | `FuseBlown` | |
| 5 bit 1 | `Overcurrent` (DTC test failed) | |
| 5 bit 2 | `ShortShutdown` | |

The visualizer HUD shows current and voltage from it, the schematic view
decodes it at the ECU node.

## FAN_STATUS (0x111)

Sent by the ECU every 200 ms, same layout as `LAMP_STATUS`:

| Bytes | Signal | Unit |
|-------|--------|------|
| 0-1 | `FanCurrent` | mA (factor 0.001 A) |
| 2-3 | `FanSupplyVoltage` | mV (factor 0.001 V) |
| 4 | `FanSpeed` | % of nominal speed (0..150) |
| 5 bit 0 | `FanStalled` (DTC test failed) | |
| 5 bit 1 | `FanFuseBlown` | |
| 5 bit 2 | `FanProtected` (switch shutdown) | |

## Diagnostics

| DID | Content |
|-----|---------|
| `0104` | measured supply voltage, mV |
| `0105` | brightness 0..100 % (read/write, extended session) |
| `0106` | lamp current, mA |
| `0107` | fuse: blown (0/1), heat in % of the melting integral |
| `0108` | fan output flags: bit 0 on, 1 stalled, 2 fuse blown, 3 switch protected |
| `0204` (gateway) | LED brightness: commanded %, measured % |

The gateway measures its own PWM: it samples the LED pin's input register for
about 5 ms. This checks the real pin and not just the timer registers.
Verified on the NUCLEO: 100/50/25/10/0 % commanded gave the same values measured.

## Scenarios

`data/scenarios/light-demo/dimmer.scn` and `overload-fuse.scn` check brightness,
current, overcurrent and fuse automatically; `fan-stall.scn` checks the motor
start, the stall DTC, the fan fuse and its replacement (CTest `scenarios`).
