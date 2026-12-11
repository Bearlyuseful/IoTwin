// Fault generator for training scenarios (product 3): typical installation
// errors applied deterministically to a model, and their expected physical
// consequence. See libs/elsim/el_faultgen.h and docs/dev/electrical.md.

#include <catch2/catch_all.hpp>

#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#include "el_faultgen.h"
#include "el_install.h"
#include "elsim.h"

using Catch::Approx;

namespace {

// supply -> [rcd] -> breaker f1 -> cable w1 -> load (optionally via a socket)
struct MiniInstallation {
  ElModel m{};
  explicit MiniInstallation(bool with_socket = false, double breaker_a = 16.0, double cable_mm2 = 2.5,
                            double load_w = 2000.0) {
    el_model_init(&m);
    el_model_add_device(&m, "supply", EL_SUPPLY);
    el_model_add_device(&m, "rcd", EL_RCD);
    const int f1 = el_model_add_device(&m, "f1", EL_BREAKER);
    m.devices[f1].rated_current_a = breaker_a;
    const int l = el_model_add_device(&m, "load", EL_LOAD);
    m.devices[l].rated_power_w = load_w;
    el_model_add_cable(&m, "w1", "NYM-J 3x2.5", cable_mm2, 15.0);
    el_model_connect(&m, "a", "supply:L1", "rcd:L_in", "L", nullptr);
    el_model_connect(&m, "b", "supply:N", "rcd:N_in", "N", nullptr);
    el_model_connect(&m, "c", "rcd:L_out", "f1:in", "L", nullptr);
    if (with_socket) {
      el_model_add_device(&m, "socket", EL_SOCKET);
      el_model_connect(&m, "sl", "f1:out", "socket:L", "L", "w1");
      el_model_connect(&m, "sn", "rcd:N_out", "socket:N", "N", "w1");
      el_model_connect(&m, "spe", "supply:PE", "socket:PE", "PE", "w1");
      el_model_plug(&m, "load", "socket");
    } else {
      el_model_connect(&m, "n", "rcd:N_out", "load:N", "N", "w1");
      el_model_connect(&m, "l", "f1:out", "load:L", "L", "w1");
      el_model_connect(&m, "pe", "supply:PE", "load:PE", "PE", "w1");
    }
  }
  ~MiniInstallation() { el_model_free(&m); }

  ElDevice& dev(const char* id) { return m.devices[el_model_find_device(&m, id)]; }
  void run(double seconds, double dt = 0.01) {
    for (double t = 0; t < seconds - 1e-9; t += dt) {
      REQUIRE(el_model_step(&m, dt));
    }
  }
  std::vector<std::string> events() {
    std::vector<std::string> out;
    ElEvent e;
    while (el_model_next_event(&m, &e)) {
      out.emplace_back(e.text);
    }
    return out;
  }
};

ElModel load_demo_flat() {
  ElModel m;
  el_model_init(&m);
  char error[256] = "";
  if (!el_load_installation(&m, IOTWIN_DATA_DIR "/installations/demo-flat.json", IOTWIN_DATA_DIR "/components",
                            error, sizeof(error))) {
    throw std::runtime_error(error);
  }
  return m;
}

}  // namespace

TEST_CASE("Fault generator: kind names round-trip", "[faultgen]") {
  for (int k = 0; k < EL_FGEN_TYPES; k++) {
    ElFaultKind parsed;
    REQUIRE(el_faultgen_kind_from_name(el_faultgen_kind_name((ElFaultKind)k), &parsed));
    CHECK(parsed == (ElFaultKind)k);
  }
  ElFaultKind kind;
  CHECK_FALSE(el_faultgen_kind_from_name("nope", &kind));
  CHECK(strcmp(el_faultgen_kind_name(EL_FGEN_TYPES), "unknown") == 0);
}

