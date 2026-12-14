#include "el_rules.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @file el_rules.c
 * @brief Implementation of the installation checks (see el_rules.h).
 *
 * The checks are wiring and rating inspections: they need the loaded model,
 * not a simulation run (except cable temperature and tripped state, which a
 * step fills in). Wording is our own; DIN VDE texts are copyrighted.
 */

/* ---- the table: checks as data ---- */

static const ElRule RULES[] = {
    {"protection-ratio",
     "No breaker or fuse may be rated above what the cable it protects can carry."},
    {"rcd-coverage", "Socket circuits should be protected by a residual current device."},
    {"pe-continuity", "Every protective conductor must run unbroken from the supply to the device."},
    {"n-continuity", "Every neutral conductor must run unbroken from the supply to the device."},
    {"cable-overheat", "No cable may run hotter than its insulation allows."},
    {"protection-tripped", "A tripped breaker, fuse or RCD means a fault; find it before resetting."},
};
#define RULE_COUNT (sizeof(RULES) / sizeof(RULES[0]))

const char* el_rule_verdict_name(ElRuleVerdict verdict) {
  switch (verdict) {
    case EL_RULE_PASS:
      return "pass";
    case EL_RULE_FAIL:
      return "fail";
    case EL_RULE_WARN:
      return "warn";
    default:
      return "n/a";
  }
}

size_t el_rules_table(ElRule* rules, size_t max) {
  size_t n = max < RULE_COUNT ? max : RULE_COUNT;
  for (size_t i = 0; i < n; i++) {
    rules[i] = RULES[i];
  }
  return n;
}

/* ---- helpers ---- */

typedef struct {
  const ElModel* m;
  ElRuleResult* out;
  size_t max;
  size_t n;
} Run;

static void emit(Run* r, const char* rule_id, ElRuleVerdict verdict, const char* target, double value,
                 const char* fmt, ...) {
  if (r->n >= r->max) {
    return;
  }
  ElRuleResult* res = &r->out[r->n];
  snprintf(res->id, sizeof(res->id), "%s", rule_id);
  res->verdict = verdict;
  res->target[0] = '\0';
  if (target != NULL) {
    snprintf(res->target, sizeof(res->target), "%s", target);
  }
  res->value = value;
  va_list args;
  va_start(args, fmt);
  vsnprintf(res->message, sizeof(res->message), fmt, args);
  va_end(args);
  r->n++;
}

/** @brief Node of the terminal @p name of @p d ("L", "N", "PE", "out", ...), -1 if absent. */
static int terminal_node(const ElDevice* d, const char* name) {
  const int count = el_terminal_count(d->type);
  for (int t = 0; t < count; t++) {
    if (strcmp(el_terminal_name(d->type, t), name) == 0) {
      return d->first_node + t;
    }
  }
  return -1;
}

/** @brief Index of the first supply, -1 if the model has none. */
static int first_supply(const ElModel* m) {
  for (size_t i = 0; i < m->device_count; i++) {
    if (m->devices[i].type == EL_SUPPLY) {
      return (int)i;
    }
  }
  return -1;
}

/** @brief Index of the device whose terminals include @p node, -1 otherwise. */
static int node_owner(const ElModel* m, int node);

/**
 * @brief May a path cross inside this device from one terminal to another?
 *
 * A breaker/fuse/switch/dimmer is one conductor path (in -> out). An RCD or
 * a motor has separate poles: the path may continue inside the same role
 * group (L_in -> L_out, N_in -> N_out, L1 -> L2), never across groups.
 * Sockets, junctions and loads are bus points or consumers: no crossing.
 */
static bool crosses_device(const ElDevice* d, const char* from_terminal, const char* to_terminal) {
  switch (d->type) {
    case EL_BREAKER:
    case EL_FUSE:
    case EL_SWITCH:
    case EL_DIMMER:
      return true; /* one circuit path */
    case EL_RCD:
    case EL_MOTOR:
      /* same role group: first letter (L..., N..., PE) */
      return from_terminal[0] != '\0' && from_terminal[0] == to_terminal[0];
    default:
      return false;
  }
}

