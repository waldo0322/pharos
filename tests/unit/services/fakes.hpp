// SPDX-License-Identifier: MIT
// Test doubles of the module interface package (CH02 2.4): one minimal implementation of every cross-module
// interface, and a small run assembler that wires them through the kernel exactly as CH02 2.2.2 (Algorithm 2.1),
// 2.3.2a (queue item table) and 2.4.6 (ownership, wire()) describe. The assembler reaches every component through
// its interface only, so a member that the real run assembler will need and no interface declares fails to compile
// here. Each fake does the least that keeps one look cycle alive and writes one line per call into a shared log.
// The fakes follow the row protocol of the multi-producer CSV files (CH12 12.4.2, 12.5.2, 12.5.4, 12.6.1) with whole
// column ranges and the keys of core/records/row_builder.hpp, and the bus is strict about it (FakeBus).
#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>
#include <pharos/rng.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/control_api.hpp"
#include "core/engine.hpp"
#include "core/engine_read_view.hpp"
#include "core/errors.hpp"
#include "core/event_queue.hpp"
#include "core/geo/errors.hpp"
#include "core/messages.hpp"
#include "core/oracle_access.hpp"
#include "core/records/log_columns.hpp"   // column counts of the CSV files (header-only)
#include "core/records/row_builder.hpp"   // the row key makers (header-only)
#include "core/services.hpp"
#include "eval/evaluator_api.hpp"
#include "log/log_api.hpp"
#include "unit/kernel/null_read_view.hpp"
#include "world/ids.hpp"
#include "world/radar/sensor_api.hpp"
#include "world/radar/truth_sidecar.hpp"
#include "world/target/target_api.hpp"

// The sim_log unit defines the real struct (src/log/manifest_inputs.hpp); this test program does not include it.
namespace sim::log {
struct ManifestInputs {
  std::string policy_name;
};
}  // namespace sim::log

namespace fk {

using sim::JobId;
using sim::Time;
using sim::TrackId;
using sim::core::EventKind;
using sim::core::make_item;
using sim::plugin::JobKind;
using sim::plugin::JobState;
using sim::world::TargetId;

inline constexpr Time kDwellUs = 1000;         // t_d; t_sw = 0
inline constexpr Time kEndUs = 1'000'000;      // T_end
inline constexpr Time kEvalPeriodUs = 50'000;
inline constexpr Time kTmPeriodUs = 100'000;

struct Log {
  std::vector<std::string> calls;
  void add(std::string s) { calls.push_back(std::move(s)); }
  [[nodiscard]] std::size_t count(std::string_view s) const {
    std::size_t n = 0;
    for (const std::string& c : calls) n += (c == s) ? 1u : 0u;
    return n;
  }
  // Index of the first entry equal to s at or after `from`; calls.size() if none.
  [[nodiscard]] std::size_t find(std::string_view s, std::size_t from = 0) const {
    for (std::size_t i = from; i < calls.size(); ++i)
      if (calls[i] == s) return i;
    return calls.size();
  }
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_log: ILogSink (and through it IRecordSink). The bus is strict about the multi-producer rows, as the record
// bus of sim_log is: a part outside the file's producer columns or with a key that its maker does not build, a
// column sent twice for one key, a column still unset at row_close, a close without parts, and a row still open at
// emit_run_metrics or at the finalisation of an OK run are written to `violations`. A test of a complete run
// requires that list to be empty.
namespace rec = sim::core::records;
namespace fid = sim::core::file_id;

class FakeBus final : public sim::log::ILogSink {
 public:
  explicit FakeBus(Log& log) : log_(log) {}

  void hash_record(sim::core::StreamId s, std::span<const std::byte> encoded) override {
    ++hash_records[sim::core::stream_index(s)];
    hash_bytes += encoded.size();
  }
  void row(sim::core::FileId f, const sim::core::RowView& row) override {
    ++rows.at(f);
    if (tap_ != nullptr) tap_->row(f, row);
  }
  void row_part(sim::core::FileId f, const sim::core::RowKey& key, const sim::core::RowPart& part) override {
    const std::uint16_t n_cols = columns_of(f);
    if (n_cols == 0) return violation(f, "row_part on a file without multi-producer rows");
    if (!made_by_maker(f, key)) violation(f, "key that the maker of core/records/row_builder.hpp does not build");
    const std::size_t last = part.first_col + part.cells.size() - 1u;
    if (part.cells.empty() || part.first_col < 2 || last > n_cols) return violation(f, "column range of a part");
    std::bitset<128>& filled = open_[key_of(f, key)];
    for (std::size_t no = part.first_col; no <= last; ++no) {
      if (filled.test(no)) violation(f, "column " + std::to_string(no) + " sent twice for one key");
      filled.set(no);
    }
    ++n_parts;
  }
  void row_close(sim::core::FileId f, const sim::core::RowKey& key) override {
    const std::uint16_t n_cols = columns_of(f);
    const auto it = open_.find(key_of(f, key));
    if (n_cols == 0 || it == open_.end()) return violation(f, "row_close of a key without parts");
    for (std::size_t no = 2; no <= n_cols; ++no) {   // column 1 (run) is the bus's
      if (!it->second.test(no)) {
        violation(f, "column " + std::to_string(no) + " unset at row_close");
        break;
      }
    }
    open_.erase(it);
    closed.push_back({f, key});
    ++rows.at(f);
    log_.add(std::string("bus.row_close ") + std::string(name_of(f)));
    if (tap_ != nullptr) {   // the consumer gets every complete row, also the assembled ones (CH13 13.1.4)
      const std::vector<sim::core::Cell> cells(n_cols);
      tap_->row(f, sim::core::RowView{name_of(f), cells});
    }
  }
  void warn(std::string_view w_class, Time t_us, const sim::core::RowView& args) override {
    warnings.emplace_back(w_class);
    if (tap_ != nullptr) tap_->warn(w_class, t_us, args);
  }
  void attach(sim::core::IRecordSink* consumer) override { tap_ = consumer; }
  void begin_run(const sim::log::ManifestView& v) override {
    begun = true;
    run_id = std::string(v.run_id);
    log_.add("bus.begin_run");
  }
  sim::log::ManifestInputs& manifest() override { return manifest_; }
  void emit_run_metrics(std::span<const sim::core::records::EvalMetricRec> metric_rows) override {
    if (!open_.empty()) run_end_violation(std::to_string(open_.size()) + " rows still open at emit_run_metrics");
    n_metric_rows = metric_rows.size();
    log_.add("bus.emit_run_metrics");
  }
  sim::log::FinalResult finalize(sim::log::RunStatus status, const sim::log::RunStop* stop_or_null,
                                 std::span<const std::pair<std::string, double>> extra_perf) override {
    // A stopped run drops its open rows (CH12 12.1.2); a run that ends OK has none.
    if (status == sim::log::RunStatus::OK && !open_.empty())
      run_end_violation(std::to_string(open_.size()) + " rows left open at finalize");
    ++finalize_calls;
    final_status = status;
    if (stop_or_null != nullptr) final_stop = *stop_or_null;
    n_perf = extra_perf.size();
    log_.add("bus.finalize");
    return sim::log::FinalResult{status, {}, true};
  }

  struct Closed {
    sim::core::FileId file;
    sim::core::RowKey key;
  };
  [[nodiscard]] std::vector<sim::core::RowKey> closed_of(sim::core::FileId f) const {
    std::vector<sim::core::RowKey> out;
    for (const Closed& c : closed)
      if (c.file == f) out.push_back(c.key);
    return out;
  }
  [[nodiscard]] std::size_t open_rows() const noexcept { return open_.size(); }

  std::array<std::size_t, sim::core::kStreamCount> hash_records{};
  std::size_t hash_bytes = 0;
  std::array<std::size_t, sim::core::file_id::kCount> rows{};   // complete rows: row() calls and closed rows
  std::size_t n_parts = 0;
  std::vector<Closed> closed;                                   // closed multi-producer rows, in close order
  std::vector<std::string> violations;                          // breaches of the row protocol; empty in a good run
  std::vector<std::string> warnings;
  bool begun = false;
  std::string run_id;
  std::size_t n_metric_rows = 0;
  int finalize_calls = 0;
  sim::log::RunStatus final_status = sim::log::RunStatus::OK;
  std::optional<sim::log::RunStop> final_stop;
  std::size_t n_perf = 0;

