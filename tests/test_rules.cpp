// Rule engine (product 3): installation checks as data. Every check gets a
// healthy installation and must pass; every fault-generator fault must make
// its rule fail. See libs/elsim/el_rules.h.

#include <catch2/catch_all.hpp>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "el_faultgen.h"
#include "el_generate.h"
#include "el_install.h"
#include "el_rules.h"
#include "elsim.h"

namespace {

struct RuleRun {
  ElRuleResult results[32]{};
  size_t count = 0;

  size_t run(const ElModel& m, const char* rule_id = nullptr) {
    count = el_rules_run(&m, rule_id, results, 32);
    return count;
  }
  bool has(const char* rule_id, ElRuleVerdict verdict, const char* target = nullptr) const {
    for (size_t i = 0; i < count; i++) {
      if (rule_id != nullptr && strcmp(results[i].id, rule_id) != 0) {
        continue;
      }
      if (results[i].verdict != verdict) {
        continue;
      }
      if (target == nullptr || strcmp(results[i].target, target) == 0) {
        return true;
      }
    }
    return false;
  }
};

// Healthy house: supply -> RCD -> breaker (16 A) -> socket + appliance on
// 2.5 mm^2, plus a second circuit without RCD is added per test.
struct House {
  ElModel m{};
  explicit House(bool with_rcd = true, double cable_mm2 = 2.5) {
    el_model_init(&m);
    el_model_add_device(&m, "supply", EL_SUPPLY);
    int rcd = -1;
    if (with_rcd) {
      rcd = el_model_add_device(&m, "rcd", EL_RCD);
    }
    const int f1 = el_model_add_device(&m, "f1", EL_BREAKER);
    m.devices[f1].rated_current_a = 16.0;
    el_model_add_device(&m, "socket", EL_SOCKET);
    const int l = el_model_add_device(&m, "load", EL_LOAD);
    m.devices[l].rated_power_w = 2000.0;
    char cable_name[32];
    snprintf(cable_name, sizeof(cable_name), "NYM-J %gx2.5", cable_mm2);
    el_model_add_cable(&m, "w1", cable_name, cable_mm2, 15.0);
    if (with_rcd) {
      el_model_connect(&m, "a", "supply:L1", "rcd:L_in", "L", nullptr);
      el_model_connect(&m, "b", "supply:N", "rcd:N_in", "N", nullptr);
      el_model_connect(&m, "c", "rcd:L_out", "f1:in", "L", nullptr);
      el_model_connect(&m, "l1", "f1:out", "socket:L", "L", "w1");
      el_model_connect(&m, "n1", "rcd:N_out", "socket:N", "N", "w1");
      el_model_connect(&m, "pe1", "supply:PE", "socket:PE", "PE", "w1");
    } else {
      el_model_connect(&m, "a", "supply:L1", "f1:in", "L", nullptr);
      el_model_connect(&m, "l1", "f1:out", "socket:L", "L", "w1");
      el_model_connect(&m, "n1", "supply:N", "socket:N", "N", "w1");
      el_model_connect(&m, "pe1", "supply:PE", "socket:PE", "PE", "w1");
    }
    // The appliance is fixed wiring (a plugged-in load has isolated
    // terminals, and the fault generator works on wired devices).
    el_model_connect(&m, "l2", "f1:out", "load:L", "L", "w1");
    el_model_connect(&m, "n2", with_rcd ? "rcd:N_out" : "supply:N", "load:N", "N", "w1");
    el_model_connect(&m, "pe2", "supply:PE", "load:PE", "PE", "w1");
  }
  ~House() { el_model_free(&m); }
  void step(double seconds, double dt = 0.01) {
    for (double t = 0; t < seconds - 1e-9; t += dt) {
      REQUIRE(el_model_step(&m, dt));
    }
  }
};

} // namespace

