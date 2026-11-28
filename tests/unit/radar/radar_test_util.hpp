// SPDX-License-Identifier: MIT
// tests/unit/radar/radar_test_util.hpp: helpers of the radar unit tests. A truth harness (point targets at fixed
// range/bearing/elevation with an optional radial velocity, like CH14's TRUTH-POINT / FIXED-BE harness), a sensor
// builder, look runners, and the CH14 14.7.3 statistics used by the Monte Carlo vectors (EQ-14-008, EQ-14-011,
// EQ-14-012).
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <pharos/geo.hpp>

#include "core/geo/geo_internal.hpp"
#include "core/services.hpp"
#include "core/num/stat_bounds.hpp"
#include "world/radar/detect.hpp"
#include "world/radar/link.hpp"
#include "world/radar/radar_sensor.hpp"
#include "world/radar/timing.hpp"
#include "world/radar/waveform.hpp"
#include "world/target/rcs_fluct.hpp"

namespace radartest {

using sim::Time;
using sim::world::TargetId;

inline double rel(double a, double b) { return std::fabs(a - b) / std::fabs(b); }
inline double db(double x) { return 10.0 * std::log10(x); }
inline double lin(double d) { return std::pow(10.0, d / 10.0); }
inline double deg(double x) { return sim::geo::deg_to_rad(x); }
inline double to_deg(double x) { return sim::geo::rad_to_deg(x); }

inline constexpr std::uint64_t kMv = 20261023;  // M_V, internal constant vv.seed.master (CH14 14.7.6)
// Engine-run master seed of a TST (CH14 14.7.6): M_t = 2^32 (1000 a + n) + M_V, a = 6 (RAD).
inline constexpr std::uint64_t master_for_tst(std::uint64_t n) { return (std::uint64_t{6000} + n) * 4294967296ull + kMv; }

// Site of the tests: 37 N, 127 E, sea level, face azimuth 0, tilt e_b = 15 deg (Blair face, CH04); the receive window
// of CH04 EQ-04-037 applies.
inline sim::geo::GeoConfig make_geo() {
  const sim::geo::Site site = sim::geo::make_site(sim::geo::Lla{deg(37.0), deg(127.0), 0.0}, deg(0.0), deg(15.0));
  return sim::geo::make_geo_config(site, sim::geo::EarthVariant::Flat, sim::geo::LosVariant::None, -39e-9, sim::to_seconds(1000));
}

struct PointTarget {
  TargetId id = 0;
  double range_m = 100000.0;
  double b_rad = 0.0;
  double e_rad = 0.0;
  double vr_mps = 0.0;  // radial velocity (along the line of sight), constant
  double rcs_mean_m2 = 1.0;
  Time t_spawn_us = 0;
  Time t_stop_us = Time{1} << 61;
  Time t_ref_us = 0;  // time of range_m
};

// ITargetSim of point targets in BE; position R(t) = range_m + vr (t - t_ref) on a fixed direction. target_ids() lists
// the ids in the given order (a test may give them unsorted on purpose).
class PointTargets final : public sim::world::ITargetSim {
 public:
  PointTargets(const sim::geo::Site& site, std::vector<PointTarget> t) : site_(site), t_(std::move(t)) {
    for (const PointTarget& p : t_) ids_.push_back(p.id);
  }
  std::uint32_t target_count() const override { return static_cast<std::uint32_t>(t_.size()); }
  std::span<const TargetId> target_ids() const override { return ids_; }
  sim::world::TruthState query(TargetId id, Time t_us) const override {
    const sim::world::TruthStateEnu e = query_enu(id, t_us);
    sim::world::TruthState s{};
    s.t_us = t_us;
    s.target_id = id;
    s.cls = e.cls;
    s.alive = e.alive;
    s.p_ecef_m = sim::geo::enu_to_ecef(site_, e.p_enu_m);
    s.v_ecef_mps = sim::geo::rot_enu_to_ecef(site_, e.v_enu_mps);
    s.a_ecef_mps2 = sim::Vec<3>{{0.0, 0.0, 0.0}};
    s.rcs_mean_m2 = e.rcs_mean_m2;
    return s;
  }
  sim::world::TruthStateEnu query_enu(TargetId id, Time t_us) const override {
    const PointTarget& p = find(id);
    const double r = p.range_m + p.vr_mps * sim::to_seconds(t_us - p.t_ref_us);
    const sim::Vec<3> pos = sim::geo::rbe_to_enu(site_, sim::geo::Rbe{r, p.b_rad, p.e_rad});
    const sim::Vec<3> u = sim::geo::rbe_to_enu(site_, sim::geo::Rbe{1.0, p.b_rad, p.e_rad});
    sim::world::TruthStateEnu s{};
    s.t_us = t_us;
    s.target_id = id;
    s.cls = sim::world::TargetClass::AIRCRAFT;
    s.alive = t_us >= p.t_spawn_us && t_us < p.t_stop_us;
    s.p_enu_m = pos;
    s.v_enu_mps = sim::Vec<3>{{u.v[0] * p.vr_mps, u.v[1] * p.vr_mps, u.v[2] * p.vr_mps}};
    s.a_enu_mps2 = sim::Vec<3>{{0.0, 0.0, 0.0}};
    s.rcs_mean_m2 = p.rcs_mean_m2;
    return s;
  }
  sim::world::Lifetime lifetime(TargetId id) const override {
    const PointTarget& p = find(id);
    return {p.t_spawn_us, p.t_stop_us};
  }
  std::optional<sim::world::CueEvent> cue(TargetId) const override { return std::nullopt; }

