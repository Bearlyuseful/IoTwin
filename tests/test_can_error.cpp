// Error confinement of the CAN controller (ISO 11898-1, PLAN item D).

#include <catch2/catch_all.hpp>

#include <string>

#include "can_error.h"

TEST_CASE("counters start error active", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 0);
  REQUIRE(c.tec == 0);
  REQUIRE(c.rec == 0);
  REQUIRE(c.recovery_ms == CAN_ERROR_BUSOFF_RECOVERY_MS_DEFAULT);
  REQUIRE(can_error_state(&c, 100) == CAN_ERROR_ACTIVE);
  REQUIRE_FALSE(can_error_is_bus_off(&c, 100));
}

TEST_CASE("a transmission error raises the TEC by 8", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 1000);
  can_error_tx_error(&c, 0);
  REQUIRE(c.tec == 8);
  can_error_tx_error(&c, 0);
  REQUIRE(c.tec == 16);
  can_error_tx_success(&c);
  REQUIRE(c.tec == 15);
  can_error_tx_success(&c);
  can_error_tx_success(&c);
  REQUIRE(c.tec == 13);
}

TEST_CASE("a successful transmission never lowers the TEC below 0", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 1000);
  can_error_tx_success(&c);
  REQUIRE(c.tec == 0);
}

TEST_CASE("TEC 128 makes the node error passive", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 1000);
  for (int i = 0; i < 15; ++i) {
    can_error_tx_error(&c, 0);
  }
  REQUIRE(c.tec == 120);
  REQUIRE(can_error_state(&c, 0) == CAN_ERROR_ACTIVE);
  can_error_tx_error(&c, 0); // 128
  REQUIRE(can_error_state(&c, 0) == CAN_ERROR_PASSIVE);
  REQUIRE_FALSE(can_error_is_bus_off(&c, 0));
  // back to error active with 15 successes
  for (int i = 0; i < 15; ++i) {
    can_error_tx_success(&c);
  }
  REQUIRE(can_error_state(&c, 0) == CAN_ERROR_ACTIVE);
}

TEST_CASE("reception errors raise the REC and can make the node passive", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 1000);
  for (int i = 0; i < 16; ++i) {
    can_error_rx_error(&c); // 128
  }
  REQUIRE(c.rec == 128);
  REQUIRE(can_error_state(&c, 0) == CAN_ERROR_PASSIVE);
  for (int i = 0; i < 16; ++i) {
    can_error_rx_error(&c);
  }
  REQUIRE(c.rec == 255); // saturates
  for (int i = 0; i < 128; ++i) {
    can_error_rx_success(&c);
  }
  REQUIRE(c.rec == 127);
  REQUIRE(can_error_state(&c, 0) == CAN_ERROR_ACTIVE);
}

TEST_CASE("TEC 256 is bus-off and recovers after the recovery time", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 1000);
  for (int i = 0; i < 31; ++i) {
    can_error_tx_error(&c, 0);
  }
  REQUIRE(c.tec == 248);
  REQUIRE(can_error_state(&c, 0) == CAN_ERROR_PASSIVE);
  can_error_tx_error(&c, 500); // 256 -> bus-off at t = 500
  REQUIRE(c.tec == 256);
  REQUIRE(can_error_state(&c, 500) == CAN_ERROR_BUS_OFF);
  REQUIRE(can_error_is_bus_off(&c, 500));
  REQUIRE(can_error_is_bus_off(&c, 1499));
  REQUIRE(can_error_state(&c, 1499) == CAN_ERROR_BUS_OFF);
  // recovery at 1500: TEC 0, REC kept
  can_error_rx_error(&c);
  REQUIRE(can_error_state(&c, 1500) == CAN_ERROR_ACTIVE);
  REQUIRE(c.tec == 0);
  REQUIRE(c.rec == 8);
  REQUIRE_FALSE(can_error_is_bus_off(&c, 1500));
}

TEST_CASE("further transmit errors while bus-off do not extend the deadline", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 1000);
  can_error_force_bus_off(&c, 100);
  for (int i = 0; i < 5; ++i) {
    can_error_tx_error(&c, 200 + i);
  }
  REQUIRE(c.tec == 256);
  REQUIRE(c.busoff_until_ms == 1100); // deadline from the first bus-off, unchanged
  REQUIRE(can_error_state(&c, 1099) == CAN_ERROR_BUS_OFF);
  REQUIRE(can_error_state(&c, 1100) == CAN_ERROR_ACTIVE);
}

TEST_CASE("forced bus-off and forced recovery", "[can_error]") {
  CanErrorCounters c;
  can_error_init(&c, 700);
  REQUIRE(can_error_force_bus_off(&c, 10) == CAN_ERROR_ACTIVE);
  REQUIRE(can_error_is_bus_off(&c, 10));
  REQUIRE(can_error_state(&c, 709) == CAN_ERROR_BUS_OFF);
  REQUIRE(can_error_state(&c, 710) == CAN_ERROR_ACTIVE);
  // bench clears the fault: immediate recovery, even during bus-off
  can_error_force_bus_off(&c, 1000);
  can_error_force_recovery(&c);
  REQUIRE(c.tec == 0);
  REQUIRE(can_error_state(&c, 1000) == CAN_ERROR_ACTIVE);
}

TEST_CASE("state names", "[can_error]") {
  REQUIRE(std::string(can_error_state_name(CAN_ERROR_ACTIVE)) == "error-active");
  REQUIRE(std::string(can_error_state_name(CAN_ERROR_PASSIVE)) == "error-passive");
  REQUIRE(std::string(can_error_state_name(CAN_ERROR_BUS_OFF)) == "bus-off");
}
