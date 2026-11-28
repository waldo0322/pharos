// SPDX-License-Identifier: MIT
// Test support of the unit "policies_l1": fake plug-in contexts written against the public API only
// (include/pharos/plugin_api.hpp), for calling the hooks and select_next of a plug-in directly with chosen
// predictions, and a context decorator that keeps the plug-in host's real context but replaces the planning
// functions and the beamwidth law, for runs on the rrm unit's test harness (whose stub track management has no
// covariance and no beamwidth model).
#pragma once

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "unit/kernel/null_read_view.hpp"

namespace l1test {

namespace pl = sim::plugin;
using sim::JobId;
using sim::Time;
using sim::TrackId;

using BeamwidthFn = std::function<double(int axis, bool two_way, double off_broadside_rad)>;
using PosCovFn = std::function<sim::PosCovResult(TrackId, Time)>;
using SnrFn = std::function<sim::SnrPlan(TrackId, std::int8_t waveform, std::int8_t k, Time)>;

// RadarView (CH08 8.6.4) with settable constants; the plug-ins of this unit read beamwidth_rad, face_tilt_rad, pfa
// and max_dwells_per_look (k_max = 5).
class FakeRadar final : public pl::RadarView {
 public:
  BeamwidthFn bw = [](int, bool, double) { return 0.0; };
  double tilt_rad = 0.0;
  double pfa_v = 1e-6;
  int kmax = 5;

  Time dwell_us() const override { return 1000; }
  int max_dwells_per_look() const override { return kmax; }
  Time min_revisit_us() const override { return 100000; }
  Time beam_switch_us() const override { return 0; }
  std::span<const pl::WaveformInfo> waveforms() const override { return {}; }
  std::int8_t waveform_id() const override { return 8; }
  double pfa() const override { return pfa_v; }
  std::uint8_t look_combine() const override { return 0; }
  double threshold_lin(int) const override { return 1.0; }
  double beamwidth_rad(int axis, bool two_way, double x) const override { return bw(axis, two_way, x); }
  double scan_gain_db(double, double) const override { return 0.0; }
  double scan_loss_amp_lin(double, double) const override { return 1.0; }
  double stc_gain_lin(double) const override { return 1.0; }
  double monopulse_slope0_lin() const override { return 48.0; }
  double wavelength_m() const override { return 0.0; }
  double k0_jpk() const override { return 0.0; }
  double t0_k() const override { return 0.0; }
  Time host_look_us() const override { return 1000; }
  double face_tilt_rad() const override { return tilt_rad; }
  double fov_b_max_rad() const override { return 1.0471975511965976; }
  double fov_eb_max_rad() const override { return 1.0471975511965976; }
  const sim::geo::GeoConfig& geo() const override { return geo_; }
  double track_gate_half_m() const override { return 0.0; }
  pl::SearchInfo search() const override { return {}; }
  std::uint8_t timeline_variant() const override { return 0; }
  std::uint8_t overload_variant() const override { return 0; }
  std::uint8_t decision_overhead_variant() const override { return 0; }
  std::uint8_t relook_variant() const override { return 0; }
  pl::MayChangeMask may_change() const override { return static_cast<pl::MayChangeMask>(pl::MayChange::K); }

 private:
  sim::geo::GeoConfig geo_{};
};

// The ReadContext part of every fake context. Planning functions are the settable functions; unset ones give
// NO_ESTIMATE. Every predict_pos_cov call time is kept.
template <class Base>
class FakeRead : public Base {
 public:
  Time t_now = 0;
  FakeRadar radar_v;
  std::map<TrackId, sim::TrackView> views;
  std::map<JobId, pl::JobView> jobs;   // job(id): also finished jobs
  PosCovFn pos_cov;
  SnrFn snr;
  mutable std::vector<Time> pos_cov_times;
  mutable std::vector<std::pair<std::int8_t, Time>> snr_calls;   // (k, t) of every expected_snr_db call

