#include <catch2/catch_all.hpp>

#include "light_ecu.h"

namespace {

CanFrame switch_frame(bool on) {
  CanFrame frame;
  const uint8_t data[1] = {static_cast<uint8_t>(on ? 1 : 0)};
  REQUIRE(can_frame_set(&frame, LIGHT_ECU_ID_SWITCH_STATE, false, data, 1));
  return frame;
}

}  // namespace

TEST_CASE("Light ECU announces its initial state immediately", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 500);
  CanFrame out;
  bool changed = false;
  REQUIRE(light_ecu_step(&ecu, 1000, &out, &changed));
  CHECK(changed);
  CHECK(out.id == LIGHT_ECU_ID_LAMP_CMD);
  CHECK(out.dlc == 2);
  CHECK(out.data[0] == 0);
  CHECK(out.data[1] == LIGHT_ECU_DEFAULT_LEVEL);
}

TEST_CASE("Light ECU sends LAMP_CMD cyclically", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 500);
  CanFrame out;
  bool changed = false;
  REQUIRE(light_ecu_step(&ecu, 1000, &out, &changed));
  CHECK_FALSE(light_ecu_step(&ecu, 1499, &out, &changed));
  REQUIRE(light_ecu_step(&ecu, 1500, &out, &changed));
  CHECK_FALSE(changed);
  CHECK(out.data[0] == 0);
}

TEST_CASE("Light ECU follows the wall switch", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 500);
  CanFrame out;
  bool changed = false;
  light_ecu_step(&ecu, 0, &out, &changed);

  CanFrame on = switch_frame(true);
  REQUIRE(light_ecu_on_frame(&ecu, &on));
  REQUIRE(light_ecu_step(&ecu, 10, &out, &changed));
  CHECK(changed);
  CHECK(out.data[0] == 1);

  CanFrame off = switch_frame(false);
  REQUIRE(light_ecu_on_frame(&ecu, &off));
  REQUIRE(light_ecu_step(&ecu, 20, &out, &changed));
  CHECK(out.data[0] == 0);
}

TEST_CASE("Light ECU ignores unrelated and malformed frames", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 500);
  CanFrame frame;
  const uint8_t data[1] = {1};

  // SENSOR_DATA (0x202) exists in the protocol; until the auto mode (E2)
  // lands the ECU must tolerate it without changing lamp state.
  const uint8_t sensor[3] = {0x2C, 0x01, 0x01};  // 300 lx, sensor ok
  REQUIRE(can_frame_set(&frame, LIGHT_ECU_ID_SENSOR_DATA, false, sensor, 3));
  CHECK_FALSE(light_ecu_on_frame(&ecu, &frame));
  CHECK_FALSE(ecu.lamp_on);

  can_frame_set(&frame, LIGHT_ECU_ID_SWITCH_STATE, false, nullptr, 0);
  CHECK_FALSE(light_ecu_on_frame(&ecu, &frame));

  can_frame_set(&frame, LIGHT_ECU_ID_SWITCH_STATE, true, data, 1);
  CHECK_FALSE(light_ecu_on_frame(&ecu, &frame));

  CHECK_FALSE(ecu.lamp_on);
}

TEST_CASE("Light ECU blinks and the switch stops blinking", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 0);
  light_ecu_set_blink(&ecu, 100);
  CanFrame out;
  bool changed = false;

  REQUIRE(light_ecu_step(&ecu, 1000, &out, &changed));  // initial state
  CHECK(out.data[0] == 0);
  CHECK_FALSE(light_ecu_step(&ecu, 1099, &out, &changed));
  REQUIRE(light_ecu_step(&ecu, 1100, &out, &changed));
  CHECK(out.data[0] == 1);
  REQUIRE(light_ecu_step(&ecu, 1200, &out, &changed));
  CHECK(out.data[0] == 0);

  CanFrame on = switch_frame(true);
  light_ecu_on_frame(&ecu, &on);
  REQUIRE(light_ecu_step(&ecu, 1210, &out, &changed));
  CHECK(out.data[0] == 1);
  CHECK_FALSE(light_ecu_step(&ecu, 1400, &out, &changed));  // no more toggling
  CHECK(ecu.lamp_on);
}

TEST_CASE("Light ECU resends on request", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 0);
  CanFrame out;
  REQUIRE(light_ecu_step(&ecu, 0, &out, nullptr));
  CHECK_FALSE(light_ecu_step(&ecu, 10, &out, nullptr));
  light_ecu_request_send(&ecu);
  CHECK(light_ecu_step(&ecu, 20, &out, nullptr));
}

TEST_CASE("Light ECU dims with DIMMER_CMD and reports the level in LAMP_CMD", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, LIGHT_ECU_DEFAULT_CYCLE_MS);
  CanFrame out;
  light_ecu_step(&ecu, 0, &out, nullptr);

  CanFrame dimmer;
  const uint8_t half = 50;
  REQUIRE(can_frame_set(&dimmer, LIGHT_ECU_ID_DIMMER_CMD, false, &half, 1));
  CHECK(light_ecu_on_frame(&ecu, &dimmer));
  CHECK(ecu.level == 50);
  REQUIRE(light_ecu_step(&ecu, 10, &out, nullptr));  // change is sent at once
  CHECK(out.data[0] == 0);
  CHECK(out.data[1] == 50);

  const uint8_t too_bright = 250;
  REQUIRE(can_frame_set(&dimmer, LIGHT_ECU_ID_DIMMER_CMD, false, &too_bright, 1));
  light_ecu_on_frame(&ecu, &dimmer);
  CHECK(ecu.level == 100);  // clamped
  REQUIRE(can_frame_set(&dimmer, LIGHT_ECU_ID_DIMMER_CMD, false, nullptr, 0));
  CHECK_FALSE(light_ecu_on_frame(&ecu, &dimmer));
}
