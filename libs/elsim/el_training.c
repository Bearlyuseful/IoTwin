#include "el_training.h"

#include <stdio.h>
#include <stdlib.h>

#include <string.h>

#include "el_rules.h"

static const char* const RULE_NAMES[5] = {"isolate", "secure", "prove-dead", "fix", "restore"};
static const char* const RULE_TEXTS[5] = {
    "Open the breaker that feeds the faulty circuit (freischalten).",
    "Secure it against re-connection (gegen Wiedereinschalten sichern).",
    "Prove the circuit dead with a voltage tester (spannungsfrei pruefen).",
    "Fix the fault before touching conductors (Fehler beheben).",
    "Close the breaker and hand the circuit over (wieder in Betrieb nehmen)."};

const char* el_training_rule_name(int rule) {
  return rule >= 0 && rule < 5 ? RULE_NAMES[rule] : NULL;
}
const char* el_training_rule_text(int rule) {
  return rule >= 0 && rule < 5 ? RULE_TEXTS[rule] : NULL;
}

/* Nodes of the fault target: every terminal of the target device, or both
 * ends of the target connection. */
static size_t target_nodes(const ElModel* model, const ElFaultPlan* plan, int* nodes, size_t max) {
  size_t n = 0;
  const int dev = el_model_find_device(model, plan->target);
  if (dev >= 0) {
    /* Only the circuit conductors count as the target: PE is one node for the
       whole installation, so reaching it says nothing about the circuit. */
    const char* names[] = {"L", "L1", "L2", "L3", "in", "out"};
    for (size_t t = 0; t < sizeof(names) / sizeof(names[0]) && n < max; t++) {
      char ref[EL_ID_MAX + 8];
      snprintf(ref, sizeof(ref), "%s:%s", plan->target, names[t]);
      const int node = el_model_terminal_node(model, ref);
      if (node >= 0) {
        nodes[n++] = node;
      }
    }
    if (n == 0) {
      const ElDevice* d = &model->devices[dev];
      const int count = el_terminal_count(d->type);
      for (int t = 0; t < count && n < max; t++) {
        nodes[n++] = d->first_node + t;
      }
    }
    return n;
  }
  const int con = el_model_find_connection(model, plan->target);
  if (con >= 0 && n < max) {
    nodes[n++] = model->connections[con].a;
  }
  if (con >= 0 && n < max) {
    nodes[n++] = model->connections[con].b;
  }
  return n;
}

/* Can node `start` reach any of `targets` through closed connections,
 * jumping through devices (all terminals of a device are one node)? */
static bool reaches(const ElModel* model, int start, const int* targets, size_t n_targets) {
  if (n_targets == 0) {
    return false;
  }
  char* seen = calloc((size_t)model->node_count, 1);
  int* queue = calloc((size_t)model->node_count, sizeof(int));
  if (seen == NULL || queue == NULL) {
    free(seen);
    free(queue);
    return false;
  }
  size_t head = 0, tail = 0;
  queue[tail++] = start;
  seen[start] = 1;
  bool found = false;
  while (head < tail && !found) {
    const int u = queue[head++];
    for (size_t t = 0; t < n_targets; t++) {
      if (u == targets[t]) {
        found = true;
        break;
      }
    }
    if (found) {
      break;
    }
    for (size_t k = 0; k < model->connection_count; k++) {
      const ElConnection* c = &model->connections[k];
      if (c->open) {
        continue;
      }
      int other = -1;
      if (c->a == u) {
        other = c->b;
      } else if (c->b == u) {
        other = c->a;
      }
      if (other >= 0 && !seen[other]) {
        seen[other] = 1;
        queue[tail++] = other;
      }
    }
    for (size_t d = 0; d < model->device_count; d++) {
      const ElDevice* dev = &model->devices[d];
      if (dev->type == EL_SUPPLY || dev->type == EL_LOAD || dev->type == EL_MOTOR) {
        continue; /* source and consumers are not jumpers: N to L is no wire */
      }
      if ((dev->type == EL_BREAKER || dev->type == EL_FUSE || dev->type == EL_RCD || dev->type == EL_SWITCH ||
           dev->type == EL_DIMMER) &&
          !(dev->on && !dev->tripped)) {
        continue; /* an open handle separates the two sides */
      }
      const int count = el_terminal_count(dev->type);
      int hit = -1;
      for (int t = 0; t < count; t++) {
        if (dev->first_node + t == u) {
          hit = t;
          break;
        }
      }
      if (hit < 0) {
        continue;
      }
      for (int t = 0; t < count; t++) {
        const int node = dev->first_node + t;
        if (!seen[node]) {
          seen[node] = 1;
          queue[tail++] = node;
        }
      }
    }
  }
  free(seen);
  free(queue);
  return found;
}

