/**
 * @file main_can_sim.c
 * @brief can_sim: simulated light control ECU on the IoTwin CAN bus.
 *
 * Threads:
 *  - main thread: cyclic control loop (optionally real-time), owns the socket
 *  - console thread: reads commands from stdin (not real-time)
 *
 * The control loop never blocks on the network while connected: it reads
 * whatever arrived, runs the ECU step, sends the outputs and sleeps until
 * the next absolute deadline.
 *
 * Diagnostics: UDS server on 0x7E0/0x7E8 (functional 0x7DF), faults can be
 * injected on the console (see light_ecu_diag.h, docs/dev/diagnostics.md).
 *
 * Test bench: the simulator registers on the bus as "--name" (default "ecu")
 * and executes test bench lines "@ecu <console command>" sent by can_scenario
 * (see docs/dev/scenarios.md).
 */

#include <dirent.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "can_bus.h"
#include "can_frame.h"
#include "can_error.h"
#include "cli.h"
#include "component_params.h"
#include "cycle_timer.h"
#include "light_ecu.h"
#include "light_ecu_diag.h"
#include "line_reader.h"
#include "log.h"
#include "net.h"
#include "pal_rt.h"
#include "pal_time.h"

#define RECONNECT_INTERVAL_MS 1000
#define SEND_TIMEOUT_MS 50

#ifndef IOTWIN_VERSION
#define IOTWIN_VERSION "dev"
#endif

typedef struct {
  const char* host;
  uint16_t port;
  uint32_t tick_ms;
  uint32_t cycle_ms;
  uint32_t blink_ms;
  uint32_t stats_interval_s;
  bool interactive;
  const char* name;
  const char* components_dir; /**< Component database for the power model parameters. */
  uint32_t busoff_recovery_ms; /**< Bus-off recovery time of the error confinement (PLAN D). */
  PalRtConfig rt;
} SimOptions;

typedef struct {
  pthread_mutex_t lock; /* protects ecu and diag */
  LightEcu ecu;
  LightEcuDiag diag;
  CanBus diag_queue; /* UDS responses, sent by the control loop */
  CanBus rx_queue; /* frames from the network, drained by the control loop */
  CanBus tx_queue; /* frames typed on the console, sent by the control loop */
  CanErrorCounters bus_error; /* ISO 11898-1 error confinement of this node (PLAN D) */
  bool buserror_active;       /* injected fault: every transmit ends in an error frame */
  atomic_bool connected;
  atomic_uint_fast64_t frames_sent;
  atomic_uint_fast64_t frames_received;
  const char* name; /* node name on the bus, target of test bench lines */
  /* Power model parameters from the component database ("" = built-in defaults). */
  char lamp_component[COMPONENT_PATH_MAX];
  char lamp_fuse_component[COMPONENT_PATH_MAX];
  char switch_component[COMPONENT_PATH_MAX];
  char fan_component[COMPONENT_PATH_MAX];
  char fan_fuse_component[COMPONENT_PATH_MAX];
} SimShared;

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int signal_number) {
  (void)signal_number;
  g_stop = 1;
}

/* ------------------------------------------------------------------------- */
/* Console                                                                    */
/* ------------------------------------------------------------------------- */

static void print_console_help(void) {
  printf("Commands:\n"
         "  lamp on|off|toggle   set the lamp command\n"
         "  blink <ms>|off       let the ECU blink the lamp\n"
         "  dim <0..100>         brightness in percent (PWM of the output)\n"
         "  mode auto|manual     light control: follow the sensor or manual only\n"
         "  sensor <0..65535>    inject a valid SENSOR_DATA frame (ambient light in lx)\n"
         "  sensor fail          inject a SENSOR_DATA frame with SensorOk = 0\n"
         "  send <frame>         put any frame on the bus, e.g. send 123#DEADBEEF\n"
         "  fan on|off           switch the fan output (inductive motor load, E3)\n"
         "  fault <f> on|off     inject a fault: short | open | supply | overload | fan-stall\n"
         "                       | busoff | buserror (fault clear: all off)\n"
         "  fault busoff on      force CAN bus-off (TEC 256): no transmissions until\n"
         "                       --busoff-recovery-ms has elapsed, reception stays on\n"
         "  fault buserror on    every transmit ends in an error frame (TEC += 8 per\n"
         "                       pending transmission) until the node goes bus-off\n"
         "  fuse replace         put in a new lamp fuse after it blew\n"
         "  fuse replace fan     put in a new fan fuse\n"
         "  dtc                  show the trouble codes of the ECU\n"
         "  status               show the current state\n"
         "  params               show the power model parameters and their component sources\n"
         "  help                 show this help\n"
         "  quit                 stop the simulator\n");
  fflush(stdout);
}

static char* trim(char* text) {
  while (*text == ' ' || *text == '\t') {
    text++;
  }
  size_t length = strlen(text);
  while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r' ||
                        text[length - 1] == ' ' || text[length - 1] == '\t')) {
    text[--length] = '\0';
  }
  return text;
}

