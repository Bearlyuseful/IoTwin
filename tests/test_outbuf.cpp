// Unit tests for the per-client send buffer (drop-oldest backpressure).
// The ring is tested directly - no sockets involved - so the drop policy is
// verified deterministically on every platform, independent of how fast the
// kernel buffers and drains a slow reader (which the integration test in
// test_bus_server.cpp covers with bounded, platform-tolerant checks).
#include <catch2/catch_all.hpp>

#include <cstdio>
#include <cstring>
#include <string>

#include "outbuf.h"

namespace {

constexpr size_t kLineLen = 13; // "123#0000ABCD\n"
constexpr size_t kFit = BUS_CLIENT_OUTBUF_BYTES / kLineLen; // whole lines that fit

std::string line_at(unsigned n) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "123#%08X\n", n);
  return buf;
}

// Copy the queued bytes (ring-aware) into a string.
std::string snapshot(const OutBuf& out) {
  std::string s;
  s.reserve(out.count);
  for (size_t i = 0; i < out.count; i++) {
    s.push_back(out.buf[(out.head + i) % BUS_CLIENT_OUTBUF_BYTES]);
  }
  return s;
}

} // namespace

TEST_CASE("OutBuf queues lines and counts bytes", "[outbuf]") {
  OutBuf out;
  outbuf_init(&out);
  REQUIRE(outbuf_count(&out) == 0);
  REQUIRE(outbuf_drops(&out) == 0);

  outbuf_push(&out, "100#1\n", 6);
  outbuf_push(&out, "101#2\n", 6);
  REQUIRE(outbuf_count(&out) == 12);
  REQUIRE(outbuf_drops(&out) == 0);
  CHECK(snapshot(out) == "100#1\n101#2\n");
}

TEST_CASE("OutBuf drops the oldest line when full, keeping the newest", "[outbuf]") {
  OutBuf out;
  outbuf_init(&out);
  for (unsigned i = 0; i < kFit; i++) {
    outbuf_push(&out, line_at(i).c_str(), kLineLen);
  }
  REQUIRE(outbuf_count(&out) == kFit * kLineLen);
  REQUIRE(outbuf_drops(&out) == 0);

  // One line too much: exactly the oldest line must go.
  outbuf_push(&out, line_at(kFit).c_str(), kLineLen);
  REQUIRE(outbuf_drops(&out) == 1);
  std::string expected;
  expected.reserve(kFit * kLineLen);
  for (unsigned i = 1; i <= kFit; i++) {
    expected += line_at(i);
  }
  CHECK(snapshot(out) == expected);
}

TEST_CASE("OutBuf keeps exactly the newest whole lines after a flood", "[outbuf]") {
  OutBuf out;
  outbuf_init(&out);
  constexpr unsigned kTotal = 6000;
  for (unsigned i = 0; i < kTotal; i++) {
    outbuf_push(&out, line_at(i).c_str(), kLineLen);
  }
  const uint64_t expected_drops = kTotal - kFit;
  CHECK(outbuf_drops(&out) == expected_drops);
  // The buffer now holds exactly the last kFit lines, in order, byte-exact.
  std::string expected;
  expected.reserve(kFit * kLineLen);
  for (unsigned i = kTotal - kFit; i < kTotal; i++) {
    expected += line_at(i);
  }
  CHECK(snapshot(out) == expected);
  REQUIRE(outbuf_count(&out) == expected.size());
}

TEST_CASE("OutBuf stays contiguous across the ring wrap-around", "[outbuf]") {
  OutBuf out;
  outbuf_init(&out);
  // 20000 lines move the drop head far past one full wrap of the 64 KiB ring.
  constexpr unsigned kTotal = 20000;
  for (unsigned i = 0; i < kTotal; i++) {
    outbuf_push(&out, line_at(i).c_str(), kLineLen);
  }
  // head must have wrapped at least once, content must be the exact newest window.
  REQUIRE(out.head != 0);
  std::string expected;
  expected.reserve(kFit * kLineLen);
  for (unsigned i = kTotal - kFit; i < kTotal; i++) {
    expected += line_at(i);
  }
  CHECK(snapshot(out) == expected);
}

TEST_CASE("OutBuf frames larger than the buffer empty it", "[outbuf]") {
  OutBuf out;
  outbuf_init(&out);
  for (unsigned i = 0; i < 100; i++) {
    outbuf_push(&out, line_at(i).c_str(), kLineLen);
  }
  const std::string huge(BUS_CLIENT_OUTBUF_BYTES + 1, 'x');
  outbuf_push(&out, huge.c_str(), huge.size());
  CHECK(outbuf_count(&out) == 0);
  CHECK(outbuf_drops(&out) == 1);
  // ... and the buffer is usable again afterwards.
  outbuf_push(&out, "200#1\n", 6);
  CHECK(snapshot(out) == "200#1\n");
}

TEST_CASE("OutBuf drop-oldest only removes whole lines", "[outbuf]") {
  OutBuf out;
  outbuf_init(&out);
  for (unsigned i = 0; i < kFit; i++) {
    outbuf_push(&out, line_at(i).c_str(), kLineLen);
  }
  // Fill the last 3 free bytes with a short line, then push another one:
  // dropping must remove one whole 13-byte line, never split a line.
  outbuf_push(&out, "Q\n", 2);
  REQUIRE(outbuf_count(&out) == kFit * kLineLen + 2);
  outbuf_push(&out, "W\n", 2);
  CHECK(outbuf_drops(&out) == 1);
  const std::string snap = snapshot(out);
  // Oldest complete line (line 0) gone; everything else, in order, intact.
  std::string expected;
  for (unsigned i = 1; i < kFit; i++) {
    expected += line_at(i);
  }
  expected += "Q\nW\n";
  CHECK(snap == expected);
}
