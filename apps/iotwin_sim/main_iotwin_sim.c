/**
 * @file main_iotwin_sim.c
 * @brief iotwin-sim: electrical simulation of a house installation (ADR 0007).
 *
 *   iotwin-sim                                   demo flat, interactive
 *   iotwin-sim data/installations/demo-flat.json
 *   iotwin-sim --script tests/elsim/demo-flat.sim   commands from a file, 'expect' checks
 *
 * Every command that changes the installation lets 200 ms pass, so breakers,
 * fuses and RCDs can react; their events are printed.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "el_faultgen.h"
#include "el_rules.h"
#include "el_state.h"
#include "el_training.h"
#include "el_schematic.h"
#include "mqtt.h"
#include "net.h"

static const char* g_broker = NULL; /**< host:port of an MQTT broker (--broker) */
static bool mqtt_send_to_broker(const uint8_t* data, size_t len);

#ifdef IOTWIN_ZENOH
#include <signal.h>

#include "zenoh_adapter.h"

#ifdef IOTWIN_ZENOH
static volatile int g_zenoh_stop = 0;
static void zenoh_sub_print(const char* key, const char* payload, size_t len, void* user)
{
  (void)user;
  printf("  %s: %.*s\n", key, (int)len, payload);
  fflush(stdout);
}
static void zenoh_stop_handler(int sig) { (void)sig; g_zenoh_stop = 1; }
#endif
#endif
#include "el_install.h"
#include "elsim.h"

#define STEP_S 0.01
#define SETTLE_S 0.2
#define MAX_ARGS 8

typedef struct {
  ElModel model;
  bool script;
  int failures;
  int line;
} Sim;

static void print_help(void) {
  printf("Commands:\n"
         "  state                       all devices: state, voltage, current, power\n"
         "  stats                       model size and incremental-solve counter\n"
         "  on <id> | off <id>          switch, breaker or RCD handle, appliance switch\n"
         "  reset <id>                  re-arm a breaker/RCD, replace a fuse\n"
         "  test <rcd>                  press the RCD test button\n"
         "  level <dimmer> <percent>    dimmer level 0..100 %%\n"
         "  fault <a> <b> [ohm]         impedance between two terminals (default 0 = short circuit)\n"
         "  faultgen <kind>|random [seed]  training fault: insulation short open-l open-n open-pe\n"
         "                                wrong-breaker swap-n-pe overload (random: 1-3 faults)\n"
         "  rules [rule_id]                run the installation checks (all, or one by id)\n"
         "  save <file>                    write the runtime state (trips, positions, cable temps)\n"
         "  load <file>                    restore a state saved by 'save'\n"
         "  train <kind> <breaker>         training flow: inject, isolate, prove dead, fix, restore\n"
         "  schematic [file]               write an SVG schematic of the installation\n"
#ifdef IOTWIN_ZENOH
         "  publish <keyexpr> <payload>     publish a payload via Zenoh (peer mode)\n"
         "  sub <keyexpr>                   print Zenoh samples until Ctrl-C (peer mode)\n"
#endif
         "  open <conn> | close <conn>  interrupt / restore a conductor\n"
         "  clear                       remove all faults\n"
         "  plug <load> <socket> | unplug <load>\n"
         "  remove device|connection|cable <id>\n"
         "  (--broker host:port sends mqttpub/mqttevent to a real broker)\n"
         "  u <a> <b>                   voltage between terminals\n"
         "  z <a> <b>                   impedance (loop impedance, continuity) and fault current\n"
         "  riso <a> <b>                insulation resistance (refused while live)\n"
         "  wait <ms>                   let time pass\n"
         "  expect <id> powered|unpowered|tripped|on|off\n"
         "  expect u|z <a> <b> <min> <max>\n"
         "  help | quit\n"
         "Terminals are written device:terminal, e.g. kettle:L or intake:PE.\n");
}

static void print_events(Sim* sim) {
  ElEvent event;
  while (el_model_next_event(&sim->model, &event)) {
    printf("  %7.2f s  %s\n", event.time_s, event.text);
  }
}

