// Integration tests: real TCP connections against an in-process bus server.

#include <catch2/catch_all.hpp>

#include <cstdio>

#include "bus_test_helpers.hpp"

using bus_test::RunningServer;
using bus_test::TestClient;

TEST_CASE("Bus server forwards a frame to all other nodes", "[bus][integration]") {
  RunningServer server;
  TestClient a(server.port());
  TestClient b(server.port());
  TestClient c(server.port());
  REQUIRE(server.wait_for_clients(3));

  a.send("123#DEADBEEF\n");

  REQUIRE(b.wait_lines(1));
  REQUIRE(c.wait_lines(1));
  CHECK(b.lines[0] == "123#DEADBEEF");
  CHECK(c.lines[0] == "123#DEADBEEF");
  CHECK_FALSE(a.wait_lines(1, 100));  // no echo to the sender
  CHECK(server.stats().frames_routed == 1);
}

TEST_CASE("Bus server normalises frames and drops invalid lines", "[bus][integration]") {
  RunningServer server;
  TestClient a(server.port());
  TestClient b(server.port());
  REQUIRE(server.wait_for_clients(2));

  a.send("hello world\n1ab#de.ad\r\n");

  REQUIRE(b.wait_lines(1));
  CHECK(b.lines[0] == "1AB#DEAD");
  CHECK_FALSE(b.wait_lines(2, 100));
  CHECK(server.stats().frames_rejected == 1);
  CHECK(server.stats().frames_routed == 1);
}

TEST_CASE("Bus server handles frames split across TCP segments", "[bus][integration]") {
  RunningServer server;
  TestClient a(server.port());
  TestClient b(server.port());
  REQUIRE(server.wait_for_clients(2));

  a.send("1F33");
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  a.send("4455#11\n200#01\n");

  REQUIRE(b.wait_lines(2));
  CHECK(b.lines[0] == "1F334455#11");
  CHECK(b.lines[1] == "200#01");
}

TEST_CASE("Bus server survives disconnecting nodes", "[bus][integration]") {
  RunningServer server;
  TestClient a(server.port());
  {
    TestClient leaving(server.port());
    REQUIRE(server.wait_for_clients(2));
  }
  REQUIRE(server.wait_for_clients(1));

  TestClient b(server.port());
  REQUIRE(server.wait_for_clients(2));
  a.send("100#01\n");
  REQUIRE(b.wait_lines(1));
  CHECK(b.lines[0] == "100#01");
  CHECK(server.stats().clients_accepted == 3);
}

TEST_CASE("Bus server echo mode returns frames to the sender", "[bus][integration]") {
  RunningServer server(/*echo=*/true);
  TestClient a(server.port());
  REQUIRE(server.wait_for_clients(1));
  a.send("7FF#00\n");
  REQUIRE(a.wait_lines(1));
  CHECK(a.lines[0] == "7FF#00");
}

// --- Control commands, test bench lines and fault injection -----------------

namespace {

// Sends a control command and returns the server's answer.
std::string command(TestClient& client, const std::string& text) {
  const size_t before = client.lines.size();
  client.send(text + "\n");
  REQUIRE(client.wait_lines(before + 1));
  return client.lines.back();
}

}  // namespace

TEST_CASE("Bus server answers control commands only to the sender", "[bus][integration]") {
  RunningServer server;
  TestClient a(server.port());
  TestClient b(server.port());
  REQUIRE(server.wait_for_clients(2));

  CHECK(command(a, "!name scenario") == "!ok");
  CHECK(command(a, "!status").rfind("!status nodes=2 routed=0 dropped=0", 0) == 0);
  CHECK(command(a, "!bogus").rfind("!error unknown command", 0) == 0);
  CHECK(command(a, "!fault drop 150").rfind("!error", 0) == 0);
  CHECK(command(a, "!fault delay x").rfind("!error", 0) == 0);
  CHECK_FALSE(b.wait_lines(1, 100));  // other nodes see none of it
  CHECK(server.stats().frames_rejected == 0);
}

