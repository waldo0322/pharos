// SPDX-License-Identifier: MIT
// Synthetic beam-timeline data for the GANTT tests and the visual check: record stores with looks.csv and events.csv
// rows (as the GUI tap would deliver them), a RunStatic, unstarted jobs, a running look and a selection, and the view
// model over them. make_demo_scene() fills a few seconds of one beam with every 13.2.7 marker: search, INIT, CONFIRM
// and TRACK looks with a beam-switch lead, decision stops, reserved blocks, decision reports, late and
// clamped looks, a discarded and a cancelled job, pending and overdue jobs and the running look.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/gui_params.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/view_model.hpp"

namespace gantt_test {

using sim::JobId;
using sim::Time;
using sim::TrackId;
using sim::gui::Cell;
using sim::gui::JobKindCode;
using sim::gui::JobStateCode;

struct LookSpec {
  JobId job = 0;
  JobKindCode kind = JobKindCode::SEARCH;
  TrackId track = 0;
  JobStateCode state = JobStateCode::DONE;
  Time t_req = -1;        // -1: equal to release
  Time release_req = -1;  // -1: equal to release
  Time release = 0;
  Time deadline = 0;
  Time start = -1;        // -1: empty (not DONE)
  Time end = -1;
  Time t_term = -1;       // -1: end
  int k = 1;
  Time dwell = -1;        // -1: the run's t_d_us
  bool clamped = false;
  std::string end_cause;  // "" = empty
};

class Scene {
 public:
  explicit Scene(Time t_d_us = 1000, Time t_sw_us = 0, std::int64_t look_cap = 0);

  Cell intern(std::string_view s);   // string-table index, merged into the stores at once
  void look(const LookSpec& s);      // one looks.csv row into the LOOK store
  void event(Time t, std::string_view name, std::string_view reason, std::int64_t i1 = INT64_MIN,
             std::int64_t i2 = INT64_MIN, std::string_view tag = {});
  void hold_strings(bool hold) noexcept { hold_strings_ = hold; }  // strings arrive later (13.3b.6 "?")
  void flush_strings();
  // A new run in the same session: empty stores and string table, sequence numbers from 1 again.
  void new_run();

  sim::gui::ViewModel view(Time t_disp) const;

  sim::gui::RecordStores stores;
  sim::gui::RunStatic rs;
  sim::gui::GuiParams gui;
  sim::gui::Selection selection;
  std::vector<sim::gui::JobRow> unstarted;
  sim::gui::BeamSnapshot beam;
  std::uint64_t look_seq = 0;
  std::uint64_t event_seq = 0;
  std::uint64_t gui_epoch = 1;

 private:
  std::vector<std::string> strings_;  // index - 1
  std::size_t merged_ = 0;
  bool hold_strings_ = false;
};

// A few seconds of one beam with every marker kind (see above); t_disp is where the running look is.
void make_demo_scene(Scene& s, Time t_end_us, Time t_disp_us);

// The bars of TV-GUI-001 (13.8): TRACK [0, 2000), SEARCH [2000, 3000), TRACK [5000, 8000), stop DECISION
// [8000, 23000), INIT [23000, 24000) us, t_sw = 0, t_d = 1000 us, as looks.csv and events.csv rows.
void make_tv_gui_001_scene(Scene& s);

}  // namespace gantt_test