static void run(Sim* sim, double seconds) {
  for (double t = 0; t < seconds - 1e-9; t += STEP_S) {
    if (!el_model_step(&sim->model, STEP_S)) {
      printf("  network cannot be solved\n");
      break;
    }
  }
  print_events(sim);
}

static const char* state_text(const ElDevice* d) {
  switch (d->type) {
    case EL_LOAD:
      return !d->on ? "off" : el_device_powered(d) ? "powered" : "no supply";
    case EL_BREAKER:
    case EL_RCD:
      return d->tripped ? "TRIPPED" : d->on ? "on" : "off";
    case EL_FUSE:
      return d->tripped ? "BLOWN" : "ok";
    case EL_SWITCH:
      return d->on ? "on" : "off";
    case EL_DIMMER:
      return d->on ? "on" : "off";
    default:
      return "";
  }
}

static void print_state(Sim* sim) {
  const ElModel* m = &sim->model;
  printf("t = %.2f s   %s\n", m->time_s, m->name);
  printf("%-16s %-8s %-10s %8s %8s %8s  %s\n", "device", "type", "state", "U [V]", "I [A]", "P [W]", "note");
  for (size_t i = 0; i < m->device_count; i++) {
    const ElDevice* d = &m->devices[i];
    char u[16] = "";
    char current[16] = "";
    char power[16] = "";
    char note[96] = "";
    if (d->type == EL_SOCKET || d->type == EL_JUNCTION) {
      snprintf(u, sizeof(u), "%.1f", d->voltage_v_measured);
    }
    if (d->type == EL_LOAD) {
      snprintf(u, sizeof(u), "%.1f", d->voltage_v_measured);
      snprintf(power, sizeof(power), "%.1f", d->power_w);
      if (d->plugged_into >= 0) {
        snprintf(note, sizeof(note), "plugged into %s", m->devices[d->plugged_into].id);
      }
    }
    if (d->type != EL_SOCKET && d->type != EL_JUNCTION) {
      snprintf(current, sizeof(current), "%.2f", d->current_a);
    }
    if (d->type == EL_RCD) {
      snprintf(note, sizeof(note), "residual %.1f mA", d->residual_a * 1000.0);
    } else if ((d->type == EL_BREAKER || d->type == EL_FUSE) && d->heat > 0.0) {
      /* breaker: heat is the normalised trip state (1 = trip), fuse: A^2 s of melting integral */
      snprintf(note, sizeof(note), "thermal %.0f %%",
               d->type == EL_BREAKER ? 100.0 * d->heat : 100.0 * d->heat / d->thermal_limit);
    } else if (d->type == EL_DIMMER) {
      snprintf(note, sizeof(note), "level %.0f %%", d->level * 100.0);
    } else if (d->type == EL_SUPPLY) {
      snprintf(note, sizeof(note), "%s, Ze %.2f Ohm", d->earthing == EL_TT ? "TT" : d->earthing == EL_TN_C_S ? "TN-C-S" : "TN-S",
               d->loop_impedance_ohm);
    }
    printf("%-16s %-8s %-10s %8s %8s %8s  %s%s%s\n", d->id, el_device_type_name(d->type), state_text(d), u, current,
           power, d->label, (d->label[0] && note[0]) ? ", " : "", note);
  }
  for (size_t i = 0; i < m->fault_count; i++) {
    printf("fault: %s (%.2f A)\n", m->faults[i].description, m->faults[i].current_a);
  }
  for (size_t i = 0; i < m->connection_count; i++) {
    if (m->connections[i].open) {
      printf("open conductor: %s\n", m->connections[i].id);
    }
  }
  for (size_t i = 0; i < m->cable_count; i++) {
    if (m->cables[i].overheated) {
      printf("cable overheating: %s at %.0f C (limit %.0f C)\n", m->cables[i].id, m->cables[i].temperature_c,
             EL_INSULATION_MAX_C);
    }
  }
}

static bool check(Sim* sim, bool ok, const char* what) {
  if (!ok) {
    sim->failures++;
    printf("  EXPECT FAILED (line %d): %s\n", sim->line, what);
  }
  return ok;
}