static void handle_command(SimShared* shared, char* line) {
  char* command = trim(line);
  if (*command == '\0') {
    return;
  }
  char* argument = strchr(command, ' ');
  if (argument != NULL) {
    *argument++ = '\0';
    argument = trim(argument);
  }

  if (strcmp(command, "help") == 0) {
    print_console_help();
  } else if (strcmp(command, "quit") == 0 || strcmp(command, "exit") == 0) {
    g_stop = 1;
  } else if (strcmp(command, "lamp") == 0 && argument != NULL) {
    pthread_mutex_lock(&shared->lock);
    if (strcmp(argument, "on") == 0) {
      light_ecu_set_lamp(&shared->ecu, true);
    } else if (strcmp(argument, "off") == 0) {
      light_ecu_set_lamp(&shared->ecu, false);
    } else if (strcmp(argument, "toggle") == 0) {
      light_ecu_set_lamp(&shared->ecu, !shared->ecu.lamp_on);
    } else {
      printf("usage: lamp on|off|toggle\n");
    }
    pthread_mutex_unlock(&shared->lock);
  } else if (strcmp(command, "blink") == 0 && argument != NULL) {
    long period = 0;
    if (strcmp(argument, "off") == 0) {
      period = 0;
    } else if (!cli_parse_long(argument, 50, 600000, &period)) {
      printf("usage: blink <50..600000 ms>|off\n");
      fflush(stdout);
      return;
    }
    pthread_mutex_lock(&shared->lock);
    light_ecu_set_blink(&shared->ecu, (uint32_t)period);
    pthread_mutex_unlock(&shared->lock);
  } else if (strcmp(command, "send") == 0 && argument != NULL) {
    CanFrame frame;
    if (!can_frame_from_text(argument, strlen(argument), &frame)) {
      printf("invalid frame '%s' (format: 123#DEADBEEF, 1F334455#11, 123#R)\n", argument);
    } else if (!can_bus_send(&shared->tx_queue, &frame)) {
      printf("send queue full, frame dropped\n");
    }
  } else if (strcmp(command, "dim") == 0 && argument != NULL) {
    long level = 0;
    if (!cli_parse_long(argument, 0, 100, &level)) {
      printf("usage: dim <0..100>\n");
    } else {
      pthread_mutex_lock(&shared->lock);
      light_ecu_set_level(&shared->ecu, (uint32_t)level);
      pthread_mutex_unlock(&shared->lock);
    }
  } else if (strcmp(command, "mode") == 0 && argument != NULL) {
    pthread_mutex_lock(&shared->lock);
    if (strcmp(argument, "auto") == 0) {
      light_ecu_set_auto_mode(&shared->ecu, true);
      printf("light control: automatic (hysteresis %u/%u lx)\n", (unsigned)LIGHT_ECU_LUX_TURN_ON,
             (unsigned)LIGHT_ECU_LUX_TURN_OFF);
    } else if (strcmp(argument, "manual") == 0) {
      light_ecu_set_auto_mode(&shared->ecu, false);
      printf("light control: manual\n");
    } else {
      printf("usage: mode auto|manual\n");
    }
    pthread_mutex_unlock(&shared->lock);
  } else if (strcmp(command, "sensor") == 0 && argument != NULL) {
    CanFrame frame;
    uint8_t payload[3] = {0, 0, 0x01u};
    if (strcmp(argument, "fail") == 0) {
      payload[2] = 0x00u; /* SensorOk = 0: faulty sensor */
    } else {
      long lux = 0;
      if (!cli_parse_long(argument, 0, 65535, &lux)) {
        printf("usage: sensor <0..65535 lx>|fail\n");
        fflush(stdout);
        return;
      }
      payload[0] = (uint8_t)(lux & 0xFFu);
      payload[1] = (uint8_t)((lux >> 8) & 0xFFu);
    }
    pthread_mutex_lock(&shared->lock);
    can_frame_set(&frame, LIGHT_ECU_ID_SENSOR_DATA, false, payload, sizeof(payload));
    light_ecu_on_frame(&shared->ecu, &frame);
    pthread_mutex_unlock(&shared->lock);
  } else if (strcmp(command, "fuse") == 0 && argument != NULL) {
    /* "fuse replace" (lamp) and "fuse replace fan": the argument is the rest
     * of the line, so it must be matched as a whole here. */
    const bool fan = strcmp(argument, "replace fan") == 0;
    if (!fan && strcmp(argument, "replace") != 0) {
      printf("usage: fuse replace [fan]\n");
      fflush(stdout);
      return;
    }
    pthread_mutex_lock(&shared->lock);
    if (fan) {
      light_ecu_diag_replace_fan_fuse(&shared->diag);
    } else {
      light_ecu_diag_replace_fuse(&shared->diag);
    }
    pthread_mutex_unlock(&shared->lock);
    log_info(fan ? "fan fuse replaced" : "lamp fuse replaced");
  } else if (strcmp(command, "fan") == 0 && argument != NULL) {
    if (strcmp(argument, "on") != 0 && strcmp(argument, "off") != 0) {
      printf("usage: fan on|off\n");
    } else {
      const bool on = strcmp(argument, "on") == 0;
      pthread_mutex_lock(&shared->lock);
      light_ecu_diag_set_fan(&shared->diag, on);
      pthread_mutex_unlock(&shared->lock);
      log_info("fan: %s", on ? "ON" : "OFF");
    }
  } else if (strcmp(command, "fault") == 0 && argument != NULL && strcmp(argument, "clear") == 0) {
    pthread_mutex_lock(&shared->lock);
    light_ecu_diag_set_fault(&shared->diag, LIGHT_FAULT_LAMP_SHORT, false);
    light_ecu_diag_set_fault(&shared->diag, LIGHT_FAULT_LAMP_OPEN, false);
    light_ecu_diag_set_fault(&shared->diag, LIGHT_FAULT_SUPPLY_LOW, false);
    light_ecu_diag_set_fault(&shared->diag, LIGHT_FAULT_OVERLOAD, false);
    light_ecu_diag_set_fault(&shared->diag, LIGHT_FAULT_FAN_STALL, false);
    can_error_force_recovery(&shared->bus_error);
    shared->buserror_active = false;
    pthread_mutex_unlock(&shared->lock);
    log_info("all injected faults removed");
  } else if (strcmp(command, "fault") == 0 && argument != NULL) {
    char* state = strchr(argument, ' ');
    LightEcuFault fault;
    if (state != NULL) {
      *state++ = '\0';
      state = trim(state);
    }
    const bool state_on = state != NULL && strcmp(state, "on") == 0;
    const bool state_off = state != NULL && strcmp(state, "off") == 0;
    if (!state_on && !state_off) {
      printf("usage: fault short|open|supply|overload|fan-stall|busoff|buserror on|off\n");
    } else if (strcmp(argument, "busoff") == 0 || strcmp(argument, "buserror") == 0) {
      /* Bus interface faults (PLAN D): ISO 11898-1 error confinement. */
      pthread_mutex_lock(&shared->lock);
      if (strcmp(argument, "busoff") == 0) {
        if (state_on) {
          can_error_force_bus_off(&shared->bus_error, pal_time_monotonic_ms());
        } else {
          can_error_force_recovery(&shared->bus_error);
        }
      } else {
        shared->buserror_active = state_on;
      }
      const uint32_t recovery_ms = shared->bus_error.recovery_ms;
      pthread_mutex_unlock(&shared->lock);
      if (strcmp(argument, "busoff") == 0) {
        if (state_on) {
          log_warn("bus-off forced (TEC 256): transmissions suspended for %u ms, reception stays on",
                   recovery_ms);
        } else {
          log_info("bus-off cleared by the test bench, node is error active again");
        }
      } else {
        log_info("transmit error injection: %s",
                 state_on ? "on (every transmit ends in an error frame)" : "off");
      }
    } else if (!light_ecu_fault_from_name(argument, &fault)) {
      printf("usage: fault short|open|supply|overload|fan-stall|busoff|buserror on|off\n");
    } else {
      pthread_mutex_lock(&shared->lock);
      light_ecu_diag_set_fault(&shared->diag, fault, state_on);
      pthread_mutex_unlock(&shared->lock);
      log_info("fault %s: %s", state_on ? "injected" : "removed", light_ecu_fault_name(fault));
    }
  } else if (strcmp(command, "dtc") == 0) {
    pthread_mutex_lock(&shared->lock);
    UdsDtc dtcs[LIGHT_ECU_DTC_COUNT];
    memcpy(dtcs, shared->diag.dtcs, sizeof(dtcs));
    const uint8_t faults = shared->diag.faults;
    pthread_mutex_unlock(&shared->lock);
    for (size_t i = 0; i < LIGHT_ECU_DTC_COUNT; i++) {
      char code[16];
      uds_format_dtc(dtcs[i].code, code, sizeof(code));
      printf("%s  status %02X%s%s\n", code, dtcs[i].status,
             (dtcs[i].status & UDS_DTC_TEST_FAILED) ? "  failed" : "",
             (dtcs[i].status & UDS_DTC_CONFIRMED) ? "  confirmed" : "");
    }
    printf("injected faults: %s%s%s%s%s%s\n", faults == 0 ? "none" : "",
           (faults & LIGHT_FAULT_LAMP_SHORT) ? "short " : "", (faults & LIGHT_FAULT_LAMP_OPEN) ? "open " : "",
           (faults & LIGHT_FAULT_SUPPLY_LOW) ? "supply " : "", (faults & LIGHT_FAULT_OVERLOAD) ? "overload " : "",
           (faults & LIGHT_FAULT_FAN_STALL) ? "fan-stall" : "");
  } else if (strcmp(command, "params") == 0) {
    pthread_mutex_lock(&shared->lock);
    const PowerPath* lamp = &shared->diag.power;
    const PowerPath* fan = &shared->diag.fan;
    printf("power (lamp): supply %.2f V / %.3f Ohm | fuse %.1f A (melt %.0f A2s, cool %.0f A2s) | "
           "switch %.1f A limit, %u ms restart | load %.1f W / %.1f V (pf %.2f) | wire %.3f Ohm\n",
           lamp->supply.open_circuit_v, lamp->supply.internal_ohm, lamp->fuse.rated_a, lamp->fuse.melting_i2t,
           lamp->fuse.cooling_i2t, lamp->output.current_limit_a, lamp->output.restart_ms, lamp->load.rated_power_w,
           lamp->load.rated_voltage_v, lamp->load.power_factor, lamp->wire_ohm);
    printf("power (fan):  supply %.2f V / %.3f Ohm | fuse %.1f A (melt %.0f A2s) | "
           "switch %.1f A limit, %u ms restart | motor %.2f Ohm, back-EMF %.2f V, spin-up %.2f s | wire %.3f Ohm\n",
           fan->supply.open_circuit_v, fan->supply.internal_ohm, fan->fuse.rated_a, fan->fuse.melting_i2t,
           fan->output.current_limit_a, fan->output.restart_ms, fan->motor.winding_ohm, fan->motor.back_emf_v,
           fan->motor.mech_time_s, fan->wire_ohm);
    printf("components:   lamp=%s\n", shared->lamp_component[0] ? shared->lamp_component : "(built-in defaults)");
    printf("              lamp fuse=%s\n",
           shared->lamp_fuse_component[0] ? shared->lamp_fuse_component : "(built-in defaults)");
    printf("              switch=%s\n", shared->switch_component[0] ? shared->switch_component : "(built-in defaults)");
    printf("              fan=%s\n", shared->fan_component[0] ? shared->fan_component : "(built-in defaults)");
    printf("              fan fuse=%s\n",
           shared->fan_fuse_component[0] ? shared->fan_fuse_component : "(built-in defaults)");
    pthread_mutex_unlock(&shared->lock);
  } else if (strcmp(command, "status") == 0) {
    pthread_mutex_lock(&shared->lock);
    bool lamp = shared->ecu.lamp_on;
    bool output = light_ecu_output(&shared->ecu);
    uint32_t blink = shared->ecu.blink_period_ms;
    const unsigned level = shared->ecu.level;
    const PowerReading reading = shared->diag.reading;
    const PowerReading fan_reading = shared->diag.fan_reading;
    const bool fan = shared->diag.fan_on;
    const UdsSession session = uds_server_session(&shared->diag.uds);
    const CanErrorState err_state = can_error_state(&shared->bus_error, pal_time_monotonic_ms());
    const uint16_t err_tec = shared->bus_error.tec;
    const uint16_t err_rec = shared->bus_error.rec;
    pthread_mutex_unlock(&shared->lock);
    printf("lamp: %s %u %%%s%s | %.3f A, %.2f V, %.1f W%s%s\n", lamp ? "ON" : "OFF", level,
           blink ? " (blinking)" : "", lamp && !output ? " (output off: protection)" : "", reading.current_a,
           reading.supply_v, reading.power_w, reading.fuse_blown ? " | FUSE BLOWN" : "",
           reading.tripped ? " | short circuit shutdown" : "");
    printf("fan:  %s | %.2f A, speed %.0f %%, %.2f V%s%s%s\n", fan ? "ON" : "OFF", fan_reading.current_a,
           fan_reading.speed_pu * 100.0, fan_reading.supply_v, fan_reading.fuse_blown ? " | FUSE BLOWN" : "",
           fan_reading.tripped ? " | overcurrent shutdown" : "",
           fan && fan_reading.speed_pu < 0.05 && fan_reading.current_a > 1.0 ? " | STALLED" : "");
    printf("bus error: %s (TEC %u, REC %u)%s\n", can_error_state_name(err_state), err_tec, err_rec,
           err_state == CAN_ERROR_BUS_OFF ? " | transmissions suspended" : "");
    printf("diag session: %s | bus: %s | sent: %llu | received: %llu\n", uds_session_name((uint8_t)session),
           atomic_load(&shared->connected) ? "connected" : "offline",
           (unsigned long long)atomic_load(&shared->frames_sent),
           (unsigned long long)atomic_load(&shared->frames_received));
  } else {
    printf("unknown command '%s' (type 'help')\n", command);
  }
  fflush(stdout);
}

