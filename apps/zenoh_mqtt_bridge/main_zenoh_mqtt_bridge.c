// Zenoh->MQTT bridge (docs/dev/mqtt.md "Next"): subscribes a Zenoh keyexpr
// and forwards every sample as an MQTT PUBLISH (QoS 0, not retained) to a
// broker. Topic = --topic prefix + Zenoh key. Built only with IOTWIN_ZENOH=ON.
#include "net.h"
#include "mqtt.h"
#include "zenoh_adapter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static net_socket_t g_sock = -1;
static char g_topic_prefix[128] = "iotwin/zenoh/";

static void on_msg(const char* key, const char* payload, size_t len, void* user)
{
  (void)user;
  char topic[256];
  snprintf(topic, sizeof(topic), "%s%s", g_topic_prefix, key);
  uint8_t buf[512];
  const int n = mqtt_encode_publish(buf, sizeof(buf), topic, (const uint8_t*)payload, len, 0, 0, 0);
  if (n < 0) { return; }
  if (net_send_all(g_sock, buf, (size_t)n, 1000) < 0)
  {
    fprintf(stderr, "bridge: send failed for %s\n", topic);
  }
}

static int run_to_zenoh(net_socket_t sock, const char* filter)
{
  /* MQTT -> Zenoh: subscribe, then forward every PUBLISH as el_zenoh_pub. */
  uint8_t buf[512];
  const int sn = mqtt_encode_subscribe(buf, sizeof(buf), filter, 1, 0);
  if (sn < 0 || net_send_all(sock, buf, (size_t)sn, 1000) < 0) { return 1; }
  uint8_t in[1024];
  size_t have = 0;
  for (;;)
  {
    const int r = net_recv(sock, in + have, sizeof(in) - have);
    if (r <= 0) { break; }
    have += (size_t)r;
    MqttPacket pkt;
    while (mqtt_parse(in, have, &pkt) == 0)
    {
      const size_t used = (size_t)(pkt.body - in) + pkt.remaining;
      if (pkt.type == MQTT_PUBLISH)
      {
        const char* topic;
        size_t tlen;
        const uint8_t* payload;
        size_t plen;
        if (mqtt_parse_publish(&pkt, &topic, &tlen, &payload, &plen) == 0)
        {
          el_zenoh_pub(topic, payload, plen);
        }
      }
      memmove(in, in + used, have - used);
      have -= used;
    }
  }
  return 0;
}

int main(int argc, char** argv)
{
  const char* keyexpr = NULL;
  const char* mqtt = NULL;
  const char* filter = NULL;
  int to_zenoh = 0;
  for (int i = 1; i < argc; i++)
  {
    if (strcmp(argv[i], "--keyexpr") == 0 && i + 1 < argc) { keyexpr = argv[++i]; }
    else if (strcmp(argv[i], "--mqtt") == 0 && i + 1 < argc) { mqtt = argv[++i]; }
    else if (strcmp(argv[i], "--topic") == 0 && i + 1 < argc) { snprintf(g_topic_prefix, sizeof(g_topic_prefix), "%s", argv[++i]); }
    else if (strcmp(argv[i], "--to-zenoh") == 0) { to_zenoh = 1; }
    else if (strcmp(argv[i], "--filter") == 0 && i + 1 < argc) { filter = argv[++i]; }
    else { fprintf(stderr, "usage: zenoh_mqtt_bridge (--keyexpr <expr> | --to-zenoh [--filter <f>]) --mqtt host:port [--topic <prefix>]\n"); return 2; }
  }
  if (mqtt == NULL || (!to_zenoh && keyexpr == NULL) || (to_zenoh && filter == NULL))
  {
    fprintf(stderr, "missing --keyexpr/--to-zenoh+--filter/--mqtt\n");
    return 2;
  }

  char host[128];
  uint16_t port = 1883;
  snprintf(host, sizeof(host), "%s", mqtt);
  char* colon = strrchr(host, ':');
  if (colon != NULL) { *colon = '\0'; port = (uint16_t)atoi(colon + 1); }

  if (!net_init()) { fprintf(stderr, "bridge: net_init failed\n"); return 1; }
  g_sock = net_connect_tcp(host, port);
  if (g_sock < 0) { fprintf(stderr, "bridge: cannot connect to %s:%u\n", host, port); return 1; }
  uint8_t buf[256];
  const int cn = mqtt_encode_connect(buf, sizeof(buf), "zenoh-bridge", 60);
  if (cn < 0 || net_send_all(g_sock, buf, (size_t)cn, 1000) < 0)
  {
    fprintf(stderr, "bridge: CONNECT failed\n");
    return 1;
  }
  if (to_zenoh)
  {
    fprintf(stderr, "bridge: %s:%u [%s] -> zenoh\n", host, port, filter);
    const int rc = run_to_zenoh(g_sock, filter);
    net_close(g_sock);
    return rc;
  }
  fprintf(stderr, "bridge: %s -> %s:%u (topic prefix %s)\n", keyexpr, host, port, g_topic_prefix);
  volatile int stop = 0;
  const bool ok = el_zenoh_sub(keyexpr, on_msg, NULL, &stop);
  net_close(g_sock);
  return ok ? 0 : 1;
}
