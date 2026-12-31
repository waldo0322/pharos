// SPDX-License-Identifier: MIT
// CH07 rules checked through the TrackManager itself: the 7.10.3 deletion order and boundaries,
// the confirmation variants (TV-TRK-024 numbers), the 7.9.2 / 7.9.4 sample rules, GROUP_RETURNS, the range-only update,
// false alarms ON, the planning functions, other mode sets, the E-NUM paths, the LOOK_END of a
// SEARCH look, IPDA-PDA (with the representative by d2_g, 7.6.7 step 7), the angle-sigma domain, W-CUEDUP, a look of an
// ended track, the planning functions of MEDIAN5 / DESIGN, and
// the gate forms of MDL-TRK-GATE-v1 (the decision, the records under each form, the EQ-07-033 interval of each form)
// with the gate threshold independence of the existence update (REQ-TRK-011, REQ-TRK-013, REQ-TRK-017).
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <set>
#include <span>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "control/plan/expected_snr.hpp"
#include "control/tracker/gate.hpp"
#include "control/trackmgmt/deletion.hpp"
#include "control/trackmgmt/existence.hpp"
#include "control/trackmgmt/track_manager.hpp"
#include "core/errors.hpp"
#include "core/geo/errors.hpp"
#include "core/linalg/linalg.hpp"
#include "core/num/joseph.hpp"
#include "gate_expect.hpp"
#include "tracker_test_util.hpp"

using namespace sim;
using namespace sim::control;

namespace {

struct RecSink final : TrackManagerSink {
  std::vector<std::pair<TrackId, Time>> init_q, confirm_q, host_req;
  std::vector<LookKind> host_kind;
  std::vector<LookOutcome> outcomes;
  std::vector<TrackRecord> recs;
  std::vector<TrackEndRecord> ends;
  std::vector<std::pair<TrackId, EndReason>> hook_deleted;
  std::vector<std::string> warns;
  std::vector<DetectionId> unassoc;
  std::vector<DetectionId> consumed_ids;
  DetectionId last_detection = 0;
  core::records::Assoc last_use{};
  TrackId last_user = 0;
  void detection_use(DetectionId det, core::records::Assoc use, TrackId id, Time) override {
    last_detection = det;
    last_use = use;
    last_user = id;
  }
  std::set<TrackId> running;
  int pdest_updates = 0;
  void enqueue_track_init(TrackId id, Time t) override { init_q.emplace_back(id, t); }
  void enqueue_track_confirm(TrackId id, Time t) override { confirm_q.emplace_back(id, t); }
  void enqueue_hook_track_deleted(TrackId id, EndReason r, Time) override { hook_deleted.emplace_back(id, r); }
  JobId request_host_look(TrackId id, LookKind k, Time t) override {
    host_req.emplace_back(id, t);
    host_kind.push_back(k);
    return static_cast<JobId>(host_req.size());
  }
  void track_record(const TrackRecord& r) override { recs.push_back(r); }
  void track_end(const TrackEndRecord& r) override { ends.push_back(r); }
  void look_outcome(const LookOutcome& o, const LookFacts&) override { outcomes.push_back(o); }
  void unassociated(DetectionId d, JobId, Time) override { unassoc.push_back(d); }
  void consumed(TrackId, DetectionId d, Time) override { consumed_ids.push_back(d); }
  void pdest_update(TrackId, Time, std::int32_t, double, double, std::int64_t) override { ++pdest_updates; }
  void warn(std::string_view w, TrackId, Time) override { warns.emplace_back(w); }
  bool look_running(TrackId id) const override { return running.count(id) != 0; }
  [[nodiscard]] std::vector<TrackRecord> updates() const {
    std::vector<TrackRecord> u;
    for (const TrackRecord& r : recs)
      if (r.kind == TrackRecordKind::UPDATE) u.push_back(r);
    return u;
  }
};

struct Target {
  Vec<3> p0;
  Vec<3> v;
  [[nodiscard]] Vec<3> at(Time t) const {
    const double s = to_seconds(t);
    return Vec<3>{{p0.v[0] + v.v[0] * s, p0.v[1] + v.v[1] * s, p0.v[2] + v.v[2] * s}};
  }
};

ClassId aircraft() {
  ClassId c{};
  std::memcpy(c.name, "aircraft", 9);
  return c;
}

struct Scene {
  tt::FakeRadar radar;
  TrackerConfig cfg;
  std::vector<ClassParams> classes;
  RecSink sink;
  TrackManager tm;
  DetectionId next_det = 1;
  JobId next_job = 100;
  explicit Scene(const TrackerConfig& c, std::uint8_t combine = 0)
      : radar(make_radar(combine)), cfg(c), classes(make_classes()), tm(cfg, radar, classes) {
    tm.connect(sink);
  }
  static tt::FakeRadar make_radar(std::uint8_t combine) {
    tt::FakeRadar r;
    r.combine = combine;
    return r;
  }
  static std::vector<ClassParams> make_classes() {
    ClassParams a{};
    a.id = aircraft();
    return {a};
  }
  core::Detection det(const Target& tg, Time t, int bin, double db = 0.0, double de = 0.0, double snr = 50.0) {
    const geo::Rbe z = geo::enu_to_rbe(radar.geo().site, tg.at(t));
    core::Detection d{};
    d.id = next_det++;
    d.bin = bin;
    d.k_int = 1;
    d.range_m = z.range_m;
    d.snr_lin = snr;
    d.b_rad = z.b_rad + db;
    d.e_rad = z.e_rad + de;
    d.sigma_b_rad = 1.5e-3;
    d.sigma_e_rad = 1.5e-3;
    d.sigma_r_m = 90.0 / std::sqrt(12.0);
    d.t_meas_us = t;
    d.angle_src = core::AngleSource::MONOPULSE;
    return d;
  }
  LookExec look(TrackId id, core::DwellKind kind, Time t0, int k, std::uint8_t combine = 1) {
    LookExec L{};
    L.job = next_job++;
    L.kind = kind;
    L.track = id;
    L.t0_us = t0;
    L.ts_us = t0 + 300;
    L.k = static_cast<std::uint8_t>(k);
    L.combine = combine;
    L.threshold_lin = (combine == 2 && k > 1) ? num::q_inverse(k, 1e-6).eta : -std::log(1e-6);
    const PosCovResult pc = tm.predict_pos_cov(id, L.ts_us);
    for (int i = 0; i < 5; ++i) {
      L.waveform[i] = static_cast<std::int8_t>(i < k ? 8 : 0);
      L.r_hat_m[i] = pc.r_m;
      L.b_hat_rad[i] = pc.b_rad;
      L.e_hat_rad[i] = pc.e_rad;
    }
    return L;
  }
  LookExec search(Time t0, std::uint8_t combine = 1) {
    LookExec S{};
    S.job = next_job++;
    S.kind = core::DwellKind::SEARCH;
    S.track = 0;
    S.t0_us = t0;
    S.ts_us = t0 + 300;
    S.k = 1;
    S.waveform[0] = 8;
    S.threshold_lin = -std::log(1e-6);
    S.combine = combine;
    S.r_hat_m[0] = 80000.0;
    return S;
  }
  // The first INIT look (t_s = t0 + 300 us) of another track, opened by a cue on kOther at t0: a look that is no
  // own look of the tracks of a test and so a source of opportunistic detections (7.6.6).
  LookExec other_look(Time t0) {
    static const Target kOther{Vec<3>{{40000.0, 60000.0, 4000.0}}, Vec<3>{{-150.0, 100.0, 0.0}}};
    tm.on_cue(cue(kOther, t0, 900), t0);
    return look(tm.live_tracks().back(), core::DwellKind::INIT, t0, 1);
  }
  void run(const LookExec& L, const std::vector<std::vector<core::Detection>>& dets) {
    core::LookReturn ret{};
    ret.look_start_us = L.ts_us;
    ret.k = L.k;
    ret.combine = core::Combine::BLAIR_OR;
    for (int i = 0; i < L.k; ++i) {
      ret.dwells[static_cast<std::size_t>(i)].key = DwellKey{L.ts_us + 1000 * i, static_cast<std::uint8_t>(i)};
      ret.dwells[static_cast<std::size_t>(i)].executed = true;
      if (i < static_cast<int>(dets.size())) ret.dwells[static_cast<std::size_t>(i)].det = dets[static_cast<std::size_t>(i)];
    }
    tm.on_look_end(L, ret, L.ts_us + 1000 * L.k);
  }
  void run_nci(const LookExec& L, const std::vector<core::Detection>& look_det) {
    core::LookReturn ret{};
    ret.look_start_us = L.ts_us;
    ret.k = L.k;
    ret.combine = core::Combine::NCI;
    for (int i = 0; i < L.k; ++i) {
      ret.dwells[static_cast<std::size_t>(i)].key = DwellKey{L.ts_us + 1000 * i, static_cast<std::uint8_t>(i)};
      ret.dwells[static_cast<std::size_t>(i)].executed = true;
    }
    ret.look_det = look_det;
    tm.on_look_end(L, ret, L.ts_us + 1000 * L.k);
  }
  core::Cue cue(const Target& tg, Time t, std::uint32_t id) const {
    const geo::Rbe z = geo::enu_to_rbe(radar.geo().site, tg.at(t));
    core::Cue q{};
    q.cue_id = id;
    q.t_us = t;
    q.range_m = z.range_m;
    q.bearing_rad = z.b_rad + 0.004;
    q.elevation_rad = z.e_rad - 0.003;
    q.search_waveform = 8;
    q.class_id = aircraft();
    return q;
  }
};

const Target kT1{Vec<3>{{0.0, 80000.0, 5000.0}}, Vec<3>{{250.0, 0.0, 0.0}}};
const Target kT2{Vec<3>{{40000.0, 60000.0, 4000.0}}, Vec<3>{{-150.0, 100.0, 0.0}}};

// Cue and INIT looks 0.1 s apart until ACQUIRE completes (n_init fixes; two looks under tt::two_look_init).
TrackId start_track(Scene& s, const Target& tg, Time t_cue, std::uint32_t cue_id, int init_looks = 2) {
  s.tm.on_cue(s.cue(tg, t_cue, cue_id), t_cue);
  const TrackId id = s.tm.live_tracks().back();
  for (int n = 0; n < init_looks; ++n) {
    const LookExec L = s.look(id, core::DwellKind::INIT, t_cue + 100000 * n, 1);
    s.run(L, {{s.det(tg, L.ts_us, 10, 0.1e-3 * (n == 0 ? 1.0 : -1.0), -0.1e-3)}});
  }
  return id;
}

// start_track, then `looks` TRACK looks 1 s apart (t_0 = t_cue + 1 s, t_cue + 2 s, ...) with a detection near the
// truth each. The mode covariances settle to their process noise, so that the CT-mode gate is much larger than the
// CV-mode and the combined gates. Every detection is associated under every gate form, so the state is the same for
// every form (EQ-07-064: the update uses every mode).
TrackId mature_track(Scene& s, const Target& tg, Time t_cue, std::uint32_t cue_id, int looks) {
  const TrackId id = start_track(s, tg, t_cue, cue_id);
  for (int n = 0; n < looks; ++n) {
    const LookExec L = s.look(id, core::DwellKind::TRACK, t_cue + 1000000 * (n + 1), 1);
    const double sgn = (n % 2 == 0) ? 1.0 : -1.0;
    s.run(L, {{s.det(tg, L.ts_us, 10, 0.2e-3 * sgn, -0.1e-3 * sgn)}});
    REQUIRE(s.sink.outcomes.back().job_id == L.job);
    REQUIRE(s.sink.outcomes.back().detected);
  }
  return id;
}

bool same_bits(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

// The pair statistics of detection d against the track state c as the manager forms them (EQ-07-032, EQ-07-064).
PairGate expected_gate(const Scene& s, const Track& c, GateForm form, const core::Detection& d) {
  return tt::expected_gate(s.radar.geo().site, c, form, d);
}

// The index of the smallest value, the first one on ties (7.6.7 step 7: bin order).
std::size_t first_min(const std::vector<double>& v) {
  std::size_t k = 0;
  for (std::size_t i = 1; i < v.size(); ++i)
    if (v[i] < v[k]) k = i;
  return k;
}

// The rule token of the RunAbort that f throws, "geo:<rule>" for a geo::DomainError, "" if nothing is thrown.
template <class F>
std::string abort_rule(F&& f) {
  try {
    f();
  } catch (const core::RunAbort& e) {
    return std::string(e.error().rule);
  } catch (const geo::DomainError& e) {
    return std::string("geo:") + e.what();
  }
  return "";
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// D1: 7.2.5, sigma_B and sigma_E not positive finite -> E-NUM, also without a candidate track.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.2.5 detection angle sigmas outside their domain are E-NUM", "[tracker][manager]") {
  const double bad[] = {0.0, -1.5e-3, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()};
  for (const bool far : {false, true}) {
    for (const bool elevation : {false, true}) {
      for (const double sb : bad) {
        TrackerConfig cfg = tt::two_look_init();
        Scene s(cfg);
        const TrackId id = start_track(s, kT1, 1000000, 0);
        const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 1);
        core::Detection d = far ? s.det(kT2, L.ts_us, 40) : s.det(kT1, L.ts_us, 10, 0.2e-3, 0.1e-3);
        (elevation ? d.sigma_e_rad : d.sigma_b_rad) = sb;
        INFO("sigma " << sb << " far " << far << " elevation " << elevation);
        CHECK(abort_rule([&] { s.run(L, {{d}}); }) == "TRK_MEAS_SIGMA");
      }
    }
  }
}

// ---------------------------------------------------------------------------------------------------------------
// 7.2.2 / 7.6.5: a domain_warn detection gives the range component only (IMM update with m = 1).
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.2.2 range-only update of a domain_warn detection", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  const Track before = *s.tm.track(id);
  const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 1);
  core::Detection d = s.det(kT1, L.ts_us, 10, 0.2e-3, 0.1e-3);
  d.range_m += 12.0;
  d.domain_warn = true;
  s.run(L, {{d}});
  const Track* after = s.tm.track(id);
  REQUIRE(after != nullptr);
  const TrackRecord& r = s.sink.recs.back();
  CHECK(r.kind == TrackRecordKind::UPDATE);
  CHECK(r.m_dim == 1);
  // EQ-11-021: the record covers the range alone, the track view keeps the gate statistic over three components.
  CHECK(tt::rel(r.d2, r.nu_first.v[0] * r.nu_first.v[0] / r.s_first.m[0][0]) < 1e-12);
  CHECK(r.d2 < r.det_d2.front());
  CHECK(after->n_hits == before.n_hits + 1);
  CHECK(after->nis_dim == 3);
  CHECK(same_bits(after->nis_last, r.det_d2.front()));
  // meas_last keeps the value of the last ACQUIRE fix (7.6.5).
  REQUIRE(after->meas_last.has_value());
  CHECK(after->meas_last->t_meas_us == before.meas_last->t_meas_us);
  // Reference: per mode N2 update with the range row only.
  const ImmPrediction pr = imm_predict(before.model, before.imm, d.t_meas_us);
  bool same = true;
  for (int j = 0; j < 2; ++j) {
    const std::size_t uj = static_cast<std::size_t>(j);
    const Vec<3> pos{{pr.xm[uj].x.v[0], pr.xm[uj].x.v[1], pr.xm[uj].x.v[2]}};
    const Vec<3> zhat = h_rbe(s.radar.geo().site, pos);
    const Mat<3, 3> hp = h_jac(pos);
    const Mat<1, 1> rr{{{d.sigma_r_m * d.sigma_r_m}}};
    if (j == 0) {
      Vec<6> x{};
      Mat<6, 6> p{};
      Mat<1, 6> h{};
      for (int a = 0; a < 6; ++a) {
        x.v[a] = pr.xm[uj].x.v[a];
        for (int b = 0; b < 6; ++b) p.m[a][b] = pr.xm[uj].p.m[a][b];
      }
      for (int b = 0; b < 3; ++b) h.m[0][b] = hp.m[0][b];
      const num::JosephResult<6, 1> ju = num::joseph_update(x, p, h, rr, Vec<1>{{d.range_m - zhat.v[0]}});
      for (int a = 0; a < 6; ++a) {
        same = same && same_bits(ju.x.v[a], after->imm.m[uj].x.v[a]);
        for (int b = 0; b < 6; ++b) same = same && same_bits(ju.p.m[a][b], after->imm.m[uj].p.m[a][b]);
      }
    } else {
      Vec<7> x{};
      Mat<7, 7> p{};
      Mat<1, 7> h{};
      for (int a = 0; a < 7; ++a) {
        x.v[a] = pr.xm[uj].x.v[a];
        for (int b = 0; b < 7; ++b) p.m[a][b] = pr.xm[uj].p.m[a][b];
      }
      for (int b = 0; b < 3; ++b) h.m[0][b] = hp.m[0][b];
      const num::JosephResult<7, 1> ju = num::joseph_update(x, p, h, rr, Vec<1>{{d.range_m - zhat.v[0]}});
      for (int a = 0; a < 7; ++a) {
        same = same && same_bits(ju.x.v[a], after->imm.m[uj].x.v[a]);
        for (int b = 0; b < 7; ++b) same = same && same_bits(ju.p.m[a][b], after->imm.m[uj].p.m[a][b]);
      }
    }
  }
  CHECK(same);
}

// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("EQ-11-021: a flagged first dwell uses range and a later detection uses angles", "[tracker][manager]") {
  for (int i = 1; i <= 3; ++i) {
    CAPTURE(i);
    Scene s(tt::two_look_init());
    const TrackId id = start_track(s, kT1, 1000000, 0);
    const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 3);
    auto first = s.det(kT1, L.ts_us, 10, i * 0.2e-3, -0.1e-3);
    first.range_m += i * 8.0;
    first.domain_warn = true;
    auto second = s.det(kT1, L.ts_us + 1000, 10, -0.2e-3, i * 0.3e-3);
    second.rho_be = -0.2;
    auto last = s.det(kT1, L.ts_us + 2000, 10);
    last.domain_warn = true;
    const std::size_t n = s.sink.recs.size();
    s.run(L, {{first}, {second}, {last}});
    REQUIRE(s.sink.recs.size() == n + 2);
    CHECK(same_bits(s.sink.outcomes.back().nis, s.sink.recs[n].det_d2.front()));
    CHECK(same_bits(s.tm.view(id)->nis_last, s.sink.recs[n + 1].det_d2.front()));
    const LookExec next = s.look(id, core::DwellKind::TRACK, 3000000, 1);
    s.run(next, {{s.det(kT1, next.ts_us, 10, 0.1e-3, -i * 0.2e-3)}});
    REQUIRE(s.sink.recs.size() == n + 3);
    const auto& range = s.sink.recs[n];
    const auto& angles = s.sink.recs[n + 1];
    const auto& full = s.sink.recs[n + 2];
    REQUIRE(range.m_dim == 1);
    REQUIRE(angles.m_dim == 2);
    REQUIRE(full.m_dim == 3);
    CHECK(tt::rel(range.d2, range.nu_first.v[0] * range.nu_first.v[0] / range.s_first.m[0][0]) < 1e-12);
    CHECK(tt::rel(angles.d2, tt::angle_statistic(angles.nu_first, angles.s_first)) < 1e-12);
    CHECK(same_bits(full.d2, full.det_d2.front()));
  }
}

// ---------------------------------------------------------------------------------------------------------------
// 7.6.5: one group per dwell with detections, one update per group; later groups gate on the new posterior.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.6.5 two measurement-time groups in one BLAIR-OR look", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  const std::size_t n0 = s.sink.recs.size();
  const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 2);
  const core::Detection d0 = s.det(kT1, L.ts_us, 10, 0.3e-3, -0.2e-3);
  const core::Detection d1 = s.det(kT1, L.ts_us + 1000, 10, -0.2e-3, 0.3e-3);
  s.run(L, {{d0}, {d1}});
  REQUIRE(s.sink.recs.size() == n0 + 2);
  const TrackRecord& a = s.sink.recs[n0];
  const TrackRecord& b = s.sink.recs[n0 + 1];
  CHECK(a.m_dim == 3);
  CHECK(b.m_dim == 2);  // FIRST-DWELL: the range was used by the first group
  CHECK(a.t_post_us == d0.t_meas_us);
  CHECK(b.t_post_us == d1.t_meas_us);
  CHECK(!(a.x_pre_pos.v[0] == b.x_pre_pos.v[0]));
  const Track* t = s.tm.track(id);
  REQUIRE(t != nullptr);
  CHECK(t->meas_last->t_meas_us == d0.t_meas_us);
  CHECK(same_bits(a.d2, a.det_d2.front()));
  CHECK(tt::rel(b.d2, tt::angle_statistic(b.nu_first, b.s_first)) < 1e-12);
  CHECK(b.d2 < b.det_d2.front());
  CHECK(same_bits(t->nis_last, b.det_d2.front()));
  CHECK(same_bits(s.sink.outcomes.back().nis, a.d2));  // first_gate of the look
  CHECK(t->pdest.window.back().det);
  // The UPDATE record carries the mode probabilities and the existence probability at the record (CH12 12.8.3).
  CHECK(b.n_modes == 2);
  CHECK(b.has_p);
  CHECK(same_bits(b.mu[0], t->imm.mu[0]));
  // Two dwells with the same measurement time are still two groups: two updates of one detection each, the second
  // at dt = 0 (no update stacks two detections).
  const std::size_t n1 = s.sink.recs.size();
  const LookExec L2 = s.look(id, core::DwellKind::TRACK, 3000000, 2);
  s.run(L2, {{s.det(kT1, L2.ts_us, 10, 0.2e-3, 0.1e-3)}, {s.det(kT1, L2.ts_us, 10, -0.1e-3, 0.2e-3)}});
  REQUIRE(s.sink.recs.size() == n1 + 2);
  CHECK(s.sink.recs[n1].det_ids.size() == 1);
  CHECK(s.sink.recs[n1 + 1].det_ids.size() == 1);
  CHECK(s.sink.recs[n1].m_dim == 3);
  CHECK(s.sink.recs[n1 + 1].m_dim == 2);
  const auto& angles = s.sink.recs[n1 + 1];
  CHECK(tt::rel(angles.d2, tt::angle_statistic(angles.nu_first, angles.s_first)) < 1e-12);
  CHECK(s.sink.recs[n1 + 1].t_post_us == L2.ts_us);
}

// ---------------------------------------------------------------------------------------------------------------
// 7.9.2 / 7.13.2: NCI look and a BLAIR-OR hit look whose first dwell misses.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.9.2 NCI look sample and outcome", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg, 1);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 3, 2);
  core::Detection d = s.det(kT1, L.ts_us, 10, 0.2e-3, 0.1e-3, 77.0);
  d.k_int = 3;
  s.run_nci(L, {d});
  const Track* t = s.tm.track(id);
  REQUIRE(t != nullptr);
  const LookOutcome& o = s.sink.outcomes.back();
  CHECK(o.detected);
  CHECK(o.y_dwell[0] == 77.0);
  CHECK(std::isnan(o.y_dwell[1]));
  CHECK(o.comb == LookCombine::NCI);
  const PdEstSample& smp = t->pdest.window.back();
  CHECK(smp.k_stat == 3);
  CHECK(smp.det);
  CHECK(smp.y == 77.0);
  CHECK(same_bits(smp.eta_stat, L.threshold_lin));
  CHECK(std::isfinite(o.pd_hat_used));
  const LookExec L2 = s.look(id, core::DwellKind::TRACK, 3000000, 3, 2);
  s.run_nci(L2, {});
  CHECK(!s.sink.outcomes.back().detected);
  CHECK(s.tm.track(id)->pdest.miss_run.size() == 1);
  CHECK(s.tm.track(id)->pdest.miss_run.back().k_stat == 3);
}

TEST_CASE("7.9.4 BLAIR-OR hit look with a first-dwell miss: censored sample", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 2);
  s.run(L, {{}, {s.det(kT1, L.ts_us, 10, 0.2e-3, 0.1e-3, 33.0)}});
  const Track* t = s.tm.track(id);
  REQUIRE(t != nullptr);
  const LookOutcome& o = s.sink.outcomes.back();
  CHECK(o.detected);
  CHECK(std::isnan(o.y_dwell[0]));
  CHECK(o.y_dwell[1] == 33.0);
  CHECK(t->consecutive_misses == 0);
  CHECK(t->pdest.miss_run.empty());
  CHECK(!t->pdest.window.back().det);  // censored sample of a hit look
  CHECK(t->pdest.window.back().k_stat == 1);
  CHECK(t->n_snr_hist == 3);
  CHECK(std::isnan(t->snr_hist[2].y[0]));
  CHECK(t->snr_hist[2].y[1] == 33.0);
}

