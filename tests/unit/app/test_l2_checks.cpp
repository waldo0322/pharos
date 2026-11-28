// SPDX-License-Identifier: MIT
// The CH14 14.5 (L2 single-target closed loop) checks that need a whole run, through run_one on the scenario files:
//   TST-SYS-004 (a)   pointing and gate centre of every DwellCommand = predict_state(TrackId, t_p) again right after
//                     the dispatch through MDL-RRM-POINTING-v1 (bit equality), SCN-BLAIR-T1 and SCN-ARC-SINGLE
//   TST-SYS-004 (b),  14.5.5 / EQ-14-031 in its log form: pointing loss and scan gain recomputed from the L3
//   TST-LOG-012       dwells.csv of SCN-ARC-SINGLE run 0; the BLAIR-OR threshold criterion and the beam-switch
//                     criterion of CH12 REQ-LOG-012
//   TST-RRM-001 (a)   consecutive start intervals of a track's looks >= T_min = 100 000 us
//   CH10 10.6.3 [D]   SCN-BLAIR-T1 truth inside the printed envelope; U_scn = 1000 / 980 000 (T1, table blair6),
//                     0.002 (ARC)
//   TST-VV-014        14.5.4: fixed revisit sweep on SCN-ARC-SINGLE with k = 1, Jonckheere-Terpstra on CH11 metrics
//                     21 and 10 ("[mc]": 80 runs)
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include <pharos/geo.hpp>

#include "core/geo/geo_internal.hpp"
#include "unit/app/app_test_util.hpp"
#include "vvstat/vvstat.hpp"
#include "world/radar/pattern.hpp"

using apptest::Case;
using apptest::Csv;
using apptest::RunOut;
using sim::Time;
namespace wr = sim::world::radar;
namespace fs = std::filesystem;

namespace {

const RunOut& arc_l3() {   // the golden single-target run of 14.5.5: SCN-ARC-SINGLE run 0 at log level L3
  static const RunOut kRun = apptest::run(Case{.scenario = "scn_arc_single", .set_list = {"logging.level=\"L3\""}, .tag = "arc_l3"});
  return kRun;
}

const RunOut& blair_t1_l3() {
  static const RunOut kRun = apptest::run(Case{.scenario = "scn_blair_t1", .set_list = {"logging.level=\"L3\""}, .tag = "blair_t1_l3"});
  return kRun;
}

// The run's antenna pattern from the run constants (default variant BLAIR-PI, BE-SEPARABLE, PUBLISHED).
wr::AntennaPattern pattern_of(const RunOut& r) {
  const sim::app::RunStatic& s = r.run_static.value();
  const sim::geo::Site site = sim::geo::make_site(sim::geo::Lla{s.site.lat_rad, s.site.lon_rad, s.site.h_m},
                                                  s.radar.alpha_f_rad, s.radar.e_b_rad);
  return wr::AntennaPattern(wr::PatternVariant::BLAIR_PI, wr::AngleArg::BE_SEPARABLE, wr::PatternNorm::PUBLISHED, site);
}

struct Recomputed {
  int rows = 0;
  int in_gate = 0;
  double max_lp_db = 0.0;
  double max_gsc_db = 0.0;
};

// EQ-14-031 on a dwells.csv file: L_p and G_sc of EQ-06-023 from the logged pointing and the logged truth angles.
Recomputed recompute(const Csv& csv, const wr::AntennaPattern& pat) {
  Recomputed out;
  for (std::size_t i = 0; i < csv.rows.size(); ++i) {
    ++out.rows;
    if (csv.at(i, "truth_in_gate") != "1") continue;   // rows without sensor values are left out (14.5.5)
    ++out.in_gate;
    const double b_hat = apptest::csv_real(csv.at(i, "b_hat_rad")).value();
    const double e_hat = apptest::csv_real(csv.at(i, "e_hat_rad")).value();
    const double b = apptest::csv_real(csv.at(i, "truth_b_rad")).value();
    const double e = apptest::csv_real(csv.at(i, "truth_e_rad")).value();
    const wr::PatternValue pv = pat.eval(pat.axis_args(b, e), pat.axis_args(b_hat, e_hat));
    out.max_lp_db = std::max(out.max_lp_db, std::fabs(pat.pointing_loss_db(pv) -
                                                      apptest::csv_real(csv.at(i, "truth_pointing_loss_db")).value()));
    out.max_gsc_db = std::max(out.max_gsc_db, std::fabs(pat.scan_gain_db(pv) -
                                                        apptest::csv_real(csv.at(i, "truth_scan_gain_db")).value()));
  }
  return out;
}

void check_pointing(const RunOut& r) {
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  REQUIRE(!r.looks.empty());
  int checked = 0, equal = 0;
  for (const apptest::LookProbe& p : r.looks) {
    if (!p.pointing_recomputed) continue;
    ++checked;
    if (p.pointing_bit_equal) ++equal;
  }
  CHECK(checked == static_cast<int>(r.looks.size()));   // no search look in these scenarios
  CHECK(equal == checked);
}

void check_min_interval(const RunOut& r) {
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  Time min_gap = std::numeric_limits<Time>::max();
  for (std::size_t i = 1; i < r.looks.size(); ++i) {
    if (r.looks[i].track != r.looks[i - 1].track) continue;
    const Time gap = r.looks[i].t0_us - r.looks[i - 1].t0_us;
    min_gap = std::min(min_gap, gap);
    CHECK(gap >= 100000);
  }
  INFO("smallest start interval " << min_gap << " us");
  CHECK(min_gap == 100000);   // the two ACQUIRE looks (EQ-08-030: r_2 = s_1 + T_min)
}

double load_max(const RunOut& r) {
  const sim::serial::Value* scenario = r.manifest.find("scenario");
  const sim::serial::Value* load = scenario != nullptr ? scenario->find("load") : nullptr;
  const sim::serial::Value* max = load != nullptr ? load->find("max") : nullptr;
  return max != nullptr && max->is_number() ? max->as_double() : -1.0;
}

}  // namespace

