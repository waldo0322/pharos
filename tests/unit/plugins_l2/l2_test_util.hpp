// SPDX-License-Identifier: MIT
// tests/unit/plugins_l2/l2_test_util.hpp: shared fixtures of the unit policies_l2 (ALG-WMDD-v1, ALG-WEDD-v1,
// ALG-DM-v1, ALG-HPEDF-v1): mock plug-in contexts (CH08 8.6.4 ReadContext and the layer contexts, with the jobs and
// tracks a test puts in), job views, the registration table of the plug-ins this program links, and plug-in
// construction with init outside a host.
#pragma once

#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/plugin_views.hpp"

// Registration symbols of the plug-in objects linked into this program (CH02 2.7a.1).
extern const sim::plugin::detail::Registration sim_reg_dm;
extern const sim::plugin::detail::Registration sim_reg_edf;
extern const sim::plugin::detail::Registration sim_reg_hpedf;
extern const sim::plugin::detail::Registration sim_reg_wedd;
extern const sim::plugin::detail::Registration sim_reg_wmdd;

namespace l2test {

namespace pl = sim::plugin;
using sim::JobId;
using sim::Time;
using sim::TrackId;
using Params = sim::core::config::ConfigParamSet;

inline constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// The built plug-ins of this program in ALG ID byte order: DM, EDF, HPEDF, WEDD, WMDD (CH02 2.7a.1).
std::span<const pl::detail::Registration* const> built_plugins();
const pl::detail::Registration* built(std::string_view alg_id);

// A job view with the fields the L2 keys and the selection read; release_req_us defaults to release_us. The track is
// 0 for INIT, CONFIRM and SEARCH jobs, as plug-ins see them (CH08 8.6a.1).
pl::JobView job_view(JobId id, pl::JobKind kind, TrackId track, Time release_us, Time deadline_us,
                     Time exec_us = 1000, double weight = 1.0, std::optional<Time> release_req_us = std::nullopt);

// A RadarView (CH08 8.6.4) with the CH08 8.16.1 harness constants. The L2 plug-ins of this unit read none of it; the
// model functions behind it (thresholds, beamwidth, scan and STC gains) answer NaN.
class TestRadar final : public pl::RadarView {
 public:
  Time dwell_us() const override { return 1000; }
  int max_dwells_per_look() const override { return 5; }
  Time min_revisit_us() const override { return 100000; }
  Time beam_switch_us() const override { return 0; }
  std::span<const pl::WaveformInfo> waveforms() const override { return waveforms_; }
  std::int8_t waveform_id() const override { return 8; }
  double pfa() const override { return 1.0e-6; }
  std::uint8_t look_combine() const override { return 0; }   // BLAIR-OR
  double threshold_lin(int) const override { return kNaN; }
  double beamwidth_rad(int, bool, double) const override { return kNaN; }
  double scan_gain_db(double, double) const override { return kNaN; }
  double scan_loss_amp_lin(double, double) const override { return kNaN; }
  double stc_gain_lin(double) const override { return kNaN; }
  double monopulse_slope0_lin() const override { return 48.0; }
  double wavelength_m() const override { return kNaN; }
  double k0_jpk() const override { return kNaN; }
  double t0_k() const override { return kNaN; }
  Time host_look_us() const override { return 1000; }
  double face_tilt_rad() const override { return geo_.site.tilt_rad; }
  double fov_b_max_rad() const override { return geo_.b_max_rad; }
  double fov_eb_max_rad() const override { return geo_.eb_max_rad; }
  const sim::geo::GeoConfig& geo() const override { return geo_; }
  double track_gate_half_m() const override { return kNaN; }
  pl::SearchInfo search() const override { return {}; }   // NONE
  std::uint8_t timeline_variant() const override { return 0; }            // WORK-CONSERVING
  std::uint8_t overload_variant() const override { return 0; }            // DEFER-MINREV
  std::uint8_t decision_overhead_variant() const override { return 0; }   // ZERO
  std::uint8_t relook_variant() const override { return 0; }              // NOMINAL
  pl::MayChangeMask may_change() const override { return static_cast<pl::MayChangeMask>(pl::MayChange::K); }

 private:
  std::vector<pl::WaveformInfo> waveforms_{pl::WaveformInfo{8, 93.6e-6, 1, 0.0, 93.6}};
  sim::geo::GeoConfig geo_{};
};

const pl::RadarView& test_radar();

class NullTimeline final : public pl::TimelineView {
 public:
  Time now() const override { return 0; }
  pl::BeamState beam_state() const override { return pl::BeamState::FREE; }
  Time busy_until_us() const override { return 0; }
  std::optional<pl::JobView> running() const override { return std::nullopt; }
  std::span<const pl::JobView> unstarted_jobs() const override { return {}; }
  Time last_deadline_us(TrackId) const override { return pl::kNoTime; }
  std::span<const pl::DeletedTrack> deleted_tracks() const override { return {}; }
  pl::OccupancyUs occupancy() const override { return {}; }
  std::span<const pl::StopRecord> stops() const override { return {}; }
  double nominal_utilization() const override { return 0.0; }
  Time next_block_start_us() const override { return pl::kNoTime; }
  Time pending_overhead_us() const override { return 0; }
};

// The read services of every context over a test-filled set of tracks and jobs. Prediction and planning answer
// NO_TRACK, the RNG and the oracle are refused (none of the CH09 L2 plug-ins uses them, CH09 9.1.3).
template <class Base>
class MockContext : public Base {
 public:
  Time t = 0;
  std::map<TrackId, sim::TrackView> tracks;   // visible tracks
  std::map<JobId, pl::JobView> jobs;          // what job(id) returns (also finished jobs)

