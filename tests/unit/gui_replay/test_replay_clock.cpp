// SPDX-License-Identifier: MIT
// The replay clock of CH13 13.2.15: EQ-13-008 H(w) as display time (int64 floor), starts at 0, stops at T_end,
// re-anchors at every speed change, resume and seek (EQ-13-012), and "maximum" steps to the next record time per frame.
#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "gui/model/display_text.hpp"
#include "gui/replay/replay_clock.hpp"

using sim::Time;
using sim::gui::replay::ReplayClock;

namespace {
Time no_records(Time) { return 1'000'000'000; }
}  // namespace

TEST_CASE("replay clock: starts paused at 0 and follows H(w) of EQ-13-008 while playing", "[gui_replay][EQ-13-008]") {
  ReplayClock c;
  c.reset(10'000'000);
  CHECK_FALSE(c.playing());
  CHECK(c.speed_pm() == 1000);
  CHECK(c.t_disp(5'000) == 0);
  c.play(1'000);
  CHECK(c.t_disp(1'000) == 0);
  CHECK(c.t_disp(1'000 + 123'456) == 123'456);       // x1
  c.set_speed(2000, 1'000 + 123'456);                  // re-anchor at (123 456, w)
  CHECK(c.t_disp(1'000 + 123'456 + 10) == 123'476);  // x2
  c.set_speed(500, 1'000 + 123'456 + 10);
  CHECK(c.t_disp(1'000 + 123'456 + 10 + 3) == 123'477);  // floor(3 * 500 / 1000) = 1
  CHECK(c.t_disp(1'000 + 123'456 + 10 + 4) == 123'478);
}

TEST_CASE("replay clock: pause holds, play resumes from the held time", "[gui_replay][EQ-13-012]") {
  ReplayClock c;
  c.reset(10'000'000);
  c.play(0);
  c.pause(250'000);
  CHECK(c.t_disp(250'000) == 250'000);
  CHECK(c.t_disp(900'000) == 250'000);
  c.play(1'000'000);
  CHECK(c.t_disp(1'100'000) == 350'000);
  c.toggle(1'100'000);
  CHECK_FALSE(c.playing());
  CHECK(c.t_disp(5'000'000) == 350'000);
}

TEST_CASE("replay clock: stops at T_end; Play at T_end starts again from 0", "[gui_replay]") {
  ReplayClock c;
  c.reset(1'000'000);
  c.set_speed(10000, 0);
  c.play(0);
  CHECK(c.frame(50'000, no_records) == 500'000);
  CHECK(c.playing());
  CHECK(c.frame(200'000, no_records) == 1'000'000);  // H = 2 000 000, clamped
  CHECK_FALSE(c.playing());
  CHECK(c.t_disp(900'000) == 1'000'000);
  c.play(900'000);
  CHECK(c.t_disp(900'000) == 0);
  CHECK(c.playing());
}

TEST_CASE("replay clock: maximum speed moves to the next record time once per frame", "[gui_replay]") {
  const std::vector<Time> records{1'000, 5'000, 9'000};
  const auto next = [&records](Time t) {
    for (const Time r : records) {
      if (r > t) return r;
    }
    return Time{20'000};
  };
  ReplayClock c;
  c.reset(20'000);
  c.set_speed(0, 0);
  c.play(0);
  CHECK(c.frame(1, next) == 1'000);
  CHECK(c.frame(2, next) == 5'000);
  CHECK(c.frame(3, next) == 9'000);
  CHECK(c.frame(4, next) == 20'000);
  CHECK_FALSE(c.playing());
}

TEST_CASE("the 180 s recording keeps one clock through midpoint, speed change, end and restart", "[gui_replay]") {
  ReplayClock clock;
  constexpr Time end = 180'000'000;
  clock.reset(end);
  CHECK(clock.t_disp(0) == 0);
  clock.seek(end / 2, 1);
  clock.toggle(1);
  clock.set_speed(5000, 1);
  CHECK(clock.frame(1, no_records) == end / 2);
  CHECK(clock.frame(18'000'001, no_records) == end);
  CHECK_FALSE(clock.playing());
  clock.toggle(20'000'000);
  CHECK(clock.t_disp(20'000'000) == 0);
  CHECK(clock.frame(21'000'000, no_records) == 5'000'000);
}

TEST_CASE("replay clock: seek clamps to [0, T_end] and keeps playing", "[gui_replay]") {
  ReplayClock c;
  c.reset(2'000'000);
  c.seek(-5, 0);
  CHECK(c.t_disp(0) == 0);
  c.seek(3'000'000, 0);
  CHECK(c.t_disp(0) == 2'000'000);
  c.seek(700'000, 10);
  c.play(10);
  c.seek(100'000, 20);
  CHECK(c.playing());
  CHECK(c.t_disp(1'020) == 101'000);
}

TEST_CASE("replay clock: H(w) is exact far from the anchor (rebase of 13.3b.2)", "[gui_replay][EQ-13-008]") {
  ReplayClock c;
  constexpr Time kEnd = Time{1} << 50;
  c.reset(kEnd);
  c.set_speed(1'000'000, 0);  // x1000
  c.play(0);
  const std::int64_t w = 300'000'000'007;  // 3 x 10^11 + 7 us: rebased three times
  CHECK(c.frame(w, no_records) == 300'000'000'007'000);
}

TEST_CASE("replay controls: the speed list of 13.2.4", "[gui_replay]") {
  using sim::gui::kSpeedSteps;
  CHECK(kSpeedSteps.size() == 12);
  CHECK(sim::gui::speed_step_up(1000) == 2000);
  CHECK(sim::gui::speed_step_up(1'000'000) == 0);
  CHECK(sim::gui::speed_step_down(100) == 100);
}