static void expect(Sim* sim, int argc, char** argv, const char* original) {
  if (argc == 3) {
    const int index = el_model_find_device(&sim->model, argv[1]);
    if (!check(sim, index >= 0, "unknown device")) {
      return;
    }
    const ElDevice* d = &sim->model.devices[index];
    bool ok;
    if (strcmp(argv[2], "powered") == 0) {
      ok = el_device_powered(d);
    } else if (strcmp(argv[2], "unpowered") == 0) {
      ok = !el_device_powered(d);
    } else if (strcmp(argv[2], "tripped") == 0) {
      ok = d->tripped;
    } else if (strcmp(argv[2], "on") == 0) {
      ok = d->on && !d->tripped;
    } else if (strcmp(argv[2], "off") == 0) {
      ok = !d->on || d->tripped;
    } else {
      check(sim, false, "state must be powered, unpowered, tripped, on or off");
      return;
    }
    check(sim, ok, original);
    return;
  }
  if (argc == 6 && (strcmp(argv[1], "u") == 0 || strcmp(argv[1], "z") == 0)) {
    ElPhasor value;
    const bool measured = argv[1][0] == 'u' ? el_model_measure_voltage(&sim->model, argv[2], argv[3], &value)
                                            : el_model_measure_impedance(&sim->model, argv[2], argv[3], &value);
    if (!check(sim, measured, "unknown terminal")) {
      return;
    }
    const double magnitude = el_abs(value);
    const bool ok = magnitude >= atof(argv[4]) && magnitude <= atof(argv[5]);
    if (!ok) {
      printf("  measured %.4g\n", magnitude);
    }
    check(sim, ok, original);
    return;
  }
  check(sim, false, "usage: expect <id> <state> | expect u|z <a> <b> <min> <max>");
}

