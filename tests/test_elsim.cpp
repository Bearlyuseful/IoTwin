// Electrical simulation core: solver, installation model, protection, measurements, loader.

#include <catch2/catch_all.hpp>

#include <cmath>
#include <string>
#include <vector>

#include "el_circuit.h"
#include "el_install.h"
#include "elsim.h"

using Catch::Approx;

namespace {

// A small single-phase installation built in code:
//   supply -> [rcd] -> breaker -> cable -> load (with PE)
struct Installation {
  ElModel m{};
  explicit Installation(bool tt = false, bool with_rcd = true, double load_w = 2000.0) {
    el_model_init(&m);
    const int s = el_model_add_device(&m, "supply", EL_SUPPLY);
    if (tt) {
      m.devices[s].earthing = EL_TT;
      m.devices[s].earth_electrode_ohm = 30.0;
    }
    if (with_rcd) {
      el_model_add_device(&m, "rcd", EL_RCD);
    }
    el_model_add_device(&m, "f1", EL_BREAKER);
    const int l = el_model_add_device(&m, "load", EL_LOAD);
    m.devices[l].rated_power_w = load_w;
    el_model_add_cable(&m, "w1", "NYM-J 3x2.5", 2.5, 15.0);
    if (with_rcd) {
      REQUIRE(el_model_connect(&m, "a", "supply:L1", "rcd:L_in", "L", nullptr) >= 0);
      REQUIRE(el_model_connect(&m, "b", "supply:N", "rcd:N_in", "N", nullptr) >= 0);
      REQUIRE(el_model_connect(&m, "c", "rcd:L_out", "f1:in", "L", nullptr) >= 0);
      REQUIRE(el_model_connect(&m, "n", "rcd:N_out", "load:N", "N", "w1") >= 0);
    } else {
      REQUIRE(el_model_connect(&m, "c", "supply:L1", "f1:in", "L", nullptr) >= 0);
      REQUIRE(el_model_connect(&m, "n", "supply:N", "load:N", "N", "w1") >= 0);
    }
    REQUIRE(el_model_connect(&m, "l", "f1:out", "load:L", "L", "w1") >= 0);
    REQUIRE(el_model_connect(&m, "pe", "supply:PE", "load:PE", "PE", "w1") >= 0);
  }
  ~Installation() { el_model_free(&m); }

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
  double volts(const char* a, const char* b) {
    ElPhasor u;
    REQUIRE(el_model_measure_voltage(&m, a, b, &u));
    return el_abs(u);
  }
};

}  // namespace

TEST_CASE("Circuit solver: divider, current source and three-phase star", "[elsim]") {
  ElCircuit c;
  el_circuit_init(&c, 3);
  el_circuit_add_voltage_source(&c, 1, 0, el_phasor(10, 0));
  el_circuit_add_impedance(&c, 1, 2, el_phasor(3, 0));
  const int r2 = el_circuit_add_impedance(&c, 2, 0, el_phasor(2, 0));
  REQUIRE(el_circuit_solve(&c, 0.0));
  CHECK(el_real(el_circuit_voltage(&c, 2)) == Approx(4.0));
  CHECK(el_real(el_circuit_current(&c, r2)) == Approx(2.0));
  el_circuit_free(&c);

  // 1 A into node 1 through 5 Ohm to earth: 5 V
  el_circuit_init(&c, 2);
  el_circuit_add_impedance(&c, 1, 0, el_phasor(5, 0));
  el_circuit_add_current_source(&c, 0, 1, el_phasor(1, 0));
  REQUIRE(el_circuit_solve(&c, 0.0));
  CHECK(el_real(el_circuit_voltage(&c, 1)) == Approx(5.0));
  el_circuit_free(&c);

  // Symmetric three-phase load in star: no current in the neutral.
  el_circuit_init(&c, 5);  // 1..3 phases, 4 load star point
  for (int p = 0; p < 3; p++) {
    el_circuit_add_voltage_source(&c, 1 + p, 0, el_polar(230, -120.0 * p));
    el_circuit_add_impedance(&c, 1 + p, 4, el_phasor(23, 0));
  }
  const int neutral = el_circuit_add_impedance(&c, 4, 0, el_phasor(0.1, 0));
  REQUIRE(el_circuit_solve(&c, 0.0));
  CHECK(el_abs(el_circuit_current(&c, neutral)) < 1e-6);
  CHECK(el_abs(el_sub(el_circuit_voltage(&c, 1), el_circuit_voltage(&c, 2))) == Approx(398.4).margin(0.1));  // 400 V
  el_circuit_free(&c);
}

