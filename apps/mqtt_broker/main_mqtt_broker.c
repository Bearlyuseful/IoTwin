// IoTwin - minimal MQTT broker over TCP (apps/mqtt_broker).
// Single process, select-based; the routing/retained logic lives in
// libs/mqtt (mqtt_broker_handle_ex). Enough for tests and small bridges.
#include "mqtt.h"
#include "mqtt_broker.h"
#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_CLIENTS 16
#define RECV_CAP 8192
#define SEND_CAP 16384
#define MAX_PENDING 64
#define RETRY_MS 1000

typedef struct {
  int client;
  uint16_t pid;
  uint8_t buf[160];
  size_t len;
  unsigned due_ms; /* clock() ms of the next retransmit */
} Pending;

static Pending pending[MAX_PENDING];
static size_t pending_count = 0;

static void pending_add(int client, uint16_t pid, const uint8_t* data, size_t len)
{
  if (pending_count >= MAX_PENDING || len > sizeof(pending[0].buf)) { return; }
  Pending* p = &pending[pending_count++];
  p->client = client;
  p->pid = pid;
  memcpy(p->buf, data, len);
  p->len = len;
  p->due_ms = (unsigned)clock() + RETRY_MS;
}

static void pending_remove_client(int client)
{
  for (size_t i = 0; i < pending_count;) {
    if (pending[i].client == client) {
      pending[i] = pending[--pending_count];
    } else { i++; }
  }
}

static void pending_remove_pid(int client, uint16_t pid)
{
  for (size_t i = 0; i < pending_count;) {
    if (pending[i].client == client && pending[i].pid == pid) {
      pending[i] = pending[--pending_count];
    } else { i++; }
  }
}

typedef struct {
  net_socket_t sock;
  uint8_t recv_buf[RECV_CAP];
  size_t recv_len;
  uint8_t send_buf[SEND_CAP];
  size_t send_len;
  bool alive;
} Client;

static Client clients[MAX_CLIENTS];

static int deliver(void* user, const MqttDelivery* d) {
  (void)user;
  Client* c = &clients[d->client_id]; /* routed packets go to the subscriber */
  if (c->send_len + d->len > SEND_CAP) {
    return -1;
  }
  memcpy(c->send_buf + c->send_len, d->data, d->len);
  c->send_len += d->len;
  /* QoS>0 deliveries are retransmitted until the subscriber PUBACKs. */
  MqttPacket p;
  if (d->len >= 4 && mqtt_parse(d->data, d->len, &p) == 0 && p.type == MQTT_PUBLISH &&
      ((p.flags >> 1) & 0x03) > 0 && p.remaining >= 4) {
    const size_t tlen = ((size_t)p.body[0] << 8) | p.body[1];
    if (p.remaining >= 2 + tlen + 2) {
      const uint16_t pid = (uint16_t)(((uint16_t)p.body[2 + tlen] << 8) | p.body[3 + tlen]);
      pending_add(d->client_id, pid, d->data, d->len);
    }
  }
  return 0;
}

static void close_client(Client* c) {
  net_close(c->sock);
  c->sock = NET_INVALID_SOCKET;
  c->alive = false;
  pending_remove_client((int)(c - clients));
}

/* Feeds every complete packet in c->recv_buf to the broker; the rest stays
 * in the buffer. A parse error on a full buffer closes the connection. */
static void process(MqttBroker* broker, Client* c) {
  size_t off = 0;
  while (off < c->recv_len) {
    MqttPacket p;
    if (mqtt_parse(c->recv_buf + off, c->recv_len - off, &p) < 0) {
      if (c->recv_len == RECV_CAP) {
        close_client(c);
        return;
      }
      break; /* incomplete packet: wait for more bytes */
    }
    if (p.type == MQTT_PUBACK && p.remaining >= 2) {
      const uint16_t pid = (uint16_t)(((uint16_t)p.body[0] << 8) | p.body[1]);
      pending_remove_pid((int)(c - clients), pid); /* acknowledged: stop retransmitting */
    }
    const size_t header = 1 + mqtt_remaining_len_bytes(p.remaining);
    if (mqtt_broker_handle_ex(broker, c->recv_buf + off, header + p.remaining, (int)(c - clients), c, deliver) < 0) {
      close_client(c);
      return;
    }
    off += header + p.remaining;
  }
  if (off > 0) {
    memmove(c->recv_buf, c->recv_buf + off, c->recv_len - off);
    c->recv_len -= off;
  }
}