// ---------------------------------------------------------------------------------------------------------------
// TV-TRK-026 through the manager: the 7.10.3 order and the boundaries.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("TV-TRK-026 deletion rules applied by the manager", "[tracker][manager][TV-TRK-026][TST-TRK-022]") {
  {  // COUNT-K at LOOK_END, on the K-th miss
    TrackerConfig cfg = tt::two_look_init();
    cfg.delete_rule = DeleteRule::COUNT_K;
    cfg.count_k = 3;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    int n = 0;
    for (; n < 10 && s.tm.view(id) != nullptr; ++n) s.run(s.look(id, core::DwellKind::TRACK, 2000000 + 500000 * n, 1), {{}});
    CHECK(n == 3);
    REQUIRE(!s.sink.ends.empty());
    CHECK(s.sink.ends.back().reason == EndReason::COUNT_K);
  }
  {  // SCORE at LOOK_END; never at TM_TICK (D8)
    TrackerConfig cfg = tt::two_look_init();
    cfg.delete_rule = DeleteRule::SCORE;
    cfg.score_dl = 3.0;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    double drop = 0.0;
    for (int n = 0; n < 40 && s.tm.view(id) != nullptr; ++n) {
      s.run(s.look(id, core::DwellKind::TRACK, 2000000 + 500000 * n, 1), {{}});
      drop += -std::log(1.0 - s.sink.outcomes.back().pd_hat_used * 0.99);
      if (s.tm.view(id) != nullptr) {
        s.tm.on_tm_tick(2000000 + 500000 * n + 50000);
        CHECK(s.tm.view(id) != nullptr);
      }
    }
    REQUIRE(!s.sink.ends.empty());
    CHECK(s.sink.ends.back().reason == EndReason::SCORE);
    CHECK(drop > 3.0);
  }
  {  // NO-UPDATE at TM_TICK; boundary (t - t_post)/1e6 > T_nu
    TrackerConfig cfg = tt::two_look_init();
    cfg.delete_rule = DeleteRule::NO_UPDATE;
    cfg.no_update_s = 5.0;
    cfg.covguard = false;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    const Time tp = s.tm.view(id)->t_last_update_us;
    s.tm.on_tm_tick(tp + 5000000);
    CHECK(s.tm.view(id) != nullptr);
    s.tm.on_tm_tick(tp + 5000001);
    CHECK(s.tm.view(id) == nullptr);
    CHECK(s.sink.ends.back().reason == EndReason::NO_UPDATE);
  }
  {  // INIT track at TM_TICK: coverage exit only, and no HOOK_TRACK_DELETED
    TrackerConfig cfg = tt::two_look_init();
    Scene s(cfg);
    const Target out{Vec<3>{{0.0, 135000.0, 3000.0}}, Vec<3>{{0.0, 400.0, 0.0}}};  // leaves the range window
    s.tm.on_cue(s.cue(out, 1000000, 0), 1000000);
    const TrackId id = s.tm.live_tracks().back();
    s.tm.on_tm_tick(1050000);
    CHECK(s.tm.view(id) != nullptr);
    const LookExec L = s.look(id, core::DwellKind::INIT, 1100000, 1);
    s.run(L, {{s.det(out, L.ts_us, 10)}});
    for (Time t = 1150000; t < 60000000 && s.tm.view(id) != nullptr; t += 50000) s.tm.on_tm_tick(t);
    REQUIRE(!s.sink.ends.empty());
    CHECK(s.sink.ends.back().reason == EndReason::COVERAGE_EXIT);
    CHECK(s.sink.ends.back().cov_reason == geo::CoverageReason::RangeWindow);
    CHECK(s.sink.hook_deleted.empty());
  }
  {  // D2: EXISTENCE wins over COVARIANCE at LOOK_END (both true after a 40 s gap with lambda = 0.1/s)
    TrackerConfig cfg = tt::two_look_init();
    cfg.lambda_per_s = 0.1;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    s.run(s.look(id, core::DwellKind::TRACK, 41000000, 1), {{}});
    REQUIRE(!s.sink.ends.empty());
    CHECK(s.sink.ends.back().reason == EndReason::EXISTENCE);
    CHECK(s.sink.ends.back().sigma_ang > 1.0);
  }
  {  // a running look skips the track at TM_TICK (D11)
    TrackerConfig cfg = tt::two_look_init();
    Scene s(cfg);
    const TrackId a = start_track(s, kT1, 1000000, 0);
    const TrackId b = start_track(s, kT2, 1500000, 1);
    s.sink.running.insert(a);
    s.tm.on_tm_tick(40000000);   // both covariance guards are true after the long coast
    CHECK(s.tm.view(a) != nullptr);
    CHECK(s.tm.view(b) == nullptr);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// TV-TRK-024 through the manager (7.7.4, 7.7.5, 7.6.6).
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("TV-TRK-024 M-OF-N and EXISTENCE confirmation through the manager", "[tracker][manager][TV-TRK-024][TST-TRK-016]") {
  {
    TrackerConfig cfg = tt::two_look_init();
    cfg.confirm = ConfirmVariant::M_OF_N;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    const Track* t = s.tm.track(id);
    REQUIRE(t != nullptr);
    CHECK(t->status == TrackStatus::INIT);
    CHECK(t->phase == InitPhase::CONFIRMING);
    CHECK(s.tm.init_phase(id) == InitPhase::CONFIRMING);
    CHECK(std::isnan(s.tm.view(id)->p_exist));
    CHECK(s.sink.host_kind.back() == LookKind::CONFIRM);
    LookExec L = s.look(id, core::DwellKind::CONFIRM, 1200000, 1);
    s.run(L, {{s.det(kT1, L.ts_us, 10)}});
    CHECK(s.tm.track(id)->status == TrackStatus::INIT);
    CHECK(std::isnan(s.sink.outcomes.back().pd_hat_used));
    L = s.look(id, core::DwellKind::CONFIRM, 1300000, 1);
    s.run(L, {{}});
    CHECK(s.tm.track(id)->status == TrackStatus::INIT);
    L = s.look(id, core::DwellKind::CONFIRM, 1400000, 1);
    s.run(L, {{s.det(kT1, L.ts_us, 10)}});
    REQUIRE(s.tm.track(id) != nullptr);
    CHECK(s.tm.track(id)->status == TrackStatus::CONFIRMED);
    CHECK(s.tm.init_phase(id) == InitPhase::ACQUIRE);
    CHECK(s.tm.view(id)->p_exist == 1.0 - 1e-12);
    CHECK(s.tm.track(id)->t_p_us == L.ts_us);
    CHECK(s.tm.view(id)->consecutive_misses == 0);
    CHECK(s.sink.confirm_q.back().second == L.ts_us + 1000);
  }
  // EXISTENCE with P_D = DESIGN 0.9: the TV-TRK-024 numbers.
  const auto rel = [](double a, double b) { return std::fabs(a - b) / std::fabs(b); };
  TrackerConfig cfg = tt::two_look_init();
  cfg.confirm = ConfirmVariant::EXISTENCE;
  cfg.p_init = 0.8;
  cfg.pdest = PdEstVariant::DESIGN;
  cfg.pd_design = 0.9;
  {  // pattern 01
    Scene s(cfg);
    const TrackId a = start_track(s, kT1, 1000000, 0);
    CHECK(s.tm.view(a)->p_exist == 0.8);
    LookExec L = s.look(a, core::DwellKind::CONFIRM, 1200000, 1);
    s.run(L, {{}});
    REQUIRE(s.tm.view(a) != nullptr);
    CHECK(rel(s.tm.view(a)->p_exist, 0.3035683057423) <= 1e-12);
    CHECK(s.tm.track(a)->status == TrackStatus::INIT);
    L = s.look(a, core::DwellKind::CONFIRM, 1300000, 1);
    s.run(L, {{s.det(kT1, L.ts_us, 10)}});
    CHECK(s.tm.track(a)->status == TrackStatus::CONFIRMED);
  }
  {  // pattern 00: INIT_FAIL, no hook
    Scene s(cfg);
    const TrackId a = start_track(s, kT1, 1000000, 0);
    s.run(s.look(a, core::DwellKind::CONFIRM, 1200000, 1), {{}});
    s.run(s.look(a, core::DwellKind::CONFIRM, 1300000, 1), {{}});
    CHECK(s.tm.view(a) == nullptr);
    REQUIRE(!s.sink.ends.empty());
    CHECK(s.sink.ends.back().reason == EndReason::INIT_FAIL);
    CHECK(rel(s.sink.ends.back().p_exist, 0.04535399714133) <= 1e-12);
    CHECK(s.sink.hook_deleted.empty());
  }
  {  // opportunistic detection at +0.05 s raises p but does not confirm; then a miss and a hit
    Scene s(cfg);
    const TrackId a = start_track(s, kT1, 1000000, 0);
    const LookExec S = s.other_look(1150000);
    s.run(S, {{s.det(kT1, S.ts_us, 10)}});
    CHECK(rel(s.tm.view(a)->p_exist, 0.999999999999) <= 1e-12);
    CHECK(s.tm.view(a)->n_opp == 1);
    LookExec L = s.look(a, core::DwellKind::CONFIRM, 1200000, 1);
    s.run(L, {{}});
    CHECK(rel(s.tm.view(a)->p_exist, 0.9997706345862) <= 1e-12);
    CHECK(s.tm.track(a)->status == TrackStatus::INIT);
    L = s.look(a, core::DwellKind::CONFIRM, 1300000, 1);
    s.run(L, {{s.det(kT1, L.ts_us, 10)}});
    CHECK(s.tm.track(a)->status == TrackStatus::CONFIRMED);
    CHECK(s.tm.view(a)->p_exist == 1.0 - 1e-12);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// False alarms ON, GNN: existence detection update with the first gate record (EQ-07-044, EQ-07-036); n_t = k.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("EQ-07-044 existence update with false alarms ON (GNN), k = 1 and k = 3", "[tracker][manager]") {
  // N_z of the GNN case: N(nu_c; 0, S_c) under COMBINED (here with the reference gate: the pinned value,
  // bit for bit) and N-bar = sum_j mu-_j N(nu_j; 0, S_j) under the default MODE-UNION (7.8 EQ-07-044).
  for (const bool mode_gate : {false, true}) {
    for (const int k : {1, 3}) {
      TrackerConfig cfg = mode_gate ? tt::two_look_init() : tt::legacy_gate(tt::two_look_init());
      cfg.false_alarms_on = true;
      cfg.p0 = 0.9;
      Scene s(cfg);
      const TrackId id = start_track(s, kT1, 1000000, 0);
      REQUIRE(s.tm.view(id) != nullptr);
      CHECK(s.tm.view(id)->p_exist == 0.9);
      const Track before = *s.tm.track(id);
      const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, k);
      const core::Detection d = s.det(kT1, L.ts_us, 10, 0.4e-3, -0.3e-3);
      std::vector<std::vector<core::Detection>> dd(static_cast<std::size_t>(k));
      dd[0].push_back(d);
      s.run(L, dd);
      const ImmPrediction pr = imm_predict(before.model, before.imm, d.t_meas_us);
      const Vec<3> pos{{pr.xc.v[0], pr.xc.v[1], pr.xc.v[2]}};
      const GateEval ge = gate_eval(h_rbe(s.radar.geo().site, pos), h_jac(pos), pr.pc, detection_meas(d));
      double nbar = 0.0;
      REQUIRE(before.model.n == 2);
      for (int j = 0; j < before.model.n; ++j) {
        const ModeEst& xm = pr.xm[static_cast<std::size_t>(j)];
        const Vec<3> pj{{xm.x.v[0], xm.x.v[1], xm.x.v[2]}};
        Mat<6, 6> p6{};
        for (int a = 0; a < 6; ++a)
          for (int b = 0; b < 6; ++b) p6.m[a][b] = xm.p.m[a][b];
        const GateEval gj = gate_eval(h_rbe(s.radar.geo().site, pj), h_jac(pj), p6, detection_meas(d));
        nbar = nbar + pr.cbar[static_cast<std::size_t>(j)] * gauss_density(gj);
      }
      CHECK(nbar != gauss_density(ge));
      const double km_b = 48.0 * std::cos(L.b_hat_rad[0]);
      const double km_e = 48.0 * std::cos(L.e_hat_rad[0] - s.radar.face_tilt_rad());
      const FaDensity fa = fa_density(1, L.threshold_lin, 90.0, geo::wrap_pi(d.b_rad - L.b_hat_rad[0]),
                                      d.e_rad - L.e_hat_rad[0], km_b, km_e);
      const double pd = s.sink.outcomes.back().pd_hat_used;
      const ExistParams ep{cfg.lambda_per_s, cfg.tau_del};
      double p = 0.9;
      Time tp = before.t_p_us;
      p = exist_propagate(p, tp, L.ts_us, ep);
      const double n_z = mode_gate ? nbar : gauss_density(ge);
      p = exist_hit_fa_on(p, dbar_gnn(pd, cfg.exist_pg, n_z, static_cast<double>(k), fa.rho));
      INFO("k " << k << " mode gate " << mode_gate);
      CHECK(same_bits(s.tm.view(id)->p_exist, p));
    }
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Planning functions (7.13.3).
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.13.3 planning functions through the manager", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  for (int n = 2; n <= 6; ++n) {
    const LookExec L = s.look(id, core::DwellKind::TRACK, Time{1000000} * n, 1);
    s.run(L, {{s.det(kT1, L.ts_us, 10, 0.5e-3 * std::sin(n), 0.4e-3 * std::cos(n), 40.0 + n)}});
  }
  const Track* t = s.tm.track(id);
  REQUIRE(t != nullptr);
  const std::size_t warns0 = s.sink.warns.size();
  const Time tq = 6500000;
  const PredictResult pr = s.tm.predict_state(id, tq);
  const geo::Rbe rbe = geo::enu_to_rbe(s.radar.geo().site, Vec<3>{{pr.x_pred.v[0], pr.x_pred.v[1], pr.x_pred.v[2]}});
  const double g = snr_scale(s.radar, 8, rbe.range_m, rbe.b_rad, rbe.e_rad);
  const SnrPlan sp = s.tm.expected_snr_db(id, 8, 3, tq);
  CHECK(sp.status == PlanStatus::OK);
  CHECK(same_bits(sp.snr1_db, t->pdest.u_hat_db + 10.0 * std::log10(g)));
  CHECK(same_bits(sp.snrk_db, sp.snr1_db + 10.0 * std::log10(3.0)));
  // Status order: NO_TRACK before BAD_ARGUMENT.
  CHECK(s.tm.expected_snr_db(99, 8, 0, tq).status == PlanStatus::NO_TRACK);
  CHECK(s.tm.expected_snr_db(id, 8, 0, tq).status == PlanStatus::BAD_ARGUMENT);
  CHECK(s.tm.expected_snr_db(id, 8, 6, tq).status == PlanStatus::BAD_ARGUMENT);  // FakeRadar max_dwells = 5
  CHECK(s.tm.expected_snr_db(id, 9, 1, tq).status == PlanStatus::BAD_ARGUMENT);
  const PlanPd plan(cfg.fluct);
  const double pd_mle = plan.pd(std::pow(10.0, t->pdest.u_hat_db / 10.0) * g, 2, s.radar.threshold_lin(2), LookCombine::BLAIR_OR).pd;
  const double pd_lb = plan.pd(std::pow(10.0, t->pdest.u_lb_db / 10.0) * g, 2, s.radar.threshold_lin(2), LookCombine::BLAIR_OR).pd;
  CHECK(same_bits(s.tm.plan_pd(id, 8, 2, tq, 0), pd_mle));
  CHECK(same_bits(s.tm.plan_pd(id, 8, 2, tq, 1), pd_lb));
  CHECK(std::isnan(s.tm.plan_pd(id, 8, 2, tq, 2)));
  CHECK(std::isnan(s.tm.plan_pd(99, 8, 2, tq, 0)));
  // A backward query returns the posterior unchanged (7.12.2) and records no W-BACKPRED (pure).
  const TrackView* v = s.tm.view(id);
  const PredictResult back = s.tm.predict_state(id, v->t_last_update_us - 5);
  bool eq = true;
  for (int a = 0; a < 6; ++a) {
    eq = eq && same_bits(back.x_pred.v[a], v->x_upd.v[a]);
    for (int b = 0; b < 6; ++b) eq = eq && same_bits(back.p_pred.m[a][b], v->p_upd.m[a][b]);
  }
  for (int j = 0; j < 2; ++j) eq = eq && same_bits(back.mu_pred[j], v->mu[j]);
  CHECK(eq);
  CHECK(s.sink.warns.size() == warns0);
  // EQ-07-062
  const ImmPrediction ip = imm_predict(t->model, t->imm, tq);
  const double w = ip.xm[1].x.v[6];
  const Vec<3> acc = s.tm.accel_estimate(id, tq);
  CHECK(same_bits(acc.v[0], 0.0 + ip.cbar[0] * 0.0 + ip.cbar[1] * (-w * ip.xm[1].x.v[4])));
  CHECK(same_bits(acc.v[1], 0.0 + ip.cbar[0] * 0.0 + ip.cbar[1] * (w * ip.xm[1].x.v[3])));
  CHECK(acc.v[2] == 0.0);
}

TEST_CASE("MEDIAN5 / DESIGN: the planning functions are defined", "[tracker][manager]") {
  for (const PdEstVariant var : {PdEstVariant::MEDIAN5, PdEstVariant::DESIGN}) {
    TrackerConfig cfg = tt::two_look_init();
    cfg.pdest = var;
    cfg.pd_design = 0.9;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    for (int n = 2; n <= 6; ++n) {
      const LookExec L = s.look(id, core::DwellKind::TRACK, Time{1000000} * n, 1);
      s.run(L, {{s.det(kT1, L.ts_us, 10, 0.0, 0.0, 40.0 + n)}});
    }
    INFO("variant " << static_cast<int>(var));
    CHECK(s.tm.expected_snr_db(id, 8, 1, 6500000).status == PlanStatus::OK);
    const double mle = s.tm.plan_pd(id, 8, 1, 6500000, 0);
    const double lb = s.tm.plan_pd(id, 8, 1, 6500000, 1);
    CHECK(std::isfinite(mle));
    CHECK(mle > lb);
    CHECK(s.sink.pdest_updates > 0);
    if (var == PdEstVariant::DESIGN) CHECK(s.tm.view(id)->pd_hat == 0.9);   // the existence P_D stays the variant's
  }
}

// ---------------------------------------------------------------------------------------------------------------
// 7.1.2 / 7.13.1 view fields; 7.6.5 / 7.6.6 opportunistic bookkeeping.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.13.1 view fields and 7.6.6 opportunistic bookkeeping", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  cfg.delete_rule = DeleteRule::SCORE;
  Scene s(cfg);
  const TrackId a = start_track(s, kT1, 1000000, 0);
  const LookExec L = s.look(a, core::DwellKind::TRACK, 2000000, 1);
  s.run(L, {{s.det(kT1, L.ts_us, 10, 0.2e-3, 0.1e-3)}});
  const TrackView* v = s.tm.view(a);
  REQUIRE(v != nullptr);
  CHECK(v->t_last_look_us == L.ts_us);                                          // t_s of the own look
  CHECK(v->b_bs_upd_rad == v->b_upd_rad);
  CHECK(v->e_bs_upd_rad == v->e_upd_rad - s.radar.face_tilt_rad());             // broadside elevation e - e_b
  const MeasLast own = *v->meas_last;
  // Two misses raise the score drop; an opportunistic detection sets it to 0 and ends the miss run (7.6.6), and
  // leaves meas_last (own looks only, 7.6.5) and n_looks alone.
  s.run(s.look(a, core::DwellKind::TRACK, 2500000, 1), {{}});
  s.run(s.look(a, core::DwellKind::TRACK, 3000000, 1), {{}});
  REQUIRE(s.tm.track(a) != nullptr);
  CHECK(s.tm.track(a)->score_drop > 0.0);
  CHECK(s.tm.track(a)->consecutive_misses == 2);
  const int looks = s.tm.view(a)->n_looks;
  const LookExec S = s.other_look(3200000);
  s.run(S, {{s.det(kT1, S.ts_us, 10)}});
  const Track* t = s.tm.track(a);
  REQUIRE(t != nullptr);
  CHECK(t->score_drop == 0.0);
  CHECK(t->consecutive_misses == 0);
  CHECK(t->n_opp == 1);
  CHECK(t->n_looks == looks);
  CHECK(t->t_last_look_us == 3000300);
  REQUIRE(t->meas_last.has_value());
  CHECK(t->meas_last->t_meas_us == own.t_meas_us);
  CHECK(t->pdest.miss_run.empty());
}

