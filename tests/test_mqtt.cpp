// IoTwin - tests for the minimal MQTT codec (libs/mqtt).
#include <catch2/catch_test_macros.hpp>

#include "mqtt.h"

#include <string.h>
#include <string_view>

using std::string_view;

TEST_CASE("mqtt remaining length encoding")
{
  REQUIRE(mqtt_remaining_len_bytes(0) == 1);
  REQUIRE(mqtt_remaining_len_bytes(127) == 1);
  REQUIRE(mqtt_remaining_len_bytes(128) == 2);
  REQUIRE(mqtt_remaining_len_bytes(16383) == 2);
  REQUIRE(mqtt_remaining_len_bytes(16384) == 3);

  uint8_t buf[8];
  REQUIRE(mqtt_fixed_header(buf, sizeof(buf), MQTT_PUBLISH, 0, 300) == 3);
  REQUIRE(buf[0] == (MQTT_PUBLISH << 4));
  REQUIRE(buf[1] == ((300 & 0x7F) | 0x80)); /* continuation bit set */
  REQUIRE(buf[2] == (300 >> 7));
}

TEST_CASE("mqtt connect encodes protocol name and client id")
{
  uint8_t buf[64];
  const int n = mqtt_encode_connect(buf, sizeof(buf), "ci", 60);
  REQUIRE(n == 1 + 1 + 10 + 2 + 2); /* header + rl + protname/level/flags/keepalive + id len + id */
  MqttPacket pkt;
  REQUIRE(mqtt_parse(buf, (size_t)n, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_CONNECT);
  REQUIRE(pkt.remaining == 12u + 2u);
  REQUIRE(memcmp(pkt.body + 2, "MQTT", 4) == 0); /* after 2-byte name length */
  REQUIRE(pkt.body[6] == 4);            /* protocol level 3.1.1 */
  REQUIRE(pkt.body[7] == 0x02);         /* clean session */
}

TEST_CASE("mqtt publish round trip")
{
  uint8_t buf[128];
  const char payload[] = "{\"t\":21.5}";
  const int n = mqtt_encode_publish(buf, sizeof(buf), "home/kitchen", (const uint8_t*)payload, sizeof(payload) - 1, 0, 0, 0);
  REQUIRE(n > 0);
  MqttPacket pkt;
  REQUIRE(mqtt_parse(buf, (size_t)n, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_PUBLISH);
  const char* topic;
  size_t topic_len;
  const uint8_t* pl;
  size_t pl_len;
  REQUIRE(mqtt_parse_publish(&pkt, &topic, &topic_len, &pl, &pl_len) == 0);
  REQUIRE(string_view(topic, topic_len) == "home/kitchen");
  REQUIRE(string_view((const char*)pl, pl_len) == string_view(payload, sizeof(payload) - 1));
}

TEST_CASE("mqtt connack and suback parse")
{
  uint8_t buf[16];
  int n = mqtt_encode_connack(buf, sizeof(buf), 0, 0);
  REQUIRE(n == 4);
  MqttPacket pkt;
  REQUIRE(mqtt_parse(buf, (size_t)n, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_CONNACK);
  REQUIRE(pkt.body[1] == 0); /* accepted */

  const uint8_t codes[] = {0};
  n = mqtt_encode_suback(buf, sizeof(buf), 7, codes, 1);
  REQUIRE(n == 5);
  REQUIRE(mqtt_parse(buf, (size_t)n, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_SUBACK);
  REQUIRE(pkt.body[0] == 0);
  REQUIRE(pkt.body[1] == 7); /* packet id */
  REQUIRE(pkt.body[2] == 0);                     /* granted QoS 0 */
}

TEST_CASE("mqtt truncated input fails")
{
  uint8_t buf[16];
  const int n = mqtt_encode_publish(buf, sizeof(buf), "a", (const uint8_t*)"bb", 2, 0, 0, 0);
  MqttPacket pkt;
  REQUIRE(mqtt_parse(buf, (size_t)n - 1, &pkt) == -1);
  REQUIRE(mqtt_parse(buf, 1, &pkt) == -1);
}

TEST_CASE("mqtt control packets")
{
  uint8_t buf[4];
  REQUIRE(mqtt_encode_pingreq(buf, sizeof(buf)) == 2);
  REQUIRE(buf[0] == (MQTT_PINGREQ << 4));
  REQUIRE(buf[1] == 0);
  REQUIRE(mqtt_encode_pingresp(buf, sizeof(buf)) == 2);
  REQUIRE(buf[0] == (MQTT_PINGRESP << 4));
  REQUIRE(mqtt_encode_disconnect(buf, sizeof(buf)) == 2);
  REQUIRE(buf[0] == (MQTT_DISCONNECT << 4));
}

TEST_CASE("mqtt client stream order")
{
  MqttClientOut out;
  out.len = 0;
  REQUIRE(mqtt_client_connect(&out, "ci") == 0);
  REQUIRE(out.buf[0] == (MQTT_CONNECT << 4));
  const size_t after_connect = out.len;
  REQUIRE(mqtt_client_publish(&out, "t", "x", 1) == 0);
  REQUIRE(out.buf[after_connect] == (MQTT_PUBLISH << 4));
  REQUIRE(mqtt_client_disconnect(&out) == 0);
  REQUIRE(out.buf[out.len - 2] == (MQTT_DISCONNECT << 4));
  REQUIRE(out.len > after_connect);
}

TEST_CASE("mqtt client stream round trip")
{
  MqttClientOut out;
  out.len = 0;
  mqtt_client_connect(&out, "ci");
  mqtt_client_publish(&out, "home/x", "hello", 5);
  // parse the CONNECT at offset 0
  MqttPacket pkt;
  REQUIRE(mqtt_parse(out.buf, out.len, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_CONNECT);
  // skip past it to the PUBLISH
  const size_t rl = pkt.remaining;
  size_t i = 1;
  size_t tmp = rl;
  while (tmp >= 128) { i++; tmp >>= 7; }
  i++; /* the remaining-length bytes */
  i += rl;
  REQUIRE(mqtt_parse(out.buf + i, out.len - i, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_PUBLISH);
  const char* topic; size_t tl; const uint8_t* pl; size_t pnl;
  REQUIRE(mqtt_parse_publish(&pkt, &topic, &tl, &pl, &pnl) == 0);
  REQUIRE(string_view(topic, tl) == "home/x");
  REQUIRE(string_view((const char*)pl, pnl) == "hello");
}

TEST_CASE("mqtt subscribe round trip")
{
  uint8_t buf[64];
  const int n = mqtt_encode_subscribe(buf, sizeof(buf), "home/+/temp", 9, 0);
  REQUIRE(n > 0);
  MqttPacket pkt;
  REQUIRE(mqtt_parse(buf, (size_t)n, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_SUBSCRIBE);
  // variable header: 2-byte packet id, then topic filter (2-byte len + text), then qos
  REQUIRE((pkt.body[0] << 8 | pkt.body[1]) == 9);
  const size_t tlen = (size_t)(pkt.body[2] << 8 | pkt.body[3]);
  REQUIRE(string_view((const char*)pkt.body + 4, tlen) == "home/+/temp");
  REQUIRE(pkt.body[4 + tlen] == 0);
}

TEST_CASE("mqtt event publish retained")
{
  uint8_t buf[128];
  const int n = mqtt_encode_event_publish(buf, sizeof(buf), "F1", "trip", "breaker tripped");
  REQUIRE(n > 0);
  MqttPacket pkt;
  REQUIRE(mqtt_parse(buf, (size_t)n, &pkt) == 0);
  REQUIRE(pkt.type == MQTT_PUBLISH);
  REQUIRE((pkt.flags & 8) != 0); /* retain */
  const char* topic; size_t tl; const uint8_t* pl; size_t pnl;
  REQUIRE(mqtt_parse_publish(&pkt, &topic, &tl, &pl, &pnl) == 0);
  REQUIRE(string_view(topic, tl) == "iotwin/events/F1/trip");
  REQUIRE(string_view((const char*)pl, pnl) == "breaker tripped");
}

#include "mqtt_broker.h"
#include <cstring>

TEST_CASE("mqtt topic matching with + and #")
{
  REQUIRE(mqtt_topic_matches("iotwin/events/+", "iotwin/events/f1"));
  REQUIRE(mqtt_topic_matches("iotwin/events/#", "iotwin/events/f1/trip"));
  REQUIRE(mqtt_topic_matches("iotwin/events/#", "iotwin/events"));
  REQUIRE(mqtt_topic_matches("a/b", "a/b"));
  REQUIRE_FALSE(mqtt_topic_matches("a/b", "a/c"));
  REQUIRE_FALSE(mqtt_topic_matches("a/+", "a/b/c"));
  REQUIRE_FALSE(mqtt_topic_matches("iotwin/events/+", "iotwin/states/f1"));
}

TEST_CASE("mqtt broker: connack, route, retain, wildcard")
{
  MqttBroker b;
  mqtt_broker_init(&b);
  uint8_t in[256], out[512];
  size_t n, on;
  MqttPacket p;

  // CONNECT -> CONNACK(accepted)
  n = (size_t)mqtt_encode_connect(in, sizeof(in), "a", 60);
  REQUIRE(mqtt_broker_handle(&b, in, n, out, sizeof(out), &on) == 0);
  REQUIRE(on > 0);
  REQUIRE(mqtt_parse(out, on, &p) == 0);
  REQUIRE(p.type == MQTT_CONNACK);

  // A subscribes to iotwin/events/#
  n = (size_t)mqtt_encode_subscribe(in, sizeof(in), "iotwin/events/#", 7, 0);
  REQUIRE(mqtt_broker_handle(&b, in, n, out, sizeof(out), &on) == 0);
  REQUIRE(mqtt_parse(out, on, &p) == 0);
  REQUIRE(p.type == MQTT_SUBACK);
  REQUIRE(b.sub_count == 1);

  // B publishes a live message -> A gets it (retain flag clear)
  const uint8_t msg[] = { 't', 'r', 'i', 'p' };
  n = (size_t)mqtt_encode_publish(in, sizeof(in), "iotwin/events/f1/trip", msg, sizeof(msg), 0, 0, 0);
  REQUIRE(mqtt_broker_handle(&b, in, n, out, sizeof(out), &on) == 0);
  REQUIRE(mqtt_parse(out, on, &p) == 0);
  REQUIRE(p.type == MQTT_PUBLISH);
  const char* topic;
  size_t tl;
  const uint8_t* payload;
  size_t pl;
  REQUIRE(mqtt_parse_publish(&p, &topic, &tl, &payload, &pl) == 0);
  REQUIRE(string_view(topic, tl) == "iotwin/events/f1/trip");
  REQUIRE(string_view((const char*)payload, pl) == "trip");
  REQUIRE((p.flags & 0x08) == 0);

  // B publishes a retained message; a new wildcard subscriber gets it at once
  n = (size_t)mqtt_encode_publish(in, sizeof(in), "iotwin/events/f2/overheat", msg, sizeof(msg), 0, 1, 0);
  REQUIRE(mqtt_broker_handle(&b, in, n, out, sizeof(out), &on) == 0);
  REQUIRE(b.retained_count == 1);
  n = (size_t)mqtt_encode_subscribe(in, sizeof(in), "iotwin/events/#", 8, 0);
  REQUIRE(mqtt_broker_handle(&b, in, n, out, sizeof(out), &on) == 0);
  // out now holds SUBACK + retained PUBLISH; find the PUBLISH
  bool got_retained = false;
  size_t off = 0;
  while (off < on)
  {
    MqttPacket q;
    REQUIRE(mqtt_parse(out + off, on - off, &q) == 0);
    if (q.type == MQTT_PUBLISH)
    {
      REQUIRE(mqtt_parse_publish(&q, &topic, &tl, &payload, &pl) == 0);
      REQUIRE(string_view(topic, tl) == "iotwin/events/f2/overheat");
      REQUIRE((q.flags & 0x08) != 0); /* retained flag set on delivery */
      got_retained = true;
    }
    off += 1 + mqtt_remaining_len_bytes(q.remaining) + q.remaining;
  }
  REQUIRE(got_retained);
}

namespace {
struct Collect { uint8_t buf[512]; size_t len; int last_client; };
int collect_deliver(void* user, const MqttDelivery* d) {
  Collect* c = (Collect*)user;
  c->last_client = d->client_id;
  if (c->len + d->len > sizeof(c->buf)) return -1;
  memcpy(c->buf + c->len, d->data, d->len);
  c->len += d->len;
  return 0;
}
} // namespace

TEST_CASE("mqtt broker handle_ex: owner routing and disconnect")
{
  MqttBroker b;
  mqtt_broker_init(&b);
  uint8_t in[256];
  Collect c = {.buf = {0}, .len = 0, .last_client = -1};

  // client 0 connects and subscribes to iotwin/x/#
  size_t n = mqtt_encode_connect(in, sizeof(in), "c0", 60);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, n, 0, &c, collect_deliver) == 0);
  REQUIRE(c.last_client == 0);
  n = mqtt_encode_subscribe(in, sizeof(in), "iotwin/x/#", 1, 7);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, n, 0, &c, collect_deliver) == 0);

  // client 1 publishes to iotwin/x/a -> routed to client 0 (the subscriber)
  n = mqtt_encode_publish(in, sizeof(in), "iotwin/x/a", (const uint8_t*)"hi", 2, 0, 0, 0);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, n, 1, &c, collect_deliver) == 0);
  REQUIRE(c.last_client == 0);
  REQUIRE(c.len > 0);

  // DISCONNECT produces no packet
  in[0] = (uint8_t)(MQTT_DISCONNECT << 4);
  in[1] = 0;
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, 2, 1, &c, collect_deliver) == 0);
  REQUIRE(c.len == 0);
}