static bool handle(Sim* sim, char* line) {
  char original[256];
  snprintf(original, sizeof(original), "%s", line);
  original[strcspn(original, "\r\n")] = '\0';
  char* argv[MAX_ARGS];
  int argc = 0;
  for (char* token = strtok(line, " \t\r\n"); token != NULL && argc < MAX_ARGS; token = strtok(NULL, " \t\r\n")) {
    argv[argc++] = token;
  }
  if (argc == 0 || argv[0][0] == '#') {
    return true;
  }
  if (sim->script) {
    printf("> %s\n", original);
  }
  ElModel* m = &sim->model;
  const char* cmd = argv[0];
  bool known = true;
  bool ok = true;
  if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0) {
    return false;
  } else if (strcmp(cmd, "help") == 0) {
    print_help();
  } else if (strcmp(cmd, "state") == 0 || strcmp(cmd, "s") == 0) {
    print_state(sim);
  } else if (strcmp(cmd, "stats") == 0) {
    printf("devices %zu  connections %zu  faults %zu  t=%.2fs  solves_skipped %u\n", m->device_count,
           m->connection_count, m->fault_count, m->time_s, m->solves_skipped);
  } else if ((strcmp(cmd, "on") == 0 || strcmp(cmd, "off") == 0) && argc == 2) {
    ok = el_model_set_on(m, argv[1], cmd[1] == 'n');
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "level") == 0 && argc == 3) {
    ok = el_model_set_level(m, argv[1], atof(argv[2]) / 100.0);
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "reset") == 0 && argc == 2) {
    ok = el_model_reset(m, argv[1]);
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "test") == 0 && argc == 2) {
    ok = el_model_press_test(m, argv[1]);
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "fault") == 0 && (argc == 3 || argc == 4)) {
    ok = el_model_add_fault(m, argv[1], argv[2], argc == 4 ? atof(argv[3]) : 0.0, NULL) >= 0;
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "faultgen") == 0 && (argc == 2 || argc == 3)) {
    if (strcmp(argv[1], "random") == 0) {
      ElFaultPlan plans[3];
      const uint32_t seed = argc == 3 ? (uint32_t)strtoul(argv[2], NULL, 10) : 1u;
      const size_t count = el_faultgen_random(m, seed, plans, 3);
      for (size_t i = 0; i < count; i++) {
        printf("  fault %zu: %s\n", i + 1, plans[i].description);
      }
      ok = count > 0;
    } else {
      ElFaultKind kind;
      ElFaultPlan plan;
      memset(&plan, 0, sizeof(plan));
      ok = el_faultgen_kind_from_name(argv[1], &kind) && el_faultgen_apply(m, kind, &plan);
      if (ok) {
        printf("  applied: %s\n", plan.description);
      }
    }
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "train") == 0 && argc == 3) {
    ElFaultKind kind;
    ElTraining tr;
    memset(&tr, 0, sizeof(tr));
    if (!el_faultgen_kind_from_name(argv[1], &kind)) {
      ok = false;
      printf("  unknown fault kind '%s'\n", argv[1]);
    } else if (!el_training_begin(m, &tr, kind)) {
      ok = false;
      printf("  no suitable target for '%s' in this installation\n", argv[1]);
    } else {
      printf("  fault: %s\n", tr.plan.description);
      ok = el_training_isolate(m, &tr, argv[2]);
      if (ok) {
        char a[EL_ID_MAX + 8];
        char b[EL_ID_MAX + 8];
        snprintf(a, sizeof(a), "%s:L", tr.plan.target);
        snprintf(b, sizeof(b), "%s:N", tr.plan.target);
        ok = el_training_verify(m, &tr, a, b) && el_training_fix(m, &tr) && el_training_restore(m, &tr, argv[2]);
      }
      printf("  score: %.0f\n", el_training_score(m, &tr));
      if (ok) {
        run(sim, SETTLE_S);
      }
    }
  } else if (strcmp(cmd, "schematic") == 0 && (argc == 1 || argc == 2)) {
    ok = argc == 2 ? el_schematic_svg_file(m, argv[1]) : (printf("%s", ""), false);
    if (argc == 1) {
      char svg[1 << 16];
      ok = el_schematic_svg(m, svg, sizeof(svg));
      if (ok) {
        fputs(svg, stdout);
      }
    } else if (ok) {
      printf("  schematic written to %s\n", argv[1]);
    }
  } else if (strcmp(cmd, "publish") == 0 && argc == 3) {
#ifdef IOTWIN_ZENOH
    ok = el_zenoh_hello("p", argv[1], argv[2]);
    printf(ok ? "  published %s\n" : "  publish failed\n", argv[1]);
#else
    ok = false;
    printf("  publish needs -DIOTWIN_ZENOH=ON\n");
#endif
  } else if (strcmp(cmd, "mqttpub") == 0 && argc == 3) {
    MqttClientOut out;
    out.len = 0;
    mqtt_client_connect(&out, "iotwin");
    mqtt_client_publish(&out, argv[1], argv[2], strlen(argv[2]));
    mqtt_client_disconnect(&out);
    if (g_broker != NULL) {
      ok = mqtt_send_to_broker(out.buf, out.len);
    } else {
      for (size_t i = 0; i < out.len; ++i)
      {
        printf("%02x", out.buf[i]);
      }
      printf("\n");
      ok = true;
    }
  } else if (strcmp(cmd, "mqttevent") == 0 && argc == 4) {
    MqttClientOut out;
    out.len = 0;
    mqtt_client_connect(&out, "iotwin");
    const int ev = mqtt_encode_event_publish(out.buf + out.len, sizeof(out.buf) - out.len, argv[1], argv[2], argv[3]);
    if (ev < 0) {
      ok = false;
    } else {
      out.len += (size_t)ev;
    }
    if (g_broker != NULL) {
      ok = mqtt_send_to_broker(out.buf, out.len);
    } else {
      for (size_t i = 0; i < out.len; ++i)
      {
        printf("%02x", out.buf[i]);
      }
      printf("\n");
      ok = true;
    }
  } else if (strcmp(cmd, "sub") == 0 && argc == 2) {
#ifdef IOTWIN_ZENOH
    signal(SIGINT, zenoh_stop_handler);
    printf("  subscribing to %s (Ctrl-C to stop)\n", argv[1]);
    ok = el_zenoh_sub(argv[1], zenoh_sub_print, NULL, &g_zenoh_stop);
#else
    ok = false;
    printf("  sub needs -DIOTWIN_ZENOH=ON\n");
#endif
  } else if (strcmp(cmd, "save") == 0 && argc == 2) {
    ok = el_state_save_file(m, argv[1]);
    if (ok) {
      printf("  state saved to %s\n", argv[1]);
    }
  } else if (strcmp(cmd, "load") == 0 && argc == 2) {
    char error[160];
    ok = el_state_load_file(m, argv[1], error, sizeof(error));
    if (ok) {
      run(sim, SETTLE_S);
    } else {
      printf("  load failed: %s\n", error);
    }
  } else if (strcmp(cmd, "rules") == 0 && (argc == 1 || argc == 2)) {
    ElRuleResult results[64];
    const size_t count = el_rules_run(m, argc == 2 ? argv[1] : NULL, results, 64);
    for (size_t i = 0; i < count; i++) {
      printf("  %-4s %-18s %-16s %s\n", el_rule_verdict_name(results[i].verdict), results[i].id,
             results[i].target[0] != '\0' ? results[i].target : "-", results[i].message);
    }
    ok = argc == 2 || count > 0; /* unknown rule id: nothing ran */
  } else if ((strcmp(cmd, "open") == 0 || strcmp(cmd, "close") == 0) && argc == 2) {
    ok = el_model_set_connection_open(m, argv[1], cmd[0] == 'o');
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "clear") == 0) {
    el_model_clear_faults(m);
    run(sim, SETTLE_S);
  } else if (strcmp(cmd, "plug") == 0 && argc == 3) {
    ok = el_model_plug(m, argv[1], argv[2]);
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "unplug") == 0 && argc == 2) {
    ok = el_model_plug(m, argv[1], NULL);
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "remove") == 0 && argc == 3) {
    if (strcmp(argv[1], "device") == 0) {
      ok = el_model_remove_device(m, argv[2]);
    } else if (strcmp(argv[1], "connection") == 0) {
      ok = el_model_remove_connection(m, argv[2]);
    } else if (strcmp(argv[1], "cable") == 0) {
      ok = el_model_remove_cable(m, argv[2]);
    } else {
      ok = false;
    }
    if (ok) {
      run(sim, SETTLE_S);
    }
  } else if (strcmp(cmd, "wait") == 0 && argc == 2) {
    run(sim, atof(argv[1]) / 1000.0);
  } else if (strcmp(cmd, "u") == 0 && argc == 3) {
    ElPhasor u;
    ok = el_model_measure_voltage(m, argv[1], argv[2], &u);
    if (ok) {
      printf("  U = %.1f V (%.0f deg)\n", el_abs(u), el_angle_deg(u));
    }
  } else if (strcmp(cmd, "z") == 0 && argc == 3) {
    ElPhasor z;
    ok = el_model_measure_impedance(m, argv[1], argv[2], &z);
    if (ok) {
      const double ohm = el_abs(z);
      printf("  Z = %.3f Ohm, prospective fault current at 230 V: %.0f A\n", ohm, ohm > 0 ? 230.0 / ohm : 0.0);
    }
  } else if (strcmp(cmd, "riso") == 0 && argc == 3) {
    double ohm = 0;
    if (el_model_measure_insulation(m, argv[1], argv[2], &ohm)) {
      if (ohm > 999e6) {
        printf("  R_iso > 999 MOhm\n");
      } else if (ohm > 1e6) {
        printf("  R_iso = %.1f MOhm\n", ohm / 1e6);
      } else {
        printf("  R_iso = %.3f kOhm  (a load or a fault is connected)\n", ohm / 1e3);
      }
    } else {
      printf("  refused: voltage present or unknown terminal - switch the circuit off first\n");
    }
  } else if (strcmp(cmd, "expect") == 0) {
    expect(sim, argc, argv, original);
  } else {
    known = false;
  }
  if (!known) {
    printf("  unknown or incomplete command '%s' (type 'help')\n", cmd);
  } else if (!ok) {
    printf("  not possible: unknown id or terminal, or not allowed for this device\n");
  }
  if (sim->script && (!known || !ok)) {
    sim->failures++;
  }
  return true;
}