TEST_CASE("Installation: a load is supplied, current and power follow Ohm's law", "[elsim]") {
  Installation i;
  i.run(0.1);
  const ElDevice& load = i.dev("load");
  // 26.45 Ohm load + 0.35 Ohm source + 2 x 0.107 Ohm cable + contacts
  CHECK(load.current_a == Approx(230.0 / 27.03).epsilon(0.005));
  CHECK(load.power_w == Approx(load.current_a * load.current_a * 26.45).epsilon(0.001));
  CHECK(el_device_powered(&load));
  CHECK(i.dev("f1").current_a == Approx(load.current_a).epsilon(0.001));
  CHECK(i.dev("rcd").residual_a < 1e-6);
  CHECK(i.volts("load:L", "load:N") < 230.0);
  CHECK(i.volts("load:L", "load:N") > 220.0);
  CHECK(i.events().empty());
}

TEST_CASE("Installation: short circuit trips the breaker magnetically, not the RCD", "[elsim]") {
  Installation i;
  i.run(0.05);
  REQUIRE(el_model_add_fault(&i.m, "load:L", "load:N", 0.0, "short circuit") >= 0);
  i.run(0.01);
  CHECK(i.dev("f1").tripped);
  CHECK_FALSE(i.dev("rcd").tripped);
  CHECK_FALSE(el_device_powered(&i.dev("load")));
  const auto events = i.events();
  REQUIRE(events.size() == 1);
  CHECK(events[0].rfind("f1 tripped (short circuit", 0) == 0);

  el_model_clear_faults(&i.m);
  CHECK(el_model_reset(&i.m, "f1"));
  i.run(0.05);
  CHECK(el_device_powered(&i.dev("load")));
}

TEST_CASE("Installation: overload trips thermally after seconds", "[elsim]") {
  Installation i(false, true, 12000.0);  // ~46 A = 2.9 x In on a 16 A breaker
  i.run(5.0, 0.1);                       // cold trip time is ~10 s at 2.9 x In
  CHECK_FALSE(i.dev("f1").tripped);
  i.run(20.0, 0.1);
  CHECK(i.dev("f1").tripped);
  const auto events = i.events();
  REQUIRE_FALSE(events.empty());
  CHECK(events[0].find("overload") != std::string::npos);
}

TEST_CASE("Breaker: IEC 60898-1 trip curve (1.13 / 1.45 / 2.55 x In)", "[elsim]") {
  // The load power is chosen so the cold current (including the drop over Ze
  // and the cable) hits the calibration point exactly.
  SECTION("no trip at 1.13 x In within one hour") {
    Installation i(false, true, 4353.0);  // 18.08 A = 1.13 x 16 A
    i.run(0.1, 0.01);
    CHECK(i.dev("f1").current_a == Approx(18.08).epsilon(0.01));
    i.run(3600.0, 5.0);
    CHECK_FALSE(i.dev("f1").tripped);
    CHECK(i.dev("f1").heat < 0.2);  // the curve needs ~30000 s at 1.13 x In
  }
  SECTION("trip at 1.45 x In within one hour") {
    Installation i(false, true, 5661.0);  // 23.20 A = 1.45 x 16 A
    i.run(3000.0, 5.0);
    CHECK_FALSE(i.dev("f1").tripped);
    i.run(1500.0, 5.0);  // trips at ~3900 s (warm cable slows it slightly)
    CHECK(i.dev("f1").tripped);
    const auto events = i.events();
    REQUIRE_FALSE(events.empty());
    CHECK(events.back().find("overload") != std::string::npos);
  }
  SECTION("trip at 2.55 x In within 60 s") {
    Installation i(false, true, 10439.0);  // 40.80 A = 2.55 x 16 A
    i.run(20.0, 0.1);                      // cold trip time is 29.7 s
    CHECK_FALSE(i.dev("f1").tripped);
    i.run(40.0, 0.1);
    CHECK(i.dev("f1").tripped);
  }
}

