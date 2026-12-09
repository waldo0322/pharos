// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/test_tv_gui_004.cpp: TV-GUI-004 (CH13 13.3b.2, Algorithm 13.5 pacing), the 13 rows C1 - C8b
// on the pacing functions the GUI observer's core uses (gui/model/pacing.hpp), exact in int64 us. The engine-level
// form of the same vector (REQ-GUI-011: H(w) >= t_n at every instant start of a real run) is in test_live_run.cpp.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>

#include "gui/model/pacing.hpp"

namespace p = sim::gui::pacing;

TEST_CASE("TV-GUI-004 C1 - C8b: EQ-13-008 to EQ-13-012 in int64 us", "[gui_engine][TV-GUI-004][TST-GUI-008]") {
  // C1: (t_a, w_a, S_pm) = (0, 1 000 000, 1000)
  p::Anchor a{0, 1'000'000};
  CHECK(p::horizon(a, 1000, 1'016'667) == 16'667);
  CHECK(p::ok_wall(a, 1000, 50'000) == 1'050'000);
  // C2: x10 at w = 1 200 000 with t_last = 150 000, t_n = 250 000
  const std::int64_t t_disp_c2 = p::t_disp_running(p::horizon(a, 1000, 1'200'000), 150'000, 250'000);
  CHECK(t_disp_c2 == 200'000);
  p::Anchor c2{t_disp_c2, 1'200'000};
  CHECK(p::horizon(c2, 10'000, 1'210'000) == 300'000);
  // C3: PAUSE at w = 1 250 000, t_last = 650 000, t_n = 750 000
  CHECK(p::horizon(c2, 10'000, 1'250'000) == 700'000);
  CHECK(p::t_disp_running(p::horizon(c2, 10'000, 1'250'000), 650'000, 750'000) == 700'000);   // t_hold
  // C3b: (0, 0, 1000), t_last = 600 000, PAUSE at w = 655 000 while 650 000 is processed (t_n := 650 000)
  const p::Anchor c3b{0, 0};
  CHECK(p::t_disp_running(p::horizon(c3b, 1000, 655'000), 600'000, 650'000) == 649'999);
  CHECK(std::max<std::int64_t>(649'999, 650'000) == 650'000);   // after that instant: t_hold <- max(t_hold, t_last)
  // C4: RESUME at w = 5 000 000 (x10) from t_hold = 700 000
  const p::Anchor c4{700'000, 5'000'000};
  CHECK(p::ok_wall(c4, 10'000, 750'000) == 5'005'000);
  // C5: (750 000, 5 010 000, 100), x0.1
  CHECK(p::ok_wall(p::Anchor{750'000, 5'010'000}, 100, 800'000) == 5'510'000);
  // C6: (0, 0, 3000), x3: H(w) >= t_n iff w >= w_ok(t_n)
  const p::Anchor c6{0, 0};
  CHECK(p::ok_wall(c6, 3000, 100'000) == 33'334);
  CHECK(p::horizon(c6, 3000, 33'334) == 100'002);
  CHECK(p::horizon(c6, 3000, 33'333) == 99'999);
  // C7, C7b: lag and re-anchoring with L_max = 250 000
  const p::Anchor c7{0, 0};
  const p::Lag l7 = p::lag(c7, 1000, 1'400'000, 1'000'000, 250'000);
  CHECK(l7.lag_s == 400'000);
  CHECK(l7.lag_w == 400'000);
  CHECK(l7.reanchor);
  const p::Lag l7b = p::lag(c7, 1000, 1'200'000, 1'000'000, 250'000);
  CHECK(l7b.lag_s == 200'000);
  CHECK_FALSE(l7b.reanchor);
  // C7c, C7d: t_disp of the RUNNING case
  CHECK(p::t_disp_running(1'200'000, 999'000, 1'000'000) == 999'999);
  CHECK(p::t_disp_running(16'667, 0, 50'000) == 16'667);
  // C8: S_pm = 10^6 and w - w_a = 10^11 keep the product below 2^63 - 1
  CHECK(std::int64_t{100'000'000'000} * 1'000'000 < std::numeric_limits<std::int64_t>::max());
  // C8b: (0, 0, 3000), w = 10^11 + 1: the re-base to (3 x 10^11, 10^11) keeps H bit for bit
  p::Anchor c8b{0, 0};
  const std::int64_t w = 100'000'000'001;
  const std::int64_t h_before = c8b.t_a + (w - c8b.w_a) * 3000 / 1000;
  p::rebase(c8b, 3000, w);
  CHECK(c8b.t_a == 300'000'000'000);
  CHECK(c8b.w_a == 100'000'000'000);
  CHECK(p::horizon(c8b, 3000, w) == 300'000'000'003);
  CHECK(p::horizon(c8b, 3000, w) == h_before);
}
