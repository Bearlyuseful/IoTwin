// Electrical model of a switched output: supply, fuse, smart switch, resistive
// load (E1) and inductive motor load with inrush current (E3).

#include <cmath>

#include <catch2/catch_all.hpp>

#include "power_path.h"

TEST_CASE("Power path: nominal lamp with PWM", "[power]") {
  PowerPath path;
  power_path_init(&path);
  PowerReading r;
  CHECK(power_path_nominal_current(&path) == Catch::Approx(1.75));

  power_path_step(&path, false, 1.0, 10, &r);
  CHECK(r.current_a == 0.0);
  CHECK(r.supply_v == Catch::Approx(12.6));

  power_path_step(&path, true, 1.0, 10, &r);
  const double on = 12.6 / (12.0 * 12.0 / 21.0 + 0.05 + 0.02);
  CHECK(r.current_a == Catch::Approx(on));
  CHECK(r.power_w == Catch::Approx(on * on * 12.0 * 12.0 / 21.0));
  CHECK(r.duty == 1.0);

  power_path_step(&path, true, 0.3, 10, &r);
  CHECK(r.current_a == Catch::Approx(0.3 * on));
  CHECK(r.power_w == Catch::Approx(0.3 * on * on * 12.0 * 12.0 / 21.0));
  power_path_step(&path, true, 7.0, 10, &r);  // clamped
  CHECK(r.duty == 1.0);
  CHECK(path.fuse.heat == 0.0);
}

TEST_CASE("Power path: short circuit trips the smart switch, the fuse survives", "[power]") {
  PowerPath path;
  power_path_init(&path);
  path.load.shorted = true;
  PowerReading r;
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.tripped);
  CHECK(r.current_a == 0.0);
  CHECK_FALSE(r.fuse_blown);
  for (int i = 0; i < 9; i++) {
    power_path_step(&path, true, 1.0, 10, &r);
    CHECK(r.tripped);
  }
  path.load.shorted = false;
  power_path_step(&path, true, 1.0, 10, &r);  // 100 ms: retry, now fine
  CHECK_FALSE(r.tripped);
  CHECK(r.current_a > 1.7);

  path.load.shorted = true;
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.tripped);
  power_path_step(&path, false, 1.0, 10, &r);  // switching off resets the protection
  CHECK_FALSE(r.tripped);
}

TEST_CASE("Power path: slow fuse under overload, cooling below the rating", "[power]") {
  PowerPath path;
  power_path_init(&path);
  path.load.power_factor = 3.0;
  PowerReading r;
  power_path_step(&path, true, 1.0, 1000, &r);
  const double excess = r.current_a * r.current_a - 9.0;
  CHECK(path.fuse.heat == Catch::Approx(excess));
  CHECK_FALSE(r.fuse_blown);
  power_path_step(&path, false, 1.0, 1000, &r);  // cools 5 A^2 s per second
  CHECK(path.fuse.heat == Catch::Approx(excess - 5.0));
  power_path_step(&path, true, 1.0, 1000, &r);
  power_path_step(&path, true, 1.0, 1000, &r);
  CHECK(r.fuse_blown);
  CHECK(r.current_a > 0.0);  // this step still conducted
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.current_a == 0.0);
  CHECK(r.fuse_blown);
  power_path_replace_fuse(&path);
  path.load.power_factor = 1.0;
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.current_a > 1.7);
}

TEST_CASE("Power path: open load and low supply", "[power]") {
  PowerPath path;
  power_path_init(&path);
  path.load.open = true;
  PowerReading r;
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.current_a == 0.0);
  CHECK_FALSE(r.tripped);
  path.load.open = false;
  path.supply.open_circuit_v = 9.8;
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.supply_v < 9.8);
  CHECK(r.current_a == Catch::Approx(9.8 / (12.0 * 12.0 / 21.0 + 0.07)));
}

// --- E3: inductive motor load (fan) with inrush current ---

TEST_CASE("Power path: motor starts with locked rotor current and settles at the running current", "[power][motor]") {
  PowerPath path;
  power_path_init_motor(&path);
  PowerReading r;
  const double locked = 12.6 / (1.68 + 0.07);  // 7.2 A
  const double running = (12.6 - 10.08) / (1.68 + 0.07);  // 1.44 A
  CHECK(power_path_nominal_current(&path) == Catch::Approx(running));

  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.current_a == Catch::Approx(locked));  // full inrush at standstill
  CHECK(r.speed_pu < 0.1);  // the rotor barely moved within the 10 ms step
  CHECK_FALSE(r.fuse_blown);
  CHECK_FALSE(r.tripped);  // 7.2 A stays below the 15 A limit

  // The inrush decays as the back-EMF grows; after 2 s the fan runs at nominal speed.
  for (int i = 0; i < 200; i++) {
    power_path_step(&path, true, 1.0, 10, &r);
  }
  CHECK(r.speed_pu == Catch::Approx(1.0).margin(0.02));
  CHECK(r.current_a == Catch::Approx(running).margin(0.05));
  CHECK(r.speed_pu > 0.9);
  // A normal start must not damage the 3 A slow fuse (40 A^2 s).
  CHECK_FALSE(r.fuse_blown);
  CHECK(path.fuse.heat < 20.0);
  CHECK(r.power_w > 0.0);
  CHECK(r.supply_v < 12.6);
}

