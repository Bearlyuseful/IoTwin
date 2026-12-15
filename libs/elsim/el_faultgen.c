/**
 * @file el_faultgen.c
 * @brief Fault generator for training scenarios: see el_faultgen.h.
 *
 * Targets are chosen deterministically (first suitable device or connection
 * in model order); only the values of random faults are seeded. The helpers
 * "reaches_device" and "node_owner" walk the connection graph; the
 * installation is radial, so reaching a device through connections is
 * enough to decide which circuit a terminal belongs to.
 *
 * The generator has no undo: it changes the model in place. Rebuild the
 * installation from its data (el_load_installation) for a healthy house.
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "el_faultgen.h"

/* Standard rated currents of household breakers (IEC 60898-1). */
static const double STANDARD_RATINGS[] = {6, 10, 13, 16, 20, 25, 32, 40, 50, 63};
/** A breaker is "wrong" when its downstream cable is smaller than this (mm2). */
#define FGEN_MIN_CABLE_MM2 2.5
/** Extra power an overload fault adds to a circuit (W). */
#define FGEN_OVERLOAD_W 8000.0

/* ---- deterministic PRNG (xorshift32) ---- */

typedef struct {
  uint32_t state;
} FgenRng;

static uint32_t rng_next(FgenRng* rng) {
  uint32_t x = rng->state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return rng->state = x;
}

/* ---- graph helpers ---- */

/** @return Index of the device whose terminals include @p node, -1 otherwise. */
static int node_owner(const ElModel* model, int node) {
  for (size_t i = 0; i < model->device_count; i++) {
    const ElDevice* d = &model->devices[i];
    if (node >= d->first_node && node < d->first_node + el_terminal_count(d->type)) {
      return (int)i;
    }
  }
  return -1;
}

/**
 * @brief BFS through the connections from @p from: is any terminal of the
 *        device @p dev reachable? (Radial installation: yes = same circuit.)
 */
