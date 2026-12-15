// Saving and loading a house: the runtime state (trips, switch/dimmer
// positions, cable temperatures, open conductors, sim time) round-trips
// through JSON. See libs/elsim/el_state.h.

#include <catch2/catch_all.hpp>

#include <cstdio>
#include <cstring>
#include <string>

#include "el_install.h"
#include "el_state.h"
#include "elsim.h"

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

const ElDevice* dev(const ElModel& m, const char* id) {
  const int i = el_model_find_device(&m, id);
  REQUIRE(i >= 0);
  return &m.devices[i];
}

} // namespace

TEST_CASE("State: a short circuit, a switch-off and a cable temperature survive a round trip", "[state]") {
  ElModel m = load_demo();
  for (int i = 0; i < 5; i++) {
    REQUIRE(el_model_step(&m, 0.01));
  }
  REQUIRE(el_model_set_on(&m, "s1", false));
  REQUIRE(el_model_add_fault(&m, "kettle:L", "kettle:N", 0.01, "short") >= 0);
  for (int i = 0; i < 5; i++) {
    REQUIRE(el_model_step(&m, 0.01));
  }
  REQUIRE(dev(m, "f2")->tripped);
  REQUIRE(dev(m, "s1")->on == false);

  char json[1 << 16];
  REQUIRE(el_state_save_json(&m, json, sizeof(json)));

  ElModel fresh = load_demo();
  char error[160] = {0};
  REQUIRE(el_state_load_json(&fresh, json, error, sizeof(error)));
  REQUIRE(dev(fresh, "f2")->tripped);
  REQUIRE(dev(fresh, "s1")->on == false);
  REQUIRE(dev(fresh, "f2")->heat == Approx(dev(m, "f2")->heat));
  REQUIRE(fresh.time_s == Approx(m.time_s).margin(1e-6));
  for (size_t i = 0; i < m.cable_count; i++) {
    REQUIRE(fresh.cables[i].temperature_c == Approx(m.cables[i].temperature_c));
    REQUIRE(fresh.cables[i].overheated == m.cables[i].overheated);
  }
  el_model_free(&m);
  el_model_free(&fresh);
}

TEST_CASE("State: unknown ids are skipped, the rest still applies", "[state]") {
  const char* text =
      "{\"format\":\"iotwin-state-1\",\"time_s\":12.5,\"devices\":[{\"id\":\"ghost\",\"on\":true,\"tripped\":true,"
      "\"heat\":0.5,\"level\":0.2},{\"id\":\"s1\",\"on\":false,\"tripped\":false,\"heat\":0,\"level\":0}],"
      "\"cables\":[{\"id\":\"ghost-cable\",\"temperature_c\":99,\"overheated\":true}],"
      "\"connections\":[{\"id\":\"ghost-connection\",\"open\":true}]}";
  ElModel m = load_demo();
  char error[160] = {0};
  REQUIRE(el_state_load_json(&m, text, error, sizeof(error)));
  REQUIRE(m.time_s == Approx(12.5));
  REQUIRE(dev(m, "s1")->on == false);
  el_model_free(&m);
}

TEST_CASE("State: broken JSON or a wrong format is refused", "[state]") {
  ElModel m = load_demo();
  char error[160] = {0};
  REQUIRE_FALSE(el_state_load_json(&m, "{not json", error, sizeof(error)));
  REQUIRE(error[0] != '\0');
  REQUIRE_FALSE(el_state_load_json(&m, "{\"format\":\"other\",\"devices\":[]}", error, sizeof(error)));
  el_model_free(&m);
}

TEST_CASE("State: file round trip", "[state]") {
  ElModel m = load_demo();
  REQUIRE(el_model_step(&m, 0.01));
  const char path[] = "state_roundtrip_test.json";
  REQUIRE(el_state_save_file(&m, path));
  ElModel fresh = load_demo();
  char error[160] = {0};
  REQUIRE(el_state_load_file(&fresh, path, error, sizeof(error)));
  REQUIRE(fresh.time_s == Approx(m.time_s).margin(1e-6));
  std::remove(path);
  el_model_free(&m);
  el_model_free(&fresh);
}
