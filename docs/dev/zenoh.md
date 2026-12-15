# Zenoh integration

The Zenoh adapter ([libs/zenoh](../../libs/zenoh)) is the network side of the
simulation interface (ADR 0008): it puts values on the bus and takes samples
off it, so a PREEMPT_RT board or a second instance can join a running
installation.

## Build

The adapter is optional and off by default:

```
cmake -B build-zenoh -DIOTWIN_ZENOH=ON
```

It needs a zenoh-c 1.10.2 build (built from source under `third_party/zenoh-c`,
not committed) and a hand-made pkg-config file (`third_party/zenoh-pc/zenoh-c.pc`,
`PKG_CONFIG_PATH` pointing at it). With `IOTWIN_ZENOH=ON` the CTest entry
`zenoh_smoke` runs `el_zenoh_hello`.

## C API

- `el_zenoh_hello(mode, keyexpr, hello)` — one-shot publish (peer mode).
- `el_zenoh_sub(keyexpr, cb, user, stop)` — subscribe; `cb` is called per
  sample until `*stop != 0` (checked every 20 ms), then the session closes.

## CLI

`iotwin-sim` exposes both as script commands (Zenoh build only):

```
publish <keyexpr> <payload>   # one-shot put
sub <keyexpr>                 # print samples until Ctrl-C
```

Live check: run `sub test/iw` in one shell, `publish test/iw hello` in another.

## Payload schema

[libs/zenoh/iotwin_events.fbs](../../libs/zenoh/iotwin_events.fbs) defines the
FlatBuffers `ElectricalEvent` (sim time, category, device, message, value);
the category mirrors `EIoTwinElectricalEventCategory`. Compile with
`flatc --c iotwin_events.fbs`. Until a C encoder exists, payloads are plain
text/JSON; the schema is the agreed wire format for the next step.