TEST_CASE("TST-SYS-004 (a): DwellCommand pointing = predict_state again at t_p, bit for bit", "[app][l2][TST-SYS-004]") {
  SECTION("SCN-BLAIR-T1 (BLAIR-OR, k = 1)") { check_pointing(apptest::blair_t1()); }
  SECTION("SCN-ARC-SINGLE (NCI, k = 2)") { check_pointing(arc_l3()); }
}

TEST_CASE("TST-SYS-004 (b), 14.5.5: L_p and G_sc recomputed from the L3 dwells.csv within 1e-9 dB (EQ-14-031)",
          "[app][l2][TST-SYS-004][TST-LOG-012]") {
  SECTION("SCN-ARC-SINGLE run 0, the golden single-target run") {
    const RunOut& r = arc_l3();
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const Csv csv = apptest::read_csv(r.run_dir / "dwells.csv");
    REQUIRE(!csv.rows.empty());
    const Recomputed x = recompute(csv, pattern_of(r));
    INFO("rows " << x.rows << ", in gate " << x.in_gate << ", max |dL_p| " << x.max_lp_db << " dB, max |dG_sc| "
                 << x.max_gsc_db << " dB");
    CHECK(x.in_gate > 0);
    CHECK(x.max_lp_db <= 1e-9);
    CHECK(x.max_gsc_db <= 1e-9);
    // The file holds what the tap saw: one row per dwell and truth row, in dwell order (CH12 12.4.1).
    CHECK(csv.rows.size() == r.dwells.size());
    std::printf("TST-SYS-004 (b) SCN-ARC-SINGLE: %d rows, %d in gate, max |dL_p| %.3g dB, max |dG_sc| %.3g dB\n", x.rows,
                x.in_gate, x.max_lp_db, x.max_gsc_db);
  }
  SECTION("SCN-BLAIR-T1 run 0") {
    const RunOut& r = blair_t1_l3();
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const Csv csv = apptest::read_csv(r.run_dir / "dwells.csv");
    const Recomputed x = recompute(csv, pattern_of(r));
    // One row per look (k = 1, one target): 8 INIT and 166 TRACK looks at the periods of table blair6
    // (test_closed_loop.cpp derives the TRACK look starts, CH09 EQ-09-001, EQ-09-004).
    CHECK(x.rows == 174);
    CHECK(x.in_gate == 174);
    CHECK(x.max_lp_db <= 1e-9);
    CHECK(x.max_gsc_db <= 1e-9);
  }
}