TEST_CASE("Fault generator: insulation fault trips the RCD", "[faultgen]") {
  MiniInstallation in;
  in.run(0.2);
  REQUIRE(el_device_powered(&in.dev("load")));

  ElFaultPlan plan;
  REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_INSULATION, &plan));
  CHECK(plan.kind == EL_FGEN_INSULATION);
  CHECK(std::string(plan.target) == "load");
  CHECK(plan.value == Approx(1000.0));
  CHECK(in.m.fault_count == 1);
  in.run(0.2);

  CHECK(in.dev("rcd").tripped);
  CHECK_FALSE(in.dev("f1").tripped);  // balanced fault current, no overcurrent
  CHECK_FALSE(el_device_powered(&in.dev("load")));
  bool saw_residual = false;
  for (const std::string& e : in.events()) {
    if (e.find("residual") != std::string::npos) {
      saw_residual = true;
    }
  }
  CHECK(saw_residual);
}

TEST_CASE("Fault generator: short circuit trips the breaker, not the RCD", "[faultgen]") {
  MiniInstallation in;
  in.run(0.2);

  ElFaultPlan plan;
  REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_SHORT, &plan));
  CHECK(std::string(plan.target) == "load");
  CHECK(plan.value == Approx(0.05));
  in.run(0.2);

  CHECK(in.dev("f1").tripped);
  CHECK_FALSE(in.dev("rcd").tripped);  // L-N fault: L and N currents stay balanced
  CHECK_FALSE(el_device_powered(&in.dev("load")));
  bool saw_short = false;
  for (const std::string& e : in.events()) {
    if (e.find("short circuit") != std::string::npos) {
      saw_short = true;
    }
  }
  CHECK(saw_short);
}

TEST_CASE("Fault generator: interrupted conductors", "[faultgen]") {
  SECTION("open-l kills the load") {
    MiniInstallation in;
    ElFaultPlan plan;
    REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_OPEN_L, &plan));
    CHECK(std::string(plan.target) == "l");  // f1:out -> load:L
    in.run(0.2);
    CHECK_FALSE(el_device_powered(&in.dev("load")));
    CHECK(in.m.connections[el_model_find_connection(&in.m, "l")].open);
  }
  SECTION("open-n kills the load") {
    MiniInstallation in;
    in.run(0.2);
    REQUIRE(el_device_powered(&in.dev("load")));
    ElFaultPlan plan;
    REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_OPEN_N, &plan));
    CHECK(std::string(plan.target) == "n");  // rcd:N_out -> load:N
    in.run(0.2);
    CHECK_FALSE(el_device_powered(&in.dev("load")));
  }
  SECTION("open-pe is invisible to protection") {
    MiniInstallation in;
    in.run(0.2);
    ElFaultPlan plan;
    REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_OPEN_PE, &plan));
    CHECK(std::string(plan.target) == "pe");
    in.run(0.2);
    // The load keeps working - only a measurement (continuity, loop impedance)
    // or the next fault reveals the missing PE.
    CHECK(el_device_powered(&in.dev("load")));
    CHECK_FALSE(in.dev("f1").tripped);
    CHECK_FALSE(in.dev("rcd").tripped);
  }
}

TEST_CASE("Fault generator: wrong breaker above the cable rating", "[faultgen]") {
  SECTION("B10 on 1.5 mm2 becomes B16") {
    MiniInstallation in(false, 10.0, 1.5);
    ElFaultPlan plan;
    REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_WRONG_BREAKER, &plan));
    CHECK(plan.kind == EL_FGEN_WRONG_BREAKER);
    CHECK(std::string(plan.target) == "f1");
    CHECK(plan.value == Approx(16.0));
    CHECK(in.dev("f1").rated_current_a == Approx(16.0));
  }
  SECTION("correctly sized cable: no target") {
    MiniInstallation in(false, 16.0, 2.5);
    ElFaultPlan plan;
    CHECK_FALSE(el_faultgen_apply(&in.m, EL_FGEN_WRONG_BREAKER, &plan));
  }
}

TEST_CASE("Fault generator: N/PE swap at the socket trips the RCD with load on", "[faultgen]") {
  MiniInstallation in(true);
  in.run(0.2);
  REQUIRE(el_device_powered(&in.dev("load")));

  ElFaultPlan plan;
  REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_SWAP_N_PE, &plan));
  CHECK(std::string(plan.target) == "socket");
  in.run(0.2);

  // The load current returns through the PE conductor and bypasses the RCD.
  CHECK(in.dev("rcd").tripped);
  CHECK_FALSE(el_device_powered(&in.dev("load")));
}