static void print_usage(const char* program) {
  printf("Usage: %s [options] [installation.json]\n\n"
         "Electrical simulation of a house installation: protective devices, faults,\n"
         "measurements. Default installation: <data>/installations/demo-flat.json.\n\n"
         "Options:\n"
         "  --data DIR       data directory with installations/ and components/ (default: data)\n"
         "  --script FILE    run commands from a file; exit code 1 if an 'expect' fails\n"
         "  --help           show this help\n\n",
         program);
  print_help();
}

/** Sends one already-encoded MQTT stream (CONNECT+PUBLISH+DISCONNECT) to the
 *  broker given by --broker. Returns false when no broker is set or the
 *  connection/send fails. */
static bool mqtt_send_to_broker(const uint8_t* data, size_t len) {
  if (g_broker == NULL) {
    return false;
  }
  const char* colon = strchr(g_broker, ':');
  if (colon == NULL) {
    fprintf(stderr, "--broker needs host:port\n");
    return false;
  }
  char host[128];
  const size_t hl = (size_t)(colon - g_broker);
  if (hl == 0 || hl >= sizeof(host)) {
    fprintf(stderr, "--broker needs host:port\n");
    return false;
  }
  memcpy(host, g_broker, hl);
  host[hl] = '\0';
  if (!net_init()) {
    return false;
  }
  const net_socket_t s = net_connect_tcp(host, (uint16_t)atoi(colon + 1));
  if (s == NET_INVALID_SOCKET) {
    fprintf(stderr, "broker connect failed: %s\n", g_broker);
    net_cleanup();
    return false;
  }
  const bool ok = net_send_all(s, data, len, 2000) == 0; /* 0 = success */
  net_close(s);
  net_cleanup();
  return ok;
}