namespace {

// supply -> breaker -> load, L/N/PE through one cable: conductor-heating tests
struct HeatedCable {
  ElModel m{};
  HeatedCable(double load_w, double breaker_a) {
    el_model_init(&m);
    el_model_add_device(&m, "supply", EL_SUPPLY);
    const int f1 = el_model_add_device(&m, "f1", EL_BREAKER);
    m.devices[f1].rated_current_a = breaker_a;
    const int load = el_model_add_device(&m, "load", EL_LOAD);
    m.devices[load].rated_power_w = load_w;
    el_model_add_cable(&m, "w1", "NYM-J 3x2.5", 2.5, 15.0);
    el_model_connect(&m, "c", "supply:L1", "f1:in", "L", nullptr);
    el_model_connect(&m, "l", "f1:out", "load:L", "L", "w1");
    el_model_connect(&m, "n", "supply:N", "load:N", "N", "w1");
    el_model_connect(&m, "pe", "supply:PE", "load:PE", "PE", "w1");
  }
  ~HeatedCable() { el_model_free(&m); }
  const ElDevice& dev(const char* id) { return m.devices[el_model_find_device(&m, id)]; }
  void run(double seconds, double dt) {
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

const double kR20 = 0.0178 * 15.0 / 2.5;  // 15 m of 2.5 mm2 at 20 C

}  // namespace

TEST_CASE("Conductor heating: I2R losses warm the cable, resistance rises, overheating is reported", "[elsim]") {
  HeatedCable h(6000.0, 32.0);  // ~24.5 A: an overload for 2.5 mm2, breaker stays closed
  const int l = el_model_find_connection(&h.m, "l");
  REQUIRE(l >= 0);
  CHECK(h.m.connections[l].resistance_ohm == Approx(kR20));  // cold: 20 C
  h.run(0.1, 0.01);
  const double i_cold = h.m.connections[l].current_a;
  CHECK(i_cold == Approx(24.5).margin(0.2));

  h.run(2000.0, 5.0);  // steady state: ~117 C (24 A on 2.5 mm2 is overloaded)
  const ElCable& w = h.m.cables[0];
  CHECK(w.temperature_c == Approx(116.6).margin(8.0));
  CHECK(w.overheated);
  // within the resistance update deadband (0.01 K) of the current temperature
  CHECK(h.m.connections[l].resistance_ohm ==
        Approx(kR20 * (1.0 + EL_COPPER_ALPHA * (w.temperature_c - EL_AMBIENT_C))).epsilon(1e-4));
  CHECK(h.m.connections[l].current_a < i_cold);  // hot cable: more loop resistance, less current
  bool seen = false;
  for (const std::string& e : h.events()) {
    seen = seen || e.find("cable overheating") != std::string::npos;
  }
  CHECK(seen);
}

TEST_CASE("Conductor heating: light load stays near ambient", "[elsim]") {
  HeatedCable h(300.0, 32.0);  // ~1.3 A
  h.run(600.0, 5.0);
  CHECK(h.m.cables[0].temperature_c < 25.0);
  CHECK_FALSE(h.m.cables[0].overheated);
  CHECK(h.events().empty());
}

TEST_CASE("Conductor heating: a short circuit overheats the cable in a fraction of a second", "[elsim]") {
  HeatedCable h(6000.0, 1000.0);  // 404 A through the fault, the breaker cannot react fast enough
  REQUIRE(el_model_add_fault(&h.m, "load:L", "load:N", 0.0, "short circuit") >= 0);
  h.run(0.5, 0.01);
  CHECK_FALSE(h.dev("f1").tripped);
  CHECK(h.m.cables[0].temperature_c > 100.0);  // adiabatic: ~155 C after 0.5 s
  CHECK(h.m.cables[0].overheated);
  bool seen = false;
  for (const std::string& e : h.events()) {
    seen = seen || e.find("cable overheating") != std::string::npos;
  }
  CHECK(seen);
}

TEST_CASE("Installation: insulation fault to PE trips the RCD", "[elsim]") {
  Installation i;
  i.run(0.05);
  REQUIRE(el_model_add_fault(&i.m, "load:L", "load:PE", 2000.0, "insulation fault") >= 0);
  i.run(0.01);
  CHECK(i.dev("rcd").tripped);  // about 115 mA residual current
  CHECK_FALSE(i.dev("f1").tripped);
  CHECK(i.events()[0].rfind("rcd tripped (residual current", 0) == 0);
  CHECK_FALSE(el_model_reset(&i.m, "load"));
  el_model_clear_faults(&i.m);
  CHECK(el_model_set_on(&i.m, "rcd", true));
  i.run(0.05);
  CHECK(el_device_powered(&i.dev("load")));
}

TEST_CASE("Installation: RCD test button", "[elsim]") {
  Installation i;
  i.run(0.05);
  CHECK(el_model_press_test(&i.m, "rcd"));
  i.run(0.01);
  CHECK(i.dev("rcd").tripped);
  CHECK(i.events()[0].find("test button") != std::string::npos);
  CHECK_FALSE(el_model_press_test(&i.m, "f1"));
}

TEST_CASE("Installation: in a TT system only the RCD clears an earth fault", "[elsim]") {
  {
    Installation no_rcd(true, false);
    no_rcd.run(0.05);
    REQUIRE(el_model_add_fault(&no_rcd.m, "load:L", "load:PE", 0.0, "earth fault") >= 0);
    no_rcd.run(1.0);
    // 230 V / (30 + 1 Ohm earth electrodes) = 7 A: far below 5 x 16 A, the breaker holds ...
    CHECK_FALSE(no_rcd.dev("f1").tripped);
    // ... and the enclosure of the load is at a deadly touch voltage.
    CHECK(no_rcd.volts("load:PE", "supply:N") > 150.0);
  }
  Installation with_rcd(true, true);
  with_rcd.run(0.05);
  REQUIRE(el_model_add_fault(&with_rcd.m, "load:L", "load:PE", 0.0, "earth fault") >= 0);
  with_rcd.run(0.01);
  CHECK(with_rcd.dev("rcd").tripped);
}

TEST_CASE("Installation: interrupted neutral makes N dangerous", "[elsim]") {
  Installation i;
  i.run(0.05);
  CHECK(el_model_set_connection_open(&i.m, "n", true));
  i.run(0.05);
  CHECK_FALSE(el_device_powered(&i.dev("load")));
  CHECK(i.volts("load:N", "load:PE") > 200.0);  // N takes the line potential through the load
  CHECK_FALSE(el_model_set_connection_open(&i.m, "missing", true));
}

TEST_CASE("Measurements: loop impedance and insulation resistance", "[elsim]") {
  Installation i;
  i.run(0.05);
  ElPhasor z;
  REQUIRE(el_model_measure_impedance(&i.m, "load:L", "load:PE", &z));
  // Ze 0.35 + L and PE conductors 2 x 0.107 + contacts, the load path in parallel lowers it slightly
  CHECK(el_abs(z) == Approx(0.567).epsilon(0.02));
  // The prospective fault current 230 V / Zs is far above 5 x 16 A: the breaker protects.
  CHECK(230.0 / el_abs(z) > 80.0);

  double ohm = 0;
  CHECK_FALSE(el_model_measure_insulation(&i.m, "load:L", "load:N", &ohm));  // live: tester refuses
  REQUIRE(el_model_set_on(&i.m, "f1", false));
  i.run(0.01);
  REQUIRE(el_model_measure_insulation(&i.m, "load:L", "load:N", &ohm));
  CHECK(ohm == Approx(26.45 + 0.21).epsilon(0.01));  // the load is still connected
  REQUIRE(el_model_set_on(&i.m, "load", false));     // switch the appliance off
  REQUIRE(el_model_measure_insulation(&i.m, "load:L", "load:N", &ohm));
  CHECK(ohm > 100e6);
}

TEST_CASE("Installation building rejects wrong references", "[elsim]") {
  ElModel m;
  el_model_init(&m);
  CHECK(el_model_add_device(&m, "s", EL_SUPPLY) == 0);
  CHECK(el_model_add_device(&m, "s", EL_LOAD) == -1);  // duplicate id
  CHECK(el_model_add_device(&m, "l", EL_LOAD) == 1);
  CHECK(el_model_connect(&m, nullptr, "s:L1", "l:L", "L", nullptr) == 0);
  CHECK(std::string(m.connections[0].id) == "c1");
  CHECK(el_model_connect(&m, nullptr, "s:L9", "l:L", "L", nullptr) == -1);
  CHECK(el_model_connect(&m, nullptr, "x:L1", "l:L", "L", nullptr) == -1);
  CHECK(el_model_connect(&m, nullptr, "s:N", "l:N", "N", "nocable") == -1);
  CHECK(el_model_connect(&m, nullptr, "l:L", "l:L", "L", nullptr) == -1);
  CHECK(el_model_terminal_node(&m, "l:PE") == m.devices[1].first_node + 2);
  CHECK(el_model_add_fault(&m, "l:L", "l:Q", 1.0, nullptr) == -1);
  CHECK_FALSE(el_model_plug(&m, "s", "l"));
  ElDeviceType type;
  CHECK(el_device_type_from_name("rcd", &type));
  CHECK(type == EL_RCD);
  CHECK_FALSE(el_device_type_from_name("toaster", &type));
  CHECK(std::string(el_terminal_name(EL_RCD, 2)) == "L_out");
  CHECK(el_device_type_from_name("motor", &type));
  CHECK(type == EL_MOTOR);
  CHECK(std::string(el_terminal_name(EL_MOTOR, 2)) == "L3");
  el_model_free(&m);
}

TEST_CASE("Reactive load: cos phi makes the current lag the voltage", "[elsim]") {
  ElModel m;
  el_model_init(&m);
  const int s = el_model_add_device(&m, "supply", EL_SUPPLY);
  const int l = el_model_add_device(&m, "load", EL_LOAD);
  m.devices[s].loop_impedance_ohm = 0.35; /* default */
  m.devices[l].rated_power_w = 2300.0;
  m.devices[l].power_factor = 0.8;
  REQUIRE(el_model_connect(&m, "l", "supply:L1", "load:L", "L", nullptr) >= 0);
  REQUIRE(el_model_connect(&m, "n", "supply:N", "load:N", "N", nullptr) >= 0);
  REQUIRE(el_model_connect(&m, "pe", "supply:PE", "load:PE", "PE", nullptr) >= 0);
  REQUIRE(el_model_step(&m, 0.01));

  ElDevice& dev = m.devices[l];
  // |Z| = V^2 cos(phi) / P = 18.4 Ohm; behind Ze = 0.35 Ohm: I = 230 / |0.35 + Z| = 12.31 A
  CHECK(dev.current_a == Approx(12.31).margin(0.05));
  CHECK(dev.power_w == Approx(2231).margin(6));    // I^2 R
  CHECK(dev.power_var == Approx(1673).margin(8));  // I^2 X, inductive = positive
  CHECK(dev.voltage_v_measured == Approx(226.5).margin(0.5));

  // The complex power S = U * conj(I) has the angle phi = acos(0.8) = 36.87 degrees.
  const ElPhasor u = el_sub(el_circuit_voltage(&m.circuit, el_model_terminal_node(&m, "load:L")),
                            el_circuit_voltage(&m.circuit, el_model_terminal_node(&m, "load:N")));
  const ElPhasor i = el_circuit_current(&m.circuit, dev.element[0]);
  const ElPhasor s_cplx = el_mul(u, el_conj(i));
  CHECK(el_angle_deg(s_cplx) == Approx(36.87).margin(0.1));
  CHECK(el_abs(s_cplx) == Approx(2789).margin(15));  // apparent power S = U I

  // Default cos phi = 1: purely resistive, no reactive power, I = 230 / (0.35 + 23) A.
  m.devices[l].power_factor = 1.0;
  REQUIRE(el_model_step(&m, 0.01));
  CHECK(dev.power_var == Approx(0.0).margin(0.01));
  CHECK(dev.current_a == Approx(230.0 / 23.35).margin(0.02));
  el_model_free(&m);
}

TEST_CASE("Three-phase motor: balanced star, 400 V line-to-line, cos phi 0.8", "[elsim]") {
  ElModel m;
  el_model_init(&m);
  const int s = el_model_add_device(&m, "supply", EL_SUPPLY);
  m.devices[s].voltage_v = 400.0 / sqrt(3.0); /* line-to-line voltage exactly 400 V */
  const int motor = el_model_add_device(&m, "motor", EL_MOTOR);
  m.devices[motor].rated_power_w = 3000.0;
  m.devices[motor].power_factor = 0.8; /* rated_voltage stays 400 V (line-to-line) */
  REQUIRE(el_model_connect(&m, "a", "supply:L1", "motor:L1", "L", nullptr) >= 0);
  REQUIRE(el_model_connect(&m, "b", "supply:L2", "motor:L2", "L", nullptr) >= 0);
  REQUIRE(el_model_connect(&m, "c", "supply:L3", "motor:L3", "L", nullptr) >= 0);
  REQUIRE(el_model_connect(&m, "p", "supply:PE", "motor:PE", "PE", nullptr) >= 0);
  REQUIRE(el_model_step(&m, 0.01));

  ElDevice& dev = m.devices[motor];
  // |Z| = Vll^2 cos(phi) / P = 42.67 Ohm per winding; I = 400/sqrt(3) / |0.175 + Z| = 5.39 A
  CHECK(dev.current_a == Approx(5.39).margin(0.02));
  CHECK(dev.power_w == Approx(2980).margin(10));   // 3 I^2 R
  CHECK(dev.power_var == Approx(2235).margin(10)); // 3 I^2 X
  CHECK(el_device_powered(&dev));

  // Balanced: all three line currents have the same magnitude and are 120 degrees apart.
  const ElPhasor i1 = el_circuit_current(&m.circuit, dev.element[0]);
  const ElPhasor i2 = el_circuit_current(&m.circuit, dev.element[1]);
  const ElPhasor i3 = el_circuit_current(&m.circuit, dev.element[2]);
  CHECK(el_abs(i2) == Approx(el_abs(i1)).epsilon(1e-9));
  CHECK(el_abs(i3) == Approx(el_abs(i1)).epsilon(1e-9));
  CHECK(el_angle_deg(i2) == Approx(el_angle_deg(i1) - 120.0).margin(1e-6));
  CHECK(el_angle_deg(i3) == Approx(el_angle_deg(i1) + 120.0).margin(1e-6));

  // Switch the motor off: no current, no power.
  REQUIRE(el_model_set_on(&m, "motor", false));
  REQUIRE(el_model_step(&m, 0.01));
  CHECK(dev.current_a == Approx(0.0).margin(1e-6));
  CHECK(dev.power_w == Approx(0.0).margin(1e-6));
  CHECK(dev.power_var == Approx(0.0).margin(1e-6));
  CHECK_FALSE(el_device_powered(&dev));
  el_model_free(&m);
}

TEST_CASE("Loader: the demo flat from data/ with components", "[elsim]") {
  ElModel m;
  el_model_init(&m);
  char error[256] = "";
  REQUIRE(el_load_installation(&m, IOTWIN_DATA_DIR "/installations/demo-flat.json", IOTWIN_DATA_DIR "/components",
                               error, sizeof(error)));
  INFO(error);
  for (int k = 0; k < 10; k++) {
    REQUIRE(el_model_step(&m, 0.01));
  }
  const ElDevice& f1 = m.devices[el_model_find_device(&m, "f1")];
  const ElDevice& lamp = m.devices[el_model_find_device(&m, "lamp")];
  const ElDevice& kettle = m.devices[el_model_find_device(&m, "kettle")];
  CHECK(f1.rated_current_a == 10.0);  // from generic.mcb-b10
  CHECK(lamp.rated_power_w == 60.0);
  CHECK(el_device_powered(&lamp));
  CHECK(lamp.power_w == Approx(59).margin(1.5));
  CHECK(kettle.power_w == Approx(1915).margin(25));
  CHECK(m.devices[el_model_find_device(&m, "rcd")].residual_rated_a == Approx(0.03));
  // The three-phase ventilation motor from the component database.
  const ElDevice& motor = m.devices[el_model_find_device(&m, "m1")];
  CHECK(motor.type == EL_MOTOR);
  CHECK(motor.rated_power_w == 750.0);
  CHECK(motor.voltage_v == Approx(400.0));
  CHECK(motor.power_factor == Approx(0.8));
  CHECK(motor.power_w == Approx(743).margin(15));  // ~398 V line-to-line behind the cable
  CHECK(motor.current_a > 1.0);
  CHECK(motor.current_a < 1.6);
  CHECK(el_device_powered(&motor));
  el_model_free(&m);

  el_model_init(&m);
  CHECK_FALSE(el_load_installation_text(&m, R"({"id": "x", "devices": [{"id": "a", "type": "toaster"}]})",
                                        nullptr, error, sizeof(error)));
  CHECK(std::string(error).find("unknown type 'toaster'") != std::string::npos);
  el_model_free(&m);
  el_model_init(&m);
  CHECK_FALSE(el_load_installation_text(&m, R"({"id": "x", "devices": [{"id": "a", "type": "breaker",
      "component": "nope"}]})", IOTWIN_DATA_DIR "/components", error, sizeof(error)));
  CHECK(std::string(error).find("component 'nope' not found") != std::string::npos);
  el_model_free(&m);
}

