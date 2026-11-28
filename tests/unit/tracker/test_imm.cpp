// SPDX-License-Identifier: MIT
// CH07 7.14.1 TV-TRK-006 (ZERO-FILL) and TV-TRK-007 (AUGMENT-OWN): IMM CV-CT update sequence, plus the purity of
// IMM_PREDICT (REQ-TRK-003 at unit level).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "control/tracker/gate.hpp"
#include "control/tracker/imm.hpp"
#include "core/linalg/linalg.hpp"
#include "tracker_test_util.hpp"
#include "tv_imm3_ref.hpp"
#include "tv_imm_ref.hpp"

using namespace sim;
using namespace sim::control;
using tt::near_printed;

namespace {

struct Meas {
  double t;
  bool rbe;
  double z[3];
};

const Meas kSeq[6] = {{0.5, true, {63241.9078759411, 0.3223494269, 0.0625034736}},
                      {1.0, true, {63067.9148490422, 0.3198460344, 0.0639461430}},
                      {1.001, false, {0.0, 0.3211450253, 0.0632464290}},
                      {2.0, true, {62811.1109993078, 0.3214007618, 0.0646342523}},
                      {4.0, true, {62193.0895938804, 0.3182203523, 0.0633291773}},
                      {4.5, true, {62083.5050664431, 0.3199762970, 0.0650792115}}};  // 3.5 s: miss, no update

ImmModel tv_model(const geo::Site& site, MixingRule mix) {
  ImmModel m{};
  m.n = 2;
  m.kind = {ModeId::CV, ModeId::CT, ModeId::NONE};
  m.noise = {ModeNoise{1.372931, 0.0, 0.0}, ModeNoise{34.323275, 0.1367461155, 0.0}, ModeNoise{}};
  m.sojourn_s = {30.0, 10.0, 0.0};
  m.noise_time = NoiseTime::DWNA;
  m.mixing = mix;
  m.fill_var_omega = 0.0304617420;
  m.fill_var_acc = 100.0;
  m.site = &site;
  return m;
}

ImmState tv_state() {
  ImmState st{};
  const double x[6] = {20000.0, 60000.0, 4000.0, -150.0, -250.0, 0.0};
  const double sd[6] = {200.0, 200.0, 150.0, 60.0, 60.0, 20.0};
  for (int j = 0; j < 2; ++j) {
    for (int a = 0; a < 6; ++a) {
      st.m[static_cast<std::size_t>(j)].x.v[a] = x[a];
      st.m[static_cast<std::size_t>(j)].p.m[a][a] = sd[a] * sd[a];
    }
  }
  st.m[1].x.v[6] = 0.0;
  st.m[1].p.m[6][6] = 0.2734922311 * 0.2734922311;
  st.mu = {0.75, 0.25, 0.0};
  st.t_post = 0;
  return st;
}

Time us(double t) { return static_cast<Time>(std::llround(t * 1e6)); }

// d2 of the update's components with the combined prediction (EQ-07-032 with m = 3 or 2).
double d2_of(const geo::Site& site, const ImmPrediction& pr, const Meas& m) {
  const Vec<3> p{{pr.xc.v[0], pr.xc.v[1], pr.xc.v[2]}};
  const Vec<3> zhat = h_rbe(site, p);
  const Mat<3, 3> hp = h_jac(p);
  Meas3 m3{};
  m3.z = Vec<3>{{m.rbe ? m.z[0] : zhat.v[0], m.z[1], m.z[2]}};
  m3.r = meas_cov(26.0, 1.5e-3, 1.5e-3, 0.0);
  if (m.rbe) return gate_eval(zhat, hp, pr.pc, m3).d2;
  // 2-D (B, E): S = H U + R on the angle rows.
  Mat<2, 6> h{};
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 3; ++j) h.m[i][j] = hp.m[i + 1][j];
  const Mat<6, 2> u = linalg::mul(pr.pc, linalg::transpose(h));
  Mat<2, 2> r{};
  r.m[0][0] = 1.5e-3 * 1.5e-3;
  r.m[1][1] = 1.5e-3 * 1.5e-3;
  const Mat<2, 2> s = linalg::add(linalg::mul(h, u), r);
  const Vec<3> nu = innovation3(m3.z, zhat);
  const linalg::InnovationStats<2> st = linalg::innovation_stats(s, Vec<2>{{nu.v[1], nu.v[2]}});
  return st.nis;
}

