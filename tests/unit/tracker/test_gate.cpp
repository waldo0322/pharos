// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-029 - TV-TRK-033 (MDL-TRK-GATE-v1: the gate statistics of MODE-UNION, COMBINED and COMMON-MAX,
// their decisions, ties and boundary, the range intervals of EQ-07-033 and the assignment cost of EQ-07-034 under a
// mode gate), and the random cases of the independent reference implementation on the F-GATE prediction
// (TST-TRK-011). The statistics are formed with the functions the manager uses (gate_eval on the
// [p; v] block of each prediction, select_gate, range_pred and form_range_candidate, gnn_assign).
// Further the candidate condition of REQ-TRK-013 in binary64 (the boundary pairs that an interval-endpoint comparison
// loses, and random dwells of reduced against exhaustive gating) and the gate values that are not finite (CH03 3.7.1).
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/rng.hpp>

#include "control/tracker/association.hpp"
#include "control/tracker/gate.hpp"
#include "control/tracker/imm.hpp"
#include "control/tracker/measurement.hpp"
#include "core/linalg/linalg.hpp"
#include "core/rng/key.hpp"
#include "fgate_fixture.hpp"
#include "gate_expect.hpp"
#include "tracker_test_util.hpp"
#include "tv_gate_ref.hpp"

using namespace sim;
using namespace sim::control;
using tt::fgate_model;
using tt::fgate_r;
using tt::fgate_state;
using tt::near_printed;