int main(int argc, char** argv) {
  const char* data_dir = "data";
  const char* script = NULL;
  const char* installation = NULL;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      print_usage(argv[0]);
      return 0;
    } else if (strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
      data_dir = argv[++i];
    } else if (strcmp(argv[i], "--script") == 0 && i + 1 < argc) {
      script = argv[++i];
    } else if (strcmp(argv[i], "--broker") == 0 && i + 1 < argc) {
      g_broker = argv[++i];
    } else if (argv[i][0] != '-' && installation == NULL) {
      installation = argv[i];
    } else {
      fprintf(stderr, "Unknown or invalid option '%s' (see --help)\n", argv[i]);
      return 2;
    }
  }

  char default_path[512];
  if (installation == NULL) {
    snprintf(default_path, sizeof(default_path), "%s/installations/demo-flat.json", data_dir);
    installation = default_path;
  }
  char components[512];
  snprintf(components, sizeof(components), "%s/components", data_dir);

  static Sim sim;
  el_model_init(&sim.model);
  char error[512];
  if (!el_load_installation(&sim.model, installation, components, error, sizeof(error))) {
    fprintf(stderr, "%s\n", error);
    el_model_free(&sim.model);
    return 2;
  }
  run(&sim, SETTLE_S);

  FILE* input = stdin;
  if (script != NULL) {
    input = fopen(script, "r");
    if (input == NULL) {
      fprintf(stderr, "cannot open %s\n", script);
      el_model_free(&sim.model);
      return 2;
    }
    sim.script = true;
  } else {
    printf("iotwin-sim: %s (%zu devices). Type 'help' for commands.\n", sim.model.name, sim.model.device_count);
  }

  char line[256];
  while (true) {
    if (!sim.script) {
      printf("sim> ");
      fflush(stdout);
    }
    if (fgets(line, sizeof(line), input) == NULL) {
      break;
    }
    sim.line++;
    if (!handle(&sim, line)) {
      break;
    }
    fflush(stdout);
  }
  if (script != NULL) {
    fclose(input);
    printf("%s: %d failed\n", script, sim.failures);
  }
  el_model_free(&sim.model);
  return sim.failures > 0 ? 1 : 0;
}