TEST_CASE("mqtt broker: QoS 1 publish gets PUBACK")
{
  MqttBroker b;
  mqtt_broker_init(&b);
  uint8_t in[256];
  Collect c = {.buf = {0}, .len = 0, .last_client = -1};

  // QoS-1 PUBLISH with packet id 42 from client 1.
  const int n = mqtt_encode_publish(in, sizeof(in), "t/qos", (const uint8_t*)"x", 1, 1, 0, 42);
  REQUIRE(n > 0);
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 1, &c, collect_deliver) == 0);
  REQUIRE(c.last_client == 1); // ack goes back to the publisher
  MqttPacket p;
  REQUIRE(mqtt_parse(c.buf, c.len, &p) == 0);
  REQUIRE(p.type == MQTT_PUBACK);
  REQUIRE(p.remaining == 2);
  REQUIRE(p.body[0] == 0);
  REQUIRE(p.body[1] == 42);

  // QoS 0 stays silent (no PUBACK).
  c.len = 0;
  const int n0 = mqtt_encode_publish(in, sizeof(in), "t/qos", (const uint8_t*)"x", 1, 0, 0, 0);
  REQUIRE(n0 > 0);
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n0, 1, &c, collect_deliver) == 0);
  REQUIRE(c.len == 0);
}

