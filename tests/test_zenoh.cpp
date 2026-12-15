// IoTwin - smoke test for the Zenoh adapter (only built with IOTWIN_ZENOH=ON).

#include <catch2/catch_test_macros.hpp>

#include "zenoh_adapter.h"

TEST_CASE("zenoh adapter publishes without crashing", "[zenoh]")
{
	// Peer mode works without a router; the call must simply succeed.
	CHECK(el_zenoh_hello("p", "iotwin/tests/hello", "hi"));
	CHECK_FALSE(el_zenoh_hello(nullptr, "iotwin/tests/hello", "hi"));
}
