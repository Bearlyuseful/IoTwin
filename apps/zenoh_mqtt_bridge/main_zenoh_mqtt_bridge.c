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

int main(int argc, char** argv)
{
  const char* keyexpr = NULL;
  const char* mqtt = NULL;
  for (int i = 1; i < argc; i++)
  {
    if (strcmp(argv[i], "--keyexpr") == 0 && i + 1 < argc) { keyexpr = argv[++i]; }
    else if (strcmp(argv[i], "--mqtt") == 0 && i + 1 < argc) { mqtt = argv[++i]; }
    else if (strcmp(argv[i], "--topic") == 0 && i + 1 < argc) { snprintf(g_topic_prefix, sizeof(g_topic_prefix), "%s", argv[++i]); }
    else { fprintf(stderr, "usage: zenoh_mqtt_bridge --keyexpr <expr> --mqtt host:port [--topic <prefix>]\n"); return 2; }
  }
  if (keyexpr == NULL || mqtt == NULL) { fprintf(stderr, "missing --keyexpr/--mqtt\n"); return 2; }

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
  fprintf(stderr, "bridge: %s -> %s:%u (topic prefix %s)\n", keyexpr, host, port, g_topic_prefix);
  volatile int stop = 0;
  const bool ok = el_zenoh_sub(keyexpr, on_msg, NULL, &stop);
  net_close(g_sock);
  return ok ? 0 : 1;
}