 private:
  const PointTarget& find(TargetId id) const {
    for (const PointTarget& p : t_)
      if (p.id == id) return p;
    throw std::runtime_error("unknown target");
  }
  sim::geo::Site site_;
  std::vector<PointTarget> t_;
  std::vector<TargetId> ids_;
};

// A recording record bus (core::IRecordSink): the sensor writes only warnings (CH06 6.13); the other
// functions count their calls. A warning keeps its 17 events.csv cells; the sensor's string cells are literals.
struct RecordedWarning {
  std::string code;
  Time t_us = 0;
  std::string file;
  std::size_t n_cells = 0;
  std::array<sim::core::Cell, 17> cells{};
};
class RecordLog final : public sim::core::IRecordSink {
 public:
  explicit RecordLog(bool keep = true) : keep_(keep) {}
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override { ++other_calls; }
  void row(sim::core::FileId, const sim::core::RowView&) override { ++other_calls; }
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override { ++other_calls; }
  void row_close(sim::core::FileId, const sim::core::RowKey&) override { ++other_calls; }
  void warn(std::string_view w_class, Time t_us, const sim::core::RowView& args) override {
    ++n_warnings;
    if (!keep_) return;
    RecordedWarning x{};
    x.code = std::string(w_class);
    x.t_us = t_us;
    x.file = std::string(args.file);
    x.n_cells = args.cells.size();
    for (std::size_t q = 0; q < args.cells.size() && q < x.cells.size(); ++q) x.cells[q] = args.cells[q];
    w.push_back(x);
  }
  std::vector<RecordedWarning> w;
  std::size_t n_warnings = 0;
  std::size_t other_calls = 0;

 private:
  bool keep_;
};

// events.csv columns (CH12 12.3.3, 1-based) as 0-based cell positions.
inline constexpr std::size_t kColSource = 4, kColTarget = 5, kColTrack = 6, kColJob = 7, kColDet = 8, kColReason = 9,
                             kColCode = 10, kColI1 = 11, kColI2 = 12, kColF1 = 13, kColTag = 16;
inline bool missing(const sim::core::Cell& c) { return std::holds_alternative<std::monostate>(c); }

// A sensor over point targets with its own RCS sampler, ledger cells and record bus.
struct Harness {
  sim::geo::GeoConfig geo;
  PointTargets targets;
  sim::rng::DrawSlot rcs_slot{0, 0};
  sim::rng::DrawSlot rx_slot{0, 0};
  sim::rng::DrawSlot phase_slot{0, 0};
  sim::rng::DrawSlot fa_slot{0, 0};
  sim::world::target::RcsSampler rcs;
  RecordLog bus;
  std::unique_ptr<sim::world::radar::RadarSensor> sensor;

