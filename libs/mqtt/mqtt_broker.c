// IoTwin - minimal MQTT broker (see mqtt_broker.h).
#include "mqtt_broker.h"

#include "mqtt.h"
#include <stdio.h>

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

typedef struct {
  void* user;
  int (*deliver)(void* user, const MqttDelivery* d);
} EmitCtx;

static int emit(EmitCtx* e, int client_id, const uint8_t* data, size_t len)
{
  const MqttDelivery d = { client_id, data, len };
  return e->deliver(e->user, &d);
}

static int emit_connack(EmitCtx* e, int client_id)
{
  uint8_t buf[4];
  const int n = mqtt_encode_connack(buf, sizeof(buf), 0, 0); /* session present, accepted */
  return n < 0 ? -1 : emit(e, client_id, buf, (size_t)n);
}

static int emit_pingresp(EmitCtx* e, int client_id)
{
  uint8_t buf[4];
  const int n = mqtt_encode_pingresp(buf, sizeof(buf));
  return n < 0 ? -1 : emit(e, client_id, buf, (size_t)n);
}

static int emit_suback(EmitCtx* e, int client_id, uint16_t packet_id, size_t n_codes)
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
  return emit(e, client_id, buf, header + 2 + n_codes);
}

static int emit_publish(EmitCtx* e, int client_id, const char* topic, const uint8_t* payload, size_t payload_len,
                        int retain, uint8_t qos, uint16_t pid)
{
  uint8_t buf[512];
  const int n = mqtt_encode_publish(buf, sizeof(buf), topic, payload, payload_len, qos, retain, pid);
  return n < 0 ? -1 : emit(e, client_id, buf, (size_t)n);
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
    snprintf(r->topic, MQTT_BROKER_TOPIC_MAX, "%s", topic);
    memcpy(r->payload, payload, len < MQTT_BROKER_PAYLOAD_MAX ? len : MQTT_BROKER_PAYLOAD_MAX);
    r->len = len < MQTT_BROKER_PAYLOAD_MAX ? len : MQTT_BROKER_PAYLOAD_MAX;
  }
}

int mqtt_broker_handle_ex(MqttBroker* b, const uint8_t* in, size_t len, int client_id, void* user,
                          int (*deliver)(void* user, const MqttDelivery* d))
{
  MqttPacket pkt;
  EmitCtx e = { user, deliver };
  if (b == NULL || deliver == NULL || mqtt_parse(in, len, &pkt) < 0)
  {
    return -1;
  }
  switch (pkt.type)
  {
  case MQTT_CONNECT:
    return emit_connack(&e, client_id);
  case MQTT_PINGREQ:
    return emit_pingresp(&e, client_id);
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
          b->subs[s].owner = client_id;
          replaced = 1;
          break;
        }
      }
      if (!replaced)
      {
        snprintf(b->subs[b->sub_count].topic, MQTT_BROKER_TOPIC_MAX, "%s", filter);
        b->subs[b->sub_count].qos = qos;
        b->subs[b->sub_count].owner = client_id;
        b->sub_count++;
      }
      n_codes++;
    }
    if (emit_suback(&e, client_id, packet_id, n_codes) < 0)
    {
      return -1;
    }
    /* retained messages for the new filters go out after the SUBACK
     * (retain flag set), like most brokers do it */
    for (size_t s = 0; s < b->sub_count; s++)
    {
      for (size_t r = 0; r < b->retained_count; r++)
      {
        if (mqtt_topic_matches(b->subs[s].topic, b->retained[r].topic) && b->subs[s].owner == client_id)
        {
          if (emit_publish(&e, client_id, b->retained[r].topic, b->retained[r].payload, b->retained[r].len, 1, 0, 0) < 0)
          {
            return -1;
          }
        }
      }
    }
    return 0;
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
    const uint8_t qos = (uint8_t)((pkt.flags >> 1) & 0x03);
    int duplicate = 0;
    uint16_t pid = 0;
    if (qos >= 1)
    {
      const size_t tlen = ((size_t)pkt.body[0] << 8) | pkt.body[1];
      if (pkt.remaining >= 2 + tlen + 2)
      {
        pid = (uint16_t)(((uint16_t)pkt.body[2 + tlen] << 8) | pkt.body[3 + tlen]);
        for (size_t i = 0; i < MQTT_BROKER_DUP_SLOTS; i++)
        {
          if (b->seen_client[i] == client_id && b->seen_pid[i] == pid)
          {
            duplicate = 1; /* already routed: retransmission, ack only */
            break;
          }
        }
        if (!duplicate)
        {
          b->seen_client[b->seen_next] = client_id;
          b->seen_pid[b->seen_next] = pid;
          b->seen_next = (b->seen_next + 1) % MQTT_BROKER_DUP_SLOTS;
        }
      }
    }
    if (!duplicate)
    {
      for (size_t s = 0; s < b->sub_count; s++)
      {
        if (mqtt_topic_matches(b->subs[s].topic, topic_buf))
        {
          const uint8_t dqos = qos < b->subs[s].qos ? qos : b->subs[s].qos; /* min(pub, sub) */
          const uint16_t dp = dqos > 0 ? (uint16_t)(++b->pid_counter) : 0; /* retransmit key */
          if (emit_publish(&e, b->subs[s].owner, topic_buf, payload, payload_len, 0, dqos, dp) < 0)
          {
            return -1;
          }
        }
      }
    }
    if (qos >= 1) /* QoS 1: PUBACK, QoS 2: PUBREC (routing already happened) */
    {
      uint8_t ack[4];
      const int an = qos == 1 ? mqtt_encode_puback(ack, sizeof(ack), pid)
                              : mqtt_encode_pubrec(ack, sizeof(ack), pid);
      if (an > 0 && emit(&e, client_id, ack, (size_t)an) < 0)
      {
        return -1;
      }
    }
    return 0;
  }
  case MQTT_PUBREL: /* QoS 2 release: complete with PUBCOMP */
  {
    if (pkt.remaining >= 2)
    {
      const uint16_t pid = (uint16_t)(((uint16_t)pkt.body[0] << 8) | pkt.body[1]);
      uint8_t ack[4];
      const int an = mqtt_encode_pubcomp(ack, sizeof(ack), pid);
      if (an > 0 && emit(&e, client_id, ack, (size_t)an) < 0)
      {
        return -1;
      }
    }
    return 0;
  }
  default: /* PUBACK, PUBREC, DISCONNECT, ...: no response */
    return 0;
  }
}

typedef struct {
  uint8_t* out;
  size_t cap;
  size_t len;
} CollectCtx;

static int collect(void* user, const MqttDelivery* d)
{
  CollectCtx* c = (CollectCtx*)user;
  if (c->len + d->len > c->cap)
  {
    return -1;
  }
  memcpy(c->out + c->len, d->data, d->len);
  c->len += d->len;
  return 0;
}

int mqtt_broker_handle(MqttBroker* b, const uint8_t* in, size_t len, uint8_t* out, size_t cap, size_t* out_len)
{
  CollectCtx c = { out, cap, 0 };
  *out_len = 0;
  const int rc = mqtt_broker_handle_ex(b, in, len, 0, &c, collect);
  *out_len = c.len;
  return rc;
}

void mqtt_broker_init(MqttBroker* b)
{
  if (b != NULL)
  {
    memset(b, 0, sizeof(*b));
  }
}