  Time now() const override { return t_now; }
  const pl::RadarView& radar() const override { return radar_v; }
  const pl::TimelineView& timeline() const override { return timeline_; }
  const sim::TrackView* track(TrackId id) const override {
    const auto it = views.find(id);
    return it == views.end() ? nullptr : &it->second;
  }
  std::span<const TrackId> visible_tracks() const override { return {}; }
  std::optional<pl::JobView> pending_job(TrackId) const override { return std::nullopt; }
  std::optional<pl::JobView> job(JobId id) const override {
    const auto it = jobs.find(id);
    if (it == jobs.end()) return std::nullopt;
    return it->second;
  }
  sim::PredictResult predict_state(TrackId, Time) const override { return {}; }
  sim::PosCovResult predict_pos_cov(TrackId id, Time t) const override {
    pos_cov_times.push_back(t);
    if (pos_cov) return pos_cov(id, t);
    sim::PosCovResult r{};
    r.status = sim::PlanStatus::NO_ESTIMATE;
    return r;
  }
  sim::Vec<3> accel_estimate(TrackId, Time) const override { return {}; }
  sim::SnrPlan expected_snr_db(TrackId id, std::int8_t wf, std::int8_t k, Time t) const override {
    snr_calls.emplace_back(k, t);
    if (snr) return snr(id, wf, k, t);
    return {sim::PlanStatus::NO_ESTIMATE, 0.0, 0.0};
  }
  double plan_pd(TrackId, std::int8_t, std::int8_t, Time, std::uint8_t) const override { return 0.0; }
  pl::RngStream rng(std::uint64_t index) const override { return pl::RngStream(index); }
  pl::OracleResult oracle_accel(TrackId, Time) const override { return {pl::ApiStatus::ERR_NOT_PERMITTED, {}}; }

 private:
  kt::NullTimelineView timeline_;
};

// L1 context: requests are accepted (OK, JobId 1000, 1001, ...) and kept with the decisions, in call order.
class FakeL1 final : public FakeRead<pl::L1Context> {
 public:
  std::vector<pl::LookRequest> requests;
  std::vector<pl::DecisionKindId> decisions;
  std::vector<std::string> order;   // "decision" and "request" in call order
  JobId next_job = 1000;

  pl::RequestResult request_look(const pl::LookRequest& r) override {
    requests.push_back(r);
    order.emplace_back("request");
    return {pl::ApiStatus::OK, next_job++};
  }
  pl::ApiStatus update_pending(TrackId, const pl::PendingUpdate&) override { return pl::ApiStatus::OK; }
  pl::ApiStatus cancel_pending(TrackId) override { return pl::ApiStatus::OK; }
  pl::ApiStatus set_timer(Time, std::uint64_t) override { return pl::ApiStatus::OK; }
  pl::ApiStatus report_decision(pl::DecisionKindId k) override {
    decisions.push_back(k);
    order.emplace_back("decision");
    return pl::ApiStatus::OK;
  }
  pl::ApiStatus count(pl::CounterId, double) override { return pl::ApiStatus::OK; }
};

class FakeL2 final : public FakeRead<pl::L2Context> {
 public:
  pl::ApiStatus submit_plan(std::span<const pl::PlanEntry>) override { return pl::ApiStatus::OK; }
  pl::ApiStatus set_timer(Time, std::uint64_t) override { return pl::ApiStatus::OK; }
  pl::ApiStatus report_decision(pl::DecisionKindId) override { return pl::ApiStatus::OK; }
  pl::ApiStatus count(pl::CounterId, double) override { return pl::ApiStatus::OK; }
};

class FakeL2Select final : public FakeRead<pl::L2SelectContext> {
 public:
  pl::ApiStatus count(pl::CounterId, double) override { return pl::ApiStatus::OK; }
};

class FakeInit final : public FakeRead<pl::InitContext> {
 public:
  explicit FakeInit(std::string variant) : variant_(std::move(variant)) {}
  pl::ApiStatus set_timer(pl::Layer, Time, std::uint64_t) override { return pl::ApiStatus::OK; }
  std::string_view alg_variant() const override { return variant_; }

