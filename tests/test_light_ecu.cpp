#include <catch2/catch_all.hpp>

#include "light_ecu.h"

namespace {

CanFrame switch_frame(bool on) {
  CanFrame frame;
  const uint8_t data[1] = {static_cast<uint8_t>(on ? 1 : 0)};
  REQUIRE(can_frame_set(&frame, LIGHT_ECU_ID_SWITCH_STATE, false, data, 1));
  return frame;
}

// SENSOR_DATA: data[0..1] = lux little endian, data[2] bit 0 = SensorOk.
CanFrame sensor_frame(uint16_t lux, bool ok = true) {
  CanFrame frame;
  const uint8_t data[3] = {static_cast<uint8_t>(lux & 0xFFu), static_cast<uint8_t>(lux >> 8),
                           static_cast<uint8_t>(ok ? 0x01u : 0x00u)};
  REQUIRE(can_frame_set(&frame, LIGHT_ECU_ID_SENSOR_DATA, false, data, 3));
  return frame;
}

bool feed_sensor(LightEcu* ecu, uint16_t lux, bool ok = true) {
  const CanFrame frame = sensor_frame(lux, ok);
  return light_ecu_on_frame(ecu, &frame);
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

  // SENSOR_DATA (0x202) is accepted but must not change the lamp while the
  // ECU is in manual mode (the default).
  REQUIRE(feed_sensor(&ecu, 300));
  CHECK_FALSE(ecu.lamp_on);

  can_frame_set(&frame, LIGHT_ECU_ID_SWITCH_STATE, false, nullptr, 0);
  CHECK_FALSE(light_ecu_on_frame(&ecu, &frame));

  can_frame_set(&frame, LIGHT_ECU_ID_SWITCH_STATE, true, data, 1);
  CHECK_FALSE(light_ecu_on_frame(&ecu, &frame));

  CHECK_FALSE(ecu.lamp_on);
}

TEST_CASE("Light ECU auto mode follows the ambient light with hysteresis", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 0);
  CanFrame out;
  bool changed = false;
  REQUIRE(light_ecu_step(&ecu, 0, &out, &changed)); /* consume the initial dirty */

  // Dark: the lamp switches on and dims up (100 % at 0 lx).
  light_ecu_set_auto_mode(&ecu, true);
  REQUIRE(feed_sensor(&ecu, 10));
  REQUIRE(light_ecu_step(&ecu, 100, &out, &changed));
  CHECK(out.id == LIGHT_ECU_ID_LAMP_CMD);
  CHECK(out.data[0] == 1);
  CHECK(out.data[1] == 90);

  // Brighter but below the off threshold: stays on, brightness follows.
  REQUIRE(feed_sensor(&ecu, 40));
  REQUIRE(light_ecu_step(&ecu, 200, &out, &changed));
  CHECK(out.data[0] == 1);
  CHECK(out.data[1] == 60);

  // Above the off threshold: the lamp goes off.
  REQUIRE(feed_sensor(&ecu, 60));
  REQUIRE(light_ecu_step(&ecu, 300, &out, &changed));
  CHECK(out.data[0] == 0);

  // Between the thresholds (still above 30): stays off.
  REQUIRE(feed_sensor(&ecu, 40));
  REQUIRE_FALSE(light_ecu_step(&ecu, 400, &out, &changed));
  CHECK_FALSE(ecu.lamp_on);

  // Below the on threshold: back on.
  REQUIRE(feed_sensor(&ecu, 20));
  REQUIRE(light_ecu_step(&ecu, 500, &out, &changed));
  CHECK(out.data[0] == 1);
  CHECK(out.data[1] == 80);
}

