// SPDX-License-Identifier: MIT
#include "gui/model/engine_rate.hpp"

namespace sim::gui::runctl {

void EngineRateMeter::add(std::uint64_t seq, Time t_us, std::int64_t wall_us) {
  if (t_us < 0) return;
  if (!samples_.empty() && seq <= samples_.back().seq) return;
  samples_.push_back(Sample{seq, t_us, wall_us});
  // Keep the base: the newest sample that is at least one window older than the newest one.
  while (samples_.size() >= 2 && samples_[1].wall_us <= wall_us - kWindowUs) samples_.pop_front();
}

std::optional<double> EngineRateMeter::rate() const noexcept {
  if (samples_.size() < 2) return std::nullopt;
  const Sample& base = samples_.front();
  const Sample& last = samples_.back();
  const std::int64_t dw = last.wall_us - base.wall_us;
  if (dw < kWindowUs) return std::nullopt;
  return static_cast<double>(last.t_us - base.t_us) / static_cast<double>(dw);
}

}  // namespace sim::gui::runctl
