// SPDX-License-Identifier: MIT
// src/control/plugin_host/contexts.cpp (sim_control). The read services behind ReadContext (CH08 8.6.4): visibility
// (8.6a.1), track views with TrackView.pending, jobs as plugin views (INIT / CONFIRM tracks masked), the planning
// functions of CH07 7.13.3 with the domain of 8.6.4, the plugin random streams (CH02 2.7.4) and oracle_accel (8.7).
// The context classes themselves are in contexts.hpp.
#include <algorithm>
#include <cmath>
#include <limits>

#include "control/plugin_host/contexts.hpp"
#include "core/errors.hpp"

namespace sim::control::plugin_host {

namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

PredictResult no_track_prediction() {
  PredictResult r{};
  r.status = PlanStatus::NO_TRACK;
  for (double& x : r.x_pred.v) x = kNaN;
  for (auto& row : r.p_pred.m)
    for (double& x : row) x = kNaN;
  r.n_modes = 0;
  for (double& x : r.mu_pred) x = kNaN;
  return r;
}
}  // namespace

bool PluginHost::visible(TrackId track) const {
  return accepted_.count(track) != 0 && tracks_.view(track) != nullptr;
}

bool PluginHost::visible_to(plugin::Layer layer, TrackId track) const {
  if (visible(track)) return true;
  // Inside the L3 on_track_confirmed of a track, L3 already sees that track (8.6a.1).
  if (layer != plugin::Layer::L3 || track == 0 || tracks_.view(track) == nullptr) return false;
  return track == in_confirm_of_ || deferred(track);   // the L3 owner also sees the tracks it deferred
}

plugin::AdmissionState PluginHost::read_admission(plugin::Layer layer, TrackId track) const {
  if (track == 0 || tracks_.view(track) == nullptr) return plugin::AdmissionState::NONE;
  if (accepted_.count(track) != 0) return plugin::AdmissionState::ADMITTED;
  if (layer != plugin::Layer::L3) return plugin::AdmissionState::NONE;
  if (deferred(track)) return plugin::AdmissionState::DEFERRED;
  return track == in_confirm_of_ ? plugin::AdmissionState::OFFERED : plugin::AdmissionState::NONE;
}

const TrackView* PluginHost::read_track(plugin::Layer layer, TrackId track) const {
  if (!visible_to(layer, track)) return nullptr;
  TrackView& v = view_cache_[track];
  v = *tracks_.view(track);
  v.pending = pending_info(track);   // the current unstarted TRACK job (TV-RRM-029 (a))
  return &v;
}

std::span<const TrackId> PluginHost::read_visible(plugin::Layer layer) const {
  // A new buffer per call inside a plugin call (earlier spans of the hook stay valid); one reused buffer outside.
  if (!in_plugin_call() && !visible_cache_.empty()) visible_cache_.resize(1);
  std::vector<TrackId>& buf = (in_plugin_call() || visible_cache_.empty()) ? visible_cache_.emplace_back()
                                                                          : visible_cache_.front();
  buf.clear();
  for (TrackId id : accepted_)
    if (tracks_.view(id) != nullptr) buf.push_back(id);
  if (layer == plugin::Layer::L3 && in_confirm_of_ != 0 && accepted_.count(in_confirm_of_) == 0 &&
      tracks_.view(in_confirm_of_) != nullptr) {
    buf.insert(std::lower_bound(buf.begin(), buf.end(), in_confirm_of_), in_confirm_of_);
  }
  if (layer == plugin::Layer::L3 && !deferred_.empty()) {   // tracks whose admission the L3 owner deferred
    for (const auto& kv : deferred_) {
      if (tracks_.view(kv.first) == nullptr) continue;
      const auto pos = std::lower_bound(buf.begin(), buf.end(), kv.first);
      if (pos == buf.end() || *pos != kv.first) buf.insert(pos, kv.first);
    }
  }
  return buf;   // ascending TrackId
}