TEST_CASE("Fault elements keep their slots: adding or removing a fault does not shift device elements", "[elsim]") {
  ElModel m{};
  el_model_init(&m);
  char error[160] = {0};
  REQUIRE(el_load_installation(&m, IOTWIN_DATA_DIR "/installations/demo-flat.json", IOTWIN_DATA_DIR "/components",
                               error, sizeof(error)));
  REQUIRE(el_model_step(&m, 0.01));
  const int lamp_before = m.devices[el_model_find_device(&m, "lamp")].element[0];
  const int conn_before = m.connections[0].element;
  REQUIRE(el_model_add_fault(&m, "kettle:L", "kettle:N", 0.01, "short") >= 0);
  REQUIRE(el_model_step(&m, 0.01));
  REQUIRE(m.devices[el_model_find_device(&m, "lamp")].element[0] == lamp_before);
  REQUIRE(m.connections[0].element == conn_before);
  el_model_clear_faults(&m);
  REQUIRE(el_model_step(&m, 0.01));
  REQUIRE(m.devices[el_model_find_device(&m, "lamp")].element[0] == lamp_before);
  REQUIRE(m.connections[0].element == conn_before);
  el_model_free(&m);
}

TEST_CASE("Incremental step: direct field writes are seen, unchanged networks keep their solution", "[elsim]") {
  Installation in(false, false, 2000.0); // no RCD, 2 kW load
  REQUIRE(el_model_step(&in.m, 0.01));
  const int load = el_model_find_device(&in.m, "load");
  const double i_before = in.m.devices[load].current_a;
  REQUIRE(i_before > 0);
  // A direct write without el_model_touch must still trigger a rebuild.
  in.m.devices[load].rated_power_w = 4000.0;
  REQUIRE(el_model_step(&in.m, 0.01));
  // Not exactly 2x: the cable drop grows with the current.
  REQUIRE(in.m.devices[load].current_a == Approx(i_before * 2.0).margin(i_before * 0.06));
  // Steps without any change keep the stored solution stable and are skipped.
  const double i_stable = in.m.devices[load].current_a;
  const unsigned skipped_before = in.m.solves_skipped;
  for (int k = 0; k < 5; k++) {
    REQUIRE(el_model_step(&in.m, 0.01));
  }
  REQUIRE(in.m.devices[load].current_a == Approx(i_stable).margin(i_stable * 1e-6));
  // At least one of the five was skipped; the heating deadband may force a
  // rebuild when a warm cable's resistance moves past 0.01 K.
  REQUIRE(in.m.solves_skipped > skipped_before);
}


