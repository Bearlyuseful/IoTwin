// IoTwin - minimal MQTT broker (transport-independent bus layer, roadmap product 1).
// Single-threaded: feed one incoming packet at a time, get the response
// packet(s) back in an out-buffer. Enough for tests and small bridges.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MQTT_BROKER_MAX_SUBS 32
#define MQTT_BROKER_MAX_RETAINED 32
#define MQTT_BROKER_TOPIC_MAX 128
#define MQTT_BROKER_PAYLOAD_MAX 256

typedef struct {
  char topic[MQTT_BROKER_TOPIC_MAX];
  uint8_t qos;
} MqttBrokerSub;

typedef struct {
  char topic[MQTT_BROKER_TOPIC_MAX];
  uint8_t payload[MQTT_BROKER_PAYLOAD_MAX];
  size_t len;
} MqttBrokerRetained;

typedef struct {
  MqttBrokerSub subs[MQTT_BROKER_MAX_SUBS];
  size_t sub_count;
  MqttBrokerRetained retained[MQTT_BROKER_MAX_RETAINED];
  size_t retained_count;
} MqttBroker;

void mqtt_broker_init(MqttBroker* b);

/** MQTT topic filter match with + (one level) and # (rest, incl. none). */
int mqtt_topic_matches(const char* filter, const char* topic);

/**
 * Handle one incoming packet. Appends the response packet(s) (CONNACK,
 * SUBACK + retained deliveries, routed PUBLISHes, PINGRESP) to out.
 * Returns 0 on success, -1 on a parse error or an out-buffer that is too
 * small. *out_len is the total length written.
 */
int mqtt_broker_handle(MqttBroker* b, const uint8_t* in, size_t len, uint8_t* out, size_t cap, size_t* out_len);

#ifdef __cplusplus
}
#endif