TEST_CASE("Light ECU auto mode honours the hysteresis boundaries exactly", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 0);
  CanFrame out;
  bool changed = false;
  REQUIRE(light_ecu_step(&ecu, 0, &out, &changed)); /* consume the initial dirty */
  light_ecu_set_auto_mode(&ecu, true);

  // Exactly 30 lx: on requires lux < 30, so the lamp stays off.
  REQUIRE(feed_sensor(&ecu, 30));
  REQUIRE_FALSE(light_ecu_step(&ecu, 1, &out, &changed));
  CHECK_FALSE(ecu.lamp_on);

  // 29 lx: on.
  REQUIRE(feed_sensor(&ecu, 29));
  REQUIRE(light_ecu_step(&ecu, 10, &out, &changed));
  CHECK(ecu.lamp_on);

  // Exactly 50 lx: off requires lux > 50, so the lamp stays on (the brightness
  // still adapts to 50 % and is published).
  REQUIRE(feed_sensor(&ecu, 50));
  REQUIRE(light_ecu_step(&ecu, 20, &out, &changed));
  CHECK(ecu.lamp_on);
  CHECK(out.data[0] == 1);
  CHECK(out.data[1] == 50);
}

TEST_CASE("Light ECU auto level curve: 100 % dark, 20 % daylight", "[light_ecu]") {
  CHECK(light_ecu_auto_level(0) == 100);
  CHECK(light_ecu_auto_level(50) == 50);
  CHECK(light_ecu_auto_level(79) == 21);
  CHECK(light_ecu_auto_level(80) == 20);
  CHECK(light_ecu_auto_level(65535) == 20);
}

TEST_CASE("Light ECU manual commands leave the automatic mode", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 0);
  CanFrame out;
  bool changed = false;
  light_ecu_set_auto_mode(&ecu, true);
  REQUIRE(feed_sensor(&ecu, 10));
  REQUIRE(light_ecu_step(&ecu, 0, &out, &changed));
  REQUIRE(ecu.lamp_on);

  // The wall switch overrides the automatic mode ...
  const CanFrame off = switch_frame(false);
  REQUIRE(light_ecu_on_frame(&ecu, &off));
  CHECK_FALSE(ecu.auto_mode);

  // ... and SENSOR_DATA no longer controls the lamp.
  REQUIRE(feed_sensor(&ecu, 5));
  REQUIRE(light_ecu_step(&ecu, 100, &out, &changed));
  CHECK_FALSE(ecu.lamp_on);
}

TEST_CASE("Light ECU auto mode falls back on a faulty or missing sensor", "[light_ecu]") {
  LightEcu ecu;
  light_ecu_init(&ecu, 0);
  CanFrame out;
  bool changed = false;
  REQUIRE(light_ecu_step(&ecu, 0, &out, &changed)); /* consume the initial dirty */
  light_ecu_set_auto_mode(&ecu, true);

  // Faulty frame (SensorOk = 0): the sensor is invalid, the lamp untouched.
  REQUIRE(feed_sensor(&ecu, 5, false));
  REQUIRE_FALSE(light_ecu_step(&ecu, 1, &out, &changed));
  CHECK_FALSE(ecu.sensor_ok);
  CHECK_FALSE(ecu.lamp_on);

  // A valid frame recovers the sensor ...
  REQUIRE(feed_sensor(&ecu, 5));
  REQUIRE(light_ecu_step(&ecu, 10, &out, &changed));
  CHECK(ecu.lamp_on);

  // ... but after the timeout without further frames the mode falls back.
  ecu.lamp_on = false; /* simulate a manual off (struct write keeps auto_mode) */
  ecu.dirty = true;
  REQUIRE(light_ecu_step(&ecu, 10 + LIGHT_ECU_SENSOR_TIMEOUT_MS + 1, &out, &changed));
  CHECK_FALSE(ecu.sensor_ok);
  CHECK_FALSE(ecu.lamp_on); /* auto mode must not switch it back on */

  // New valid frames re-arm the mode.
  REQUIRE(feed_sensor(&ecu, 5));
  REQUIRE(light_ecu_step(&ecu, 20 + LIGHT_ECU_SENSOR_TIMEOUT_MS, &out, &changed));
  CHECK(ecu.sensor_ok);
  CHECK(ecu.lamp_on);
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
