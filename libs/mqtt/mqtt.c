// IoTwin - minimal MQTT 3.1.1 codec: see mqtt.h.
#include "mqtt.h"

#include <stdio.h>
#include <string.h>

size_t mqtt_remaining_len_bytes(uint32_t value)
{
  size_t n = 1;
  while (value >= 128u)
  {
    value /= 128u;
    n++;
  }
  return n;
}

int mqtt_fixed_header(uint8_t* buf, size_t cap, MqttType type, uint8_t flags, size_t remaining)
{
  const size_t rlen = mqtt_remaining_len_bytes((uint32_t)remaining);
  if (buf == NULL || cap < 1u + rlen)
  {
    return -1;
  }
  buf[0] = (uint8_t)(((uint8_t)type << 4) | (flags & 0x0Fu));
  size_t i = 1;
  size_t value = remaining;
  do
  {
    uint8_t byte = (uint8_t)(value % 128u);
    value /= 128u;
    if (value > 0)
    {
      byte |= 0x80u;
    }
    buf[i++] = byte;
  } while (value > 0);
  return (int)(1 + rlen);
}

static int put_u16(uint8_t* buf, size_t cap, size_t at, uint16_t value)
{
  if (cap < at + 2)
  {
    return -1;
  }
  buf[at] = (uint8_t)(value >> 8);
  buf[at + 1] = (uint8_t)(value & 0xFF);
  return 0;
}

int mqtt_encode_connect(uint8_t* buf, size_t cap, const char* client_id, uint16_t keepalive_s)
{
  if (client_id == NULL)
  {
    return -1;
  }
  const size_t idlen = strlen(client_id);
  const size_t remaining = 10u + 2u + idlen; /* protocol name+level+flags+keepalive, client id */
  const int head = mqtt_fixed_header(buf, cap, MQTT_CONNECT, 0, remaining);
  if (head < 0)
  {
    return -1;
  }
  size_t at = (size_t)head;
  if (cap < at + 12)
  {
    return -1;
  }
  buf[at++] = 0x00;
  buf[at++] = 0x04;
  memcpy(buf + at, "MQTT", 4);
  at += 4;
  buf[at++] = 0x04; /* protocol level 4 (3.1.1) */
  buf[at++] = 0x02; /* clean session */
  if (put_u16(buf, cap, at, keepalive_s) < 0)
  {
    return -1;
  }
  at += 2;
  if (cap < at + 2 + idlen)
  {
    return -1;
  }
  buf[at++] = (uint8_t)(idlen >> 8);
  buf[at++] = (uint8_t)(idlen & 0xFF);
  memcpy(buf + at, client_id, idlen);
  return (int)(head + remaining);
}

int mqtt_encode_connack(uint8_t* buf, size_t cap, uint8_t session_present, uint8_t return_code)
{
  const int head = mqtt_fixed_header(buf, cap, MQTT_CONNACK, 0, 2);
  if (head < 0 || cap < (size_t)head + 2)
  {
    return -1;
  }
  buf[head + 0] = (uint8_t)(session_present & 1u);
  buf[head + 1] = return_code;
  return head + 2;
}

int mqtt_encode_publish(uint8_t* buf, size_t cap, const char* topic, const uint8_t* payload, size_t len,
                        uint8_t qos, int retain, uint16_t packet_id)
{
  if (topic == NULL)
  {
    return -1;
  }
  const size_t tlen = strlen(topic);
  size_t remaining = 2u + tlen + len;
  if (qos > 0)
  {
    remaining += 2;
  }
  const int head = mqtt_fixed_header(buf, cap, MQTT_PUBLISH, (uint8_t)((retain ? 8 : 0) | (qos << 1)), remaining);
  if (head < 0)
  {
    return -1;
  }
  size_t at = (size_t)head;
  if (put_u16(buf, cap, at, (uint16_t)tlen) < 0)
  {
    return -1;
  }
  at += 2;
  if (cap < at + tlen)
  {
    return -1;
  }
  memcpy(buf + at, topic, tlen);
  at += tlen;
  if (qos > 0)
  {
    if (put_u16(buf, cap, at, packet_id) < 0)
    {
      return -1;
    }
    at += 2;
  }
  if (len > 0)
  {
    if (cap < at + len)
    {
      return -1;
    }
    memcpy(buf + at, payload, len);
  }
  return (int)(head + remaining);
}

int mqtt_encode_subscribe(uint8_t* buf, size_t cap, const char* topic_filter, uint16_t packet_id, uint8_t qos)
{
  if (topic_filter == NULL)
  {
    return -1;
  }
  const size_t tlen = strlen(topic_filter);
  const size_t remaining = 2u + 2u + tlen + 1u; /* packet id, topic, qos */
  const int head = mqtt_fixed_header(buf, cap, MQTT_SUBSCRIBE, 2u, remaining);
  if (head < 0)
  {
    return -1;
  }
  size_t at = (size_t)head;
  if (put_u16(buf, cap, at, packet_id) < 0)
  {
    return -1;
  }
  at += 2;
  if (put_u16(buf, cap, at, (uint16_t)tlen) < 0)
  {
    return -1;
  }
  at += 2;
  if (cap < at + tlen + 1)
  {
    return -1;
  }
  memcpy(buf + at, topic_filter, tlen);
  at += tlen;
  buf[at] = qos;
  return (int)(head + remaining);
}

int mqtt_encode_pingreq(uint8_t* buf, size_t cap)
{
  return mqtt_fixed_header(buf, cap, MQTT_PINGREQ, 0, 0);
}

int mqtt_encode_pingresp(uint8_t* buf, size_t cap)
{
  return mqtt_fixed_header(buf, cap, MQTT_PINGRESP, 0, 0);
}

