// IoTwin - minimal MQTT broker (see mqtt_broker.h).
#include "mqtt_broker.h"

#include "mqtt.h"

#include <string.h>

int mqtt_topic_matches(const char* filter, const char* topic)
{
  if (filter == NULL || topic == NULL)
  {
    return 0;
  }
  while (*filter != '\0')
  {
    if (filter[0] == '#' && filter[1] == '\0')
    {
      return 1; /* # matches the rest, including nothing */
    }
    if (*topic == '\0' && filter[0] == '/' && filter[1] == '#' && filter[2] == '\0')
    {
      return 1; /* "sport/#" also matches "sport" (MQTT 3.1.1 4.7.1.2) */
    }
    if (filter[0] == '+')
    {
      while (*topic != '\0' && *topic != '/')
      {
        topic++;
      }
      filter++;
      continue;
    }
    if (filter[0] != topic[0])
    {
      return 0;
    }
    filter++;
    topic++;
  }
  return *topic == '\0';
}

/* The mqtt_encode_* helpers write a complete packet (fixed header included)
 * and return its length; the broker only appends those bytes. */
static int append_bytes(uint8_t* out, size_t cap, size_t* len, const uint8_t* data, size_t n)
{
  if (*len + n > cap)
  {
    return -1;
  }
  memcpy(out + *len, data, n);
  *len += n;
  return 0;
}

static int send_connack(MqttBroker* b, uint8_t* out, size_t cap, size_t* len)
{
  uint8_t buf[4];
  const int n = mqtt_encode_connack(buf, sizeof(buf), 0, 0); /* session present, accepted */
  return n < 0 ? -1 : append_bytes(out, cap, len, buf, (size_t)n);
}

static int send_publish(MqttBroker* b, uint8_t* out, size_t cap, size_t* len, const char* topic,
                        const uint8_t* payload, size_t payload_len, int retain)
{
  uint8_t buf[512];
  const int n = mqtt_encode_publish(buf, sizeof(buf), topic, payload, payload_len, 0, retain, 0);
  return n < 0 ? -1 : append_bytes(out, cap, len, buf, (size_t)n);
}

static int send_suback(MqttBroker* b, uint8_t* out, size_t cap, size_t* len, uint16_t packet_id, size_t n_codes)
{
  uint8_t buf[64];
  const size_t header = mqtt_fixed_header(buf, sizeof(buf), MQTT_SUBACK, 0, 2 + n_codes);
  if (header == 0 || header + 2 + n_codes > sizeof(buf))
  {
    return -1;
  }
  buf[header] = (uint8_t)(packet_id >> 8);
  buf[header + 1] = (uint8_t)(packet_id & 0xFF);
  for (size_t i = 0; i < n_codes; i++)
  {
    buf[header + 2 + i] = 0; /* granted, qos 0 */
  }
  return append_bytes(out, cap, len, buf, header + 2 + n_codes);
}

static void store_retained(MqttBroker* b, const char* topic, const uint8_t* payload, size_t len)
{
  for (size_t i = 0; i < b->retained_count; i++)
  {
    if (strcmp(b->retained[i].topic, topic) == 0)
    {
      memcpy(b->retained[i].payload, payload, len < MQTT_BROKER_PAYLOAD_MAX ? len : MQTT_BROKER_PAYLOAD_MAX);
      b->retained[i].len = len < MQTT_BROKER_PAYLOAD_MAX ? len : MQTT_BROKER_PAYLOAD_MAX;
      return;
    }
  }
  if (b->retained_count < MQTT_BROKER_MAX_RETAINED)
  {
    MqttBrokerRetained* r = &b->retained[b->retained_count++];
    strncpy(r->topic, topic, MQTT_BROKER_TOPIC_MAX - 1);
    r->topic[MQTT_BROKER_TOPIC_MAX - 1] = '\0';
    memcpy(r->payload, payload, len < MQTT_BROKER_PAYLOAD_MAX ? len : MQTT_BROKER_PAYLOAD_MAX);
    r->len = len < MQTT_BROKER_PAYLOAD_MAX ? len : MQTT_BROKER_PAYLOAD_MAX;
  }
}

