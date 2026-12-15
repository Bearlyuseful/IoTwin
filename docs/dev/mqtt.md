# MQTT bus layer (libs/mqtt)

Minimal MQTT 3.1.1 codec, the start of the transport-agnostic bus layer
(roadmap: "home IoT protocols on a transport-agnostic bus layer").

## API
- `mqtt_remaining_len_bytes` / `mqtt_fixed_header` – variable-length header.
- Encoders: `mqtt_encode_connect`, `_connack`, `_publish` (qos + retain),
  `_subscribe`, `_suback`, `_pingreq`, `_pingresp`, `_disconnect`.
- `mqtt_parse` fills an `MqttPacket` (type, flags, remaining, body);
  `mqtt_parse_publish` extracts topic + payload.

## Broker (`mqtt_broker.h/.c`)
A minimal single-threaded broker: feed one incoming packet with
`mqtt_broker_handle(b, in, len, out, cap, &out_len)`, get the response
packet(s) back (CONNACK, SUBACK + immediate retained deliveries, routed
PUBLISHes, PINGRESP). Subscriptions with `+`/`#` filters (`mqtt_topic_matches`,
including the "sport/# matches sport" rule), retained messages stored per
topic and delivered to new subscribers with the retain flag set. Enough for
tests and small bridges; no persistence, no QoS > 0, no session state.

## Tests
`tests/test_mqtt.cpp` (Catch2, tag-free "MQTT*" cases): remaining-length
encoding, CONNECT layout, PUBLISH round trip, CONNACK/SUBACK parse, control
packets, topic matching, broker route/retain/wildcard flow. Run:
`./build/bin/iotwin_tests "MQTT*"`.

## Next
- [x] UE retained PUBLISH pro Gerät: Delegate `FOnMqttDeviceEvent`
      (DeviceId, Kind, Text) + `OnMqttDeviceEvent` im Subsystem; Kind =
      Kleinbuchstaben-Kategorie, Topic-Schema wie `mqtt_encode_event_publish`
      (retained). BP verdrahtet den Publisher.
- [x] Zenoh<->MQTT bridge: `apps/zenoh_mqtt_bridge` (Keyexpr → MQTT-PUBLISH,
      IOTWIN_ZENOH-guarded); Rückrichtung `--to-zenoh --filter` via el_zenoh_pub.
- [~] QoS > 0: QoS-1 → PUBACK und QoS-2 → PUBREC/PUBCOMP erledigt;
      Retransmits/Duplikat-Schutz offen.