 private:
  using Key = std::tuple<sim::core::FileId, JobId, TrackId, Time, std::uint8_t, std::uint64_t>;
  static Key key_of(sim::core::FileId f, const sim::core::RowKey& k) {
    return Key{f, k.job, k.track, k.dwell.start_us, k.dwell.idx, k.seq};
  }
  // The four files whose rows the fakes fill; 0 for every other file.
  static std::uint16_t columns_of(sim::core::FileId f) noexcept {
    switch (f) {
      case fid::kLooks: return rec::cols::Looks::kCount;
      case fid::kTracks: return rec::cols::Tracks::kCount;
      case fid::kDetections: return rec::cols::Detections::kCount;
      case fid::kUpdates: return rec::cols::Updates::kCount;
      default: return 0;
    }
  }
  static std::string_view name_of(sim::core::FileId f) noexcept {
    switch (f) {
      case fid::kLooks: return rec::cols::Looks::kName;
      case fid::kTracks: return rec::cols::Tracks::kName;
      case fid::kDetections: return rec::cols::Detections::kName;
      case fid::kUpdates: return rec::cols::Updates::kName;
      default: return "other file";
    }
  }
  // The key table at core::RowKey (services.hpp): the parts a file does not use are 0.
  static bool made_by_maker(sim::core::FileId f, const sim::core::RowKey& k) noexcept {
    sim::core::RowKey want{};
    switch (f) {
      case fid::kLooks: want = rec::looks_key(k.job, k.track); break;
      case fid::kTracks: want = rec::tracks_key(k.track); break;
      case fid::kDetections: want = rec::detection_key(k.seq); break;
      case fid::kUpdates: want = rec::update_key(k.track, k.seq); break;
      default: return false;
    }
    const bool nonzero = f == fid::kLooks ? k.job != 0 : (f == fid::kDetections ? k.seq != 0 : k.track != 0);
    return nonzero && key_of(f, want) == key_of(f, k);
  }
  void violation(sim::core::FileId f, const std::string& what) {
    violations.push_back(std::string(name_of(f)) + ": " + what);
  }
  void run_end_violation(const std::string& what) { violations.push_back("run end: " + what); }

  Log& log_;
  sim::core::IRecordSink* tap_ = nullptr;
  sim::log::ManifestInputs manifest_;
  std::map<Key, std::bitset<128>> open_;   // key -> columns sent (bit = column number)
};

// A consumer attached to the bus (the GUI tap of CH13 13.1.4 is an IRecordSink that uses row() and warn() only).
class FakeTap final : public sim::core::IRecordSink {
 public:
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override {}
  void row(sim::core::FileId, const sim::core::RowView&) override { ++n_rows; }
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override {}
  void row_close(sim::core::FileId, const sim::core::RowKey&) override {}
  void warn(std::string_view, Time, const sim::core::RowView&) override { ++n_warnings; }
  std::size_t n_rows = 0;
  std::size_t n_warnings = 0;
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_world: ITargetSim, IRadarSensor.
class FakeTargets final : public sim::world::ITargetSim {
 public:
  std::uint32_t target_count() const override { return 1; }
  sim::world::TruthState query(TargetId id, Time t_us) const override {
    ++n_queries;
    return sim::world::TruthState{t_us, id, sim::world::TargetClass::AIRCRAFT, t_us < kStopUs, {{0.0, 50e3, 3e3}},
                                  {{0.0, -200.0, 0.0}}, {{0.0, 0.0, 0.0}}, 1.0};
  }
  sim::world::TruthStateEnu query_enu(TargetId id, Time t_us) const override {
    ++n_queries;
    return sim::world::TruthStateEnu{t_us, id, sim::world::TargetClass::AIRCRAFT, t_us < kStopUs, {{0.0, 50e3, 3e3}},
                                     {{0.0, -200.0, 0.0}}, {{0.0, 0.0, 0.0}}, 1.0};
  }
  sim::world::Lifetime lifetime(TargetId) const override { return {0, kStopUs}; }
  std::optional<sim::world::CueEvent> cue(TargetId id) const override {
    sim::world::CueEvent e{id, 0, {}};
    e.cue.range_m = 50e3;
    return e;
  }
  std::span<const TargetId> target_ids() const override { return ids_; }   // ascending, fixed for the run

  static constexpr Time kStopUs = 900'000;
  mutable std::size_t n_queries = 0;

 private:
  std::array<TargetId, 1> ids_{0};
};

class FakeSensor final : public sim::world::IRadarSensor {
 public:
  FakeSensor(const sim::world::ITargetSim& targets, sim::core::IRecordSink& bus, Log& log)
      : targets_(targets), bus_(bus), log_(log) {}

  void begin_look(Time look_start_us, std::uint8_t k, Time, sim::world::TargetId) override {
    look_start_us_ = look_start_us;
    k_ = k;
    executed_ = 0;
    log_.add("sensor.begin_look");
  }
  void execute_dwell(const sim::core::DwellCommand& cmd) override {
    (void)targets_.query_enu(0, cmd.key.start_us);   // the only place that queries truth for a dwell
    kind_ = cmd.kind;
    job_ = cmd.job_id;
    ++executed_;
    log_.add("sensor.execute_dwell");
  }
  void finish_look(sim::core::LookReturn& ret, sim::world::TruthSidecar& side) override {
    ret.clear();
    side.clear();
    ret.look_start_us = look_start_us_;
    ret.k = k_;
    ret.dwells[0].key = sim::DwellKey{look_start_us_, 0};
    ret.dwells[0].executed = true;
    side.rows.push_back(sim::world::TruthRow{});
    if (kind_ != JobKind::TRACK) {   // INIT and CONFIRM looks detect the target, TRACK looks miss it
      sim::core::Detection d{};
      d.id = next_detection_++;
      d.key = ret.dwells[0].key;
      d.range_m = 50e3;
      d.t_meas_us = look_start_us_;
      ret.dwells[0].det.push_back(d);
      sim::world::TruthDet td{};
      td.id = d.id;
      td.provenance = 0;
      side.det.push_back(td);
      std::array<sim::core::Cell, 17> cells{};
      cells[4] = std::string_view("SENSOR");
      cells[7] = static_cast<std::uint64_t>(job_);
      bus_.warn("W-MONODOMAIN", look_start_us_, sim::core::RowView{"events.csv", cells});
    }
    log_.add("sensor.finish_look");
  }
  [[nodiscard]] int executed() const noexcept { return executed_; }

