// SPDX-License-Identifier: MIT
// CH13 13.3b.2: TV-GUI-004 (pacing, EQ-13-008 to EQ-13-012; tv_gui_pacing.py, C3b and C8b from tv_gui_misc.py),
// integer microseconds, exact. C3b is also run through the observer core in test_observer.cpp.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

#include "gui/model/pacing.hpp"
#include "gui/model/view_model.hpp"

using namespace sim::gui;
using pacing::Anchor;

TEST_CASE("TV-GUI-004 C1: x1 anchored at w = 1 000 000", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  const Anchor a{0, 1'000'000};
  CHECK(pacing::horizon(a, 1000, 1'016'667) == 16'667);
  CHECK(pacing::ok_wall(a, 1000, 50'000) == 1'050'000);
}

TEST_CASE("TV-GUI-004 C2: speed change to x10", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  const Anchor a{0, 1'000'000};
  const std::int64_t t_disp = pacing::t_disp_running(pacing::horizon(a, 1000, 1'200'000), 150'000, 250'000);
  CHECK(t_disp == 200'000);
  const Anchor b{t_disp, 1'200'000};  // EQ-13-012 re-anchor (t_disp(w), w)
  CHECK(b.t_a == 200'000);
  CHECK(b.w_a == 1'200'000);
  CHECK(pacing::horizon(b, 10'000, 1'210'000) == 300'000);
}

TEST_CASE("TV-GUI-004 C3: pause", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  const Anchor b{200'000, 1'200'000};
  const std::int64_t h = pacing::horizon(b, 10'000, 1'250'000);
  CHECK(h == 700'000);
  CHECK(pacing::t_disp_running(h, 650'000, 750'000) == 700'000);  // t_hold
}

TEST_CASE("TV-GUI-004 C3b: pause inside the instant 650 000", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  const Anchor a{0, 0};
  const std::int64_t at_pause = pacing::t_disp_running(pacing::horizon(a, 1000, 655'000), 600'000, 650'000);
  CHECK(at_pause == 649'999);  // t_n := t while the instant is processed
  CHECK(std::max<std::int64_t>(at_pause, 650'000) == 650'000);  // t_hold after the instant (Algorithm 13.5)
}

TEST_CASE("TV-GUI-004 C4, C5: resume x10, x0.1", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  const Anchor c4{700'000, 5'000'000};
  CHECK(pacing::ok_wall(c4, 10'000, 750'000) == 5'005'000);
  const Anchor c5{750'000, 5'010'000};
  CHECK(pacing::ok_wall(c5, 100, 800'000) == 5'510'000);
}

TEST_CASE("TV-GUI-004 C6: x3, H(w) >= t_n iff w >= w_ok(t_n)", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  const Anchor a{0, 0};
  const std::int64_t w = pacing::ok_wall(a, 3000, 100'000);
  CHECK(w == 33'334);
  CHECK(pacing::horizon(a, 3000, w) == 100'002);
  CHECK(pacing::horizon(a, 3000, w - 1) == 99'999);
  for (std::int64_t t_n = 1; t_n < 5000; t_n += 7) {  // the equivalence over a range of t_n and speeds
    for (std::int64_t s : {100, 300, 1000, 3000, 7000, 1'000'000}) {
      const std::int64_t wo = pacing::ok_wall(a, s, t_n);
      CHECK(pacing::horizon(a, s, wo) >= t_n);
      CHECK(pacing::horizon(a, s, wo - 1) < t_n);
    }
  }
}

TEST_CASE("TV-GUI-004 C7: lag and re-anchoring, L_max = 250 000", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  const Anchor a{0, 0};
  const pacing::Lag c7 = pacing::lag(a, 1000, 1'400'000, 1'000'000, 250'000);
  CHECK(c7.lag_s == 400'000);
  CHECK(c7.lag_w == 400'000);
  CHECK(c7.reanchor);
  const pacing::Lag c7b = pacing::lag(a, 1000, 1'200'000, 1'000'000, 250'000);
  CHECK(c7b.lag_s == 200'000);
  CHECK_FALSE(c7b.reanchor);
  CHECK(pacing::t_disp_running(1'200'000, 999'000, 1'000'000) == 999'999);  // C7c
  CHECK(pacing::t_disp_running(16'667, 0, 50'000) == 16'667);               // C7d
}

TEST_CASE("TV-GUI-004 C8, C8b: overflow bound and the 10^11 re-base", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  constexpr std::int64_t prod = pacing::kRebaseWallUs * 1'000'000;  // C8: (w - w_a) S_pm at the bound, x1000
  STATIC_REQUIRE(prod == 100'000'000'000'000'000);
  STATIC_REQUIRE(prod < std::numeric_limits<std::int64_t>::max());
  Anchor a{0, 0};
  const std::int64_t w = pacing::kRebaseWallUs + 1;
  const std::int64_t before = pacing::horizon(a, 3000, w);
  pacing::rebase(a, 3000, w);
  CHECK(a.t_a == 300'000'000'000);
  CHECK(a.w_a == 100'000'000'000);
  CHECK(pacing::horizon(a, 3000, w) == 300'000'000'003);
  CHECK(before == 300'000'000'003);
  for (std::int64_t s : {1000, 1'000'000}) {  // tv_gui_misc.py C8b for the other speeds
    Anchor b{0, 0};
    const std::int64_t h0 = pacing::horizon(b, s, w);
    pacing::rebase(b, s, w);
    CHECK(pacing::horizon(b, s, w) == h0);
  }
}

TEST_CASE("EQ-13-012 on the render side: the case follows the header run_state", "[gui_shell][TV-GUI-004][TST-GUI-008]") {
  SnapshotHeader h;
  h.t_us = 150'000;
  h.t_next_us = 250'000;
  h.anchor_t_us = 0;
  h.anchor_w_us = 1'000'000;
  h.speed_pm = 1000;
  h.t_hold_us = 123'456;
  h.run_state = RunState::RUNNING;
  CHECK(display_time(h, 1'200'000, 9'000'000) == 200'000);  // C2
  h.speed_pm = 0;
  CHECK(display_time(h, 1'200'000, 9'000'000) == 150'000);  // maximum speed: t_last
  h.run_state = RunState::STEPPING;
  CHECK(display_time(h, 1'200'000, 9'000'000) == 150'000);
  h.run_state = RunState::PAUSED;
  CHECK(display_time(h, 1'200'000, 9'000'000) == 123'456);
  h.run_state = RunState::RUNNING;
  h.speed_pm = 1000;
  h.t_next_us = -1;  // empty queue: t_n = T_end
  CHECK(display_time(h, 2'000'000, 600'000) == 599'999);
  // FINALIZING: the END snapshot of a run that reached SCENARIO_END is shown at T_end (its tables are those after the
  // SCENARIO_END handler); a stopped run's END and every other FINALIZING header at t_last.
  h.run_state = RunState::FINALIZING;
  h.boundary = Boundary::END;
  h.t_us = 599'990;
  CHECK(display_time(h, 2'000'000, 600'000) == 600'000);
  h.stop = StopInfo{599'990, std::nullopt, "STOP_USER", "STOP_USER: step=-1"};
  CHECK(display_time(h, 2'000'000, 600'000) == 599'990);
  h.stop.reset();
  h.boundary = Boundary::STEP;
  CHECK(display_time(h, 2'000'000, 600'000) == 599'990);
}
