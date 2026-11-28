// SPDX-License-Identifier: MIT
// Render -> engine command queue and channel (CH13 13.3b.1, CH02 2.6.4).
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <thread>

#include "gui/command_queue.hpp"
#include "gui/wall_clock.hpp"

using namespace sim::gui;

TEST_CASE("command queue: capacity 256, FIFO, no loss between two threads", "[pilot][gui_skeleton][queue]") {
  CommandQueue q;
  STATIC_REQUIRE(CommandQueue::capacity == 256);
  for (int i = 0; i < 256; ++i) REQUIRE(q.try_push(Command{CommandKind::SET_SPEED, i}));
  CHECK_FALSE(q.try_push(Command{CommandKind::STOP, 0}));
  Command c;
  for (int i = 0; i < 256; ++i) {
    REQUIRE(q.try_pop(&c));
    CHECK(c.arg == i);
  }
  CHECK_FALSE(q.try_pop(&c));
  CHECK(q.empty());

  constexpr std::int64_t kItems = 1'000'000;
  std::thread producer([&q] {
    for (std::int64_t i = 0; i < kItems; ++i) q.push_wait(Command{CommandKind::SET_SPEED, i});
  });
  std::int64_t expect = 0;
  long out_of_order = 0;
  while (expect < kItems) {
    if (q.try_pop(&c)) {
      if (c.arg != expect) ++out_of_order;
      ++expect;
    }
  }
  producer.join();
  CHECK(out_of_order == 0);
}

TEST_CASE("command channel: a queued command makes the wait return at once; send wakes a waiting engine",
          "[pilot][gui_skeleton][queue]") {
  SteadyWallClock clock;
  CommandChannel ch;
  ch.send(Command{CommandKind::PAUSE, 0});
  const std::int64_t w0 = clock.now_us();
  ch.wait_real(clock, 5'000'000);  // must not wait: a command is queued
  CHECK(clock.now_us() - w0 < 1'000'000);
  CHECK(ch.real_waits() == 0);
  Command c;
  REQUIRE(ch.try_pop(&c));
  CHECK(c.kind == CommandKind::PAUSE);

  std::thread render([&ch] {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    ch.send(Command{CommandKind::STEP_LOOK, 7, StepFilter::TRACK_ID});
  });
  const std::int64_t w1 = clock.now_us();
  while (ch.empty()) ch.wait_real(clock, 10'000'000);  // woken by the notify, not by the 10 s time-out
  render.join();
  CHECK(clock.now_us() - w1 < 5'000'000);
  REQUIRE(ch.try_pop(&c));
  CHECK(c.kind == CommandKind::STEP_LOOK);
  CHECK(c.filter == StepFilter::TRACK_ID);
  CHECK(c.arg == 7);
}
