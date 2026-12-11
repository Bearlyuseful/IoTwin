/*
 * bus_stress - load generator and latency probe for iotwin-bus.
 *
 * Every simulated client connects to the bus, sends one 8-byte frame per
 * period (rate Hz) and receives the frames of all other clients. Each frame
 * carries the send timestamp (monotonic ms, little endian) in its first four
 * bytes, so every receiver measures the real end-to-end delay: sender ->
 * bus -> receiver. The bus itself reports how many frames it routed and
 * dropped ("!status"), which makes loss visible even when a slow client
 * buffers instead of dropping.
 *
 * Expected traffic without --echo on the bus: each of the N clients sends S
 * frames, so the bus routes S frames and delivers S*(N-1) of them.
 *
 * Exit code: 0 when nothing was lost and the routed counter matches,
 * 1 otherwise (useful as a regression gate), 2 on startup errors.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bus_link.h"
#include "can_frame.h"
#include "pal_time.h"

/* Must match BUS_SERVER_MAX_CLIENTS in apps/bus/bus_server.h. */
#define MAX_STRESS_CLIENTS 64
#define LATENCY_BUCKET_MAX 8192u /* us; anything above lands in the last bucket */

typedef struct {
  BusLink link;
  uint64_t next_send_ns;
  uint64_t interval_ns;
  uint32_t id;
  uint32_t sent;
  uint32_t received;
  uint32_t seq;
} StressClient;

typedef struct {
  uint64_t count;
  uint64_t sum_us;
  uint32_t min_us;
  uint32_t max_us;
  uint32_t buckets[LATENCY_BUCKET_MAX + 1];
  bool have;
} LatencyStats;

static LatencyStats g_latency;
static StressClient g_clients[MAX_STRESS_CLIENTS];

typedef struct {
  bool verbose;
  uint32_t id_base;
  uint32_t clients;
} StressConfig;

static StressConfig g_config;

static void record_latency_us(uint32_t us)
{
  LatencyStats* s = &g_latency;
  if (us > LATENCY_BUCKET_MAX) {
    us = LATENCY_BUCKET_MAX;
  }
  s->buckets[us]++;
  s->sum_us += us;
  s->count++;
  if (!s->have || us < s->min_us) {
    s->min_us = us;
  }
  if (us > s->max_us) {
    s->max_us = us;
  }
  s->have = true;
}

static bool percentile_us(double p, uint32_t* out)
{
  if (!g_latency.have) {
    return false;
  }
  const uint64_t target = (uint64_t)(p * (double)g_latency.count + 0.999999);
  uint64_t seen = 0;
  for (uint32_t us = 0; us <= LATENCY_BUCKET_MAX; us++) {
    seen += g_latency.buckets[us];
    if (seen >= target) {
      *out = us;
      return true;
    }
  }
  return false;
}

/* DEBUG: last seen sequence per (receiver, sender) pair. */
static int32_t g_last_seq[MAX_STRESS_CLIENTS][MAX_STRESS_CLIENTS];
static bool g_seq_init[MAX_STRESS_CLIENTS][MAX_STRESS_CLIENTS];

static void on_stress_frame(void* context, const CanFrame* frame)
{
  const uint32_t receiver = (uintptr_t)context;
  if (frame->dlc >= 5 && !frame->extended && frame->id >= g_config.id_base &&
      frame->id < g_config.id_base + g_config.clients) {
    const uint32_t sender = frame->id - g_config.id_base;
    g_clients[sender].received++;
    const uint32_t seq = (uint32_t)frame->data[5] | ((uint32_t)frame->data[6] << 8) |
                         ((uint32_t)frame->data[7] << 16);
    if (!g_seq_init[receiver][sender]) {
      g_seq_init[receiver][sender] = true;
      g_last_seq[receiver][sender] = (int32_t)seq;
      if (seq != 0) {
        fprintf(stderr, "FIRST-DUP recv=%u sender=%u: first seen seq=%u (0 missing?)\n", receiver,
                sender, seq);
      }
    } else if ((int32_t)seq != g_last_seq[receiver][sender] + 1) {
      fprintf(stderr, "GAP recv=%u sender=%u: expected %d, got %u\n", receiver, sender,
              g_last_seq[receiver][sender] + 1, seq);
      g_last_seq[receiver][sender] = (int32_t)seq;
    } else {
      g_last_seq[receiver][sender] = (int32_t)seq;
    }
    /* DEBUG: at the end, report the highest seq seen per pair. */
  }
  if (frame->dlc >= 4 && !frame->extended) {
    const uint32_t sent_us = (uint32_t)frame->data[0] | ((uint32_t)frame->data[1] << 8) |
                              ((uint32_t)frame->data[2] << 16) | ((uint32_t)frame->data[3] << 24);
    const uint32_t now_us = (uint32_t)(pal_time_monotonic_ns() / 1000u);
    record_latency_us(now_us - sent_us); /* uint32 wrap-around safe */
  }
}