TEST_CASE("Rules: the table is data", "[rules]") {
  ElRule rules[16];
  const size_t n = el_rules_table(rules, 16);
  REQUIRE(n == 6);
  for (size_t i = 0; i < n; i++) {
    REQUIRE(rules[i].id[0] != '\0');
    REQUIRE(std::strlen(rules[i].description) > 10);
    for (size_t j = i + 1; j < n; j++) {
      REQUIRE(std::strcmp(rules[i].id, rules[j].id) != 0); // ids are unique
    }
  }
  REQUIRE(std::strcmp(el_rule_verdict_name(EL_RULE_PASS), "pass") == 0);
  REQUIRE(std::strcmp(el_rule_verdict_name(EL_RULE_FAIL), "fail") == 0);
  REQUIRE(std::strcmp(el_rule_verdict_name(EL_RULE_WARN), "warn") == 0);
  REQUIRE(std::strcmp(el_rule_verdict_name(EL_RULE_NA), "n/a") == 0);
}

TEST_CASE("Rules: a healthy installation passes", "[rules]") {
  House h;
  RuleRun r;
  r.count = r.run(h.m);
  REQUIRE(r.count >= 6);
  REQUIRE(r.has("protection-ratio", EL_RULE_PASS));
  REQUIRE(r.has("rcd-coverage", EL_RULE_PASS));
  REQUIRE(r.has("pe-continuity", EL_RULE_PASS));
  REQUIRE(r.has("n-continuity", EL_RULE_PASS));
  REQUIRE(r.has("protection-tripped", EL_RULE_PASS));
  REQUIRE_FALSE(r.has(nullptr, EL_RULE_FAIL));
  REQUIRE_FALSE(r.has(nullptr, EL_RULE_WARN));
}

TEST_CASE("Rules: breaker too large for its cable", "[rules]") {
  House h;
  h.m.devices[el_model_find_device(&h.m, "f1")].rated_current_a = 25.0; // 25 A on 2.5 mm^2 (max 20)
  RuleRun r;
  r.count = r.run(h.m, "protection-ratio");
  REQUIRE(r.count == 1);
  REQUIRE(r.has("protection-ratio", EL_RULE_FAIL, "f1"));
}

TEST_CASE("Rules: the fail message names the right numbers", "[rules]") {
  // Regression: the message used to swap rated current and cross-section
  // ("rated 2 A on a 16.0 mm^2 cable" for a 16 A breaker on 1.5 mm^2).
  House h(true, 1.5);
  h.m.devices[el_model_find_device(&h.m, "f1")].rated_current_a = 10.0; // lighting circuit
  RuleRun r;
  r.count = r.run(h.m, "protection-ratio");
  REQUIRE(r.has("protection-ratio", EL_RULE_PASS)); // 10 A fits 1.5 mm^2 (max 13)
  h.m.devices[el_model_find_device(&h.m, "f1")].rated_current_a = 16.0;
  r.count = r.run(h.m, "protection-ratio");
  REQUIRE(r.has("protection-ratio", EL_RULE_FAIL, "f1"));
  bool named = false;
  for (size_t i = 0; i < r.count; i++) {
    if (std::strcmp(r.results[i].id, "protection-ratio") == 0) {
      REQUIRE(std::strstr(r.results[i].message, "16 A on a 1.5 mm^2 cable (max 13 A)") != nullptr);
      named = true;
    }
  }
  REQUIRE(named);
}

TEST_CASE("Rules: socket without RCD warns", "[rules]") {
  House h(false);
  RuleRun r;
  r.count = r.run(h.m, "rcd-coverage");
  REQUIRE(r.count == 1);
  REQUIRE(r.has("rcd-coverage", EL_RULE_WARN, "socket"));
}

TEST_CASE("Rules: broken PE and broken N are found per conductor", "[rules]") {
  SECTION("open PE") {
    House h;
    REQUIRE(el_model_set_connection_open(&h.m, "pe1", true));
    RuleRun r;
    r.count = r.run(h.m);
    REQUIRE(r.has("pe-continuity", EL_RULE_FAIL, "socket"));
    REQUIRE_FALSE(r.has("n-continuity", EL_RULE_FAIL)); // N is fine
  }
  SECTION("open N") {
    House h;
    REQUIRE(el_model_set_connection_open(&h.m, "n1", true));
    RuleRun r;
    r.count = r.run(h.m);
    REQUIRE(r.has("n-continuity", EL_RULE_FAIL, "socket"));
    REQUIRE_FALSE(r.has("pe-continuity", EL_RULE_FAIL));
  }
  SECTION("open L breaks neither conductor rule") {
    House h;
    REQUIRE(el_model_set_connection_open(&h.m, "l1", true));
    RuleRun r;
    r.count = r.run(h.m);
    REQUIRE_FALSE(r.has("pe-continuity", EL_RULE_FAIL));
    REQUIRE_FALSE(r.has("n-continuity", EL_RULE_FAIL));
  }
}