static void* console_thread(void* argument) {
  SimShared* shared = (SimShared*)argument;
  char line[256];
  print_console_help();
  while (!g_stop && fgets(line, sizeof(line), stdin) != NULL) {
    handle_command(shared, line);
  }
  return NULL;
}

/* ------------------------------------------------------------------------- */
/* Network                                                                    */
/* ------------------------------------------------------------------------- */

/* "@<target> <console command>" from a test bench (can_scenario). */
static void on_testbench_line(SimShared* shared, const char* line, size_t length) {
  char text[256];
  if (length >= sizeof(text)) {
    log_warn("test bench line too long, ignored");
    return;
  }
  memcpy(text, line + 1, length - 1);
  text[length - 1] = '\0';
  char* command = strchr(text, ' ');
  if (command == NULL) {
    return;
  }
  *command++ = '\0';
  if (strcmp(text, shared->name) != 0 && strcmp(text, "*") != 0) {
    return; /* for another node */
  }
  log_info("test bench: %s", command);
  handle_command(shared, command);
}

static void on_line(const char* line, size_t length, void* user_data) {
  SimShared* shared = (SimShared*)user_data;
  if (length > 0 && line[0] == '!') {
    log_debug("bus: %.*s", (int)length, line); /* answer to our registration */
    return;
  }
  if (length > 0 && line[0] == '@') {
    on_testbench_line(shared, line, length);
    return;
  }
  CanFrame frame;
  if (!can_frame_from_text(line, length, &frame)) {
    log_warn("ignoring invalid line from bus: '%.*s'", (int)(length > 40 ? 40 : length), line);
    return;
  }
  if (!can_bus_send(&shared->rx_queue, &frame)) {
    log_warn("receive queue full, frame dropped");
  }
}

