// SPDX-License-Identifier: MIT
// src/world/scenario/cue_level.cpp (sim_world). See cue_level.hpp.
#include "world/scenario/cue_level.hpp"

#include <cmath>

#include "core/num/fmin.hpp"
#include "core/num/gammainv.hpp"

namespace sim::world::scenario {
namespace {

constexpr double kLoDb = -30.0;  // 10.3.8 start bracket
constexpr double kHiDb = 80.0;
constexpr double kTolDb = 1e-9;

}  // namespace

std::optional<CueSnr> cue_snr_required(double p_star, double pfa, num::Fluct fluct, std::int64_t m) {
  const num::EtaResult eta = num::q_inverse(1, pfa);  // eta_1 = eta(1, P_fa) of N4
  if (eta.status != num::Status::Ok) return std::nullopt;
  bool failed = false;
  // h(x) = P_d^N5(10^(x / 10)) - p*, x in dB (k = 1: scan and pulse, NCI and BLAIR-OR coincide)
  const auto h = [&](double x_db) {
    const num::PdResult r = num::pd_nci(1, eta.eta, fluct, m, std::pow(10.0, x_db / 10.0));
    if (r.status != num::Status::Ok) failed = true;
    return r.pd - p_star;
  };
  if (h(kLoDb) >= 0.0 || h(kHiDb) < 0.0 || failed) return std::nullopt;
  const num::BisectResult b = num::bisect_real([&](double x) { return h(x) >= 0.0; }, kLoDb, kHiDb, kTolDb);
  if (failed) return std::nullopt;
  CueSnr out;
  out.hi_db = b.x;
  out.s_req = std::pow(10.0, b.x / 10.0);
  out.halvings = b.iterations;
  out.numbound = b.numbound;
  return out;
}

CueRange cue_range_from_snr(double s_req, double omega0, double tau_e_s, double sigma_m2, double r_stc_m,
                            std::int64_t n_stc) {
  const double k = (omega0 * tau_e_s) * sigma_m2;
  const double r4 = std::pow(k / s_req, 0.25);
  CueRange out;
  if (r4 >= r_stc_m) {
    out.raw_m = r4;
  } else if (n_stc == 3) {
    out.raw_m = k / (s_req * ((r_stc_m * r_stc_m) * r_stc_m));  // (K / (S_req R_stc^3))^(1 / (4 - 3))
  } else if (n_stc < 4) {
    // SPEC-GAP: 10.3.8 gives the operation order for the reference exponent 3 only. A run that changes
    // radar.stc.exponent (REFERENCE_CHANGED) uses the second line of EQ-10-013 as written, with R_stc^n as
    // left-to-right products (as EQ-06-002) and one std::pow.
    double rn = n_stc > 0 ? r_stc_m : 1.0;
    for (std::int64_t i = 1; i < n_stc; ++i) rn = rn * r_stc_m;
    out.raw_m = std::pow(k / (s_req * rn), 1.0 / static_cast<double>(4 - n_stc));
  } else {
    // SPEC-GAP: for an exponent of 4 or more the link SNR inside R_stc does not grow as the range falls, and it is at
    // most its value K / R_stc^4 < S_req at R_stc, so no slant range reaches S_req; EQ-10-013 has no value. The range
    // is taken as 0 m and clamped to the lower end of the target.cue_range_m range (W-CUECLAMP).
    out.raw_m = 0.0;
  }
  out.r_m = out.raw_m;
  if (out.raw_m < kCueRangeMinM) {
    out.r_m = kCueRangeMinM;
    out.clamped = true;
  } else if (out.raw_m > kCueRangeMaxM) {
    out.r_m = kCueRangeMaxM;
    out.clamped = true;
  }
  return out;
}

}  // namespace sim::world::scenario
