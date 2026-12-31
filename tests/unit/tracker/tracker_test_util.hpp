// SPDX-License-Identifier: MIT
// Test helpers of the unit "tracker": a RadarInfo stand-in and a plugin::RadarView with the Blair constants, and
// tolerance helpers.
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>

#include <pharos/geo.hpp>
#include <pharos/geo_types.hpp>
#include <pharos/plugin_api.hpp>

#include "control/tracker/tracker_config.hpp"
#include "core/constants.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/num/gammainv.hpp"
#include "core/num/status.hpp"

namespace tt {

// F_{chi^2_m}(x) for m = 1, 2, 3 in closed form: P(m/2, x/2); F_1 = erf(sqrt(x/2)), F_2 = 1 - e^(-x/2),
// F_3 = erf(sqrt(x/2)) - 2 sqrt((x/2)/pi) e^(-x/2).
inline double chi2_cdf(int m, double x) {
  const double h = 0.5 * x;
  if (m == 2) return -std::expm1(-h);
  const double e = std::erf(std::sqrt(h));
  if (m == 1) return e;
  return e - 2.0 * std::sqrt(h / sim::constants::PI) * std::exp(-h);
}

// The test quantile function of the TV-TRK-001 rows (CH07 7.14.1; the run computes no chi^2 quantile, CH03 3.10, CH07
// 7.6): m = 2: -2 log1p(-p); m = 1, 3: lo = 0, hi = 200, 200 times mid = lo + 0.5 (hi - lo), F_m(mid) >= p ? hi = mid :
// lo = mid, result hi. Status OutOfDomain for p outside (0, 1) or m outside {1, 2, 3};
// NoConvergence when F_m(200) < p.
struct Chi2Quantile {
  sim::num::Status status;
  double x;
};
inline Chi2Quantile chi2_quantile(int m, double p) {
  if (!(p > 0.0 && p < 1.0)) return {sim::num::Status::OutOfDomain, 0.0};
  if (m == 2) return {sim::num::Status::Ok, -2.0 * std::log1p(-p)};
  if (m != 1 && m != 3) return {sim::num::Status::OutOfDomain, 0.0};
  double lo = 0.0;
  double hi = 200.0;
  if (!(chi2_cdf(m, hi) >= p)) return {sim::num::Status::NoConvergence, hi};
  for (int i = 0; i < 200; ++i) {
    const double mid = lo + 0.5 * (hi - lo);
    if (chi2_cdf(m, mid) >= p) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return {sim::num::Status::Ok, hi};
}

// The reference gate of the tracker tests: the combined-prediction gate with the threshold computed from
// tracker.gate.pg = 0.99 by the bisection above on the pinned toolset,
// 0x1.6b0925f3ee59fp+3 = 11.344866730144359 (7 ulp below the binary64 value nearest to F^-1_{chi^2_3}(0.99)). Under
// MDL-TRK-GATE-v1:COMBINED with this threshold (and track_mgmt.exist.pg = 0.99) the tracker reproduces the pinned
// results of the tests that use this gate bit for bit.
inline constexpr double kLegacyGamma3 = 0x1.6b0925f3ee59fp+3;
inline sim::control::TrackerConfig legacy_gate(sim::control::TrackerConfig c) {
  c.gate_form = sim::control::GateForm::COMBINED;
  c.gate_gamma = kLegacyGamma3;
  return c;
}

// The acquisition of the scenes that open a track with two INIT looks: n_init = 2 fixes within init_max_looks = 4
// looks (the defaults are 8 and 12, CH07 7.7.4). The other members keep their values.
inline sim::control::TrackerConfig two_look_init(sim::control::TrackerConfig c = {}) {
  c.n_init = 2;
  c.init_max_looks = 4;
  return c;
}

// Blair tab. 2.2 effective pulse lengths (s) and range bins (m) of waveforms 1..8 (CH06 6.3).
inline constexpr double kTauE[9] = {0.0, 1.35e-6, 2.25e-6, 4.05e-6, 5.85e-6, 11.70e-6, 23.40e-6, 46.8e-6, 93.6e-6};

class FakeRadar final : public sim::control::RadarInfo {
 public:
  FakeRadar() {
    const sim::geo::Site site =
        sim::geo::make_site(sim::geo::Lla{0.0, 0.0, 0.0}, 0.0, sim::geo::deg_to_rad(15.0));  // alpha_f = 0, e_b = 15 deg
    geo_ = sim::geo::make_geo_config(site, sim::geo::EarthVariant::Flat, sim::geo::LosVariant::None, 0.0, 1e-3);
  }
  std::int8_t waveform_id() const override { return 8; }
  double tau_e_s(int w) const override { return kTauE[w]; }
  double range_bin_m(int w) const override { return w <= 6 ? 22.5 : 90.0; }
  int max_dwells_per_look() const override { return 5; }
  std::uint8_t look_combine() const override { return combine; }
  double threshold_lin(int k) const override {
    if (combine == 0 || k == 1) return -std::log(pfa);
    return sim::num::q_inverse(k, pfa).eta;
  }
  // Blair beamwidths; with bw_by_angle the value grows with the (already clipped) broadside angle argument, so that a
  // test sees which angle the caller passed.
  double beamwidth_rad(int axis, bool two_way, double x) const override {
    const double base = two_way ? (axis == 0 ? 0.02775 : 0.02800) : (axis == 0 ? 0.0388 : 0.0390);
    return bw_by_angle ? base * (1.0 + x) : base;
  }
  double scan_gain_db(double, double) const override { return scan_gain; }
  double scan_loss_amp_lin(double, double) const override { return scan_loss; }
  double stc_gain_lin(double r) const override {  // CH06 EQ-06-002, BLAIR, R_stc = 30 km
    if (r >= 30000.0) return 1.0;
    const double q = r / 30000.0;
    return q * q * q;
  }
  double monopulse_slope0_lin() const override { return 48.0; }
  double face_tilt_rad() const override { return sim::geo::deg_to_rad(15.0); }
  double track_gate_half_m() const override { return gate_half; }
  const sim::geo::GeoConfig& geo() const override { return geo_; }

  std::uint8_t combine = 0;
  double pfa = 1e-6;
  double scan_gain = 0.0;   // G_sc, dB
  double scan_loss = 1.0;   // c_s
  bool bw_by_angle = false;
  double gate_half = 787.5;   // h_g of the test band: G_r = 1575 m (TV-TRK-019; the model value is 775 m)

 private:
  sim::geo::GeoConfig geo_{};
};

// A plugin::RadarView (CH08 8.6.4) with the same constants as FakeRadar, for the product path (TrackManagement reads
// the radar through RadarInfoOverView).
class FakeRadarView final : public sim::plugin::RadarView {
 public:
  FakeRadarView() {
    const sim::geo::Site site =
        sim::geo::make_site(sim::geo::Lla{0.0, 0.0, 0.0}, 0.0, sim::geo::deg_to_rad(15.0));
    geo_ = sim::geo::make_geo_config(site, sim::geo::EarthVariant::Flat, sim::geo::LosVariant::None, 0.0, 1e-3);
    for (int w = 1; w <= 8; ++w)
      wf_[static_cast<std::size_t>(w - 1)] =
          sim::plugin::WaveformInfo{static_cast<std::int8_t>(w), kTauE[w], 1, w <= 6 ? 22.5 : 90.0, 1.0};
  }
  sim::Time dwell_us() const override { return 1000; }
  int max_dwells_per_look() const override { return 5; }
  sim::Time min_revisit_us() const override { return 100000; }
  sim::Time beam_switch_us() const override { return 0; }
  std::span<const sim::plugin::WaveformInfo> waveforms() const override { return wf_; }
  std::int8_t waveform_id() const override { return 8; }
  double pfa() const override { return 1e-6; }
  std::uint8_t look_combine() const override { return 0; }
  double threshold_lin(int) const override { return -std::log(1e-6); }
  double beamwidth_rad(int axis, bool two_way, double) const override {
    if (two_way) return axis == 0 ? 0.02775 : 0.02800;
    return axis == 0 ? 0.0388 : 0.0390;
  }
  double scan_gain_db(double, double) const override { return 0.0; }
  double scan_loss_amp_lin(double, double) const override { return 1.0; }
  double stc_gain_lin(double r) const override {
    if (r >= 30000.0) return 1.0;
    const double q = r / 30000.0;
    return q * q * q;
  }
  double monopulse_slope0_lin() const override { return 48.0; }
  double wavelength_m() const override { return 0.1; }
  double k0_jpk() const override { return 1.38e-23; }
  double t0_k() const override { return 290.0; }
  sim::Time host_look_us() const override { return 1000; }
  double face_tilt_rad() const override { return sim::geo::deg_to_rad(15.0); }
  double fov_b_max_rad() const override { return sim::geo::deg_to_rad(60.0); }
  double fov_eb_max_rad() const override { return sim::geo::deg_to_rad(60.0); }
  const sim::geo::GeoConfig& geo() const override { return geo_; }
  double track_gate_half_m() const override { return 787.5; }
  sim::plugin::SearchInfo search() const override { return sim::plugin::SearchInfo{}; }
  std::uint8_t timeline_variant() const override { return 0; }
  std::uint8_t overload_variant() const override { return 0; }
  std::uint8_t decision_overhead_variant() const override { return 0; }
  std::uint8_t relook_variant() const override { return 0; }
  sim::plugin::MayChangeMask may_change() const override { return 0; }

 private:
  sim::geo::GeoConfig geo_{};
  std::array<sim::plugin::WaveformInfo, 8> wf_{};
};

inline double rel(double a, double b) { return std::fabs(a - b) / std::fabs(b); }

// nu^T S^-1 nu of the bearing and elevation components in closed form. The off-diagonal element is the one below the
// diagonal, which the factorisation reads.
inline double angle_statistic(const sim::Vec<3>& nu, const sim::Mat<3, 3>& s) {
  const double b = nu.v[1];
  const double e = nu.v[2];
  const double bb = s.m[1][1];
  const double eb = s.m[2][1];
  const double ee = s.m[2][2];
  return (ee * b * b - 2.0 * eb * b * e + bb * e * e) / (bb * ee - eb * eb);
}

// Tolerance of a printed expected value: max(rel * |e|, abs, half a unit of the last printed digit). Several CH07
// TV tables print fewer digits than their stated tolerance resolves; the helper reports which bound applied.
struct Printed {
  double value;
  double half_unit;
};
inline Printed printed(const std::string& s) {
  Printed p{std::strtod(s.c_str(), nullptr), 0.0};
  std::string mant = s;
  int exp10 = 0;
  const std::size_t e = s.find_first_of("eE");
  if (e != std::string::npos) {
    mant = s.substr(0, e);
    exp10 = std::atoi(s.c_str() + e + 1);
  }
  const std::size_t dot = mant.find('.');
  const int decimals = dot == std::string::npos ? 0 : static_cast<int>(mant.size() - dot - 1);
  p.half_unit = 0.5 * std::pow(10.0, exp10 - decimals);
  return p;
}
inline bool near_printed(double actual, const std::string& expected, double rel_tol, double abs_tol = 0.0) {
  const Printed p = printed(expected);
  double tol = rel_tol * std::fabs(p.value);
  if (abs_tol > tol) tol = abs_tol;
  const double diff = std::fabs(actual - p.value);
  if (diff > tol && diff <= p.half_unit * 1.0000001) {
    // Passes only because the table prints fewer digits than its tolerance resolves (logged for the report).
    std::fprintf(stderr, "PRINTED-GOVERNS expected=%s actual=%.17g diff=%.3g tol=%.3g half_unit=%.3g\n",
                 expected.c_str(), actual, diff, tol, p.half_unit);
    return true;
  }
  return diff <= tol;
}
inline bool printed_governs(const std::string& expected, double rel_tol, double abs_tol = 0.0) {
  const Printed p = printed(expected);
  double tol = rel_tol * std::fabs(p.value);
  if (abs_tol > tol) tol = abs_tol;
  return p.half_unit > tol;
}

}  // namespace tt
