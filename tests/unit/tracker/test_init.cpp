// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-018 (least-squares initialisation) and TV-TRK-024 (ACQUIRE, M-OF-N and EXISTENCE decision
// rules at function level; the track-manager runs are in test_manager.cpp).
#include <cmath>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "control/tracker/imm.hpp"
#include "control/tracker/motion.hpp"
#include "control/trackmgmt/confirmation.hpp"
#include "control/trackmgmt/existence.hpp"
#include "control/trackmgmt/initiation.hpp"
#include "core/linalg/linalg.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;
using tt::near_printed;

TEST_CASE("TV-TRK-018 least-squares initialisation", "[tracker][TV-TRK-018][TST-TRK-015]") {
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  std::vector<LsFix> fixes(4);
  const Time ts[4] = {0, 500, 100500, 200500};
  const double zs[4][3] = {{98653.5, 0.32111, 0.03290},
                           {98669.0, 0.308812, 0.030522},
                           {98641.0, 0.309950, 0.029201},
                           {98626.0, 0.310281, 0.030803}};
  for (int i = 0; i < 4; ++i) {
    fixes[static_cast<std::size_t>(i)].t_us = ts[i];
    fixes[static_cast<std::size_t>(i)].m.z = Vec<3>{{zs[i][0], zs[i][1], zs[i][2]}};
    fixes[static_cast<std::size_t>(i)].m.r =
        (i == 0) ? cue_cov(90.0, 0.03875, 0.03875) : meas_cov(90.0 / std::sqrt(12.0), 1.5e-3, 1.5e-3, 0.0);
  }
  const LsSolution s = ls_solve(site, fixes, 457.0, 1.0);
  REQUIRE(s.status == num::Status::Ok);
  CHECK(s.t_ref == 200500);
  const char* x[6] = {"30059.072768", "93887.560703", "2979.098289", "41.835832", "-198.936341", "13.067815"};
  const char* sd[6] = {"90.695437", "36.186091", "94.962852", "400.719005", "191.217013", "418.312242"};
  for (int a = 0; a < 6; ++a) {
    INFO("component " << a << ": x " << s.x.v[a] << " sd " << std::sqrt(s.p.m[a][a]));
    CHECK(near_printed(s.x.v[a], x[a], 1e-8));
    CHECK(near_printed(std::sqrt(s.p.m[a][a]), sd[a], 1e-8));
  }
  // One fix only: p = y0, v = 0, P_LS = blkdiag(C0, (f_v v_max)^2 I3).
  const std::vector<LsFix> one(fixes.begin(), fixes.begin() + 1);
  const LsSolution s1 = ls_solve(site, one, 457.0, 1.0);
  REQUIRE(s1.status == num::Status::Ok);
  const char* p1[3] = {"31120.169448", "93560.233789", "3245.114652"};
  const char* c1[3] = {"1046.674679", "350.681870", "1102.957116"};
  for (int a = 0; a < 3; ++a) {
    CHECK(near_printed(s1.x.v[a], p1[a], 1e-8));
    CHECK(near_printed(std::sqrt(s1.p.m[a][a]), c1[a], 1e-8));
    CHECK(std::fabs(s1.x.v[a + 3]) <= 1e-9);
    CHECK(tt::rel(std::sqrt(s1.p.m[a + 3][a + 3]), 457.0) <= 1e-8);
  }
  // The same values to 17 digits (EQ-07-037 in 50-digit arithmetic, tools/python/ch07/tv_trk018_ls.py) at the TV
  // tolerance with no printing slack.
  const double xf[6] = {30059.072767620542, 93887.560703186312, 2979.0982886547617,
                        41.835832041925599, -198.93634091992041, 13.067814916790145};
  const double sf[6] = {90.695436658980856, 36.186090701789139, 94.962852347090114,
                        400.71900489902732, 191.21701271940067, 418.31224156903654};
  for (int a = 0; a < 6; ++a) {
    CHECK(tt::rel(s.x.v[a], xf[a]) <= 1e-8);
    CHECK(tt::rel(std::sqrt(s.p.m[a][a]), sf[a]) <= 1e-8);
  }
  const double pf[3] = {31120.169447735371, 93560.233789200185, 3245.1146519717841};
  const double cf[3] = {1046.6746786877416, 350.68186967245371, 1102.9571161733610};
  for (int a = 0; a < 3; ++a) {
    CHECK(tt::rel(s1.x.v[a], pf[a]) <= 1e-8);
    CHECK(tt::rel(std::sqrt(s1.p.m[a][a]), cf[a]) <= 1e-8);
  }
}