static bool queue_diag_frame(void* context, const CanFrame* frame) {
  return can_bus_send((CanBus*)context, frame);
}

static bool send_frame(net_socket_t socket, SimShared* shared, const CanFrame* frame) {
  char text[CAN_FRAME_TEXT_MAX + 1];
  int length = can_frame_to_text(frame, text, CAN_FRAME_TEXT_MAX);
  if (length < 0) {
    return true; /* invalid frame, nothing to send */
  }
  text[length++] = '\n';
  if (net_send_all(socket, text, (size_t)length, SEND_TIMEOUT_MS) != 0) {
    return false;
  }
  atomic_fetch_add(&shared->frames_sent, 1);
  /* ISO 11898-1: a successful transmission lowers TEC by 1 (PLAN D). */
  pthread_mutex_lock(&shared->lock);
  can_error_tx_success(&shared->bus_error);
  pthread_mutex_unlock(&shared->lock);
  return true;
}

/* ------------------------------------------------------------------------- */
/* Main                                                                       */
/* ------------------------------------------------------------------------- */

/* Loads one component's parameters into a PowerPath; keeps the built-in
 * defaults when the component is missing or invalid. */
static void load_component(const char* dir, const char* id, const char* what,
                           bool (*apply)(const char*, PowerPath*, char*, size_t), PowerPath* path,
                           char* dest, size_t dest_size) {
  char file[COMPONENT_PATH_MAX];
  char err[256];
  if (!component_params_find_file(dir, id, file, sizeof(file), err, sizeof(err))) {
    log_warn("%s parameters: %s (using built-in defaults)", what, err);
    return;
  }
  if (!apply(file, path, err, sizeof(err))) {
    log_warn("%s parameters not applied: %s (using built-in defaults)", what, err);
    return;
  }
  snprintf(dest, dest_size, "%s", file);
  log_info("%s parameters from %s", what, file);
}