int mqtt_encode_disconnect(uint8_t* buf, size_t cap)
{
  return mqtt_fixed_header(buf, cap, MQTT_DISCONNECT, 0, 0);
}

int mqtt_client_connect(MqttClientOut* out, const char* client_id)
{
  const int n = mqtt_encode_connect(out->buf + out->len, sizeof(out->buf) - out->len, client_id, 60);
  if (n < 0) { return -1; }
  out->len += (size_t)n;
  return 0;
}

int mqtt_client_publish(MqttClientOut* out, const char* topic, const void* payload, size_t len)
{
  const int n = mqtt_encode_publish(out->buf + out->len, sizeof(out->buf) - out->len, topic, (const uint8_t*)payload, len, 0, 0, 0);
  if (n < 0) { return -1; }
  out->len += (size_t)n;
  return 0;
}

int mqtt_encode_event_publish(uint8_t* buf, size_t cap, const char* device_id, const char* kind, const char* message)
{
  if (device_id == NULL || kind == NULL || message == NULL)
  {
    return -1;
  }
  char topic[128];
  snprintf(topic, sizeof(topic), "iotwin/events/%s/%s", device_id, kind);
  return mqtt_encode_publish(buf, cap, topic, (const uint8_t*)message, strlen(message), 0, 1, 0);
}

int mqtt_client_disconnect(MqttClientOut* out)
{
  const int n = mqtt_encode_disconnect(out->buf + out->len, sizeof(out->buf) - out->len);
  if (n < 0) { return -1; }
  out->len += (size_t)n;
  return 0;
}

int mqtt_encode_suback(uint8_t* buf, size_t cap, uint16_t packet_id, const uint8_t* return_codes, size_t n)
{
  const size_t remaining = 2u + n;
  const int head = mqtt_fixed_header(buf, cap, MQTT_SUBACK, 0, remaining);
  if (head < 0)
  {
    return -1;
  }
  size_t at = (size_t)head;
  if (put_u16(buf, cap, at, packet_id) < 0)
  {
    return -1;
  }
  at += 2;
  if (n > 0 && (cap < at + n))
  {
    return -1;
  }
  if (n > 0)
  {
    memcpy(buf + at, return_codes, n);
  }
  return (int)(head + remaining);
}

int mqtt_encode_puback(uint8_t* buf, size_t cap, uint16_t packet_id)
{
  const int head = mqtt_fixed_header(buf, cap, MQTT_PUBACK, 0, 2);
  if (head < 0)
  {
    return -1;
  }
  if (put_u16(buf, cap, (size_t)head, packet_id) < 0)
  {
    return -1;
  }
  return head + 2;
}

int mqtt_encode_pubrec(uint8_t* buf, size_t cap, uint16_t packet_id)
{
  const int head = mqtt_fixed_header(buf, cap, MQTT_PUBREC, 0, 2);
  if (head < 0) { return -1; }
  if (put_u16(buf, cap, (size_t)head, packet_id) < 0) { return -1; }
  return head + 2;
}

int mqtt_encode_pubrel(uint8_t* buf, size_t cap, uint16_t packet_id)
{
  const int head = mqtt_fixed_header(buf, cap, MQTT_PUBREL, 0x02, 2);
  if (head < 0) { return -1; }
  if (put_u16(buf, cap, (size_t)head, packet_id) < 0) { return -1; }
  return head + 2;
}

int mqtt_encode_pubcomp(uint8_t* buf, size_t cap, uint16_t packet_id)
{
  const int head = mqtt_fixed_header(buf, cap, MQTT_PUBCOMP, 0, 2);
  if (head < 0) { return -1; }
  if (put_u16(buf, cap, (size_t)head, packet_id) < 0) { return -1; }
  return head + 2;
}

int mqtt_encode_ping(uint8_t* buf, size_t cap, MqttType type)
{
  return mqtt_fixed_header(buf, cap, type, 0, 0);
}

int mqtt_parse(const uint8_t* buf, size_t len, MqttPacket* out)
{
  if (buf == NULL || len < 2 || out == NULL)
  {
    return -1;
  }
  size_t multiplier = 1;
  uint32_t remaining = 0;
  size_t i = 1;
  for (;;)
  {
    if (i >= len)
    {
      return -1;
    }
    const uint8_t byte = buf[i];
    remaining += (uint32_t)(byte & 0x7F) * multiplier;
    multiplier *= 128u;
    i++;
    if ((byte & 0x80) == 0)
    {
      break;
    }
    if (multiplier > 128u * 128u * 128u)
    {
      return -1;
    }
  }
  if (len < i + remaining)
  {
    return -1;
  }
  out->type = (MqttType)(buf[0] >> 4);
  out->flags = (uint8_t)(buf[0] & 0x0F);
  out->remaining = remaining;
  out->body = buf + i;
  return 0;
}

int mqtt_parse_publish(const MqttPacket* pkt, const char** topic, size_t* topic_len, const uint8_t** payload,
                       size_t* payload_len)
{
  if (pkt == NULL || pkt->type != MQTT_PUBLISH || pkt->remaining < 2)
  {
    return -1;
  }
  const uint8_t* p = pkt->body;
  const size_t tlen = ((size_t)p[0] << 8) | p[1];
  if (pkt->remaining < 2 + tlen)
  {
    return -1;
  }
  size_t at = 2 + tlen;
  if ((pkt->flags >> 1) & 3u) /* qos > 0: packet id */
  {
    at += 2;
  }
  if (topic != NULL)
  {
    *topic = (const char*)(p + 2);
  }
  if (topic_len != NULL)
  {
    *topic_len = tlen;
  }
  if (payload != NULL)
  {
    *payload = p + at;
  }
  if (payload_len != NULL)
  {
    *payload_len = pkt->remaining - at;
  }
  return 0;
}