TEST_CASE("TV-TRK-018 least-squares initialisation with n_init = 8 fixes within init_max_looks = 12 looks",
          "[tracker][TV-TRK-018][TST-TRK-015]") {
  // The cue and the n_init = 8 fixes of an ACQUIRE at the defaults (7.7.3, 7.7.4). Look n (1 - 12) has t_s = 500 +
  // 100 000 (n - 1) us, the 0.1 s minimum spacing. Looks 1 - 3 are the fixes of the four-fix case above; the other
  // measurements are the target of that case, p0 = (30 000, 94 000, 3 000) m at t = 0 and v = (-200, -150, 0) m/s,
  // with fixed range and angle errors (rounded to 0.5 m and 1e-6 rad). Covariances as above. Case A: fixes at looks
  // 1 - 8 (span 0.7 s from the cue). Case B: looks 4 - 7 miss, fixes at looks 1 - 3 and 8 - 12 (span 1.1 s). Expected
  // values: EQ-07-037 in 50-digit arithmetic, v_max = 457 m/s, f_v = 1, with the same conversion (EQ-07-005,
  // alpha_f = 0) that gives the four-fix values above to 17 digits (tools/python/ch07/tv_trk018_ls.py).
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  struct Z {
    Time t;
    double r, b, e;
  };
  const Z looks[12] = {{500, 98669.0, 0.308812, 0.030522},     {100500, 98641.0, 0.309950, 0.029201},
                       {200500, 98626.0, 0.310281, 0.030803},  {300500, 98612.5, 0.309618, 0.029501},
                       {400500, 98600.5, 0.307360, 0.030202},  {500500, 98645.5, 0.308797, 0.030383},
                       {600500, 98563.0, 0.308656, 0.028240},  {700500, 98535.0, 0.303299, 0.031007},
                       {800500, 98558.5, 0.306926, 0.032072},  {900500, 98540.0, 0.307286, 0.028685},
                       {1000500, 98537.5, 0.308576, 0.032836}, {1100500, 98507.0, 0.308589, 0.031083}};
  const auto fixes_of = [&](std::initializer_list<int> look_numbers) {
    std::vector<LsFix> f(1);
    f[0].t_us = 0;
    f[0].m.z = Vec<3>{{98653.5, 0.32111, 0.03290}};
    f[0].m.r = cue_cov(90.0, 0.03875, 0.03875);
    for (const int n : look_numbers) {
      const Z& z = looks[n - 1];
      LsFix x{};
      x.t_us = z.t;
      x.m.z = Vec<3>{{z.r, z.b, z.e}};
      x.m.r = meas_cov(90.0 / std::sqrt(12.0), 1.5e-3, 1.5e-3, 0.0);
      f.push_back(x);
    }
    return f;
  };
  struct Case {
    const char* name;
    std::vector<LsFix> fixes;
    Time t_ref;
    double x[6];
    double sd[6];
  };
  const Case cases[2] = {
      {"A: looks 1 - 8", fixes_of({1, 2, 3, 4, 5, 6, 7, 8}), 700500,
       {29735.122986889221, 93920.80593683663, 2947.6807893093789, -516.87208504175925, 10.006697328866087,
        -26.157746714243397},
       {84.465235846723039, 31.031259891141632, 88.461550048857302, 194.1812089845465, 71.021937591283998,
        203.65469775441777}},
      {"B: looks 1 - 3, 8 - 12", fixes_of({1, 2, 3, 8, 9, 10, 11, 12}), 1100500,
       {29753.946137965732, 93858.538326907161, 3085.0465238383787, -231.48287057778411, -70.840788868370986,
        101.94306004741953},
       {77.278593605795593, 28.206999345584293, 80.962376167970967, 117.75826618208698, 42.618028675584832,
        123.56365703833382}}};
  for (const Case& c : cases) {
    INFO(c.name);
    REQUIRE(c.fixes.size() == 9);   // the cue and n_init = 8 fixes
    const LsSolution s = ls_solve(site, c.fixes, 457.0, 1.0);
    REQUIRE(s.status == num::Status::Ok);
    CHECK(s.t_ref == c.t_ref);
    for (int a = 0; a < 6; ++a) {
      INFO("component " << a << ": x " << s.x.v[a] << " sd " << std::sqrt(s.p.m[a][a]));
      CHECK(tt::rel(s.x.v[a], c.x[a]) <= 1e-8);
      CHECK(tt::rel(std::sqrt(s.p.m[a][a]), c.sd[a]) <= 1e-8);
    }
  }
}

