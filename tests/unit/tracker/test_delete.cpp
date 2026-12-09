// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-019 (covariance guard) and TV-TRK-026 (deletion decision order).
#include <cmath>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "control/tracker/gate.hpp"
#include "control/tracker/measurement.hpp"
#include "control/tracker/motion.hpp"
#include "control/trackmgmt/deletion.hpp"
#include "core/linalg/linalg.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;
using tt::near_printed;

TEST_CASE("TV-TRK-019 covariance guard", "[tracker][TV-TRK-019][TST-TRK-022]") {
  const Vec<6> x{{30000.0, 90000.0, 3000.0, -200.0, -150.0, 0.0}};
  Mat<6, 6> p{};
  const double sd[6] = {150.0, 60.0, 80.0, 80.0, 80.0, 20.0};
  for (int i = 0; i < 6; ++i) p.m[i][i] = sd[i] * sd[i];
  p.m[0][1] = 2700.0;
  p.m[1][0] = 2700.0;
  struct Row {
    double dt;
    const char* sr;
    const char* sb;
    const char* se;
    const char* sang;
    bool del;
  };
  const Row rows[4] = {{1.0, "117.364", "0.001694", "0.000890", "0.061041", false},
                       {10.0, "1895.116", "0.020453", "0.018626", "0.737050", false},
                       {20.0, "7048.936", "0.077642", "0.075694", "2.797904", true},
                       {30.0, "15630.831", "0.176021", "0.173963", "6.343094", true}};
  for (const Row& r : rows) {
    const Mat<6, 6> f = f_cv(r.dt);
    const Vec<6> xp = linalg::mul(f, x);
    const Mat<6, 6> pp = linalg::add(linalg::mul(linalg::mul(f, p), linalg::transpose(f)),
                                     q_cv(r.dt, 34.323275, NoiseTime::DWNA));
    Mat<3, 3> ppp{};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) ppp.m[i][j] = pp.m[i][j];
    const Vec<3> pos{{xp.v[0], xp.v[1], xp.v[2]}};
    const Mat<3, 3> sp = project_pos_cov(h_jac(pos), ppp);
    const CovGuard g = cov_guard(sp, 0.02775, 0.02800, 1.0, 1575.0);
    INFO("dt " << r.dt << " sigma_r " << g.sigma_r_m << " sigma_ang " << g.sigma_ang);
    CHECK(near_printed(g.sigma_r_m, r.sr, 1e-6));
    CHECK(near_printed(g.sigma_b_rad, r.sb, 1e-6));
    CHECK(near_printed(g.sigma_e_rad, r.se, 1e-6));
    CHECK(near_printed(g.sigma_ang, r.sang, 1e-6));
    CHECK(g.del == r.del);
    // Full precision from the CH07 reference formulas (trk_ref.py f_cv, q_cv, H_rbe, numpy eigvalsh): the table
    // prints 3-6 decimals, coarser than rel 1e-6 for the angle columns.
    const int i = r.dt == 1.0 ? 0 : (r.dt == 10.0 ? 1 : (r.dt == 20.0 ? 2 : 3));
    const double full[4][4] = {{117.3639590910922, 0.0016937710114618204, 0.0008897522061176836, 0.06104059852949058},
                               {1895.1158806211927, 0.020453143814487203, 0.018625704070954124, 0.7370502366995961},
                               {7048.936244387025, 0.07764183382488067, 0.07569443104004886, 2.797903922122458},
                               {15630.831368964164, 0.17602085420027955, 0.17396309988327194, 6.343093845131454}};
    CHECK(tt::rel(g.sigma_r_m, full[i][0]) <= 1e-6);
    CHECK(tt::rel(g.sigma_b_rad, full[i][1]) <= 1e-6);
    CHECK(tt::rel(g.sigma_e_rad, full[i][2]) <= 1e-6);
    CHECK(tt::rel(g.sigma_ang, full[i][3]) <= 1e-6);
    CHECK_NOFAIL(tt::rel(g.sigma_ang, full[i][3]) <= 1e-13);
    // EQ-07-058 is an "or" of two conditions; rows in which only one of them holds:
    // dt = 1 s with G_r = 50 m (sigma_r 117.4 > 75, sigma_ang 0.061), dt = 20 s with G_r = 1e5 m (sigma_r 7049 < 1.5e5,
    // sigma_ang 2.80 > 1).
    if (r.dt == 1.0) CHECK(cov_guard(sp, 0.02775, 0.02800, 1.0, 50.0).del);
    if (r.dt == 20.0) CHECK(cov_guard(sp, 0.02775, 0.02800, 1.0, 1e5).del);
    if (r.dt == 10.0) CHECK(!cov_guard(sp, 0.02775, 0.02800, 1.0, 1575.0).del);
  }
}

