#include <catch2/catch_all.hpp>

#include "sensor_sim.h"

namespace {

// Decodes a SENSOR_DATA frame the way the ECU does: lux little endian, bit 0 of
// data[2] = SensorOk.
uint16_t frame_lux(const CanFrame& frame) {
  return (uint16_t)((uint16_t)frame.data[0] | ((uint16_t)frame.data[1] << 8));
}

bool frame_ok(const CanFrame& frame) { return (frame.data[2] & 0x01u) != 0; }

}  // namespace

TEST_CASE("Sensor announces its initial state immediately", "[sensor_sim]") {
  SensorSim sensor;
  sensor_sim_init(&sensor, 300, 500);
  CanFrame out;
  REQUIRE(sensor_sim_step(&sensor, 0, &out));
  CHECK(out.id == SENSOR_SIM_ID_SENSOR_DATA);
  CHECK(out.dlc == 3);
  CHECK(frame_lux(out) == 500);
  CHECK(frame_ok(out));
}

TEST_CASE("Sensor sends cyclically and stays quiet in between", "[sensor_sim]") {
  SensorSim sensor;
  sensor_sim_init(&sensor, 100, 10);
  CanFrame out;
  REQUIRE(sensor_sim_step(&sensor, 0, &out));   /* initial dirty */
  CHECK_FALSE(sensor_sim_step(&sensor, 50, &out));
  CHECK_FALSE(sensor_sim_step(&sensor, 99, &out));
  REQUIRE(sensor_sim_step(&sensor, 100, &out)); /* period reached */
  CHECK(frame_lux(out) == 10);
  CHECK_FALSE(sensor_sim_step(&sensor, 150, &out));
}

TEST_CASE("Sensor publishes changed values at once", "[sensor_sim]") {
  SensorSim sensor;
  sensor_sim_init(&sensor, 1000, 500);
  CanFrame out;
  REQUIRE(sensor_sim_step(&sensor, 0, &out));
  sensor_sim_set_lux(&sensor, 1200); /* 1200 = 0x04B0 */
  REQUIRE(sensor_sim_step(&sensor, 10, &out));
  CHECK(frame_lux(out) == 1200);
  CHECK(out.data[0] == 0xB0);
  CHECK(out.data[1] == 0x04);
  /* Same value again: nothing to send. */
  sensor_sim_set_lux(&sensor, 1200);
  CHECK_FALSE(sensor_sim_step(&sensor, 20, &out));
}

TEST_CASE("Dusk ramp descends linearly to the target", "[sensor_sim]") {
  SensorSim sensor;
  sensor_sim_init(&sensor, 1000, 800);
  CanFrame out;
  REQUIRE(sensor_sim_step(&sensor, 0, &out));
  sensor_sim_dusk(&sensor, 0, 0, 1000);
  REQUIRE(sensor_sim_step(&sensor, 250, &out));
  CHECK(frame_lux(out) == 600);
  REQUIRE(sensor_sim_step(&sensor, 500, &out));
  CHECK(frame_lux(out) == 400);
  REQUIRE(sensor_sim_step(&sensor, 1000, &out));
  CHECK(frame_lux(out) == 0);
  /* Ramp finished: no further changes. */
  CHECK_FALSE(sensor_sim_step(&sensor, 1010, &out));
}

TEST_CASE("Setting the lux directly cancels a running ramp", "[sensor_sim]") {
  SensorSim sensor;
  sensor_sim_init(&sensor, 1000, 800);
  CanFrame out;
  REQUIRE(sensor_sim_step(&sensor, 0, &out));
  sensor_sim_dusk(&sensor, 0, 0, 1000);
  sensor_sim_set_lux(&sensor, 65535);
  REQUIRE(sensor_sim_step(&sensor, 10, &out));
  CHECK(frame_lux(out) == 65535);
  CHECK_FALSE(sensor_sim_step(&sensor, 20, &out)); /* the ramp must not resume */
}

TEST_CASE("Faulty sensor frames carry SensorOk = 0", "[sensor_sim]") {
  SensorSim sensor;
  sensor_sim_init(&sensor, 1000, 300);
  CanFrame out;
  REQUIRE(sensor_sim_step(&sensor, 0, &out));
  CHECK(frame_ok(out));
  sensor_sim_set_sensor_ok(&sensor, false);
  REQUIRE(sensor_sim_step(&sensor, 10, &out));
  CHECK_FALSE(frame_ok(out));
  CHECK(frame_lux(out) == 300);
  /* Unchanged flag: quiet. */
  CHECK_FALSE(sensor_sim_step(&sensor, 20, &out));
}