  sim::TrackView& add_track(TrackId id, std::int32_t consecutive_misses = 0) {
    sim::TrackView v{};
    v.id = id;
    v.status = sim::TrackStatus::CONFIRMED;
    v.consecutive_misses = consecutive_misses;
    v.k_decl = 1;
    v.waveform_decl = 8;
    v.cls.weight = 1.0;
    return tracks[id] = v;
  }
  void put_job(const pl::JobView& j) { jobs[j.id] = j; }

  Time now() const override { return t; }
  const pl::RadarView& radar() const override { return test_radar(); }
  const pl::TimelineView& timeline() const override { return timeline_; }
  const sim::TrackView* track(TrackId id) const override {
    ++track_reads;
    const auto it = tracks.find(id);
    return it == tracks.end() ? nullptr : &it->second;
  }
  std::span<const TrackId> visible_tracks() const override {
    ids_.clear();
    for (const auto& kv : tracks) ids_.push_back(kv.first);
    return ids_;
  }
  std::optional<pl::JobView> pending_job(TrackId) const override { return std::nullopt; }
  std::optional<pl::JobView> job(JobId id) const override {
    ++job_reads;
    const auto it = jobs.find(id);
    if (it == jobs.end()) return std::nullopt;
    return it->second;
  }
  sim::PredictResult predict_state(TrackId, Time) const override {
    sim::PredictResult r{};
    r.status = sim::PlanStatus::NO_TRACK;
    return r;
  }
  sim::PosCovResult predict_pos_cov(TrackId, Time) const override {
    sim::PosCovResult r{};
    r.status = sim::PlanStatus::NO_TRACK;
    return r;
  }
  sim::Vec<3> accel_estimate(TrackId, Time) const override { return sim::Vec<3>{}; }
  sim::SnrPlan expected_snr_db(TrackId, std::int8_t, std::int8_t, Time) const override {
    return {sim::PlanStatus::NO_TRACK, kNaN, kNaN};
  }
  double plan_pd(TrackId, std::int8_t, std::int8_t, Time, std::uint8_t) const override { return kNaN; }
  pl::RngStream rng(std::uint64_t) const override {
    throw std::logic_error("mock context: the CH09 L2 plug-ins use no random stream");
  }
  pl::OracleResult oracle_accel(TrackId, Time) const override { return {pl::ApiStatus::ERR_NOT_PERMITTED, {}}; }

  mutable int track_reads = 0;
  mutable int job_reads = 0;

 private:
  NullTimeline timeline_;
  mutable std::vector<TrackId> ids_;
};

class MockRead final : public MockContext<pl::ReadContext> {};

class MockSelect final : public MockContext<pl::L2SelectContext> {
 public:
  pl::ApiStatus count(pl::CounterId, double) override { return pl::ApiStatus::ERR_OUT_OF_RANGE; }   // no counters
};

class MockL2 final : public MockContext<pl::L2Context> {
 public:
  pl::ApiStatus submit_plan(std::span<const pl::PlanEntry>) override { return pl::ApiStatus::ERR_FORBIDDEN_FOR_LAYER; }
  pl::ApiStatus set_timer(Time, std::uint64_t) override { return pl::ApiStatus::OK; }
  pl::ApiStatus report_decision(pl::DecisionKindId) override { return pl::ApiStatus::ERR_OUT_OF_RANGE; }
  pl::ApiStatus count(pl::CounterId, double) override { return pl::ApiStatus::ERR_OUT_OF_RANGE; }
};

class MockInit final : public MockContext<pl::InitContext> {
 public:
  explicit MockInit(std::string v) : variant(std::move(v)) {}
  pl::ApiStatus set_timer(pl::Layer, Time, std::uint64_t) override { return pl::ApiStatus::OK; }
  std::string_view alg_variant() const override { return variant; }

  std::string variant;   // InitContext::alg_variant(); a test may overwrite it after init
};

// The registry default variant of each built-in L2 item (registry/alg.toml default_variant).
std::string default_variant(std::string_view alg_id);

// A plug-in object made by its registration's factory and initialised with params and its default variant, as the
// host does it (CH02 Algorithm 2.6); P is the concrete class.
template <class P>
std::unique_ptr<P> make_initialized(const pl::detail::Registration& reg, const pl::ParamSet& params) {
  std::unique_ptr<pl::IPlugin> obj = reg.factory();
  if (dynamic_cast<P*>(obj.get()) == nullptr) throw std::logic_error("registration makes another class");
  std::unique_ptr<P> out(static_cast<P*>(obj.release()));
  MockInit ctx(default_variant(reg.alg_id));
  out->init(ctx, params);
  return out;
}

}  // namespace l2test