namespace {

// The TV tolerance (max(rel |e|, abs)). The printed-digits allowance of tt::near_printed applies only to values printed
// with ten or more significant digits; the shorter values of the tables (16, 49, 2.25, 0.0625, ...) are exact decimals.
bool tv_near(double actual, const char* expected, double rel_tol, double abs_tol = 0.0) {
  const std::string s(expected);
  const std::string mant = s.substr(0, s.find_first_of("eE"));
  int digits = 0;
  bool lead = true;
  for (const char ch : mant) {
    if (ch < '0' || ch > '9') continue;
    if (lead && ch == '0') continue;
    lead = false;
    ++digits;
  }
  if (digits >= 10) return tt::near_printed(actual, s, rel_tol, abs_tol);
  const double e = std::strtod(expected, nullptr);
  const double tol = std::max(rel_tol * std::fabs(e), abs_tol);
  return std::fabs(actual - e) <= tol;
}

constexpr double kGamma = 16.0;
constexpr GateForm kForms[3] = {GateForm::COMBINED, GateForm::MODE_UNION, GateForm::COMMON_MAX};

Mat<6, 6> pv_block(const Mat<10, 10>& p) {
  Mat<6, 6> o{};
  for (int a = 0; a < 6; ++a)
    for (int b = 0; b < 6; ++b) o.m[a][b] = p.m[a][b];
  return o;
}

Mat<3, 3> pos3(const Mat<6, 6>& p) {
  Mat<3, 3> o{};
  for (int a = 0; a < 3; ++a)
    for (int b = 0; b < 3; ++b) o.m[a][b] = p.m[a][b];
  return o;
}

Vec<3> pos_of(const Vec<10>& x) { return Vec<3>{{x.v[0], x.v[1], x.v[2]}}; }
Vec<3> pos_of(const Vec<6>& x) { return Vec<3>{{x.v[0], x.v[1], x.v[2]}}; }

// The F-GATE prediction at t_meas = 1 s in the form the manager gates with (EQ-07-023 - EQ-07-027, EQ-07-064).
struct GatePred {
  ImmPrediction pr;
  Vec<3> zhat_c;
  Mat<3, 3> hp_c;
  std::array<Vec<3>, 2> zhat_m;
  std::array<Mat<3, 3>, 2> hp_m;
  std::array<Mat<6, 6>, 2> p_m;
};

GatePred fgate_prediction(const geo::Site& site) {
  const ImmModel model = fgate_model(site);
  GatePred g{};
  g.pr = imm_predict(model, fgate_state(), 1000000);
  REQUIRE(g.pr.status == num::Status::Ok);
  g.zhat_c = h_rbe(site, pos_of(g.pr.xc));
  g.hp_c = h_jac(pos_of(g.pr.xc));
  for (std::size_t j = 0; j < 2; ++j) {
    g.zhat_m[j] = h_rbe(site, pos_of(g.pr.xm[j].x));
    g.hp_m[j] = h_jac(pos_of(g.pr.xm[j].x));
    g.p_m[j] = pv_block(g.pr.xm[j].p);
  }
  return g;
}

// The pair statistics of a detection z under one form, as TrackManager::pair_gate forms them.
PairGate pair_of(const GatePred& gp, GateForm form, const Vec<3>& z) {
  const Meas3 m{z, fgate_r()};
  PairGate g{};
  g.comb = gate_eval(gp.zhat_c, gp.hp_c, gp.pr.pc, m);
  REQUIRE(g.comb.status == num::Status::Ok);
  if (form != GateForm::COMBINED) {
    g.n_modes = 2;
    for (std::size_t j = 0; j < 2; ++j) {
      g.mode[j] = gate_eval(gp.zhat_m[j], gp.hp_m[j], gp.p_m[j], m);
      REQUIRE(g.mode[j].status == num::Status::Ok);
    }
  }
  select_gate(form, std::span<const double>(gp.pr.cbar.data(), 2), g);
  return g;
}

double sqrt_diag(const Mat<3, 3>& s, int i) { return std::sqrt(s.m[i][i]); }

Mat<3, 3> diag3(double a, double b, double c) {
  Mat<3, 3> m{};
  m.m[0][0] = a;
  m.m[1][1] = b;
  m.m[2][2] = c;
  return m;
}

bool same_bits(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// The n-th binary64 value above (n > 0) or below (n < 0) x.
double step_ulps(double x, int n) {
  for (int i = 0; i < n; ++i) x = std::nextafter(x, kInf);
  for (int i = 0; i > n; --i) x = std::nextafter(x, -kInf);
  return x;
}

// The interval-endpoint form of EQ-07-033, which does not preserve the gated pairs in binary64 (REQ-TRK-013): the
// track is dropped when [r_hat - w, r_hat + w] with the rounded w and the rounded end points misses [r_min, r_max].
// Kept here to show that the cases below separate it from the condition of the library.
bool endpoint_overlaps(double r_hat, double sp_rr, double max_r_rr, double gamma3, double r_min, double r_max) {
  const double w = tt::range_half_width(sp_rr, max_r_rr, gamma3);
  return !(r_hat + w < r_min || r_hat - w > r_max);
}
bool endpoint_candidate(GateForm form, const RangePred& comb, std::span<const RangePred> modes, double max_r_rr,
                        double gamma3, double r_min, double r_max) {
  if (form == GateForm::COMBINED || modes.size() < 2)
    return endpoint_overlaps(comb.r_hat, comb.sp_rr, max_r_rr, gamma3, r_min, r_max);
  if (form == GateForm::MODE_UNION) {
    for (const RangePred& q : modes)
      if (endpoint_overlaps(q.r_hat, q.sp_rr, max_r_rr, gamma3, r_min, r_max)) return true;
    return false;
  }
  double sp_max = modes[0].sp_rr;
  for (std::size_t j = 1; j < modes.size(); ++j) sp_max = std::max(sp_max, modes[j].sp_rr);
  return endpoint_overlaps(comb.r_hat, sp_max, max_r_rr, gamma3, r_min, r_max);
}

}  // namespace

TEST_CASE("TV-TRK-029, -030, -031 prediction, S and the EQ-07-033 intervals of F-GATE", "[tracker][TV-TRK-029][TST-TRK-011]") {
  const tt::FakeRadar radar;
  const GatePred gp = fgate_prediction(radar.geo().site);
  CHECK(tv_near(gp.pr.cbar[0], "0.9425381301894", 1e-9));
  CHECK(tv_near(gp.pr.cbar[1], "0.05746186981055", 1e-9));
  const char* zc[3] = {"29867.582839051", "0.52327784695867", "0.10061341590201"};
  const char* z1[3] = {"29867.54658528", "0.52327818850598", "0.10061317473616"};
  const char* z2[3] = {"29868.17750477", "0.52327224472715", "0.10061737162272"};
  for (int i = 0; i < 3; ++i) {
    CHECK(tv_near(gp.zhat_c.v[i], zc[i], 1e-9));
    CHECK(tv_near(gp.zhat_m[0].v[i], z1[i], 1e-9));
    CHECK(tv_near(gp.zhat_m[1].v[i], z2[i], 1e-9));
  }
  // S does not depend on z: the values of any detection.
  const PairGate g = pair_of(gp, GateForm::MODE_UNION, Vec<3>{{29867.3448, 0.5233618441, 0.1006474682}});
  const char* sc[3] = {"26.76116572", "2.639161557e-4", "2.65699306e-4"};
  const char* s1[3] = {"26.36046856", "2.120620125e-4", "2.195179589e-4"};
  const char* s2[3] = {"32.6332749", "6.888014978e-4", "6.61905387e-4"};
  for (int i = 0; i < 3; ++i) {
    CHECK(tv_near(sqrt_diag(g.comb.s, i), sc[i], 1e-9));
    CHECK(tv_near(sqrt_diag(g.mode[0].s, i), s1[i], 1e-9));
    CHECK(tv_near(sqrt_diag(g.mode[1].s, i), s2[i], 1e-9));
  }
  CHECK(tv_near(g.comb.ln_det, "-26.37214611127", 0.0, 1e-9));
  CHECK(tv_near(g.mode[0].ln_det, "-27.22168893802", 0.0, 1e-9));
  CHECK(tv_near(g.mode[1].ln_det, "-22.23123424444", 0.0, 1e-9));
  // EQ-07-033 at gamma_3 = 16, max R_rr = 675 m^2.
  // S^p_rr as the candidate condition reads it (range_pred), which is the element of the position-block product.
  const RangePred comb = range_pred(gp.zhat_c, gp.hp_c, gp.pr.pc);
  const std::array<RangePred, 2> modes{range_pred(gp.zhat_m[0], gp.hp_m[0], gp.p_m[0]),
                                       range_pred(gp.zhat_m[1], gp.hp_m[1], gp.p_m[1])};
  const double sp_c = comb.sp_rr;
  const double sp_1 = modes[0].sp_rr;
  const double sp_2 = modes[1].sp_rr;
  CHECK(same_bits(sp_c, project_pos_cov(gp.hp_c, pos3(gp.pr.pc)).m[0][0]));
  CHECK(same_bits(sp_1, project_pos_cov(gp.hp_m[0], pos3(gp.p_m[0])).m[0][0]));
  CHECK(same_bits(sp_2, project_pos_cov(gp.hp_m[1], pos3(gp.p_m[1])).m[0][0]));
  CHECK(same_bits(comb.r_hat, gp.zhat_c.v[0]));
  CHECK(tv_near(sp_c, "41.15999065422", 1e-9));
  CHECK(tv_near(sp_1, "19.87430255927", 1e-9));
  CHECK(tv_near(sp_2, "389.9306308248", 1e-9));
  const double w_c = tt::range_half_width(sp_c, 675.0, kGamma);
  const double w_1 = tt::range_half_width(sp_1, 675.0, kGamma);
  const double w_2 = tt::range_half_width(sp_2, 675.0, kGamma);
  const double w_cm = tt::range_half_width(std::max(sp_1, sp_2), 675.0, kGamma);
  CHECK(tv_near(w_c, "107.0446628771", 1e-9));
  CHECK(tv_near(w_1, "105.4418742291", 1e-9));
  CHECK(tv_near(w_2, "130.5330996077", 1e-9));
  CHECK(tv_near(w_cm, "130.5330996077", 1e-9));
  // The interval of each form against a dwell whose detections all lie at range r.
  const auto pass = [&](GateForm f, double r) { return form_range_candidate(f, comb, modes, 675.0, kGamma, r, r); };
  // Inside I_CT only (beyond I_c, I_CV and the COMMON-MAX interval centred at r_hat_c).
  const double r_ct = gp.zhat_m[1].v[0] + w_2 - 0.01;
  CHECK(r_ct > gp.zhat_c.v[0] + w_cm);
  CHECK(pass(GateForm::MODE_UNION, r_ct));
  CHECK(!pass(GateForm::COMBINED, r_ct));
  CHECK(!pass(GateForm::COMMON_MAX, r_ct));
  // Inside the COMMON-MAX interval and I_CT, beyond I_c.
  const double r_cm = gp.zhat_c.v[0] + w_cm - 0.01;
  CHECK(pass(GateForm::MODE_UNION, r_cm));
  CHECK(pass(GateForm::COMMON_MAX, r_cm));
  CHECK(!pass(GateForm::COMBINED, r_cm));
  // Inside I_c; and a track with one prediction uses I_c under every form.
  const double r_c = gp.zhat_c.v[0] + w_c - 0.01;
  for (const GateForm f : kForms) {
    CHECK(pass(f, r_c));
    CHECK(form_range_candidate(f, comb, std::span<const RangePred>{}, 675.0, kGamma, r_c, r_c));
    CHECK(!form_range_candidate(f, comb, std::span<const RangePred>{}, 675.0, kGamma, r_c + 0.02, r_c + 0.02));
  }
  // Outside every interval on the near side.
  const double r_lo = gp.zhat_m[0].v[0] - w_2 - 1.0;
  for (const GateForm f : kForms) CHECK(!pass(f, r_lo));
}

TEST_CASE("TV-TRK-029, -030, -031 statistics and decisions of the three forms", "[tracker][TV-TRK-029][TV-TRK-030][TV-TRK-031][TST-TRK-011]") {
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  const GatePred gp = fgate_prediction(site);
  struct Case {
    const char* name;
    double z[3];
    const char* d2c;
    const char* d2cv;
    const char* d2ct;
    const char* g_common;
    bool pass_combined;
    bool pass_mode;          // MODE-UNION and COMMON-MAX (deciding mode CT)
    const char* n_c;
    const char* nbar;
    const char* nu_c[3];
    const char* mu_after[2];  // "" for c (not associated)
  };
  const Case cases[4] = {
      {"a", {29867.3448, 0.5233618441, 0.1006474682}, "0.1178121144064", "0.1800907230703", "0.01963108265142",
       "0.01757039452269", true, true, "31899.68451196", "44812.30796065",
       {"-0.2380390508", "8.399714133e-5", "3.405229799e-5"}, {"0.9945812267", "0.005418773311"}},
      {"b", {29867.5623, 0.5244334040, 0.1006130815}, "19.17126790323", "29.67565154319", "2.842164643094",
       "2.81445721715", false, true, "2.324775567808", "59.2272532575",
       {"-0.02053905082", "1.155557041e-3", "-3.344020104e-7"}, {"0.0002962349699", "0.999703765"}},
      {"b6", {29867.5571, 0.5242683443, 0.1006130992}, "14.08557873765", "21.80124603069", "2.091668720504",
       "2.067847344799", true, true, "29.56135952861", "87.0706101245",
       {"-0.02573905082", "9.904973413e-4", "-3.167020104e-7"}, {"0.01033217517", "0.9896678248"}},
      {"c", {29872.7183, 0.5320274482, 0.1019415669}, "1124.181702891", "1738.891656131", "165.6008517212",
       "165.4240537466", false, false, "2.608638216729e-240", "2.690252724724e-34",
       {"5.135460949", "8.749601241e-3", "1.328150998e-3"}, {"", ""}},
  };
  for (const Case& k : cases) {
    INFO("detection " << k.name);
    const Vec<3> z{{k.z[0], k.z[1], k.z[2]}};
    const PairGate comb = pair_of(gp, GateForm::COMBINED, z);
    const PairGate uni = pair_of(gp, GateForm::MODE_UNION, z);
    const PairGate cmx = pair_of(gp, GateForm::COMMON_MAX, z);
    // d2_c is the same under every form (it is what the records keep).
    CHECK(tv_near(comb.comb.d2, k.d2c, 1e-9));
    CHECK(same_bits(uni.comb.d2, comb.comb.d2));
    CHECK(same_bits(cmx.comb.d2, comb.comb.d2));
    for (int i = 0; i < 3; ++i) CHECK(tv_near(comb.comb.nu.v[i], k.nu_c[i], 1e-9));
    CHECK(tv_near(uni.mode[0].d2, k.d2cv, 1e-9));
    CHECK(tv_near(uni.mode[1].d2, k.d2ct, 1e-9));
    // COMBINED: d2_g = d2_c bit for bit, no deciding mode (REQ-TRK-011).
    CHECK(same_bits(comb.d2_g, comb.comb.d2));
    CHECK(comb.mode_g == -1);
    CHECK((comb.d2_g <= kGamma) == k.pass_combined);
    // MODE-UNION: j_min = CT for all four; COMMON-MAX: j_max = CT (largest ln det S_j).
    CHECK(uni.mode_g == 1);
    CHECK(same_bits(uni.d2_g, uni.mode[1].d2));
    CHECK((uni.d2_g <= kGamma) == k.pass_mode);
    CHECK(cmx.mode_g == 1);
    CHECK(tv_near(cmx.d2_g, k.g_common, 1e-9));
    CHECK((cmx.d2_g <= kGamma) == k.pass_mode);
    // The densities of EQ-07-044: N(nu_c; 0, S_c) and N-bar = sum_j mu-_j N(nu_j; 0, S_j).
    CHECK(tv_near(gauss_density(comb.comb), k.n_c, 1e-9));
    CHECK(tv_near(uni.nbar, k.nbar, 1e-9));
    CHECK(same_bits(cmx.nbar, uni.nbar));
    CHECK(comb.nbar == 0.0);
    // The IMM update after the association is the same under every form (7.6, EQ-07-064 last bullet).
    if (k.mu_after[0][0] != '\0') {
      ImmState st = fgate_state();
      MeasEntry e{};
      e.comps = MeasComps::RBE;
      e.m = Meas3{z, fgate_r()};
      REQUIRE(imm_update(fgate_model(site), st, 1000000, e).status == num::Status::Ok);
      CHECK(tv_near(st.mu[0], k.mu_after[0], 0.0, 1e-9));
      CHECK(tv_near(st.mu[1], k.mu_after[1], 0.0, 1e-9));
    }
  }
  // b6 lies between the two thresholds: COMBINED passes it at 16 and rejects it at F^-1_{chi^2_3}(0.99).
  const PairGate b6 = pair_of(gp, GateForm::COMBINED, Vec<3>{{29867.5571, 0.5242683443, 0.1006130992}});
  CHECK(b6.d2_g <= 16.0);
  CHECK(!(b6.d2_g <= 11.344866730144372));
}

TEST_CASE("TV-TRK-032 decision rules of the forms: ties, the boundary and three modes", "[tracker][TV-TRK-032][TST-TRK-011]") {
  struct Mode {
    double zhat[3];
    Mat<3, 3> s;
  };
  struct Case {
    const char* name;
    double z[3];
    Mat<3, 3> s_c;
    int n;
    Mode m[3];
    const char* d2c;
    const char* d2j[3];
    const char* lndet[3];
    bool pass_combined;
    int union_mode;          // 0-based
    bool pass_union;
    const char* g_common;
    int common_mode;
    bool pass_common;
  };
  const double zc[3] = {50000.0, 0.2, 0.05};
  const Mat<3, 3> s30 = diag3(30.0 * 30.0, 1e-3 * 1e-3, 1e-3 * 1e-3);
  const Mat<3, 3> s40 = diag3(40.0 * 40.0, 2e-3 * 2e-3, 2e-3 * 2e-3);
  const Mat<3, 3> i3 = diag3(1.0, 1.0, 1.0);
  const char* ld12[3] = {"-20.8286263526", "-17.48067348546", ""};
  const char* ld0[3] = {"0", "0", ""};
  const double z5 = std::nextafter(50004.0, std::numeric_limits<double>::infinity());
  const Case cases[7] = {
      {"M1", {50010.0, 0.2, 0.05}, s30, 2, {{{50000.0, 0.2, 0.05}, s30}, {{50000.0, 0.2105, 0.05}, s40}, {}},
       "0.111111111111", {"0.111111111111", "27.625", ""}, {ld12[0], ld12[1], ""}, true, 0, true, "0.0625", 1, true},
      {"M2", {50020.0, 0.206, 0.05}, s30, 2, {{{50000.0, 0.2, 0.05}, s30}, {{50000.0, 0.203, 0.05}, s40}, {}},
       "36.4444444444", {"36.4444444444", "2.5", ""}, {ld12[0], ld12[1], ""}, false, 1, true, "9.25", 1, true},
      {"M3", {50000.0, 0.207, 0.05}, s30, 2, {{{50000.0, 0.2, 0.05}, s30}, {{50000.0, 0.198, 0.05}, s40}, {}},
       "49", {"49", "20.25", ""}, {ld12[0], ld12[1], ""}, false, 1, false, "12.25", 1, true},
      {"M4", {50004.0, 0.2, 0.05}, i3, 2, {{{50000.0, 0.2, 0.05}, i3}, {{50000.0, 0.2, 0.05}, i3}, {}},
       "16", {"16", "16", ""}, {ld0[0], ld0[1], ""}, true, 0, true, "16", 0, true},
      {"M5", {z5, 0.2, 0.05}, i3, 2, {{{50000.0, 0.2, 0.05}, i3}, {{50000.0, 0.2, 0.05}, i3}, {}},
       "16.0000000001", {"16.0000000001", "16.0000000001", ""}, {ld0[0], ld0[1], ""}, false, 0, false,
       "16.0000000001", 0, false},
      {"M6", {50003.0, 0.2, 0.05}, diag3(4.0, 1.0, 1.0), 2,
       {{{50000.0, 0.2, 0.05}, diag3(4.0, 1.0, 1.0)}, {{50009.0, 0.2, 0.05}, diag3(1.0, 4.0, 1.0)}, {}},
       "2.25", {"2.25", "36", ""}, {"1.38629436112", "1.38629436112", ""}, true, 0, true, "2.25", 0, true},
      {"M7", {50000.0, 0.2, 0.0562}, s30, 3,
       {{{50000.0, 0.2, 0.05}, s30},
        {{50000.0, 0.2, 0.05}, diag3(40.0 * 40.0, 3e-3 * 3e-3, 1e-3 * 1e-3)},
        {{50000.0, 0.2, 0.05}, diag3(35.0 * 35.0, 1.5e-3 * 1.5e-3, 2e-3 * 2e-3)}},
       "38.44", {"38.44", "38.44", "9.61"}, {"-20.8286263526", "-18.05603763036", "-18.32310041561"}, false, 2, true,
       "38.44", 1, false},
  };
  const double mu[3] = {0.5, 0.3, 0.2};   // no table value depends on mu (N-bar is not part of TV-TRK-032)
  for (const Case& k : cases) {
    INFO("case " << k.name);
    const Vec<3> z{{k.z[0], k.z[1], k.z[2]}};
    PairGate g[3]{};
    for (int f = 0; f < 3; ++f) {
      g[f].comb = gate_eval_s(z, Vec<3>{{zc[0], zc[1], zc[2]}}, k.s_c);
      REQUIRE(g[f].comb.status == num::Status::Ok);
      if (kForms[f] != GateForm::COMBINED) {
        g[f].n_modes = k.n;
        for (int j = 0; j < k.n; ++j) {
          const Mode& m = k.m[j];
          g[f].mode[static_cast<std::size_t>(j)] = gate_eval_s(z, Vec<3>{{m.zhat[0], m.zhat[1], m.zhat[2]}}, m.s);
          REQUIRE(g[f].mode[static_cast<std::size_t>(j)].status == num::Status::Ok);
        }
      }
      select_gate(kForms[f], std::span<const double>(mu, static_cast<std::size_t>(k.n)), g[f]);
    }
    const PairGate& comb = g[0];
    const PairGate& uni = g[1];
    const PairGate& cmx = g[2];
    CHECK(tv_near(comb.comb.d2, k.d2c, 1e-9));
    for (int j = 0; j < k.n; ++j) {
      CHECK(tv_near(uni.mode[static_cast<std::size_t>(j)].d2, k.d2j[j], 1e-9));
      CHECK(tv_near(uni.mode[static_cast<std::size_t>(j)].ln_det, k.lndet[j], 1e-9, 1e-9));
    }
    CHECK(same_bits(comb.d2_g, comb.comb.d2));
    CHECK(comb.mode_g == -1);
    CHECK((comb.d2_g <= kGamma) == k.pass_combined);
    CHECK(uni.mode_g == k.union_mode);
    CHECK(tv_near(uni.d2_g, k.d2j[k.union_mode], 1e-9));
    CHECK((uni.d2_g <= kGamma) == k.pass_union);
    CHECK(cmx.mode_g == k.common_mode);
    CHECK(tv_near(cmx.d2_g, k.g_common, 1e-9));
    CHECK((cmx.d2_g <= kGamma) == k.pass_common);
  }
  // M4 passes at the threshold of 16. M5 raises the range input by one binary64 step and fails.
  // test_basic.cpp checks the next binary64 value of the statistic itself.
  const Vec<3> z4{{50004.0, 0.2, 0.05}};
  const GateEval e4 = gate_eval_s(z4, Vec<3>{{zc[0], zc[1], zc[2]}}, i3);
  CHECK(e4.d2 == 16.0);
  const GateEval e5 = gate_eval_s(Vec<3>{{z5, 0.2, 0.05}}, Vec<3>{{zc[0], zc[1], zc[2]}}, i3);
  CHECK(e5.d2 > 16.0);
  CHECK(z5 == 50004.00000000001);   // the printed input is the binary64 value next above 50004
}

TEST_CASE("TV-TRK-033 assignment cost under a mode-conditioned gate", "[tracker][TV-TRK-033][TST-TRK-011]") {
  const Mat<3, 3> r = diag3(26.0 * 26.0, 1.5e-3 * 1.5e-3, 1.5e-3 * 1.5e-3);
  const Vec<3> z{{100010.0, 0.3036, 0.0505}};
  const auto plus_r = [&](double a, double b, double c) { return linalg::add(diag3(a, b, c), r); };
  Mat<3, 3> l_r{};
  REQUIRE(linalg::cholesky(r, l_r) == num::Status::Ok);
  // Track A: IMM with two modes; track B: one prediction.
  const double mu_a[2] = {0.96, 0.04};
  const auto track_a = [&](GateForm f) {
    PairGate g{};
    g.comb = gate_eval_s(z, Vec<3>{{100000.08, 0.30002, 0.050}}, plus_r(21.0 * 21.0, 1.2e-3 * 1.2e-3, 1.1e-3 * 1.1e-3));
    if (f != GateForm::COMBINED) {
      g.n_modes = 2;
      g.mode[0] = gate_eval_s(z, Vec<3>{{100000.0, 0.300, 0.050}}, plus_r(20.0 * 20.0, 1e-3 * 1e-3, 1e-3 * 1e-3));
      g.mode[1] = gate_eval_s(z, Vec<3>{{100002.0, 0.3005, 0.050}}, plus_r(60.0 * 60.0, 4e-3 * 4e-3, 4e-3 * 4e-3));
    }
    select_gate(f, std::span<const double>(mu_a, 2), g);
    return g;
  };
  const auto track_b = [&](GateForm f) {
    PairGate g{};
    g.comb = gate_eval_s(z, Vec<3>{{100060.0, 0.305, 0.050}}, plus_r(300.0 * 300.0, 10e-3 * 10e-3, 10e-3 * 10e-3));
    select_gate(f, std::span<const double>{}, g);
    return g;
  };
  const PairGate a = track_a(GateForm::MODE_UNION);
  const PairGate b = track_b(GateForm::MODE_UNION);
  CHECK(tv_near(a.comb.d2, "3.63363230422", 1e-9));
  CHECK(tv_near(a.mode[0].d2, "4.157552187589", 1e-9));
  CHECK(tv_near(a.mode[1].d2, "0.5552412317234", 1e-9));
  CHECK(tv_near(logdet_ratio(a.mode[0].l, l_r), "1.200262224929", 1e-9));
  CHECK(tv_near(logdet_ratio(a.mode[1].l, l_r), "6.031049923726", 1e-9));
  CHECK(tv_near(logdet_ratio(a.comb.l, l_r), "1.427243337716", 1e-9));
  CHECK(tv_near(b.comb.d2, "0.04918438318391", 1e-9));
  CHECK(tv_near(logdet_ratio(b.comb.l, l_r), "12.53183607386", 1e-9));
  CHECK(b.mode_g == -1);   // one prediction: d2_g = d2_c under every form
  CHECK(same_bits(b.d2_g, b.comb.d2));
  struct Row {
    GateForm form;
    AssocCost cost;
    const char* d2g_a;
    const char* ell_a;   // "" for MAHAL
    const char* c0;
    int track;           // 0 = A, 1 = B
    const char* total;
  };
  const Row rows[4] = {
      {GateForm::COMBINED, AssocCost::MAHAL, "3.6336323042", "", "8", 1, "8.04918438318"},
      {GateForm::COMBINED, AssocCost::MAHAL_LOGDET, "3.6336323042", "1.4272433377", "14.2659180369", 0, "19.3267936789"},
      {GateForm::MODE_UNION, AssocCost::MAHAL, "0.55524123172", "", "8", 1, "8.04918438318"},
      {GateForm::MODE_UNION, AssocCost::MAHAL_LOGDET, "0.55524123172", "6.0310499237", "14.2659180369", 0,
       "20.8522091924"},
  };
  for (const Row& w : rows) {
    INFO("form " << static_cast<int>(w.form) << " cost " << static_cast<int>(w.cost));
    const PairGate ga = track_a(w.form);
    const PairGate gb = track_b(w.form);
    GateMatrix gm{};
    gm.n_t = 2;
    gm.n_d = 1;
    gm.d2 = {ga.d2_g, gb.d2_g};
    gm.logdet = {logdet_ratio(ga.l_g, l_r), logdet_ratio(gb.l_g, l_r)};
    CHECK(tv_near(ga.d2_g, w.d2g_a, 1e-9));
    CHECK(tv_near(gb.d2_g, "0.049184383184", 1e-9));
    if (w.ell_a[0] != '\0') {
      CHECK(tv_near(gm.logdet[0], w.ell_a, 1e-9));
      CHECK(tv_near(gm.logdet[1], "12.531836074", 1e-9));
    }
    GnnWork work;
    GnnResult res{};
    gnn_assign(gm, kGamma, w.cost, 0.5, work, res);
    REQUIRE(res.status == num::Status::Ok);
    REQUIRE(res.pairs.size() == 1);
    CHECK(res.pairs[0].track == w.track);
    CHECK(res.pairs[0].det == 0);
    CHECK(tv_near(res.c0, w.c0, 1e-9));
    CHECK(tv_near(res.total_cost, w.total, 1e-9));
  }
  // MODE-UNION: the deciding mode of A is 2 (index 1), so the cost is d2_2 and the log term is that of S_2.
  CHECK(a.mode_g == 1);
  CHECK(same_bits(logdet_ratio(a.l_g, l_r), logdet_ratio(a.mode[1].l, l_r)));
}

TEST_CASE("Random cases of the reference implementation on F-GATE (TST-TRK-011)", "[tracker][TV-TRK-029][gate-ref][TST-TRK-011]") {
  const tt::FakeRadar radar;
  const GatePred gp = fgate_prediction(radar.geo().site);
  int n_union_pass = 0;
  for (const tvgate::Row& k : tvgate::kRows) {
    const Vec<3> z{{k.z[0], k.z[1], k.z[2]}};
    INFO("z = " << k.z[0] << " " << k.z[1] << " " << k.z[2]);
    const PairGate uni = pair_of(gp, GateForm::MODE_UNION, z);
    const PairGate cmx = pair_of(gp, GateForm::COMMON_MAX, z);
    const PairGate comb = pair_of(gp, GateForm::COMBINED, z);
    CHECK(tt::rel(comb.d2_g, k.d2_c) <= 1e-9);
    CHECK(tt::rel(uni.mode[0].d2, k.d2_cv) <= 1e-9);
    CHECK(tt::rel(uni.mode[1].d2, k.d2_ct) <= 1e-9);
    CHECK(std::fabs(uni.mode[0].ln_det - k.lndet_cv) <= 1e-9);
    CHECK(std::fabs(uni.mode[1].ln_det - k.lndet_ct) <= 1e-9);
    CHECK(uni.mode_g == k.j_union);
    CHECK(tt::rel(uni.d2_g, k.g_union) <= 1e-9);
    CHECK((uni.d2_g <= kGamma) == (k.g_union <= kGamma));
    CHECK(tt::rel(cmx.d2_g, k.g_common) <= 1e-9);
    CHECK((cmx.d2_g <= kGamma) == (k.g_common <= kGamma));
    CHECK((comb.d2_g <= kGamma) == (k.d2_c <= kGamma));
    CHECK(tt::rel(uni.nbar, k.nbar) <= 1e-9);
    n_union_pass += uni.d2_g <= kGamma ? 1 : 0;
  }
  CHECK(n_union_pass == 142);   // of 200 (40 pass the combined gate)
}

TEST_CASE("select_gate under COMBINED reads no mode value", "[tracker][MDL-TRK-GATE-v1]") {
  const tt::FakeRadar radar;
  const GatePred gp = fgate_prediction(radar.geo().site);
  const Vec<3> z{{29867.5623, 0.5244334040, 0.1006130815}};   // detection b of TV-TRK-030
  PairGate g = pair_of(gp, GateForm::MODE_UNION, z);          // mode values present
  select_gate(GateForm::COMBINED, std::span<const double>(gp.pr.cbar.data(), 2), g);
  CHECK(same_bits(g.d2_g, g.comb.d2));
  CHECK(g.mode_g == -1);
  CHECK(same_bits(g.ln_det_g, g.comb.ln_det));
  CHECK(g.nbar == 0.0);
  CHECK(!(g.d2_g <= kGamma));   // b is outside the combined gate (19.17)
}

// ---------------------------------------------------------------------------------------------------------------
// REQ-TRK-013: the candidate condition (range_rejects, form_range_candidate) removes no pair that the gate accepts.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("REQ-TRK-013 range_rejects repeats the gate's range term on the nearest range and the largest variance",
          "[tracker][TST-TRK-013][MDL-TRK-GATE-v1]") {
  // range_term by hand: r_hat = 100, s_rr = 4 (l = 2). r = 108: y = 4, t = 16. r = 108 + 2^-46 (the next value):
  // nu = 8 + 2^-46, y = 4 + 2^-47, y y = 16 + 2^-44 + 2^-94, rounded 16 + 2^-44.
  CHECK(range_term(108.0, 100.0, 4.0) == 16.0);
  CHECK(range_term(std::nextafter(108.0, kInf), 100.0, 4.0) == 16.0 + 0x1p-44);
  CHECK(range_term(92.0, 100.0, 4.0) == 16.0);
  // A statistic equal to gamma_3 passes the gate, so the range term must exceed it to reject.
  CHECK(!range_rejects(100.0, 3.0, 1.0, 16.0, 108.0, 120.0));
  CHECK(range_rejects(100.0, 3.0, 1.0, 16.0, std::nextafter(108.0, kInf), 120.0));
  CHECK(!range_rejects(100.0, 3.0, 1.0, 16.0, 80.0, 92.0));
  CHECK(range_rejects(100.0, 3.0, 1.0, 16.0, 80.0, std::nextafter(92.0, -kInf)));
  // The nearest end decides: [80, 90] gives nu = -10, t = 25; [80, 93] gives nu = -7, t = 12.25.
  CHECK(range_rejects(100.0, 3.0, 1.0, 16.0, 80.0, 90.0));
  CHECK(!range_rejects(100.0, 3.0, 1.0, 16.0, 80.0, 93.0));
  // r_hat inside the span of the detections: nothing is proved.
  CHECK(!range_rejects(100.0, 3.0, 1.0, 16.0, 60.0, 140.0));
  CHECK(!range_rejects(100.0, 3.0, 1.0, 16.0, 100.0, 1e6));
  CHECK(!range_rejects(100.0, 3.0, 1.0, 16.0, -1e6, 100.0));
  // The largest R_rr of the dwell: with R_rr = 13 (s = 16, l = 4) the range 116 gives y = 4, t = 16 and stays; with
  // R_rr = 1 (l = 2) it gives y = 8 and goes.
  CHECK(!range_rejects(100.0, 3.0, 13.0, 16.0, 116.0, 120.0));
  CHECK(range_rejects(100.0, 3.0, 1.0, 16.0, 116.0, 120.0));
  // Values that are not finite or a variance that is not positive prove nothing: the track stays and the gate itself
  // reports the failure.
  CHECK(!range_rejects(100.0, kNaN, 1.0, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(100.0, 3.0, kNaN, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(100.0, 3.0, kInf, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(kNaN, 3.0, 1.0, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(kInf, 3.0, 1.0, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(-kInf, 3.0, 1.0, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(100.0, 0.0, 0.0, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(100.0, -3.0, 1.0, 16.0, 500.0, 600.0));
  CHECK(!range_rejects(100.0, 3.0, 1.0, 16.0, kNaN, 600.0));
  CHECK(!range_rejects(100.0, 3.0, 1.0, kNaN, 500.0, 600.0));
  // The prediction and the variance of each form (R_rr = 1, gamma_3 = 16, one detection at 124).
  //   modes (100, 3) and (130, 3): CV term (24 / 2)^2 = 144, CT term (-6 / 2)^2 = 9: MODE-UNION keeps the track.
  //   COMBINED (centre 100, S^p = 3): 144, rejected. COMMON-MAX (centre 100, max S^p = 3): 144, rejected.
  const RangePred comb{100.0, 3.0};
  const std::array<RangePred, 2> apart{RangePred{100.0, 3.0}, RangePred{130.0, 3.0}};
  CHECK(form_range_candidate(GateForm::MODE_UNION, comb, apart, 1.0, 16.0, 124.0, 124.0));
  CHECK(!form_range_candidate(GateForm::COMBINED, comb, std::span<const RangePred>{}, 1.0, 16.0, 124.0, 124.0));
  CHECK(!form_range_candidate(GateForm::COMMON_MAX, comb, apart, 1.0, 16.0, 124.0, 124.0));
  //   modes (100, 3) and (100, 143): the wide mode has s = 144, l = 12, term (24 / 12)^2 = 4: MODE-UNION and
  //   COMMON-MAX (max S^p = 143) keep the track, COMBINED (S^p_c = 3) does not; the mode order does not matter.
  const std::array<RangePred, 2> wide{RangePred{100.0, 3.0}, RangePred{100.0, 143.0}};
  const std::array<RangePred, 2> wide_first{RangePred{100.0, 143.0}, RangePred{100.0, 3.0}};
  CHECK(form_range_candidate(GateForm::MODE_UNION, comb, wide, 1.0, 16.0, 124.0, 124.0));
  CHECK(form_range_candidate(GateForm::COMMON_MAX, comb, wide, 1.0, 16.0, 124.0, 124.0));
  CHECK(form_range_candidate(GateForm::COMMON_MAX, comb, wide_first, 1.0, 16.0, 124.0, 124.0));
  CHECK(!form_range_candidate(GateForm::COMBINED, comb, std::span<const RangePred>{}, 1.0, 16.0, 124.0, 124.0));
  // A track with one prediction uses the combined prediction under every form.
  const std::array<RangePred, 1> one{RangePred{130.0, 3.0}};
  for (const GateForm f : kForms) CHECK(!form_range_candidate(f, comb, one, 1.0, 16.0, 124.0, 124.0));
}

TEST_CASE("REQ-TRK-013 two boundary pairs that the gate accepts stay candidates under every form",
          "[tracker][TST-TRK-013][MDL-TRK-GATE-v1]") {
  // S diagonal and no angular innovation, so the gate statistic is the range term alone. In binary64, by hand:
  //  (1) gamma_3 = 16, r_hat = 50000, S_rr = 2^26 (S^p_rr = 2^26 - 64, R_rr = 64), r = 17232 - 2^-38, the value next
  //      below 17232. r - r_hat = -(32768 + 2^-38) lies half way between -32768 and -(32768 + 2^-37) and rounds to
  //      the even neighbour -32768. sqrt(2^26) = 8192, y = -4, d2 = 16 = gamma_3: the pair passes. The interval of
  //      EQ-07-033 has w = sqrt(16 * 2^26) = 32768 and r_hat - w = 17232 > r, all exact: comparing the end point
  //      with r drops the track.
  //  (2) gamma_3 = 6.25, r_hat = 128, S_rr = 802 (S^p_rr = 801, R_rr = 1), r = 0x1.c99b9ff7ab8a7p+5
  //      (57.20098870746852). nu = fl(r - 128) = -0x1.1b3230042a3acp+6, l = fl(sqrt(802)) = 0x1.c51d19a043914p+4,
  //      y = fl(nu / l) = -0x1.3ffffffffffffp+1, d2 = fl(y y) = 0x1.8fffffffffffep+2 (6.249999999999998) < 6.25: the
  //      pair passes. w = fl(sqrt(6.25 * 802)) = 70.79901129253147 and fl(128 - w) = 0x1.c99b9ff7ab8a8p+5, the value
  //      next above r: the end point comparison drops the track.
  // With f_c = 1 in (1) and the default f_c = 0.5 in (2) the pair costs less than leaving both unassigned.
  struct Case {
    double gamma;
    double fc;
    double r_hat;
    double sp_rr;
    double r_rr;
    double r;
    double nu;
    double d2;
  };
  const Case cases[2] = {
      {16.0, 1.0, 50000.0, 0x1p+26 - 64.0, 64.0, std::nextafter(17232.0, -kInf), -32768.0, 16.0},
      {6.25, 0.5, 128.0, 801.0, 1.0, 0x1.c99b9ff7ab8a7p+5, -0x1.1b3230042a3acp+6, 0x1.8fffffffffffep+2},
  };
  CHECK(cases[0].r == 17232.0 - 0x1p-38);
  CHECK(cases[1].r == 57.20098870746852);
  const double mu[2] = {0.5, 0.5};
  for (const Case& k : cases) {
    INFO("gamma " << k.gamma << " r_hat " << k.r_hat);
    const Vec<3> zhat{{k.r_hat, 0.2, 0.05}};
    const Vec<3> z{{k.r, 0.2, 0.05}};
    const Mat<3, 3> s = linalg::add(diag3(k.sp_rr, 1e-6, 1e-6), diag3(k.r_rr, 1e-6, 1e-6));
    const RangePred rp{k.r_hat, k.sp_rr};
    const std::array<RangePred, 2> modes{rp, rp};
    for (const GateForm f : kForms) {
      INFO("form " << static_cast<int>(f));
      PairGate g{};
      g.comb = gate_eval_s(z, zhat, s);
      REQUIRE(g.comb.status == num::Status::Ok);
      CHECK(g.comb.nu.v[0] == k.nu);
      if (f != GateForm::COMBINED) {
        g.n_modes = 2;
        g.mode[0] = gate_eval_s(z, zhat, s);
        g.mode[1] = gate_eval_s(z, zhat, s);
      }
      select_gate(f, std::span<const double>(mu, 2), g);
      CHECK(same_bits(g.d2_g, k.d2));
      CHECK(g.d2_g <= k.gamma);
      const std::span<const RangePred> ms =
          f == GateForm::COMBINED ? std::span<const RangePred>{} : std::span<const RangePred>(modes);
      CHECK(form_range_candidate(f, rp, ms, k.r_rr, k.gamma, k.r, k.r));
      CHECK(!endpoint_candidate(f, rp, ms, k.r_rr, k.gamma, k.r, k.r));
      CHECK(same_bits(range_term(k.r, k.r_hat, k.sp_rr + k.r_rr), k.d2));
      GateMatrix gm{};
      gm.n_t = 1;
      gm.n_d = 1;
      gm.d2 = {g.d2_g};
      gm.logdet = {0.0};
      GnnWork work;
      GnnResult res{};
      gnn_assign(gm, k.gamma, AssocCost::MAHAL, k.fc, work, res);
      REQUIRE(res.status == num::Status::Ok);
      REQUIRE(res.pairs.size() == 1);
      CHECK(res.pairs[0].track == 0);
      CHECK(res.pairs[0].det == 0);
    }
  }
}

TEST_CASE("REQ-TRK-013 reduced and exhaustive gating give the same gate sets on random dwells",
          "[tracker][TST-TRK-013][MDL-TRK-GATE-v1]") {
  // Dwells of one track (a combined prediction and 0, 2 or 3 mode predictions) and 1 to 4 detections, each with its own
  // R. Every detection is put at the range extreme of a gate ellipse, nu = (nu_r / S_rr) S e_r with
  // |nu_r| = sqrt(gamma_3 S_rr) (1 + eps): there nu^T S^-1 nu = nu_r^2 / S_rr, so the statistic sits at the threshold
  // up to eps. eps is 0 with the range moved by up to 8 binary64 steps, or 1e-15 .. 1e-9, or 1e-9 .. 3e-2, or (one
  // detection in ten) up to 2. The ellipse is that of the combined prediction, of a mode, or the COMMON-MAX one
  // (combined centre, covariance of the mode with the largest S^p_rr). Five kinds of prediction: realistic twice
  // (range 20 - 95 km, sigma 1 - 300 m), wide (sigma 2 - 30 km, so that detection and prediction lie in different
  // binades), on the north axis with integer variances (S diagonal: statistic = range term), and at a range near
  // 2^15 or 2^16 m.
  // Exhaustive gate set of a form: the pairs with d2_g <= gamma_3 (gate_eval and select_gate as the manager calls
  // them). Reduced: the same pairs if form_range_candidate keeps the track, none otherwise. They must be equal.
  // Also checked on every pair: the two inequalities of the derivation in gate.cpp.
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  rng::Stream s(rng::derive_key(13, 0, rng::Purpose::Test, 7013, 0));
  struct Pred {
    Vec<3> zhat;
    Mat<3, 3> hp;
    Mat<6, 6> pc;
    RangePred rp;
  };
  const auto log_uniform = [&](double lo, double hi) { return lo * std::exp(s.uniform01() * std::log(hi / lo)); };
  const auto finish = [&](const Vec<3>& p, const Mat<3, 3>& p_pos) {
    Pred q{};
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b) q.pc.m[a][b] = p_pos.m[a][b];
    for (int a = 3; a < 6; ++a) q.pc.m[a][a] = 1.0;
    q.zhat = h_rbe(site, p);
    q.hp = h_jac(p);
    q.rp = range_pred(q.zhat, q.hp, q.pc);
    return q;
  };
  // A symmetric positive definite position covariance L L^T with standard deviations of the order [lo, hi].
  const auto random_cov = [&](double lo, double hi) {
    Mat<3, 3> l{};
    for (int a = 0; a < 3; ++a) {
      l.m[a][a] = log_uniform(lo, hi);
      for (int b = 0; b < a; ++b) l.m[a][b] = s.uniform(-0.6, 0.6) * l.m[b][b];
    }
    Mat<3, 3> p{};
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b) {
        double acc = 0.0;
        for (int k = 0; k < 3; ++k) acc = acc + l.m[a][k] * l.m[b][k];
        p.m[a][b] = acc;
      }
    return p;
  };
  constexpr int kDwells = 60000;
  const double gammas[4] = {16.0, 16.0, 6.25, 21.11};
  long long n_pairs[3] = {0, 0, 0};
  long long n_pass[3] = {0, 0, 0};
  long long n_rows_rejected[3] = {0, 0, 0};
  long long n_rejected_tight[3] = {0, 0, 0};    // rejected rows whose smallest statistic is within 1e-9 of gamma_3
  long long n_within_ulps[3] = {0, 0, 0};       // pairs with |d2_g / gamma_3 - 1| <= 1e-14
  long long n_within_ppb[3] = {0, 0, 0};        // ... <= 1e-9
  long long n_within_percent[3] = {0, 0, 0};    // ... <= 3e-2
  long long n_endpoint_loses[3] = {0, 0, 0};    // rows with a gated pair that the end point comparison drops
  long long n_endpoint_kind[5] = {0, 0, 0, 0, 0};   // the same by kind of prediction, the three forms together
  long long n_lost = 0;                         // rows with a gated pair that form_range_candidate drops
  long long n_bound_a = 0;                      // statistic below the range term of its own pair
  long long n_bound_b = 0;                      // range term of a pair below that of the nearest range, largest R_rr
  long long n_failed = 0;                       // a gate statistic that failed (none: every S is positive definite)
  long long n_multi_r = 0;                      // dwells with two or more different R_rr
  for (int dwell = 0; dwell < kDwells; ++dwell) {
    const int kind = dwell % 5;
    const double gamma = gammas[(dwell / 5) % 4];
    const std::int64_t mode_pick = s.uniform_int(0, 9);
    const int n_modes = mode_pick == 0 ? 0 : (mode_pick <= 6 ? 2 : 3);
    // Predictions: index 0 = combined, 1 .. n_modes = modes.
    std::array<Pred, 4> pred{};
    if (kind == 3) {
      const double north = static_cast<double>(s.uniform_int(64, 100000));
      for (int q = 0; q <= n_modes; ++q) {
        const double off = static_cast<double>(s.uniform_int(-8, 8));
        const double var_n = static_cast<double>(s.uniform_int(1, std::int64_t{1} << 27));
        const double var_e = static_cast<double>(s.uniform_int(1, 1000000));
        const double var_u = static_cast<double>(s.uniform_int(1, 1000000));
        pred[static_cast<std::size_t>(q)] = finish(Vec<3>{{0.0, north + off, 0.0}}, diag3(var_e, var_n, var_u));
      }
    } else {
      double e = s.uniform(-30000.0, 30000.0);
      double n = s.uniform(20000.0, 90000.0);
      double u = s.uniform(1000.0, 10000.0);
      if (kind == 4) {   // a range near 2^15 or 2^16 m
        const double binade = s.bernoulli(0.5) ? 32768.0 : 65536.0;
        const double want = binade + s.uniform(-400.0, 400.0);
        const double scale = want / std::sqrt(e * e + n * n + u * u);
        e = e * scale;
        n = n * scale;
        u = u * scale;
      }
      const double lo = kind == 2 ? 2000.0 : 1.0;
      const double hi = kind == 2 ? 30000.0 : 300.0;
      for (int q = 0; q <= n_modes; ++q) {
        const double de = s.uniform(-30.0, 30.0);
        const double dn = s.uniform(-30.0, 30.0);
        const double du = s.uniform(-30.0, 30.0);
        pred[static_cast<std::size_t>(q)] = finish(Vec<3>{{e + de, n + dn, u + du}}, random_cov(lo, hi));
      }
    }
    int j_wide = 1;   // the mode with the largest S^p_rr
    for (int q = 2; q <= n_modes; ++q)
      if (pred[static_cast<std::size_t>(q)].rp.sp_rr > pred[static_cast<std::size_t>(j_wide)].rp.sp_rr) j_wide = q;
    std::array<double, 3> mu{0.0, 0.0, 0.0};
    {
      double sum = 0.0;
      for (int j = 0; j < n_modes; ++j) {
        mu[static_cast<std::size_t>(j)] = s.uniform(0.05, 1.0);
        sum = sum + mu[static_cast<std::size_t>(j)];
      }
      for (int j = 0; j < n_modes; ++j) mu[static_cast<std::size_t>(j)] = mu[static_cast<std::size_t>(j)] / sum;
    }
    // Detections.
    const int n_det = s.bernoulli(0.4) ? 1 : static_cast<int>(s.uniform_int(2, 4));
    const bool one_side = s.bernoulli(0.75);
    const double dwell_side = s.bernoulli(0.5) ? 1.0 : -1.0;
    std::vector<Meas3> meas;
    for (int i = 0; i < n_det; ++i) {
      Meas3 m{};
      const double sigma_r = kind == 3 ? static_cast<double>(s.uniform_int(1, 64)) : log_uniform(1.0, 300.0);
      const double sigma_b = log_uniform(2e-4, 5e-3);
      const double sigma_e = log_uniform(2e-4, 5e-3);
      const double rho = kind == 3 ? 0.0 : s.uniform(-0.3, 0.3);
      m.r = meas_cov(sigma_r, sigma_b, sigma_e, rho);
      // The ellipse: centre and covariance.
      const std::int64_t target = s.uniform_int(0, n_modes == 0 ? 0 : n_modes + 1);
      const Pred& centre = pred[static_cast<std::size_t>(target > n_modes ? 0 : target)];
      const Pred& shape = pred[static_cast<std::size_t>(target > n_modes ? j_wide : target)];
      const Mat<3, 3> sm = linalg::add(predicted_meas_cov(shape.hp, shape.pc), m.r);
      const double side = one_side ? dwell_side : (s.bernoulli(0.5) ? 1.0 : -1.0);
      const double pick = s.uniform01();
      double eps = 0.0;
      int steps = 0;
      if (pick < 0.4) {
        steps = static_cast<int>(s.uniform_int(-8, 8));
      } else if (pick < 0.7) {
        const double sign = s.bernoulli(0.5) ? 1.0 : -1.0;
        eps = sign * log_uniform(1e-15, 1e-9);
      } else if (pick < 0.9) {
        const double sign = s.bernoulli(0.5) ? 1.0 : -1.0;
        eps = sign * log_uniform(1e-9, 3e-2);
      } else {
        eps = s.uniform(-0.9, 2.0);
      }
      const double nu_r = side * std::sqrt(gamma * sm.m[0][0]) * (1.0 + eps);
      const double k = nu_r / sm.m[0][0];
      m.z.v[0] = step_ulps(centre.zhat.v[0] + nu_r, steps);
      m.z.v[1] = centre.zhat.v[1] + k * sm.m[1][0];
      m.z.v[2] = centre.zhat.v[2] + k * sm.m[2][0];
      if (m.z.v[0] > 1.0) meas.push_back(m);
    }
    if (meas.empty()) continue;
    // What the manager takes from the dwell (gnn_assign_dwell).
    double r_min = meas.front().z.v[0];
    double r_max = r_min;
    double rr_max = 0.0;
    double rr_min = meas.front().r.m[0][0];
    for (const Meas3& m : meas) {
      r_min = std::min(r_min, m.z.v[0]);
      r_max = std::max(r_max, m.z.v[0]);
      rr_max = std::max(rr_max, m.r.m[0][0]);
      rr_min = std::min(rr_min, m.r.m[0][0]);
    }
    if (rr_min != rr_max) ++n_multi_r;
    // The statistics of every pair, once: combined and every mode.
    struct PairEval {
      GateEval comb;
      std::array<GateEval, 3> mode;
    };
    std::vector<PairEval> ev(meas.size());
    bool failed = false;
    for (std::size_t i = 0; i < meas.size(); ++i) {
      ev[i].comb = gate_eval(pred[0].zhat, pred[0].hp, pred[0].pc, meas[i]);
      failed = failed || ev[i].comb.status != num::Status::Ok;
      for (int j = 0; j < n_modes; ++j) {
        const Pred& q = pred[static_cast<std::size_t>(j + 1)];
        ev[i].mode[static_cast<std::size_t>(j)] = gate_eval(q.zhat, q.hp, q.pc, meas[i]);
        failed = failed || ev[i].mode[static_cast<std::size_t>(j)].status != num::Status::Ok;
      }
    }
    if (failed) {
      ++n_failed;
      continue;
    }
    // (a) and (b) of the derivation for every prediction and pair.
    for (int q = 0; q <= n_modes; ++q) {
      const RangePred& rp = pred[static_cast<std::size_t>(q)].rp;
      const bool above = r_min > rp.r_hat;
      const bool below = r_max < rp.r_hat;
      const double t_near = range_term(above ? r_min : r_max, rp.r_hat, rp.sp_rr + rr_max);
      for (std::size_t i = 0; i < meas.size(); ++i) {
        const GateEval& e = q == 0 ? ev[i].comb : ev[i].mode[static_cast<std::size_t>(q - 1)];
        const double t_own = range_term(meas[i].z.v[0], rp.r_hat, rp.sp_rr + meas[i].r.m[0][0]);
        if (!same_bits(e.s.m[0][0], rp.sp_rr + meas[i].r.m[0][0])) ++n_bound_a;
        if (!(e.d2 >= t_own)) ++n_bound_a;
        if ((above || below) && !(t_own >= t_near)) ++n_bound_b;
      }
    }
    std::array<RangePred, 3> mode_rp{};
    for (int j = 0; j < n_modes; ++j) mode_rp[static_cast<std::size_t>(j)] = pred[static_cast<std::size_t>(j + 1)].rp;
    for (int f = 0; f < 3; ++f) {
      const GateForm form = kForms[f];
      // The manager gives the mode predictions only under a mode form (gate_row).
      const int nm = form == GateForm::COMBINED ? 0 : n_modes;
      bool any_pass = false;
      double closest = kInf;
      for (std::size_t i = 0; i < meas.size(); ++i) {
        PairGate g{};
        g.comb = ev[i].comb;
        g.n_modes = nm;
        for (int j = 0; j < nm; ++j) g.mode[static_cast<std::size_t>(j)] = ev[i].mode[static_cast<std::size_t>(j)];
        select_gate(form, std::span<const double>(mu.data(), static_cast<std::size_t>(nm)), g);
        const bool pass = g.d2_g <= gamma;
        any_pass = any_pass || pass;
        const double dist = std::fabs(g.d2_g / gamma - 1.0);
        closest = std::min(closest, dist);
        ++n_pairs[f];
        n_pass[f] += pass ? 1 : 0;
        n_within_ulps[f] += dist <= 1e-14 ? 1 : 0;
        n_within_ppb[f] += dist <= 1e-9 ? 1 : 0;
        n_within_percent[f] += dist <= 3e-2 ? 1 : 0;
      }
      const std::span<const RangePred> ms(mode_rp.data(), static_cast<std::size_t>(nm));
      const bool candidate = form_range_candidate(form, pred[0].rp, ms, rr_max, gamma, r_min, r_max);
      if (!candidate) {
        ++n_rows_rejected[f];
        n_rejected_tight[f] += closest <= 1e-9 ? 1 : 0;
        if (any_pass) ++n_lost;
      }
      if (any_pass && !endpoint_candidate(form, pred[0].rp, ms, rr_max, gamma, r_min, r_max)) {
        ++n_endpoint_loses[f];
        ++n_endpoint_kind[kind];
      }
    }
  }
  for (int f = 0; f < 3; ++f) {
    INFO("form " << static_cast<int>(kForms[f]) << ": pairs " << n_pairs[f] << " pass " << n_pass[f]
                 << " rows rejected " << n_rows_rejected[f] << " tight " << n_rejected_tight[f] << " within 1e-14 "
                 << n_within_ulps[f]
                 << " 1e-9 " << n_within_ppb[f] << " 3e-2 " << n_within_percent[f] << " end point loses "
                 << n_endpoint_loses[f]);
    // The set is large and close enough to the threshold (counts of this seed, with a margin).
    CHECK(n_pairs[f] >= 100000);
    CHECK(n_pass[f] >= 30000);
    CHECK(n_rows_rejected[f] >= 5000);
    CHECK(n_rejected_tight[f] >= 1500);
    CHECK(n_within_ulps[f] >= 4000);
    CHECK(n_within_ppb[f] >= 15000);
    CHECK(n_within_percent[f] >= 30000);
    // The end point comparison loses gated pairs on this set, so a return to it fails n_lost below.
    CHECK(n_endpoint_loses[f] >= 5);
  }
  INFO("dwells with several R_rr " << n_multi_r << "; end point losses by kind: realistic " << n_endpoint_kind[0]
                                   << " and " << n_endpoint_kind[1] << ", wide " << n_endpoint_kind[2] << ", axis "
                                   << n_endpoint_kind[3] << ", binade " << n_endpoint_kind[4]);
  CHECK(n_multi_r >= 20000);
  CHECK(n_failed == 0);
  CHECK(n_bound_a == 0);
  CHECK(n_bound_b == 0);
  CHECK(n_lost == 0);
}

TEST_CASE("REQ-TRK-013 a track without a gated pair does not change the pairs of the other tracks",
          "[tracker][TST-TRK-013]") {
  // The candidate condition removes tracks none of whose pairs is gated. In the padded matrix of EQ-07-034 such a
  // track has C_big in every detection column and c_0 in its own non-assignment column. N10 stars that cell in its
  // first pass; the row has no other zero, so it is never covered, its column never uncovered, and the scan of the
  // other rows meets the same zeros in the same order as without it. Neither c_0 nor L_max reads a pair outside the
  // gate. Checked here on random gate matrices with ties (integer statistics and log terms), with one to three such
  // tracks put at random TrackId positions, under both costs.
  rng::Stream s(rng::derive_key(13, 0, rng::Purpose::Test, 7014, 0));
  GnnWork work;
  int n_cases = 0;
  int n_with_pairs = 0;
  int n_different = 0;
  for (int rep = 0; rep < 4000; ++rep) {
    const int nt = static_cast<int>(s.uniform_int(1, 5));
    const int nd = static_cast<int>(s.uniform_int(1, 5));
    const int n_extra = static_cast<int>(s.uniform_int(1, 3));
    // Row order of the full matrix: true = one of the nt tracks, false = a track without a gated pair.
    std::vector<bool> kept(static_cast<std::size_t>(nt + n_extra), true);
    for (int x = 0; x < n_extra;) {
      const std::size_t at = static_cast<std::size_t>(s.uniform_int(0, nt + n_extra - 1));
      if (!kept[at]) continue;
      kept[at] = false;
      ++x;
    }
    GateMatrix reduced{};
    reduced.n_t = nt;
    reduced.n_d = nd;
    GateMatrix full{};
    full.n_t = nt + n_extra;
    full.n_d = nd;
    std::vector<int> reduced_row(kept.size(), -1);
    int next_row = 0;
    for (std::size_t i = 0; i < kept.size(); ++i) {
      if (kept[i]) reduced_row[i] = next_row++;
      for (int j = 0; j < nd; ++j) {
        double d2 = kept[i] ? s.uniform(0.0, 24.0) : s.uniform(17.0, 60.0);
        if (s.bernoulli(0.5)) d2 = std::floor(d2);
        const double ld = std::floor(s.uniform(0.0, 6.0));
        full.d2.push_back(d2);
        full.logdet.push_back(ld);
        if (kept[i]) {
          reduced.d2.push_back(d2);
          reduced.logdet.push_back(ld);
        }
      }
    }
    for (const AssocCost cost : {AssocCost::MAHAL, AssocCost::MAHAL_LOGDET}) {
      GnnResult a{};
      gnn_assign(reduced, kGamma, cost, 0.5, work, a);
      REQUIRE(a.status == num::Status::Ok);
      GnnResult b{};
      gnn_assign(full, kGamma, cost, 0.5, work, b);
      REQUIRE(b.status == num::Status::Ok);
      ++n_cases;
      n_with_pairs += a.pairs.empty() ? 0 : 1;
      bool same = a.any_gated == b.any_gated && same_bits(a.c0, b.c0) && same_bits(a.l_max, b.l_max) &&
                  a.pairs.size() == b.pairs.size();
      for (std::size_t k = 0; same && k < a.pairs.size(); ++k)
        same = reduced_row[static_cast<std::size_t>(b.pairs[k].track)] == a.pairs[k].track &&
               b.pairs[k].det == a.pairs[k].det;
      n_different += same ? 0 : 1;
    }
  }
  CHECK(n_cases == 8000);
  CHECK(n_with_pairs >= 4000);
  CHECK(n_different == 0);
}

// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("EQ-11-021: the selected covariance and statistic have their own numerical checks", "[tracker][MDL-TRK-GATE-v1]") {
  const Vec<3> zero{};
  // In binary64 the last pivot of the full matrix rounds to 2^-53. The angle block has a zero pivot.
  Mat<3, 3> s{{{1.0, 0.125, 0.125}, {0.125, 1.0, 1.0}, {0.125, 1.0, 1.0}}};
  REQUIRE(gate_eval_s(zero, zero, s).status == num::Status::Ok);
  CHECK(used_statistic(zero, s, MeasComps::BE).status == num::Status::NotPositiveDefinite);
  // With one more ulp the full pivot is 3 * 2^-53 and the angle pivot 2^-52. Only the angle solve overflows.
  s.m[2][2] = 1.0 + std::numeric_limits<double>::epsilon();
  const Vec<3> nu{{0.0, 0.0, 2.1e146}};
  REQUIRE(gate_eval_s(nu, zero, s).status == num::Status::Ok);
  CHECK(used_statistic(nu, s, MeasComps::BE).status == num::Status::OutOfDomain);
  CHECK(used_statistic(Vec<3>{{kNaN, 0.0, 0.0}}, s, MeasComps::R).status == num::Status::OutOfDomain);
}

// ---------------------------------------------------------------------------------------------------------------
// A gate value that is not finite is a numerical failure, not a statistic above the threshold (CH03 3.7.1 #16, 3.10.1).
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("MDL-TRK-GATE-v1 a covariance, pivot or statistic that is not finite is a failure of the gate",
          "[tracker][MDL-TRK-GATE-v1]") {
  const Vec<3> zhat{{50000.0, 0.2, 0.05}};
  const Vec<3> z{{50003.0, 0.2, 0.05}};
  const Mat<3, 3> i3 = diag3(1.0, 1.0, 1.0);
  const auto nonfinite = [](const GateEval& g) { return g.status == num::Status::OutOfDomain && g.nonfinite; };
  // A finite pair: status Ok.
  const GateEval ok = gate_eval_s(z, zhat, i3);
  CHECK(ok.status == num::Status::Ok);
  CHECK(!ok.nonfinite);
  CHECK(ok.d2 == 9.0);
  // A pivot +Inf: the factorisation takes it (Inf > 0), the range innovation divided by it adds 0 to the statistic.
  CHECK(nonfinite(gate_eval_s(z, zhat, diag3(kInf, 1.0, 1.0))));
  CHECK(nonfinite(gate_eval_s(z, zhat, diag3(1.0, kInf, 1.0))));
  CHECK(nonfinite(gate_eval_s(z, zhat, diag3(1.0, 1.0, kInf))));
  // sigma_r = 1e200 m is finite, its square is not: S = H U + R of a finite prediction.
  {
    const tt::FakeRadar radar;
    const GatePred gp = fgate_prediction(radar.geo().site);
    Meas3 m{Vec<3>{{29867.3448, 0.5233618441, 0.1006474682}}, meas_cov(1e200, 1.5e-3, 1.5e-3, 0.0)};
    CHECK(std::isinf(m.r.m[0][0]));
    CHECK(nonfinite(gate_eval(gp.zhat_c, gp.hp_c, gp.pr.pc, m)));
    m.r = meas_cov(26.0, 1.5e-3, 1.5e-3, 0.0);
    CHECK(gate_eval(gp.zhat_c, gp.hp_c, gp.pr.pc, m).status == num::Status::Ok);
  }
  // A NaN or infinite measurement with S = I: the statistic is NaN or +Inf.
  CHECK(nonfinite(gate_eval_s(Vec<3>{{kNaN, 0.2, 0.05}}, zhat, i3)));
  CHECK(nonfinite(gate_eval_s(Vec<3>{{50003.0, kNaN, 0.05}}, zhat, i3)));
  CHECK(nonfinite(gate_eval_s(Vec<3>{{50003.0, 0.2, kNaN}}, zhat, i3)));
  CHECK(nonfinite(gate_eval_s(Vec<3>{{kInf, 0.2, 0.05}}, zhat, i3)));
  CHECK(nonfinite(gate_eval_s(z, Vec<3>{{kNaN, 0.2, 0.05}}, i3)));
  // Finite inputs whose statistic overflows: nu_r = 3, l = 1e-160, y = 3e160, y y = +Inf.
  CHECK(nonfinite(gate_eval_s(z, zhat, diag3(1e-320, 1.0, 1.0))));
  // An element of S above the diagonal that is not finite: the factorisation does not read it, the record would.
  {
    Mat<3, 3> s = i3;
    s.m[0][1] = kNaN;
    CHECK(nonfinite(gate_eval_s(z, zhat, s)));
    s.m[0][1] = 0.0;
    s.m[1][2] = kInf;
    CHECK(nonfinite(gate_eval_s(z, zhat, s)));
  }
  // A pivot that is not positive, or NaN, stays the failure of the factorisation.
  for (const double bad : {0.0, -1.0, kNaN, -kInf}) {
    const GateEval g = gate_eval_s(z, zhat, diag3(bad, 1.0, 1.0));
    CHECK(g.status == num::Status::NotPositiveDefinite);
    CHECK(!g.nonfinite);
  }
  // The second solve of COMMON-MAX. Mode 1: S_1 = diag(1, 1, 1), nu_1 = (3, 0, 0), d2_1 = 9, ln det 0. Mode 2:
  // S_2 = diag(1e-320, 1e300, 1e300), nu_2 = 0, d2_2 = 0, ln det S_2 = ln(1e-320) + 2 ln(1e300) > 0, so j_max = 2.
  // The combined innovation (25, 0, 0) against the factor of S_2: y = 25 / 1e-160, y y = +Inf. Every input of the
  // solve is finite; MODE-UNION (d2_g = d2_2 = 0) and COMBINED (d2_c = 625 with S_c = I) are not affected.
  {
    const Mat<3, 3> s2 = diag3(1e-320, 1e300, 1e300);
    PairGate g{};
    g.comb = gate_eval_s(Vec<3>{{50025.0, 0.2, 0.05}}, zhat, i3);
    g.n_modes = 2;
    g.mode[0] = gate_eval_s(Vec<3>{{50025.0, 0.2, 0.05}}, Vec<3>{{50022.0, 0.2, 0.05}}, i3);
    g.mode[1] = gate_eval_s(Vec<3>{{50025.0, 0.2, 0.05}}, Vec<3>{{50025.0, 0.2, 0.05}}, s2);
    REQUIRE(g.comb.status == num::Status::Ok);
    REQUIRE(g.mode[0].status == num::Status::Ok);
    REQUIRE(g.mode[1].status == num::Status::Ok);
    CHECK(g.comb.d2 == 625.0);
    CHECK(g.mode[0].d2 == 9.0);
    CHECK(g.mode[1].d2 == 0.0);
    CHECK(g.mode[1].ln_det > g.mode[0].ln_det);
    const double mu[2] = {0.5, 0.5};
    select_gate(GateForm::COMMON_MAX, mu, g);
    CHECK(g.mode_g == 1);
    CHECK(std::isinf(g.d2_g));
    CHECK(g.nonfinite);
    select_gate(GateForm::MODE_UNION, mu, g);
    CHECK(g.d2_g == 0.0);
    CHECK(!g.nonfinite);
    select_gate(GateForm::COMBINED, mu, g);
    CHECK(g.d2_g == 625.0);
    CHECK(!g.nonfinite);
  }
  // N-bar: S_j = diag(1e-210, 1e-210, 1e-210) has ln det = -1450.6, so N(0; 0, S_j) = exp(725.3 - 2.76) overflows.
  // The mode forms carry N-bar into the existence update (EQ-07-044); COMBINED does not form it.
  {
    const Mat<3, 3> tiny = diag3(1e-210, 1e-210, 1e-210);
    PairGate g{};
    g.comb = gate_eval_s(zhat, zhat, tiny);
    g.n_modes = 2;
    g.mode[0] = gate_eval_s(zhat, zhat, tiny);
    g.mode[1] = gate_eval_s(zhat, zhat, tiny);
    REQUIRE(g.mode[0].status == num::Status::Ok);
    const double mu[2] = {0.5, 0.5};
    select_gate(GateForm::MODE_UNION, mu, g);
    CHECK(std::isinf(g.nbar));
    CHECK(g.d2_g == 0.0);
    CHECK(g.nonfinite);
    select_gate(GateForm::COMMON_MAX, mu, g);
    CHECK(g.nonfinite);
    select_gate(GateForm::COMBINED, mu, g);
    CHECK(g.nbar == 0.0);
    CHECK(!g.nonfinite);
  }
}