/* One handler set per client, context = client index. */
static BusLinkHandlers g_client_handlers[MAX_STRESS_CLIENTS];

static bool parse_status_routed(const char* answer, unsigned long long* routed,
                                unsigned long long* dropped, unsigned long long* backpressure)
{
  /* "!status nodes=%u routed=%llu dropped=%llu backpressure=%llu delayed=%llu ..." */
  const char* r = strstr(answer, "routed=");
  const char* d = strstr(answer, "dropped=");
  if (r == NULL || d == NULL) {
    return false;
  }
  *routed = strtoull(r + 7, NULL, 10);
  *dropped = strtoull(d + 8, NULL, 10);
  const char* b = strstr(answer, "backpressure=");
  *backpressure = b != NULL ? strtoull(b + 13, NULL, 10) : 0ull;
  return true;
}

static void usage(const char* program)
{
  printf("Usage: %s [options]\n\n"
         "  --host ADDRESS      bus host (default 127.0.0.1)\n"
         "  --port PORT         bus TCP port (default 8080)\n"
         "  --clients N         simulated nodes, 1..%d (default 8)\n"
         "  --rate HZ           frames per second per client (default 100)\n"
         "  --duration S        test duration in seconds (default 5)\n"
         "  --id-base HEX       first CAN id, 0x%03X..0x7FF-%d+1 (default 0x400)\n"
         "  --verbose           per-client report\n\n"
         "Exit code 0 = no loss and routed counter matches, 1 = loss, 2 = error.\n",
         program, MAX_STRESS_CLIENTS, (unsigned)0x7FF - MAX_STRESS_CLIENTS + 1, MAX_STRESS_CLIENTS);
}