// ---------------------------------------------------------------------------------------------------------------
// W-CUEDUP; a look whose track ended meanwhile.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.7.2 W-CUEDUP for a cue on a live track", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId a = start_track(s, kT1, 1000000, 0);
  s.tm.on_cue(s.cue(kT1, 1300000, 1), 1300000);
  CHECK(s.tm.live_tracks().back() == a + 1);
  int dup = 0;
  for (const std::string& w : s.sink.warns) dup += (w == "W-CUEDUP") ? 1 : 0;
  CHECK(dup == 1);
  s.tm.on_cue(s.cue(kT2, 1400000, 2), 1400000);   // another target: no warning
  dup = 0;
  for (const std::string& w : s.sink.warns) dup += (w == "W-CUEDUP") ? 1 : 0;
  CHECK(dup == 1);
}

TEST_CASE("OWN-ECHO restricts acquisition and tracking to the scheduled track", "[tracker][manager][REQ-RAD-038]") {
  using A = core::records::Assoc;
  const Target neighbor{Vec<3>{{0.0, 80000.0, 5000.0}}, Vec<3>{}};
  for (const bool pda : {false, true}) {
    for (const bool acquire : {false, true}) {
      for (const bool overlap : {false, true}) {
        for (const bool own : {false, true}) {
          CAPTURE(pda, acquire, overlap, own);
          TrackerConfig cfg = tt::two_look_init();
          cfg.own_echo = own;
          if (pda) {
            cfg.assoc = AssocVariant::IPDA_PDA;
            cfg.false_alarms_on = true;
            cfg.opportunistic = false;
          }
          Scene s(cfg);
          const TrackId b = start_track(s, neighbor, 1000000, 0);
          // In the overlap case the detection is at B, offset in range from A.
          Target scheduled = overlap ? neighbor : kT2;
          if (overlap) scheduled.p0.v[1] += acquire ? 30.0 : 150.0;
          const TrackId a = start_track(s, scheduled, 1500000, 1, acquire ? 0 : 2);
          REQUIRE(s.tm.view(a) != nullptr);
          REQUIRE(s.tm.view(a)->status == (acquire ? TrackStatus::INIT : TrackStatus::CONFIRMED));
          const auto before = *s.tm.view(b);
          const auto L = s.look(a, acquire ? core::DwellKind::INIT : core::DwellKind::TRACK,
                                acquire ? 1500000 : 3000000, 1);
          const auto d = s.det(neighbor, L.ts_us, 10);
          s.sink.unassoc.clear();
          s.sink.consumed_ids.clear();
          s.run(L, {{d}});
          const auto& o = s.sink.outcomes.back();
          // PDA reserves A's gate set before GNN, except in acquisition.
          const bool hit = overlap && (own || (pda && !acquire));
          const bool to_b = !own && !hit;
          const bool opportunistic = to_b && !pda;
          CHECK(o.track_id == a);
          CHECK(o.detected == hit);
          CHECK(o.consecutive_misses_after == (hit ? 0 : 1));
          CHECK(o.n_opp_updates == (opportunistic ? 1 : 0));
          CHECK(s.sink.last_detection == d.id);
          const A use = hit ? A::OWN : opportunistic ? A::OPPORTUNISTIC : to_b ? A::CONSUMED : A::NO_ASSOC;
          CHECK(s.sink.last_use == use);
          CHECK(s.sink.last_user == (hit ? a : to_b ? b : 0));
          CHECK(s.sink.unassoc == (own && !overlap ? std::vector{d.id} : std::vector<DetectionId>{}));
          CHECK(s.sink.consumed_ids == (to_b && pda ? std::vector{d.id} : std::vector<DetectionId>{}));
          const auto& after = *s.tm.view(b);
          CHECK(after.n_opp == before.n_opp + (opportunistic ? 1 : 0));
          CHECK(after.n_looks == before.n_looks);
          CHECK(after.n_hits == before.n_hits);
          CHECK(after.consecutive_misses == before.consecutive_misses);
          CHECK(after.t_last_update_us == (opportunistic ? L.ts_us : before.t_last_update_us));
        }
      }
    }
  }
}

TEST_CASE("A LOOK_END whose track ended is processed without an own track", "[tracker][manager][REQ-RAD-038]") {
  TrackerConfig cfg = tt::two_look_init();
  SECTION("SUPERPOSE-ALL") { cfg.own_echo = false; }
  SECTION("OWN-ECHO") { cfg.own_echo = true; }
  Scene s(cfg);
  const TrackId a = start_track(s, kT1, 1000000, 0);
  const TrackId b = start_track(s, kT2, 1500000, 1);
  const LookExec L = s.look(a, core::DwellKind::TRACK, 3000000, 1);
  s.tm.terminate_by_policy(a, EndReason::SHED, 3000100);   // the look is running
  const std::size_t un0 = s.sink.unassoc.size();
  const std::size_t out0 = s.sink.outcomes.size();
  const std::size_t hooks0 = s.sink.hook_deleted.size();
  const Target stray{Vec<3>{{-30000.0, 70000.0, 2000.0}}, Vec<3>{{0.0, 0.0, 0.0}}};
  s.run(L, {{s.det(kT2, L.ts_us, 10), s.det(stray, L.ts_us, 40)}});
  REQUIRE(s.tm.view(b) != nullptr);
  CHECK(s.tm.view(b)->n_opp == (cfg.own_echo ? 0 : 1));
  CHECK(s.sink.unassoc.size() == un0 + (cfg.own_echo ? 2 : 1));
  CHECK(s.sink.outcomes.size() == out0);           // no LookOutcome
  CHECK(s.sink.hook_deleted.size() == hooks0);
}

// ---------------------------------------------------------------------------------------------------------------
// Mode sets CV-CT-CA, CV-CA and CV with DWNA and CWNA.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("Other mode sets through the manager", "[tracker][manager]") {
  for (const ModeSet ms : {ModeSet::CV_CT_CA, ModeSet::CV_CA, ModeSet::CV}) {
    for (const NoiseTime nt : {NoiseTime::DWNA, NoiseTime::CWNA}) {
      TrackerConfig cfg = tt::two_look_init();
      cfg.mode_set = ms;
      cfg.noise = nt;
      cfg.single_cv_sigma_mps2 = 10.0;
      Scene s(cfg);
      const std::string r = abort_rule([&] {
        const TrackId id = start_track(s, kT1, 1000000, 0);
        for (int n = 2; n <= 10; ++n) {
          const LookExec L = s.look(id, core::DwellKind::TRACK, Time{1000000} * n, 1);
          s.run(L, {{s.det(kT1, L.ts_us, 10, 0.5e-3 * std::sin(n), 0.4e-3 * std::cos(n))}});
        }
      });
      INFO("mode set " << static_cast<int>(ms) << " noise " << static_cast<int>(nt));
      CHECK(r.empty());
      const TrackView* v = s.tm.view(1);
      REQUIRE(v != nullptr);
      const Vec<3> truth = kT1.at(v->t_last_update_us);
      double err = 0.0;
      for (int a = 0; a < 3; ++a) err = std::fmax(err, std::fabs(v->x_upd.v[a] - truth.v[a]));
      double musum = 0.0;
      for (int j = 0; j < v->n_modes; ++j) musum += v->mu[j];
      CHECK(v->n_hits == 11);
      CHECK(err < 300.0);
      CHECK(std::fabs(musum - 1.0) < 1e-12);
      if (ms == ModeSet::CV) {
        CHECK(v->mu[0] == 1.0);
        CHECK(std::isnan(v->mu[1]));
        CHECK(s.tm.accel_estimate(1, v->t_last_update_us + 500000).v[0] == 0.0);
      }
    }
  }
}

// ---------------------------------------------------------------------------------------------------------------
// E-NUM paths: out-of-sequence measurement (7.12.2), IPDA-PDA with a BLAIR-OR k >= 2 own look (7.6.7 step 1).
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("7.12.2 an out-of-sequence measurement is E-NUM, after W-BACKPRED of the gating prediction", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 1);
  s.run(L, {{s.det(kT1, L.ts_us, 10)}});
  L = s.look(id, core::DwellKind::TRACK, 3000000, 1);
  core::Detection d = s.det(kT1, 1900000, 10);  // t_meas before t_post
  d.range_m = geo::enu_to_rbe(s.radar.geo().site, kT1.at(2000300)).range_m;
  CHECK(abort_rule([&] { s.run(L, {{d}}); }) == "TRK_OOSM");
  REQUIRE(!s.sink.warns.empty());
  CHECK(s.sink.warns.back() == "W-BACKPRED");
}

// ---------------------------------------------------------------------------------------------------------------
// SEARCH looks (7.1.3): search is time occupancy only and a SEARCH look does not call on_look_end; a call is a defect
// of the caller (E-RES INTERNAL), and it changes no track.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("A SEARCH look does not reach on_look_end", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId a = start_track(s, kT1, 1000000, 0);
  const TrackView before = *s.tm.view(a);
  const LookExec S = s.search(2000000);
  CHECK(abort_rule([&] { s.run(S, {{s.det(kT1, S.ts_us, 10)}}); }) == "INTERNAL");
  const TrackView* v = s.tm.view(a);
  REQUIRE(v != nullptr);
  CHECK(v->n_opp == before.n_opp);
  CHECK(v->t_last_update_us == before.t_last_update_us);
  CHECK(s.tm.live_tracks().size() == 1);
}