TEST_CASE("Fault generator: overload raises the current above In", "[faultgen]") {
  MiniInstallation in(false, 6.0, 2.5);  // B6
  in.run(0.2);

  ElFaultPlan plan;
  REQUIRE(el_faultgen_apply(&in.m, EL_FGEN_OVERLOAD, &plan));
  CHECK(plan.kind == EL_FGEN_OVERLOAD);
  CHECK(plan.value == Approx(10000.0));  // 2 kW + 8 kW extra consumer
  in.run(0.2);

  // ~10 kW behind the cable: far above 5 x In, the breaker trips magnetically.
  CHECK(in.dev("f1").tripped);
}

TEST_CASE("Fault generator: random faults are deterministic per seed", "[faultgen]") {
  ElModel m1 = load_demo_flat();
  ElModel m2 = load_demo_flat();
  const unsigned rev1 = m1.revision;
  ElFaultPlan p1[3], p2[3];
  const size_t n1 = el_faultgen_random(&m1, 1234, p1, 3);
  const size_t n2 = el_faultgen_random(&m2, 1234, p2, 3);
  REQUIRE(n1 >= 1);
  REQUIRE(n1 == n2);
  for (size_t i = 0; i < n1; i++) {
    CHECK(p1[i].kind == p2[i].kind);
    CHECK(std::string(p1[i].description) == std::string(p2[i].description));
    CHECK(std::string(p1[i].target) == std::string(p2[i].target));
    CHECK(p1[i].value == Approx(p2[i].value));
  }
  // The faults really changed the model.
  CHECK(m1.revision > rev1);
  el_model_free(&m1);
  el_model_free(&m2);
}

TEST_CASE("Fault generator: random on the demo flat applies real faults", "[faultgen]") {
  ElModel m = load_demo_flat();
  for (uint32_t seed = 1; seed <= 30; seed++) {
    ElFaultPlan plans[3];
    const size_t n = el_faultgen_random(&m, seed, plans, 3);
    REQUIRE(n >= 1);
    // Every plan names a target that exists in the model.
    for (size_t i = 0; i < n; i++) {
      const bool is_device = el_model_find_device(&m, plans[i].target) >= 0;
      const bool is_connection = el_model_find_connection(&m, plans[i].target) >= 0;
      const bool known_target = is_device || is_connection;
      CHECK(known_target);
    }
  }
  el_model_free(&m);
}

TEST_CASE("Fault generator: over many seeds several kinds come up", "[faultgen]") {
  ElModel m = load_demo_flat();
  std::vector<ElFaultKind> kinds;
  for (uint32_t seed = 1; seed <= 40; seed++) {
    ElFaultPlan plans[3];
    const size_t n = el_faultgen_random(&m, seed, plans, 3);
    for (size_t i = 0; i < n; i++) {
      kinds.push_back(plans[i].kind);
    }
  }
  size_t distinct = 0;
  for (int k = 0; k < EL_FGEN_TYPES; k++) {
    bool seen = false;
    for (ElFaultKind got : kinds) {
      seen |= got == (ElFaultKind)k;
    }
    distinct += seen ? 1 : 0;
  }
  CHECK(distinct >= 4);  // 40 seeds x 1..3 faults must cover most kinds
  el_model_free(&m);
}

TEST_CASE("Fault generator: an installation without targets is rejected", "[faultgen]") {
  ElModel m;
  el_model_init(&m);
  el_model_add_device(&m, "supply", EL_SUPPLY);
  for (int k = 0; k < EL_FGEN_TYPES; k++) {
    ElFaultPlan plan;
    CHECK_FALSE(el_faultgen_apply(&m, (ElFaultKind)k, &plan));
  }
  ElFaultPlan plans[3];
  CHECK(el_faultgen_random(&m, 1, plans, 3) == 0);
  el_model_free(&m);
}
