// SPDX-License-Identifier: MIT
// Synthetic data for the RESOURCES tests and the visual check: record stores with looks.csv, events.csv and OCC rows
// as the GUI tap delivers them, the snapshot state the view model points to, and a small deterministic beam run
// (search, INIT, CONFIRM and TRACK looks of three tracks in two classes, decision-overhead stops, reserved blocks,
// clamps, a discarded, a cancelled and late jobs, JOB_REQUEST and TRACK_UPDATE rows, unserved jobs at the end).
// The run is generated once; advance(t) delivers its records up to t and runs the occupancy tap protocol of
// src/app/occupancy.hpp at every instant, exactly as the engine-side tap would. The same run also gives the arrays
// the evaluator would receive through IEvalTap, so a test can call eval::rt_metrics on them directly.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "app/occupancy.hpp"
#include "core/services.hpp"
#include "eval/rt_metrics.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/view_model.hpp"

namespace res_test {

using sim::JobId;
using sim::Time;
using sim::TrackId;
using sim::gui::Cell;

class Scene {
 public:
  Scene(Time t_end_us, Time bin_us, Time t_d_us = 10'000, Time t_sw_us = 0);

  Cell intern(std::string_view s);
  // One looks.csv row (the columns rt_metrics reads, the others empty).
  void look_row(const sim::core::JobRecordView& j);
  // One events.csv row; empty integers are INT64_MIN.
  void event_row(Time t, std::string_view name, std::string_view reason, TrackId track = 0, JobId job = 0,
                 std::int64_t i1 = INT64_MIN, std::int64_t i2 = INT64_MIN, std::string_view source = "DISPATCHER");
  void occ_row(const sim::app::OccBinValues& b);
  void hold_strings(bool hold) noexcept { hold_strings_ = hold; }
  void flush_strings();
  void new_run();   // empty stores, sequence numbers from 1 again

  sim::gui::ViewModel view(Time t_disp, sim::gui::GuiState state = sim::gui::GuiState::RUNNING) const;

  sim::gui::RecordStores stores;
  sim::gui::RunStatic rs;
  sim::gui::GuiParams gui;
  sim::gui::SnapshotHeader head;
  sim::gui::BeamSnapshot beam;
  sim::gui::Counters counters;
  std::vector<sim::gui::JobRow> unstarted;
  std::vector<sim::gui::TrackRow> tracks;
  std::vector<sim::gui::OccBin> occ_open;
  sim::gui::Selection selection;
  bool truth_shown = false;
  sim::gui::ViewSource source = sim::gui::ViewSource::LIVE;

 private:
  std::vector<std::string> strings_;
  std::size_t merged_ = 0;
  bool hold_strings_ = false;
  std::uint64_t seq_[sim::gui::kRingCount]{};
};

// The demo run. Construct, then advance() it; every advance delivers the records with time <= t.
class DemoRun {
 public:
  struct Options {
    Time t_end_us = 10'000'000;
    Time bin_us = 1'000'000;
    Time t_d_us = 10'000;
    Time t_sw_us = 0;
    bool l3_events = true;   // JOB_REQUEST and TRACK_UPDATE rows (GuiParams::console_level = L3)
  };
  explicit DemoRun(Options o);

  // Delivers records up to t (instants in order: rows, then the instant-boundary publication of the occupancy bins;
  // the open bins and the snapshot state at t). t = T_end ends the run: unserved rows, then close_all(T_end).
  void advance(Time t);
  // Ends a stopped run at t_last: the END publication closes the bins with t_c = t_last.
  void stop_at(Time t_last);

  Scene scene;
  Options opt;

  // What the evaluator receives (IEvalTap) up to the run end, in the rt_metrics argument orders.
  std::vector<sim::core::JobRecordView> eval_jobs;   // JobId ascending
  std::vector<sim::eval::StopSpan> eval_stops;
  std::vector<sim::eval::BlockSpan> eval_blocks;
  std::vector<sim::eval::ClampRec> eval_clamps;
  std::vector<sim::eval::TrackSpan> eval_tracks;   // post_us points into eval_posts
  std::vector<std::vector<Time>> eval_posts;
  sim::eval::RtParams params() const;
  std::vector<double> quantiles{0.5, 0.95, 0.99};

  // The bins the tap closed (in OCC ring order) and the EQ-08-038 sums of all beam intervals inserted.
  std::vector<sim::app::OccBinValues> closed_bins;
  std::array<Time, sim::app::kOccKindCount> interval_sums{};

 private:
  struct Item {
    enum class Type : std::uint8_t { LOOK, EVENT, STOP, BLOCK } type = Type::EVENT;
    Time t = 0;
    std::uint64_t order = 0;
    sim::core::JobRecordView job{};   // LOOK
    std::string name, reason, source = "DISPATCHER";
    TrackId track = 0;
    JobId job_id = 0;
    std::int64_t i1 = INT64_MIN, i2 = INT64_MIN;
    bool l3 = false;                  // an L3 event
    Time s = 0, e = 0;                // STOP (a DECISION stop), BLOCK: the interval
  };
  void deliver(const Item& it);
  void publish(Time t_last);
  std::optional<sim::app::OccRunningLook> running_at(Time t) const;
  void build();

  std::vector<Item> items_;
  struct Activity {
    sim::app::OccKind kind;
    Time s, e;
    bool look;
  };
  std::vector<Activity> beam_;
  std::size_t next_ = 0;
  Time t_last_ = -1;
  sim::app::OccupancyBins bins_;
};

// summary.csv bytes holding the rt_metrics rows and counts of v as the record bus writes them (EQ-12-001 text,
// EQ-12-015 value), with one other metric row and the count rows the operator view hides.
std::string summary_csv(const sim::eval::RtValues& v, std::span<const double> quantiles);

}  // namespace res_test