namespace {

// The TV-TRK-026 condition symbols as decide_deletion reads them; counts the evaluations so that the test also shows
// which conditions the 7.10.3 order computes.
struct TableConditions {
  std::string set;
  mutable std::string asked;
  bool has(char c) const {
    asked.push_back(c);
    return set.find(c) != std::string::npos;
  }
  bool coverage_out() const { return has('C'); }
  bool exist_low() const { return has('E'); }
  bool count_k() const { return has('K'); }
  bool score() const { return has('S'); }
  bool no_update() const { return has('N'); }
  bool cov() const { return has('V'); }
};

}  // namespace

TEST_CASE("TV-TRK-026 deletion decision order", "[tracker][TV-TRK-026][TST-TRK-022]") {
  struct Case {
    DecisionTime when;
    TrackStatus status;
    DeleteRule rule;
    bool covguard;
    bool running;
    const char* conds;
    EndReason expect;
  };
  const DecisionTime LE = DecisionTime::LOOK_END;
  const DecisionTime TT = DecisionTime::TM_TICK;
  const TrackStatus CF = TrackStatus::CONFIRMED;
  const Case cases[12] = {{LE, CF, DeleteRule::EXISTENCE, true, false, "CE", EndReason::COVERAGE_EXIT},
                          {LE, CF, DeleteRule::EXISTENCE, true, false, "EV", EndReason::EXISTENCE},
                          {LE, CF, DeleteRule::EXISTENCE, true, false, "V", EndReason::COVARIANCE},
                          {LE, CF, DeleteRule::EXISTENCE, false, false, "V", EndReason::NONE},
                          {LE, CF, DeleteRule::COUNT_K, true, false, "KE", EndReason::COUNT_K},
                          {LE, CF, DeleteRule::COUNT_K, true, false, "E", EndReason::NONE},
                          {LE, CF, DeleteRule::SCORE, true, false, "SV", EndReason::SCORE},
                          {TT, CF, DeleteRule::SCORE, true, false, "SV", EndReason::COVARIANCE},
                          {TT, CF, DeleteRule::NO_UPDATE, true, false, "CNV", EndReason::COVERAGE_EXIT},
                          {TT, CF, DeleteRule::NO_UPDATE, true, false, "NV", EndReason::NO_UPDATE},
                          {TT, CF, DeleteRule::EXISTENCE, true, true, "CV", EndReason::NONE},
                          {TT, TrackStatus::INIT, DeleteRule::EXISTENCE, true, false, "CV", EndReason::COVERAGE_EXIT}};
  // The conditions decide_deletion asks for, in order: the guard is never computed once the coverage check decides.
  const char* asked[12] = {"C", "CE", "CEV", "CE", "CK", "CKV", "CS", "CV", "C", "CN", "", "C"};
  int i = 0;
  for (const Case& c : cases) {
    ++i;
    TableConditions d{c.conds, {}};
    INFO("D" << i);
    CHECK(decide_deletion(c.when, c.status, c.rule, c.covguard, c.running, d) == c.expect);
    CHECK(d.asked == asked[i - 1]);
  }
}

TEST_CASE("EQ-07-056 score drop and EQ-07-057 no-update time", "[tracker][MDL-TRK-DELETE-v1]") {
  double drop = 0.0;
  drop = score_drop_update(drop, false, 0.9, 0.99);
  CHECK(drop == -std::log(1.0 - 0.9 * 0.99));
  drop = score_drop_update(drop, true, 0.9, 0.99);
  CHECK(drop == 0.0);
  CHECK(no_update_due(100000001, 0, 100.0));
  CHECK(!no_update_due(100000000, 0, 100.0));
  CHECK(clip_broadside(-2.0) == clip_broadside(2.0));
  // 7.0.1: min(|x|, 60 deg).
  CHECK(clip_broadside(-0.5) == 0.5);
  CHECK(clip_broadside(0.5) == 0.5);
  CHECK(clip_broadside(2.0) == geo::deg_to_rad(60.0));
  CHECK(clip_broadside(-geo::deg_to_rad(60.0)) == geo::deg_to_rad(60.0));
}