int main(int argc, char** argv)
{
  const char* host = "127.0.0.1";
  uint16_t port = 8080;
  uint32_t clients = 8;
  uint32_t rate = 100;
  double duration = 5.0;
  uint32_t id_base = 0x400;

  for (int i = 1; i < argc; i++) {
    const char* option = argv[i];
    if (strcmp(option, "--help") == 0 || strcmp(option, "-h") == 0) {
      usage(argv[0]);
      return 0;
    } else if (strcmp(option, "--host") == 0 && i + 1 < argc) {
      host = argv[++i];
    } else if (strcmp(option, "--port") == 0 && i + 1 < argc) {
      port = (uint16_t)strtoul(argv[++i], NULL, 10);
    } else if (strcmp(option, "--clients") == 0 && i + 1 < argc) {
      clients = (uint32_t)strtoul(argv[++i], NULL, 10);
    } else if (strcmp(option, "--rate") == 0 && i + 1 < argc) {
      rate = (uint32_t)strtoul(argv[++i], NULL, 10);
    } else if (strcmp(option, "--duration") == 0 && i + 1 < argc) {
      duration = strtod(argv[++i], NULL);
    } else if (strcmp(option, "--id-base") == 0 && i + 1 < argc) {
      id_base = (uint32_t)strtoul(argv[++i], NULL, 16);
    } else if (strcmp(option, "--verbose") == 0) {
      g_config.verbose = true;
    } else {
      fprintf(stderr, "Unknown or incomplete option '%s'\n", option);
      usage(argv[0]);
      return 2;
    }
  }

  if (clients == 0 || clients > MAX_STRESS_CLIENTS || rate == 0 || duration <= 0.0 ||
      id_base + clients > 0x7FFu) {
    fprintf(stderr, "Invalid parameters (clients 1..%d, rate >= 1, id-base + clients <= 0x7FF)\n",
            MAX_STRESS_CLIENTS);
    return 2;
  }

  g_config.id_base = id_base;
  g_config.clients = clients;
  for (uint32_t c = 0; c < clients; c++) {
    g_client_handlers[c].on_frame = on_stress_frame;
    g_client_handlers[c].on_control = NULL;
    g_client_handlers[c].context = (void*)(uintptr_t)c;
  }

  pal_time_init();
  if (!net_init()) {
    fprintf(stderr, "net_init failed: %s\n", net_last_error());
    return 2;
  }

  for (uint32_t c = 0; c < clients; c++) {
    StressClient* client = &g_clients[c];
    client->id = id_base + c;
    client->interval_ns = 1000000000ull / rate;
    if (!bus_link_open(&client->link, host, port)) {
      fprintf(stderr, "Cannot connect to %s:%u (client %u): %s\n", host, port, c, net_last_error());
      return 2;
    }
  }

  /* Wait until the bus has accepted every client: a frame routed before a
   * node is accepted by the bus never reaches that node (it would show up as
   * a lost first frame). */
  {
    const uint64_t wait_deadline = pal_time_monotonic_ns() + 2000000000ull;
    char probe[256];
    for (;;) {
      if (bus_link_command(&g_clients[0].link, "status", probe, sizeof(probe), 200,
                           &g_client_handlers[0])) {
        unsigned long nodes = 0;
        if (sscanf(probe, "!status nodes=%lu", &nodes) == 1 && nodes == clients) {
          break;
        }
      }
      if (pal_time_monotonic_ns() > wait_deadline) {
        fprintf(stderr, "Warning: bus did not accept all %u clients within 2 s\n", clients);
        break;
      }
    }
  }

  /* Baseline counters so the report only covers this run. */
  char status[256];
  unsigned long long routed0 = 0, dropped0 = 0, backpressure0 = 0;
  if (bus_link_command(&g_clients[0].link, "status", status, sizeof(status), 1000,
                       &g_client_handlers[0]) &&
      parse_status_routed(status, &routed0, &dropped0, &backpressure0)) {
    /* ok */
  } else {
    fprintf(stderr, "Warning: no !status answer from the bus\n");
  }

  const uint64_t start_ns = pal_time_monotonic_ns();
  const uint64_t end_ns = start_ns + (uint64_t)(duration * 1e9);
  const uint64_t catchup_ns = 20 * 1000000ull; /* never burst more than 20 ms of backlog */

  for (uint32_t c = 0; c < clients; c++) {
    g_clients[c].next_send_ns = start_ns + (uint64_t)c * g_clients[c].interval_ns / clients;
  }

  bool running = true;
  while (running) {
    const uint64_t now = pal_time_monotonic_ns();
    if (now >= end_ns) {
      running = false;
      break;
    }
    for (uint32_t c = 0; c < clients; c++) {
      StressClient* client = &g_clients[c];
      if (now >= client->next_send_ns) {
        uint8_t data[8];
        const uint32_t sent_us = (uint32_t)(pal_time_monotonic_ns() / 1000u);
        data[0] = (uint8_t)(sent_us & 0xFF);
        data[1] = (uint8_t)((sent_us >> 8) & 0xFF);
        data[2] = (uint8_t)((sent_us >> 16) & 0xFF);
        data[3] = (uint8_t)((sent_us >> 24) & 0xFF);
        data[4] = (uint8_t)c;
        data[5] = (uint8_t)(client->seq & 0xFF);
        data[6] = (uint8_t)((client->seq >> 8) & 0xFF);
        data[7] = (uint8_t)((client->seq >> 16) & 0xFF);
        client->seq++;
        CanFrame frame;
        if (can_frame_set(&frame, client->id, false, data, 8) && bus_link_send_frame(&client->link, &frame)) {
          client->sent++;
        }
        client->next_send_ns += client->interval_ns;
        if (client->next_send_ns + catchup_ns < now) {
          client->next_send_ns = now; /* too far behind: resume without bursting */
        }
      }
      if (!bus_link_poll(&client->link, 0, &g_client_handlers[c])) {
        fprintf(stderr, "Client %u (id 0x%03X) lost the connection\n", c, client->id);
        return 1;
      }
    }
  }

  /* Drain: poll until no client receives anything new for a full round
   * (max 500 ms), so late loopback deliveries are counted, too. */
  {
    uint64_t drain_deadline = pal_time_monotonic_ns() + 500000000ull;
    uint64_t previous_received = 0;
    for (uint32_t c = 0; c < clients; c++) {
      previous_received += g_clients[c].received;
    }
    bool quiet = false;
    while (!quiet && pal_time_monotonic_ns() < drain_deadline) {
      for (uint32_t c = 0; c < clients; c++) {
        bus_link_poll(&g_clients[c].link, 10, &g_client_handlers[c]);
      }
      uint64_t current_received = 0;
      for (uint32_t c = 0; c < clients; c++) {
        current_received += g_clients[c].received;
      }
      quiet = current_received == previous_received;
      previous_received = current_received;
    }
  }

  uint64_t sent_total = 0, received_total = 0;
  for (uint32_t c = 0; c < clients; c++) {
    sent_total += g_clients[c].sent;
    received_total += g_clients[c].received;
  }
  const uint64_t expected_received = sent_total * (clients - 1);
  const uint64_t lost = expected_received > received_total ? expected_received - received_total : 0;

  char status_end[256];
  unsigned long long routed1 = routed0, dropped1 = dropped0, backpressure1 = backpressure0;
  if (bus_link_command(&g_clients[0].link, "status", status_end, sizeof(status_end), 1000,
                       &g_client_handlers[0]) &&
      parse_status_routed(status_end, &routed1, &dropped1, &backpressure1)) {
    /* ok */
  }
  const unsigned long long routed_delta = routed1 >= routed0 ? routed1 - routed0 : routed1;
  const unsigned long long dropped_delta = dropped1 >= dropped0 ? dropped1 - dropped0 : dropped1;
  const unsigned long long backpressure_delta =
      backpressure1 >= backpressure0 ? backpressure1 - backpressure0 : backpressure1;

  const double elapsed_s = (double)(pal_time_monotonic_ns() - start_ns) * 1e-9;
  uint32_t p50 = 0, p90 = 0, p99 = 0;
  percentile_us(0.50, &p50);
  percentile_us(0.90, &p90);
  percentile_us(0.99, &p99);

  /* DEBUG: report exactly which (receiver, sender, seq) is missing. */
  for (uint32_t r = 0; r < clients; r++) {
    for (uint32_t s = 0; s < clients; s++) {
      if (r == s) {
        continue;
      }
      const int32_t expected_last = (int32_t)g_clients[s].sent - 1;
      if (!g_seq_init[r][s]) {
        if (expected_last >= 0) {
          fprintf(stderr, "MISSING recv=%u sender=%u: NO frames at all (expected seq 0..%d)\n", r, s,
                  expected_last);
        }
        continue;
      }
      for (int32_t seq = g_last_seq[r][s] + 1; seq <= expected_last; seq++) {
        fprintf(stderr, "MISSING recv=%u sender=%u seq=%d\n", r, s, seq);
      }
    }
  }

  printf("=== bus_stress report ===\n");
  printf("clients=%u rate_hz=%u duration_s=%.1f elapsed_s=%.3f\n", clients, rate, duration, elapsed_s);
  printf("sent=%llu (%.0f/s) received=%llu (%.0f/s) expected=%llu lost=%llu (%.3f%%)\n",
         (unsigned long long)sent_total, (double)sent_total / elapsed_s,
         (unsigned long long)received_total, (double)received_total / elapsed_s,
         (unsigned long long)expected_received, (unsigned long long)lost,
         expected_received ? 100.0 * (double)lost / (double)expected_received : 0.0);
  if (g_latency.have) {
    printf("latency_us min=%u avg=%.1f p50=%u p90=%u p99=%u max=%u samples=%llu\n",
           g_latency.min_us, (double)g_latency.sum_us / (double)g_latency.count, p50, p90, p99,
           g_latency.max_us, (unsigned long long)g_latency.count);
  }
  printf("bus routed=%llu dropped=%llu backpressure=%llu\n", routed_delta, dropped_delta,
         backpressure_delta);
  if (g_config.verbose) {
    for (uint32_t c = 0; c < clients; c++) {
      printf("client %u id=0x%03X sent=%u received=%u\n", c, g_clients[c].id, g_clients[c].sent,
             g_clients[c].received);
    }
  }
  /* Machine readable single line for scripts. */
  printf("RESULT clients=%u rate=%u sent=%llu received=%llu expected=%llu lost=%llu "
         "lat_avg_us=%.1f lat_p50_us=%u lat_p90_us=%u lat_p99_us=%u lat_max_us=%u "
         "routed=%llu dropped=%llu backpressure=%llu\n",
         clients, rate, (unsigned long long)sent_total, (unsigned long long)received_total,
         (unsigned long long)expected_received, (unsigned long long)lost,
         g_latency.have ? (double)g_latency.sum_us / (double)g_latency.count : 0.0, p50, p90, p99,
         g_latency.max_us, routed_delta, dropped_delta, backpressure_delta);

  for (uint32_t c = 0; c < clients; c++) {
    bus_link_close(&g_clients[c].link);
  }

  const bool ok = lost == 0 && routed_delta == sent_total && g_latency.have;
  if (!ok) {
    printf("FAIL: loss or counter mismatch\n");
  }
  return ok ? 0 : 1;
}