struct Expect {
  const char* mu_pred[2];
  const char* d2;
  const char* mu[2];
  const char* x[6];
  const char* sd[6];
};

void run_sequence(MixingRule mix, const Expect* ex, bool check_pred_and_sd, const char* const* pred5_mu,
                  const char* const* pred5_x, const char* omega_after) {
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  const ImmModel model = tv_model(site, mix);
  ImmState st = tv_state();
  for (int r = 0; r < 6; ++r) {
    const Meas& m = kSeq[r];
    const ImmPrediction pr = imm_predict(model, st, us(m.t));
    REQUIRE(pr.status == num::Status::Ok);
    if (check_pred_and_sd) {
      CHECK(near_printed(pr.cbar[0], ex[r].mu_pred[0], 0.0, 1e-9));
      CHECK(near_printed(pr.cbar[1], ex[r].mu_pred[1], 0.0, 1e-9));
    }
    CHECK(near_printed(d2_of(site, pr, m), ex[r].d2, 1e-9));
    MeasEntry e{};
    e.comps = m.rbe ? MeasComps::RBE : MeasComps::BE;
    e.m.z = Vec<3>{{m.z[0], m.z[1], m.z[2]}};
    e.m.r = meas_cov(26.0, 1.5e-3, 1.5e-3, 0.0);
    const ImmUpdateResult u = imm_update(model, st, us(m.t), e);
    REQUIRE(u.status == num::Status::Ok);
    CHECK(near_printed(st.mu[0], ex[r].mu[0], 0.0, 1e-9));
    CHECK(near_printed(st.mu[1], ex[r].mu[1], 0.0, 1e-9));
    Vec<6> x{};
    Mat<6, 6> p{};
    imm_combine(model, st.mu.data(), st.m.data(), x, p);
    for (int a = 0; a < 6; ++a) {
      INFO("t=" << m.t << " x[" << a << "] = " << x.v[a]);
      CHECK(near_printed(x.v[a], ex[r].x[a], 1e-9));
      if (check_pred_and_sd) CHECK(near_printed(std::sqrt(p.m[a][a]), ex[r].sd[a], 1e-9));
    }
  }
  CHECK(near_printed(st.m[1].x.v[6], omega_after, 1e-9));
  const ImmState before = st;
  const ImmPrediction p5 = imm_predict(model, st, us(5.0));
  CHECK(near_printed(p5.cbar[0], pred5_mu[0], 0.0, 1e-9));
  CHECK(near_printed(p5.cbar[1], pred5_mu[1], 0.0, 1e-9));
  for (int a = 0; a < 6; ++a) CHECK(near_printed(p5.xc.v[a], pred5_x[a], 1e-9));
  // Prediction is pure: the state is unchanged after any number of predictions (REQ-TRK-003).
  for (int i = 0; i < 100; ++i) (void)imm_predict(model, st, us(5.0 + 0.01 * i));
  CHECK(std::memcmp(&before, &st, sizeof(ImmState)) == 0);
}

}  // namespace

