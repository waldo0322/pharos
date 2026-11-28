// SPDX-License-Identifier: MIT
#pragma once

#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif

#include <cstdint>
#include <deque>
#include <optional>

#include <pharos/types.hpp>

namespace sim::gui::runctl {

// Engine speed of 13.2.4: simulated us per wall us over the last second, from the (t_us, wall_us) pairs of the
// snapshot headers (EQ-13-008 does not give it: it is the realised rate, lag included).
class EngineRateMeter {
 public:
  static constexpr std::int64_t kWindowUs = 1'000'000;
  void reset() noexcept { samples_.clear(); }
  // A header; ignored when its seq is not above the last one or the run has not processed an instant (t_us < 0).
  void add(std::uint64_t seq, Time t_us, std::int64_t wall_us);
  // (t_new - t_base) / (w_new - w_base) with base = the newest sample at least kWindowUs older than the newest one,
  // with no value until a complete measurement window is available.
  std::optional<double> rate() const noexcept;
  std::size_t size() const noexcept { return samples_.size(); }

 private:
  struct Sample {
    std::uint64_t seq;
    Time t_us;
    std::int64_t wall_us;
  };
  std::deque<Sample> samples_;
};

}  // namespace sim::gui::runctl
