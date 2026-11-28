// SPDX-License-Identifier: MIT
#include "gui/replay/replay_clock.hpp"

#include <algorithm>

namespace sim::gui::replay {

void ReplayClock::reset(Time t_end) noexcept {
  t_end_ = std::max<Time>(t_end, 0);
  playing_ = false;
  s_pm_ = 1000;
  t_hold_ = 0;
  anchor_ = pacing::Anchor{0, 0};
}

void ReplayClock::anchor(Time t, std::int64_t w) noexcept {
  anchor_ = pacing::Anchor{t, w};
  t_hold_ = t;
}

Time ReplayClock::t_disp(std::int64_t w) const noexcept {
  if (!playing_ || s_pm_ <= 0) return t_hold_;
  pacing::Anchor a = anchor_;
  pacing::rebase(a, s_pm_, w);
  return std::clamp<Time>(pacing::horizon(a, s_pm_, w), 0, t_end_);
}

Time ReplayClock::frame(std::int64_t w, const std::function<Time(Time)>& next_record) {
  if (!playing_) return t_hold_;
  if (s_pm_ <= 0) {
    t_hold_ = std::clamp<Time>(next_record(t_hold_), t_hold_, t_end_);
  } else {
    pacing::rebase(anchor_, s_pm_, w);  // keeps H(w) unchanged (TV-GUI-004 C8b)
    t_hold_ = t_disp(w);
  }
  if (t_hold_ >= t_end_) {
    t_hold_ = t_end_;
    playing_ = false;
  }
  return t_hold_;
}

void ReplayClock::play(std::int64_t w) noexcept {
  if (playing_) return;
  anchor(t_hold_ >= t_end_ ? 0 : t_hold_, w);
  playing_ = true;
}

void ReplayClock::pause(std::int64_t w) noexcept {
  if (!playing_) return;
  t_hold_ = t_disp(w);
  playing_ = false;
}

void ReplayClock::set_speed(std::int64_t s_pm, std::int64_t w) noexcept {
  anchor(t_disp(w), w);
  s_pm_ = std::max<std::int64_t>(s_pm, 0);
}

void ReplayClock::seek(Time t, std::int64_t w) noexcept { anchor(std::clamp<Time>(t, 0, t_end_), w); }

}  // namespace sim::gui::replay