TEST_CASE("Incremental removal: devices, connections and cables leave the network without disturbing the rest", "[elsim]") {
  Installation in(false, false, 2000.0); // no RCD, 2 kW load
  REQUIRE(el_model_step(&in.m, 0.01));
  REQUIRE(in.m.device_count == 3);      // supply, f1, load
  REQUIRE(in.m.connection_count == 4);  // c, n, l, pe

  // A cable in use cannot be removed; once its connections are gone it can.
  REQUIRE_FALSE(el_model_remove_cable(&in.m, "w1"));
  REQUIRE(el_model_remove_connection(&in.m, "n"));
  REQUIRE(el_model_remove_connection(&in.m, "l"));
  REQUIRE(el_model_remove_connection(&in.m, "pe"));
  REQUIRE(el_model_remove_cable(&in.m, "w1"));

  // Removing the load leaves the breaker and the supply with their slots and
  // states; the network stays solvable.
  REQUIRE(el_model_remove_device(&in.m, "load"));
  REQUIRE(in.m.device_count == 2);
  REQUIRE(in.m.connection_count == 1); // only "c" remains
  REQUIRE(el_model_find_device(&in.m, "f1") >= 0);
  REQUIRE_FALSE(el_model_remove_device(&in.m, "load")); // already gone
  REQUIRE(el_model_step(&in.m, 0.01));

  // plugged_into is a device index and follows a removal.
  const int s1 = el_model_add_device(&in.m, "s1", EL_SOCKET);
  const int s2 = el_model_add_device(&in.m, "s2", EL_SOCKET);
  const int l2 = el_model_add_device(&in.m, "l2", EL_LOAD);
  REQUIRE(el_model_plug(&in.m, "l2", "s2"));
  REQUIRE(in.m.devices[l2].plugged_into == s2);
  REQUIRE(el_model_remove_device(&in.m, "s1"));
  REQUIRE(in.m.devices[l2].plugged_into == s2 - 1);
}