TEST_CASE("TV-TRK-006 IMM update sequence, ZERO-FILL", "[tracker][TV-TRK-006]") {
  const Expect ex[6] = {
      {{"0.750000000", "0.250000000"}, "0.179859501", {"0.750290661", "0.249709339"},
       {"19983.487802", "59870.404106", "3964.523459", "-147.295189", "-250.267109", "-0.342870"},
       {"81.769602", "36.782267", "80.089640", "62.321865", "60.790748", "21.733765"}},
      {{"0.750271916", "0.249728084"}, "1.495296356", {"0.758033903", "0.241966097"},
       {"19848.283742", "59740.057363", "3992.321548", "-170.527188", "-270.037831", "0.784928"},
       {"63.489619", "29.781695", "61.593347", "65.164562", "50.437957", "23.126533"}},
      {{"0.758032832", "0.241967168"}, "0.044486672", {"0.760407241", "0.239592759"},
       {"19855.608557", "59737.395332", "3990.657552", "-168.246940", "-270.847516", "0.703998"},
       {"52.054053", "27.121790", "51.596599", "64.037616", "50.218718", "23.036633"}},
      {{"0.759109354", "0.240890646"}, "1.377017552", {"0.816443969", "0.183556031"},
       {"19748.750736", "59483.458788", "4010.074444", "-129.424355", "-256.374525", "4.777103"},
       {"64.268200", "31.417146", "49.841991", "58.925419", "32.609023", "25.863306"}},
      {{"0.800891319", "0.199108681"}, "0.814096004", {"0.933134121", "0.066865879"},
       {"19433.484241", "58950.926122", "3982.896450", "-149.167112", "-264.120661", "-5.018611"},
       {"77.001433", "34.521944", "60.665722", "34.645120", "17.359009", "23.759395"}},
      {{"0.921323249", "0.078676751"}, "1.818899615", {"0.950361441", "0.049638559"},
       {"19424.239060", "58815.178656", "4000.916524", "-128.637460", "-264.309094", "0.436054"},
       {"63.169563", "27.904447", "54.650890", "28.206927", "14.052936", "19.326039"}}};
  const char* mu5[2] = {"0.937439528", "0.062560472"};
  const char* x5[6] = {"19359.977614", "58683.000327", "4001.134551", "-128.408109", "-264.403702", "0.436054"};
  run_sequence(MixingRule::ZERO_FILL, ex, true, mu5, x5, "0.0361828");
  // 5.0 s pointing prediction in BE.
  const tt::FakeRadar radar;
  const ImmModel model = tv_model(radar.geo().site, MixingRule::ZERO_FILL);
  ImmState st = tv_state();
  for (const Meas& m : kSeq) {
    MeasEntry e{};
    e.comps = m.rbe ? MeasComps::RBE : MeasComps::BE;
    e.m.z = Vec<3>{{m.z[0], m.z[1], m.z[2]}};
    e.m.r = meas_cov(26.0, 1.5e-3, 1.5e-3, 0.0);
    REQUIRE(imm_update(model, st, us(m.t), e).status == num::Status::Ok);
  }
  const ImmPrediction p5 = imm_predict(model, st, us(5.0));
  const Vec<3> z5 = h_rbe(radar.geo().site, Vec<3>{{p5.xc.v[0], p5.xc.v[1], p5.xc.v[2]}});
  CHECK(near_printed(z5.v[0], "61923.439328", 1e-9));
  CHECK(near_printed(z5.v[1], "0.3186643832", 1e-9));
  CHECK(near_printed(z5.v[2], "0.0646592625", 1e-9));
}