TEST_CASE("Rules: every fault-generator fault is caught or explained", "[rules]") {
  // Static rules see wiring errors; dynamic faults (trip, residual, heat)
  // need a step - checked separately.
  struct { ElFaultKind kind; const char* rule; } expect[] = {
      {EL_FGEN_WRONG_BREAKER, "protection-ratio"},
      {EL_FGEN_OPEN_PE, "pe-continuity"},
      {EL_FGEN_OPEN_N, "n-continuity"},
      // A swapped N/PE breaks both conductor rules too: the neutral wire now
      // ends on the PE terminal, so a continuity test to the socket's N
      // terminal reads open - exactly what a trainee would measure.
      {EL_FGEN_SWAP_N_PE, "n-continuity"},
      {EL_FGEN_SWAP_N_PE, "pe-continuity"},
  };
  for (const auto& e : expect) {
    // wrong-breaker only fires on a cable smaller than 2.5 mm^2 (the classic
    // error: a 25 A breaker on 1.5 mm^2 lighting cable).
    House h(true, e.kind == EL_FGEN_WRONG_BREAKER ? 1.5 : 2.5);
    ElFaultPlan plan;
    REQUIRE(el_faultgen_apply(&h.m, e.kind, &plan));
    RuleRun r;
    r.count = r.run(h.m);
    INFO("fault kind: " << el_faultgen_kind_name(e.kind) << ": " << plan.description);
    REQUIRE(r.has(e.rule, EL_RULE_FAIL));
  }
  // The dynamic kinds leave the static rules clean: they are found by the
  // protection, not by the wiring inspection.
  for (ElFaultKind kind : {EL_FGEN_INSULATION, EL_FGEN_SHORT, EL_FGEN_OVERLOAD, EL_FGEN_OPEN_L}) {
    House h;
    ElFaultPlan plan;
    REQUIRE(el_faultgen_apply(&h.m, kind, &plan));
    RuleRun r;
    r.count = r.run(h.m);
    INFO("fault kind: " << el_faultgen_kind_name(kind));
    for (size_t i = 0; i < r.count; i++) {
      REQUIRE(r.results[i].verdict != EL_RULE_FAIL);
    }
  }
}

TEST_CASE("Rules: a short circuit trips and the rule reports it", "[rules]") {
  House h;
  el_model_add_fault(&h.m, "socket:L", "socket:N", 0.05, "test short");
  h.step(1.0);
  RuleRun r;
  r.count = r.run(h.m, nullptr);
  REQUIRE(r.has("protection-tripped", EL_RULE_WARN, "f1"));
}

TEST_CASE("Rules: the demo flat from data/ has no static defects", "[rules]") {
  ElModel m{};
  char error[256];
  REQUIRE(el_load_installation(&m, IOTWIN_DATA_DIR "/installations/demo-flat.json", IOTWIN_DATA_DIR "/components",
                               error, sizeof(error)));
  RuleRun r;
  r.count = r.run(m);
  for (size_t i = 0; i < r.count; i++) {
    INFO("rule " << r.results[i].id << ": " << r.results[i].message);
    REQUIRE(r.results[i].verdict != EL_RULE_FAIL);
  }
  el_model_free(&m);
}

TEST_CASE("Rules: generated houses pass the wiring rules", "[rules]") {
  ElModel m{};
  el_model_init(&m);
  ElHouseSpec spec = el_house_spec_default();
  REQUIRE(el_generate_house(&m, &spec));
  for (int dt_steps = 0; dt_steps < 20; dt_steps++) {
    REQUIRE(el_model_step(&m, 0.05));
  }
  RuleRun r;
  r.count = r.run(m);
  for (size_t i = 0; i < r.count; i++) {
    INFO("rule " << r.results[i].id << ": " << r.results[i].message);
    const bool bad = (r.results[i].verdict == EL_RULE_FAIL) || (r.results[i].verdict == EL_RULE_WARN);
    REQUIRE_FALSE(bad);
  }
  el_model_free(&m);
}