// ---------------------------------------------------------------------------------------------------------------
// IPDA-PDA (7.6.7, experimental) through the manager.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("An IPDA-PDA look", "[tracker][manager]") {
  {
    TrackerConfig cfg = tt::two_look_init();
    cfg.assoc = AssocVariant::IPDA_PDA;
    cfg.false_alarms_on = true;
    cfg.opportunistic = false;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    const std::size_t rec0 = s.sink.recs.size();
    const std::size_t un0 = s.sink.unassoc.size();
    const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 1);
    const core::Detection d1 = s.det(kT1, L.ts_us, 10, 0.4e-3, -0.3e-3, 60.0);
    core::Detection d2 = s.det(kT1, L.ts_us, 12, -1.2e-3, 0.9e-3, 20.0);
    d2.range_m += 45.0;
    const core::Detection far = s.det(kT2, L.ts_us, 40);
    CHECK(abort_rule([&] { s.run(L, {{d1, d2, far}}); }).empty());
    REQUIRE(s.sink.recs.size() == rec0 + 1);
    const TrackRecord& rec = s.sink.recs.back();
    REQUIRE(rec.det_ids.size() == 2);
    REQUIRE(rec.det_d2g.size() == 2);
    CHECK(rec.m_dim == 3);
    // 7.6.7 step 7: the representative is the gate-set detection with the smallest d2_g (bin order on ties); the
    // record, LookOutcome.nis and nis_last take its d2_c.
    const std::size_t irep = first_min(rec.det_d2g);
    CHECK(same_bits(rec.d2, rec.det_d2[irep]));
    CHECK(same_bits(s.tm.view(id)->nis_last, rec.det_d2[irep]));
    CHECK(s.sink.unassoc.size() - un0 == 1);
    const LookOutcome& o = s.sink.outcomes.back();
    CHECK(o.detected);
    CHECK(same_bits(o.nis, rec.det_d2[irep]));
    const double yrep = irep == 0 ? 60.0 : 20.0;
    CHECK(o.y_dwell[0] == yrep);
    CHECK(s.tm.track(id)->pdest.window.back().y == yrep);
    CHECK(o.p_exist_after > 0.9);
    double musum = 0.0;
    for (int j = 0; j < 2; ++j) musum += s.tm.view(id)->mu[j];
    CHECK(std::fabs(musum - 1.0) < 1e-12);
    const LookExec L2 = s.look(id, core::DwellKind::TRACK, 3000000, 2);
    CHECK(abort_rule([&] { s.run(L2, {{}, {}}); }) == "TRK_PDA_LOOK");
  }
  // MODE-UNION, two gate-set detections whose d2_g order and d2_c order differ, on a track whose CT-mode gate is much
  // larger in range than the combined one: B (bin 10, offset in bearing) has the smaller d2_c, A (bin 12, offset in
  // range) the smaller d2_g. The representative is A.
  {
    TrackerConfig cfg = tt::two_look_init();
    cfg.assoc = AssocVariant::IPDA_PDA;
    cfg.false_alarms_on = true;
    cfg.opportunistic = false;
    REQUIRE(cfg.gate_form == GateForm::MODE_UNION);
    Scene s(cfg);
    const TrackId id = mature_track(s, kT1, 1000000, 0, 8);
    const Track c = *s.tm.track(id);
    REQUIRE(c.model.n == 2);
    const LookExec L = s.look(id, core::DwellKind::TRACK, 11000000, 1);
    const tt::RangePreds rp = tt::range_preds(s.radar.geo().site, c, L.ts_us);
    const auto at_pred = [&](int bin, double dr, double db, double snr) {
      core::Detection d = s.det(kT1, L.ts_us, bin, 0.0, 0.0, snr);
      d.range_m = rp.zhat_c.v[0] + dr;
      d.b_rad = rp.zhat_c.v[1] + db;
      d.e_rad = rp.zhat_c.v[2];
      return d;
    };
    // A: the range offset where d2_c first exceeds 9; B: the smallest bearing offset with d2_g above twice A's.
    core::Detection a{};
    PairGate ga{};
    for (int n = 1; n <= 100000; ++n) {
      a = at_pred(12, 0.01 * n, 0.0, 60.0);
      ga = expected_gate(s, c, GateForm::MODE_UNION, a);
      if (ga.comb.d2 > 9.0) break;
    }
    REQUIRE(ga.comb.d2 > 9.0);
    REQUIRE(ga.d2_g < 16.0);
    core::Detection b{};
    PairGate gb{};
    for (int n = 1; n <= 100000; ++n) {
      b = at_pred(10, 0.0, 1e-7 * n, 20.0);
      gb = expected_gate(s, c, GateForm::MODE_UNION, b);
      if (gb.d2_g > 2.0 * ga.d2_g) break;
    }
    INFO("A d2_c " << ga.comb.d2 << " d2_g " << ga.d2_g << " B d2_c " << gb.comb.d2 << " d2_g " << gb.d2_g);
    REQUIRE(gb.d2_g > 2.0 * ga.d2_g);
    REQUIRE(gb.d2_g < 16.0);
    REQUIRE(gb.comb.d2 < ga.comb.d2);   // the d2_c order picks B, the d2_g order picks A
    b.id = s.next_det++;
    a.id = s.next_det++;
    const std::size_t rec0 = s.sink.recs.size();
    CHECK(abort_rule([&] { s.run(L, {{b, a}}); }).empty());
    REQUIRE(s.sink.recs.size() == rec0 + 1);
    const TrackRecord& rec = s.sink.recs.back();
    REQUIRE(rec.det_ids.size() == 2);
    CHECK(rec.det_ids[0] == b.id);
    CHECK(rec.det_ids[1] == a.id);
    CHECK(same_bits(rec.det_d2[0], gb.comb.d2));
    CHECK(same_bits(rec.det_d2[1], ga.comb.d2));
    CHECK(same_bits(rec.det_d2g[0], gb.d2_g));
    CHECK(same_bits(rec.det_d2g[1], ga.d2_g));
    CHECK(first_min(rec.det_d2g) == 1);
    CHECK(first_min(rec.det_d2) == 0);
    CHECK(same_bits(rec.d2, ga.comb.d2));
    CHECK(same_bits(s.tm.view(id)->nis_last, ga.comb.d2));
    const LookOutcome& o = s.sink.outcomes.back();
    REQUIRE(o.job_id == L.job);
    CHECK(o.detected);
    CHECK(same_bits(o.nis, ga.comb.d2));
    CHECK(o.y_dwell[0] == 60.0);
    CHECK(s.tm.track(id)->pdest.window.back().y == 60.0);
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Records and times of TRACK_INIT and TRACK_CONFIRM (CH12 12.8.4).
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("TRACK_INIT and TRACK_CONFIRM records are made at their queue items", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  s.tm.on_cue(s.cue(kT1, 1000000, 7), 1000000);
  const TrackId id = s.tm.live_tracks().back();
  CHECK(s.sink.recs.empty());
  s.tm.on_track_init(id, 1000000);
  REQUIRE(s.sink.recs.size() == 1);
  CHECK(s.sink.recs[0].kind == TrackRecordKind::INIT);
  CHECK(s.sink.recs[0].source_id == 7);
  for (int n = 0; n < 2; ++n) {
    const LookExec L = s.look(id, core::DwellKind::INIT, 1000000 + 100000 * n, 1);
    s.run(L, {{s.det(kT1, L.ts_us, 10)}});
  }
  // In the confirming LOOK_END: the INIT_STATE record and the evaluator's TRACK_CONFIRM, no CONFIRM record yet.
  const auto count = [&](TrackRecordKind k) {
    int n = 0;
    for (const TrackRecord& r : s.sink.recs) n += (r.kind == k) ? 1 : 0;
    return n;
  };
  CHECK(count(TrackRecordKind::INIT_STATE) == 1);
  CHECK(count(TrackRecordKind::CONFIRM_DECIDED) == 1);
  CHECK(count(TrackRecordKind::CONFIRM) == 0);
  REQUIRE(s.sink.confirm_q.size() == 1);
  s.tm.on_track_confirm(id, s.sink.confirm_q[0].second);
  CHECK(count(TrackRecordKind::CONFIRM) == 1);
  CHECK(s.sink.recs.back().kind == TrackRecordKind::CONFIRM);
  CHECK(s.sink.recs.back().p_exist == 1.0 - 1e-12);
  CHECK(s.sink.recs.back().proc_us == s.sink.confirm_q[0].second);
  // The ACQUIRE fixes are UPDATE records with the fix time as t_post.
  bool fix_seen = false;
  for (const TrackRecord& r : s.sink.recs)
    if (r.kind == TrackRecordKind::UPDATE && r.ls_fix) {
      fix_seen = true;
      CHECK(r.t_post_us == r.proc_us - 1000);   // t_s of the look; the look ends one dwell later
    }
  CHECK(fix_seen);
}

// ---------------------------------------------------------------------------------------------------------------
// EQ-07-058 at termination with an angle-dependent beamwidth: b and e - e_b, clipped (7.0.1, 7.10.2).
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("EQ-07-058 sigma_ang of a TRACK_DELETE record uses the clipped broadside angles", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  s.radar.bw_by_angle = true;
  const TrackId id = start_track(s, kT1, 1000000, 0);
  const Time t = 9000000;
  const PosCovResult pc = s.tm.predict_pos_cov(id, t);
  s.tm.terminate_by_policy(id, EndReason::SHED, t);
  REQUIRE(!s.sink.ends.empty());
  const double tb = s.radar.beamwidth_rad(0, true, clip_broadside(pc.b_rad));
  const double te = s.radar.beamwidth_rad(1, true, clip_broadside(pc.e_rad - s.radar.face_tilt_rad()));
  const CovGuard g = cov_guard(pc.s_rbe, tb, te, cfg.covguard_factor, 2.0 * s.radar.track_gate_half_m());
  CHECK(same_bits(s.sink.ends.back().sigma_ang, g.sigma_ang));
  CHECK(same_bits(s.sink.ends.back().sigma_r_m, g.sigma_r_m));
  CHECK(same_bits(s.sink.ends.back().b_rad, pc.b_rad));
  // With the angle-independent stand-in the value differs, so the angle argument is what the check pins.
  const CovGuard flat = cov_guard(pc.s_rbe, 0.02775, 0.02800, cfg.covguard_factor, 2.0 * s.radar.track_gate_half_m());
  CHECK(!same_bits(flat.sigma_ang, g.sigma_ang));
}

// ---------------------------------------------------------------------------------------------------------------
// MDL-TRK-GATE-v1 through the manager (7.6, EQ-07-064, REQ-TRK-011): the gate statistic of the run's form decides,
// the records keep d2_c, the deciding mode goes with d2_g into the update record, the IMM update uses every mode.
// ---------------------------------------------------------------------------------------------------------------
TEST_CASE("MDL-TRK-GATE-v1 forms through the manager: a detection between the combined and the mode gates",
          "[tracker][manager][MDL-TRK-GATE-v1][TST-TRK-011]") {
  // The bearing offset of a detection that is outside the combined gate (d2_c > 16) and inside the MODE-UNION and
  // COMMON-MAX gates. The track state is the same for every form: the INIT looks gate on one prediction.
  double db_found = std::numeric_limits<double>::quiet_NaN();
  {
    TrackerConfig cfg = tt::two_look_init();
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    const Track c = *s.tm.track(id);
    const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 1);
    for (int n = 1; n <= 20000 && std::isnan(db_found); ++n) {
      const double db = 2e-6 * n;
      const core::Detection d = s.det(kT1, L.ts_us, 10, db, 0.0);
      const PairGate gu = expected_gate(s, c, GateForm::MODE_UNION, d);
      const PairGate gc = expected_gate(s, c, GateForm::COMMON_MAX, d);
      if (gu.comb.d2 > 16.0 && gu.d2_g <= 16.0 && gc.d2_g <= 16.0) db_found = db;
    }
  }
  REQUIRE(!std::isnan(db_found));
  for (const GateForm form : {GateForm::COMBINED, GateForm::MODE_UNION, GateForm::COMMON_MAX}) {
    INFO("form " << static_cast<int>(form));
    TrackerConfig cfg = tt::two_look_init();
    cfg.gate_form = form;
    Scene s(cfg);
    CHECK(s.tm.gamma3() == 16.0);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    REQUIRE(s.tm.track(id)->status == TrackStatus::CONFIRMED);
    // The ACQUIRE fixes gate on one prediction under every form: no deciding mode, d2_g = d2_c bit for bit.
    for (const TrackRecord& r : s.sink.updates()) {
      REQUIRE(r.det_ids.size() == 1);
      CHECK(r.ls_fix);
      CHECK(r.det_mode[0] == ModeId::NONE);
      CHECK(same_bits(r.det_d2g[0], r.det_d2[0]));
    }
    const Track before = *s.tm.track(id);
    const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 1);
    const core::Detection d = s.det(kT1, L.ts_us, 10, db_found, 0.0);
    const PairGate g = expected_gate(s, before, form, d);
    const std::size_t n_upd = s.sink.updates().size();
    s.run(L, {{d}});
    const LookOutcome& o = s.sink.outcomes.back();
    REQUIRE(o.job_id == L.job);
    if (form == GateForm::COMBINED) {
      CHECK(!o.detected);
      CHECK(s.sink.unassoc.back() == d.id);
      CHECK(s.sink.updates().size() == n_upd);
      CHECK(s.tm.view(id)->consecutive_misses == 1);
      // REQ-TRK-011 under COMBINED for an IMM update: the gate record's d2_g has the bits of d2_c and names no deciding
      // mode. The mode-form statistics of the same pair differ from d2_c, so the check sees them.
      const Track mid = *s.tm.track(id);
      const LookExec L2 = s.look(id, core::DwellKind::TRACK, 3000000, 1);
      const core::Detection d_in = s.det(kT1, L2.ts_us, 10, 0.1e-3, -0.1e-3);
      const PairGate g2 = expected_gate(s, mid, GateForm::COMBINED, d_in);
      REQUIRE(g2.d2_g < 16.0);
      CHECK(!same_bits(expected_gate(s, mid, GateForm::MODE_UNION, d_in).d2_g, g2.comb.d2));
      CHECK(!same_bits(expected_gate(s, mid, GateForm::COMMON_MAX, d_in).d2_g, g2.comb.d2));
      s.run(L2, {{d_in}});
      REQUIRE(s.sink.outcomes.back().job_id == L2.job);
      CHECK(s.sink.outcomes.back().detected);
      const std::vector<TrackRecord> ups2 = s.sink.updates();
      REQUIRE(ups2.size() == n_upd + 1);
      const TrackRecord& r2 = ups2.back();
      CHECK(!r2.ls_fix);
      REQUIRE(r2.det_ids.size() == 1);
      CHECK(r2.det_ids[0] == d_in.id);
      CHECK(same_bits(r2.det_d2[0], g2.comb.d2));
      CHECK(same_bits(r2.det_d2g[0], r2.det_d2[0]));
      CHECK(r2.det_mode[0] == ModeId::NONE);
      CHECK(same_bits(r2.d2, g2.comb.d2));
      continue;
    }
    CHECK(o.detected);
    for (const DetectionId u : s.sink.unassoc) CHECK(u != d.id);
    // The records keep d2_c (> gamma_3 here, CH07 7.6.5), the update record adds d2_g and the deciding mode.
    CHECK(same_bits(o.nis, g.comb.d2));
    CHECK(o.nis > 16.0);
    CHECK(same_bits(s.tm.view(id)->nis_last, g.comb.d2));
    const std::vector<TrackRecord> ups = s.sink.updates();
    REQUIRE(ups.size() == n_upd + 1);
    const TrackRecord& r = ups.back();
    CHECK(!r.ls_fix);
    REQUIRE(r.det_ids.size() == 1);
    CHECK(r.det_ids[0] == d.id);
    CHECK(same_bits(r.det_d2[0], g.comb.d2));
    CHECK(same_bits(r.d2, g.comb.d2));
    CHECK(same_bits(r.det_d2g[0], g.d2_g));
    CHECK(r.det_d2g[0] <= 16.0);
    REQUIRE(g.mode_g >= 0);
    CHECK(r.det_mode[0] == before.model.kind[static_cast<std::size_t>(g.mode_g)]);
    // Every mode is updated with the detection, whatever the form (EQ-07-064, 7.4.6).
    ImmState st = before.imm;
    MeasEntry e{};
    e.comps = MeasComps::RBE;
    e.m = detection_meas(d);
    REQUIRE(imm_update(before.model, st, d.t_meas_us, e).status == num::Status::Ok);
    const Track& after = *s.tm.track(id);
    for (int j = 0; j < before.model.n; ++j) CHECK(same_bits(after.imm.mu[static_cast<std::size_t>(j)], st.mu[static_cast<std::size_t>(j)]));
  }
}

