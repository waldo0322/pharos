// SPDX-License-Identifier: MIT
// Test support of the unit "policies_l1" (see fakes.hpp).
#include "fakes.hpp"

#include <limits>

namespace l1test {

namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
}

sim::TrackView make_view(TrackId id, Time t_last_look_us, double range_m, std::int8_t k_decl) {
  sim::TrackView v{};
  v.id = id;
  v.status = sim::TrackStatus::CONFIRMED;
  v.t_last_look_us = t_last_look_us;
  v.t_last_update_us = t_last_look_us;
  v.range_upd_m = range_m;
  v.k_decl = k_decl;
  v.waveform_decl = 8;
  v.n_modes = 0;
  for (int j = 0; j < 3; ++j) {
    v.mode_names[j] = sim::ModeId::NONE;
    v.mu[j] = kNaN;
  }
  v.p_exist = kNaN;
  v.pd_hat = kNaN;
  return v;
}

void set_modes(sim::TrackView& v, std::initializer_list<std::pair<sim::ModeId, double>> modes) {
  v.n_modes = 0;
  for (int j = 0; j < 3; ++j) {
    v.mode_names[j] = sim::ModeId::NONE;
    v.mu[j] = kNaN;
  }
  for (const auto& [name, mu] : modes) {
    v.mode_names[v.n_modes] = name;
    v.mu[v.n_modes] = mu;
    ++v.n_modes;
  }
}

sim::PosCovResult pos_cov_be(double s_bb, double s_ee, double s_be, double b_rad, double e_rad) {
  sim::PosCovResult r{};
  r.status = sim::PlanStatus::OK;
  r.r_m = 60000.0;
  r.b_rad = b_rad;
  r.e_rad = e_rad;
  r.s_rbe.m[0][0] = 100.0;
  r.s_rbe.m[1][1] = s_bb;
  r.s_rbe.m[2][2] = s_ee;
  r.s_rbe.m[1][2] = s_be;
  r.s_rbe.m[2][1] = s_be;
  return r;
}

sim::PosCovResult pos_cov_enu(double p_ee, double p_nn, double p_uu) {
  sim::PosCovResult r{};
  r.status = sim::PlanStatus::OK;
  r.r_m = 60000.0;
  r.p_cov_m2.m[0][0] = p_ee;
  r.p_cov_m2.m[1][1] = p_nn;
  r.p_cov_m2.m[2][2] = p_uu;
  return r;
}

pl::JobView job_view(JobId id, pl::JobKind kind, TrackId track, Time release_us, Time deadline_us) {
  pl::JobView j{};
  j.id = id;
  j.kind = kind;
  j.track = track;
  j.state = pl::JobState::RELEASED;
  j.mode = pl::ReleaseMode::EXPLICIT;
  j.request_us = release_us;
  j.release_req_us = release_us;
  j.release_us = release_us;
  j.deadline_us = deadline_us;
  j.expiry_us = pl::kNoTime;
  j.latest_start_us = pl::kNoTime;
  j.period_us = pl::kNoTime;
  j.fixed_start_us = pl::kNoTime;
  j.start_us = pl::kNoTime;
  j.end_us = pl::kNoTime;
  j.k = 1;
  j.waveform = 8;
  j.exec_us = 1000;
  j.weight = 1.0;
  j.search_cell = kind == pl::JobKind::SEARCH ? 0 : -1;
  return j;
}

}  // namespace l1test