  // zero_noise uses the test-build hook (PHAROS_TEST_HOOKS, pu_radar_th).
  Harness(const sim::world::radar::RadarConfig& cfg, std::vector<PointTarget> t, std::uint64_t master, std::uint64_t run,
          sim::world::target::RcsFluctVariant fluct = sim::world::target::RcsFluctVariant::SW0,
          const sim::world::radar::AntennaPattern* prebuilt = nullptr, bool zero_noise = false, bool keep_warnings = true)
      : geo(make_geo()),
        targets(geo.site, std::move(t)),
        rcs(rcs_params(fluct), master, run, &rcs_slot),
        bus(keep_warnings) {
    sim::world::radar::RadarSensorSetup s = setup(cfg, master, run);
    s.prebuilt_pattern = prebuilt;
#if defined(PHAROS_TEST_HOOKS)
    s.hooks.zero_noise = zero_noise;
#else
    if (zero_noise) throw std::logic_error("zero noise is a test-build hook (PHAROS_TEST_HOOKS)");
#endif
    rebuild(s);
  }
  // The setup of this harness (geometry, seeds, ledger cells); tests change fields and call rebuild().
  sim::world::radar::RadarSensorSetup setup(const sim::world::radar::RadarConfig& cfg, std::uint64_t master,
                                            std::uint64_t run) {
    sim::world::radar::RadarSensorSetup s{};
    s.radar = cfg;
    s.geo = geo;
    s.master = master;
    s.run = run;
    s.rx_noise_slot = &rx_slot;
    s.phase_slot = &phase_slot;
    s.fa_slot = &fa_slot;
    return s;
  }
  void rebuild(const sim::world::radar::RadarSensorSetup& s) {
    sensor = std::make_unique<sim::world::radar::RadarSensor>(s, targets, rcs, bus);
  }
  static sim::world::target::RcsFluctParams rcs_params(sim::world::target::RcsFluctVariant f) {
    sim::world::target::RcsFluctParams p{};
    p.fluct = f;
    return p;
  }
};

struct LookSpec {
  Time t_s = 1000000;
  int k = 1;
  sim::core::DwellKind kind = sim::core::DwellKind::TRACK;
  double b_hat = 0.0;
  double e_hat = deg(15.0);
  double r_hat = 100000.0;
  double gate_half = 775.0;
  int waveform = 8;
  double threshold = 13.815510557964274;  // -ln 1e-6
  double rdot_hat = 0.0;
  sim::JobId job = 1;
  std::int64_t t_d = sim::world::radar::kDwellTimeUs;  // radar.dwell_time_us of the run
};

inline sim::core::DwellCommand make_cmd(const LookSpec& l, int i) {
  sim::core::DwellCommand c{};
  c.key = sim::DwellKey{sim::world::radar::dwell_start_us(l.t_s, i, l.t_d), static_cast<std::uint8_t>(i)};
  c.look_start_us = l.t_s;
  c.look_k = static_cast<std::uint8_t>(l.k);
  c.kind = l.kind;
  c.b_hat_rad = l.b_hat;
  c.e_hat_rad = l.e_hat;
  c.r_hat_m = l.r_hat;
  c.gate_half_m = l.gate_half;
  c.waveform = static_cast<std::int8_t>(l.waveform);
  c.threshold_lin = l.threshold;
  c.rdot_hat_mps = l.rdot_hat;
  c.job_id = l.job;
  return c;
}

inline void run_look(sim::world::radar::RadarSensor& s, const LookSpec& l, sim::core::LookReturn& ret,
                     sim::world::TruthSidecar& side) {
  s.begin_look(l.t_s, static_cast<std::uint8_t>(l.k));
  for (int i = 0; i < l.k; ++i) s.execute_dwell(make_cmd(l, i));
  s.finish_look(ret, side);
}

// Link SNR of 1 m^2 at 100 km, waveform 8, PUBLISHED (S_100 of CH14 14.5.6, 17.312758 dB).
inline double s100() {
  using namespace sim::world::radar;
  return link_snr(omega0(LinkVariant::PUBLISHED), waveform(8).tau_e_s, 1.0, 100000.0, RadarReference{});
}

// ---------------------------------------------------------------------------------------------------------------------
// Statistics (CH14 14.7.3).
inline double norm_cdf(double z) { return 0.5 * std::erfc(-z / std::sqrt(2.0)); }

// Regularized lower incomplete gamma P(a, x) (series / continued fraction), for the chi-square CDF.
inline double gamma_p(double a, double x) {
  if (x <= 0.0) return 0.0;
  const double lg = std::lgamma(a);
  if (x < a + 1.0) {
    double sum = 1.0 / a;
    double del = sum;
    for (int n = 1; n < 10000; ++n) {
      del = del * x / (a + n);
      sum = sum + del;
      if (std::fabs(del) < std::fabs(sum) * 1e-16) break;
    }
    return sum * std::exp(-x + a * std::log(x) - lg);
  }
  double b = x + 1.0 - a;
  double c = 1.0 / 1e-300;
  double d = 1.0 / b;
  double h = d;
  for (int i = 1; i < 10000; ++i) {
    const double an = -i * (i - a);
    b = b + 2.0;
    d = an * d + b;
    if (std::fabs(d) < 1e-300) d = 1e-300;
    c = b + an / c;
    if (std::fabs(c) < 1e-300) c = 1e-300;
    d = 1.0 / d;
    const double del = d * c;
    h = h * del;
    if (std::fabs(del - 1.0) < 1e-16) break;
  }
  return 1.0 - std::exp(-x + a * std::log(x) - lg) * h;
}
inline double chi2_cdf(double x, double dof) { return gamma_p(0.5 * dof, 0.5 * x); }
inline double chi2_sf(double x, double dof) { return 1.0 - chi2_cdf(x, dof); }
// Quantile of chi^2_1: (Phi^-1(1 - p/2))^2, by bisection on erfc.
inline double chi2_1_quantile_upper(double p) {  // x with P(chi2_1 > x) = p
  double lo = 0.0;
  double hi = 40.0;
  for (int i = 0; i < 200; ++i) {
    const double mid = 0.5 * (lo + hi);
    if (std::erfc(mid / std::sqrt(2.0)) > p) lo = mid; else hi = mid;
  }
  const double z = 0.5 * (lo + hi);
  return z * z;
}

struct Cell {
  std::int64_t x;  // successes
  std::int64_t n;  // trials
  double p;        // expected probability
};
// EQ-14-008 with EQ-14-009 for the small-variance cells.
inline double multicell_p(const std::vector<Cell>& cells) {
  double x2 = 0.0;
  for (const Cell& c : cells) {
    const double v = c.n * c.p * (1.0 - c.p);
    if (v >= 25.0) {
      const double d = c.x - c.n * c.p;
      x2 = x2 + d * d / v;
    } else {
      const double lo = sim::num::binom_cdf(c.x, c.n, c.p);
      const double hi = c.x == 0 ? 1.0 : 1.0 - sim::num::binom_cdf(c.x - 1, c.n, c.p);
      const double pb = std::fmin(1.0, 2.0 * std::fmin(lo, hi));
      x2 = x2 + (pb >= 1.0 ? 0.0 : chi2_1_quantile_upper(pb));
    }
  }
  return chi2_sf(x2, static_cast<double>(cells.size()));
}

// EQ-14-012 over U block statistics, then EQ-14-011 with t(U - 1).
struct Band {
  double theta_hat;
  double se;
  double p;
};
inline Band band_test(const std::vector<double>& blocks, double theta_ref, double b0) {
  const double u = static_cast<double>(blocks.size());
  double m = 0.0;
  for (double b : blocks) m = m + b;
  m = m / u;
  double ss = 0.0;
  for (double b : blocks) ss = ss + (b - m) * (b - m);
  const double se = std::sqrt(ss / (u * (u - 1.0)));
  const double dev = std::fabs(m - theta_ref);
  double p = 1.0;
  if (dev > b0) p = 2.0 * (1.0 - sim::num::t_cdf((dev - b0) / se, static_cast<std::int64_t>(blocks.size()) - 1));
  return {m, se, p};
}
// EQ-14-011 with a closed-form standard error (G = Phi).
inline double band_p_closed(double theta_hat, double theta_ref, double b0, double se) {
  const double dev = std::fabs(theta_hat - theta_ref);
  if (dev <= b0) return 1.0;
  return 2.0 * (1.0 - norm_cdf((dev - b0) / se));
}

// Mean and standard deviation of a sample.
struct Moments {
  double n = 0.0, s1 = 0.0, s2 = 0.0;
  void add(double x) { n += 1.0; s1 += x; s2 += x * x; }
  double mean() const { return s1 / n; }
  double sd() const { const double m = mean(); return std::sqrt((s2 - n * m * m) / (n - 1.0)); }
};

}  // namespace radartest