/* Power model parameters of both outputs from the component database (E3). */
static void load_power_components(SimShared* shared, const char* dir) {
  DIR* probe = opendir(dir);
  if (probe == NULL) {
    log_warn("component directory '%s' not found, power model uses built-in defaults", dir);
    return;
  }
  closedir(probe);

  load_component(dir, IOTWIN_COMPONENT_LAMP, "lamp", component_params_apply_lamp, &shared->diag.power,
                 shared->lamp_component, sizeof(shared->lamp_component));
  load_component(dir, IOTWIN_COMPONENT_LAMP_FUSE, "lamp fuse", component_params_apply_fuse,
                 &shared->diag.power, shared->lamp_fuse_component, sizeof(shared->lamp_fuse_component));
  load_component(dir, IOTWIN_COMPONENT_SWITCH, "smart switch", component_params_apply_switch,
                 &shared->diag.power, shared->switch_component, sizeof(shared->switch_component));
  load_component(dir, IOTWIN_COMPONENT_FAN, "fan motor", component_params_apply_fan, &shared->diag.fan,
                 shared->fan_component, sizeof(shared->fan_component));
  load_component(dir, IOTWIN_COMPONENT_FAN_FUSE, "fan fuse", component_params_apply_fuse, &shared->diag.fan,
                 shared->fan_fuse_component, sizeof(shared->fan_fuse_component));
}

static void print_usage(const char* program) {
  printf("Usage: %s [options]\n\n"
         "Simulated light control ECU. Connects to iotwin-bus, sends LAMP_CMD (0x100)\n"
         "and follows the wall switch SWITCH_STATE (0x200). UDS diagnostics on\n"
         "0x7E0 -> 0x7E8 (functional 0x7DF), try: uds_client scan\n\n"
         "Options:\n"
         "  --host HOST           bus server host (default 127.0.0.1)\n"
         "  --port PORT           bus server port (default 8080)\n"
         "  --tick-ms N           control loop period in ms (default 10)\n"
         "  --cycle-ms N          period of the cyclic LAMP_CMD in ms (default %u, 0 = off)\n"
         "  --blink-ms N          start blinking with this toggle period\n"
         "  --stats N             log loop timing statistics every N seconds\n"
         "  --no-console          do not read commands from stdin\n"
         "  --name NAME           node name on the bus for test bench commands (default ecu)\n"
         "  --components DIR      component database for the power model parameters\n"
         "                        (default data/components; falls back to built-in defaults)\n"
         "  --busoff-recovery-ms N  bus-off recovery time in ms (default %u; real\n"
         "                        controllers wait ~2.8 ms at 500 kbit/s)\n"
         "%s"
         "  --help                show this help\n",
         program, LIGHT_ECU_DEFAULT_CYCLE_MS, CAN_ERROR_BUSOFF_RECOVERY_MS_DEFAULT, cli_common_usage());
}