TEST_CASE("TV-TRK-024 ACQUIRE and M-OF-N patterns", "[tracker][TV-TRK-024][TST-TRK-015][TST-TRK-016]") {
  struct P {
    const char* pattern;
    int end_look;
    InitStep result;
  };
  // ACQUIRE with n_init = 2 and init_max_looks = 4, the parameters of the 7.14.1 table.
  const P acq[11] = {{"11", 2, InitStep::ACQUIRE_DONE},  {"101", 3, InitStep::ACQUIRE_DONE},
                     {"011", 3, InitStep::ACQUIRE_DONE}, {"1001", 4, InitStep::ACQUIRE_DONE},
                     {"0101", 4, InitStep::ACQUIRE_DONE}, {"0011", 4, InitStep::ACQUIRE_DONE},
                     {"1000", 4, InitStep::FAIL},         {"0100", 4, InitStep::FAIL},
                     {"0010", 4, InitStep::FAIL},         {"0001", 4, InitStep::FAIL},
                     {"0000", 4, InitStep::FAIL}};
  for (const P& p : acq) {
    AcquireCounters c{};
    int end = 0;
    InitStep r = InitStep::CONTINUE;
    for (const char* b = p.pattern; *b != 0; ++b) {
      r = acquire_step(c, *b == '1', 2, 4);
      ++end;
      if (r != InitStep::CONTINUE) break;
    }
    INFO("ACQUIRE " << p.pattern);
    CHECK(end == p.end_look);
    CHECK(r == p.result);
  }
  // All 16 four-look patterns end in one of the 11 cases (the bits after the end are unused).
  for (int m = 0; m < 16; ++m) {
    AcquireCounters c{};
    InitStep r = InitStep::CONTINUE;
    for (int b = 3; b >= 0 && r == InitStep::CONTINUE; --b) r = acquire_step(c, ((m >> b) & 1) != 0, 2, 4);
    CHECK(r != InitStep::CONTINUE);
  }
  const P mn[6] = {{"11", 2, InitStep::CONFIRM}, {"101", 3, InitStep::CONFIRM}, {"011", 3, InitStep::CONFIRM},
                   {"00", 2, InitStep::FAIL},    {"100", 3, InitStep::FAIL},    {"010", 3, InitStep::FAIL}};
  for (const P& p : mn) {
    MofNCounters c{};
    int end = 0;
    InitStep r = InitStep::CONTINUE;
    for (const char* b = p.pattern; *b != 0; ++b) {
      r = m_of_n_step(c, *b == '1', 2, 3);
      ++end;
      if (r != InitStep::CONTINUE) break;
    }
    INFO("M-OF-N " << p.pattern);
    CHECK(end == p.end_look);
    CHECK(r == p.result);
  }
}

TEST_CASE("TV-TRK-024 ACQUIRE patterns at the defaults n_init = 8, init_max_looks = 12", "[tracker][TV-TRK-024][TST-TRK-015]") {
  // The defaults of track_mgmt.n_init and track_mgmt.init_max_looks (7.7.4 table) are those of TrackerConfig.
  const TrackerConfig def{};
  REQUIRE(def.n_init == 8);
  REQUIRE(def.init_max_looks == 12);
  // Pattern (1: the look adds a fix, 0: it does not) -> end look and result (7.7.4 INIT_CONFIRM_STEP).
  struct P {
    const char* pattern;
    int end_look;
    InitStep result;
  };
  const P acq[12] = {{"11111111", 8, InitStep::ACQUIRE_DONE},     {"011111111", 9, InitStep::ACQUIRE_DONE},
                     {"111111101", 9, InitStep::ACQUIRE_DONE},    {"1111111001", 10, InitStep::ACQUIRE_DONE},
                     {"111011101111", 10, InitStep::ACQUIRE_DONE}, {"011111110111", 10, InitStep::ACQUIRE_DONE},
                     {"000011111111", 12, InitStep::ACQUIRE_DONE}, {"111111100001", 12, InitStep::ACQUIRE_DONE},
                     {"111111100000", 12, InitStep::FAIL},         {"000001111111", 12, InitStep::FAIL},
                     {"101010101010", 12, InitStep::FAIL},         {"000000000000", 12, InitStep::FAIL}};
  for (const P& p : acq) {
    AcquireCounters c{};
    int end = 0;
    InitStep r = InitStep::CONTINUE;
    for (const char* b = p.pattern; *b != 0; ++b) {
      r = acquire_step(c, *b == '1', def.n_init, def.init_max_looks);
      ++end;
      if (r != InitStep::CONTINUE) break;
    }
    INFO("ACQUIRE " << p.pattern);
    CHECK(end == p.end_look);
    CHECK(r == p.result);
    CHECK(c.n_init_looks == p.end_look);
  }
  // All 4096 twelve-look patterns. ACQUIRE completes at look k (8 <= k <= 12) when look k holds the eighth fix:
  // C(k - 1, 7) prefixes, each followed by 2^(12 - k) unused bits, so 1 x 16, 8 x 8, 36 x 4, 120 x 2 and 330 x 1
  // patterns end at looks 8 - 12; the other 4096 - 794 = 3302 patterns (at most seven fixes) give INIT_FAIL at
  // look 12. No pattern needs a thirteenth look.
  int done_at[13] = {};
  int fail_at[13] = {};
  for (int m = 0; m < 4096; ++m) {
    AcquireCounters c{};
    InitStep r = InitStep::CONTINUE;
    int end = 0;
    for (int b = 11; b >= 0 && r == InitStep::CONTINUE; --b) {
      r = acquire_step(c, ((m >> b) & 1) != 0, def.n_init, def.init_max_looks);
      ++end;
    }
    REQUIRE(r != InitStep::CONTINUE);
    (r == InitStep::ACQUIRE_DONE ? done_at : fail_at)[end] += 1;
  }
  CHECK(done_at[8] == 16);
  CHECK(done_at[9] == 64);
  CHECK(done_at[10] == 144);
  CHECK(done_at[11] == 240);
  CHECK(done_at[12] == 330);
  CHECK(fail_at[12] == 3302);
  for (int k = 0; k < 8; ++k) CHECK(done_at[k] + fail_at[k] == 0);
  for (int k = 8; k < 12; ++k) CHECK(fail_at[k] == 0);
}

