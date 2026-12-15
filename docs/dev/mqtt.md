# MQTT bus layer (libs/mqtt)

Minimal MQTT 3.1.1 codec, the start of the transport-agnostic bus layer
(roadmap: "home IoT protocols on a transport-agnostic bus layer").

## API
- `mqtt_remaining_len_bytes` / `mqtt_fixed_header` – variable-length header.
- Encoders: `mqtt_encode_connect`, `_connack`, `_publish` (qos + retain),
  `_subscribe`, `_suback`, `_pingreq`, `_pingresp`, `_disconnect`.
- `mqtt_parse` fills an `MqttPacket` (type, flags, remaining, body);
  `mqtt_parse_publish` extracts topic + payload.

## Tests
`tests/test_mqtt.cpp` (Catch2, tag-free "MQTT*" cases): remaining-length
encoding, CONNECT layout, PUBLISH round trip, CONNACK/SUBACK parse, control
packets. Run: `./build/bin/iotwin_tests "MQTT*"`.

## Next
A client state machine (CONNECT -> CONNACK -> PUBLISH loop) and a broker-free
loopback test; then wire electrical events (OnElectricalEventCategorized) to a
retained PUBLISH on a per-device topic.