TEST_CASE("TV-TRK-007 IMM update sequence, AUGMENT-OWN", "[tracker][TV-TRK-007]") {
  const Expect ex[6] = {
      {{"", ""}, "0.179858328", {"0.750295612", "0.249704388"},
       {"19983.487952", "59870.404053", "3964.523461", "-147.292102", "-250.268960", "-0.342869"}, {}},
      {{"", ""}, "1.495231608", {"0.758199449", "0.241800551"},
       {"19848.274998", "59740.061518", "3992.321503", "-170.568452", "-270.016693", "0.784774"}, {}},
      {{"", ""}, "0.044515782", {"0.760626761", "0.239373239"},
       {"19855.604694", "59737.397499", "3990.657535", "-168.273559", "-270.833596", "0.703833"}, {}},
      {{"", ""}, "1.376279224", {"0.818248270", "0.181751730"},
       {"19748.772009", "59483.448205", "4010.067057", "-129.390825", "-256.418653", "4.765570"}, {}},
      {{"", ""}, "0.812965335", {"0.935067321", "0.064932679"},
       {"19433.498266", "58950.920456", "3982.945763", "-149.023541", "-264.210592", "-4.972415"}, {}},
      {{"", ""}, "1.816198227", {"0.951487221", "0.048512779"},
       {"19424.322648", "58815.144181", "4000.921517", "-128.413123", "-264.403809", "0.440775"}, {}}};
  const char* mu5[2] = {"0.938492702", "0.061507298"};
  const char* x5[6] = {"19360.210985", "58682.904562", "4001.141905", "-128.032961", "-264.553217", "0.440775"};
  run_sequence(MixingRule::AUGMENT_OWN, ex, false, mu5, x5, "0.0457599");
}

TEST_CASE("TV-TRK-006 / TV-TRK-007 against the generator's full-precision output", "[tracker][TV-TRK-006][TV-TRK-007]") {
  // The CH07 tables print 6-9 decimals, coarser than their rel 1e-9 tolerance for most entries; this case checks
  // rel 1e-9 (mode probabilities abs 1e-9) against the repr output of the staged tv_imm.py with no printing slack.
  // tv_imm.py uses varsigma_omega = (10 pi/180)^2 unrounded; so does this case.
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  for (const MixingRule mix : {MixingRule::ZERO_FILL, MixingRule::AUGMENT_OWN}) {
    const tvimm::Row* ref = mix == MixingRule::ZERO_FILL ? tvimm::kZeroFill : tvimm::kAugmentOwn;
    const tvimm::Pred& p5r = mix == MixingRule::ZERO_FILL ? tvimm::kZeroFillPred5 : tvimm::kAugmentOwnPred5;
    ImmModel model = tv_model(site, mix);
    model.fill_var_omega = (10.0 * 3.141592653589793 / 180.0) * (10.0 * 3.141592653589793 / 180.0);
    ImmState st = tv_state();
    double worst_x = 0.0;
    double worst_sd = 0.0;
    double worst_mu = 0.0;
    double worst_d2 = 0.0;
    for (int r = 0; r < 6; ++r) {
      const Meas& m = kSeq[r];
      const ImmPrediction pr = imm_predict(model, st, us(m.t));
      for (int j = 0; j < 2; ++j) worst_mu = std::max(worst_mu, std::fabs(pr.cbar[static_cast<std::size_t>(j)] - ref[r].mu_pred[j]));
      worst_d2 = std::max(worst_d2, tt::rel(d2_of(site, pr, m), ref[r].d2));
      MeasEntry e{};
      e.comps = m.rbe ? MeasComps::RBE : MeasComps::BE;
      e.m.z = Vec<3>{{m.z[0], m.z[1], m.z[2]}};
      e.m.r = meas_cov(26.0, 1.5e-3, 1.5e-3, 0.0);
      REQUIRE(imm_update(model, st, us(m.t), e).status == num::Status::Ok);
      for (int j = 0; j < 2; ++j) worst_mu = std::max(worst_mu, std::fabs(st.mu[static_cast<std::size_t>(j)] - ref[r].mu[j]));
      Vec<6> x{};
      Mat<6, 6> p{};
      imm_combine(model, st.mu.data(), st.m.data(), x, p);
      for (int a = 0; a < 6; ++a) {
        worst_x = std::max(worst_x, std::fabs(x.v[a] - ref[r].x[a]) / std::max(1.0, std::fabs(ref[r].x[a])));
        worst_sd = std::max(worst_sd, tt::rel(std::sqrt(p.m[a][a]), ref[r].sd[a]));
      }
      CHECK(tt::rel(st.m[1].x.v[6], ref[r].omega) <= 1e-9);
    }
    const ImmPrediction p5 = imm_predict(model, st, us(5.0));
    for (int j = 0; j < 2; ++j) worst_mu = std::max(worst_mu, std::fabs(p5.cbar[static_cast<std::size_t>(j)] - p5r.mu[j]));
    for (int a = 0; a < 6; ++a) worst_x = std::max(worst_x, std::fabs(p5.xc.v[a] - p5r.x[a]) / std::max(1.0, std::fabs(p5r.x[a])));
    const Vec<3> z5 = h_rbe(site, Vec<3>{{p5.xc.v[0], p5.xc.v[1], p5.xc.v[2]}});
    for (int a = 0; a < 3; ++a) CHECK(tt::rel(z5.v[a], p5r.rbe[a]) <= 1e-9);
    INFO("mixing " << static_cast<int>(mix) << ": max rel x " << worst_x << ", sd " << worst_sd << ", abs mu " << worst_mu
                   << ", rel d2 " << worst_d2);
    CHECK(worst_x <= 1e-9);
    CHECK(worst_sd <= 1e-9);
    CHECK(worst_mu <= 1e-9);
    CHECK(worst_d2 <= 1e-9);
    // Record of the agreement level (expected ~1e-12: the generator symmetrises S and solves for K directly).
    CHECK_NOFAIL(worst_x <= 1e-12);
    CHECK_NOFAIL(worst_sd <= 1e-11);
  }
}