/**
 * @brief Is @p to reachable from @p from over closed connections?
 *
 * Device crossings follow crosses_device: the neutral runs through the RCD's
 * N pole, the phase through its L pole, but never from L to PE.
 */
static bool reachable(const ElModel* m, int from, int to) {
  if (m->node_count <= 0 || from < 0 || to < 0 || from == to) {
    return from == to && from >= 0;
  }
  bool* seen = (bool*)calloc((size_t)m->node_count, sizeof(bool));
  int* queue = (int*)malloc((size_t)m->node_count * sizeof(int));
  if (seen == NULL || queue == NULL) {
    free(seen);
    free(queue);
    return false;
  }
  size_t head = 0;
  size_t tail = 0;
  bool found = false;
  seen[from] = true;
  queue[tail++] = from;
  while (head < tail && !found) {
    const int node = queue[head++];
    /* cross inside the owning device, same role group only */
    const int owner = node_owner(m, node);
    if (owner >= 0) {
      const ElDevice* d = &m->devices[owner];
      int here = -1;
      for (int t = 0; t < el_terminal_count(d->type); t++) {
        if (d->first_node + t == node) {
          here = t;
          break;
        }
      }
      if (here >= 0) {
        for (int t = 0; t < el_terminal_count(d->type); t++) {
          const int terminal = d->first_node + t;
          if (t == here || seen[terminal]) {
            continue;
          }
          if (!crosses_device(d, el_terminal_name(d->type, here), el_terminal_name(d->type, t))) {
            continue;
          }
          seen[terminal] = true;
          if (terminal == to) {
            found = true;
            break;
          }
          queue[tail++] = terminal;
        }
        if (found) {
          break;
        }
      }
    }
    for (size_t c = 0; c < m->connection_count; c++) {
      const ElConnection* con = &m->connections[c];
      if (con->open) {
        continue;
      }
      int next = con->a == node ? con->b : (con->b == node ? con->a : -1);
      if (next < 0 || next >= m->node_count || seen[next]) {
        continue;
      }
      seen[next] = true;
      if (next == to) {
        found = true;
        break;
      }
      queue[tail++] = next;
    }
  }
  free(seen);
  free(queue);
  return found;
}

/** @return Index of the device whose terminals include @p node, -1 otherwise. */
static int node_owner(const ElModel* m, int node) {
  for (size_t i = 0; i < m->device_count; i++) {
    const ElDevice* d = &m->devices[i];
    if (node >= d->first_node && node < d->first_node + el_terminal_count(d->type)) {
      return (int)i;
    }
  }
  return -1;
}

/**
 * @brief Circuit reach with device jumps (as in el_faultgen): is @p dev on
 *        the same circuit as @p from? Used only for "behind an RCD".
 */
static bool reaches_device(const ElModel* m, int from, int dev) {
  if (m->node_count <= 0 || from < 0) {
    return false;
  }
  bool* seen = (bool*)calloc((size_t)m->node_count, sizeof(bool));
  int* queue = (int*)malloc((size_t)m->node_count * sizeof(int));
  if (seen == NULL || queue == NULL) {
    free(seen);
    free(queue);
    return false;
  }
  size_t head = 0;
  size_t tail = 0;
  bool found = false;
  seen[from] = true;
  queue[tail++] = from;
  while (head < tail && !found) {
    const int node = queue[head++];
    const int owner = node_owner(m, node);
    if (owner >= 0) {
      const ElDevice* d = &m->devices[owner];
      for (int t = 0; t < el_terminal_count(d->type); t++) {
        const int terminal = d->first_node + t;
        if (seen[terminal]) {
          continue;
        }
        seen[terminal] = true;
        if (owner == dev) {
          found = true;
          break;
        }
        queue[tail++] = terminal;
      }
      if (found) {
        break;
      }
    }
    for (size_t c = 0; c < m->connection_count; c++) {
      const ElConnection* con = &m->connections[c];
      int next = con->a == node ? con->b : (con->b == node ? con->a : -1);
      if (next < 0 || next >= m->node_count || seen[next]) {
        continue;
      }
      seen[next] = true;
      if (node_owner(m, next) == dev) {
        found = true;
        break;
      }
      queue[tail++] = next;
    }
  }
  free(seen);
  free(queue);
  return found;
}