TEST_CASE("Bus server forwards test bench lines to subscribed nodes only", "[bus][integration]") {
  RunningServer server;
  TestClient bench(server.port());
  TestClient ecu(server.port());
  TestClient other(server.port());
  REQUIRE(server.wait_for_clients(3));
  CHECK(command(ecu, "!testbench on") == "!ok");
  ecu.lines.clear();

  bench.send("@ecu fault short on\n");
  REQUIRE(ecu.wait_lines(1));
  CHECK(ecu.lines[0] == "@ecu fault short on");
  CHECK_FALSE(other.wait_lines(1, 100));
  CHECK(server.stats().frames_routed == 0);
}

TEST_CASE("Bus server drops frames: all, filtered by id, during silence", "[bus][integration]") {
  RunningServer server;
  TestClient a(server.port());
  TestClient b(server.port());
  REQUIRE(server.wait_for_clients(2));

  CHECK(command(a, "!fault drop 100 200") == "!ok");  // only id 0x200
  a.send("200#01\n100#01\n");
  REQUIRE(b.wait_lines(1));
  CHECK(b.lines[0] == "100#01");
  CHECK_FALSE(b.wait_lines(2, 100));
  CHECK(server.stats().frames_dropped == 1);

  CHECK(command(a, "!fault drop 100 100/700") == "!ok");  // 0x1xx
  a.send("1FF#01\n200#02\n");
  REQUIRE(b.wait_lines(2));
  CHECK(b.lines[1] == "200#02");

  CHECK(command(a, "!fault clear") == "!ok");
  CHECK(command(a, "!fault silence 300") == "!ok");
  a.send("300#03\n");
  CHECK_FALSE(b.wait_lines(3, 150));
  std::this_thread::sleep_for(std::chrono::milliseconds(250));
  a.send("300#04\n");
  REQUIRE(b.wait_lines(3));
  CHECK(b.lines[2] == "300#04");
}

TEST_CASE("Bus server drops a reproducible share of frames", "[bus][integration]") {
  auto run = [](int seed) {
    RunningServer server;
    TestClient a(server.port());
    TestClient b(server.port());
    REQUIRE(server.wait_for_clients(2));
    CHECK(command(a, "!fault seed " + std::to_string(seed)) == "!ok");
    CHECK(command(a, "!fault drop 30") == "!ok");
    for (int i = 0; i < 200; i++) {
      a.send("123#" + std::string(i % 2 ? "01" : "02") + "\n");
    }
    REQUIRE(server.wait_for_routed(200));
    b.wait_lines(200, 300);
    return b.lines.size();
  };
  const size_t first = run(7);
  CHECK(first > 100);  // about 140 of 200
  CHECK(first < 180);
  CHECK(run(7) == first);  // same seed, same losses
}

TEST_CASE("Bus server delays frames and keeps their order", "[bus][integration]") {
  RunningServer server;
  TestClient a(server.port());
  TestClient b(server.port());
  REQUIRE(server.wait_for_clients(2));

  CHECK(command(a, "!fault delay 200 50") == "!ok");
  const auto start = bus_test::Clock::now();
  a.send("101#01\n102#02\n103#03\n");
  CHECK_FALSE(b.wait_lines(1, 150));
  REQUIRE(b.wait_lines(3, 2000));
  const auto elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(bus_test::Clock::now() - start).count();
  CHECK(elapsed >= 190);
  CHECK(b.lines == std::vector<std::string>{"101#01", "102#02", "103#03"});
  CHECK(server.stats().frames_delayed == 3);

  // After "clear" frames still queued keep their place, new ones follow them.
  CHECK(command(a, "!fault clear") == "!ok");
  a.send("104#04\n");
  REQUIRE(b.wait_lines(4));
  CHECK(b.lines[3] == "104#04");
}