TEST_CASE("TV-TRK-024 EXISTENCE confirmation", "[tracker][TV-TRK-024][TST-TRK-016]") {
  const ExistParams ep{5e-4, 0.1};
  const double q = 0.9 * 0.99;
  struct Ev {
    Time t;
    char kind;  // H own hit, M own miss, O opportunistic hit
  };
  const auto run = [&](const std::vector<Ev>& evs, std::vector<double>& ps, int& end, InitStep& res) {
    double p = 0.8;
    Time tp = 0;
    int n = 0;
    res = InitStep::CONTINUE;
    for (const Ev& e : evs) {
      p = exist_propagate(p, tp, e.t, ep);
      p = (e.kind == 'M') ? exist_miss(p, q) : exist_hit_fa_off();
      ps.push_back(p);
      if (e.kind == 'O') continue;
      ++n;
      res = existence_confirm_step(p, e.kind == 'H', 0.95, 0.1);
      if (res != InitStep::CONTINUE) break;
    }
    end = n;
  };
  {
    std::vector<double> ps;
    int end = 0;
    InitStep r{};
    run({{100000, 'H'}}, ps, end, r);
    CHECK(end == 1);
    CHECK(r == InitStep::CONFIRM);
    CHECK(tt::rel(ps.back(), 0.999999999999) <= 1e-12);
  }
  {
    std::vector<double> ps;
    int end = 0;
    InitStep r{};
    run({{100000, 'M'}, {200000, 'H'}}, ps, end, r);
    CHECK(tt::rel(ps[0], 0.3035683057423) <= 1e-12);
    CHECK(end == 2);
    CHECK(r == InitStep::CONFIRM);
  }
  {
    std::vector<double> ps;
    int end = 0;
    InitStep r{};
    run({{100000, 'M'}, {200000, 'M'}}, ps, end, r);
    CHECK(tt::rel(ps[1], 0.04535399714133) <= 1e-12);
    CHECK(end == 2);
    CHECK(r == InitStep::FAIL);
  }
  {
    std::vector<double> ps;
    int end = 0;
    InitStep r{};
    run({{50000, 'O'}, {100000, 'M'}, {200000, 'H'}}, ps, end, r);
    CHECK(tt::rel(ps[0], 0.999999999999) <= 1e-12);
    CHECK(tt::rel(ps[1], 0.9997706345862) <= 1e-12);
    CHECK(ps[1] >= 0.95);  // above p_confirm but a miss look: no confirmation at look 1
    CHECK(end == 2);
    CHECK(r == InitStep::CONFIRM);
  }
}