static int parse_options(int argc, char** argv, SimOptions* options) {
  options->host = "127.0.0.1";
  options->port = 8080;
  options->tick_ms = 10;
  options->cycle_ms = LIGHT_ECU_DEFAULT_CYCLE_MS;
  options->blink_ms = 0;
  options->stats_interval_s = 0;
  options->interactive = true;
  options->name = "ecu";
  options->components_dir = "data/components";
  options->busoff_recovery_ms = CAN_ERROR_BUSOFF_RECOVERY_MS_DEFAULT;
  pal_rt_default_config(&options->rt);

  for (int i = 1; i < argc; i++) {
    const char* option = argv[i];
    const char* value_text = i + 1 < argc ? argv[i + 1] : NULL;
    long value = 0;
    int common = cli_parse_common_option(argc, argv, &i, &options->rt);
    if (common < 0) {
      return 2;
    }
    if (common > 0) {
      continue;
    }
    if (strcmp(option, "--help") == 0 || strcmp(option, "-h") == 0) {
      print_usage(argv[0]);
      return 1;
    } else if (strcmp(option, "--host") == 0 && value_text) {
      options->host = value_text;
      i++;
    } else if (strcmp(option, "--port") == 0 && cli_parse_long(value_text, 1, 65535, &value)) {
      options->port = (uint16_t)value;
      i++;
    } else if (strcmp(option, "--tick-ms") == 0 && cli_parse_long(value_text, 1, 1000, &value)) {
      options->tick_ms = (uint32_t)value;
      i++;
    } else if (strcmp(option, "--cycle-ms") == 0 &&
               cli_parse_long(value_text, 0, 600000, &value)) {
      options->cycle_ms = (uint32_t)value;
      i++;
    } else if (strcmp(option, "--blink-ms") == 0 &&
               cli_parse_long(value_text, 50, 600000, &value)) {
      options->blink_ms = (uint32_t)value;
      i++;
    } else if (strcmp(option, "--stats") == 0 && cli_parse_long(value_text, 1, 3600, &value)) {
      options->stats_interval_s = (uint32_t)value;
      i++;
    } else if (strcmp(option, "--no-console") == 0) {
      options->interactive = false;
    } else if (strcmp(option, "--name") == 0 && value_text && value_text[0] != '\0' &&
               strchr(value_text, ' ') == NULL) {
      options->name = value_text;
      i++;
    } else if (strcmp(option, "--components") == 0 && value_text && value_text[0] != '\0' &&
               strchr(value_text, ' ') == NULL) {
      options->components_dir = value_text;
      i++;
    } else if (strcmp(option, "--busoff-recovery-ms") == 0 &&
               cli_parse_long(value_text, 1, 60000, &value)) {
      options->busoff_recovery_ms = (uint32_t)value;
      i++;
    } else {
      fprintf(stderr, "Unknown or incomplete option '%s' (see --help)\n", option);
      return 2;
    }
  }
  return 0;
}

static void log_cycle_stats(const CycleTimer* timer, uint32_t tick_ms) {
  const CycleStats* stats = &timer->stats;
  if (stats->samples == 0) {
    return;
  }
  log_info("loop %u ms: %llu cycles, wake-up latency min/avg/max = %.3f/%.3f/%.3f ms, "
           "overruns: %llu",
           tick_ms, (unsigned long long)stats->samples, (double)stats->min_latency_ns / 1e6,
           cycle_stats_mean_ns(stats) / 1e6, (double)stats->max_latency_ns / 1e6,
           (unsigned long long)stats->overruns);
}