 private:
  std::string variant_;
};

// A RadarView that answers like another one except for the beamwidth law.
class RadarWithBeamwidth final : public pl::RadarView {
 public:
  RadarWithBeamwidth(const pl::RadarView& inner, BeamwidthFn bw) : in_(inner), bw_(std::move(bw)) {}
  Time dwell_us() const override { return in_.dwell_us(); }
  int max_dwells_per_look() const override { return in_.max_dwells_per_look(); }
  Time min_revisit_us() const override { return in_.min_revisit_us(); }
  Time beam_switch_us() const override { return in_.beam_switch_us(); }
  std::span<const pl::WaveformInfo> waveforms() const override { return in_.waveforms(); }
  std::int8_t waveform_id() const override { return in_.waveform_id(); }
  double pfa() const override { return in_.pfa(); }
  std::uint8_t look_combine() const override { return in_.look_combine(); }
  double threshold_lin(int k) const override { return in_.threshold_lin(k); }
  double beamwidth_rad(int axis, bool two_way, double x) const override { return bw_(axis, two_way, x); }
  double scan_gain_db(double b, double e) const override { return in_.scan_gain_db(b, e); }
  double scan_loss_amp_lin(double b, double e) const override { return in_.scan_loss_amp_lin(b, e); }
  double stc_gain_lin(double r) const override { return in_.stc_gain_lin(r); }
  double monopulse_slope0_lin() const override { return in_.monopulse_slope0_lin(); }
  double wavelength_m() const override { return in_.wavelength_m(); }
  double k0_jpk() const override { return in_.k0_jpk(); }
  double t0_k() const override { return in_.t0_k(); }
  Time host_look_us() const override { return in_.host_look_us(); }
  double face_tilt_rad() const override { return in_.face_tilt_rad(); }
  double fov_b_max_rad() const override { return in_.fov_b_max_rad(); }
  double fov_eb_max_rad() const override { return in_.fov_eb_max_rad(); }
  const sim::geo::GeoConfig& geo() const override { return in_.geo(); }
  double track_gate_half_m() const override { return in_.track_gate_half_m(); }
  pl::SearchInfo search() const override { return in_.search(); }
  std::uint8_t timeline_variant() const override { return in_.timeline_variant(); }
  std::uint8_t overload_variant() const override { return in_.overload_variant(); }
  std::uint8_t decision_overhead_variant() const override { return in_.decision_overhead_variant(); }
  std::uint8_t relook_variant() const override { return in_.relook_variant(); }
  pl::MayChangeMask may_change() const override { return in_.may_change(); }

 private:
  const pl::RadarView& in_;
  BeamwidthFn bw_;
};

// The host's L1 context with predict_pos_cov, expected_snr_db and the beamwidth law replaced; every action and every
// other read goes to the host.
class L1Over final : public pl::L1Context {
 public:
  L1Over(pl::L1Context& inner, PosCovFn pos_cov, SnrFn snr, BeamwidthFn bw)
      : in_(inner), radar_(inner.radar(), std::move(bw)), pos_cov_(std::move(pos_cov)), snr_(std::move(snr)) {}
  Time now() const override { return in_.now(); }
  const pl::RadarView& radar() const override { return radar_; }
  const pl::TimelineView& timeline() const override { return in_.timeline(); }
  const sim::TrackView* track(TrackId id) const override { return in_.track(id); }
  std::span<const TrackId> visible_tracks() const override { return in_.visible_tracks(); }
  std::optional<pl::JobView> pending_job(TrackId id) const override { return in_.pending_job(id); }
  std::optional<pl::JobView> job(JobId id) const override { return in_.job(id); }
  sim::PredictResult predict_state(TrackId id, Time t) const override { return in_.predict_state(id, t); }
  sim::PosCovResult predict_pos_cov(TrackId id, Time t) const override { return pos_cov_(id, t); }
  sim::Vec<3> accel_estimate(TrackId id, Time t) const override { return in_.accel_estimate(id, t); }
  sim::SnrPlan expected_snr_db(TrackId id, std::int8_t wf, std::int8_t k, Time t) const override {
    return snr_(id, wf, k, t);
  }
  double plan_pd(TrackId id, std::int8_t wf, std::int8_t k, Time t, std::uint8_t basis) const override {
    return in_.plan_pd(id, wf, k, t, basis);
  }
  pl::RngStream rng(std::uint64_t index) const override { return in_.rng(index); }
  pl::OracleResult oracle_accel(TrackId id, Time t) const override { return in_.oracle_accel(id, t); }
  pl::RequestResult request_look(const pl::LookRequest& r) override { return in_.request_look(r); }
  pl::ApiStatus update_pending(TrackId id, const pl::PendingUpdate& u) override { return in_.update_pending(id, u); }
  pl::ApiStatus cancel_pending(TrackId id) override { return in_.cancel_pending(id); }
  pl::ApiStatus set_timer(Time d, std::uint64_t tag) override { return in_.set_timer(d, tag); }
  pl::ApiStatus report_decision(pl::DecisionKindId k) override { return in_.report_decision(k); }
  pl::ApiStatus count(pl::CounterId c, double v) override { return in_.count(c, v); }