TEST_CASE("CH12 REQ-LOG-012: dwells.csv records the threshold decision and the beam-switch offset", "[app][l2][TST-LOG-012]") {
  SECTION("BLAIR-OR: truth_obs_snr_lin > threshold_lin exactly where truth_bin_det = 1") {
    const RunOut& r = blair_t1_l3();
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const Csv csv = apptest::read_csv(r.run_dir / "dwells.csv");
    int judged = 0;
    for (std::size_t i = 0; i < csv.rows.size(); ++i) {
      if (csv.at(i, "combine") != "BLAIR-OR") continue;
      const std::optional<double> obs = apptest::csv_real(csv.at(i, "truth_obs_snr_lin"));
      if (!obs) continue;
      ++judged;
      const double eta = apptest::csv_real(csv.at(i, "threshold_lin")).value();
      CHECK((*obs > eta) == (csv.at(i, "truth_bin_det") == "1"));
    }
    CHECK(judged == 174);   // every row of the 174 looks
    // The dwell columns the run assembler writes from the DwellCommand (CH12 12.4.1 columns 2 - 16): eight INIT looks
    // (track_mgmt.n_init = 8, CH07 7.7.5), then the TRACK looks.
    CHECK(csv.at(0, "task_kind") == "INIT");
    CHECK(csv.at(7, "task_kind") == "INIT");
    CHECK(csv.at(8, "task_kind") == "TRACK");
    CHECK(csv.at(0, "waveform") == "8");
    CHECK(csv.at(0, "k") == "1");
    CHECK(csv.at(0, "n_rows") == "1");
    CHECK(csv.at(0, "truth_target_id") == "0");
    // PROVENANCE binds a CUE-LS track to the target of its cue at initiation (CH11 EQ-11-003): bound from row 0 on.
    for (std::size_t i = 0; i < csv.rows.size(); ++i) CHECK(csv.at(i, "truth_bound") == "1");
  }
  SECTION("radar.beam_switch_us = 2000: look_start_us = job start + 2000 in every row") {
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1",
                                       .set_list = {"logging.level=\"L3\"", "radar.beam_switch_us=2000"},
                                       .tag = "beam_switch"});
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const Csv csv = apptest::read_csv(r.run_dir / "dwells.csv");
    REQUIRE(!csv.rows.empty());
    REQUIRE(csv.rows.size() == r.looks.size());   // k = 1, one truth row per dwell
    for (std::size_t i = 0; i < csv.rows.size(); ++i) {
      CHECK(apptest::csv_int(csv.at(i, "job_id")) == static_cast<std::int64_t>(r.looks[i].job));
      CHECK(apptest::csv_int(csv.at(i, "look_start_us")) == r.looks[i].t0_us + 2000);
      CHECK(r.looks[i].ts_us == r.looks[i].t0_us + 2000);
    }
  }
}

TEST_CASE("TST-RRM-001 (a): consecutive look starts of a track are >= 100 000 us apart", "[app][l2][TST-RRM-001]") {
  SECTION("SCN-BLAIR-T1") { check_min_interval(apptest::blair_t1()); }
  SECTION("SCN-ARC-SINGLE") { check_min_interval(arc_l3()); }
}

TEST_CASE("CH10 10.6.3 [D]: SCN-BLAIR-T1 truth stays inside the printed envelope; U_scn of the two scenarios", "[app][l2]") {
  const RunOut& r = apptest::blair_t1();
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  REQUIRE(r.truth.size() == 3300);
  double r_min = 1e30, r_max = 0.0, b_min = 1e30, b_max = -1e30, e_min = 1e30, e_max = -1e30;
  for (const apptest::TruthCopy& t : r.truth) {
    r_min = std::min(r_min, t.range_m);
    r_max = std::max(r_max, t.range_m);
    b_min = std::min(b_min, t.b_rad);
    b_max = std::max(b_max, t.b_rad);
    e_min = std::min(e_min, t.e_rad);
    e_max = std::max(e_max, t.e_rad);
  }
  const double d = 180.0 / 3.14159265358979323846;
  INFO("range " << r_min << " .. " << r_max << " m, bearing " << b_min * d << " .. " << b_max * d
                << " deg, elevation " << e_min * d << " .. " << e_max * d << " deg");
  // The spec prints the T1 .. T6 envelope (CH05 5.3.2); T1 lies inside it.
  CHECK(r_min >= 21200.0 - 50.0);
  CHECK(r_max <= 90900.0 + 50.0);
  CHECK(b_min * d >= -56.0 - 0.05);
  CHECK(b_max * d <= 51.6 + 0.05);
  CHECK(e_min * d >= 0.92 - 0.005);
  CHECK(e_max * d <= 10.5 + 0.05);
  // EQ-10-019 (manifest scenario.load.max): the maximum of k t_d / T(R) over the truth grid. T1: k = 1, t_d = 1000 us
  // and table blair6; its ranges 55.1 .. 78.7 km reach band [60, 80) km, so 1000 / 980 000. ARC: 2 * 1000 / 1 000 000
  // (one-band table).
  Time t_min = std::numeric_limits<Time>::max();
  for (const apptest::TruthCopy& t : r.truth) t_min = std::min(t_min, apptest::table_blair6().period(t.range_m));
  CHECK(t_min == 980000);
  CHECK(load_max(r) == 1000.0 / 980000.0);
  CHECK(load_max(arc_l3()) == 0.002);
}

