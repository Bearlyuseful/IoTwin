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
