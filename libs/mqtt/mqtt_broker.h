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
  int owner; /* connection id that subscribed (see mqtt_broker_handle_ex) */
} MqttBrokerSub;

typedef struct {
  char topic[MQTT_BROKER_TOPIC_MAX];
  uint8_t payload[MQTT_BROKER_PAYLOAD_MAX];
  size_t len;
} MqttBrokerRetained;

#define MQTT_BROKER_DUP_SLOTS 16 /* small ring of (client, packet-id) seen for QoS>=1 */

typedef struct {
  MqttBrokerSub subs[MQTT_BROKER_MAX_SUBS];
  size_t sub_count;
  MqttBrokerRetained retained[MQTT_BROKER_MAX_RETAINED];
  size_t retained_count;
  int seen_client[MQTT_BROKER_DUP_SLOTS];
  uint16_t seen_pid[MQTT_BROKER_DUP_SLOTS];
  size_t seen_next; /* ring write index */
  uint16_t pid_counter; /* packet ids for QoS>0 deliveries (retransmit key) */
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

typedef struct {
  int client_id;      /* the connection the packet belongs to */
  const uint8_t* data;
  size_t len;
} MqttDelivery;

/**
 * Like mqtt_broker_handle, but every response packet is handed to deliver()
 * with its target client id (subscriptions carry an owner). New subscriptions
 * from client_id are stored with that owner. Returns 0 on success, -1 on a
 * parse error or if deliver returns nonzero.
 */
int mqtt_broker_handle_ex(MqttBroker* b, const uint8_t* in, size_t len, int client_id, void* user,
                          int (*deliver)(void* user, const MqttDelivery* d));

#ifdef __cplusplus
}
#endif