 private:
  const sim::world::ITargetSim& targets_;
  sim::core::IRecordSink& bus_;
  Log& log_;
  Time look_start_us_ = 0;
  std::uint8_t k_ = 0;
  int executed_ = 0;
  JobKind kind_ = JobKind::TRACK;
  JobId job_ = 0;
  sim::DetectionId next_detection_ = 1;
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_control: tracker and track management (one object: ITracker, IPredictService, ITrackManager).
class FakeTracks final : public sim::control::ITrackManager,
                         public sim::control::ITracker,
                         public sim::core::IPredictService {
 public:
  FakeTracks(sim::core::IEventSink& events, sim::core::IEvalTap& tap, sim::core::IRecordSink& bus, Log& log)
      : events_(events), tap_(tap), bus_(bus), log_(log) {}

  // ---- ITrackManager ----
  void connect(sim::control::IHostJobSink& jobs, sim::control::IHookSink& hooks) override {
    jobs_ = &jobs;
    hooks_ = &hooks;
  }
  void on_cue(const sim::core::Cue& cue, Time now) override {
    log_.add("tracks.on_cue");
    view_ = sim::TrackView{};
    view_.id = 1;
    view_.status = sim::TrackStatus::INIT;
    view_.t_created_us = now;
    view_.t_confirmed_us = -1;
    view_.cls.id = cue.class_id;
    source_id_ = cue.cue_id;
    live_.assign(1, view_.id);
    events_.enqueue(make_item(EventKind::TRACK_INIT, now, view_.id));
  }
  void on_track_init(TrackId id, Time now) override {
    log_.add("tracks.on_track_init");
    emit(sim::core::StreamId::TRACK);
    sim::core::TrackRecordView r{};
    r.kind = sim::core::TrackRecordKind::TRACK_INIT;
    r.track_id = id;
    r.t_us = now;
    r.cause = sim::core::records::InitCause::CUE;
    r.source_id = source_id_;
    tap_.track_record(r);
  }
  void on_look_end(const sim::control::LookExec& exec, const sim::core::LookReturn& ret, Time now) override {
    log_.add("tracks.on_look_end");
    const bool detected = !ret.used_dwells().empty() && !ret.used_dwells()[0].det.empty();
    if (detected) {
      const std::array<sim::DetectionId, 1> ids{ret.used_dwells()[0].det[0].id};
      sim::core::TrackRecordView r{};
      r.kind = sim::core::TrackRecordKind::TRACK_UPDATE;
      r.track_id = exec.track;
      r.t_us = now;
      r.proc_us = now;
      r.job_id = exec.job;
      r.ls_fix = exec.kind == JobKind::INIT;   // the ACQUIRE look: a least-squares fix, no updates.csv row
      r.t_post_us = ret.used_dwells()[0].det[0].t_meas_us;
      r.det_ids = ids;
      r.m_dim = 3;
      if (!r.ls_fix) {   // updates.csv 2 - 50, before the notification (CH12 12.5.4)
        const std::array<sim::core::Cell, 49> cells{};
        bus_.row_part(fid::kUpdates, rec::update_key(exec.track, ids[0]), sim::core::RowPart{2, cells});
      }
      tap_.track_record(r);
      emit(sim::core::StreamId::TRACK);
      view_.t_last_update_us = r.t_post_us;
    }
    if (exec.kind == JobKind::INIT && view_.status == sim::TrackStatus::INIT) {
      view_.status = sim::TrackStatus::CONFIRMED;   // IMMEDIATE confirmation
      view_.t_confirmed_us = now;
      sim::core::TrackRecordView r{};
      r.kind = sim::core::TrackRecordKind::TRACK_CONFIRM;
      r.track_id = exec.track;
      r.t_us = now;
      tap_.track_record(r);   // inside LOOK_END (CH02 2.3.2); record and hook follow at the TRACK_CONFIRM item
      events_.enqueue(make_item(EventKind::TRACK_CONFIRM, now, exec.track));
      (void)jobs_->request_host_look(exec.track, JobKind::CONFIRM, now);
    }
    // looks.csv 38 - 97 of every TRACK, INIT and CONFIRM look (CH12 12.5.2); detections.csv 24 - 25 of every
    // detection of the LookReturn (CH12 12.4.2).
    std::array<sim::core::Cell, 60> cells{};
    cells[0] = detected;
    bus_.row_part(fid::kLooks, rec::looks_key(exec.job, exec.track), sim::core::RowPart{38, cells});
    for (const sim::core::DwellReturn& d : ret.used_dwells()) {
      for (const sim::core::Detection& det : d.det) {
        const std::array<sim::core::Cell, 2> assoc{};
        bus_.row_part(fid::kDetections, rec::detection_key(det.id), sim::core::RowPart{24, assoc});
      }
    }
    if (exec.kind == JobKind::TRACK) {
      sim::LookOutcome o{};
      o.job_id = exec.job;
      o.track_id = exec.track;
      o.kind = sim::LookKind::TRACK;
      o.t_start_us = exec.t0_us;
      o.t_first_dwell_us = exec.ts_us;
      o.t_end_us = now;
      o.detected = detected;
      o.view_after = view_;
      hooks_->hook_look_complete(o, now);
    }
  }
  void on_track_confirm(TrackId id, Time now) override {
    log_.add("tracks.on_track_confirm");
    emit(sim::core::StreamId::TRACK);
    if (view(id) != nullptr) hooks_->hook_track_confirmed(view_, now);
  }
  void on_job_end(const sim::core::JobRecordView& r) override {
    log_.add("tracks.on_job_end");
    if (view(r.track_id) == nullptr) return;
    n_cancelled += r.state == JobState::CANCELLED ? 1 : 0;
    n_discarded += r.state == JobState::DISCARDED ? 1 : 0;
  }
  void on_tm_tick(Time) override {
    log_.add("tracks.on_tm_tick");
    for (const TrackId id : live_)
      if (id == jobs_->running_look_track()) ++tm_skips;
  }
  void on_scenario_end(Time t_end) override {
    log_.add("tracks.on_scenario_end");
    for (const TrackId id : live_) {
      emit(sim::core::StreamId::TRACK);
      hooks_->hook_track_deleted(id, sim::EndReason::SCENARIO_END, t_end);
      track_closed(id);
    }
    live_.clear();
  }
  void terminate_by_policy(TrackId id, sim::core::PolicyAction action, Time now) override {
    log_.add("tracks.terminate_by_policy");
    if (view(id) == nullptr) return;
    const bool shed = action == sim::core::PolicyAction::SHED;
    tap_.policy_action(id, now, action);                                    // (1)
    tap_.before_track_removed(id, now, shed ? sim::core::TerminationReason::SHED
                                            : sim::core::TerminationReason::REJECT);   // (2)
    emit(sim::core::StreamId::TRACK);                                       // (3) END record
    jobs_->cancel_jobs_of_track(id, now);                                   // (4)
    hooks_->hook_track_deleted(id, shed ? sim::EndReason::SHED : sim::EndReason::REJECT, now);   // (5)
    track_closed(id);                                                       //     tracks.csv 2 - 20, 32
    live_.clear();                                                          // (6)
  }
  const sim::TrackView* view(TrackId id) const override {
    return (!live_.empty() && live_[0] == id) ? &view_ : nullptr;
  }
  std::span<const TrackId> live_tracks() const override { return live_; }
  sim::control::InitPhase init_phase(TrackId) const override { return sim::control::InitPhase::ACQUIRE; }

  // ---- ITracker ----
  sim::PredictResult predict_state(TrackId id, Time) const override {
    sim::PredictResult r{};
    r.status = view(id) != nullptr ? sim::PlanStatus::OK : sim::PlanStatus::NO_TRACK;
    r.x_pred = {{0.0, 50e3, 3e3, 0.0, -200.0, 0.0}};
    return r;
  }
  sim::PosCovResult predict_pos_cov(TrackId id, Time) const override {
    sim::PosCovResult r{};
    r.status = view(id) != nullptr ? sim::PlanStatus::OK : sim::PlanStatus::NO_TRACK;
    return r;
  }
  sim::Vec<3> accel_estimate(TrackId, Time) const override { return {{0.0, 0.0, 0.0}}; }
  sim::SnrPlan expected_snr_db(TrackId, std::int8_t, std::int8_t, Time) const override {
    return {sim::PlanStatus::NO_ESTIMATE, 0.0, 0.0};
  }
  double plan_pd(TrackId, std::int8_t, std::int8_t, Time, std::uint8_t) const override { return 0.9; }

  // ---- IPredictService ----
  std::optional<sim::PredictResult> predict(TrackId id, Time t_us) const override {
    if (view(id) == nullptr) return std::nullopt;
    return predict_state(id, t_us);
  }
  std::optional<sim::Vec<3>> accel(TrackId id, Time t_us) const override {
    if (view(id) == nullptr) return std::nullopt;
    return accel_estimate(id, t_us);
  }

  int tm_skips = 0;
  int n_cancelled = 0, n_discarded = 0;                  // own job ends of the live track (on_job_end)
  int closed_cancelled = -1, closed_discarded = -1;      // the two counts when its tracks.csv columns were sent

 private:
  void emit(sim::core::StreamId s) {
    const std::array<std::byte, 8> bytes{};
    bus_.hash_record(s, bytes);
  }
  // The last output of a termination (CH12 12.6.1): tracks.csv 2 - 20 and 32, after the cancellations of step (4).
  void track_closed(TrackId id) {
    closed_cancelled = n_cancelled;
    closed_discarded = n_discarded;
    const std::array<sim::core::Cell, 19> cells{};
    bus_.row_part(fid::kTracks, rec::tracks_key(id), sim::core::RowPart{2, cells});
    const std::array<sim::core::Cell, 1> class_id{};
    bus_.row_part(fid::kTracks, rec::tracks_key(id), sim::core::RowPart{32, class_id});
  }
  sim::core::IEventSink& events_;
  sim::core::IEvalTap& tap_;
  sim::core::IRecordSink& bus_;
  Log& log_;
  sim::control::IHostJobSink* jobs_ = nullptr;
  sim::control::IHookSink* hooks_ = nullptr;
  sim::TrackView view_{};
  std::uint64_t source_id_ = 0;
  std::vector<TrackId> live_;
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_control: resource manager. Lowest JobId among the RELEASED jobs starts; k = 1; t_sw = 0.
class FakeRrm final : public sim::control::IResourceManager {
 public:
  FakeRrm(sim::core::IEventSink& events, sim::core::IEvalTap& tap, sim::core::IRecordSink& bus,
          const sim::control::ITracker& tracker, Log& log)
      : events_(events), tap_(tap), bus_(bus), tracker_(tracker), log_(log) {}

  // ---- IResourceManager ----
  void connect(sim::control::IDispatchHook& hook, sim::control::IHookSink& hooks) override {
    hook_ = &hook;
    hooks_ = &hooks;
  }
  void enqueue_initial_items() override {
    log_.add("rrm.enqueue_initial_items");
    events_.enqueue(make_item(EventKind::FRAME_BOUNDARY, 200'000, 0, 0, /*frame*/ 0));
  }
  bool stale(const sim::core::QueueItem& item) const override {
    const auto kind = static_cast<EventKind>(item.kind);
    if (kind != EventKind::JOB_RELEASE && kind != EventKind::JOB_EXPIRE) return false;
    const sim::plugin::JobView* j = find(item.a);
    if (j == nullptr || j->version != item.version) return true;
    if (kind == EventKind::JOB_RELEASE) return j->state != JobState::PENDING;
    return j->state != JobState::PENDING && j->state != JobState::RELEASED;
  }
  void on_track_init(TrackId track, Time now) override {
    log_.add("rrm.on_track_init");
    const JobId first = new_job(JobKind::INIT, track, now, now);
    events_.enqueue(make_item(EventKind::JOB_EXPIRE, now + 2000, first, 0, first));   // stale by then: the job is DONE
    const JobId second = new_job(JobKind::INIT, track, now, now);                      // never starts: beam busy
    events_.enqueue(make_item(EventKind::JOB_EXPIRE, now + 500, second, 0, second));
  }
  void on_job_release(JobId id, std::uint32_t, Time) override {
    log_.add("rrm.on_job_release");
    at(id).state = JobState::RELEASED;
  }
  void on_job_expire(JobId id, std::uint32_t, Time now) override {
    log_.add("rrm.on_job_expire");
    sim::plugin::JobView& j = at(id);
    j.state = JobState::DISCARDED;
    job_out(j, sim::core::records::JobEndCause::EXPIRY, now);
    emit();
    hooks_->hook_job_discarded(j, now);
  }
  sim::core::DispatchResult dispatch(Time now) override {
    if (running_ != 0) return sim::core::DispatchResult::BEAM_BUSY;
    log_.add("rrm.dispatch");
    has_look_ = false;
    sim::plugin::JobView* next = nullptr;
    for (sim::plugin::JobView& j : jobs_)
      if (j.state == JobState::RELEASED && j.release_us <= now) {
        next = &j;
        break;
      }
    if (next == nullptr) return sim::core::DispatchResult::NOT_STARTED;
    if (hook_->has_l2() && hook_->l2_mode() == sim::plugin::L2Mode::KEY) (void)hook_->key(*next, now);
    next->state = JobState::RUNNING;
    next->start_us = now;
    next->end_us = now + kDwellUs;
    running_ = next->id;
    idle_called_ = false;
    const Time ts = now;   // t_sw = 0
    look_.exec = sim::control::LookExec{};
    look_.exec.job = next->id;
    look_.exec.kind = next->kind;
    look_.exec.track = next->track;
    look_.exec.t0_us = now;
    look_.exec.ts_us = ts;
    look_.exec.k = 1;
    look_.exec.dwell_us = kDwellUs;
    look_.exec.combine = 1;
    look_.cmd = {};
    if (next->kind != JobKind::SEARCH) {   // a SEARCH look only occupies the timeline: no dwell is computed
      const sim::PredictResult pred = tracker_.predict_state(next->track, ts);
      const sim::core::DwellAim aim{50e3, 0.0, 0.06, kDwellUs};
      tap_.before_pointing(next->track, now, pred, aim);   // every look whose job has a track
      sim::core::DwellCommand& c = cmd_[0];
      c = sim::core::DwellCommand{};
      c.key = sim::DwellKey{ts, 0};
      c.look_start_us = ts;
      c.look_k = 1;
      c.dwell_us = kDwellUs;
      c.kind = next->kind;
      c.r_hat_m = aim.r_hat_m;
      c.b_hat_rad = aim.b_hat_rad;
      c.e_hat_rad = aim.e_hat_rad;
      c.waveform = 8;
      c.job_id = next->id;
      c.track_id = next->track;
      look_.exec.r_hat_m[0] = aim.r_hat_m;
      look_.cmd = std::span<const sim::core::DwellCommand>(cmd_.data(), 1);
      events_.enqueue(make_item(EventKind::DWELL_START, ts, 0, 0, 0));
    }
    const std::uint64_t target = next->kind == JobKind::SEARCH ? next->id : next->track;
    events_.enqueue(make_item(EventKind::LOOK_END, ts + kDwellUs, target, 0, next->id, static_cast<std::uint64_t>(ts)));
    has_look_ = true;
    return sim::core::DispatchResult::STARTED;
  }
  const sim::control::StartedLook* started_look() const override { return has_look_ ? &look_ : nullptr; }
  bool idle_hook_due(Time) override {
    if (idle_called_) return false;
    idle_called_ = true;
    return hook_->has_l2();
  }
  void on_look_end_host(JobId id, Time now) override {
    log_.add("rrm.on_look_end_host");
    sim::plugin::JobView& j = at(id);
    j.state = JobState::DONE;
    running_ = 0;
    job_out(j, sim::core::records::JobEndCause::NONE, now);
    emit();
  }
  void search_next(JobId, Time) override { log_.add("rrm.search_next"); }
  void on_block_or_frame(std::uint16_t kind, std::uint64_t n, Time now) override {
    log_.add("rrm.on_block_or_frame");
    if (static_cast<EventKind>(kind) != EventKind::FRAME_BOUNDARY) return;
    tap_.stop_record(sim::core::StopKind::DECISION, now, now + 10);
    tap_.reserved_block(n, now, now + 20);
    const JobId id = new_job(JobKind::SEARCH, 0, now, now);
    at(id).state = JobState::RELEASED;
    tap_.clamp_record(id, now - 5, now);
  }
  void on_scenario_end(Time t_end) override {
    log_.add("rrm.on_scenario_end");
    for (const sim::plugin::JobView& j : jobs_)
      if (j.state == JobState::PENDING || j.state == JobState::RELEASED)
        job_out(j, sim::core::records::JobEndCause::SCENARIO_END, t_end);
  }
  void fill_look_row(JobId id, Time now) override {
    log_.add("rrm.fill_look_row");
    const auto it = std::find(open_rows_.begin(), open_rows_.end(), id);
    if (it == open_rows_.end()) {
      sim::core::abort_run_from(sim::core::Source::DISPATCHER, sim::core::ErrorClass::RES, now, "INTERNAL",
                                "looks.csv columns of job {}, which has no open row", id);
    }
    open_rows_.erase(it);
    const sim::plugin::JobView& j = at(id);
    std::array<sim::core::Cell, 36> cells{};   // columns 2 - 37
    cells[0] = static_cast<std::uint64_t>(id);
    bus_.row_part(fid::kLooks, rec::looks_key(id, j.track), sim::core::RowPart{2, cells});
    const std::array<sim::core::Cell, 1> dwell{sim::core::Cell{kDwellUs}};   // column 126
    bus_.row_part(fid::kLooks, rec::looks_key(id, j.track), sim::core::RowPart{126, dwell});
    // 38 - 97 empty for a job that track management gives no columns: not DONE, or SEARCH.
    if (j.state != JobState::DONE || j.kind == JobKind::SEARCH) {
      const std::array<sim::core::Cell, 60> none{};
      bus_.row_part(fid::kLooks, rec::looks_key(id, j.track), sim::core::RowPart{38, none});
    }
  }
  std::optional<sim::plugin::JobView> job(JobId id) const override {
    const sim::plugin::JobView* j = find(id);
    return j != nullptr ? std::optional<sim::plugin::JobView>(*j) : std::nullopt;
  }
  std::span<const sim::plugin::JobView> host_jobs() const override {
    host_jobs_.clear();
    for (const sim::plugin::JobView& j : jobs_)
      if (j.state == JobState::RUNNING || j.state == JobState::PENDING || j.state == JobState::RELEASED)
        host_jobs_.push_back(j);
    return host_jobs_;
  }

  // ---- IHostJobSink ----
  JobId request_host_look(TrackId track, JobKind kind, Time now) override {
    log_.add("rrm.request_host_look");
    return new_job(kind, track, now, now);
  }
  void cancel_jobs_of_track(TrackId track, Time now) override {
    log_.add("rrm.cancel_jobs_of_track");
    for (sim::plugin::JobView& j : jobs_)
      if (j.track == track && (j.state == JobState::PENDING || j.state == JobState::RELEASED)) {
        j.state = JobState::CANCELLED;
        job_out(j, sim::core::records::JobEndCause::TRACK_END, now);
        emit();
      }
  }
  TrackId running_look_track() const override {
    const sim::plugin::JobView* j = find(running_);
    return (j != nullptr && j->kind != JobKind::SEARCH) ? j->track : 0;
  }

  // ---- plug-in action effect: internal seam between the plug-in host and the resource manager (same unit) ----
  JobId request_track_look(TrackId track, Time release_us, Time now) {
    log_.add("rrm.request_track_look");
    return new_job(JobKind::TRACK, track, release_us, now);
  }

 private:
  JobId new_job(JobKind kind, TrackId track, Time release_us, Time now) {
    sim::plugin::JobView j{};
    j.id = jobs_.size() + 1;
    j.kind = kind;
    j.track = track;
    j.state = JobState::PENDING;
    j.mode = sim::plugin::ReleaseMode::EXPLICIT;
    j.request_us = now;
    j.release_req_us = release_us;
    j.release_us = release_us;
    j.deadline_us = release_us + 100'000;
    j.expiry_us = j.latest_start_us = j.period_us = j.fixed_start_us = sim::plugin::kNoTime;
    j.start_us = j.end_us = sim::plugin::kNoTime;
    j.k = 1;
    j.waveform = 8;
    j.exec_us = kDwellUs;
    j.search_cell = -1;
    jobs_.push_back(j);
    if (kind != JobKind::SEARCH) events_.enqueue(make_item(EventKind::JOB_RELEASE, release_us, j.id, 0, j.id));
    return j.id;
  }
  static sim::core::JobRecordView record_of(const sim::plugin::JobView& j, sim::core::records::JobEndCause cause,
                                            Time now) {
    sim::core::JobRecordView r{};
    r.job_id = j.id;
    r.kind = j.kind;
    r.track_id = j.track;
    r.request_us = j.request_us;
    r.release_req_us = j.release_req_us;
    r.release_us = j.release_us;
    r.deadline_req_us = j.deadline_us;
    r.deadline_us = j.deadline_us;
    r.start_us = j.start_us;
    r.end_us = j.end_us;
    r.k = j.k;
    r.dwell_us = kDwellUs;
    r.waveform[0] = j.waveform;
    r.state = j.state;
    r.end_cause = cause;
    r.t_state_us = now;
    r.clamped = j.clamped;
    r.mode = j.mode;
    return r;
  }
  // The JOB record of a job: the tap call opens its looks.csv row, which fill_look_row writes (CH12 12.5.1).
  void job_out(const sim::plugin::JobView& j, sim::core::records::JobEndCause cause, Time now) {
    open_rows_.push_back(j.id);
    tap_.job_record(record_of(j, cause, now));
  }
  void emit() {
    const std::array<std::byte, 8> bytes{};
    bus_.hash_record(sim::core::StreamId::TIMELINE, bytes);
  }
  sim::plugin::JobView& at(JobId id) { return jobs_.at(static_cast<std::size_t>(id - 1)); }
  const sim::plugin::JobView* find(JobId id) const {
    return (id >= 1 && id <= jobs_.size()) ? &jobs_[static_cast<std::size_t>(id - 1)] : nullptr;
  }

  sim::core::IEventSink& events_;
  sim::core::IEvalTap& tap_;
  sim::core::IRecordSink& bus_;
  const sim::control::ITracker& tracker_;
  Log& log_;
  sim::control::IDispatchHook* hook_ = nullptr;
  sim::control::IHookSink* hooks_ = nullptr;
  std::vector<sim::plugin::JobView> jobs_;         // index = JobId - 1
  mutable std::vector<sim::plugin::JobView> host_jobs_;
  std::vector<JobId> open_rows_;                   // jobs with a JOB record whose looks.csv columns are not sent
  JobId running_ = 0;
  bool idle_called_ = false;
  bool has_look_ = false;
  sim::control::StartedLook look_{};
  std::array<sim::core::DwellCommand, sim::core::kMaxLookDwells> cmd_{};
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_core services implemented by the run assembler's helpers.
class FakeRng final : public sim::core::IPluginRngFactory {
 public:
  sim::rng::Stream make(std::uint64_t entity, std::uint64_t index) override {
    return sim::rng::Stream(0x9E3779B97F4A7C15ull ^ (entity << 32) ^ index, &slot);
  }
  sim::rng::DrawSlot slot{0, 0};
};

class FakeOracle final : public sim::core::IOracleAccess {
 public:
  FakeOracle(const sim::eval::IEvalReadView& eval, const sim::world::ITargetSim& targets)
      : eval_(eval), targets_(targets) {}
  std::optional<sim::Vec<3>> accel_enu_mps2(TrackId track, Time t_us) const override {
    const std::optional<TargetId> target = eval_.bound_target(track);
    if (!target) return std::nullopt;
    return targets_.query_enu(*target, t_us).a_enu_mps2;
  }

 private:
  const sim::eval::IEvalReadView& eval_;
  const sim::world::ITargetSim& targets_;
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_control: plug-in host with one built-in "plug-in" (L1 + L2 KEY + L3) and the hook data slots.
class FakeHost final : public sim::control::IPluginHost {
 public:
  FakeHost(FakeRrm& rrm, sim::control::ITrackManager& tracks, const sim::control::ITracker& tracker,
           sim::core::IEventSink& events, sim::core::IEvalTap& tap, sim::core::IRecordSink& bus,
           sim::core::IPluginRngFactory& rng, const sim::core::IOracleAccess* oracle_or_null, Log& log)
      : rrm_(rrm), tracks_(tracks), tracker_(tracker), events_(events), tap_(tap), bus_(bus), rng_(rng),
        oracle_(oracle_or_null), log_(log) {}

  // ---- IPluginHost ----
  void init_all(Time) override {
    log_.add("plugins.init_all");
    sim::rng::Stream s = rng_.make(/*entity*/ 0, /*index*/ 0);
    first_draw = s.next();
    events_.enqueue(make_item(EventKind::PLUGIN_TIMER, 50'000, /*plug-in index*/ 0, 0, /*tag*/ 7, /*layer*/ 1));
  }
  void deliver(const sim::core::QueueItem& item) override {
    const auto kind = static_cast<EventKind>(item.kind);
    log_.add(std::string("plugins.deliver ") + std::string(sim::core::kind_name(item.kind)));
    const Time now = item.key.t_us;
    switch (kind) {
      case EventKind::HOOK_TRACK_CONFIRMED: {
        const Slot& s = slots_.at(item.a);
        visible_ = s.view.id;
        (void)rrm_.request_track_look(s.view.id, 100'000, now);   // the L1 "plug-in" asks for the first TRACK look
        break;
      }
      case EventKind::HOOK_LOOK_COMPLETE: {
        const Slot& s = slots_.at(item.a);
        seen_job = s.job.id;
        (void)tracker_.plan_pd(s.outcome.track_id, 8, 1, now, 0);
        if (!s.outcome.detected) {   // the L3 "plug-in" drops a track whose look missed
          (void)rrm_.request_track_look(s.outcome.track_id, 300'000, now);
          tracks_.terminate_by_policy(s.outcome.track_id, sim::core::PolicyAction::SHED, now);
        }
        break;
      }
      case EventKind::HOOK_TRACK_DELETED:
      case EventKind::HOOK_JOB_DISCARDED:
      case EventKind::FRAME_BOUNDARY:
        break;
      case EventKind::PLUGIN_TIMER:
        tap_.decision_record(0, 0, now);
        counters_[0].sum += 1.0;
        if (oracle_ != nullptr) oracle_answer = oracle_->accel_enu_mps2(1, now).has_value();
        break;
      default:
        sim::core::abort_run_from(sim::core::Source::PLUGIN, sim::core::ErrorClass::RES, now, "INTERNAL",
                                  "deliver: kind {}", item.kind);
    }
    if (item.key.cls == 4) slots_.at(item.a).used = false;   // slot back to the pool after delivery
  }
  void finalize_all(Time) override {
    log_.add("plugins.finalize_all");
    const std::array<std::byte, 8> bytes{};
    bus_.hash_record(sim::core::StreamId::TIMELINE, bytes);   // timeline COUNT record (CH12 12.8.4)
  }
  const sim::plugin::TimelineView& timeline() const override { return timeline_; }
  std::span<const sim::core::PluginCounterValue> counter_sums() const override { return counters_; }

  // ---- IDispatchHook ----
  bool has_l2() const override { return true; }
  sim::plugin::L2Mode l2_mode() const override { return sim::plugin::L2Mode::KEY; }
  sim::plugin::DispatchKey key(const sim::plugin::JobView& job, Time) override {
    ++key_calls;
    return {static_cast<double>(job.deadline_us), 0.0};
  }
  std::optional<JobId> select_next(std::span<const sim::plugin::JobView>, Time) override { return std::nullopt; }
  void on_beam_idle(Time) override { log_.add("plugins.on_beam_idle"); }

  // ---- IHookSink ----
  void hook_look_complete(const sim::LookOutcome& outcome, Time now) override {
    const std::uint64_t i = take();
    slots_[i].outcome = outcome;
    slots_[i].job = rrm_.job(outcome.job_id).value();
    events_.enqueue(make_item(EventKind::HOOK_LOOK_COMPLETE, now, outcome.track_id, 0, i));
  }
  void hook_track_deleted(TrackId track, sim::EndReason reason, Time now) override {
    if (track != visible_) return;   // plug-ins never saw this track
    deleted.push_back({track, now, reason});
    visible_ = 0;
    if (reason == sim::EndReason::SCENARIO_END) return;
    const std::uint64_t i = take();
    slots_[i].track = track;
    slots_[i].reason = reason;
    events_.enqueue(make_item(EventKind::HOOK_TRACK_DELETED, now, track, 0, i));
  }
  void hook_track_confirmed(const sim::TrackView& view, Time now) override {
    const std::uint64_t i = take();
    slots_[i].view = view;
    events_.enqueue(make_item(EventKind::HOOK_TRACK_CONFIRMED, now, view.id, 0, i));
  }
  void hook_job_discarded(const sim::plugin::JobView& job, Time now) override {
    const std::uint64_t i = take();
    slots_[i].job = job;
    events_.enqueue(make_item(EventKind::HOOK_JOB_DISCARDED, now, job.track, 0, i));
  }

  [[nodiscard]] std::size_t slots_in_use() const {
    std::size_t n = 0;
    for (const Slot& s : slots_) n += s.used ? 1u : 0u;
    return n;
  }
  std::uint64_t first_draw = 0;
  JobId seen_job = 0;
  int key_calls = 0;
  bool oracle_answer = false;
  std::vector<sim::plugin::DeletedTrack> deleted;

 private:
  struct Slot {   // one hook data slot (CH02 2.3.2a)
    bool used = false;
    TrackId track = 0;
    sim::EndReason reason = sim::EndReason::NONE;
    sim::TrackView view{};
    sim::LookOutcome outcome{};
    sim::plugin::JobView job{};
  };
  std::uint64_t take() {   // smallest free slot
    for (std::size_t i = 0; i < slots_.size(); ++i)
      if (!slots_[i].used) {
        slots_[i].used = true;
        return i;
      }
    slots_.emplace_back();
    slots_.back().used = true;
    return slots_.size() - 1;
  }

  FakeRrm& rrm_;   // the concrete resource manager: internal seam of the unit (action effects)
  sim::control::ITrackManager& tracks_;
  const sim::control::ITracker& tracker_;
  sim::core::IEventSink& events_;
  sim::core::IEvalTap& tap_;
  sim::core::IRecordSink& bus_;
  sim::core::IPluginRngFactory& rng_;
  const sim::core::IOracleAccess* oracle_;
  Log& log_;
  std::vector<Slot> slots_;
  TrackId visible_ = 0;
  kt::NullTimelineView timeline_;
  std::array<sim::core::PluginCounterValue, 1> counters_{{{0, 0, 0.0}}};
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_eval: IEvaluator (and through it IEvalReadView).
class FakeEvaluator final : public sim::eval::IEvaluator {
 public:
  FakeEvaluator(const sim::world::ITargetSim& targets, const sim::core::IPredictService& predict,
                sim::core::IRecordSink& bus, Log& log)
      : targets_(targets), predict_(predict), bus_(bus), log_(log) {}

  void on_truth_spawn(TargetId, Time) override { log_.add("eval.on_truth_spawn"); }
  void on_cue(const sim::world::CueEvent& e) override {
    log_.add("eval.on_cue");
    cue_target_ = e.target;
  }
  void on_sidecar(const sim::world::TruthSidecar& side) override {
    log_.add("eval.on_sidecar");
    n_sidecar_det += side.det.size();
  }
  void on_eval_tick(Time t) override {
    log_.add("eval.on_eval_tick");
    if (t >= kEndUs) return;
    (void)targets_.query(0, t);
    if (predict_.predict(1, t).has_value()) ++n_predictions;
  }
  void check_before_pointing(TrackId, Time, const sim::PredictResult&, const sim::core::DwellAim&) override {
    log_.add("eval.check_before_pointing");
  }
  void on_track_record(const sim::core::TrackRecordView& r) override {
    log_.add("eval.on_track_record");
    track_records.push_back(r.kind);
    if (r.kind == sim::core::TrackRecordKind::TRACK_INIT) {
      bound_ = cue_target_;
      tracks_.push_back(r.track_id);
    }
    if (r.kind == sim::core::TrackRecordKind::TRACK_UPDATE) {
      n_update_dets += r.det_ids.size();
      if (!r.ls_fix) {   // updates.csv 51 - 61, the key of track management's part (CH12 12.5.4)
        const std::array<sim::core::Cell, 11> cells{};
        const sim::DetectionId first = r.det_ids.empty() ? sim::DetectionId{0} : r.det_ids.front();
        bus_.row_part(fid::kUpdates, rec::update_key(r.track_id, first), sim::core::RowPart{51, cells});
      }
    }
  }
  void check_at_termination(TrackId, Time, sim::core::TerminationReason reason) override {
    log_.add("eval.check_at_termination");
    termination = reason;
    bound_.reset();
  }
  void on_job_record(const sim::core::JobRecordView& r) override {
    log_.add("eval.on_job_record");
    job_states.push_back(r.state);
    job_causes.push_back(r.end_cause);
  }
  void on_policy_action(TrackId, Time, sim::core::PolicyAction) override { log_.add("eval.on_policy_action"); }
  void on_stop(sim::core::StopKind, Time, Time) override { log_.add("eval.on_stop"); }
  void on_reserved_block(std::uint64_t, Time, Time) override { log_.add("eval.on_reserved_block"); }
  void on_clamp(JobId, Time, Time) override { log_.add("eval.on_clamp"); }
  void on_decision(std::uint16_t, std::uint16_t, Time) override { log_.add("eval.on_decision"); }
  void on_truth_end(TargetId, Time, sim::world::TruthEndReason) override { log_.add("eval.on_truth_end"); }
  void on_scenario_end(Time) override { log_.add("eval.on_scenario_end"); }
  void fill_look_row(JobId job, TrackId track, Time) override {
    log_.add("eval.fill_look_row");
    const std::array<sim::core::Cell, 28> cells{};   // columns 98 - 125, all missing
    bus_.row_part(fid::kLooks, rec::looks_key(job, track), sim::core::RowPart{98, cells});
  }
  sim::eval::RunEvalSummary finish() override {
    log_.add("eval.finish");
    for (const TrackId id : tracks_) {   // tracks.csv 21 - 31 of every track of the run (CH12 12.6.1)
      const std::array<sim::core::Cell, 11> cells{};
      bus_.row_part(fid::kTracks, rec::tracks_key(id), sim::core::RowPart{21, cells});
    }
    sim::eval::RunEvalSummary s;
    s.rows.push_back({1, "FAIL_FRAC", "ALL", sim::core::records::Form::RATIO, true, 0.0, 1.0, std::nullopt, 1});
    s.rows.push_back({0, "N_LOOKS", "ALL", sim::core::records::Form::COUNT, true, std::nullopt, std::nullopt,
                      std::nullopt, 5});
    const std::array<std::byte, 8> bytes{};
    bus_.hash_record(sim::core::StreamId::EVAL, bytes);   // TARGET record
    return s;
  }
  void emit_quant() override {
    log_.add("eval.emit_quant");
    const std::array<std::byte, 8> bytes{};
    bus_.hash_record(sim::core::StreamId::EVAL, bytes);   // QUANT record
  }

  // ---- IEvalReadView ----
  std::optional<TargetId> bound_target(TrackId) const override { return bound_; }
  sim::eval::TrackEval track_eval(TrackId) const override {
    return {bound_.value_or(sim::world::kNoTarget), false, -1, false};
  }
  sim::eval::TargetEval target_eval(TargetId) const override {
    return {sim::eval::TargetEvalState::OPEN, sim::core::records::Cause::NONE, 0};
  }

  std::size_t n_sidecar_det = 0;
  std::size_t n_predictions = 0;
  std::size_t n_update_dets = 0;
  std::vector<sim::core::TrackRecordKind> track_records;
  std::vector<JobState> job_states;
  std::vector<sim::core::records::JobEndCause> job_causes;
  std::optional<sim::core::TerminationReason> termination;

 private:
  const sim::world::ITargetSim& targets_;
  const sim::core::IPredictService& predict_;
  sim::core::IRecordSink& bus_;
  Log& log_;
  TargetId cue_target_ = sim::world::kNoTarget;
  std::optional<TargetId> bound_;
  std::vector<TrackId> tracks_;   // every track of the run, from the TRACK_INIT notifications
};

// ---------------------------------------------------------------------------------------------------------------------
// sim_app: the run assembler. Owns the run objects in the CH02 2.4.6 member order and implements the engine
// handlers (2.4.1), the evaluator tap and the event sink (2.4.4) and the read view (CH13 13.3b.4).
// It closes the multi-producer rows as the product's run assembler does: a looks.csv row per JOB record at the
// CH12 12.5.1 row time (IResourceManager::fill_look_row, IEvaluator::fill_look_row, row_close), a detections.csv row
// per detection after track management, an updates.csv row after each TRACK_UPDATE notification that is not a
// least-squares fix, and the tracks.csv rows in the run-end stage (close_track_rows).
class MiniRunContext final : public sim::core::IEngineHandlers,
                             public sim::core::IEvalTap,
                             public sim::core::IEventSink,
                             public sim::core::EngineReadView {
 public:
  struct Faults {
    Time geo_error_at_eval_tick_us = -1;   // an EVAL_TICK handler at this time throws sim::geo::DomainError
  };

  MiniRunContext(sim::log::ILogSink& bus, sim::core::IStepObserver* observer_or_null, Log& log, Faults faults = {})
      : bus_(bus),
        log_(log),
        faults_(faults),
        sensor_impl_(targets_impl_, bus, log),
        tracks_impl_(*this, *this, bus, log),
        evaluator_impl_(targets_impl_, tracks_impl_, bus, log),
        oracle_impl_(evaluator_impl_, targets_impl_),
        rrm_impl_(*this, *this, bus, tracks_impl_, log),
        plugins_impl_(rrm_impl_, tracks_impl_, tracks_impl_, *this, *this, bus, rng_, &oracle_impl_, log),
        engine_(sim::core::EngineLimits{1024, 1000}, *this, observer_or_null) {}

  void wire() {   // CH02 2.4.6: the references that point at later-built objects
    tracks_.connect(rrm_, plugins_);
    rrm_.connect(plugins_, plugins_);
  }
  void enqueue_initial_items() {   // CH03 3.3.2 steps 1 - 5
    engine_.enqueue(make_item(EventKind::SCENARIO_END, kEndUs, 0));
    for (const TargetId id : targets_impl_.target_ids())
      engine_.enqueue(make_item(EventKind::TRUTH_SPAWN, targets_.lifetime(id).t_spawn_us, id));
    engine_.enqueue(make_item(EventKind::EVAL_TICK, 0, 0));
    engine_.enqueue(make_item(EventKind::TM_TICK, kTmPeriodUs, 0, 0, /*check number*/ 1));
    rrm_.enqueue_initial_items();
  }

  // Run-end stage, after IEvaluator::finish(): the tracks.csv rows close in TrackId order (CH12 Algorithm 12.1b).
  void close_track_rows() {
    std::sort(track_ids_.begin(), track_ids_.end());
    for (const TrackId id : track_ids_) bus_.row_close(fid::kTracks, rec::tracks_key(id));
  }

  sim::core::Engine& engine() noexcept { return engine_; }
  sim::control::IPluginHost& plugins() noexcept { return plugins_; }
  sim::control::IResourceManager& rrm() noexcept { return rrm_; }
  sim::eval::IEvaluator& evaluator() noexcept { return evaluator_; }
  FakeTargets& targets_fake() noexcept { return targets_impl_; }
  FakeSensor& sensor_fake() noexcept { return sensor_impl_; }
  FakeTracks& tracks_fake() noexcept { return tracks_impl_; }
  FakeEvaluator& evaluator_fake() noexcept { return evaluator_impl_; }
  FakeHost& plugins_fake() noexcept { return plugins_impl_; }
  FakeRng& rng_fake() noexcept { return rng_; }
  std::uint32_t cue_count() const noexcept { return cue_counter_; }

  // ---- core::IEngineHandlers (CH02 2.4.1) ----
  bool stale(const sim::core::QueueItem& e) const override {
    const auto kind = static_cast<EventKind>(e.kind);
    return (kind == EventKind::JOB_RELEASE || kind == EventKind::JOB_EXPIRE) && rrm_.stale(e);
  }
  bool wakes_control(const sim::core::QueueItem& e) const override {
    return sim::core::wakes_control_class(e.key.cls);
  }
  void handle(const sim::core::QueueItem& e) override {   // the table of CH02 2.3.2a
    const auto kind = static_cast<EventKind>(e.kind);
    const Time t = e.key.t_us;
    const std::uint64_t target = sim::core::target_of(e.key);
    last_kind_ = e.kind;
    log_.add(std::string("handle ") + std::string(sim::core::kind_name(e.kind)));
    switch (kind) {
      case EventKind::TRUTH_SPAWN: {
        const auto id = static_cast<TargetId>(target);
        emit(sim::core::StreamId::TRUTH);
        evaluator_.on_truth_spawn(id, t);
        const sim::world::Lifetime life = targets_.lifetime(id);
        if (life.t_stop_us < kEndUs)
          engine_.enqueue(make_item(EventKind::TRUTH_END, life.t_stop_us, id, 0,
                                    static_cast<std::uint64_t>(sim::world::TruthEndReason::DECLARED_END)));
        if (const std::optional<sim::world::CueEvent> cue = targets_.cue(id))
          engine_.enqueue(make_item(EventKind::CUE, cue->t_us, id));
        break;
      }
      case EventKind::TRUTH_END:
        emit(sim::core::StreamId::TRUTH);
        evaluator_.on_truth_end(static_cast<TargetId>(target), t, static_cast<sim::world::TruthEndReason>(e.a));
        break;
      case EventKind::LOOK_END:
        on_look_end(e.a, t);
        break;
      case EventKind::EVAL_TICK: {
        if (t == faults_.geo_error_at_eval_tick_us) throw sim::geo::DomainError(sim::geo::kRuleRMin);
        for (const TargetId id : targets_impl_.target_ids())
          if (targets_.query(id, t).alive) {
            emit(sim::core::StreamId::TRUTH);
            const std::array<sim::core::Cell, 17> cells{};
            bus_.row(sim::core::file_id::kTruth, sim::core::RowView{"truth.csv", cells});
          }
        evaluator_.on_eval_tick(t);
        if (t + kEvalPeriodUs <= kEndUs) engine_.enqueue(make_item(EventKind::EVAL_TICK, t + kEvalPeriodUs, 0));
        break;
      }
      case EventKind::HOOK_LOOK_COMPLETE:
        plugins_.deliver(e);
        // The look's row waited for this hook (CH12 12.5.1); it closes with the other rows at the end of the item.
        for (LookRow& r : look_rows_)
          if (r.after_hook && r.track == static_cast<TrackId>(target)) r.after_hook = false;
        break;
      case EventKind::HOOK_TRACK_DELETED:
      case EventKind::HOOK_TRACK_CONFIRMED:
      case EventKind::HOOK_JOB_DISCARDED:
      case EventKind::PLUGIN_TIMER:
        plugins_.deliver(e);
        break;
      case EventKind::CUE: {
        sim::world::CueEvent cue = targets_.cue(static_cast<TargetId>(target)).value();
        cue.cue.cue_id = cue_counter_++;
        evaluator_.on_cue(cue);
        tracks_.on_cue(cue.cue, t);   // the Cue has no target identity
        break;
      }
      case EventKind::TRACK_INIT:
        tracks_.on_track_init(static_cast<TrackId>(target), t);
        rrm_.on_track_init(static_cast<TrackId>(target), t);
        break;
      case EventKind::TRACK_CONFIRM:
        tracks_.on_track_confirm(static_cast<TrackId>(target), t);
        break;
      case EventKind::RESERVED_BLOCK_END:
      case EventKind::OVERHEAD_END:
      case EventKind::RESERVED_BLOCK_START:
        rrm_.on_block_or_frame(e.kind, e.a, t);
        break;
      case EventKind::FRAME_BOUNDARY:
        rrm_.on_block_or_frame(e.kind, e.a, t);
        plugins_.deliver(e);
        break;
      case EventKind::TM_TICK:
        tracks_.on_tm_tick(t);
        if (t + kTmPeriodUs <= kEndUs) engine_.enqueue(make_item(EventKind::TM_TICK, t + kTmPeriodUs, 0, 0, e.a + 1));
        break;
      case EventKind::JOB_RELEASE:
        rrm_.on_job_release(e.a, e.version, t);
        break;
      case EventKind::JOB_EXPIRE:
        rrm_.on_job_expire(e.a, e.version, t);
        break;
      case EventKind::DWELL_START: {
        const sim::control::StartedLook& look = *rrm_.started_look();
        emit(sim::core::StreamId::TIMELINE);   // DWELL record, before the sensor runs
        sensor_.execute_dwell(look.cmd[static_cast<std::size_t>(e.a)]);
        running_dwells_[n_running_dwells_++] = {look.cmd[e.a].r_hat_m, look.cmd[e.a].b_hat_rad,
                                                look.cmd[e.a].e_hat_rad, t};
        break;
      }
      case EventKind::SCENARIO_END:
        evaluator_.on_scenario_end(t);
        tracks_.on_scenario_end(t);
        rrm_.on_scenario_end(t);
        break;
    }
    close_pending_look_rows(t);
  }
  sim::core::DispatchResult dispatch(Time now) override {
    last_kind_ = 0;
    const sim::core::DispatchResult r = rrm_.dispatch(now);
    if (r == sim::core::DispatchResult::STARTED) {
      if (const sim::control::StartedLook* look = rrm_.started_look()) {
        n_running_dwells_ = 0;
        if (!look->cmd.empty())
          sensor_.begin_look(look->exec.ts_us, look->exec.k, look->exec.dwell_us, sim::world::kNoTarget);
      }
    }
    close_pending_look_rows(now);
    return r;
  }
  bool idle_hook_due(Time now) override { return rrm_.idle_hook_due(now); }
  void call_idle_hook(Time now) override {
    last_kind_ = 0;
    plugins_.on_beam_idle(now);
    close_pending_look_rows(now);
  }
  const sim::core::EngineReadView& read_view() const override { return *this; }

  // ---- core::IEvalTap: forwards 1:1 to the evaluator ----
  void before_pointing(TrackId c, Time t0, const sim::PredictResult& x, const sim::core::DwellAim& aim) override {
    evaluator_.check_before_pointing(c, t0, x, aim);
  }
  void track_record(const sim::core::TrackRecordView& r) override {
    evaluator_.on_track_record(r);
    if (r.kind == sim::core::TrackRecordKind::TRACK_INIT) {
      track_ids_.push_back(r.track_id);   // every track of the run: the tracks.csv rows to close
    } else if (r.kind == sim::core::TrackRecordKind::TRACK_UPDATE && !r.ls_fix) {
      // updates.csv: track management's and the evaluator's columns are in; a least-squares fix has no row.
      const sim::DetectionId first = r.det_ids.empty() ? sim::DetectionId{0} : r.det_ids.front();
      bus_.row_close(fid::kUpdates, rec::update_key(r.track_id, first));
    }
  }
  void before_track_removed(TrackId c, Time t, sim::core::TerminationReason why) override {
    evaluator_.check_at_termination(c, t, why);
  }
  void job_record(const sim::core::JobRecordView& r) override {
    if (r.state == JobState::DONE) ++n_looks_;
    evaluator_.on_job_record(r);
    tracks_.on_job_end(r);                                         // tracks.csv n_cancelled, n_discarded
    look_rows_.push_back(LookRow{r.job_id, r.track_id, false});   // one looks.csv row per JOB record
  }
  void policy_action(TrackId c, Time t, sim::core::PolicyAction a) override { evaluator_.on_policy_action(c, t, a); }
  void stop_record(sim::core::StopKind kind, Time start_us, Time end_us) override {
    evaluator_.on_stop(kind, start_us, end_us);
  }
  void reserved_block(std::uint64_t block, Time start_us, Time end_us) override {
    evaluator_.on_reserved_block(block, start_us, end_us);
  }
  void clamp_record(JobId j, Time release_req_us, Time release_us) override {
    evaluator_.on_clamp(j, release_req_us, release_us);
  }
  void decision_record(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) override {
    evaluator_.on_decision(plugin_index, decision_kind, t);
  }

  // ---- core::IEventSink ----
  void enqueue(const sim::core::QueueItem& item) override {
    if (in_look_end_ && static_cast<EventKind>(item.kind) == EventKind::HOOK_LOOK_COMPLETE) look_hook_enqueued_ = true;
    engine_.enqueue(item);
  }

  // ---- core::EngineReadView (CH13 13.3b.4) ----
  Time next_time() const override { return engine_.next_time(); }
  const sim::plugin::TimelineView& timeline() const override { return plugins_.timeline(); }
  std::span<const sim::plugin::JobView> host_jobs() const override { return rrm_.host_jobs(); }
  std::span<const TrackId> tracks() const override { return tracks_.live_tracks(); }
  const sim::TrackView* track(TrackId id) const override { return tracks_.view(id); }
  std::uint8_t init_phase(TrackId id) const override { return static_cast<std::uint8_t>(tracks_.init_phase(id)); }
  std::span<const sim::core::RunningDwell> running_dwells() const override {
    return {running_dwells_.data(), n_running_dwells_};
  }
  const sim::eval::IEvalReadView* eval() const override { return &evaluator_; }
  std::span<const sim::core::CounterValue> counters() const override {
    counters_[0] = {"N_LOOKS", n_looks_};
    return counters_;
  }
  std::span<const sim::core::PluginCounterValue> plugin_counters() const override { return plugins_.counter_sums(); }
  std::uint16_t last_queue_item_kind() const override { return last_kind_; }
  std::optional<sim::core::FinishedLook> last_finished_look() const override { return last_look_; }

 private:
  void on_look_end(JobId job, Time te) {   // CH02 Algorithm 2.1, LOOK_END step
    const sim::control::StartedLook& look = *rrm_.started_look();
    in_look_end_ = true;
    look_hook_enqueued_ = false;
    rrm_.on_look_end_host(job, te);
    const bool computed = !look.cmd.empty();
    if (computed) {
      sensor_.finish_look(ret_, side_);
      for (std::size_t i = 0; i < side_.det.size() + side_.rows.size(); ++i) emit(sim::core::StreamId::MEAS);
      for (const sim::core::DwellReturn& d : ret_.used_dwells()) {   // detections.csv 2 - 23 and 26 - 29
        for (const sim::core::Detection& det : d.det) {
          const std::array<sim::core::Cell, 22> sensor_cols{};
          bus_.row_part(fid::kDetections, rec::detection_key(det.id), sim::core::RowPart{2, sensor_cols});
          const std::array<sim::core::Cell, 4> truth_cols{};
          bus_.row_part(fid::kDetections, rec::detection_key(det.id), sim::core::RowPart{26, truth_cols});
        }
      }
      evaluator_.on_sidecar(side_);   // truth path first (REQ-ARC-004)
    }
    if (look.exec.kind == JobKind::SEARCH) rrm_.search_next(job, te);
    if (computed) {
      tracks_.on_look_end(look.exec, ret_, te);
      for (const sim::core::DwellReturn& d : ret_.used_dwells())   // after track management's columns 24 - 25
        for (const sim::core::Detection& det : d.det) bus_.row_close(fid::kDetections, rec::detection_key(det.id));
    }
    // The DONE look's row waits for the HOOK_LOOK_COMPLETE that this processing enqueued, if any (CH12 12.5.1).
    if (look_hook_enqueued_)
      for (LookRow& r : look_rows_)
        if (r.job == job) r.after_hook = true;
    in_look_end_ = false;
    last_look_ = sim::core::FinishedLook{look.exec.kind, look.exec.track};
    n_running_dwells_ = 0;
    ret_.clear();
    side_.clear();
  }
  // looks.csv row closes at the end of an item, a dispatch step or the idle hook: the dispatcher's columns, the
  // evaluator's columns, the close, in JOB-record order; a row that waits for its hook stays.
  void close_pending_look_rows(Time now) {
    std::size_t kept = 0;
    for (std::size_t i = 0; i < look_rows_.size(); ++i) {
      const LookRow r = look_rows_[i];
      if (r.after_hook) {
        look_rows_[kept++] = r;
        continue;
      }
      rrm_.fill_look_row(r.job, now);
      evaluator_.fill_look_row(r.job, r.track, now);
      bus_.row_close(fid::kLooks, rec::looks_key(r.job, r.track));
    }
    look_rows_.resize(kept);
  }
  void emit(sim::core::StreamId s) {
    const std::array<std::byte, 8> bytes{};
    bus_.hash_record(s, bytes);
  }

  sim::log::ILogSink& bus_;
  Log& log_;
  Faults faults_;
  // Members in the order of CH02 2.4.6 (2, the RadarView, is not needed by the fakes).
  FakeRng rng_;                      // 1
  FakeTargets targets_impl_;         // 3
  FakeSensor sensor_impl_;           // 4
  FakeTracks tracks_impl_;           // 5 and 8: tracker and track management are one object
  FakeEvaluator evaluator_impl_;     // 6
  FakeOracle oracle_impl_;           // 7
  FakeRrm rrm_impl_;                 // 9
  FakeHost plugins_impl_;            // 10
  sim::core::Engine engine_;         // 11
  sim::core::LookReturn ret_;        // 12: look slot buffers that the assembler owns
  sim::world::TruthSidecar side_;
  // The assembler reaches the components through their interfaces only.
  sim::world::ITargetSim& targets_ = targets_impl_;
  sim::world::IRadarSensor& sensor_ = sensor_impl_;
  sim::control::ITrackManager& tracks_ = tracks_impl_;
  sim::eval::IEvaluator& evaluator_ = evaluator_impl_;
  sim::control::IResourceManager& rrm_ = rrm_impl_;
  sim::control::IPluginHost& plugins_ = plugins_impl_;

  std::uint32_t cue_counter_ = 0;
  bool in_look_end_ = false;
  bool look_hook_enqueued_ = false;      // the LOOK_END being handled enqueued HOOK_LOOK_COMPLETE
  struct LookRow { JobId job; TrackId track; bool after_hook; };
  std::vector<LookRow> look_rows_;       // looks.csv rows to close (CH12 12.5.1)
  std::vector<TrackId> track_ids_;       // every track of the run (tracks.csv)
  std::uint16_t last_kind_ = 0;
  std::int64_t n_looks_ = 0;
  std::optional<sim::core::FinishedLook> last_look_;
  std::array<sim::core::RunningDwell, sim::core::kMaxLookDwells> running_dwells_{};
  std::size_t n_running_dwells_ = 0;
  mutable std::array<sim::core::CounterValue, 1> counters_{};
};

}  // namespace fk
