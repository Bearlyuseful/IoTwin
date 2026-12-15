// IoTwin - smoke test for the Zenoh adapter (only built with IOTWIN_ZENOH=ON).

#include <catch2/catch_test_macros.hpp>

#include "zenoh_adapter.h"

TEST_CASE("zenoh adapter publishes without crashing", "[zenoh]")
{
	// Peer mode works without a router; the call must simply succeed.
	CHECK(el_zenoh_hello("p", "iotwin/tests/hello", "hi"));
	CHECK_FALSE(el_zenoh_hello(nullptr, "iotwin/tests/hello", "hi"));
}

TEST_CASE("zenoh adapter pub guards", "[zenoh]")
{
	// One-shot put must succeed in peer mode; bad args and oversize are rejected.
	CHECK(el_zenoh_pub("iotwin/tests/pub", "hi", 2));
	CHECK_FALSE(el_zenoh_pub(nullptr, "hi", 2));
	CHECK(el_zenoh_pub("iotwin/tests/pub", nullptr, 0)); // len 0 mit NULL ist erlaubt
	const char big[4097] = {0};
	CHECK_FALSE(el_zenoh_pub("iotwin/tests/pub", big, sizeof(big)));
}