 private:
  pl::L1Context& in_;
  RadarWithBeamwidth radar_;
  PosCovFn pos_cov_;
  SnrFn snr_;
};

// The host's init context with the variant of the plug-in under test (the harness's generic test plug-in that hosts
// it reports its own variant, STANDARD).
class InitOver final : public pl::InitContext {
 public:
  InitOver(pl::InitContext& inner, std::string variant) : in_(inner), variant_(std::move(variant)) {}
  Time now() const override { return in_.now(); }
  const pl::RadarView& radar() const override { return in_.radar(); }
  const pl::TimelineView& timeline() const override { return in_.timeline(); }
  const sim::TrackView* track(TrackId id) const override { return in_.track(id); }
  std::span<const TrackId> visible_tracks() const override { return in_.visible_tracks(); }
  std::optional<pl::JobView> pending_job(TrackId id) const override { return in_.pending_job(id); }
  std::optional<pl::JobView> job(JobId id) const override { return in_.job(id); }
  sim::PredictResult predict_state(TrackId id, Time t) const override { return in_.predict_state(id, t); }
  sim::PosCovResult predict_pos_cov(TrackId id, Time t) const override { return in_.predict_pos_cov(id, t); }
  sim::Vec<3> accel_estimate(TrackId id, Time t) const override { return in_.accel_estimate(id, t); }
  sim::SnrPlan expected_snr_db(TrackId id, std::int8_t wf, std::int8_t k, Time t) const override {
    return in_.expected_snr_db(id, wf, k, t);
  }
  double plan_pd(TrackId id, std::int8_t wf, std::int8_t k, Time t, std::uint8_t basis) const override {
    return in_.plan_pd(id, wf, k, t, basis);
  }
  pl::RngStream rng(std::uint64_t index) const override { return in_.rng(index); }
  pl::OracleResult oracle_accel(TrackId id, Time t) const override { return in_.oracle_accel(id, t); }
  pl::ApiStatus set_timer(pl::Layer layer, Time d, std::uint64_t tag) override { return in_.set_timer(layer, d, tag); }
  std::string_view alg_variant() const override { return variant_; }

 private:
  pl::InitContext& in_;
  std::string variant_;
};

// TrackView with the IMM fields the plug-ins read (CH07 7.13.5); everything else zero.
sim::TrackView make_view(TrackId id, Time t_last_look_us, double range_m = 60000.0, std::int8_t k_decl = 1);
void set_modes(sim::TrackView& v, std::initializer_list<std::pair<sim::ModeId, double>> modes);

// PosCovResult with status OK, the given BE angle block (s_bb, s_ee, s_be) and position covariance diagonal.
sim::PosCovResult pos_cov_be(double s_bb, double s_ee, double s_be, double b_rad = 0.0, double e_rad = 0.0);
sim::PosCovResult pos_cov_enu(double p_ee, double p_nn, double p_uu);

// A JobView with the fields the selection rules read.
pl::JobView job_view(JobId id, pl::JobKind kind, TrackId track, Time release_us, Time deadline_us);

}  // namespace l1test
