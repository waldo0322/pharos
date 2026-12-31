// SPDX-License-Identifier: MIT
// RadarSensor: the execution procedure of CH06 6.13.3 (EXECUTE_DWELL, NOISE, FINISH_LOOK, MEASURE, MEASURE_NCI).
#include "world/radar/radar_sensor.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <string_view>

#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "core/errors.hpp"
#include "core/failure.hpp"
#include "core/rng/key.hpp"
#include "world/radar/config_check.hpp"
#include "world/radar/detect.hpp"
#include "world/radar/doppler.hpp"
#include "world/radar/dwell.hpp"
#include "world/radar/link.hpp"
#include "world/radar/look_combine.hpp"
#include "world/radar/scanloss.hpp"
#include "world/radar/timing.hpp"
#include "world/radar/waveform.hpp"

namespace sim::world::radar {
namespace {

using core::DwellKind;
using core::ErrorClass;
using core::Source;

constexpr std::string_view kTagMulti = "MDL-RAD-MULTITGT-v1";
constexpr std::string_view kTagMono = "MDL-RAD-MONOPULSE-v1";

// events.csv columns (CH12 12.3.3), 0-based positions of the 17-cell row that IRecordSink::warn takes.
constexpr std::size_t kEvCols = 17;
constexpr std::size_t kEvSource = 4;
constexpr std::size_t kEvJob = 7;
constexpr std::size_t kEvDet = 8;
constexpr std::size_t kEvI1 = 11;
constexpr std::size_t kEvI2 = 12;
constexpr std::size_t kEvTag = 16;

[[noreturn]] void cmd_error(Time t, std::string_view what) {
  core::abort_run_from(Source::SENSOR, ErrorClass::RES, t, "SENSOR_CMD", "{}", what);
}

// BLAIR-CAL: an axis conversion failed at LOOK_END.
// A calibration failure at look end gives E-NUM RAD_MONO_CAL (CH06 6.8).
[[noreturn]] void cal_error(Time t, std::int32_t j, const MonoMeas& m) {
  core::abort_run_from(Source::SENSOR, ErrorClass::NUM, t, "RAD_MONO_CAL", "bin {} eta_hat_e {} eta_hat_b {}", j,
                       m.eta_e, m.eta_b);
}

// The NCI command check of 6.13.1: every field outside `key` equal (== on doubles, so NaN never matches).
bool same_outside_key(const DwellCommand& a, const DwellCommand& b) noexcept {
  return a.look_start_us == b.look_start_us && a.look_k == b.look_k && a.dwell_us == b.dwell_us && a.kind == b.kind &&
         a.b_hat_rad == b.b_hat_rad && a.e_hat_rad == b.e_hat_rad && a.r_hat_m == b.r_hat_m &&
         a.gate_half_m == b.gate_half_m && a.waveform == b.waveform && a.threshold_lin == b.threshold_lin &&
         a.rdot_hat_mps == b.rdot_hat_mps && a.job_id == b.job_id && a.track_id == b.track_id;
}

std::uint8_t saturate_u8(std::size_t n) noexcept { return n > 255 ? std::uint8_t{255} : static_cast<std::uint8_t>(n); }

// The range of geo::enu_to_rbe (CH04 EQ-04-009): the same expression, so the gate test and the row see the same bits.
double slant_range(const Vec<3>& p) noexcept {
  const double s2 = p.v[0] * p.v[0] + p.v[1] * p.v[1];
  return std::sqrt(s2 + p.v[2] * p.v[2]);
}

// [first, last) of the contributions of bin j in a (bin, TargetId)-sorted list.
std::span<const Contribution> bin_group(const std::vector<Contribution>& c, std::int32_t j) {
  const auto lo = std::lower_bound(c.begin(), c.end(), j, [](const Contribution& x, std::int32_t v) { return x.j < v; });
  auto hi = lo;
  while (hi != c.end() && hi->j == j) ++hi;
  return {c.data() + (lo - c.begin()), static_cast<std::size_t>(hi - lo)};
}

// The setup's radar configuration, refused (E-RES INTERNAL) when check_radar_config finds an E-CFG condition: the
// configuration stage has to have refused it before the run.
const RadarConfig& checked_config(const RadarSensorSetup& setup) {
  const std::vector<ConfigFinding> f = check_radar_config(setup.radar);
  if (!f.empty())
    core::abort_run_from(Source::SENSOR, ErrorClass::RES, setup.t_start_us, "INTERNAL",
                         "radar configuration not validated: {} {}{}", f.front().rule, f.front().key, f.front().hint);
  return setup.radar;
}

}  // namespace

BinNoise draw_bin_noise(std::uint64_t master, std::uint64_t run, Time start_us, int i, std::int32_t b, bool snr_gauss,
                        rng::DrawSlot* slot) {
  rng::Stream st(rng::derive_key(master, run, rng::Purpose::RxNoise, static_cast<std::uint64_t>(start_us),
                                 rng::rx_noise_index(static_cast<std::uint64_t>(i), static_cast<std::uint64_t>(b))),
                 slot);
  BinNoise n{};
  n.ws.re = st.normal();  // one draw per statement (CH03 REQ-EXE-016)
  n.ws.im = st.normal();
  n.we.re = st.normal();
  n.we.im = st.normal();
  n.wb.re = st.normal();
  n.wb.im = st.normal();
  if (snr_gauss) n.wr = st.normal();  // 7th normal, range discriminator (EQ-06-082)
  return n;
}

double draw_phase(std::uint64_t master, std::uint64_t run, TargetId n, Time start_us, rng::DrawSlot* slot) {
  rng::Stream st(rng::derive_key(master, run, rng::Purpose::Phase, n, static_cast<std::uint64_t>(start_us)), slot);
  const double u = st.uniform01();
  return constants::TWO_PI * u;  // EQ-06-032
}

RadarSensor::RadarSensor(const RadarSensorSetup& setup, const ITargetSim& targets, target::RcsSampler& rcs,
                         core::IRecordSink& bus)
    : cfg_(checked_config(setup)),
      mono_(mono_params(setup.radar.ref)),
      geo_(setup.geo),
      master_(setup.master),
      run_(setup.run),
      rx_slot_(setup.rx_noise_slot),
      phase_slot_(setup.phase_slot),
      fa_slot_(setup.fa_slot),
      targets_(targets),
      ids_(targets.target_ids()),
      rcs_(rcs),
      bus_(bus),
#if defined(PHAROS_TEST_HOOKS)
      hooks_(setup.hooks),
#endif
      pattern_(setup.prebuilt_pattern != nullptr
                   ? AntennaPattern(*setup.prebuilt_pattern, setup.radar.pattern, setup.radar.angle_arg,
                                    setup.radar.norm, setup.geo.site, setup.t_start_us,
                                    pattern_params(setup.radar.ref))
                   : AntennaPattern(setup.radar.pattern, setup.radar.angle_arg, setup.radar.norm, setup.geo.site,
                                    setup.t_start_us, pattern_params(setup.radar.ref))),
      omega0_(omega0(setup.radar.link, setup.radar.ref)),
      k0_(amplitude_const_k0(setup.radar.link, setup.radar.ref)) {
#if defined(PHAROS_TEST_HOOKS)
  mono_.cal_tol_rel = hooks_.cal_tol_rel;
#endif
  // 6.13.3 iterates the targets in ascending TargetId and sums in that order; the index lookups need it too.
  for (std::size_t p = 1; p < ids_.size(); ++p)
    if (!(ids_[p - 1] < ids_[p]))
      core::abort_run_from(Source::SENSOR, ErrorClass::RES, setup.t_start_us, "INTERNAL",
                           "target_ids() not strictly ascending at position {}", p);
  const std::size_t nt = ids_.size();
  illum_.assign(nt, 0);
  touched_stamp_.assign(nt, 0);
  rcs_stamp_.assign(nt, 0);
  rcs_look_.assign(nt, {});
  rcs_mean_look_.assign(nt, 0.0);
}

std::size_t RadarSensor::target_index(TargetId n) const {
  const auto it = std::lower_bound(ids_.begin(), ids_.end(), n);
  if (it == ids_.end() || *it != n)
    core::abort_run_from(Source::SENSOR, ErrorClass::RES, t_s_, "INTERNAL", "unknown TargetId {}", n);
  return static_cast<std::size_t>(it - ids_.begin());
}

std::uint32_t RadarSensor::illum_count(TargetId n) const { return illum_[target_index(n)]; }

void RadarSensor::begin_look(Time look_start_us, std::uint8_t k, Time dwell_us, TargetId target) {
  // Check the dwell count and length before opening the look (CH06 6.13.3, BEGIN_LOOK).
  if (k < 1 || k > cfg_.max_dwells_per_look) cmd_error(look_start_us, "look k");
  if (dwell_us < 1) cmd_error(look_start_us, "look dwell_us");
  look_open_ = true;
  t_s_ = look_start_us;
  k_ = k;
  td_ = dwell_us;
  if (cfg_.multi_target == MultiTargetVariant::OWN_ECHO) own_ = target_index(target);  // an unknown ID ends the run
  geo_.td_s = to_seconds(dwell_us);
  look_no_ = look_no_ + 1;
  for (DwellRaw& r : raw_) r.present = false;
  rows_.clear();
  touched_.clear();
}

void RadarSensor::check_command(const DwellCommand& cmd) const {
  const Time t = cmd.key.start_us;
  if (!look_open_) cmd_error(t, "no open look");
  // Only TRACK, INIT and CONFIRM reach the sensor (CH06 6.13.1).
  if (!(cmd.kind == DwellKind::TRACK || cmd.kind == DwellKind::INIT || cmd.kind == DwellKind::CONFIRM))
    cmd_error(t, "dwell kind");
  if (!valid_waveform(cmd.waveform)) cmd_error(t, "waveform");
  if (cmd.look_k < 1 || cmd.look_k > cfg_.max_dwells_per_look) cmd_error(t, "look_k");
  if (cmd.key.idx >= cmd.look_k) cmd_error(t, "key.idx");
  // The command must match the start, dwell count and dwell length of the open look (CH06 6.13.1).
  if (cmd.look_start_us != t_s_ || cmd.look_k != k_ || cmd.dwell_us != td_) cmd_error(t, "look of begin_look");
  if (raw_[cmd.key.idx].present) cmd_error(t, "dwell executed twice");
  if (cmd.key.start_us != dwell_start_us(cmd.look_start_us, cmd.key.idx, td_)) cmd_error(t, "key.start_us");
  if (!(std::isfinite(cmd.threshold_lin) && cmd.threshold_lin > 0.0)) cmd_error(t, "threshold_lin");
  if (!geo::fov_angle_inside(geo_, cmd.b_hat_rad, cmd.e_hat_rad)) cmd_error(t, "pointing outside the FOV");
  if (!(cmd.gate_half_m == cfg_.ref.track_gate_half_m)) cmd_error(t, "gate_half_m");
  if (cfg_.combine == core::Combine::NCI) {
    for (const DwellRaw& r : raw_) {
      if (r.present && !same_outside_key(r.cmd, cmd)) cmd_error(t, "NCI look commands differ");
    }
  }
}

void RadarSensor::execute_dwell(const DwellCommand& cmd) {
  check_command(cmd);
  const int i = cmd.key.idx;
  DwellRaw& raw = raw_[static_cast<std::size_t>(i)];
  raw.present = true;
  raw.cmd = cmd;
  raw.contrib.clear();
  raw.warn_bins.clear();
  const Waveform& wf = waveform(cmd.waveform);
  raw.tt = dwell_start_us(cmd.look_start_us, i, td_);  // EQ-06-013 (SEQUENTIAL)
  const GateBinsResult gb = gate_bins(cfg_.range, cmd.r_hat_m, cmd.gate_half_m, wf.dr_m);  // EQ-06-038
  if (!gb.ok)
    core::abort_run_from(Source::SENSOR, ErrorClass::NUM, cmd.key.start_us, "RAD_RANGE_BIN", "gate r_hat {}",
                         cmd.r_hat_m);
  raw.bins = gb.bins;
  raw.xp = pattern_.axis_args(cmd.b_hat_rad, cmd.e_hat_rad);
  const double cs = scan_factor(cfg_.scan_loss, cmd.b_hat_rad, cmd.e_hat_rad, geo_.site.tilt_rad);  // EQ-06-028
  raw.row_begin = rows_.size();
  // OWN-ECHO (6.6a): only the target of the look contributes. The others are left out before their first draw, so the
  // look illuminates no neighbor and writes no truth row for it.
  const bool own_echo = cfg_.multi_target == MultiTargetVariant::OWN_ECHO;
  const std::size_t p_end = own_echo ? own_ + 1 : ids_.size();
  for (std::size_t p = own_echo ? own_ : 0; p < p_end; ++p) {  // ascending TargetId
    const TargetId n = ids_[p];
    const Lifetime lt = targets_.lifetime(n);
    if (!(lt.t_spawn_us <= raw.tt && raw.tt < lt.t_stop_us)) continue;  // alive (CH03 3.2.4)
    const TruthStateEnu q = targets_.query_enu(n, raw.tt);
    // A contribution needs the gate and the coverage. The gate goes first: it costs less and excludes most targets.
    // A NaN range goes on to the coverage, which ends the run (GEO_R_MIN); only a covered target raises RAD_RANGE_BIN.
    const double r = slant_range(q.p_enu_m);
    const BinAssign ba = assign_bin(cfg_.range, r, cmd.r_hat_m, cmd.gate_half_m, wf.dr_m, raw.bins);
    if (ba.ok && !ba.in_gate && !std::isnan(r)) continue;                         // EQ-06-034 / EQ-06-038
    if (!sensor_target_coverage(geo_, q.p_enu_m, cmd.waveform).inside) continue;  // FOV, RXW, LOS (EQ-04-038)
    if (!ba.ok)
      core::abort_run_from(Source::SENSOR, ErrorClass::NUM, cmd.key.start_us, "RAD_RANGE_BIN", "target {} range {}", n,
                           r);
    const geo::Rbe rbe = geo::enu_to_rbe(geo_.site, q.p_enu_m);
    const double vr = geo::range_rate(q.p_enu_m, q.v_enu_mps);
    if (touched_stamp_[p] != look_no_) {
      touched_stamp_[p] = look_no_;
      touched_.push_back(p);
    }
    if (rcs_stamp_[p] != look_no_) {  // the look's samples, drawn once per look and target (CH05 5.8, 6.5.3)
      rcs_stamp_[p] = look_no_;
      const double sbar = targets_.query_enu(n, t_s_).rcs_mean_m2;  // mean RCS at the look start (CH05 5.7.1)
      rcs_mean_look_[p] = sbar;
      rcs_.sample_look(n, illum_[p], lt.t_spawn_us, t_s_, sbar,
                       std::span<double>(rcs_look_[p].data(), static_cast<std::size_t>(k_)));
    }
    const double sig = rcs_look_[p][static_cast<std::size_t>(i)];
    const double sbar = rcs_mean_look_[p];
    const AxisPoint xt = pattern_.axis_args(rbe.b_rad, rbe.e_rad);
    const PatternValue pv = pattern_.eval(xt, raw.xp);
    const double cd =
        doppler_factor(cfg_.doppler, vr, cmd.rdot_hat_mps, wf.tau_e_s, cfg_.ref.wavelength_m);  // EQ-06-041
    const double g = amplitude_gamma(k0_, wf.tau_e_s, sig, rbe.range_m, cfg_.ref);  // EQ-06-009
    const double sg = pv.sigma;
    double amp = g * cs * cd;  // |alpha_n| (EQ-06-029)
    double v = amp * sg * sg;  // G * cs * cd * S * S (6.13.3)
    const double rbar = link_snr(omega0_, wf.tau_e_s, sbar, rbe.range_m, cfg_.ref);  // EQ-06-007
    const double pn = contrib_power(rbar, sg, cs, cd);                              // EQ-06-077
    if (pn >= kSameBinWarnLin) raw.warn_bins.push_back(ba.j);
    const double phi = draw_phase(master_, run_, n, cmd.key.start_us, phase_slot_);  // EQ-06-032
#if defined(PHAROS_TEST_HOOKS)
    // 6.13.3 test build: alpha_n = 0 and row.snr_inst_lin = 0 in this dwell; the draws, the target set, the row, the
    // bin, the illumination count and p_n are unchanged (CH14 14.5.1).
    if (hooks_.amplitude != nullptr && hooks_.amplitude->zero(n, cmd.key.start_us)) {
      amp = 0.0;
      v = 0.0;
    }
#endif

    TruthRow row{};
    row.key = cmd.key;
    row.target = n;
    row.t_truth_us = raw.tt;
    row.range_m = rbe.range_m;
    row.b_rad = rbe.b_rad;
    row.e_rad = rbe.e_rad;
    row.vr_mps = vr;
    row.bin = ba.j;
    row.rcs_m2 = sig;
    row.snr_mean_lin = rbar;
    row.snr_inst_lin = 0.5 * (v * v);
    row.sigma_lin = sg;
    row.pointing_loss_db = pattern_.pointing_loss_db(pv);
    row.scan_gain_db = pattern_.scan_gain_db(pv);
    row.doppler_loss_db = 0.0 - 20.0 * std::log10(cd);  // positive loss; 0.0 - keeps +0 for c_d = 1
    row.illum_count = illum_[p];
    rows_.push_back(row);  // obs_snr_lin: set in FINISH_LOOK (bin j is always computed)

    const Cplx a{amp * std::cos(phi), amp * std::sin(phi)};  // EQ-06-029
    const Cplx as = scale(a, sg);
    raw.contrib.push_back(Contribution{n, ba.j, scale(as, sg), scale(as, pv.delta_e), scale(as, pv.delta_b), xt,
                                       rbe.range_m, std::fabs(v)});
  }
  raw.row_end = rows_.size();
  std::sort(raw.contrib.begin(), raw.contrib.end(), [](const Contribution& x, const Contribution& y) {
    return x.j != y.j ? x.j < y.j : x.n < y.n;  // (bin, TargetId): no ties
  });
}

BinNoise RadarSensor::noise(Time start_us, int i, std::int32_t b) const {
#if defined(PHAROS_TEST_HOOKS)
  if (hooks_.fixed_noise != nullptr) return *hooks_.fixed_noise;
  if (hooks_.zero_noise) return BinNoise{};  // NOISE of 6.13.3, test build: zero samples, no draw (CH14 14.5.1)
#endif
  return draw_bin_noise(master_, run_, start_us, i, b, cfg_.range == RangeVariant::SNR_GAUSS, rx_slot_);
}

void RadarSensor::set_obs_snr(const DwellRaw& raw, std::int32_t j, double r) {
  for (std::size_t q = raw.row_begin; q < raw.row_end; ++q) {
    if (rows_[q].bin == j) rows_[q].obs_snr_lin = r;
  }
}

void RadarSensor::warn_samebin(const DwellCommand& cmd, std::int32_t j, Time t_us) {
  // CH06 6.6a, CH12 12.3.2: job_id, i1 = DwellKey.start_us, i2 = bin, tag; target_id stays empty.
  std::array<core::Cell, kEvCols> c{};
  c[kEvSource] = core::source_token(Source::SENSOR);
  c[kEvJob] = static_cast<std::uint64_t>(cmd.job_id);
  c[kEvI1] = static_cast<std::int64_t>(cmd.key.start_us);
  c[kEvI2] = static_cast<std::int64_t>(j);
  c[kEvTag] = kTagMulti;
  bus_.warn("W-SAMEBIN", t_us, core::RowView{"events.csv", std::span<const core::Cell>(c)});
}

void RadarSensor::warn_monodomain(JobId job, DetectionId det, Time t_us) {
  // CH06 EQ-06-052, CH12 12.3.2: job_id, det_id, tag; target_id stays empty.
  std::array<core::Cell, kEvCols> c{};
  c[kEvSource] = core::source_token(Source::SENSOR);
  c[kEvJob] = static_cast<std::uint64_t>(job);
  c[kEvDet] = static_cast<std::uint64_t>(det);
  c[kEvTag] = kTagMono;
  bus_.warn("W-MONODOMAIN", t_us, core::RowView{"events.csv", std::span<const core::Cell>(c)});
}

void RadarSensor::range_measure(core::Detection& det, bool has_src, double ref_range_m, double x, double r_stat,
                                double wr, double r_hat_m, std::int32_t j, double dr_m) const {
  if (cfg_.range == RangeVariant::SNR_GAUSS) {
    const double kr = cfg_.range_snr_k_lin;
    const double ff = cfg_.range_snr_fixed_frac_lin;
    det.range_m = has_src ? ref_range_m + sigma_r_m(x, dr_m, kr, ff) * wr                    // EQ-06-082
                          : bin_range_m(RangeVariant::GATE_RELATIVE, j, r_hat_m, dr_m);    // false alarm
    det.sigma_r_m = sigma_r_m(r_stat, dr_m, kr, ff);                                       // EQ-06-083
  } else {
    det.range_m = bin_range_m(cfg_.range, j, r_hat_m, dr_m);  // EQ-06-035 / EQ-06-037
    det.sigma_r_m = dr_m / std::sqrt(12.0);                    // EQ-06-011
  }
}

RadarSensor::Candidate RadarSensor::measure_dwell(const DwellRaw& raw, std::int32_t j, const Cplx& s,
                                                  const Cplx& de, const Cplx& db, double r, double x,
                                                  std::span<const Contribution> tg, const BinSums& sums,
                                                  const BinNoise& nz) const {
  const DwellCommand& cmd = raw.cmd;
  const Waveform& wf = waveform(cmd.waveform);
  // 6.8.4 domain: |s| = 0 is E-NUM (never for a detected bin).
  if (norm2(s) == 0.0)
    core::abort_run_from(Source::SENSOR, ErrorClass::NUM, cmd.key.start_us, "NONFINITE", "|s| = 0 in bin {}", j);
  Candidate c{};
  core::Detection& d = c.det;
  d.key = cmd.key;
  d.k_int = 1;
  d.bin = j;
  d.snr_lin = r;
  const bool has_src = !tg.empty();
  const TargetId nstar = has_src ? provenance_dwell(tg) : kNoTarget;  // EQ-06-040
  c.truth.provenance = nstar;
  c.truth.n_contrib = saturate_u8(tg.size());
  c.truth.merged = c.truth.n_contrib >= 2;
  c.truth.false_alarm = !has_src;
  double ref_range = 0.0;
  AxisPoint xt{};
  for (const Contribution& t : tg) {
    if (t.n == nstar) {
      ref_range = t.range_m;
      xt = t.xt;
    }
  }
  // BLAIR-SIGNAL; also GAUSS-249 for a false alarm and for a zero noise-free SNR (x == 0, 6.8.4). BLAIR-CAL measures
  // every detection from its samples, false alarms and x == 0 included.
  MonoMeas m{};
  if (cfg_.monopulse == MonopulseVariant::GAUSS_249 && has_src && x != 0.0) {
    const CompareInputs in{xt, sums.s, sums.de, sums.db, nz.we.re, nz.wb.re};
    m = measure_dwell_compare(pattern_, raw.xp, in, r, cfg_.sigma_model, mono_);  // EQ-06-054
  } else if (cfg_.monopulse == MonopulseVariant::BLAIR_CAL) {
    m = measure_dwell_cal(pattern_, raw.xp, s, de, db, r, cfg_.sigma_model, mono_);
    if (!m.cal_ok) cal_error(look_end_us(t_s_, k_, td_), j, m);
  } else {
    m = measure_dwell_signal(pattern_, raw.xp, s, de, db, r, cfg_.sigma_model, mono_);
  }
  d.r_e_lin = m.r_e;
  d.r_b_lin = m.r_b;
  d.b_rad = m.angles.b_rad;
  d.e_rad = m.angles.e_rad;
  d.sigma_b_rad = m.angles.sigma_b_rad;
  d.sigma_e_rad = m.angles.sigma_e_rad;
  d.rho_be = m.angles.rho_be;
  d.angle_src = core::AngleSource::MONOPULSE;
  d.domain_warn = m.warn;
  range_measure(d, has_src, ref_range, x, r - 1.0, nz.wr, cmd.r_hat_m, j, wf.dr_m);
  d.t_meas_us = raw.tt;  // EQ-06-014: t^tr_i of the dwell
  return c;
}

void RadarSensor::finish_blair_or(LookReturn& ret) {
  for (int i = 0; i < k_; ++i) {
    DwellRaw& raw = raw_[static_cast<std::size_t>(i)];
    const Waveform& wf = waveform(raw.cmd.waveform);
    std::vector<Candidate>& cand = per_dwell_[static_cast<std::size_t>(i)];
    bins_scratch_.clear();
    std::size_t q = 0;
    while (q < raw.contrib.size()) {  // keys(A) ascending
      const std::int32_t j = raw.contrib[q].j;
      const std::span<const Contribution> tg = bin_group(raw.contrib, j);
      q += tg.size();
      const BinNoise nz = noise(raw.cmd.key.start_us, i, raw.bins.pos(j));
      const BinSums sums = bin_sums(tg);
      const Cplx s = sums.s + nz.ws;  // EQ-06-030, EQ-06-031
      const Cplx de = sums.de + nz.we;
      const Cplx db = sums.db + nz.wb;
      const double r = 0.5 * norm2(s);  // EQ-06-033
      set_obs_snr(raw, j, r);
      const double x = 0.5 * norm2(sums.s);  // EQ-06-081
      bins_scratch_.push_back(j);
      if (detected(r, raw.cmd.threshold_lin)) cand.push_back(measure_dwell(raw, j, s, de, db, r, x, tg, sums, nz));
    }
    ret.dwells[static_cast<std::size_t>(i)].n_bins_computed = static_cast<std::uint16_t>(bins_scratch_.size());
    if (cfg_.false_alarm == FalseAlarmVariant::ON) {
      rng::Stream st(rng::derive_key(master_, run_, rng::Purpose::FalseAlarm,
                                     static_cast<std::uint64_t>(raw.cmd.key.start_us), static_cast<std::uint64_t>(i)),
                     fa_slot_);
      const auto [rmin, rmax] = geo::range_window_m(geo_, wf.tau_e_s);
      const FaWindow win{rmin, rmax, cfg_.range, raw.cmd.r_hat_m, wf.dr_m};
      fa_cand_.clear();
      fa_sample(st, raw.bins, bins_scratch_, 1, raw.cmd.threshold_lin, win, fa_cand_, fa_e_, fa_idx_,
                raw.cmd.key.start_us);
      for (const FaCandidate& fc : fa_cand_) {
        const FaDwell& f = fc.d[0];
        cand.push_back(measure_dwell(raw, fc.j, f.s, f.de, f.db, 0.5 * norm2(f.s), 0.0, {}, BinSums{}, BinNoise{}));
      }
      std::sort(cand.begin(), cand.end(), [](const Candidate& a, const Candidate& b) { return a.det.bin < b.det.bin; });
    }
  }
}

void RadarSensor::finish_nci(LookReturn& ret) {
  const bool snr_gauss = cfg_.range == RangeVariant::SNR_GAUSS;
  const DwellRaw& raw0 = raw_[0];
  const Waveform& wf = waveform(raw0.cmd.waveform);
  const double kd = static_cast<double>(k_);
  const Time t_tag = meas_time_nci_us(t_s_, k_, td_);  // EQ-06-014
  // U: union of the bins with targets over the look, ascending.
  bins_scratch_.clear();
  for (int i = 0; i < k_; ++i)
    for (const Contribution& c : raw_[static_cast<std::size_t>(i)].contrib) bins_scratch_.push_back(c.j);
  std::sort(bins_scratch_.begin(), bins_scratch_.end());
  bins_scratch_.erase(std::unique(bins_scratch_.begin(), bins_scratch_.end()), bins_scratch_.end());

  for (const std::int32_t j : bins_scratch_) {
    std::array<NciDwell, kMaxDwellsPerLook> d{};
    std::array<NciNoiseFree, kMaxDwellsPerLook> nf{};
    std::array<std::span<const Contribution>, kMaxDwellsPerLook> tg{};
    BinNoise nz0{};
    double xs = 0.0;
    double zs = 0.0;
    for (int i = 0; i < k_; ++i) {
      const DwellRaw& raw = raw_[static_cast<std::size_t>(i)];
      const std::size_t ii = static_cast<std::size_t>(i);
      tg[ii] = bin_group(raw.contrib, j);
      const BinNoise nz = noise(raw.cmd.key.start_us, i, raw.bins.pos(j));
      if (i == 0) nz0 = nz;
      const BinSums sums = bin_sums(tg[ii]);  // empty sum = 0
      d[ii].s = sums.s + nz.ws;
      d[ii].de = sums.de + nz.we;
      d[ii].db = sums.db + nz.wb;
      d[ii].r = 0.5 * norm2(d[ii].s);
      nf[ii] = NciNoiseFree{sums.s, sums.de, sums.db};
      set_obs_snr(raw, j, d[ii].r);
      xs = xs + 0.5 * norm2(sums.s);  // EQ-06-081, i ascending
      zs = zs + d[ii].r;              // EQ-06-058, i ascending
    }
    if (!detected(zs, raw0.cmd.threshold_lin)) continue;

    // MEASURE_NCI
    Candidate c{};
    core::Detection& det = c.det;
    det.key = raw0.cmd.key;
    det.k_int = static_cast<std::uint8_t>(k_);
    det.bin = j;
    det.snr_lin = zs;
    // EQ-06-040 NCI rule: the union of the dwells' bin sets, scored by sum_i |alpha Sigma^2| (i ascending; the
    // phase-free magnitude of provenance_dwell, multitarget.hpp).
    score_.clear();
    for (int i = 0; i < k_; ++i) {
      for (const Contribution& t : tg[static_cast<std::size_t>(i)]) {
        auto it = std::find_if(score_.begin(), score_.end(), [&](const auto& e) { return e.first == t.n; });
        if (it == score_.end()) {
          score_.emplace_back(t.n, t.mag);
        } else {
          it->second = it->second + t.mag;
        }
      }
    }
    const bool has_src = !score_.empty();
    TargetId nstar = kNoTarget;
    double best = -1.0;
    for (const auto& [n, sc] : score_) {
      if (sc > best || (sc == best && n < nstar)) {
        nstar = n;
        best = sc;
      }
    }
    c.truth.provenance = nstar;
    c.truth.n_contrib = saturate_u8(score_.size());
    c.truth.merged = c.truth.n_contrib >= 2;
    c.truth.false_alarm = !has_src;
    // GAUSS-249 with a source target and X != 0; BLAIR-SIGNAL otherwise (false alarm, X = 0: 6.8.4).
    const bool compare = cfg_.monopulse == MonopulseVariant::GAUSS_249 && has_src && xs != 0.0;
    // Mean truth of the provenance target over the dwells with truth (t_spawn <= t^tr_i < t_end), i ascending,
    // divided once (EQ-06-082, EQ-06-086).
    double mean_r = 0.0;
    AxisPoint xt_mean{};
    if (has_src && (compare || snr_gauss)) {
      const Lifetime lt = targets_.lifetime(nstar);
      double sr = 0.0;
      double sb = 0.0;
      double se = 0.0;
      int cnt = 0;
      for (int i = 0; i < k_; ++i) {
        const Time tt = raw_[static_cast<std::size_t>(i)].tt;
        if (!(lt.t_spawn_us <= tt && tt < lt.t_stop_us)) continue;
        const TruthStateEnu q = targets_.query_enu(nstar, tt);
        const geo::Rbe rbe = geo::enu_to_rbe(geo_.site, q.p_enu_m);
        const AxisPoint xt = pattern_.axis_args(rbe.b_rad, rbe.e_rad);
        sr = sr + rbe.range_m;
        sb = sb + xt.b;
        se = se + xt.e;
        cnt = cnt + 1;
      }
      const double nc = static_cast<double>(cnt);
      mean_r = sr / nc;
      xt_mean = AxisPoint{sb / nc, se / nc};
    }
    const std::span<const NciDwell> dk(d.data(), static_cast<std::size_t>(k_));
    MonoMeas m{};
    if (compare) {
      const NciCompareInputs in{xt_mean, std::span<const NciNoiseFree>(nf.data(), static_cast<std::size_t>(k_)),
                                nz0.we.re, nz0.wb.re};
      m = measure_nci_compare(pattern_, raw0.xp, dk, zs, in, cfg_.sigma_model, mono_);  // EQ-06-086
    } else if (cfg_.monopulse == MonopulseVariant::BLAIR_CAL) {
      m = measure_nci_cal(pattern_, raw0.xp, dk, zs, cfg_.sigma_model, mono_);  // EQ-06-059, EQ-06-060, calibrated
      if (!m.cal_ok) cal_error(look_end_us(t_s_, k_, td_), j, m);
    } else {
      m = measure_nci_signal(pattern_, raw0.xp, dk, zs, cfg_.sigma_model, mono_);  // EQ-06-059, EQ-06-060
    }
    det.r_e_lin = m.r_e;
    det.r_b_lin = m.r_b;
    det.b_rad = m.angles.b_rad;
    det.e_rad = m.angles.e_rad;
    det.sigma_b_rad = m.angles.sigma_b_rad;
    det.sigma_e_rad = m.angles.sigma_e_rad;
    det.rho_be = m.angles.rho_be;
    det.angle_src = core::AngleSource::MONOPULSE;
    det.domain_warn = m.warn;
    range_measure(det, has_src, mean_r, xs, zs - kd, nz0.wr, raw0.cmd.r_hat_m, j, wf.dr_m);
    det.t_meas_us = t_tag;
    nci_.push_back(c);
  }
  for (int i = 0; i < k_; ++i)
    ret.dwells[static_cast<std::size_t>(i)].n_bins_computed = static_cast<std::uint16_t>(bins_scratch_.size());

  if (cfg_.false_alarm == FalseAlarmVariant::ON) {
    rng::Stream st(rng::derive_key(master_, run_, rng::Purpose::FalseAlarm,
                                   static_cast<std::uint64_t>(raw0.cmd.key.start_us), 0),
                   fa_slot_);
    const auto [rmin, rmax] = geo::range_window_m(geo_, wf.tau_e_s);
    const FaWindow win{rmin, rmax, cfg_.range, raw0.cmd.r_hat_m, wf.dr_m};
    fa_cand_.clear();
    fa_sample(st, raw0.bins, bins_scratch_, k_, raw0.cmd.threshold_lin, win, fa_cand_, fa_e_, fa_idx_,
              raw0.cmd.key.start_us);
    for (const FaCandidate& fc : fa_cand_) {
      std::array<NciDwell, kMaxDwellsPerLook> d{};
      for (int l = 0; l < k_; ++l) {
        const FaDwell& f = fc.d[static_cast<std::size_t>(l)];
        d[static_cast<std::size_t>(l)] = NciDwell{f.s, f.de, f.db, f.r};
      }
      Candidate c{};
      c.det.key = raw0.cmd.key;
      c.det.k_int = static_cast<std::uint8_t>(k_);
      c.det.bin = fc.j;
      c.det.snr_lin = fc.z;
      const std::span<const NciDwell> dfa(d.data(), static_cast<std::size_t>(k_));
      MonoMeas m{};
      if (cfg_.monopulse == MonopulseVariant::BLAIR_CAL) {
        m = measure_nci_cal(pattern_, raw0.xp, dfa, fc.z, cfg_.sigma_model, mono_);
        if (!m.cal_ok) cal_error(look_end_us(t_s_, k_, td_), fc.j, m);
      } else {
        m = measure_nci_signal(pattern_, raw0.xp, dfa, fc.z, cfg_.sigma_model, mono_);
      }
      c.det.r_e_lin = m.r_e;
      c.det.r_b_lin = m.r_b;
      c.det.b_rad = m.angles.b_rad;
      c.det.e_rad = m.angles.e_rad;
      c.det.sigma_b_rad = m.angles.sigma_b_rad;
      c.det.sigma_e_rad = m.angles.sigma_e_rad;
      c.det.rho_be = m.angles.rho_be;
      c.det.angle_src = core::AngleSource::MONOPULSE;
      c.det.domain_warn = m.warn;
      range_measure(c.det, false, 0.0, 0.0, fc.z - kd, 0.0, raw0.cmd.r_hat_m, fc.j, wf.dr_m);
      c.det.t_meas_us = t_tag;
      c.truth.provenance = kNoTarget;
      c.truth.false_alarm = true;
      nci_.push_back(c);
    }
    std::sort(nci_.begin(), nci_.end(), [](const Candidate& a, const Candidate& b) { return a.det.bin < b.det.bin; });
  }
}

void RadarSensor::check_finite(const LookReturn& ret, const TruthSidecar& side, Time t_us) const {
  // 6.13.3 finiteness (CH02 2.4b.4): every real output field, E-NUM NONFINITE "<where> <index>". The index is the
  // position in the field list of the group:
  //   Detection: range_m, snr_lin, r_e_lin, r_b_lin, e_rad, b_rad, sigma_e_rad, sigma_b_rad, rho_be, sigma_r_m
  //   TruthRow:  range_m, b_rad, e_rad, vr_mps, rcs_m2, snr_mean_lin, snr_inst_lin, obs_snr_lin, sigma_lin,
  //              pointing_loss_db, scan_gain_db, doppler_loss_db
  // obs_snr_lin always has a value: the bin of every row is computed (6.13.1).
  auto det_ok = [&](const core::Detection& d) {
    const std::array<double, 10> v = {d.range_m, d.snr_lin, d.r_e_lin, d.r_b_lin, d.e_rad,
                                      d.b_rad, d.sigma_e_rad, d.sigma_b_rad, d.rho_be, d.sigma_r_m};
    core::require_finite(v, "finish_look Detection", t_us, Source::SENSOR);
  };
  for (const core::DwellReturn& dr : ret.used_dwells()) {
    core::require_finite(std::span<const double>(&dr.energy_j, 1), "finish_look DwellReturn.energy_j", t_us,
                         Source::SENSOR);
    for (const core::Detection& d : dr.det) det_ok(d);
  }
  for (const core::Detection& d : ret.look_det) det_ok(d);
  for (const TruthRow& r : side.rows) {
    const std::array<double, 12> v = {r.range_m,      r.b_rad,          r.e_rad,        r.vr_mps,
                                      r.rcs_m2,       r.snr_mean_lin,   r.snr_inst_lin, r.obs_snr_lin,
                                      r.sigma_lin,    r.pointing_loss_db, r.scan_gain_db, r.doppler_loss_db};
    core::require_finite(v, "finish_look TruthRow", t_us, Source::SENSOR);
  }
}

void RadarSensor::finish_look(LookReturn& ret, TruthSidecar& side) {
  const Time t_end = look_end_us(t_s_, k_ > 0 ? k_ : 1, td_);
  if (!look_open_) cmd_error(t_end, "finish_look without begin_look");
  // FINISH_LOOK requires every dwell slot to have started (CH06 6.13.3).
  for (int i = 0; i < k_; ++i)
    if (!raw_[static_cast<std::size_t>(i)].present) cmd_error(t_end, "finish_look before every dwell");
  ret.clear();
  side.clear();
  look_open_ = false;

  // W-SAMEBIN (6.6a): once per dwell and bin, on the dwell's target set. The warning rows carry the LOOK_END time.
  for (int i = 0; i < k_; ++i) {
    DwellRaw& raw = raw_[static_cast<std::size_t>(i)];
    std::sort(raw.warn_bins.begin(), raw.warn_bins.end());
    std::size_t q = 0;
    while (q < raw.warn_bins.size()) {
      std::size_t e = q;
      while (e < raw.warn_bins.size() && raw.warn_bins[e] == raw.warn_bins[q]) ++e;
      if (e - q >= 2) warn_samebin(raw.cmd, raw.warn_bins[q], t_end);
      q = e;
    }
  }

  ret.look_start_us = t_s_;
  ret.k = static_cast<std::uint8_t>(k_);
  ret.combine = cfg_.combine;
  for (int i = 0; i < k_; ++i) {
    core::DwellReturn& dr = ret.dwells[static_cast<std::size_t>(i)];
    const DwellRaw& raw = raw_[static_cast<std::size_t>(i)];
    dr.key = raw.cmd.key;
    dr.executed = true;
    dr.n_bins_gate = static_cast<std::uint16_t>(raw.bins.count());
    dr.energy_j = dwell_energy_j(waveform(raw.cmd.waveform), cfg_.ref.pt_w);  // EQ-06-076
  }

  // Detections in emission order: BLAIR-OR (dwell, bin), NCI bin; then DetectionIds and the W-MONODOMAIN rows (6.13.3).
  if (cfg_.combine == core::Combine::BLAIR_OR) {
    for (int i = 0; i < k_; ++i) per_dwell_[static_cast<std::size_t>(i)].clear();
    finish_blair_or(ret);
    for (int i = 0; i < k_; ++i) {
      core::DwellReturn& dr = ret.dwells[static_cast<std::size_t>(i)];
      for (Candidate& c : per_dwell_[static_cast<std::size_t>(i)]) {
        c.det.id = next_id_;
        c.truth.id = next_id_;
        next_id_ = next_id_ + 1;
        dr.det.push_back(c.det);
        side.det.push_back(c.truth);
        if (c.det.domain_warn) warn_monodomain(raw_[static_cast<std::size_t>(i)].cmd.job_id, c.det.id, t_end);
      }
    }
  } else {
    nci_.clear();
    finish_nci(ret);
    for (Candidate& c : nci_) {
      c.det.id = next_id_;
      c.truth.id = next_id_;
      next_id_ = next_id_ + 1;
      ret.look_det.push_back(c.det);
      side.det.push_back(c.truth);
      if (c.det.domain_warn) warn_monodomain(raw_[0].cmd.job_id, c.det.id, t_end);
    }
  }
  for (const std::size_t p : touched_) illum_[p] = illum_[p] + 1;  // c_n += 1 at LOOK_END (REQ-RAD-030)
  side.rows.assign(rows_.begin(), rows_.end());
  check_finite(ret, side, t_end);  // 6.13.3 finiteness, E-NUM
}

}  // namespace sim::world::radar