TEST_CASE("Bus server protects fast nodes from a slow reader (backpressure cap)", "[bus][integration]") {
  RunningServer server;
  TestClient sender(server.port());
  // Connects but never reads a single line. Windows loopback absorbs several
  // megabytes in kernel buffers even with a fixed 2 KB receive window
  // (measured ~2.6 MB), so the flood must run well past that to reach the
  // server's 64 KiB output buffer for this client.
  TestClient slow(server.port(), 2048);
  REQUIRE(server.wait_for_clients(2));

  // Flooding past the buffer capacity makes the server drop the oldest queued
  // frames instead of blocking the bus. 600k frames (~7.8 MB) is >3x the
  // worst-case observed OS absorption, so drops are guaranteed on Windows.
  constexpr int kMaxFrames = 600000;
  int frames = 0;
  uint64_t dropped = 0;
  char line[32];
  while (frames < kMaxFrames && dropped == 0) {
    for (int batch = 0; batch < 10000 && frames < kMaxFrames; batch++, frames++) {
      snprintf(line, sizeof(line), "123#%08X\n", frames);
      sender.send(line);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    dropped = server.stats().frames_backpressure_dropped;
  }
  REQUIRE(dropped > 0); // otherwise the flood never reached the cap - test invalid
  // Wait until the server has processed every frame; only then is the drop
  // counter final (the last batches may still have been queued when sampled).
  REQUIRE(server.wait_for_routed(frames, 15000));
  std::this_thread::sleep_for(std::chrono::milliseconds(100)); // let the last delivery settle
  dropped = server.stats().frames_backpressure_dropped;

  CHECK(server.stats().frames_routed == (uint64_t)frames);
  CHECK(dropped < (uint64_t)frames); // but not all of it

  // The bus stays responsive: a fresh client gets its control answer.
  TestClient ctrl(server.port()); // joined late, so it never saw the flood
  REQUIRE(server.wait_for_clients(3));
  ctrl.send("!status\n");
  REQUIRE(ctrl.wait_lines(1));
  CHECK(ctrl.lines[0].find("backpressure=") != std::string::npos);

  // What the slow client can receive is NOT simply frames [dropped..]:
  // frames written to the socket before the first ring overflow sit in the
  // kernel buffers and are still delivered, so the stream is
  // frames [0..k) ++ frames [d..frames) with k < d (prefix + suffix, k and
  // d platform dependent). The exact drop-oldest policy itself is covered
  // deterministically by the OutBuf unit tests (tests/test_outbuf.cpp);
  // this integration test verifies the end-to-end guarantees that hold on
  // every platform within a bounded read window:
  //   - delivery is ordered and lossless INSIDE the window: consecutive
  //     lines differ by exactly +1 (no reordering, duplicates or corruption)
  //   - the window stays within the flood bounds
  //   - where the platform drains fast enough (Windows), the full stream
  //     arrives and holds exactly frames - dropped lines, ending with the
  //     newest frame; a drop-newest bug would break both checks.
  const size_t window = 256;
  REQUIRE(slow.wait_lines(window, 10000));
  const size_t got = slow.lines.size();
  INFO("frames=" << frames << " dropped=" << dropped
       << " actual=" << slow.lines.size() << " routed=" << server.stats().frames_routed
       << " rejected=" << server.stats().frames_rejected);
  REQUIRE(got > 0);
  CHECK(got <= (uint64_t)frames - dropped); // window is bounded by what survives
  // Parse the frame numbers and require a contiguous, ordered run.
  unsigned start = 0;
  size_t broken = got;
  for (size_t i = 0; i < got; i++) {
    unsigned value = 0;
    REQUIRE(sscanf(slow.lines[i].c_str(), "123#%08X", &value) == 1);
    if (i == 0) {
      start = value;
    } else if (value != start + (unsigned)i) {
      broken = i;
    }
  }
  INFO("contiguous run from " << start << ", first break at index " << broken
       << " of " << got << " delivered lines");
  CHECK(broken == got); // every line continues the previous one by exactly +1

  // Full-drain check where the platform allows it: Windows loopback drains
  // the kernel buffers in seconds; Linux caps delivery to ~18 KB/s through
  // a 2 KB receive window (delayed ACKs), which would take minutes - there
  // the strong policy proof comes from the OutBuf unit tests instead.
  const size_t received = (size_t)frames - (size_t)dropped;
  if (slow.wait_lines(received, 15000)) {
    INFO("full drain completed within 15 s");
    CHECK(slow.lines.size() == received);
    snprintf(line, sizeof(line), "123#%08X", frames - 1);
    CHECK(slow.lines.back() == line); // the newest frame survives
  } else {
    INFO("full drain too slow on this platform - ordering verified in window, "
         "drop policy covered by [outbuf] unit tests");
  }
}

