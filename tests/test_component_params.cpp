// Power model parameters from the component database (E3): can_sim loads the
// lamp, fuse, smart switch and fan parameters from data/components instead of
// the built-in defaults of libs/power.

#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <process.h>
#define IOTWIN_GETPID() ((unsigned)_getpid())
#else
#include <unistd.h>
#define IOTWIN_GETPID() ((unsigned)getpid())
#endif

#include <catch2/catch_all.hpp>

#include "component_params.h"
#include "power_path.h"

namespace {

std::filesystem::path scratch_dir() {
  // Unique per call: ctest may run several test cases of this binary in
  // parallel (-j), and a shared fixed directory would be wiped out from
  // under a running test case (race -> flaky failures).
  static std::atomic<unsigned> counter{0};
  const auto dir = std::filesystem::temp_directory_path() /
                   ("iotwin_component_params_test_" + std::to_string(IOTWIN_GETPID()) + "_" +
                    std::to_string(counter.fetch_add(1)));
  std::filesystem::create_directories(dir);
  return dir;
}

std::string write_component(const std::filesystem::path& dir, const std::string& name,
                            const std::string& json) {
  const auto path = dir / name;
  std::filesystem::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::trunc);
  file << json;
  return path.string();
}

constexpr const char* FAN_JSON = R"({
  "id": "generic.fan-12v",
  "parameters": {
    "rated_voltage": { "value": 12, "unit": "V", "source": "s", "verified": false },
    "rated_power": { "value": 18, "unit": "W", "source": "s", "verified": false },
    "winding_ohm": { "value": 1.68, "unit": "\u03a9", "source": "s", "verified": false },
    "running_current": { "value": 1.44, "unit": "A", "source": "s", "verified": false },
    "locked_rotor_current": { "value": 7.2, "unit": "A", "source": "s", "verified": false },
    "spin_up_time_s": { "value": 1.0, "unit": "s", "source": "s", "verified": false }
  },
  "sources": [ { "id": "s", "title": "test" } ]
})";

} // namespace

TEST_CASE("Component params: find file by id", "[component_params]") {
  const auto dir = scratch_dir();
  write_component(dir, "generic-fan-12v.json", FAN_JSON);
  write_component(dir / "protection", "generic-fuse-fan-40a2s.json", "{}");

  char path[COMPONENT_PATH_MAX];
  char err[256];
  CHECK(component_params_find_file(dir.string().c_str(), "generic.fan-12v", path, sizeof(path), err,
                                   sizeof(err)));
  CHECK(std::filesystem::path(path).filename() == "generic-fan-12v.json");

  /* Category subdirectory. */
  CHECK(component_params_find_file(dir.string().c_str(), "generic.fuse-fan-40a2s", path, sizeof(path), err,
                                   sizeof(err)));
  CHECK(std::filesystem::path(path).parent_path().filename() == "protection");

  /* Missing component. */
  CHECK_FALSE(component_params_find_file(dir.string().c_str(), "generic.nope", path, sizeof(path), err,
                                         sizeof(err)));
  CHECK(std::string(err).find("generic-nope.json") != std::string::npos);

  /* Invalid arguments. */
  CHECK_FALSE(component_params_find_file("", "generic.fan-12v", path, sizeof(path), err, sizeof(err)));
  CHECK_FALSE(component_params_find_file(dir.string().c_str(), "", path, sizeof(path), err, sizeof(err)));
}

TEST_CASE("Component params: fan motor parameters", "[component_params]") {
  const std::string file = write_component(scratch_dir(), "generic-fan-12v.json", FAN_JSON);
  PowerPath path;
  power_path_init_motor(&path);
  char err[256];
  REQUIRE(component_params_apply_fan(file.c_str(), &path, err, sizeof(err)));

  CHECK(path.motor.winding_ohm == Catch::Approx(1.68));
  CHECK(path.motor.mech_time_s == Catch::Approx(1.0));
  /* Back-EMF from the running current: 12.6 V - 1.44 A * 1.75 Ohm. */
  CHECK(path.motor.back_emf_v == Catch::Approx(10.08));
  CHECK(power_path_nominal_current(&path) == Catch::Approx(1.44));

  /* The model behaves like the built-in defaults: locked rotor current about
   * 7.2 A and the running current settles at 1.44 A. */
  PowerReading reading;
  power_path_step(&path, true, 1.0, 10, &reading);
  CHECK(reading.current_a > 6.0);
  CHECK(reading.current_a < 7.5);
  for (int i = 0; i < 400; i++) {
    power_path_step(&path, true, 1.0, 10, &reading);
  }
  CHECK(reading.speed_pu == Catch::Approx(1.0).margin(0.02));
  CHECK(reading.current_a == Catch::Approx(1.44).margin(0.05));
  CHECK_FALSE(reading.fuse_blown);
}

