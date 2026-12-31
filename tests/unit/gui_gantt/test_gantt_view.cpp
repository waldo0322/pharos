// SPDX-License-Identifier: MIT
// Window rules of the beam timeline (CH13 13.2.7, 13.3.1, 13.3.6): [t_disp - W_p, t_disp + W_f] while following,
// a fixed window that drag and the buttons move, zoom keeping the anchor, Home and F, seeding at each apply moment.
#include <catch2/catch_test_macros.hpp>

#include "gui/model/gui_params.hpp"
#include "gui/panels/gantt/gantt_view.hpp"

using namespace sim::gui::gantt;
using sim::Time;
using sim::gui::GanttRows;
using sim::gui::GuiParams;

TEST_CASE("The following window starts at zero and preserves its span as simulation time advances",
          "[gui_gantt]") {
  GuiParams p;
  ViewState v;
  CHECK(seed(v, p, 1));
  CHECK_FALSE(seed(v, p, 1));  // the same apply moment: the user's choices stay
  CHECK(v.follow);
  CHECK(v.rows == GanttRows::KIND);
  CHECK(v.order == QueueOrder::RELEASE);
  Window w = window_of(v, 0);
  CHECK(w.t_l == 0);
  CHECK(w.t_r == 10'000'000);
  w = window_of(v, 12'345'678);
  CHECK(w.t_l == 7'345'678);
  CHECK(w.t_r == 17'345'678);
  CHECK(w.span() == 10'000'000);
}

TEST_CASE("A recording starts at zero and can pan later immediately after reaching its start", "[gui_gantt]") {
  ViewState view;
  seed(view, GuiParams{}, 1);
  view.recording = true;
  const Window initial = window_of(view, 0);
  CHECK(initial.t_l == 0);
  CHECK(initial.span() == view.past_us + view.future_us);
  pan(view, 0, -initial.span());
  CHECK(window_of(view, 0).t_l == 0);
  pan(view, 0, 100'000);
  CHECK(window_of(view, 0).t_l == 100'000);
}

TEST_CASE("seed takes the gantt_* constants at the apply moment of 13.3.1 and resets the user's choices", "[gui_gantt]") {
  GuiParams p;
  p.gantt_rows = GanttRows::TRACK;
  p.gantt_window_past_us = 2'000'000;
  p.gantt_window_future_us = 0;
  ViewState v;
  v.rows = GanttRows::BEAM;
  v.order = QueueOrder::JOB_ID;
  v.follow = false;
  CHECK(seed(v, p, 7));
  CHECK(v.rows == GanttRows::TRACK);
  CHECK(v.order == QueueOrder::RELEASE);
  CHECK(v.follow);
  const Window w = window_of(v, 3'000'000);
  CHECK(w.t_l == 1'000'000);
  CHECK(w.t_r == 3'000'000);
}

TEST_CASE("pan: follow goes off, the window stays fixed while t_disp moves and moves by the drag", "[gui_gantt]") {
  GuiParams p;
  ViewState v;
  seed(v, p, 1);
  pan(v, 20'000'000, -1'000'000);
  CHECK_FALSE(v.follow);
  Window w = window_of(v, 20'000'000);
  CHECK(w.t_l == 14'000'000);
  w = window_of(v, 30'000'000);  // fixed: t_disp no longer moves it
  CHECK(w.t_l == 14'000'000);
  CHECK(w.span() == 10'000'000);
  pan(v, 30'000'000, 250);
  CHECK(window_of(v, 0).t_l == 14'000'250);
  follow(v);  // F
  CHECK(window_of(v, 30'000'000).t_l == 25'000'000);
}

TEST_CASE("zoom: steps of 5/4 keep W_p : W_f and the anchor time, within 10 ms and 1200 s; Home restores",
          "[gui_gantt]") {
  GuiParams p;
  ViewState v;
  seed(v, p, 1);
  zoom(v, 20'000'000, 0, 1);  // follow: anchored at t_disp
  CHECK(v.past_us == 4'000'000);
  CHECK(v.future_us == 4'000'000);
  CHECK(window_of(v, 20'000'000).t_l == 16'000'000);
  zoom(v, 20'000'000, 0, -1);
  CHECK(v.past_us + v.future_us == 10'000'000);
  // Fixed window: the time under the mouse stays where it is.
  pan(v, 20'000'000, 0);
  const Window before = window_of(v, 0);
  const Time anchor = before.t_l + before.span() / 4;
  zoom(v, 20'000'000, anchor, 3);
  const Window after = window_of(v, 0);
  CHECK(after.span() == 10'000'000 * 4 / 5 * 4 / 5 * 4 / 5);
  CHECK(after.t_l + after.span() / 4 == anchor);
  for (int i = 0; i < 100; ++i) zoom(v, 0, anchor, 1);
  CHECK(window_of(v, 0).span() == kMinSpanUs);
  for (int i = 0; i < 100; ++i) zoom(v, 0, anchor, -1);
  CHECK(window_of(v, 0).span() == kMaxSpanUs);
  fit(v, p);  // Home
  CHECK(v.follow);
  CHECK(window_of(v, 9'000'000).t_l == 4'000'000);
  CHECK(window_of(v, 9'000'000).t_r == 14'000'000);
}

TEST_CASE("an all-past window (W_f = 0) keeps its ratio under zoom", "[gui_gantt]") {
  GuiParams p;
  p.gantt_window_future_us = 0;
  ViewState v;
  seed(v, p, 1);
  zoom(v, 6'000'000, 0, 2);
  CHECK(v.future_us == 0);
  CHECK(window_of(v, 6'000'000).t_r == 6'000'000);
}

TEST_CASE("seek (13.2.10 row choice): the window goes to t as follow would place it, follow off", "[gui_gantt]") {
  GuiParams p;
  ViewState v;
  seed(v, p, 1);
  seek(v, 42'000'000);
  CHECK_FALSE(v.follow);
  const Window w = window_of(v, 90'000'000);  // a live t_disp elsewhere does not move it
  CHECK(w.t_l == 37'000'000);
  CHECK(w.t_r == 47'000'000);
  follow(v);
  CHECK(window_of(v, 90'000'000).t_l == 85'000'000);
}