int main(int argc, char** argv) {
  SimOptions options;
  int parse_result = parse_options(argc, argv, &options);
  if (parse_result != 0) {
    return parse_result == 1 ? 0 : parse_result;
  }

  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  pal_time_init();
  if (!net_init()) {
    log_error("socket library initialisation failed: %s", net_last_error());
    return 1;
  }

  SimShared shared;
  pthread_mutex_init(&shared.lock, NULL);
  light_ecu_init(&shared.ecu, options.cycle_ms);
  if (options.blink_ms > 0) {
    light_ecu_set_blink(&shared.ecu, options.blink_ms);
  }
  can_bus_init(&shared.rx_queue);
  can_bus_init(&shared.tx_queue);
  can_bus_init(&shared.diag_queue);
  can_error_init(&shared.bus_error, options.busoff_recovery_ms);
  shared.buserror_active = false;
  light_ecu_diag_init(&shared.diag, &shared.ecu, queue_diag_frame, &shared.diag_queue, IOTWIN_VERSION);
  atomic_init(&shared.connected, false);
  atomic_init(&shared.frames_sent, 0);
  shared.lamp_component[0] = '\0';
  shared.lamp_fuse_component[0] = '\0';
  shared.switch_component[0] = '\0';
  shared.fan_component[0] = '\0';
  shared.fan_fuse_component[0] = '\0';
  load_power_components(&shared, options.components_dir);
  atomic_init(&shared.frames_received, 0);
  shared.name = options.name;

  log_info("can_sim (light ECU) starting, bus %s:%u", options.host, (unsigned)options.port);

  /* Start the console before the real-time setup so it does not inherit the RT priority. */
  if (options.interactive) {
    pthread_t console;
    if (pthread_create(&console, NULL, console_thread, &shared) == 0) {
      pthread_detach(console);
    } else {
      log_warn("console thread could not be started, running without console");
    }
  }
  pal_rt_setup_and_log(&options.rt);

  net_socket_t socket = NET_INVALID_SOCKET;
  LineReader reader;
  uint64_t next_connect_ms = 0;
  bool offline_reported = false;
  bool last_reported_lamp = false;
  bool last_fuse_blown = false;
  bool last_fan_fuse_blown = false;
  bool last_fan_stalled = false;
  bool lamp_reported = false;
  CanErrorState last_err_state = CAN_ERROR_ACTIVE;

  CycleTimer timer;
  cycle_timer_start(&timer, (uint64_t)options.tick_ms * PAL_NS_PER_MS);
  uint64_t next_stats_ms = pal_time_monotonic_ms() + options.stats_interval_s * 1000ULL;

  while (!g_stop) {
    const uint64_t now_ms = pal_time_monotonic_ms();

    /* --- connection handling --- */
    if (socket == NET_INVALID_SOCKET && now_ms >= next_connect_ms) {
      socket = net_connect_tcp(options.host, options.port);
      if (socket != NET_INVALID_SOCKET) {
        net_set_nonblocking(socket, true);
        line_reader_init(&reader);
        atomic_store(&shared.connected, true);
        offline_reported = false;
        log_info("connected to bus %s:%u", options.host, (unsigned)options.port);
        /* Register for test bench commands (older bus servers just drop these lines). */
        char registration[96];
        const int registration_length =
            snprintf(registration, sizeof(registration), "!name %s\n!testbench on\n", options.name);
        if (registration_length > 0) {
          net_send_all(socket, registration, (size_t)registration_length, SEND_TIMEOUT_MS);
        }
        pthread_mutex_lock(&shared.lock);
        light_ecu_request_send(&shared.ecu);
        pthread_mutex_unlock(&shared.lock);
        /* Connecting blocks; restart the timing so the stats only cover the control loop. */
        cycle_timer_start(&timer, (uint64_t)options.tick_ms * PAL_NS_PER_MS);
      } else {
        if (!offline_reported) {
          log_warn("bus %s:%u not reachable (%s), retrying every %d ms", options.host,
                   (unsigned)options.port, net_last_error(), RECONNECT_INTERVAL_MS);
          offline_reported = true;
        }
        next_connect_ms = now_ms + RECONNECT_INTERVAL_MS;
      }
    }

    /* --- receive --- */
    if (socket != NET_INVALID_SOCKET) {
      char buffer[1024];
      for (;;) {
        int received = net_recv(socket, buffer, sizeof(buffer));
        if (received > 0) {
          line_reader_feed(&reader, buffer, (size_t)received, on_line, &shared);
          continue;
        }
        if (received == NET_RECV_WOULD_BLOCK) {
          break;
        }
        log_warn("connection to bus lost%s%s", received == NET_RECV_ERROR ? ": " : "",
                 received == NET_RECV_ERROR ? net_last_error() : "");
        net_close(socket);
        socket = NET_INVALID_SOCKET;
        atomic_store(&shared.connected, false);
        next_connect_ms = now_ms + RECONNECT_INTERVAL_MS;
        break;
      }
    }

    /* --- control step --- */
    CanFrame frame;
    CanFrame output;
    bool send_output = false;
    bool state_changed = false;
    pthread_mutex_lock(&shared.lock);
    while (can_bus_receive(&shared.rx_queue, &frame)) {
      atomic_fetch_add(&shared.frames_received, 1);
      char text[CAN_FRAME_TEXT_MAX];
      can_frame_to_text(&frame, text, sizeof(text));
      if (light_ecu_diag_on_frame(&shared.diag, &frame, now_ms)) {
        if (frame.id == LIGHT_ECU_ID_SWITCH_FAN && frame.dlc >= 1) {
          log_info("RX %-12s fan -> %s", text, (frame.data[0] & 1u) ? "ON" : "OFF");
        } else {
          log_debug("RX %s (diag)", text);
        }
      } else if (light_ecu_on_frame(&shared.ecu, &frame)) {
        if (frame.id == LIGHT_ECU_ID_DIMMER_CMD) {
          log_info("RX %-12s dimmer -> %u %%", text, (unsigned)shared.ecu.level);
        } else if (frame.id == LIGHT_ECU_ID_SENSOR_DATA) {
          if (frame.dlc >= 3 && (frame.data[2] & 1u)) {
            const unsigned value = (unsigned)frame.data[0] | ((unsigned)frame.data[1] << 8);
            log_info("RX %-12s ambient -> %u lx", text, value);
          } else {
            log_warn("RX %-12s sensor faulty", text);
          }
        } else {
          log_info("RX %-12s switch -> %s", text, (frame.data[0] & 1u) ? "ON" : "OFF");
        }
      } else {
        log_debug("RX %s", text);
      }
    }
    const uint32_t resets_before = shared.diag.resets;
    light_ecu_diag_step(&shared.diag, now_ms);
    if (shared.diag.resets != resets_before) {
      log_info("ECU reset requested by the tester, application restarted");
    }
    send_output = light_ecu_step(&shared.ecu, now_ms, &output, &state_changed);
    const bool lamp_output = light_ecu_output(&shared.ecu);
    CanFrame status;
    const bool send_status = light_ecu_diag_status(&shared.diag, now_ms, &status);
    CanFrame fan_status;
    const bool send_fan_status = light_ecu_diag_fan_status(&shared.diag, now_ms, &fan_status);
    const bool fuse_blown = shared.diag.reading.fuse_blown;
    const bool fan_fuse_blown = shared.diag.fan.fuse.blown;
    const bool fan_stalled = light_ecu_diag_fan_stalled(&shared.diag);
    /* --- error confinement (PLAN D): injected transmit errors, bus-off --- */
    if (shared.buserror_active && atomic_load(&shared.connected) &&
        !can_error_is_bus_off(&shared.bus_error, now_ms) &&
        (send_output || send_status || send_fan_status || can_bus_count(&shared.diag_queue) > 0 ||
         can_bus_count(&shared.tx_queue) > 0)) {
      can_error_tx_error(&shared.bus_error, now_ms);
    }
    const CanErrorState err_state = can_error_state(&shared.bus_error, now_ms);
    const bool bus_off = err_state == CAN_ERROR_BUS_OFF;
    const uint16_t err_tec = shared.bus_error.tec;
    const uint16_t err_rec = shared.bus_error.rec;
    const uint32_t err_recovery_ms = shared.bus_error.recovery_ms;
    pthread_mutex_unlock(&shared.lock);
    const bool lamp_on = lamp_output;
    if (fuse_blown != last_fuse_blown) {
      last_fuse_blown = fuse_blown;
      if (fuse_blown) {
        log_warn("lamp fuse blown (overcurrent) - 'fuse replace' puts in a new one");
      }
    }
    if (fan_fuse_blown != last_fan_fuse_blown) {
      last_fan_fuse_blown = fan_fuse_blown;
      if (fan_fuse_blown) {
        log_warn("fan fuse blown (stalled rotor) - 'fuse replace fan' puts in a new one");
      }
    }
    if (fan_stalled != last_fan_stalled) {
      last_fan_stalled = fan_stalled;
      if (fan_stalled) {
        log_warn("fan rotor stalled (B1005-11) - release the rotor and remove 'fault fan-stall'");
      }
    }
    if (err_state != last_err_state) {
      if (err_state == CAN_ERROR_BUS_OFF) {
        log_warn("node BUS-OFF (TEC 256): transmissions suspended, recovery in %u ms", err_recovery_ms);
      } else if (err_state == CAN_ERROR_PASSIVE) {
        log_warn("node error passive (TEC %u, REC %u): passive error flags on the bus", err_tec, err_rec);
      } else if (last_err_state == CAN_ERROR_BUS_OFF) {
        log_info("bus-off recovery complete: node is error active again (TEC 0)");
      } else {
        log_info("node %s (TEC %u, REC %u)", can_error_state_name(err_state), err_tec, err_rec);
      }
      last_err_state = err_state;
    }

    /* --- send --- */
    if (bus_off) {
      /* A bus-off node does not transmit; queued frames are lost (no retransmission). */
      CanFrame dropped;
      while (can_bus_receive(&shared.diag_queue, &dropped)) {
        (void)dropped;
      }
      while (can_bus_receive(&shared.tx_queue, &dropped)) {
        (void)dropped;
      }
    }
    if (!bus_off && send_output) {
      char text[CAN_FRAME_TEXT_MAX];
      can_frame_to_text(&output, text, sizeof(text));
      if (!lamp_reported || lamp_on != last_reported_lamp) {
        log_info("TX %-12s lamp %s", text, lamp_on ? "ON" : "OFF");
        last_reported_lamp = lamp_on;
        lamp_reported = true;
      } else {
        log_debug("TX %s", text);
      }
    }
    if (socket != NET_INVALID_SOCKET && !bus_off) {
      bool ok = !send_output || send_frame(socket, &shared, &output);
      ok = ok && (!send_status || send_frame(socket, &shared, &status));
      ok = ok && (!send_fan_status || send_frame(socket, &shared, &fan_status));
      while (ok && can_bus_receive(&shared.diag_queue, &frame)) {
        char text[CAN_FRAME_TEXT_MAX];
        can_frame_to_text(&frame, text, sizeof(text));
        log_debug("TX %s (diag)", text);
        ok = send_frame(socket, &shared, &frame);
      }
      while (ok && can_bus_receive(&shared.tx_queue, &frame)) {
        char text[CAN_FRAME_TEXT_MAX];
        can_frame_to_text(&frame, text, sizeof(text));
        log_info("TX %s (console)", text);
        ok = send_frame(socket, &shared, &frame);
      }
      if (!ok) {
        log_warn("sending to bus failed (%s), reconnecting", net_last_error());
        net_close(socket);
        socket = NET_INVALID_SOCKET;
        atomic_store(&shared.connected, false);
        next_connect_ms = now_ms + RECONNECT_INTERVAL_MS;
      }
    }
    (void)state_changed;

    /* --- statistics --- */
    if (options.stats_interval_s > 0 && now_ms >= next_stats_ms) {
      log_cycle_stats(&timer, options.tick_ms);
      cycle_stats_reset(&timer.stats);
      next_stats_ms = now_ms + options.stats_interval_s * 1000ULL;
    }

    cycle_timer_wait(&timer);
  }

  log_info("can_sim stopping");
  if (options.stats_interval_s > 0) {
    log_cycle_stats(&timer, options.tick_ms);
  }
  net_close(socket);
  net_cleanup();
  can_bus_destroy(&shared.rx_queue);
  can_bus_destroy(&shared.tx_queue);
  can_bus_destroy(&shared.diag_queue);
  /* The console thread may still block in fgets(); exiting the process ends it. */
  return 0;
}
