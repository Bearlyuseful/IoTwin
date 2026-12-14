/*
 * can_sensor - simulated ambient light sensor (E2 step 3).
 *
 * Registers on the bus as "--name" (default "sensor") and sends SENSOR_DATA
 * (0x202) cyclically. Test bench and console commands (also reachable as
 * "@sensor <command>" from a test bench client):
 *
 *   lux <0..65535>    set the ambient light immediately
 *   dusk [ms]         ramp down to 0 lx (default 8000 ms)
 *   dawn [ms]         ramp up to daylight (default 800 lx, 8000 ms)
 *   sensor fail       transmit SENSOR_DATA with SensorOk = 0
 *   sensor ok         transmit SENSOR_DATA with SensorOk = 1
 *   status            show the current state
 *   help              show the commands
 *   quit              stop the simulator
 */

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bus_link.h"
#include "can_frame.h"
#include "log.h"
#include "net.h"
#include "pal_time.h"
#include "sensor_sim.h"

#define SENSOR_RECONNECT_MS 1000u
#define SENSOR_POLL_MS 50

typedef struct {
  pthread_mutex_t lock;
  char pending[128];
  bool pending_valid;
  volatile int stop;
  char name[32]; /* our test bench target name */
} SensorShared;

static SensorShared g_shared;
static SensorSim g_sensor;

static void print_help(void) {
  printf("Commands:\n"
         "  lux <0..65535>    set the ambient light immediately\n"
         "  dusk [ms]         ramp down to 0 lx (default 8000 ms)\n"
         "  dawn [ms]         ramp up to 800 lx (default 8000 ms)\n"
         "  sensor fail|ok    report the sensor as faulty or healthy\n"
         "  status            show the current state\n"
         "  help              show this help\n"
         "  quit              stop the simulator\n");
  fflush(stdout);
}

/* Applies one console/test bench command; the caller holds the lock. */
static void apply_command_locked(SensorShared* shared, const char* line) {
  char command[64] = {0};
  char argument[64] = {0};
  sscanf(line, "%63s %63s", command, argument);
  if (strcmp(command, "quit") == 0 || strcmp(command, "exit") == 0) {
    shared->stop = 1;
  } else if (strcmp(command, "help") == 0) {
    print_help();
  } else if (strcmp(command, "lux") == 0 && argument[0] != '\0') {
    long lux = -1;
    if (sscanf(argument, "%ld", &lux) == 1 && lux >= 0 && lux <= 65535) {
      sensor_sim_set_lux(&g_sensor, (uint16_t)lux);
      printf("ambient light: %ld lx\n", lux);
    } else {
      printf("usage: lux <0..65535>\n");
    }
  } else if (strcmp(command, "dusk") == 0 || strcmp(command, "dawn") == 0) {
    const bool down = strcmp(command, "dusk") == 0;
    uint32_t duration = 8000u;
    if (argument[0] != '\0') {
      long ms = 0;
      if (sscanf(argument, "%ld", &ms) == 1 && ms > 0 && ms <= 600000) {
        duration = (uint32_t)ms;
      } else {
        printf("usage: %s [1..600000 ms]\n", command);
        fflush(stdout);
        return;
      }
    }
    const uint16_t target = down ? 0u : 800u;
    sensor_sim_dusk(&g_sensor, pal_time_monotonic_ms(), target, duration);
    printf("%s: ramping to %u lx over %u ms\n", down ? "dusk" : "dawn", (unsigned)target, (unsigned)duration);
  } else if (strcmp(command, "sensor") == 0 && argument[0] != '\0') {
    if (strcmp(argument, "fail") == 0) {
      sensor_sim_set_sensor_ok(&g_sensor, false);
      printf("sensor: faulty (SensorOk = 0)\n");
    } else if (strcmp(argument, "ok") == 0) {
      sensor_sim_set_sensor_ok(&g_sensor, true);
      printf("sensor: healthy (SensorOk = 1)\n");
    } else {
      printf("usage: sensor fail|ok\n");
    }
  } else if (strcmp(command, "status") == 0) {
    printf("ambient: %u lx | sensor %s | period %u ms\n", (unsigned)g_sensor.lux,
           g_sensor.sensor_ok ? "ok" : "FAULTY", (unsigned)g_sensor.period_ms);
  } else {
    printf("unknown command '%s' (type 'help')\n", command);
  }
  fflush(stdout);
}

static void on_control(void* context, const char* line, size_t length) {
  (void)context;
  SensorShared* shared = (SensorShared*)context;
  char buffer[128];
  if (length >= sizeof(buffer)) {
    length = sizeof(buffer) - 1;
  }
  memcpy(buffer, line, length);
  buffer[length] = '\0';

  /* Bus answers ("!ok", "!status ...", "!error ...") are not commands. */
  if (buffer[0] == '!') {
    return;
  }

  /* Test bench lines arrive as "@<name> <command>"; console lines are plain.
   * Lines addressed to another node are ignored ("@* <command>" targets everyone). */
  if (buffer[0] == '@') {
    char* space = strchr(buffer, ' ');
    if (space == NULL) {
      return; /* malformed: no command part */
    }
    *space = '\0'; /* buffer now holds "@<target>" */
    const bool for_me = strcmp(buffer + 1, shared->name) == 0 || strcmp(buffer + 1, "*") == 0;
    if (!for_me) {
      return; /* another node's line: ignore */
    }
    char* command = space + 1;
    memmove(buffer, command, strlen(command) + 1);
  }
  pthread_mutex_lock(&shared->lock);
  apply_command_locked(shared, buffer);
  pthread_mutex_unlock(&shared->lock);
}