TEST_CASE("Component params: fan without running_current uses rated power", "[component_params]") {
  const std::string file = write_component(scratch_dir(), "fan.json", R"({
    "parameters": {
      "winding_ohm": { "value": 2.0, "unit": "\u03a9", "source": "s", "verified": false },
      "rated_power": { "value": 20, "unit": "W", "source": "s", "verified": false },
      "rated_voltage": { "value": 10, "unit": "V", "source": "s", "verified": false },
      "spin_up_time_s": { "value": 0.5, "unit": "s", "source": "s", "verified": false }
    },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  PowerPath path;
  power_path_init_motor(&path);
  char err[256];
  REQUIRE(component_params_apply_fan(file.c_str(), &path, err, sizeof(err)));
  /* running = 20 W / 10 V = 2 A; back-EMF = 12.6 - 2 * (2.0 + 0.05 + 0.02) = 8.46. */
  CHECK(path.motor.back_emf_v == Catch::Approx(8.46));
  CHECK(path.motor.mech_time_s == Catch::Approx(0.5));
}

TEST_CASE("Component params: fan rejects incomplete files", "[component_params]") {
  const auto dir = scratch_dir();
  PowerPath path;
  power_path_init_motor(&path);
  char err[256];

  const std::string no_winding = write_component(dir, "a.json", R"({
    "parameters": { "spin_up_time_s": { "value": 1.0, "unit": "s", "source": "s", "verified": false } },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  CHECK_FALSE(component_params_apply_fan(no_winding.c_str(), &path, err, sizeof(err)));
  CHECK(std::string(err).find("winding_ohm") != std::string::npos);

  const std::string no_current = write_component(dir, "b.json", R"({
    "parameters": {
      "winding_ohm": { "value": 1.68, "unit": "\u03a9", "source": "s", "verified": false },
      "spin_up_time_s": { "value": 1.0, "unit": "s", "source": "s", "verified": false }
    },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  CHECK_FALSE(component_params_apply_fan(no_current.c_str(), &path, err, sizeof(err)));
  CHECK(std::string(err).find("running") != std::string::npos);

  CHECK_FALSE(component_params_apply_fan((dir / "missing.json").string().c_str(), &path, err, sizeof(err)));
  CHECK_FALSE(component_params_apply_fan((dir / "no-parameters.json").string().c_str(), &path, err,
                                         sizeof(err)));
}

TEST_CASE("Component params: fuse parameters", "[component_params]") {
  const auto dir = scratch_dir();
  PowerPath path;
  power_path_init(&path);
  char err[256];

  const std::string full = write_component(dir, "fuse-full.json", R"({
    "parameters": {
      "rated_a": { "value": 5, "unit": "A", "source": "s", "verified": false },
      "melting_i2t": { "value": 80, "unit": "A\u00b2s", "source": "s", "verified": false },
      "cooling_i2t": { "value": 10, "unit": "A\u00b2s", "source": "s", "verified": false }
    },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  REQUIRE(component_params_apply_fuse(full.c_str(), &path, err, sizeof(err)));
  CHECK(path.fuse.rated_a == Catch::Approx(5.0));
  CHECK(path.fuse.melting_i2t == Catch::Approx(80.0));
  CHECK(path.fuse.cooling_i2t == Catch::Approx(10.0));

  /* Only melting_i2t: the other values keep their defaults. */
  const std::string melt_only = write_component(dir, "fuse-melt.json", R"({
    "parameters": { "melting_i2t": { "value": 40, "unit": "A\u00b2s", "source": "s", "verified": false } },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  path.fuse.rated_a = 7.0;
  REQUIRE(component_params_apply_fuse(melt_only.c_str(), &path, err, sizeof(err)));
  CHECK(path.fuse.melting_i2t == Catch::Approx(40.0));
  CHECK(path.fuse.rated_a == Catch::Approx(7.0));

  const std::string invalid = write_component(dir, "fuse-invalid.json", R"({
    "parameters": { "rated_a": { "value": 0, "unit": "A", "source": "s", "verified": false } },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  CHECK_FALSE(component_params_apply_fuse(invalid.c_str(), &path, err, sizeof(err)));
}

TEST_CASE("Component params: lamp parameters", "[component_params]") {
  const std::string file = write_component(scratch_dir(), "lamp.json", R"({
    "parameters": {
      "rated_power": { "value": 55, "unit": "W", "source": "s", "verified": false },
      "rated_voltage": { "value": 12, "unit": "V", "source": "s", "verified": false },
      "power_factor": { "value": 2, "unit": "1", "source": "s", "verified": false }
    },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  PowerPath path;
  power_path_init(&path);
  char err[256];
  REQUIRE(component_params_apply_lamp(file.c_str(), &path, err, sizeof(err)));
  CHECK(path.load.rated_power_w == Catch::Approx(55.0));
  CHECK(path.load.power_factor == Catch::Approx(2.0));
  CHECK(power_path_nominal_current(&path) == Catch::Approx(55.0 / 12.0));

  const std::string no_voltage = write_component(scratch_dir(), "lamp-nov.json", R"({
    "parameters": { "rated_power": { "value": 21, "unit": "W", "source": "s", "verified": false } },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  CHECK_FALSE(component_params_apply_lamp(no_voltage.c_str(), &path, err, sizeof(err)));
  CHECK(std::string(err).find("rated_voltage") != std::string::npos);
}

TEST_CASE("Component params: smart switch parameters", "[component_params]") {
  const std::string file = write_component(scratch_dir(), "switch.json", R"({
    "parameters": {
      "current_limit_a": { "value": 20, "unit": "A", "source": "s", "verified": false },
      "restart_time": { "value": 0.25, "unit": "s", "source": "s", "verified": false }
    },
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  PowerPath path;
  power_path_init(&path);
  char err[256];
  REQUIRE(component_params_apply_switch(file.c_str(), &path, err, sizeof(err)));
  CHECK(path.output.current_limit_a == Catch::Approx(20.0));
  CHECK(path.output.restart_ms == 250u);

  const std::string empty = write_component(scratch_dir(), "switch-empty.json", R"({
    "parameters": {},
    "sources": [ { "id": "s", "title": "test" } ]
  })");
  CHECK_FALSE(component_params_apply_switch(empty.c_str(), &path, err, sizeof(err)));
}

TEST_CASE("Component params: the demo database feeds the built-in defaults", "[component_params]") {
  /* The real component files must reproduce the built-in demo model, so the
   * scenarios keep their timings when the parameters come from the database. */
#ifndef IOTWIN_DATA_DIR
#error "IOTWIN_DATA_DIR must be defined by the test build"
#else
  const std::string dir = std::string(IOTWIN_DATA_DIR) + "/components";

  PowerPath lamp;
  power_path_init(&lamp);
  char err[256];
  char file[COMPONENT_PATH_MAX];
  REQUIRE(component_params_find_file(dir.c_str(), IOTWIN_COMPONENT_LAMP, file, sizeof(file), err, sizeof(err)));
  REQUIRE(component_params_apply_lamp(file, &lamp, err, sizeof(err)));
  REQUIRE(component_params_find_file(dir.c_str(), IOTWIN_COMPONENT_LAMP_FUSE, file, sizeof(file), err,
                                     sizeof(err)));
  REQUIRE(component_params_apply_fuse(file, &lamp, err, sizeof(err)));
  REQUIRE(component_params_find_file(dir.c_str(), IOTWIN_COMPONENT_SWITCH, file, sizeof(file), err,
                                     sizeof(err)));
  REQUIRE(component_params_apply_switch(file, &lamp, err, sizeof(err)));

  PowerPath reference;
  power_path_init(&reference);
  CHECK(lamp.load.rated_power_w == reference.load.rated_power_w);
  CHECK(lamp.load.rated_voltage_v == reference.load.rated_voltage_v);
  CHECK(lamp.load.power_factor == reference.load.power_factor);
  CHECK(lamp.fuse.rated_a == reference.fuse.rated_a);
  CHECK(lamp.fuse.melting_i2t == reference.fuse.melting_i2t);
  CHECK(lamp.fuse.cooling_i2t == reference.fuse.cooling_i2t);
  CHECK(lamp.output.current_limit_a == reference.output.current_limit_a);
  CHECK(lamp.output.restart_ms == reference.output.restart_ms);

  PowerPath reference_motor;
  power_path_init_motor(&reference_motor);

  PowerPath fan;
  power_path_init_motor(&fan);
  REQUIRE(component_params_find_file(dir.c_str(), IOTWIN_COMPONENT_FAN, file, sizeof(file), err, sizeof(err)));
  REQUIRE(component_params_apply_fan(file, &fan, err, sizeof(err)));
  REQUIRE(component_params_find_file(dir.c_str(), IOTWIN_COMPONENT_FAN_FUSE, file, sizeof(file), err,
                                     sizeof(err)));
  REQUIRE(component_params_apply_fuse(file, &fan, err, sizeof(err)));

  CHECK(fan.motor.winding_ohm == Catch::Approx(reference_motor.motor.winding_ohm));
  CHECK(fan.motor.mech_time_s == Catch::Approx(reference_motor.motor.mech_time_s));
  CHECK(fan.motor.back_emf_v == Catch::Approx(reference_motor.motor.back_emf_v).margin(0.01));
  CHECK(fan.fuse.melting_i2t == reference.fuse.melting_i2t);
#endif
}
