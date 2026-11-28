// SPDX-License-Identifier: MIT
#include "gui/panels/gantt/gantt_view.hpp"

#include <algorithm>

namespace sim::gui::gantt {

bool seed(ViewState& v, const GuiParams& gui, std::uint64_t epoch) {
  if (v.epoch == epoch) return false;
  v.rows = gui.gantt_rows;
  v.order = QueueOrder::RELEASE;
  v.follow = true;
  v.past_us = std::max<Time>(0, gui.gantt_window_past_us);
  v.future_us = std::max<Time>(0, gui.gantt_window_future_us);
  if (v.past_us + v.future_us < 1) v.past_us = 1;
  v.fixed_t_l = 0;
  v.epoch = epoch;
  return true;
}

Window window_of(const ViewState& v, Time t_disp) noexcept {
  const Time span = std::max<Time>(1, v.past_us + v.future_us);
  const Time t_l = v.follow ? t_disp - v.past_us : v.fixed_t_l;
  const Time start = std::max<Time>(0, t_l);
  return Window{start, start + span};
}

void pan(ViewState& v, Time t_disp, Time delta_us) noexcept {
  const Time start = window_of(v, t_disp).t_l + delta_us;
  v.fixed_t_l = std::max<Time>(0, start);
  v.follow = false;
}

void zoom(ViewState& v, Time t_disp, Time anchor, int steps) noexcept {
  const Window w = window_of(v, t_disp);
  const Time span = w.span();
  Time next = span;
  for (int i = 0; i < steps; ++i) next = next * 4 / 5;
  for (int i = 0; i > steps; --i) next = next * 5 / 4;
  next = std::clamp(next, kMinSpanUs, kMaxSpanUs);
  if (next == span) return;
  const Time past = next * v.past_us / span;  // keeps W_p : W_f
  if (!v.follow) {
    const Time a = std::clamp(anchor, w.t_l, w.t_r);
    v.fixed_t_l = a - (a - w.t_l) * next / span;
  }
  v.past_us = past;
  v.future_us = next - past;
}

void fit(ViewState& v, const GuiParams& gui) noexcept {
  v.past_us = std::max<Time>(0, gui.gantt_window_past_us);
  v.future_us = std::max<Time>(0, gui.gantt_window_future_us);
  if (v.past_us + v.future_us < 1) v.past_us = 1;
  v.follow = true;
}

void follow(ViewState& v) noexcept { v.follow = true; }

void seek(ViewState& v, Time t) noexcept {
  v.fixed_t_l = t - v.past_us;
  v.follow = false;
}

}  // namespace sim::gui::gantt