TEST_CASE("MDL-TRK-GATE-v1 forms through the manager: range offsets and the EQ-07-033 interval of each form",
          "[tracker][manager][MDL-TRK-GATE-v1]") {
  // A track after eight TRACK looks, then a look 2 s after the last one: the CT-mode range interval is much wider than
  // I_c and I_CV. Two detections at the range extreme of a gate ellipse, so that only the run form's own EQ-07-033
  // interval keeps the track among the candidates (REQ-TRK-013). The range extreme of the ellipse
  // nu^T S^-1 nu <= gamma_3 is nu* = S e_r sqrt(gamma_3 / S_rr), with range offset sqrt(gamma_3 S_rr), the EQ-07-033
  // half-width w of that ellipse's prediction for a one-detection dwell; each detection takes (1 - 1e-6) nu*.
  //   U: the CT-mode ellipse (centre h(x^-_CT), S_CT), on the side of r_hat_CT away from r_hat_c: inside I_CT,
  //      outside I_c, I_CV, the CT-centred interval with S^p_c and the r_hat_c-centred interval with S^p_CT.
  //   M: the COMMON-MAX ellipse (centre h(x-hat^-), S_{j_max} = S_CT), on the other side: inside the COMMON-MAX
  //      interval, outside I_c, the r_hat_c-centred interval with S^p_CV, I_CV and I_CT.
  // Under every form a detection is associated iff its gate statistic of that form is below gamma_3 (expected_gate).
  constexpr Time kLook = 11000000;
  TrackerConfig cfg0 = tt::two_look_init();
  Scene s0(cfg0);
  const geo::Site& site = s0.radar.geo().site;
  const TrackId id0 = mature_track(s0, kT1, 1000000, 0, 8);
  const Track c = *s0.tm.track(id0);
  REQUIRE(c.model.n == 2);
  REQUIRE(c.model.kind[0] == ModeId::CV);
  REQUIRE(c.model.kind[1] == ModeId::CT);
  const LookExec L0 = s0.look(id0, core::DwellKind::TRACK, kLook, 1);
  const tt::RangePreds rp = tt::range_preds(site, c, L0.ts_us);
  const core::Detection proto = s0.det(kT1, L0.ts_us, 10);
  const double rr = detection_meas(proto).r.m[0][0];   // R^max_rr of a one-detection dwell
  const double w_c = tt::range_half_width(rp.comb.sp_rr, rr, 16.0);
  const double w_cv = tt::range_half_width(rp.mode[0].sp_rr, rr, 16.0);
  const double w_ct = tt::range_half_width(rp.mode[1].sp_rr, rr, 16.0);
  REQUIRE(w_c < w_ct);
  REQUIRE(w_cv < w_ct);
  const PairGate g0 = expected_gate(s0, c, GateForm::COMMON_MAX, proto);
  REQUIRE(g0.mode_g == 1);   // j_max = CT: S_CT is the COMMON-MAX covariance
  const Mat<3, 3>& s_ct = g0.mode[1].s;
  // The side of r_hat_CT seen from r_hat_c; the two centres must differ by more than the 1e-6 w_CT shortfall.
  const double gap = rp.mode[1].r_hat - rp.comb.r_hat;
  REQUIRE(std::fabs(gap) > 1e-3);
  const double side = gap > 0.0 ? 1.0 : -1.0;
  const auto extreme = [&](const Vec<3>& centre, double sgn) {
    const double k = sgn * (1.0 - 1e-6) * std::sqrt(16.0 / s_ct.m[0][0]);
    core::Detection d = proto;
    d.range_m = centre.v[0] + k * s_ct.m[0][0];
    d.b_rad = centre.v[1] + k * s_ct.m[1][0];
    d.e_rad = centre.v[2] + k * s_ct.m[2][0];
    return d;
  };
  const core::Detection du = extreme(rp.zhat[1], side);
  const core::Detection dm = extreme(rp.zhat_c, -side);
  INFO("w_c " << w_c << " w_cv " << w_cv << " w_ct " << w_ct << " r_c " << rp.comb.r_hat << " r_cv "
              << rp.mode[0].r_hat << " r_ct " << rp.mode[1].r_hat << " U " << du.range_m << " M " << dm.range_m);
  const auto outside = [](double r, double r_hat, double w) { return std::fabs(r - r_hat) > w; };
  // U is in I_CT and in no interval that a wrong condition for MODE-UNION would use.
  CHECK(!outside(du.range_m, rp.mode[1].r_hat, w_ct));
  CHECK(outside(du.range_m, rp.comb.r_hat, w_c));
  CHECK(outside(du.range_m, rp.mode[0].r_hat, w_cv));
  CHECK(outside(du.range_m, rp.mode[1].r_hat, w_c));
  CHECK(outside(du.range_m, rp.comb.r_hat, w_ct));
  CHECK(!form_range_candidate(GateForm::COMBINED, rp.comb, {}, rr, 16.0, du.range_m, du.range_m));
  // M is in the COMMON-MAX interval (centre r_hat_c, max_j S^p_j) and in no interval a wrong condition would use.
  CHECK(!outside(dm.range_m, rp.comb.r_hat, w_ct));
  CHECK(outside(dm.range_m, rp.comb.r_hat, w_c));
  CHECK(outside(dm.range_m, rp.comb.r_hat, w_cv));
  CHECK(outside(dm.range_m, rp.mode[0].r_hat, w_cv));
  CHECK(outside(dm.range_m, rp.mode[1].r_hat, w_ct));
  CHECK(!form_range_candidate(GateForm::COMBINED, rp.comb, {}, rr, 16.0, dm.range_m, dm.range_m));
  CHECK(!form_range_candidate(GateForm::MODE_UNION, rp.comb, std::span<const RangePred>(rp.mode.data(), 2), rr, 16.0,
                              dm.range_m, dm.range_m));

  struct Case {
    const core::Detection* det;
    GateForm form;
  };
  const Case cases[] = {{&du, GateForm::MODE_UNION}, {&du, GateForm::COMBINED}, {&du, GateForm::COMMON_MAX},
                        {&dm, GateForm::COMMON_MAX}, {&dm, GateForm::COMBINED}, {&dm, GateForm::MODE_UNION}};
  for (const Case& k : cases) {
    INFO("detection " << (k.det == &du ? "U" : "M") << " form " << static_cast<int>(k.form));
    TrackerConfig cfg = tt::two_look_init();
    cfg.gate_form = k.form;
    Scene s(cfg);
    const TrackId id = mature_track(s, kT1, 1000000, 0, 8);
    const Track before = *s.tm.track(id);
    for (std::size_t j = 0; j < 2; ++j) CHECK(same_bits(before.imm.mu[j], c.imm.mu[j]));   // the same state
    const LookExec L = s.look(id, core::DwellKind::TRACK, kLook, 1);
    REQUIRE(L.ts_us == L0.ts_us);
    core::Detection d = *k.det;
    d.id = s.next_det++;
    const PairGate g = expected_gate(s, before, k.form, d);
    const bool pass = g.d2_g <= 16.0;
    // U passes MODE-UNION only, M passes COMMON-MAX only (each is outside the other forms' intervals).
    const bool own = (k.det == &du && k.form == GateForm::MODE_UNION) || (k.det == &dm && k.form == GateForm::COMMON_MAX);
    CHECK(pass == own);
    if (pass) CHECK(g.mode_g == 1);
    const std::size_t n_upd = s.sink.updates().size();
    s.run(L, {{d}});
    const LookOutcome& o = s.sink.outcomes.back();
    REQUIRE(o.job_id == L.job);
    CHECK(o.detected == pass);
    const std::vector<TrackRecord> ups = s.sink.updates();
    if (!pass) {
      CHECK(ups.size() == n_upd);
      CHECK(s.sink.unassoc.back() == d.id);
      continue;
    }
    CHECK(ups.size() == n_upd + 1);
    if (ups.size() != n_upd + 1) continue;   // the other cases still run
    const TrackRecord& r = ups.back();
    REQUIRE(r.det_ids.size() == 1);
    CHECK(r.det_ids[0] == d.id);
    CHECK(same_bits(r.det_d2[0], g.comb.d2));
    CHECK(same_bits(r.det_d2g[0], g.d2_g));
    REQUIRE(g.mode_g >= 0);
    CHECK(r.det_mode[0] == before.model.kind[static_cast<std::size_t>(g.mode_g)]);
  }
}

TEST_CASE("REQ-TRK-017 the existence update does not depend on the gate threshold (TV-TRK-010 through the manager)",
          "[tracker][manager][TV-TRK-010]") {
  // P_D-hat = 0.8 (DESIGN), misses every 0.5 s from the confirmation (p = 1 - 1e-12), P_G = track_mgmt.exist.pg = 0.99:
  // the existence column of TV-TRK-010, bit for bit the same at tracker.gate.gamma = 6.25, 16 and 21.11.
  const double ex[7] = {0.998799069976, 0.993063980502, 0.966379721792, 0.855795497515,
                        0.552023291247, 0.203927403243, 0.0505721923215};
  std::vector<double> first;
  for (const double gamma : {6.25, 16.0, 21.11}) {
    INFO("gamma " << gamma);
    TrackerConfig cfg = tt::two_look_init();
    cfg.gate_gamma = gamma;
    cfg.pdest = PdEstVariant::DESIGN;
    cfg.pd_design = 0.8;
    cfg.covguard = false;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    REQUIRE(s.tm.track(id)->status == TrackStatus::CONFIRMED);
    const Time t_p = s.tm.track(id)->t_p_us;
    std::vector<double> p;
    for (int i = 1; i <= 7; ++i) {
      const LookExec L = s.look(id, core::DwellKind::TRACK, t_p - 300 + 500000 * static_cast<Time>(i), 1);
      REQUIRE(L.ts_us == t_p + 500000 * static_cast<Time>(i));
      s.run(L, {});
      p.push_back(s.sink.outcomes.back().p_exist_after);
      CHECK(tt::rel(p.back(), ex[i - 1]) <= 1e-10);
    }
    CHECK(s.sink.outcomes.back().deleted);
    CHECK(s.sink.outcomes.back().delete_reason == EndReason::EXISTENCE);
    if (first.empty()) {
      first = p;
    } else {
      for (std::size_t i = 0; i < p.size(); ++i) CHECK(same_bits(p[i], first[i]));
    }
  }
  // The gate probability of the miss update is track_mgmt.exist.pg.
  TrackerConfig cfg = tt::two_look_init();
  cfg.pdest = PdEstVariant::DESIGN;
  cfg.pd_design = 0.8;
  cfg.exist_pg = 0.9999;
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  const Time t_p = s.tm.track(id)->t_p_us;
  s.run(s.look(id, core::DwellKind::TRACK, t_p - 300 + 500000, 1), {});
  const ExistParams ep{cfg.lambda_per_s, cfg.tau_del};
  Time tp = t_p;
  const double pm = exist_propagate(exist_hit_fa_off(), tp, t_p + 500000, ep);
  CHECK(same_bits(s.sink.outcomes.back().p_exist_after, exist_miss(pm, 0.8 * 0.9999)));
  CHECK(!same_bits(s.sink.outcomes.back().p_exist_after, first[0]));
}

// ---------------------------------------------------------------------------------------------------------------
// The gate through the manager on a filter state with chosen binary64 values (tt::set_axis_state): REQ-TRK-013 at the
// boundary and with several R_rr in a dwell, the IPDA-PDA gate set at the threshold, the gate values that are not
// finite, the MAHAL-LOGDET cost of a mode gate, the opportunistic existence update with false alarms ON and a failed
// mode pivot.
// ---------------------------------------------------------------------------------------------------------------
namespace {

struct AxisLook {
  TrackId id;
  LookExec L;
};

// A CONFIRMED CV-CT track (cue at 1 s, two INIT looks) whose IMM state is replaced by `modes` at the measurement time
// of its TRACK look started at t0, and that look (pointing at the new prediction). Checks what tt::set_axis_state
// promises on the prediction of the look: h(x_j) = (N_j, b, e) with the pointing angles b, e of the look for every
// mode, S^p_{j,rr} = var_n of the mode, and predicted mode probabilities equal to mu.
AxisLook axis_track(Scene& s, std::span<const tt::AxisMode> modes, std::span<const double> mu, Time t0 = 2000000) {
  const TrackId id = start_track(s, kT1, 1000000, 0);
  REQUIRE(s.tm.track(id)->status == TrackStatus::CONFIRMED);
  tt::set_axis_state(tt::track_state(s.tm, id), modes, mu, t0 + 300);
  const LookExec L = s.look(id, core::DwellKind::TRACK, t0, 1);
  REQUIRE(L.ts_us == t0 + 300);
  const Track& c = *s.tm.track(id);
  const tt::RangePreds rp = tt::range_preds(s.radar.geo().site, c, L.ts_us);
  const ImmPrediction pr = imm_predict(c.model, c.imm, L.ts_us);
  for (std::size_t j = 0; j < modes.size(); ++j) {
    REQUIRE(same_bits(rp.mode[j].r_hat, modes[j].north_m));
    REQUIRE(same_bits(rp.mode[j].sp_rr, modes[j].var_n));
    REQUIRE(same_bits(rp.zhat[j].v[1], L.b_hat_rad[0]));
    REQUIRE(same_bits(rp.zhat[j].v[2], L.e_hat_rad[0]));
    REQUIRE(same_bits(pr.cbar[j], mu[j]));
  }
  return AxisLook{id, L};
}

// A detection on the axis of an axis_track look: range r, the look's pointing angles (no angular innovation), R =
// diag(sigma_r^2, sigma_b^2, 1e-6).
core::Detection axis_det(Scene& s, const LookExec& L, int bin, double range_m, double sigma_r_m, double snr = 50.0,
                         double sigma_b_rad = 1e-3) {
  core::Detection d{};
  d.id = s.next_det++;
  d.bin = bin;
  d.k_int = 1;
  d.range_m = range_m;
  d.snr_lin = snr;
  d.b_rad = L.b_hat_rad[0];
  d.e_rad = L.e_hat_rad[0];
  d.sigma_r_m = sigma_r_m;
  d.sigma_b_rad = sigma_b_rad;
  d.sigma_e_rad = 1e-3;
  d.t_meas_us = L.ts_us;
  d.angle_src = core::AngleSource::MONOPULSE;
  return d;
}

// The gate statistics of d as the manager forms them; every innovation covariance must be diagonal (exact zeros).
PairGate axis_gate(const Scene& s, TrackId id, GateForm form, const core::Detection& d) {
  const PairGate g = expected_gate(s, *s.tm.track(id), form, d);
  const auto diagonal = [](const Mat<3, 3>& m) {
    for (int a = 0; a < 3; ++a)
      for (int b = 0; b < 3; ++b)
        if (a != b && m.m[a][b] != 0.0) return false;
    return true;
  };
  REQUIRE(diagonal(g.comb.s));
  for (int j = 0; j < g.n_modes; ++j) REQUIRE(diagonal(g.mode[static_cast<std::size_t>(j)].s));
  return g;
}

// "<rule>: <message>" of the RunAbort that f throws, "" if nothing is thrown.
template <class F>
std::string abort_text(F&& f) {
  try {
    f();
  } catch (const core::RunAbort& e) {
    return std::string(e.what());
  }
  return "";
}

constexpr GateForm kAllForms[3] = {GateForm::MODE_UNION, GateForm::COMBINED, GateForm::COMMON_MAX};
constexpr double kPosInf = std::numeric_limits<double>::infinity();

}  // namespace