std::optional<plugin::JobView> PluginHost::read_pending(plugin::Layer layer, TrackId track) const {
  if (!visible_to(layer, track)) return std::nullopt;
  const rrm::JobRecord* j = rrm_.unstarted_of(rrm::TaskKey{plugin::JobKind::TRACK, track});
  if (j == nullptr) return std::nullopt;
  return rrm::to_view(*j, true);
}

std::optional<plugin::JobView> PluginHost::read_job(JobId id) const {
  const rrm::JobRecord* j = rrm_.record(id);
  if (j == nullptr) return std::nullopt;
  return rrm::to_view(*j, true);
}

PredictResult PluginHost::read_predict(plugin::Layer layer, TrackId track, Time t) const {
  // SPEC-GAP: CH07 7.13.3 gives NO_TRACK for a track the plugin does not see; the values are NaN here.
  if (!visible_to(layer, track)) return no_track_prediction();
  return tracks_.predict_state(track, t);
}

PosCovResult PluginHost::read_pos_cov(plugin::Layer layer, TrackId track, Time t) const {
  if (!visible_to(layer, track)) {
    PosCovResult r{};
    r.status = PlanStatus::NO_TRACK;
    for (double& x : r.p_enu_m.v) x = kNaN;
    for (auto& row : r.p_cov_m2.m)
      for (double& x : row) x = kNaN;
    r.r_m = r.b_rad = r.e_rad = kNaN;
    for (auto& row : r.s_rbe.m)
      for (double& x : row) x = kNaN;
    return r;
  }
  return tracks_.predict_pos_cov(track, t);
}

Vec<3> PluginHost::read_accel(plugin::Layer layer, TrackId track, Time t) const {
  if (!visible_to(layer, track)) return Vec<3>{{kNaN, kNaN, kNaN}};
  return tracks_.accel_estimate(track, t);
}

SnrPlan PluginHost::read_snr(plugin::Layer layer, TrackId track, std::int8_t wf, std::int8_t k, Time t) const {
  if (!visible_to(layer, track)) return SnrPlan{PlanStatus::NO_TRACK, kNaN, kNaN};
  if (wf != radar_.waveform_id() || k < 1 || k > radar_.max_dwells_per_look())   // domain of 8.6.4
    return SnrPlan{PlanStatus::BAD_ARGUMENT, kNaN, kNaN};
  return tracks_.expected_snr_db(track, wf, k, t);
}

double PluginHost::read_plan_pd(plugin::Layer layer, TrackId track, std::int8_t wf, std::int8_t k, Time t,
                                std::uint8_t basis) const {
  if (!visible_to(layer, track)) return kNaN;
  if (wf != radar_.waveform_id() || k < 1 || k > radar_.max_dwells_per_look() || basis > 1) return kNaN;
  return tracks_.plan_pd(track, wf, k, t, basis);
}

rng::Stream PluginHost::make_rng(std::size_t plugin, std::uint64_t index) const {
  return rng_factory_.make(slots_[plugin].entity, index);   // entity = lowest layer number (CH02 2.7.4)
}

plugin::OracleResult PluginHost::read_oracle(plugin::Layer layer, TrackId track, Time t) const {
  const plugin::OracleResult none{plugin::ApiStatus::ERR_NOT_PERMITTED, Vec<3>{{kNaN, kNaN, kNaN}}};
  if (!cfg_.oracle_enabled || oracle_ == nullptr) return none;
  if (t > now_) return {plugin::ApiStatus::ERR_OUT_OF_RANGE, none.accel_enu_mps2};
  // SPEC-GAP: 8.7 does not say whether oracle_accel of a track the plugin does not see is ERR_NO_TRACK; it is.
  if (!visible_to(layer, track)) return {plugin::ApiStatus::ERR_NO_TRACK, none.accel_enu_mps2};
  const std::optional<Vec<3>> a = oracle_->accel_enu_mps2(track, t);
  if (!a) return {plugin::ApiStatus::ERR_NO_TRACK, none.accel_enu_mps2};
  return {plugin::ApiStatus::OK, *a};
}

}  // namespace sim::control::plugin_host
