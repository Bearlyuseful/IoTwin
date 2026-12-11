# Origin Coloring (docs/dev/origin-coloring.md)

The wall switch reports *where* a switch event came from, and the lamp in the
visualizer colours itself accordingly. Useful to tell apart events triggered
by the physical NUCLEO-G0B1RE button B1 from events triggered in the
visualizer itself (clicks and the SPACE shortcut).

## CAN frame

The information rides in the existing `SWITCH_STATE` frame (id `0x200`, see
`data/dbc/iotwin.dbc`, signal `SwitchOrigin`, message length 3 bytes):

| Byte | Content |
|------|---------|
| 0    | bit 0 = switch position (`SwitchOn`) |
| 1    | reserved |
| 2    | origin (`SwitchOrigin`): `0x01` = NUCLEO-G0B1RE, `0x02` = visualizer shortcut |

Both bytes travel in **one frame**: `UCanByteSignalComponent::Transmit()`
bases its frame on the last one seen for the id and only writes its own byte,
so a component that binds byte 0 and one that binds byte 2 of the same id do
not overwrite each other. Receivers that only look at byte 0 (light ECU,
gateway) are unaffected.

## Visualizer

- `AWallSwitchActor` has an `Origin` property (default `0x01` = NUCLEO) and an
  `OriginSignal` component (`UCanByteSignalComponent`, transmit, id `0x200`,
  byte index 2) that sends the origin together with the switch state.
- `ALampActor` receives the origin with a second `OriginSignal` component and
  picks the bulb colour from state + origin:

| Lamp state | Origin | Colour |
|------------|--------|--------|
| off        | any    | `BulbOffColor` (dark red) |
| on         | `0x01` | `NucleoOnColor` (green) |
| on         | `0x02` | `ShortcutOnColor` (blue) |
| on         | other  | `BulbOnColor` (white, default) |

All colours are `EditAnywhere` properties, so levels can restyle them.

## Firmware

`gateway_on_button()` in `firmware/app/gateway.c` sends `SWITCH_STATE` with
three bytes: position in byte 0 and origin `0x01` in byte 2, so a button press
on the board lights the visualizer lamp green.

## Compatibility

- The origin byte is optional: frames without byte 2 are simply ignored by the
  lamp (`HandleFrame` skips frames that are too short), and the lamp falls
  back to `BulbOnColor`.
- `UCanSignalComponent` (bit-level) is unchanged; `UCanByteSignalComponent`
  (byte-level) was added for this feature and can bind any byte of any id.