static bool reaches_device(const ElModel* model, int from, int dev) {
  if (model->node_count <= 0 || from < 0) {
    return false;
  }
  bool* seen = (bool*)calloc((size_t)model->node_count, sizeof(bool));
  int* queue = (int*)malloc((size_t)model->node_count * sizeof(int));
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
    /* Inside a device all terminals belong to one component (breaker, RCD,
       switch ...): reaching any terminal reaches the whole device. */
    const int owner = node_owner(model, node);
    if (owner >= 0) {
      const ElDevice* d = &model->devices[owner];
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
    for (size_t c = 0; c < model->connection_count; c++) {
      const ElConnection* con = &model->connections[c];
      int next = -1;
      if (con->a == node) {
        next = con->b;
      } else if (con->b == node) {
        next = con->a;
      }
      if (next < 0 || next >= model->node_count || seen[next]) {
        continue;
      }
      seen[next] = true;
      if (node_owner(model, next) == dev) {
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

/** @return Index of the first RCD the terminal @p node is wired to, -1 if none. */
static int rcd_behind(const ElModel* model, int node) {
  for (size_t i = 0; i < model->device_count; i++) {
    if (model->devices[i].type == EL_RCD && reaches_device(model, node, (int)i)) {
      return (int)i;
    }
  }
  return -1;
}

/** @brief Terminal node of @p terminal ("L", "PE", ...) of @p d, -1 if unknown. */
static int terminal_node(const ElModel* model, const ElDevice* d, const char* terminal) {
  (void)model;
  for (int t = 0; t < el_terminal_count(d->type); t++) {
    if (strcmp(el_terminal_name(d->type, t), terminal) == 0) {
      return d->first_node + t;
    }
  }
  return -1;
}

/** @return Index of the connection touching @p node, -1 if none. */
static int connection_at(const ElModel* model, int node) {
  for (size_t c = 0; c < model->connection_count; c++) {
    if (model->connections[c].a == node || model->connections[c].b == node) {
      return (int)c;
    }
  }
  return -1;
}

/* ---- target selection per fault kind ---- */

/** @brief First load with an L and a PE terminal behind an RCD, -1 if none. */
static int pick_load_behind_rcd(const ElModel* model) {
  for (size_t i = 0; i < model->device_count; i++) {
    const ElDevice* d = &model->devices[i];
    if (d->type != EL_LOAD || terminal_node(model, d, "PE") < 0) {
      continue;
    }
    if (rcd_behind(model, terminal_node(model, d, "L")) >= 0) {
      return (int)i;
    }
  }
  return -1;
}

/** @return Index of the first closed connection with @p role whose far end is a
 *  load, socket or motor, -1 if none. */
static int pick_circuit_connection(const ElModel* model, const char* role) {
  for (size_t c = 0; c < model->connection_count; c++) {
    const ElConnection* con = &model->connections[c];
    if (con->open || strcmp(con->role, role) != 0) {
      continue;
    }
    const int a = node_owner(model, con->a);
    const int b = node_owner(model, con->b);
    for (int k = 0; k < 2; k++) {
      const int dev = k == 0 ? a : b;
      if (dev >= 0 && (model->devices[dev].type == EL_LOAD || model->devices[dev].type == EL_SOCKET ||
                       model->devices[dev].type == EL_MOTOR)) {
        return (int)c;
      }
    }
  }
  return -1;
}

/**
 * @brief Cross-section of the cable a breaker feeds at its "out" terminal,
 *        -1 if the breaker has no cabled downstream connection.
 */
static double breaker_downstream_cable(const ElModel* model, const ElDevice* d) {
  const int out = terminal_node(model, d, "out");
  for (size_t c = 0; c < model->connection_count; c++) {
    const ElConnection* con = &model->connections[c];
    if ((con->a == out || con->b == out) && con->cable >= 0 && con->cable < (int)model->cable_count) {
      return model->cables[con->cable].cross_section_mm2;
    }
  }
  return -1.0;
}

/** @return First socket with an L and a PE terminal behind an RCD, -1 if none. */
static int pick_socket_behind_rcd(const ElModel* model) {
  for (size_t i = 0; i < model->device_count; i++) {
    const ElDevice* d = &model->devices[i];
    if (d->type != EL_SOCKET || terminal_node(model, d, "PE") < 0) {
      continue;
    }
    if (rcd_behind(model, terminal_node(model, d, "L")) >= 0) {
      return (int)i;
    }
  }
  return -1;
}

/* ---- plan filling ---- */

static void fill(ElFaultPlan* plan, ElFaultKind kind, const char* target, double value, const char* fmt, ...) {
  if (plan == NULL) {
    return;
  }
  plan->kind = kind;
  plan->target[0] = '\0';
  plan->value = value;
  snprintf(plan->target, sizeof(plan->target), "%s", target != NULL ? target : "");
  va_list args;
  va_start(args, fmt);
  vsnprintf(plan->description, sizeof(plan->description), fmt, args);
  va_end(args);
}

/** @brief Terminal reference "device:terminal" of @p d, written to @p buf. */
static const char* terminal_ref(char* buf, size_t size, const ElDevice* d, const char* terminal) {
  snprintf(buf, size, "%s:%s", d->id, terminal);
  return buf;
}

/* ---- one fault per kind (rng NULL: fixed default values) ---- */

static bool apply_insulation(ElModel* model, ElFaultPlan* plan, FgenRng* rng) {
  const int dev = pick_load_behind_rcd(model);
  if (dev < 0) {
    return false;
  }
  const ElDevice* d = &model->devices[dev];
  const double ohm = rng != NULL ? 50.0 + (double)(rng_next(rng) % 9801) : 1000.0;
  char a[EL_ID_MAX + 8];
  char b[EL_ID_MAX + 8];
  if (el_model_add_fault(model, terminal_ref(a, sizeof(a), d, "L"), terminal_ref(b, sizeof(b), d, "PE"), ohm,
                         NULL) < 0) {
    return false;
  }
  fill(plan, EL_FGEN_INSULATION, d->id, ohm, "insulation fault L->PE at %s (%.4g Ohm)", d->id, ohm);
  return true;
}

static bool apply_short(ElModel* model, ElFaultPlan* plan, FgenRng* rng) {
  const int dev = pick_load_behind_rcd(model);
  if (dev < 0) {
    return false;
  }
  const ElDevice* d = &model->devices[dev];
  const double ohm = rng != NULL ? 0.01 + (double)(rng_next(rng) % 20) / 100.0 : 0.05;
  char a[EL_ID_MAX + 8];
  char b[EL_ID_MAX + 8];
  if (el_model_add_fault(model, terminal_ref(a, sizeof(a), d, "L"), terminal_ref(b, sizeof(b), d, "N"), ohm,
                         NULL) < 0) {
    return false;
  }
  fill(plan, EL_FGEN_SHORT, d->id, ohm, "short circuit L-N at %s (%.3g Ohm)", d->id, ohm);
  return true;
}

static bool apply_open(ElModel* model, ElFaultKind kind, const char* role, ElFaultPlan* plan) {
  const int con = pick_circuit_connection(model, role);
  if (con < 0) {
    return false;
  }
  const ElConnection* c = &model->connections[con];
  if (!el_model_set_connection_open(model, c->id, true)) {
    return false;
  }
  const char* what = kind == EL_FGEN_OPEN_L ? "phase conductor" : kind == EL_FGEN_OPEN_N ? "neutral conductor"
                                                                                          : "protective conductor";
  fill(plan, kind, c->id, 0.0, "interrupted %s '%s'", what, c->id);
  return true;
}

static bool apply_wrong_breaker(ElModel* model, ElFaultPlan* plan) {
  for (size_t i = 0; i < model->device_count; i++) {
    ElDevice* d = &model->devices[i];
    if (d->type != EL_BREAKER || d->tripped || d->rated_current_a <= 0.0) {
      continue;
    }
    const double cable = breaker_downstream_cable(model, d);
    if (cable < 0.0 || cable >= FGEN_MIN_CABLE_MM2) {
      continue; /* correctly sized, or no cable to judge */
    }
    double next = d->rated_current_a * 1.6; /* the classic error: one size up */
    for (size_t r = 0; r < sizeof(STANDARD_RATINGS) / sizeof(STANDARD_RATINGS[0]); r++) {
      if (STANDARD_RATINGS[r] >= next - 1e-9) {
        next = STANDARD_RATINGS[r];
        break;
      }
    }
    const double before = d->rated_current_a;
    d->rated_current_a = next;
    el_model_touch(model);
    fill(plan, EL_FGEN_WRONG_BREAKER, d->id, next, "%s rated %.4g A although its cable is only %.4g mm2", d->id, next,
         cable);
    plan->original = before;
    return true;
  }
  return false;
}

static bool apply_swap_n_pe(ElModel* model, ElFaultPlan* plan) {
  const int sock = pick_socket_behind_rcd(model);
  if (sock < 0) {
    return false;
  }
  const ElDevice* s = &model->devices[sock];
  const int n_node = terminal_node(model, s, "N");
  const int pe_node = terminal_node(model, s, "PE");
  const int con_n = connection_at(model, n_node);
  const int con_pe = connection_at(model, pe_node);
  if (con_n < 0 || con_pe < 0 || con_n == con_pe) {
    return false;
  }
  /* Swap the two conductors at the socket: the N wire lands on the PE
     terminal and the PE wire on the N terminal (the supply-side ends stay).
     A load's return current then splits between the PE conductor (bypassing
     the RCD's N pole) and the swapped N conductor (through it), so the RCD
     sees a residual current and trips. */
  if (model->connections[con_n].a == n_node) {
    model->connections[con_n].a = pe_node;
  } else {
    model->connections[con_n].b = pe_node;
  }
  if (model->connections[con_pe].a == pe_node) {
    model->connections[con_pe].a = n_node;
  } else {
    model->connections[con_pe].b = n_node;
  }
  el_model_touch(model);
  fill(plan, EL_FGEN_SWAP_N_PE, s->id, 0.0, "N and PE swapped at socket %s", s->id);
  return true;
}

static bool apply_overload(ElModel* model, ElFaultPlan* plan) {
  /* The biggest load behind an RCD gets an extra consumer (a second heater,
     a space heater plugged in beside the kettle). */
  int dev = -1;
  double best = 0.0;
  for (size_t i = 0; i < model->device_count; i++) {
    const ElDevice* d = &model->devices[i];
    if (d->type != EL_LOAD || d->rated_power_w <= best) {
      continue;
    }
    if (rcd_behind(model, terminal_node(model, d, "L")) >= 0) {
      best = d->rated_power_w;
      dev = (int)i;
    }
  }
  if (dev < 0) {
    return false;
  }
  ElDevice* d = &model->devices[dev];
  const double total = d->rated_power_w + FGEN_OVERLOAD_W;
  d->rated_power_w = total;
  el_model_touch(model);
  fill(plan, EL_FGEN_OVERLOAD, d->id, total, "extra %.4g kW on the %s circuit (%.4g kW total)",
       FGEN_OVERLOAD_W / 1000.0, d->id, total / 1000.0);
  return true;
}

/* ---- public API ---- */

const char* el_faultgen_kind_name(ElFaultKind kind) {
  switch (kind) {
    case EL_FGEN_INSULATION: return "insulation";
    case EL_FGEN_SHORT: return "short";
    case EL_FGEN_OPEN_L: return "open-l";
    case EL_FGEN_OPEN_N: return "open-n";
    case EL_FGEN_OPEN_PE: return "open-pe";
    case EL_FGEN_WRONG_BREAKER: return "wrong-breaker";
    case EL_FGEN_SWAP_N_PE: return "swap-n-pe";
    case EL_FGEN_OVERLOAD: return "overload";
    case EL_FGEN_TYPES: break;
  }
  return "unknown";
}

bool el_faultgen_kind_from_name(const char* name, ElFaultKind* kind) {
  if (name == NULL || kind == NULL) {
    return false;
  }
  for (int k = 0; k < EL_FGEN_TYPES; k++) {
    if (strcmp(name, el_faultgen_kind_name((ElFaultKind)k)) == 0) {
      *kind = (ElFaultKind)k;
      return true;
    }
  }
  return false;
}

/** @brief Applies @p kind with optional randomized values (@p rng NULL: defaults). */
static bool apply_with_rng(ElModel* model, ElFaultKind kind, ElFaultPlan* plan, FgenRng* rng) {
  switch (kind) {
    case EL_FGEN_INSULATION: return apply_insulation(model, plan, rng);
    case EL_FGEN_SHORT: return apply_short(model, plan, rng);
    case EL_FGEN_OPEN_L: return apply_open(model, EL_FGEN_OPEN_L, "L", plan);
    case EL_FGEN_OPEN_N: return apply_open(model, EL_FGEN_OPEN_N, "N", plan);
    case EL_FGEN_OPEN_PE: return apply_open(model, EL_FGEN_OPEN_PE, "PE", plan);
    case EL_FGEN_WRONG_BREAKER: return apply_wrong_breaker(model, plan);
    case EL_FGEN_SWAP_N_PE: return apply_swap_n_pe(model, plan);
    case EL_FGEN_OVERLOAD: return apply_overload(model, plan);
    case EL_FGEN_TYPES: break;
  }
  return false;
}

bool el_faultgen_apply(ElModel* model, ElFaultKind kind, ElFaultPlan* plan) {
  if (model == NULL || kind < 0 || kind >= EL_FGEN_TYPES) {
    return false;
  }
  return apply_with_rng(model, kind, plan, NULL);
}

size_t el_faultgen_random(ElModel* model, uint32_t seed, ElFaultPlan* plans, size_t max_plans) {
  if (model == NULL || plans == NULL || max_plans == 0) {
    return 0;
  }
  FgenRng rng;
  rng.state = seed != 0 ? seed : 1u;

  /* Shuffle the kinds with the seed (Fisher-Yates). */
  ElFaultKind order[EL_FGEN_TYPES];
  for (int k = 0; k < EL_FGEN_TYPES; k++) {
    order[k] = (ElFaultKind)k;
  }
  for (int i = EL_FGEN_TYPES - 1; i > 0; i--) {
    const int j = (int)(rng_next(&rng) % (uint32_t)(i + 1));
    const ElFaultKind tmp = order[i];
    order[i] = order[j];
    order[j] = tmp;
  }

  const size_t want = 1 + (size_t)(rng_next(&rng) % 3u); /* 1..3 faults */
  char used[EL_FGEN_TYPES][EL_ID_MAX];
  size_t used_count = 0;
  size_t applied = 0;
  for (int i = 0; i < EL_FGEN_TYPES && applied < want && applied < max_plans; i++) {
    ElFaultPlan plan;
    memset(&plan, 0, sizeof(plan));
    bool ok = apply_with_rng(model, order[i], &plan, &rng);
    /* Skip a fault that would hit a target an earlier fault already used. */
    for (size_t u = 0; ok && u < used_count; u++) {
      if (strcmp(plan.target, used[u]) == 0) {
        ok = false;
        break;
      }
    }
    if (!ok) {
      continue;
    }
    snprintf(used[used_count], EL_ID_MAX, "%s", plan.target);
    used_count++;
    plans[applied++] = plan;
  }
  return applied;
}