TEST_CASE("REQ-TRK-013 through the manager: a detection that the gate accepts at the boundary is associated",
          "[tracker][manager][TST-TRK-013][MDL-TRK-GATE-v1]") {
  // One track, one detection on its axis (S diagonal, no angular innovation: the statistic is the range term), both
  // modes with the same state, so that d2_c = d2_1 = d2_2 = d2_g under every form. In binary64, by hand:
  //  (1) gamma_3 = 16, f_c = 1, r_hat = 50000, S_rr = (2^26 - 64) + 8^2 = 2^26, r = 17232 - 2^-38 (the value next
  //      below 17232): r - r_hat = -(32768 + 2^-38) rounds to the even neighbour -32768, y = -32768 / 8192 = -4,
  //      d2 = 16 = gamma_3. The pair passes and costs 16 < 2 c_0 = 32.
  //  (2) gamma_3 = 6.25, f_c = 0.5, r_hat = 128, S_rr = 801 + 1 = 802, r = 0x1.c99b9ff7ab8a7p+5:
  //      nu = -0x1.1b3230042a3acp+6, l = 0x1.c51d19a043914p+4, y = -0x1.3ffffffffffffp+1,
  //      d2 = 0x1.8fffffffffffep+2 = 6.249999999999998 < 6.25 = 2 c_0.
  // In both the range interval of EQ-07-033 ends above r (17232 and 0x1.c99b9ff7ab8a8p+5): a candidate condition that
  // compares the end point with r removes the track and the look is a miss.
  struct Case {
    double gamma;
    double fc;
    double north;
    double var_n;
    double sigma_r;
    double r;
    double d2;
  };
  const Case cases[2] = {
      {16.0, 1.0, 50000.0, 0x1p+26 - 64.0, 8.0, std::nextafter(17232.0, -kPosInf), 16.0},
      {6.25, 0.5, 128.0, 801.0, 1.0, 0x1.c99b9ff7ab8a7p+5, 0x1.8fffffffffffep+2},
  };
  for (const Case& k : cases) {
    for (const GateForm form : kAllForms) {
      INFO("gamma " << k.gamma << " form " << static_cast<int>(form));
      TrackerConfig cfg = tt::two_look_init();
      cfg.gate_form = form;
      cfg.gate_gamma = k.gamma;
      cfg.nonassign_cost_frac = k.fc;
      cfg.pdest = PdEstVariant::DESIGN;
      cfg.pd_design = 0.8;
      cfg.covguard = false;
      Scene s(cfg);
      const tt::AxisMode modes[2] = {{k.north, 1.0, k.var_n, 1.0}, {k.north, 1.0, k.var_n, 1.0}};
      const double mu[2] = {0.5, 0.5};
      const AxisLook a = axis_track(s, modes, mu);
      const core::Detection d = axis_det(s, a.L, 10, k.r, k.sigma_r);
      const PairGate g = axis_gate(s, a.id, form, d);
      REQUIRE(same_bits(g.comb.s.m[0][0], k.var_n + k.sigma_r * k.sigma_r));
      const std::size_t n_upd = s.sink.updates().size();
      const std::size_t n_un = s.sink.unassoc.size();
      CHECK(abort_rule([&] { s.run(a.L, {{d}}); }).empty());
      const LookOutcome& o = s.sink.outcomes.back();
      REQUIRE(o.job_id == a.L.job);
      CHECK(o.detected);
      CHECK(s.sink.unassoc.size() == n_un);
      CHECK(same_bits(o.nis, k.d2));
      const std::vector<TrackRecord> ups = s.sink.updates();
      REQUIRE(ups.size() == n_upd + 1);
      REQUIRE(ups.back().det_ids.size() == 1);
      CHECK(ups.back().det_ids[0] == d.id);
      CHECK(same_bits(ups.back().det_d2[0], k.d2));
      CHECK(same_bits(ups.back().det_d2g[0], k.d2));
    }
  }
}

TEST_CASE("REQ-TRK-013 through the manager: the largest R_rr of the dwell keeps the track",
          "[tracker][manager][TST-TRK-013][MDL-TRK-GATE-v1]") {
  // r_hat = 50000, S^p_rr = 300, gamma_3 = 16, two detections of one dwell with different R_rr:
  //   X: sigma_r = 10 (S_rr = 400),  Y: sigma_r = 30 (S_rr = 1200).
  // Order 1: X in bin 10 at r_hat + 131, d2 = 131^2 / 400 = 42.9025 (outside); Y in bin 11 at r_hat + 132,
  //          d2 = 132^2 / 1200 = 14.52 (inside).
  // Order 2: Y in bin 10 at r_hat + 131, d2 = 131^2 / 1200 = 14.3008333... (inside); X in bin 11 at r_hat + 132,
  //          d2 = 132^2 / 400 = 43.56 (outside).
  // The nearest range is r_hat + 131 in both. With the largest R_rr (900) its range term is 131^2 / 1200 = 14.30:
  // the track stays and Y is associated. With the R_rr of X (the first detection of order 1, the last of order 2, the
  // smallest of both) the term is 131^2 / 400 = 42.90 > 16: the track would go and the look would be a miss.
  for (const int order : {1, 2}) {
    for (const GateForm form : kAllForms) {
      INFO("order " << order << " form " << static_cast<int>(form));
      TrackerConfig cfg = tt::two_look_init();
      cfg.gate_form = form;
      Scene s(cfg);
      const tt::AxisMode modes[2] = {{50000.0, 1.0, 300.0, 1.0}, {50000.0, 1.0, 300.0, 1.0}};
      const double mu[2] = {0.5, 0.5};
      const AxisLook a = axis_track(s, modes, mu);
      const core::Detection first = axis_det(s, a.L, 10, 50131.0, order == 1 ? 10.0 : 30.0);
      const core::Detection second = axis_det(s, a.L, 11, 50132.0, order == 1 ? 30.0 : 10.0);
      const core::Detection& x = order == 1 ? first : second;
      const core::Detection& y = order == 1 ? second : first;
      (void)axis_gate(s, a.id, form, y);
      const double d2_y = order == 1 ? 132.0 * 132.0 / 1200.0 : 131.0 * 131.0 / 1200.0;
      const std::size_t n_upd = s.sink.updates().size();
      CHECK(abort_rule([&] { s.run(a.L, {{first, second}}); }).empty());
      const LookOutcome& o = s.sink.outcomes.back();
      REQUIRE(o.job_id == a.L.job);
      CHECK(o.detected);
      const std::vector<TrackRecord> ups = s.sink.updates();
      REQUIRE(ups.size() == n_upd + 1);
      REQUIRE(ups.back().det_ids.size() == 1);
      CHECK(ups.back().det_ids[0] == y.id);
      CHECK(tt::rel(ups.back().det_d2g[0], d2_y) <= 1e-13);
      REQUIRE(!s.sink.unassoc.empty());
      CHECK(s.sink.unassoc.back() == x.id);
    }
  }
}

TEST_CASE("7.6.7 the IPDA-PDA gate set at the threshold and its representative on equal statistics",
          "[tracker][manager][MDL-TRK-GATE-v1]") {
  // r_hat = 50000, S_rr = 0.75 + 0.5^2 = 1 exactly, a detection at r_hat + 4: nu = 4, y = 4, d2_g = 16 under every form
  // (both modes have the same state). The statistic is then at the threshold gamma_3 = 16, the binary64 value next
  // above the threshold 16 - 2^-49, and the value next below the threshold 16 + 2^-48 (TV-TRK-032 M4, M5 through the
  // gate set of PDA_GATE_SET; the key range [6.25, 21.11] holds all three).
  const double below = std::nextafter(16.0, 0.0);
  const double above = std::nextafter(16.0, kPosInf);
  CHECK(below == 16.0 - 0x1p-49);
  CHECK(above == 16.0 + 0x1p-48);
  const tt::AxisMode modes[2] = {{50000.0, 1.0, 0.75, 1.0}, {50000.0, 1.0, 0.75, 1.0}};
  const double mu[2] = {0.5, 0.5};
  struct Case {
    double gamma;
    bool in_gate;
  };
  const Case cases[3] = {{16.0, true}, {below, false}, {above, true}};
  for (const Case& k : cases) {
    for (const GateForm form : kAllForms) {
      INFO("gamma - 16 = " << k.gamma - 16.0 << " form " << static_cast<int>(form));
      TrackerConfig cfg = tt::two_look_init();
      cfg.gate_form = form;
      cfg.gate_gamma = k.gamma;
      cfg.assoc = AssocVariant::IPDA_PDA;
      cfg.false_alarms_on = true;
      cfg.opportunistic = false;
      cfg.p0 = 0.9;                       // one miss at P_D-hat = 0.5 leaves p above the deletion threshold
      cfg.pdest = PdEstVariant::DESIGN;
      cfg.pd_design = 0.5;
      Scene s(cfg);
      const AxisLook a = axis_track(s, modes, mu);
      const core::Detection d = axis_det(s, a.L, 10, 50004.0, 0.5);
      const PairGate g = axis_gate(s, a.id, form, d);
      REQUIRE(g.d2_g == 16.0);
      const Track before = *s.tm.track(a.id);
      const std::size_t n_upd = s.sink.updates().size();
      const std::size_t n_un = s.sink.unassoc.size();
      CHECK(abort_rule([&] { s.run(a.L, {{d}}); }).empty());
      const LookOutcome& o = s.sink.outcomes.back();
      REQUIRE(o.job_id == a.L.job);
      CHECK(o.detected == k.in_gate);
      const std::vector<TrackRecord> ups = s.sink.updates();
      if (k.in_gate) {
        REQUIRE(ups.size() == n_upd + 1);
        REQUIRE(ups.back().det_ids.size() == 1);
        CHECK(ups.back().det_ids[0] == d.id);
        CHECK(ups.back().det_d2g[0] == 16.0);
        CHECK(o.nis == 16.0);
        CHECK(s.sink.unassoc.size() == n_un);
        CHECK(s.tm.view(a.id)->consecutive_misses == 0);
      } else {
        // The empty gate set: a miss, no update, the detection unassociated, the posterior and nis_last kept.
        CHECK(ups.size() == n_upd);
        REQUIRE(s.sink.unassoc.size() == n_un + 1);
        CHECK(s.sink.unassoc.back() == d.id);
        CHECK(std::isnan(o.nis));
        CHECK(std::isnan(o.y_dwell[0]));
        REQUIRE(s.tm.track(a.id) != nullptr);
        const Track& after = *s.tm.track(a.id);
        CHECK(after.consecutive_misses == before.consecutive_misses + 1);
        CHECK(after.imm.t_post == before.imm.t_post);
        CHECK(same_bits(after.imm.m[0].x.v[1], before.imm.m[0].x.v[1]));
        CHECK(same_bits(after.nis_last, before.nis_last));
        REQUIRE(after.meas_last.has_value());
        CHECK(after.meas_last->t_meas_us == before.meas_last->t_meas_us);
      }
    }
  }
  // Two gate-set detections with the same statistic: r_hat - 3 in bin 10 (SNR 30, sigma_B 1 mrad) and r_hat + 3 in
  // bin 12 (SNR 70, sigma_B 2 mrad), nu = -3 and +3, d2_g = 9 for both. The representative is the one of the earlier
  // bin (7.6.7 step 7): its SNR is y_dwell[0] and the P_D sample, its measurement is meas_last.
  for (const GateForm form : kAllForms) {
    INFO("tie, form " << static_cast<int>(form));
    TrackerConfig cfg = tt::two_look_init();
    cfg.gate_form = form;
    cfg.assoc = AssocVariant::IPDA_PDA;
    cfg.false_alarms_on = true;
    cfg.opportunistic = false;
    Scene s(cfg);
    const AxisLook a = axis_track(s, modes, mu);
    const core::Detection d1 = axis_det(s, a.L, 10, 49997.0, 0.5, 30.0, 1e-3);
    const core::Detection d2 = axis_det(s, a.L, 12, 50003.0, 0.5, 70.0, 2e-3);
    REQUIRE(axis_gate(s, a.id, form, d1).d2_g == 9.0);
    REQUIRE(axis_gate(s, a.id, form, d2).d2_g == 9.0);
    CHECK(abort_rule([&] { s.run(a.L, {{d1, d2}}); }).empty());
    const TrackRecord& rec = s.sink.recs.back();
    REQUIRE(rec.kind == TrackRecordKind::UPDATE);
    REQUIRE(rec.det_ids.size() == 2);
    CHECK(rec.det_ids[0] == d1.id);
    CHECK(rec.det_ids[1] == d2.id);
    CHECK(rec.det_d2g[0] == 9.0);
    CHECK(rec.det_d2g[1] == 9.0);
    const LookOutcome& o = s.sink.outcomes.back();
    REQUIRE(o.job_id == a.L.job);
    CHECK(o.detected);
    CHECK(o.nis == 9.0);
    CHECK(o.y_dwell[0] == 30.0);
    const Track& after = *s.tm.track(a.id);
    CHECK(after.pdest.window.back().y == 30.0);
    REQUIRE(after.meas_last.has_value());
    CHECK(after.meas_last->range_m == 49997.0);
    CHECK(after.meas_last->sigma_b_rad == 1e-3);
  }
}

TEST_CASE("MDL-TRK-GATE-v1 through the manager: a gate value that is not finite ends the run with E-NUM",
          "[tracker][manager][MDL-TRK-GATE-v1]") {
  // Each detection is far outside the gate in bearing (0.1 rad), so that a comparison of the value with gamma_3 would
  // make it an ordinary miss with an unassociated detection.
  for (const bool pda : {false, true}) {
    for (const GateForm form : kAllForms) {
      for (const int what : {0, 1, 2}) {
        INFO("pda " << pda << " form " << static_cast<int>(form) << " case " << what);
        TrackerConfig cfg = tt::two_look_init();
        cfg.gate_form = form;
        if (pda) {
          cfg.assoc = AssocVariant::IPDA_PDA;
          cfg.false_alarms_on = true;
          cfg.opportunistic = false;
        }
        Scene s(cfg);
        const TrackId id = start_track(s, kT1, 1000000, 0);
        const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 1);
        core::Detection d = s.det(kT1, L.ts_us, 10, 0.1, 0.0);
        if (what == 0) d.sigma_r_m = 1e200;   // finite; R_rr = sigma_r^2 = +Inf, the first pivot of S is +Inf
        if (what == 1) d.e_rad = std::numeric_limits<double>::quiet_NaN();   // the statistic is NaN
        const std::size_t n_out = s.sink.outcomes.size();
        const std::string rule = abort_rule([&] { s.run(L, {{d}}); });
        if (what == 2) {
          // The same detection with finite values: an ordinary miss.
          CHECK(rule.empty());
          REQUIRE(s.sink.outcomes.size() == n_out + 1);
          CHECK(!s.sink.outcomes.back().detected);
          CHECK(s.sink.unassoc.back() == d.id);
        } else {
          CHECK(rule == "NONFINITE");
          CHECK(s.sink.outcomes.size() == n_out);
        }
      }
    }
  }
  // The duplicate test of a cue (7.7.2) gates the cue measurement on every live track.
  {
    TrackerConfig cfg = tt::two_look_init();
    Scene s(cfg);
    (void)start_track(s, kT1, 1000000, 0);
    core::Cue q = s.cue(kT2, 2000000, 5);
    q.range_m = kPosInf;
    CHECK(abort_rule([&] { s.tm.on_cue(q, 2000000); }) == "NONFINITE");
  }
  // The second solve of COMMON-MAX. Mode CV at 50000 with S^p_rr = 1500, mode CT at 50050 with S^p_rr = 0 and
  // position variances 1e300 across range; mu = (1/2, 1/2), so r_hat_c = 50025. A detection at 50050 with
  // sigma_r = 1e-160 (R_rr = 1e-320): d2_CV = 50^2 / 1500, d2_CT = 0 and d2_c = 25^2 / 1375 are finite,
  // ln det S_CT = ln 1e-320 + 2 ln(1e300 / 50050^2 + 1e-6) is the larger one, and the combined innovation 25 against
  // the factor of S_CT gives y = 25 / 1e-160, y y = +Inf.
  {
    TrackerConfig cfg = tt::two_look_init();
    cfg.gate_form = GateForm::COMMON_MAX;
    Scene s(cfg);
    const tt::AxisMode modes[2] = {{50000.0, 1.0, 1500.0, 1.0}, {50050.0, 1e300, 0.0, 1e300}};
    const double mu[2] = {0.5, 0.5};
    const AxisLook a = axis_track(s, modes, mu);
    const core::Detection d = axis_det(s, a.L, 10, 50050.0, 1e-160);
    const PairGate g = axis_gate(s, a.id, GateForm::COMMON_MAX, d);
    CHECK(tt::rel(g.comb.d2, 625.0 / 1375.0) <= 1e-12);
    CHECK(tt::rel(g.mode[0].d2, 2500.0 / 1500.0) <= 1e-12);
    CHECK(g.mode[1].d2 == 0.0);
    CHECK(g.mode_g == 1);
    CHECK(std::isinf(g.d2_g));
    CHECK(g.nonfinite);
    CHECK(abort_rule([&] { s.run(a.L, {{d}}); }) == "NONFINITE");
  }
}

