// Training flow (product 3): five safety rules as stages, assessment.
// See libs/elsim/el_training.h.

#include <catch2/catch_all.hpp>

#include <cstring>
#include <string>

#include "el_install.h"
#include "el_training.h"

using Catch::Approx;

namespace {

ElModel load_demo() {
  ElModel m{};
  el_model_init(&m);
  char error[160] = {0};
  REQUIRE(el_load_installation(&m, IOTWIN_DATA_DIR "/installations/demo-flat.json", IOTWIN_DATA_DIR "/components",
                               error, sizeof(error)));
  return m;
}

} // namespace

TEST_CASE("Training: the five safety rules are named in order", "[training]") {
  REQUIRE(std::string(el_training_rule_name(0)) == "isolate");
  REQUIRE(std::string(el_training_rule_name(4)) == "restore");
  REQUIRE(el_training_rule_name(5) == nullptr);
  REQUIRE(el_training_rule_text(2) != nullptr);
}

TEST_CASE("Training: a short circuit - isolate, prove dead, fix, restore scores 100", "[training]") {
  ElModel m = load_demo();
  ElTraining t{};
  REQUIRE(el_training_begin(&m, &t, EL_FGEN_SHORT));
  REQUIRE(t.stage == EL_TRAIN_ISOLATE);
  REQUIRE_FALSE(el_training_verify(&m, &t, "kettle:L", "kettle:N")); /* out of order */
  const std::string a = std::string(t.plan.target) + ":L";
  const std::string b = std::string(t.plan.target) + ":N";
  const char* breakers[] = {"f1", "f2", "f3", "f4", "f5"};
  const char* good = nullptr;
  for (const char* b : breakers) {
    ElTraining probe = t;
    if (el_training_isolate(&m, &probe, b)) {
      good = b;
      break;
    }
  }
  REQUIRE(good != nullptr);
  REQUIRE(el_training_isolate(&m, &t, good));
  REQUIRE(t.stage == EL_TRAIN_VERIFY);
  REQUIRE(el_training_verify(&m, &t, a.c_str(), b.c_str()));
  REQUIRE(t.stage == EL_TRAIN_FIX);
  REQUIRE(el_training_fix(&m, &t));
  REQUIRE(el_training_restore(&m, &t, good));
  REQUIRE(t.stage == EL_TRAIN_DONE);
  REQUIRE(el_training_score(&m, &t) == 100.0);
  el_model_free(&m);
}

TEST_CASE("Training: a wrong breaker is fixed by its original rating", "[training]") {
  ElModel m = load_demo();
  ElTraining t{};
  REQUIRE(el_training_begin(&m, &t, EL_FGEN_WRONG_BREAKER));
  const std::string breaker = t.plan.target;
  REQUIRE(el_training_isolate(&m, &t, breaker.c_str()));
  const std::string out = breaker + ":out";
  REQUIRE(el_training_verify(&m, &t, out.c_str(), "intake:N"));
  REQUIRE(el_training_fix(&m, &t));
  const int index = el_model_find_device(&m, breaker.c_str());
  REQUIRE(index >= 0);
  REQUIRE(m.devices[index].rated_current_a == Approx(t.plan.original));
  REQUIRE(el_training_restore(&m, &t, breaker.c_str()));
  el_model_free(&m);
}

TEST_CASE("Training: a breaker that does not feed the fault refuses to isolate", "[training]") {
  ElModel m = load_demo();
  ElTraining t{};
  REQUIRE(el_training_begin(&m, &t, EL_FGEN_SHORT));
  const char* breakers[] = {"f1", "f2", "f3", "f4", "f5"};
  int ok = 0;
  for (const char* b : breakers) {
    ElTraining probe = t;
    if (el_training_isolate(&m, &probe, b)) {
      ok++;
    }
  }
  REQUIRE(ok >= 1);
  REQUIRE(ok < 5); /* not every breaker feeds the faulty circuit */
  el_model_free(&m);
}
