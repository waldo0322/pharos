// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit"
#endif
#pragma once

#include <algorithm>
#include <array>
#include <string>
#include <pharos/types.hpp>

namespace sim::gui::display {

inline constexpr float time_tick_spacing = 90.f;
struct Ticks {
  Time step = 1;
  Time first = 0;  // first multiple of step >= t_l
  int count = 0;
};
inline Ticks axis_ticks(Time t_l, Time t_r, int n_px, double min_px) noexcept {
  Ticks k;
  const Time span = std::max<Time>(1, t_r - t_l);
  const double px_per_us = static_cast<double>(std::max(1, n_px)) / static_cast<double>(span);
  constexpr std::array<Time, 3> kMantissa{1, 2, 5};
  Time decade = 1;
  bool found = false;
  for (int e = 0; e < 13 && !found; ++e, decade *= 10) {
    for (const Time m : kMantissa) {
      if (static_cast<double>(m * decade) * px_per_us >= min_px) {
        k.step = m * decade;
        found = true;
        break;
      }
    }
  }
  if (!found) k.step = decade;
  k.first = (t_l / k.step + (t_l % k.step > 0)) * k.step;  // ceil(t_l / step) * step
  k.count = k.first > t_r ? 0 : static_cast<int>(((t_r - k.first) / k.step) + 1);
  return k;
}

inline std::string tick_label(Time t_us, Time step_us) {
  int decimals = 6;
  for (Time s = step_us; decimals > 0 && s % 10 == 0; s /= 10) --decimals;
  const bool neg = t_us < 0;
  const std::uint64_t a = neg ? 0 - static_cast<std::uint64_t>(t_us) : static_cast<std::uint64_t>(t_us);
  std::string out = neg ? "-" : "";
  out += std::to_string(a / 1'000'000u);
  if (decimals > 0) {
    std::uint64_t frac = a % 1'000'000u;
    for (int i = decimals; i < 6; ++i) frac /= 10u;
    std::string digits = std::to_string(frac);
    out += '.';
    out.append(static_cast<std::size_t>(decimals) - digits.size(), '0');
    out += digits;
  }
  return out;
}

}  // namespace sim::gui::display