TEST_CASE("TST-VV-014 fixed revisit sweep: metrics 21 and 10 grow with the period (14.5.4, REQ-VV-011)",
          "[.mc][mc][app][l2][TST-VV-014]") {
  // SCN-ARC-SINGLE with k = 1, ALG-EDF-v1 static period T in {0.5, 1, 1.5, 2} s, 20 runs per level.
  // Run numbers of 14.7.6: i = 10^6 c + j with the level number c; master seed M_t of TST-VV-014.
  const std::int64_t master = (std::int64_t{14000} + 14) * 4294967296ll + 20261023ll;
  const std::int64_t periods_us[4] = {500000, 1000000, 1500000, 2000000};
  const int n_t = 20;
  std::vector<std::vector<double>> aim(4), rmse(4);
  int undefined[4] = {0, 0, 0, 0};
  for (int c = 0; c < 4; ++c) {
    for (int j = 0; j < n_t; ++j) {
      Case cs;
      cs.scenario = "scn_arc_single";
      cs.set_list = {"track_class.aircraft.dwells=1", "alg.edf.aircraft.k=[1]",
                     "alg.edf.aircraft.period_us=[" + std::to_string(periods_us[c]) + "]"};
      cs.seed = master;
      cs.run_index = static_cast<std::uint32_t>(1000000 * c + j);
      cs.tag = "vv014";
      cs.observe = false;
      const RunOut r = apptest::run(cs);
      REQUIRE(r.result.status == sim::log::RunStatus::OK);
      const std::optional<double> m21 = apptest::summary_value(r.run_dir, 21);
      const std::optional<double> m10 = apptest::summary_value(r.run_dir, 10);
      INFO("level " << c << " run " << j);
      // SPEC-GAP: 14.5.4 does not say what a run contributes whose target failed. With the default sample sets
      // (evaluation.acc.sample_set and evaluation.cost.sample_set = MAINTAINED) a failed target gives no sample, so
      // metrics 21 and 10 of a run whose one target failed (F0 INIT_FAIL at 90 km with k = 1, or a later F1 loss)
      // have no value. Such a run is left out of its level's sample; the Jonckheere-Terpstra statistic (EQ-14-017)
      // takes levels of unequal size.
      CHECK(m21.has_value() == m10.has_value());
      if (!m21 || !m10) {
        CHECK(apptest::summary_value(r.run_dir, 1) == 1.0);   // FAIL_FRAC: the run's target failed
        ++undefined[c];
        continue;
      }
      aim[static_cast<std::size_t>(c)].push_back(*m21);
      rmse[static_cast<std::size_t>(c)].push_back(*m10);
    }
  }
  for (int c = 0; c < 4; ++c) {
    std::printf("TST-VV-014 T = %.1f s: %d of %d runs with a failed target (left out)\n",
                static_cast<double>(periods_us[c]) * 1e-6, undefined[c], n_t);
    REQUIRE(aim[static_cast<std::size_t>(c)].size() >= static_cast<std::size_t>(n_t / 2));
  }
  const auto mean = [](const std::vector<double>& v) {
    double s = 0.0;
    for (const double x : v) s += x;
    return s / static_cast<double>(v.size());
  };
  for (int c = 0; c < 4; ++c)
    std::printf("TST-VV-014 T = %.1f s: mean aim cross-range RMS %.2f m, mean maintained RMSE %.2f m\n",
                static_cast<double>(periods_us[c]) * 1e-6, mean(aim[static_cast<std::size_t>(c)]),
                mean(rmse[static_cast<std::size_t>(c)]));
  const sim::test::vvstat::Jt jt_aim = sim::test::vvstat::jonckheere(aim);
  const sim::test::vvstat::Jt jt_rmse = sim::test::vvstat::jonckheere(rmse);
  std::printf("TST-VV-014 Jonckheere-Terpstra: metric 21 z = %.2f p = %.3g; metric 10 z = %.2f p = %.3g\n", jt_aim.z,
              jt_aim.p, jt_rmse.z, jt_rmse.p);
  CHECK(sim::test::vvstat::show_pass(jt_aim.p, std::nullopt));
  CHECK(sim::test::vvstat::show_pass(jt_rmse.p, std::nullopt));
}