TEST_CASE("mqtt broker: delivery uses min(pub qos, sub qos)")
{
  MqttBroker b;
  mqtt_broker_init(&b);
  uint8_t in[256];
  Collect c = {.buf = {0}, .len = 0, .last_client = -1};

  // client 0 subscribes with QoS 1.
  int n = mqtt_encode_connect(in, sizeof(in), "c0", 60);
  REQUIRE(n > 0);
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 0, &c, collect_deliver) == 0);
  n = mqtt_encode_subscribe(in, sizeof(in), "t/q", 1, 1);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 0, &c, collect_deliver) == 0);

  // QoS-1 publish -> delivered with QoS 1.
  n = mqtt_encode_publish(in, sizeof(in), "t/q", (const uint8_t*)"x", 1, 1, 0, 3);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 1, &c, collect_deliver) == 0);
  MqttPacket p;
  REQUIRE(mqtt_parse(c.buf, c.len, &p) == 0);
  REQUIRE(p.type == MQTT_PUBLISH);
  REQUIRE(((p.flags >> 1) & 0x03) == 1);

  // QoS-0 publish -> delivered with QoS 0 (min).
  c.len = 0;
  n = mqtt_encode_publish(in, sizeof(in), "t/q", (const uint8_t*)"x", 1, 0, 0, 0);
  REQUIRE(n > 0);
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 1, &c, collect_deliver) == 0);
  REQUIRE(mqtt_parse(c.buf, c.len, &p) == 0);
  REQUIRE(((p.flags >> 1) & 0x03) == 0);
}