TEST_CASE("EQ-07-034 through the manager: MAHAL-LOGDET takes the covariance of the deciding mode",
          "[tracker][manager][MDL-TRK-GATE-v1]") {
  // Track A (IMM, CV and CT at (0, 50000, 0), mu = (1/2, 1/2)) and track B (ACQUIRE, one prediction at the same
  // place), one detection at range 50040 on the axis with R = diag(10^2, 1e-6, 1e-6). With N = 50000 an angular
  // variance is var / N^2 + 1e-6 = (var / 2500 + 1) 1e-6.
  //   A, CV: P = diag(7500, 300, 7500):    S = diag(400, 4e-6, 4e-6),    d2 = 1600 / 400 = 4,  |S| / |R| = 4 * 4 * 4.
  //   A, CT: P = diag(37500, 1500, 37500): S = diag(1600, 16e-6, 16e-6), d2 = 1600 / 1600 = 1, |S| / |R| = 16^3.
  //   A, combined: P = diag(22500, 900, 22500): S = diag(1000, 10e-6, 10e-6), d2_c = 1.6, |S| / |R| = 10^3.
  //   B: P = diag(10000, 300, 10000): S = diag(400, 5e-6, 5e-6), d2 = 4, |S| / |R| = 4 * 5 * 5 = 100.
  // MAHAL: A costs d2_g = 1 (MODE-UNION, COMMON-MAX: the CT statistic; j_min = j_max = CT) or 1.6 (COMBINED), B costs
  // 4: A takes the detection under every form.
  // MAHAL-LOGDET: B costs 4 + ln 100 = 8.6052. A costs
  //   MODE-UNION, COMMON-MAX: 1 + ln 4096 = 9.3178 > 8.6052: B takes the detection (the look of A is a miss, the
  //                           ACQUIRE track B consumes the detection, 7.6.6);
  //   COMBINED:               1.6 + ln 1000 = 8.5078 < 8.6052: A takes it.
  // With the logarithm of the combined covariance or of the CV covariance next to d2_g = 1 (1 + ln 1000 = 7.9078,
  // 1 + ln 64 = 5.1589) A would take the detection under the mode forms as well.
  for (const AssocCost cost : {AssocCost::MAHAL, AssocCost::MAHAL_LOGDET}) {
    for (const GateForm form : kAllForms) {
      INFO("cost " << static_cast<int>(cost) << " form " << static_cast<int>(form));
      TrackerConfig cfg = tt::two_look_init();
      cfg.gate_form = form;
      cfg.cost = cost;
      Scene s(cfg);
      const tt::AxisMode modes[2] = {{50000.0, 7500.0, 300.0, 7500.0}, {50000.0, 37500.0, 1500.0, 37500.0}};
      const double mu[2] = {0.5, 0.5};
      const AxisLook a = axis_track(s, modes, mu);
      s.tm.on_cue(s.cue(kT2, a.L.ts_us, 9), a.L.ts_us);
      const TrackId b = s.tm.live_tracks().back();
      REQUIRE(b != a.id);
      {
        Track& cb = tt::track_state(s.tm, b);
        REQUIRE(!cb.imm_ready);
        cb.ls.x = Vec<6>{{0.0, 50000.0, 0.0, 0.0, 0.0, 0.0}};
        cb.ls.p = Mat<6, 6>{};
        cb.ls.p.m[0][0] = 10000.0;
        cb.ls.p.m[1][1] = 300.0;
        cb.ls.p.m[2][2] = 10000.0;
        for (int i = 3; i < 6; ++i) cb.ls.p.m[i][i] = 1.0;
        cb.ls.t_ref = a.L.ts_us;
      }
      const PosCovResult pb = s.tm.predict_pos_cov(b, a.L.ts_us);
      REQUIRE(pb.r_m == 50000.0);
      REQUIRE(same_bits(pb.b_rad, a.L.b_hat_rad[0]));
      REQUIRE(same_bits(pb.e_rad, a.L.e_hat_rad[0]));
      REQUIRE(pb.s_rbe.m[0][0] == 300.0);
      const core::Detection d = axis_det(s, a.L, 10, 50040.0, 10.0);
      const PairGate g = axis_gate(s, a.id, form, d);
      CHECK(tt::rel(g.d2_g, form == GateForm::COMBINED ? 1.6 : 1.0) <= 1e-12);
      const std::size_t n_upd = s.sink.updates().size();
      const std::size_t n_cons = s.sink.consumed_ids.size();
      CHECK(abort_rule([&] { s.run(a.L, {{d}}); }).empty());
      const LookOutcome& o = s.sink.outcomes.back();
      REQUIRE(o.job_id == a.L.job);
      const bool a_takes = cost == AssocCost::MAHAL || form == GateForm::COMBINED;
      CHECK(o.detected == a_takes);
      if (a_takes) {
        REQUIRE(s.sink.updates().size() == n_upd + 1);
        CHECK(s.sink.updates().back().track == a.id);
        CHECK(s.sink.updates().back().det_ids[0] == d.id);
        CHECK(s.sink.consumed_ids.size() == n_cons);
      } else {
        CHECK(s.sink.updates().size() == n_upd);
        REQUIRE(s.sink.consumed_ids.size() == n_cons + 1);
        CHECK(s.sink.consumed_ids.back() == d.id);
      }
    }
  }
}

TEST_CASE("EQ-07-044 through the manager: an opportunistic hit with false alarms ON uses the mixture density",
          "[tracker][manager][MDL-TRK-GATE-v1]") {
  // Track A (CONFIRMED, p = p0 = 0.9, P_D-hat = 0.8 by DESIGN) gets a detection of another track's look. Its modes at
  // (0, 50000, 0) with mu = (1/2, 1/2), the detection at range 50100 on the axis with R = diag(10^2, 1e-6, 1e-6):
  //   CV: S = diag(400, 4e-6, 4e-6),     d2 = 100^2 / 400 = 25,    N_CV = exp(-12.5) / ((2 pi)^1.5 * 20 * 2e-3 * 2e-3)
  //   CT: S = diag(1600, 16e-6, 16e-6),  d2 = 100^2 / 1600 = 6.25, N_CT = exp(-3.125) / ((2 pi)^1.5 * 40 * 4e-3 * 4e-3)
  //   combined: S = diag(1000, 10e-6, 10e-6), d2_c = 10,           N_c = exp(-5) / ((2 pi)^1.5 * sqrt(1000) * 1e-5)
  // MODE-UNION and COMMON-MAX gate it (d2_g = 6.25) and use N-bar = (N_CV + N_CT) / 2 = 2.18 in EQ-07-044; COMBINED
  // gates it too (d2_c = 10) and uses N_c = 1.35. Dbar = (1 - P_D P_G) + P_D N_z / (n_t rho_FA) with n_t = k = 1 and
  // rho_FA of EQ-07-036 at the pointing of the other look, then p = Dbar p- / (1 - (1 - Dbar) p-).
  const double two_pi_32 = std::pow(2.0 * constants::PI, 1.5);
  const double n_cv = std::exp(-12.5) / (two_pi_32 * 20.0 * 2e-3 * 2e-3);
  const double n_ct = std::exp(-3.125) / (two_pi_32 * 40.0 * 4e-3 * 4e-3);
  const double n_bar = 0.5 * n_cv + 0.5 * n_ct;
  const double n_c = std::exp(-5.0) / (two_pi_32 * std::sqrt(1000.0) * 1e-5);
  CHECK(tt::rel(n_bar, 2.18) <= 5e-3);
  CHECK(tt::rel(n_c, 1.35) <= 5e-3);
  const Target other{Vec<3>{{0.0, 62000.0, 0.0}}, Vec<3>{{0.0, 0.0, 0.0}}};
  for (const GateForm form : kAllForms) {
    INFO("form " << static_cast<int>(form));
    TrackerConfig cfg = tt::two_look_init();
    cfg.gate_form = form;
    cfg.false_alarms_on = true;
    cfg.p0 = 0.9;
    cfg.pdest = PdEstVariant::DESIGN;
    cfg.pd_design = 0.8;
    Scene s(cfg);
    const tt::AxisMode modes[2] = {{50000.0, 7500.0, 300.0, 7500.0}, {50000.0, 37500.0, 1500.0, 37500.0}};
    const double mu[2] = {0.5, 0.5};
    const AxisLook a = axis_track(s, modes, mu);
    REQUIRE(s.tm.track(a.id)->p_exist == 0.9);
    const Time t_p = s.tm.track(a.id)->t_p_us;
    // The first INIT look of a track opened by a cue 12 km further out: its pointing is 4 mrad and 3 mrad off the axis.
    s.tm.on_cue(s.cue(other, 2000000, 9), 2000000);
    const TrackId c = s.tm.live_tracks().back();
    const LookExec L = s.look(c, core::DwellKind::INIT, 2000000, 1);
    REQUIRE(L.ts_us == a.L.ts_us);
    const core::Detection d = axis_det(s, a.L, 10, 50100.0, 10.0);
    const PairGate g = axis_gate(s, a.id, form, d);
    CHECK(tt::rel(g.d2_g, form == GateForm::COMBINED ? 10.0 : 6.25) <= 1e-12);
    CHECK(abort_rule([&] { s.run(L, {{d}}); }).empty());
    const Track& after = *s.tm.track(a.id);
    CHECK(after.n_opp == 1);
    REQUIRE(!s.sink.updates().empty());
    CHECK(s.sink.updates().back().track == a.id);
    CHECK(s.sink.updates().back().opportunistic);
    const double km_b = 48.0 * std::cos(L.b_hat_rad[0]);
    const double km_e = 48.0 * std::cos(L.e_hat_rad[0] - s.radar.face_tilt_rad());
    const FaDensity fa = fa_density(1, L.threshold_lin, 90.0, geo::wrap_pi(d.b_rad - L.b_hat_rad[0]),
                                    d.e_rad - L.e_hat_rad[0], km_b, km_e);
    REQUIRE(fa.rho > 0.0);
    const ExistParams ep{cfg.lambda_per_s, cfg.tau_del};
    Time tp = t_p;
    const double p_minus = exist_propagate(0.9, tp, L.ts_us, ep);
    const auto one_minus_p = [&](double n_z) {
      const double dbar = (1.0 - 0.8 * cfg.exist_pg) + 0.8 * n_z / (1.0 * fa.rho);
      return (1.0 - p_minus) / (1.0 - (1.0 - dbar) * p_minus);
    };
    const double expect = one_minus_p(form == GateForm::COMBINED ? n_c : n_bar);
    const double wrong = one_minus_p(form == GateForm::COMBINED ? n_bar : n_c);
    INFO("1 - p " << 1.0 - after.p_exist << " expected " << expect << " with the other density " << wrong);
    CHECK(expect > 1e-9);
    CHECK(tt::rel(1.0 - after.p_exist, expect) <= 1e-6);
    CHECK(tt::rel(wrong, expect) > 0.3);
  }
}

TEST_CASE("MDL-TRK-GATE-v1 through the manager: a mode pivot that is not positive is E-NUM under the mode forms",
          "[tracker][manager][MDL-TRK-GATE-v1]") {
  // Modes at (0, 50000, 0) with S^p_rr = 1500 (CV) and -200 (CT), mu = (1/2, 1/2), a detection on the prediction with
  // R_rr = 100: S_CV,rr = 1600, S_CT,rr = -100 (no Cholesky factor), S_c,rr = (1500 - 200) / 2 + 100 = 750 (valid).
  // MODE-UNION and COMMON-MAX form the mode statistics: the association ends the run at the gate. COMBINED forms d2_c
  // only (= 0 here) and associates; the run then ends in the IMM update of the CT mode.
  for (const GateForm form : kAllForms) {
    INFO("form " << static_cast<int>(form));
    TrackerConfig cfg = tt::two_look_init();
    cfg.gate_form = form;
    Scene s(cfg);
    const tt::AxisMode modes[2] = {{50000.0, 1.0, 1500.0, 1.0}, {50000.0, 1.0, -200.0, 1.0}};
    const double mu[2] = {0.5, 0.5};
    const AxisLook a = axis_track(s, modes, mu);
    const core::Detection d = axis_det(s, a.L, 10, 50000.0, 10.0);
    const PosCovResult pc = s.tm.predict_pos_cov(a.id, a.L.ts_us);
    REQUIRE(pc.s_rbe.m[0][0] == 650.0);
    const std::string text = abort_text([&] { s.run(a.L, {{d}}); });
    if (form == GateForm::COMBINED) {
      CHECK(text == "NUM_CHOL_PIVOT: imm.update");
    } else {
      CHECK(text == "NUM_CHOL_PIVOT: assoc.gate");
    }
  }
}