/* ---- checks ---- */

/**
 * @brief Typical current-carrying capacity of an installation cable (A).
 *
 * Our own conservative table for common installation conductors: the largest
 * entry whose cross-section fits @p mm2. 0 if even the smallest rating does
 * not fit (then no breaker can protect it).
 *
 * 1.5 mm^2 caps at 13 A: that is the lighting-circuit practice (B10/B13),
 * and it keeps the rule consistent with el_faultgen, which treats any
 * breaker above 10 A on a cable below 2.5 mm^2 as the classic
 * "one size up" installation error.
 */
static double cable_ampacity(double mm2) {
  static const struct {
    double mm2;
    double amps;
  } TABLE[] = {{1.5, 13}, {2.5, 20}, {4, 25}, {6, 32}, {10, 40}, {16, 63},
               {25, 80},  {35, 100}, {50, 125}, {70, 160}, {95, 200}, {120, 230}};
  double best = 0.0;
  for (size_t i = 0; i < sizeof(TABLE) / sizeof(TABLE[0]); i++) {
    if (mm2 >= TABLE[i].mm2 - 1e-9 && TABLE[i].amps > best) {
      best = TABLE[i].amps;
    }
  }
  return best;
}

/** @brief Cross-section of the cabled connection at the breaker's "out", -1 if none. */
static double out_cable_mm2(const ElModel* m, const ElDevice* d) {
  const int out = terminal_node(d, "out");
  for (size_t c = 0; c < m->connection_count; c++) {
    const ElConnection* con = &m->connections[c];
    if ((con->a == out || con->b == out) && con->cable >= 0 && con->cable < (int)m->cable_count) {
      return m->cables[con->cable].cross_section_mm2;
    }
  }
  return -1.0;
}

static void check_protection_ratio(Run* r) {
  bool any = false;
  bool defect = false;
  for (size_t i = 0; i < r->m->device_count; i++) {
    const ElDevice* d = &r->m->devices[i];
    if ((d->type != EL_BREAKER && d->type != EL_FUSE) || d->rated_current_a <= 0.0) {
      continue;
    }
    const double mm2 = out_cable_mm2(r->m, d);
    if (mm2 <= 0.0) {
      continue; /* no cabled load leg: nothing to protect yet */
    }
    any = true;
    const double amp = cable_ampacity(mm2);
    if (amp <= 0.0 || d->rated_current_a > amp + 1e-9) {
      defect = true;
      if (amp <= 0.0) {
        emit(r, "protection-ratio", EL_RULE_FAIL, d->id, d->rated_current_a,
             "%s: no breaker rating fits a %.1f mm^2 cable", d->id, mm2);
      } else {
        emit(r, "protection-ratio", EL_RULE_FAIL, d->id, d->rated_current_a,
             "%s: rated %.0f A on a %.1f mm^2 cable (max %.0f A)",
             d->id, d->rated_current_a, mm2, amp);
      }
    }
  }
  if (!any) {
    emit(r, "protection-ratio", EL_RULE_NA, NULL, 0.0, "no breaker or fuse with a cabled load leg");
  } else if (!defect) {
    emit(r, "protection-ratio", EL_RULE_PASS, NULL, 0.0, "every breaker and fuse fits its cable");
  }
}

static void check_rcd_coverage(Run* r) {
  bool any = false;
  bool defect = false;
  for (size_t i = 0; i < r->m->device_count; i++) {
    const ElDevice* d = &r->m->devices[i];
    if (d->type != EL_SOCKET) {
      continue;
    }
    any = true;
    const int l = terminal_node(d, "L");
    bool behind_rcd = false;
    for (size_t k = 0; k < r->m->device_count; k++) {
      if (r->m->devices[k].type == EL_RCD && reaches_device(r->m, l, (int)k)) {
        behind_rcd = true;
        break;
      }
    }
    if (!behind_rcd) {
      defect = true;
      emit(r, "rcd-coverage", EL_RULE_WARN, d->id, 0.0, "%s: no residual current device in its circuit", d->id);
    }
  }
  if (!any) {
    emit(r, "rcd-coverage", EL_RULE_NA, NULL, 0.0, "no sockets");
  } else if (!defect) {
    emit(r, "rcd-coverage", EL_RULE_PASS, NULL, 0.0, "every socket circuit has an RCD");
  }
}