TEST_CASE("mqtt broker: QoS 1 duplicate is acked but not re-routed")
{
  MqttBroker b;
  mqtt_broker_init(&b);
  uint8_t in[256];
  Collect c = {.buf = {0}, .len = 0, .last_client = -1};

  int n = mqtt_encode_connect(in, sizeof(in), "c0", 60);
  REQUIRE(n > 0);
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 0, &c, collect_deliver) == 0);
  n = mqtt_encode_subscribe(in, sizeof(in), "t/dup", 1, 0);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 0, &c, collect_deliver) == 0);

  // First QoS-1 publish with pid 9: routed to client 0 + PUBACK to client 1.
  n = mqtt_encode_publish(in, sizeof(in), "t/dup", (const uint8_t*)"x", 1, 1, 0, 9);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 1, &c, collect_deliver) == 0);
  MqttPacket first;
  REQUIRE(mqtt_parse(c.buf, c.len, &first) == 0);
  REQUIRE(first.type == MQTT_PUBLISH); // routed PUBLISH came first

  // Retransmission (same client, same pid): only a PUBACK, no second PUBLISH.
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 1, &c, collect_deliver) == 0);
  MqttPacket p;
  REQUIRE(mqtt_parse(c.buf, c.len, &p) == 0);
  REQUIRE(p.type == MQTT_PUBACK);
  REQUIRE(c.len == 4); // exactly one packet

  // Different pid from the same client is routed again.
  n = mqtt_encode_publish(in, sizeof(in), "t/dup", (const uint8_t*)"y", 1, 1, 0, 10);
  REQUIRE(n > 0);
  c.len = 0;
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 1, &c, collect_deliver) == 0);
  REQUIRE(mqtt_parse(c.buf, c.len, &first) == 0);
  REQUIRE(first.type == MQTT_PUBLISH);
}