TEST_CASE("Power path: stalled rotor keeps the locked rotor current and blows the fuse", "[power][motor]") {
  PowerPath path;
  power_path_init_motor(&path);
  path.motor.stalled = true;
  PowerReading r;
  const double locked = 12.6 / (1.68 + 0.07);

  power_path_step(&path, true, 1.0, 100, &r);
  CHECK(r.current_a == Catch::Approx(locked));
  CHECK(r.speed_pu == 0.0);
  CHECK_FALSE(r.tripped);

  // (I^2 - In^2) = 42.8 A^2/s excess -> the 40 A^2 s fuse blows after about 0.93 s.
  for (int i = 0; i < 8; i++) {
    power_path_step(&path, true, 1.0, 100, &r);  // t = 0.9 s, heat ~ 38.6 A^2 s
  }
  CHECK_FALSE(r.fuse_blown);
  power_path_step(&path, true, 1.0, 100, &r);  // t = 1.0 s, heat ~ 42.8 A^2 s
  CHECK(r.fuse_blown);
  CHECK(path.fuse.heat >= 40.0);

  // Replace the fuse and release the rotor: the fan starts again like new.
  power_path_replace_fuse(&path);
  CHECK(path.motor.speed_pu == 0.0);
  path.motor.stalled = false;
  for (int i = 0; i < 200; i++) {
    power_path_step(&path, true, 1.0, 10, &r);
  }
  CHECK_FALSE(r.fuse_blown);
  CHECK(r.speed_pu == Catch::Approx(1.0).margin(0.02));
  CHECK(r.current_a == Catch::Approx(1.44).margin(0.05));
}

TEST_CASE("Power path: motor at half duty reaches a lower equilibrium speed", "[power][motor]") {
  PowerPath path;
  power_path_init_motor(&path);
  PowerReading r;
  for (int i = 0; i < 400; i++) {
    power_path_step(&path, true, 0.5, 10, &r);
  }
  // Equilibrium: 1.44 s^2 + 5.76 s - 3.6 = 0 -> s ~ 0.55.
  CHECK(r.speed_pu == Catch::Approx(0.55).margin(0.03));
  CHECK(r.current_a == Catch::Approx(1.44 * 0.55 * 0.55).margin(0.05));
  CHECK(path.fuse.heat < 5.0);
  CHECK_FALSE(r.fuse_blown);
}

TEST_CASE("Power path: motor coasts down when the output switches off", "[power][motor]") {
  PowerPath path;
  power_path_init_motor(&path);
  PowerReading r;
  for (int i = 0; i < 200; i++) {
    power_path_step(&path, true, 1.0, 10, &r);
  }
  CHECK(r.speed_pu == Catch::Approx(1.0).margin(0.02));

  power_path_step(&path, false, 1.0, 100, &r);
  CHECK(r.current_a == 0.0);
  CHECK(r.speed_pu > 0.9);  // the rotor keeps spinning for a while

  // Restarting from a spinning rotor needs no full inrush: the back-EMF is
  // still there, so the current stays far below the locked rotor value.
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.current_a < 12.6 / (1.68 + 0.07) - 1.0);
  CHECK(r.current_a > 1.0);

  // Friction and windage bring the rotor to a standstill after a few seconds.
  for (int i = 0; i < 2000; i++) {
    power_path_step(&path, false, 1.0, 10, &r);
  }
  CHECK(r.speed_pu < 0.01);
}

TEST_CASE("Power path: motor faults short and open behave like on the resistive output", "[power][motor]") {
  PowerPath path;
  power_path_init_motor(&path);
  PowerReading r;

  path.load.shorted = true;
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.tripped);
  CHECK(r.current_a == 0.0);
  CHECK_FALSE(r.fuse_blown);

  path.load.shorted = false;
  path.load.open = true;
  power_path_step(&path, true, 1.0, 100, &r);  // waits out the 100 ms restart delay
  CHECK_FALSE(r.tripped);
  CHECK(r.current_a == 0.0);
  path.load.open = false;
}

TEST_CASE("Power path: motor integration is stable with large time steps", "[power][motor]") {
  PowerPath path;
  power_path_init_motor(&path);
  PowerReading r;
  power_path_step(&path, true, 1.0, 5000, &r);  // 5 s in one step
  CHECK(r.speed_pu <= 1.5);
  CHECK(r.speed_pu > 0.5);
  CHECK_FALSE(std::isnan(r.current_a));
  CHECK_FALSE(r.fuse_blown);  // the short inrush does not melt the fuse
  power_path_step(&path, true, 1.0, 10, &r);
  CHECK(r.current_a == Catch::Approx(1.44).margin(0.1));
}