static void on_frame(void* context, const CanFrame* frame) {
  (void)context;
  (void)frame; /* the sensor only transmits; frames on the bus are ignored */
}

static void* console_thread(void* argument) {
  SensorShared* shared = (SensorShared*)argument;
  char line[128];
  while (!shared->stop) {
    if (fgets(line, sizeof(line), stdin) == NULL) {
      break; /* stdin closed (piped/EOF): console input done, the bus keeps running */
    }
    pthread_mutex_lock(&shared->lock);
    snprintf(shared->pending, sizeof(shared->pending), "%s", line);
    shared->pending_valid = true;
    pthread_mutex_unlock(&shared->lock);
  }
  return NULL;
}

int main(int argc, char** argv) {
  const char* host = "127.0.0.1";
  uint16_t port = 8080;
  uint32_t period_ms = SENSOR_SIM_DEFAULT_PERIOD_MS;
  uint16_t initial_lux = SENSOR_SIM_DEFAULT_LUX;
  const char* name = "sensor";

  for (int i = 1; i < argc; i++) {
    const char* option = argv[i];
    const char* value = (i + 1 < argc) ? argv[i + 1] : NULL;
    long number = 0;
    if (strcmp(option, "--help") == 0 || strcmp(option, "-h") == 0) {
      print_help();
      return 0;
    } else if (strcmp(option, "--host") == 0 && value) {
      host = value;
      i++;
    } else if (strcmp(option, "--port") == 0 && value && sscanf(value, "%ld", &number) == 1 && number > 0 &&
               number <= 65535) {
      port = (uint16_t)number;
      i++;
    } else if (strcmp(option, "--name") == 0 && value) {
      name = value;
      i++;
    } else if (strcmp(option, "--period-ms") == 0 && value && sscanf(value, "%ld", &number) == 1 && number >= 10) {
      period_ms = (uint32_t)number;
      i++;
    } else if (strcmp(option, "--lux") == 0 && value && sscanf(value, "%ld", &number) == 1 && number >= 0 &&
               number <= 65535) {
      initial_lux = (uint16_t)number;
      i++;
    } else {
      fprintf(stderr, "Unknown or invalid option '%s' (see --help)\n", option);
      return 2;
    }
  }

  if (!net_init()) {
    fprintf(stderr, "socket library initialisation failed: %s\n", net_last_error());
    return 1;
  }

  snprintf(g_shared.name, sizeof(g_shared.name), "%s", name);

  pthread_mutex_init(&g_shared.lock, NULL);
  pthread_t console;
  pthread_create(&console, NULL, console_thread, &g_shared);

  sensor_sim_init(&g_sensor, period_ms, initial_lux);
  const BusLinkHandlers handlers = {.on_frame = on_frame, .on_control = on_control, .context = &g_shared};

  int result = 0;
  bool connected = false;
  BusLink link;
  while (!g_shared.stop) {
    if (!connected) {
      if (!bus_link_open(&link, host, port)) {
        log_error("cannot connect to bus %s:%u, retrying", host, (unsigned)port);
        for (unsigned waited = 0; waited < SENSOR_RECONNECT_MS && !g_shared.stop; waited += SENSOR_POLL_MS) {
          pal_sleep_ms(SENSOR_POLL_MS);
        }
        continue;
      }
      char registration[96];
      snprintf(registration, sizeof(registration), "!name %s", name);
      bus_link_send_line(&link, registration);
      bus_link_send_line(&link, "!testbench on");
      log_info("can_sensor connected to %s:%u as '%s' (%u lx, every %u ms)", host, (unsigned)port, name,
               (unsigned)initial_lux, (unsigned)period_ms);
      connected = true;
    }

    /* Console commands (from stdin or the bus test bench). */
    pthread_mutex_lock(&g_shared.lock);
    const bool pending = g_shared.pending_valid;
    char command[sizeof(g_shared.pending)];
    snprintf(command, sizeof(command), "%s", g_shared.pending);
    g_shared.pending_valid = false;
    pthread_mutex_unlock(&g_shared.lock);
    if (pending) {
      pthread_mutex_lock(&g_shared.lock);
      apply_command_locked(&g_shared, command);
      pthread_mutex_unlock(&g_shared.lock);
    }

    CanFrame frame;
    if (sensor_sim_step(&g_sensor, pal_time_monotonic_ms(), &frame)) {
      if (!bus_link_send_frame(&link, &frame)) {
        log_warn("sending SENSOR_DATA failed, reconnecting");
        bus_link_close(&link);
        connected = false;
        continue;
      }
    }
    if (!bus_link_poll(&link, SENSOR_POLL_MS, &handlers)) {
      log_warn("bus connection lost, reconnecting");
      bus_link_close(&link);
      connected = false;
    }
  }

  if (connected) {
    bus_link_close(&link);
  }
  g_shared.stop = 1; /* the console thread may still block in fgets; the process exits anyway */
  (void)console;
  net_cleanup();
  return result;
}