TEST_CASE("mqtt broker: QoS 2 flow PUBREC/PUBCOMP")
{
  MqttBroker b;
  mqtt_broker_init(&b);
  uint8_t in[256];
  Collect c = {.buf = {0}, .len = 0, .last_client = -1};

  // QoS-2 PUBLISH -> PUBREC with the same packet id.
  const int n = mqtt_encode_publish(in, sizeof(in), "t/qos2", (const uint8_t*)"x", 1, 2, 0, 7);
  REQUIRE(n > 0);
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)n, 1, &c, collect_deliver) == 0);
  MqttPacket p;
  REQUIRE(mqtt_parse(c.buf, c.len, &p) == 0);
  REQUIRE(p.type == MQTT_PUBREC);
  REQUIRE(p.body[1] == 7);

  // PUBREL -> PUBCOMP.
  c.len = 0;
  const int rn = mqtt_encode_pubrel(in, sizeof(in), 7);
  REQUIRE(rn > 0);
  REQUIRE(mqtt_broker_handle_ex(&b, in, (size_t)rn, 1, &c, collect_deliver) == 0);
  REQUIRE(mqtt_parse(c.buf, c.len, &p) == 0);
  REQUIRE(p.type == MQTT_PUBCOMP);
  REQUIRE(p.body[1] == 7);
}
