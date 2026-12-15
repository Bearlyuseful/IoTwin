// IoTwin - minimal MQTT 3.1.1 codec (transport-independent bus layer, roadmap).
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  MQTT_CONNECT = 1,
  MQTT_CONNACK = 2,
  MQTT_PUBLISH = 3,
  MQTT_PUBACK = 4,
  MQTT_PUBREC = 5,
  MQTT_PUBREL = 6,
  MQTT_PUBCOMP = 7,
  MQTT_SUBSCRIBE = 8,
  MQTT_SUBACK = 9,
  MQTT_PINGREQ = 12,
  MQTT_PINGRESP = 13,
  MQTT_DISCONNECT = 14
} MqttType;

typedef struct {
  MqttType type;
  uint8_t flags;
  uint32_t remaining;
  const uint8_t* body; /* variable header + payload, remaining bytes */
} MqttPacket;

size_t mqtt_remaining_len_bytes(uint32_t value);
int mqtt_fixed_header(uint8_t* buf, size_t cap, MqttType type, uint8_t flags, size_t remaining);

int mqtt_encode_connect(uint8_t* buf, size_t cap, const char* client_id, uint16_t keepalive_s);
int mqtt_encode_connack(uint8_t* buf, size_t cap, uint8_t session_present, uint8_t return_code);
int mqtt_encode_publish(uint8_t* buf, size_t cap, const char* topic, const uint8_t* payload, size_t len,
                        uint8_t qos, int retain, uint16_t packet_id);
/** Control packets with no variable header (PINGREQ/PINGRESP/DISCONNECT). */
int mqtt_encode_pingreq(uint8_t* buf, size_t cap);
int mqtt_encode_pingresp(uint8_t* buf, size_t cap);
int mqtt_encode_disconnect(uint8_t* buf, size_t cap);
int mqtt_encode_subscribe(uint8_t* buf, size_t cap, const char* topic_filter, uint16_t packet_id, uint8_t qos);
int mqtt_encode_suback(uint8_t* buf, size_t cap, uint16_t packet_id, const uint8_t* return_codes, size_t n);
/** QoS-1 acknowledgement of a PUBLISH (variable header: packet id only). */
int mqtt_encode_puback(uint8_t* buf, size_t cap, uint16_t packet_id);
/** QoS-2 flow: PUBREC (receive), PUBREL (release), PUBCOMP (complete).
 *  PUBREL carries flags 0x02 in the fixed header (MQTT 3.1.1). */
int mqtt_encode_pubrec(uint8_t* buf, size_t cap, uint16_t packet_id);
int mqtt_encode_pubrel(uint8_t* buf, size_t cap, uint16_t packet_id);
int mqtt_encode_pubcomp(uint8_t* buf, size_t cap, uint16_t packet_id);

/** @brief Append-to-buffer client: builds a CONNECT/PUBLISH/DISCONNECT stream. */
typedef struct
{
  uint8_t buf[512];
  size_t len;
} MqttClientOut;

int mqtt_client_connect(MqttClientOut* out, const char* client_id);
int mqtt_client_publish(MqttClientOut* out, const char* topic, const void* payload, size_t len);
int mqtt_client_disconnect(MqttClientOut* out);

/** @brief Retained PUBLISH for one electrical event: topic iotwin/events/<device>/<kind>. */
int mqtt_encode_event_publish(uint8_t* buf, size_t cap, const char* device_id, const char* kind, const char* message);
int mqtt_encode_ping(uint8_t* buf, size_t cap, MqttType type);

int mqtt_parse(const uint8_t* buf, size_t len, MqttPacket* out);
int mqtt_parse_publish(const MqttPacket* pkt, const char** topic, size_t* topic_len, const uint8_t** payload,
                       size_t* payload_len);

#ifdef __cplusplus
}
#endif