int mqtt_broker_handle(MqttBroker* b, const uint8_t* in, size_t len, uint8_t* out, size_t cap, size_t* out_len)
{
  MqttPacket pkt;
  *out_len = 0;
  if (b == NULL || mqtt_parse(in, len, &pkt) < 0)
  {
    return -1;
  }
  switch (pkt.type)
  {
  case MQTT_CONNECT:
    return send_connack(b, out, cap, out_len);
  case MQTT_PINGREQ:
  {
    uint8_t buf[4];
    const int n = mqtt_encode_pingresp(buf, sizeof(buf));
    return n < 0 ? -1 : append_bytes(out, cap, out_len, buf, (size_t)n);
  }
  case MQTT_SUBSCRIBE:
  {
    if (pkt.remaining < 3)
    {
      return -1;
    }
    const uint16_t packet_id = (uint16_t)((pkt.body[0] << 8) | pkt.body[1]);
    size_t i = 2;
    size_t n_codes = 0;
    while (i + 2 < pkt.remaining)
    {
      const uint16_t tlen = (uint16_t)((pkt.body[i] << 8) | pkt.body[i + 1]);
      i += 2;
      if (tlen == 0 || i + tlen + 1 > pkt.remaining || n_codes >= MQTT_BROKER_MAX_SUBS)
      {
        return -1;
      }
      char filter[MQTT_BROKER_TOPIC_MAX];
      memcpy(filter, pkt.body + i, tlen);
      filter[tlen] = '\0';
      i += tlen;
      const uint8_t qos = pkt.body[i];
      i += 1;
      int replaced = 0;
      for (size_t s = 0; s < b->sub_count; s++)
      {
        if (strcmp(b->subs[s].topic, filter) == 0)
        {
          b->subs[s].qos = qos;
          replaced = 1;
          break;
        }
      }
      if (!replaced)
      {
        strncpy(b->subs[b->sub_count].topic, filter, MQTT_BROKER_TOPIC_MAX - 1);
        b->subs[b->sub_count].topic[MQTT_BROKER_TOPIC_MAX - 1] = '\0';
        b->subs[b->sub_count].qos = qos;
        b->sub_count++;
      }
      n_codes++;
      /* retained messages for this filter go out right away (retain flag set) */
      for (size_t r = 0; r < b->retained_count; r++)
      {
        if (mqtt_topic_matches(filter, b->retained[r].topic))
        {
          if (send_publish(b, out, cap, out_len, b->retained[r].topic, b->retained[r].payload, b->retained[r].len,
                           1) < 0)
          {
            return -1;
          }
        }
      }
    }
    return send_suback(b, out, cap, out_len, packet_id, n_codes);
  }
  case MQTT_PUBLISH:
  {
    const char* topic;
    size_t topic_len;
    const uint8_t* payload;
    size_t payload_len;
    if (mqtt_parse_publish(&pkt, &topic, &topic_len, &payload, &payload_len) < 0)
    {
      return -1;
    }
    char topic_buf[MQTT_BROKER_TOPIC_MAX];
    if (topic_len >= sizeof(topic_buf))
    {
      return -1;
    }
    memcpy(topic_buf, topic, topic_len);
    topic_buf[topic_len] = '\0';
    if (pkt.flags & 0x08) /* retain (MQTT 3.1.1: bit 3 of the fixed header) */
    {
      store_retained(b, topic_buf, payload, payload_len);
    }
    for (size_t s = 0; s < b->sub_count; s++)
    {
      if (mqtt_topic_matches(b->subs[s].topic, topic_buf))
      {
        if (send_publish(b, out, cap, out_len, topic_buf, payload, payload_len, 0) < 0)
        {
          return -1;
        }
      }
    }
    return 0;
  }
  default: /* PUBACK, PUBREC, DISCONNECT, ...: no response */
    return 0;
  }
}

void mqtt_broker_init(MqttBroker* b)
{
  if (b != NULL)
  {
    memset(b, 0, sizeof(*b));
  }
}