TEST_CASE("EQ-07-004 cue beam spacing: clipped broadside angles b and e - e_b (7.0.1, 7.2.3)", "[tracker]") {
  tt::FakeRadar radar;
  radar.bw_by_angle = true;   // one-way beamwidth base * (1 + x) at the angle argument x
  const TrackerConfig cfg{};
  const double b = sim::geo::deg_to_rad(70.0);   // |b| > 60 deg: the argument is 60 deg
  const double e = sim::geo::deg_to_rad(20.0);   // e - e_b = 5 deg
  const CueSpacing s = cue_spacing(cfg, radar, b, e);
  CHECK(s.s_b_rad == 0.0388 * (1.0 + sim::geo::deg_to_rad(60.0)));
  CHECK(s.s_e_rad == 0.0390 * (1.0 + (e - radar.face_tilt_rad())));
  const CueSpacing n = cue_spacing(cfg, radar, -b, sim::geo::deg_to_rad(5.0));   // negative angles: |x|
  CHECK(n.s_b_rad == s.s_b_rad);
  CHECK(n.s_e_rad == 0.0390 * (1.0 + std::fabs(sim::geo::deg_to_rad(5.0) - radar.face_tilt_rad())));
  TrackerConfig decl{};
  decl.beam_spacing = BeamSpacing::DECLARED;
  decl.cue_beam_spacing_rad = 0.05;
  const CueSpacing d = cue_spacing(decl, radar, b, e);
  CHECK(d.s_b_rad == 0.05);
  CHECK(d.s_e_rad == 0.05);
  // R0 of the cue (EQ-07-004) with these spacings and the search waveform's range bin.
  core::Cue q{};
  q.t_us = 1000;
  q.range_m = 50000.0;
  q.bearing_rad = b;
  q.elevation_rad = e;
  q.search_waveform = 8;
  const LsFix f = cue_fix(cfg, radar, q);
  CHECK(f.m.r.m[0][0] == (90.0 * 90.0) / 12.0);
  CHECK(f.m.r.m[1][1] == (s.s_b_rad * s.s_b_rad) / 12.0);
  CHECK(f.m.r.m[2][2] == (s.s_e_rad * s.s_e_rad) / 12.0);
}

TEST_CASE("EQ-07-038 ACQUIRE prediction: Q_CV with sigma_v = a_M", "[tracker][MDL-TRK-INIT-v1]") {
  LsSolution ls{};
  ls.t_ref = 1000000;
  ls.x = Vec<6>{{1000.0, 60000.0, 3000.0, 100.0, -200.0, 0.0}};
  for (int i = 0; i < 6; ++i) ls.p.m[i][i] = 100.0 + static_cast<double>(i);
  const NoiseTime rule = NoiseTime::DWNA;
  const AcqPrediction pr = acquire_predict(ls, 1500000, 71.393489645712805, rule);
  const Mat<6, 6> f = f_cv(0.5);
  const Mat<6, 6> ex = linalg::add(linalg::mul(linalg::mul(f, ls.p), linalg::transpose(f)),
                                   q_cv(0.5, 71.393489645712805, rule));
  for (int i = 0; i < 6; ++i)
    for (int j = 0; j < 6; ++j) CHECK(pr.p.m[i][j] == ex.m[i][j]);
  CHECK(pr.x.v[0] == 1000.0 + 0.5 * 100.0);
  CHECK(!pr.backward);
  CHECK(acquire_predict(ls, 900000, 71.39, rule).backward);
}

TEST_CASE("EQ-07-039 IMM initial state", "[tracker][MDL-TRK-INIT-v1]") {
  TrackerConfig cfg{};
  cfg.mode_set = ModeSet::CV_CT;
  const ClassNoise cn = class_noise(ClassParams{});
  const tt::FakeRadar radar;
  const ImmModel model = make_imm_model(cfg, cn, &radar.geo().site);
  Vec<6> x{{1.0, 2.0, 3.0, 4.0, 5.0, 6.0}};
  Mat<6, 6> p{};
  for (int i = 0; i < 6; ++i)
    for (int j = 0; j < 6; ++j) p.m[i][j] = (i == j) ? 10.0 : 0.5;
  const ImmState st = imm_initial_state(model, x, p, cn.a_m, cn.omega_m, 777);
  CHECK(st.t_post == 777);
  CHECK(st.mu[0] == 0.75);   // stationary start (EQ-07-022) of 30 s and 10 s sojourns
  CHECK(st.mu[1] == 0.25);
  CHECK(st.m[1].p.m[6][6] == cn.omega_m * cn.omega_m);   // P_ww = omega_M^2
  CHECK(st.m[1].p.m[0][6] == 0.0);
  CHECK(st.m[1].x.v[6] == 0.0);
  for (int i = 0; i < 6; ++i)
    for (int j = 0; j < 6; ++j) CHECK(st.m[0].p.m[i][j] == p.m[i][j]);
}
