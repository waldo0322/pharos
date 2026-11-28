// SPDX-License-Identifier: MIT
// Wall-clock pacing and display time of CH13 13.3b.2 (EQ-13-008 to EQ-13-012). Every quantity is int64 microseconds;
// divisions are the mathematical floor (EQ-13-008, EQ-13-010) and ceiling (EQ-13-009). Used by the engine-side
// observer core and by the render thread (t_disp every frame), so both compute the same numbers.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <algorithm>
#include <cstdint>

#include "core/time.hpp"

namespace sim::gui::pacing {

// Anchor (t_a, w_a) of EQ-13-008.
struct Anchor {
  std::int64_t t_a = 0;
  std::int64_t w_a = 0;
};

inline constexpr std::int64_t kRebaseWallUs = 100'000'000'000;  // 10^11 us, about 27.8 h (13.3b.2)
inline constexpr std::int64_t kRebaseSimPerPermille = 100'000'000;  // 10^11 / 1000

// While w - w_a > 10^11: (t_a, w_a) <- (t_a + 10^8 S_pm, w_a + 10^11). The new anchor lies on the same line, so
// H(w) is unchanged bit for bit (TV-GUI-004 C8b) and (w - w_a) S_pm stays below 10^17 < 2^63 (C8).
constexpr void rebase(Anchor& a, std::int64_t s_pm, std::int64_t w) noexcept {
  while (w - a.w_a > kRebaseWallUs) {
    a.t_a += kRebaseSimPerPermille * s_pm;
    a.w_a += kRebaseWallUs;
  }
}

// EQ-13-008: H(w) = t_a + floor((w - w_a) S_pm / 1000), S_pm > 0. Call after rebase().
constexpr std::int64_t horizon(const Anchor& a, std::int64_t s_pm, std::int64_t w) noexcept {
  return a.t_a + core::floor_div((w - a.w_a) * s_pm, 1000);
}

// EQ-13-009: w_ok(t_n) = w_a + ceil((t_n - t_a) 1000 / S_pm), S_pm > 0. H(w) >= t_n iff w >= w_ok(t_n) (C6).
constexpr std::int64_t ok_wall(const Anchor& a, std::int64_t s_pm, std::int64_t t_n) noexcept {
  return a.w_a + core::ceil_div((t_n - a.t_a) * 1000, s_pm);
}

// EQ-13-010 and EQ-13-011 at the start of processing t_n at wall time w (RUN, S_pm > 0).
struct Lag {
  std::int64_t lag_s = 0;  // Lambda_s
  std::int64_t lag_w = 0;  // Lambda_w
  bool reanchor = false;   // Lambda_w > L_max
};
constexpr Lag lag(const Anchor& a, std::int64_t s_pm, std::int64_t w, std::int64_t t_n, std::int64_t l_max) noexcept {
  Lag r;
  r.lag_s = std::max<std::int64_t>(0, horizon(a, s_pm, w) - t_n);
  r.lag_w = core::floor_div(r.lag_s * 1000, s_pm);
  r.reanchor = r.lag_w > l_max;
  return r;
}

// EQ-13-012, case RUNNING with S_pm > 0: min(max(H(w), t_last), t_n - 1).
constexpr std::int64_t t_disp_running(std::int64_t horizon_w, std::int64_t t_last, std::int64_t t_n) noexcept {
  return std::min(std::max(horizon_w, t_last), t_n - 1);
}

}  // namespace sim::gui::pacing
