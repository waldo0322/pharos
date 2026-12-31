// SPDX-License-Identifier: MIT
// Test fixtures of the table screens (unit gui_tables): record stores with looks.csv and events.csv rows written
// cell by cell, snapshot state tables, and a view model over them, as the live builder or the replay service would
// fill it. Also used by the hidden-window visual check (visual_main.cpp).
#pragma once

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/record_store.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/view_model.hpp"

namespace tt {

using sim::Time;
using sim::TrackId;
using sim::gui::Cell;

inline constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// One looks.csv row; unset fields stay empty cells.
struct LookSpec {
  TrackId track = 0;
  std::string state = "DONE";
  std::string kind = "TRACK";
  std::uint64_t job = 0;
  Time start_us = -1, end_us = -1;
  std::optional<Time> rel_deadline_us;
  std::optional<Time> lateness_us;
  std::array<double, 3> x{kNaN, kNaN, kNaN};
  std::array<double, 3> v{kNaN, kNaN, kNaN};
  double nis = kNaN;
  double p_exist = kNaN, pd_hat = kNaN;
  std::optional<std::int64_t> cons_miss;
  std::optional<std::int64_t> truth_target;
  double aim_b_bw = kNaN, aim_e_bw = kNaN, accel = kNaN;
  std::optional<bool> f1_lost;
};

// One events.csv row; unset fields stay empty cells.
struct EventSpec {
  Time t_us = 0;
  std::string event;
  std::string source;
  std::optional<std::int64_t> qclass, target, track;
  std::optional<std::uint64_t> job, det;
  std::string reason, code, tag;
  std::optional<std::int64_t> i1, i2;
  double f1 = kNaN, f2 = kNaN, f3 = kNaN;
};

class Fixture {
 public:
  Fixture();

  // Interns s into the render-side string table (as a snapshot string increment would) and returns its index.
  Cell str(std::string_view s);
  std::uint64_t add_look(const LookSpec& l);
  std::uint64_t add_event(const EventSpec& e);
  // A live track row; x_upd position p (ENU m), velocity v (m/s).
  sim::gui::TrackRow& add_track(TrackId id, sim::TrackStatus status, sim::gui::InitPhase phase, std::int32_t misses,
                                std::array<double, 3> p, std::array<double, 3> v, std::string_view cls = "aircraft");
  void add_ended(TrackId id, Time t_us, std::string_view event, std::string_view reason);
  void add_eval(TrackId id, std::int64_t target, bool f1_lost, Time t_f1_us);
  // The evaluation row of an ended track at its end (replay: ViewModel::ended_eval).
  void add_ended_eval(TrackId id, std::int64_t target, bool f1_lost, Time t_f1_us);
  void add_unstarted(TrackId track, std::uint64_t job, Time release_us, Time deadline_us, Time exec_us = 0);

  // The view model at t_disp (live unless replay), built as LiveViewBuilder / the replay service would.
  sim::gui::ViewModel view(Time t_disp_us, bool truth_shown, sim::gui::GuiState state = sim::gui::GuiState::RUNNING,
                           std::int64_t wall_us = 0, sim::gui::ViewSource source = sim::gui::ViewSource::LIVE) const;

  sim::gui::RecordStores stores;
  sim::gui::RunStatic rs;
  sim::gui::GuiParams gui;
  sim::gui::Selection selection;
  sim::gui::SnapshotHeader head;
  sim::gui::BeamSnapshot beam;
  std::vector<sim::gui::TrackRow> tracks;
  std::vector<sim::gui::EndedTrackRow> ended;
  std::vector<sim::gui::EvalTrackRow> eval;
  std::vector<sim::gui::EvalTrackRow> ended_eval;
  std::vector<sim::gui::JobRow> unstarted;

 private:
  std::vector<std::string> interned_;
  std::array<std::uint64_t, sim::gui::kRingCount> next_seq_{};
};

}  // namespace tt