bool el_training_begin(ElModel* model, ElTraining* training, ElFaultKind kind) {
  if (model == NULL || training == NULL) {
    return false;
  }
  memset(training, 0, sizeof(*training));
  if (!el_faultgen_apply(model, kind, &training->plan)) {
    return false;
  }
  training->stage = EL_TRAIN_ISOLATE;
  return true;
}

bool el_training_isolate(ElModel* model, ElTraining* training, const char* breaker) {
  if (training == NULL || training->stage != EL_TRAIN_ISOLATE) {
    return false;
  }
  const int index = el_model_find_device(model, breaker);
  if (index < 0 || model->devices[index].type != EL_BREAKER) {
    return false;
  }
  if (!el_model_set_on(model, breaker, false)) {
    return false;
  }
  int nodes[EL_MAX_TERMINALS];
  const size_t n = target_nodes(model, &training->plan, nodes, EL_MAX_TERMINALS);
  const int out_node = model->devices[index].first_node + 1; /* terminal "out" */
  if (!reaches(model, out_node, nodes, n)) {
    el_model_set_on(model, breaker, true); /* wrong breaker: nothing changed */
    return false;
  }
  training->rules[0] = true;
  training->rules[1] = true; /* opening and locking out secures against re-connection */
  training->stage = EL_TRAIN_VERIFY;
  return true;
}

bool el_training_verify(ElModel* model, ElTraining* training, const char* a, const char* b) {
  if (training == NULL || training->stage != EL_TRAIN_VERIFY) {
    return false;
  }
  ElPhasor voltage;
  if (!el_model_measure_voltage(model, a, b, &voltage)) {
    return false;
  }
  if (el_abs(voltage) >= EL_SAFE_VOLTAGE) {
    return false; /* still live: not dead yet */
  }
  training->rules[2] = true;
  training->stage = EL_TRAIN_FIX;
  return true;
}

bool el_training_fix(ElModel* model, ElTraining* training) {
  if (training == NULL || training->stage != EL_TRAIN_FIX) {
    return false;
  }
  el_model_clear_faults(model);
  if (training->plan.kind == EL_FGEN_WRONG_BREAKER && training->plan.original > 0.0) {
    const int index = el_model_find_device(model, training->plan.target);
    if (index >= 0) {
      model->devices[index].rated_current_a = training->plan.original;
      el_model_touch(model);
    }
  }
  training->rules[3] = true;
  training->stage = EL_TRAIN_RESTORE;
  return true;
}

bool el_training_restore(ElModel* model, ElTraining* training, const char* breaker) {
  if (training == NULL || training->stage != EL_TRAIN_RESTORE) {
    return false;
  }
  const int index = el_model_find_device(model, breaker);
  if (index < 0 || model->devices[index].type != EL_BREAKER) {
    return false;
  }
  if (!el_model_set_on(model, breaker, true)) {
    return false;
  }
  training->rules[4] = true;
  training->stage = EL_TRAIN_DONE;
  return true;
}

double el_training_score(const ElModel* model, const ElTraining* training) {
  if (training == NULL) {
    return 0.0;
  }
  double score = 0.0;
  for (int i = 0; i < 5; i++) {
    score += training->rules[i] ? 20.0 : 0.0;
  }
  if (training->stage == EL_TRAIN_DONE && model != NULL) {
    ElRuleResult results[32];
    const size_t n = el_rules_run(model, NULL, results, 32);
    bool clean = true;
    for (size_t i = 0; i < n; i++) {
      if (results[i].verdict == EL_RULE_FAIL) {
        clean = false;
        break;
      }
    }
    if (clean) {
      score = 100.0;
    }
  }
  return score;
}
