// SPDX-License-Identifier: MIT
// The replay clock of CH13 13.2.15: play, pause, the 12 speed steps of 13.2.4, the scrub bar and the jumps. While it
// plays at S_pm > 0 the display time is H(w) of EQ-13-008 (int64 floor arithmetic, the same functions as the live
// pacing, gui/model/pacing.hpp); there is no engine, so there is no wait for the next instant. The clock starts at 0
// and stops at T_end. "Maximum" (S_pm = 0) moves the display time to the next record time once per frame. Every
// change of speed, a resume and a seek re-anchor (t_a, w_a) at the current display time (EQ-13-012).
#pragma once

#include <cstdint>
#include <functional>

#include <pharos/types.hpp>

#include "gui/model/pacing.hpp"

namespace sim::gui::replay {

class ReplayClock {
 public:
  // Paused at 0, speed x1.
  void reset(Time t_end) noexcept;

  Time t_end() const noexcept { return t_end_; }
  bool playing() const noexcept { return playing_; }
  std::int64_t speed_pm() const noexcept { return s_pm_; }

  // Display time at wall time w without side effects (EQ-13-008 clamped to [0, T_end] while playing at S_pm > 0).
  Time t_disp(std::int64_t w) const noexcept;
  // Once per frame: at S_pm = 0 the next record time (next_record(t) > t, or T_end); reaching T_end pauses the
  // clock there. Returns the frame's display time.
  Time frame(std::int64_t w, const std::function<Time(Time)>& next_record);

  // At the end of the recording, Play restarts from zero.
  void play(std::int64_t w) noexcept;
  void pause(std::int64_t w) noexcept;
  void toggle(std::int64_t w) noexcept { playing_ ? pause(w) : play(w); }
  void set_speed(std::int64_t s_pm, std::int64_t w) noexcept;
  // Scrub bar and jumps: t clamped to [0, T_end]; the clock keeps playing or pausing.
  void seek(Time t, std::int64_t w) noexcept;

 private:
  void anchor(Time t, std::int64_t w) noexcept;

  Time t_end_ = 0;
  bool playing_ = false;
  std::int64_t s_pm_ = 1000;
  pacing::Anchor anchor_;
  Time t_hold_ = 0;  // display time while paused, and the stepping time at S_pm = 0
};

}  // namespace sim::gui::replay