static void flush(Client* c) {
  while (c->send_len > 0) {
    const int s = net_send(c->sock, c->send_buf, c->send_len);
    if (s > 0) {
      memmove(c->send_buf, c->send_buf + s, c->send_len - (size_t)s);
      c->send_len -= (size_t)s;
    } else if (s < 0) {
      break; /* would block: retry on the next NET_POLL_OUT */
    } else {
      close_client(c);
      return;
    }
  }
}

int main(int argc, char** argv) {
  uint16_t port = 1883;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
      port = (uint16_t)atoi(argv[++i]);
    } else {
      fprintf(stderr, "usage: mqtt_broker [--port N]\n");
      return 2;
    }
  }
  if (!net_init()) {
    fprintf(stderr, "mqtt_broker: net_init failed\n");
    return 1;
  }
  const net_socket_t listener = net_listen_tcp("127.0.0.1", port, 4);
  if (listener == NET_INVALID_SOCKET) {
    fprintf(stderr, "mqtt_broker: listen on %u failed\n", port);
    return 1;
  }
  printf("mqtt_broker listening on 127.0.0.1:%u\n", port);
  fflush(stdout);

  MqttBroker broker;
  mqtt_broker_init(&broker);
  for (size_t i = 0; i < MAX_CLIENTS; i++) {
    clients[i].sock = NET_INVALID_SOCKET;
  }

  for (;;) {
    NetPollFd fds[NET_POLL_MAX];
    size_t n = 0;
    fds[n].socket = listener;
    fds[n].events = NET_POLL_IN;
    fds[n].revents = 0;
    n++;
    for (size_t i = 0; i < MAX_CLIENTS; i++) {
      if (clients[i].alive) {
        fds[n].socket = clients[i].sock;
        fds[n].events = NET_POLL_IN | NET_POLL_OUT;
        fds[n].revents = 0;
        n++;
      }
    }
    if (net_poll(fds, n, 100) < 0) {
      break;
    }
    if (fds[0].revents & (NET_POLL_IN | NET_POLL_ERR | NET_POLL_HUP)) {
      char peer[64];
      const net_socket_t s = net_accept(listener, peer, sizeof(peer));
      if (s != NET_INVALID_SOCKET) {
        net_set_nonblocking(s, true);
        for (size_t i = 0; i < MAX_CLIENTS; i++) {
          if (!clients[i].alive) {
            clients[i].sock = s;
            clients[i].recv_len = 0;
            clients[i].send_len = 0;
            clients[i].alive = true;
            break;
          }
        }
      }
    }
    for (size_t i = 0; i < MAX_CLIENTS; i++) {
      Client* c = &clients[i];
      if (!c->alive) {
        continue;
      }
      int revents = 0;
      bool hup = false;
      for (size_t j = 1; j < n; j++) {
        if (fds[j].socket == c->sock) {
          revents = fds[j].revents;
          break;
        }
      }
      if (revents & NET_POLL_IN) {
        while (c->recv_len < RECV_CAP) {
          const int r = net_recv(c->sock, c->recv_buf + c->recv_len, RECV_CAP - c->recv_len);
          if (r > 0) {
            c->recv_len += (size_t)r;
          } else if (r < 0) {
            break; /* would block */
          } else {
            hup = true;
            break;
          }
        }
        if (c->recv_len > 0) {
          process(&broker, c);
        }
        if (hup) {
          close_client(c);
        }
      }
      if (c->alive && (revents & NET_POLL_OUT) && c->send_len > 0) {
        flush(c);
      }
      if (c->alive && (revents & (NET_POLL_ERR | NET_POLL_HUP))) {
        close_client(c);
      }
    }
    /* Retransmit due QoS>0 deliveries (until PUBACK or client close). */
    const unsigned now_ms = (unsigned)clock();
    for (size_t i = 0; i < pending_count; i++) {
      Pending* p = &pending[i];
      Client* c = &clients[p->client];
      if (c->alive && now_ms >= p->due_ms && c->send_len + p->len <= SEND_CAP) {
        memcpy(c->send_buf + c->send_len, p->buf, p->len);
        c->send_len += p->len;
        p->due_ms = now_ms + RETRY_MS;
      }
    }
  }
  net_close(listener);
  net_cleanup();
  return 0;
}
