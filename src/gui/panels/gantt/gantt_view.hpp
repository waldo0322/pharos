// SPDX-License-Identifier: MIT
// The beam timeline's own display choices (CH13 13.2.7): the time window [t_disp - W_p, t_disp + W_f] with
// "follow" on, or a fixed window that the user drags; zoom; the row mode (GuiParams::gantt_rows) and the queue order. They are
// seeded from the applied GuiParams values at every apply moment of 13.3.1 (ViewModel::gui_epoch) and otherwise belong
// to the screen. Pure functions over a small struct, so the window rules are tested without a window.
#pragma once

#include <cstdint>

#include <pharos/types.hpp>

#include "gui/model/gui_params.hpp"

namespace sim::gui::gantt {

// Queue lane order (13.2.7): release time (default), deadline or JobId; ties by JobId. Display only.
enum class QueueOrder : std::uint8_t { RELEASE, DEADLINE, JOB_ID };

struct Window {
  Time t_l = 0;
  Time t_r = 1;
  constexpr Time span() const noexcept { return t_r - t_l; }
};

// 13.2.7: the zoom keeps the window between 10 ms and 1200 s.
inline constexpr Time kMinSpanUs = 10'000;
inline constexpr Time kMaxSpanUs = 1'200'000'000;

struct ViewState {
  GanttRows rows = GanttRows::KIND;
  QueueOrder order = QueueOrder::RELEASE;
  bool follow = true;                 // Follow: the window moves with t_disp
  Time past_us = 5'000'000;           // W_p after zoom
  Time future_us = 5'000'000;         // W_f after zoom
  Time fixed_t_l = 0;                 // window start while follow is off
  std::uint64_t epoch = ~std::uint64_t{0};  // gui_epoch the choices were seeded at
  std::uint64_t seek_epoch = 0;       // ViewModel::seek_epoch last applied
  bool recording = false;             // a recording's earliest visible instant is zero
};

// Seeds rows, window and follow from the applied GuiParams values (13.3.1 apply moment); the queue order goes back to
// release time. Returns true when it seeded (epoch differs from the last seed).
bool seed(ViewState& v, const GuiParams& gui, std::uint64_t epoch);
// The window at display time t_disp (screens use max(0, t_disp)). Follow: [t_disp - W_p, t_disp + W_f]; fixed:
// [fixed_t_l, fixed_t_l + W_p + W_f]. Live windows may begin before zero. Replay keeps the
// full window width and stops at the beginning of the recording.
Window window_of(const ViewState& v, Time t_disp) noexcept;
// Drag or the earlier / later buttons: follow goes off and the window moves by delta_us (positive: later).
void pan(ViewState& v, Time t_disp, Time delta_us) noexcept;
// Zoom by steps of 5/4 (steps > 0 narrows the window) keeping anchor at the same place in the window; follow keeps
// t_disp as its anchor. The ratio W_p : W_f is kept.
void zoom(ViewState& v, Time t_disp, Time anchor, int steps) noexcept;
// Home (13.3.6 fit the whole view): the GuiParams window again, follow on.
void fit(ViewState& v, const GuiParams& gui) noexcept;
// F (13.3.6): follow on, keeping the zoom.
void follow(ViewState& v) noexcept;
// 13.2.10 row choice (ShellActions::seek_time): the window moves to t as follow would place it there, and follow goes
// off (a live run's t_disp stays where it is).
void seek(ViewState& v, Time t) noexcept;

}  // namespace sim::gui::gantt