TEST_CASE("EQ-07-030 mode probability floor", "[tracker][MDL-TRK-IMM-v1]") {
  // The floor is the internal constant tracker.imm.mu_floor = 1e-9 (7.4.7). A mode whose likelihood is e^-50
  // smaller is held at the floor and the probabilities renormalised.
  CHECK(kMuFloor == 1e-9);
  const double cbar[2] = {0.5, 0.5};
  const double lnl[2] = {0.0, -50.0};
  double mu[2];
  mode_probabilities(2, cbar, lnl, mu);
  const double s2 = 1.0 + 1e-9;
  CHECK(mu[0] == 1.0 / s2);
  CHECK(mu[1] == 1e-9 / s2);
  // Above the floor nothing is changed but the normalisation.
  const double lnl2[2] = {0.0, -1.0};
  mode_probabilities(2, cbar, lnl2, mu);
  CHECK(tt::rel(mu[1], std::exp(-1.0) / (1.0 + std::exp(-1.0))) <= 1e-15);
}

TEST_CASE("IMM with CV-CT-CA and CV-CA, both mixing rules, against trk_ref.py", "[tracker][MDL-TRK-IMM-v1]") {
  // Modes of different dimension in the mixing (EQ-07-023 - EQ-07-025), the three-mode transition (EQ-07-019, Pade)
  // and the CA mode, on the TV-TRK-006 measurements (reference rows: tv_imm3_ref.hpp).
  const tt::FakeRadar radar;
  const geo::Site& site = radar.geo().site;
  int checked = 0;
  for (int set = 0; set < 2; ++set) {
    for (int mix = 0; mix < 2; ++mix) {
      ImmModel m{};
      const ModeNoise cv{1.372931, 0.0, 0.0};
      const ModeNoise ct{34.323275, 0.1367461155, 0.0};
      const ModeNoise ca{0.0, 0.0, 34.323275};
      if (set == 0) {
        m.n = 3;
        m.kind = {ModeId::CV, ModeId::CT, ModeId::CA};
        m.noise = {cv, ct, ca};
        m.sojourn_s = {30.0, 10.0, 10.0};
      } else {
        m.n = 2;
        m.kind = {ModeId::CV, ModeId::CA, ModeId::NONE};
        m.noise = {cv, ca, ModeNoise{}};
        m.sojourn_s = {30.0, 10.0, 0.0};
      }
      m.noise_time = NoiseTime::DWNA;
      m.mixing = mix == 0 ? MixingRule::AUGMENT_OWN : MixingRule::ZERO_FILL;
      m.fill_var_omega = 0.0304617420;
      m.fill_var_acc = 100.0;
      m.site = &site;
      ImmState st{};
      const double x[6] = {20000.0, 60000.0, 4000.0, -150.0, -250.0, 0.0};
      const double sd[6] = {200.0, 200.0, 150.0, 60.0, 60.0, 20.0};
      for (int j = 0; j < m.n; ++j) {
        ModeEst& e = st.m[static_cast<std::size_t>(j)];
        for (int a = 0; a < 6; ++a) {
          e.x.v[a] = x[a];
          e.p.m[a][a] = sd[a] * sd[a];
        }
        if (m.kind[static_cast<std::size_t>(j)] == ModeId::CT) e.p.m[6][6] = 0.2734922311 * 0.2734922311;
        if (m.kind[static_cast<std::size_t>(j)] == ModeId::CA)
          for (int a = 6; a < 9; ++a) e.p.m[a][a] = 900.0;
      }
      stationary_mu(m, st.mu.data());
      double worst = 0.0;
      for (int r = 0; r < 6; ++r) {
        const Meas& ms = kSeq[r];
        const tvimm3::Row* ref = nullptr;
        for (const tvimm3::Row& row : tvimm3::kRows)
          if (row.set == set && row.mix == mix && row.t == ms.t) ref = &row;
        REQUIRE(ref != nullptr);
        MeasEntry e{};
        e.comps = ms.rbe ? MeasComps::RBE : MeasComps::BE;
        e.m.z = Vec<3>{{ms.z[0], ms.z[1], ms.z[2]}};
        e.m.r = meas_cov(26.0, 1.5e-3, 1.5e-3, 0.0);
        const ImmPrediction pr = imm_predict(m, st, us(ms.t));
        REQUIRE(imm_update(m, st, us(ms.t), e).status == num::Status::Ok);
        Vec<6> xc{};
        Mat<6, 6> pc{};
        imm_combine(m, st.mu.data(), st.m.data(), xc, pc);
        double got[21];
        for (int j = 0; j < 3; ++j) got[j] = j < m.n ? pr.cbar[static_cast<std::size_t>(j)] : 0.0;
        for (int j = 0; j < 3; ++j) got[3 + j] = j < m.n ? st.mu[static_cast<std::size_t>(j)] : 0.0;
        for (int a = 0; a < 6; ++a) got[6 + a] = xc.v[a];
        for (int a = 0; a < 6; ++a) got[12 + a] = std::sqrt(pc.m[a][a]);
        const int jca = set == 0 ? 2 : 1;
        got[18] = set == 0 ? st.m[1].x.v[6] : 0.0;
        got[19] = st.m[static_cast<std::size_t>(jca)].x.v[6];
        got[20] = st.m[static_cast<std::size_t>(jca)].x.v[8];
        for (int q = 0; q < 21; ++q) {
          const double ex = ref->v[q];
          double d = 0.0;
          if (q < 6) {
            d = std::fabs(got[q] - ex);                                // mode probabilities: abs
          } else if (q < 12) {
            d = std::fabs(got[q] - ex) / std::max(1.0, std::fabs(ex));  // state: rel, abs below 1
          } else {
            d = ex == 0.0 ? std::fabs(got[q]) : std::fabs(got[q] - ex) / std::fabs(ex);
          }
          INFO("set " << set << " mixing " << mix << " t " << ms.t << " value " << q);
          CHECK(d <= 1e-9);
          worst = std::max(worst, d);
          ++checked;
        }
      }
      INFO("set " << set << " mixing " << mix << ": worst " << worst);
      CHECK_NOFAIL(worst <= 2e-12);   // the agreement measured against trk_ref.py
    }
  }
  CHECK(checked == 24 * 21);
}