/**
 * @brief One continuity check: every device with the terminal @p terminal
 *        (except the supply) must reach the supply's same terminal over
 *        closed conductors.
 */
static void check_continuity(Run* r, const char* rule_id, const char* terminal, const char* what) {
  const int supply = first_supply(r->m);
  if (supply < 0) {
    emit(r, rule_id, EL_RULE_NA, NULL, 0.0, "no supply in the model");
    return;
  }
  const int root = terminal_node(&r->m->devices[supply], terminal);
  bool any = false;
  bool defect = false;
  for (size_t i = 0; i < r->m->device_count; i++) {
    const ElDevice* d = &r->m->devices[i];
    if (d->type == EL_SUPPLY) {
      continue;
    }
    if (d->type == EL_LOAD && d->plugged_into >= 0) {
      continue; /* a plug-in appliance takes its conductors from the socket */
    }
    const int node = terminal_node(d, terminal);
    if (node < 0) {
      continue; /* this type has no such conductor */
    }
    any = true;
    if (!reachable(r->m, root, node)) {
      defect = true;
      emit(r, rule_id, EL_RULE_FAIL, d->id, 0.0, "%s: %s not unbroken from the supply", d->id, what);
    }
  }
  if (!any) {
    emit(r, rule_id, EL_RULE_NA, NULL, 0.0, "no device with a %s terminal", terminal);
  } else if (!defect) {
    emit(r, rule_id, EL_RULE_PASS, NULL, 0.0, "every %s runs unbroken from the supply", terminal);
  }
}

static void check_cable_overheat(Run* r) {
  bool defect = false;
  for (size_t i = 0; i < r->m->cable_count; i++) {
    const ElCable* c = &r->m->cables[i];
    if (c->overheated || c->temperature_c > EL_INSULATION_MAX_C) {
      defect = true;
      emit(r, "cable-overheat", EL_RULE_FAIL, c->id, c->temperature_c, "%s: %.0f C, above the %g C insulation limit",
           c->id, c->temperature_c, EL_INSULATION_MAX_C);
    }
  }
  if (!defect) {
    emit(r, "cable-overheat", EL_RULE_PASS, NULL, 0.0, "no cable above its insulation limit");
  }
}

static void check_protection_tripped(Run* r) {
  bool defect = false;
  for (size_t i = 0; i < r->m->device_count; i++) {
    const ElDevice* d = &r->m->devices[i];
    if ((d->type == EL_BREAKER || d->type == EL_FUSE || d->type == EL_RCD) && d->tripped) {
      defect = true;
      emit(r, "protection-tripped", EL_RULE_WARN, d->id, 0.0, "%s: tripped - find the fault before resetting", d->id);
    }
  }
  if (!defect) {
    emit(r, "protection-tripped", EL_RULE_PASS, NULL, 0.0, "no protection device is tripped");
  }
}

typedef void (*RuleCheck)(Run*);

static void run_pe_continuity(Run* r) { check_continuity(r, "pe-continuity", "PE", "protective conductor"); }
static void run_n_continuity(Run* r) { check_continuity(r, "n-continuity", "N", "neutral conductor"); }

size_t el_rules_run(const ElModel* model, const char* rule_id, ElRuleResult* results, size_t max) {
  if (model == NULL || results == NULL) {
    return 0;
  }
  Run r = {model, results, max, 0};
  const RuleCheck checks[RULE_COUNT] = {
      check_protection_ratio, check_rcd_coverage, run_pe_continuity, run_n_continuity,
      check_cable_overheat, check_protection_tripped,
  };
  for (size_t i = 0; i < RULE_COUNT; i++) {
    if (rule_id != NULL && strcmp(rule_id, "*") != 0 && strcmp(rule_id, RULES[i].id) != 0) {
      continue;
    }
    checks[i](&r);
  }
  return r.n;
}
