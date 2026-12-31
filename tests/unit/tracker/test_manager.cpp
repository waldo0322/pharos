// SPDX-License-Identifier: MIT
// Track manager runs (CH07 7.1.3): single-target cue -> ACQUIRE -> IMMEDIATE confirmation -> track looks -> misses ->
// deletion; REQ-TRK-016 timing, REQ-TRK-014 (miss counting per track), opportunistic updates, REQ-TRK-004
// (FIRST-DWELL range rule), the TV-TRK-024 BLAIR-OR k = 2 initialisation cases, REQ-TRK-003 (prediction queries do
// not change the result), the planning functions of 7.13.3 for an unknown track and for a predicted position at or
// above the radar, and the TM_TICK rules of 7.10.3 (covariance guard, running-look skip).
#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>

#include <pharos/geo.hpp>

#include "control/trackmgmt/track_manager.hpp"
#include "core/geo/errors.hpp"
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
  std::set<TrackId> running;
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
  void warn(std::string_view w, TrackId, Time) override { warns.emplace_back(w); }
  bool look_running(TrackId id) const override { return running.count(id) != 0; }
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
  explicit Scene(const TrackerConfig& c) : cfg(c), classes(make_classes()), tm(cfg, radar, classes) { tm.connect(sink); }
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
  LookExec look(TrackId id, core::DwellKind kind, Time t0, int k) {
    LookExec L{};
    L.job = next_job++;
    L.kind = kind;
    L.track = id;
    L.t0_us = t0;
    L.ts_us = t0 + 300;
    L.k = static_cast<std::uint8_t>(k);
    L.threshold_lin = radar.threshold_lin(k);
    L.combine = 1;
    const PosCovResult pc = tm.predict_pos_cov(id, L.ts_us);
    for (int i = 0; i < 5; ++i) {
      L.waveform[i] = static_cast<std::int8_t>(i < k ? 8 : 0);
      L.r_hat_m[i] = pc.r_m;
      L.b_hat_rad[i] = pc.b_rad;
      L.e_hat_rad[i] = pc.e_rad;
    }
    return L;
  }
  // One look whose dwell i holds the detections dets[i].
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

// Cue at 1 s and two INIT looks 0.1 s apart (IMMEDIATE confirmation under tt::two_look_init).
TrackId start_track(Scene& s, const Target& tg, Time t_cue, std::uint32_t cue_id) {
  s.tm.on_cue(s.cue(tg, t_cue, cue_id), t_cue);
  const TrackId id = s.tm.live_tracks().back();
  for (int n = 0; n < 2; ++n) {
    const LookExec L = s.look(id, core::DwellKind::INIT, t_cue + 100000 * n, 1);
    s.run(L, {{s.det(tg, L.ts_us, 10, 0.1e-3 * (n == 0 ? 1.0 : -1.0), -0.1e-3)}});
  }
  return id;
}

// A confirmed track of tg from a cue and detections without errors: the cue at 1 s, two INIT looks and a look every
// second until t_last.
TrackId track_without_errors(Scene& s, const Target& tg, Time t_last) {
  core::Cue q = s.cue(tg, 1000000, 0);
  const geo::Rbe z = geo::enu_to_rbe(s.radar.geo().site, tg.at(q.t_us));
  q.bearing_rad = z.b_rad;
  q.elevation_rad = z.e_rad;
  s.tm.on_cue(q, q.t_us);
  const TrackId id = s.tm.live_tracks().back();
  for (const Time t : {Time{1000000}, Time{1100000}}) {
    const LookExec L = s.look(id, core::DwellKind::INIT, t, 1);
    s.run(L, {{s.det(tg, L.ts_us, 10)}});
  }
  for (Time t = 2000000; t <= t_last; t += 1000000) {
    const LookExec L = s.look(id, core::DwellKind::TRACK, t, 1);
    s.run(L, {{s.det(tg, L.ts_us, 10)}});
  }
  return id;
}

// The time after t at which the predicted path of the track passes the vertical axis of the radar.
Time overhead_time(const Scene& s, TrackId id, Time t) {
  for (int n = 0; n < 5; ++n) {
    const PredictResult r = s.tm.predict_state(id, t);
    const double* x = r.x_pred.v;
    t += std::llround(-1e6 * (x[0] * x[3] + x[1] * x[4]) / (x[3] * x[3] + x[4] * x[4]));
  }
  return t;
}

}  // namespace

TEST_CASE("Track manager: single-target life cycle (cue, ACQUIRE, IMMEDIATE, track, delete)", "[tracker][manager][TST-TRK-016]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  REQUIRE(id == 1);
  REQUIRE(s.sink.init_q.size() == 1);
  CHECK(s.sink.init_q[0].second == 1000000);
  // REQ-TRK-016: TRACK_CONFIRM at the LOOK_END microsecond of the last ACQUIRE look (t0 1.1 s, t_s + 1 dwell).
  REQUIRE(s.sink.confirm_q.size() == 1);
  CHECK(s.sink.confirm_q[0].second == 1100000 + 300 + 1000);
  const TrackView* v = s.tm.view(id);
  REQUIRE(v != nullptr);
  CHECK(v->status == TrackStatus::CONFIRMED);
  CHECK(v->p_exist == 1.0 - 1e-12);
  CHECK(v->consecutive_misses == 0);
  CHECK(v->n_looks == 2);
  CHECK(s.sink.host_kind.size() == 1);  // the second INIT look was requested after the first
  CHECK(s.sink.host_kind[0] == LookKind::INIT);
  // Track looks every second with detections.
  for (int n = 2; n <= 12; ++n) {
    const LookExec L = s.look(id, core::DwellKind::TRACK, Time{1000000} * n, 1);
    s.run(L, {{s.det(kT1, L.ts_us, 10, 0.5e-3 * std::sin(n), 0.4e-3 * std::cos(n))}});
  }
  v = s.tm.view(id);
  REQUIRE(v != nullptr);
  CHECK(v->n_looks == 13);
  CHECK(v->n_hits == 13);
  CHECK(v->nis_dim == 3);
  const Vec<3> truth = kT1.at(v->t_last_update_us);
  for (int a = 0; a < 3; ++a) CHECK(std::fabs(v->x_upd.v[a] - truth.v[a]) < 300.0);
  CHECK(std::isfinite(v->pd_hat));
  CHECK(v->meas_last.has_value());
  // Misses until the existence rule deletes the track.
  int misses = 0;
  for (int n = 13; n <= 40 && s.tm.view(id) != nullptr; ++n) {
    const LookExec L = s.look(id, core::DwellKind::TRACK, Time{1000000} * n, 1);
    s.run(L, {{}});
    ++misses;
  }
  CHECK(s.tm.view(id) == nullptr);
  REQUIRE(!s.sink.ends.empty());
  CHECK(s.sink.ends.back().reason == EndReason::EXISTENCE);
  CHECK(s.sink.ends.back().consecutive_misses == misses);
  REQUIRE(!s.sink.hook_deleted.empty());
  CHECK(s.sink.hook_deleted.back().second == EndReason::EXISTENCE);
  INFO("misses to deletion " << misses);
  CHECK(misses >= 2);
  CHECK(misses <= 8);
  // The deleting look's outcome carries the view just before removal.
  CHECK(s.sink.outcomes.back().deleted);
  CHECK(s.sink.outcomes.back().view_after.id == id);
}

TEST_CASE("Track manager: misses count only on own looks; opportunistic updates (REQ-TRK-014)", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId a = start_track(s, kT1, 1000000, 0);
  const TrackId b = start_track(s, kT2, 1500000, 1);
  REQUIRE(a == 1);
  REQUIRE(b == 2);
  // Alternate looks; track a's looks miss, track b's looks detect.
  for (int n = 0; n < 3; ++n) {
    const LookExec la = s.look(a, core::DwellKind::TRACK, 3000000 + Time{1000000} * n, 1);
    s.run(la, {{}});
    const LookExec lb = s.look(b, core::DwellKind::TRACK, 3500000 + Time{1000000} * n, 1);
    s.run(lb, {{s.det(kT2, lb.ts_us, 20)}});
  }
  CHECK(s.tm.view(a)->n_looks == 2 + 3);
  CHECK(s.tm.view(a)->consecutive_misses == 3);
  CHECK(s.tm.view(b)->n_looks == 2 + 3);
  CHECK(s.tm.view(b)->consecutive_misses == 0);
  // Track b's look also returns target a: an opportunistic update of a ends a's miss run without counting a look.
  const LookExec lb = s.look(b, core::DwellKind::TRACK, 6500000, 1);
  s.run(lb, {{s.det(kT2, lb.ts_us, 20), s.det(kT1, lb.ts_us, 30)}});
  const TrackView* va = s.tm.view(a);
  REQUIRE(va != nullptr);
  CHECK(va->n_opp == 1);
  CHECK(va->n_looks == 5);
  CHECK(va->consecutive_misses == 0);
  CHECK(va->t_last_update_us == lb.ts_us);
  CHECK(s.sink.outcomes.back().n_opp_updates == 1);
}

TEST_CASE("Track manager: FIRST-DWELL range rule (REQ-TRK-004)", "[tracker][manager]") {
  // 7.6.5: every dwell with detections is a group of its own and each group updates once with one detection; under
  // FIRST-DWELL only the look's first assigned detection gives a range component (7.2.2).
  for (const RangePerLook rule : {RangePerLook::FIRST_DWELL, RangePerLook::ALL_DWELLS}) {
    TrackerConfig cfg = tt::two_look_init();
    cfg.range_per_look = rule;
    Scene s(cfg);
    const TrackId id = start_track(s, kT1, 1000000, 0);
    const LookExec L = s.look(id, core::DwellKind::TRACK, 2000000, 3);
    const std::size_t n0 = s.sink.recs.size();
    s.run(L, {{s.det(kT1, L.ts_us, 10)}, {s.det(kT1, L.ts_us + 1000, 10)}, {s.det(kT1, L.ts_us + 2000, 10)}});
    REQUIRE(s.sink.recs.size() == n0 + 3);
    int n_range = 0;
    for (std::size_t i = 0; i < 3; ++i) {
      const TrackRecord& r = s.sink.recs[n0 + i];
      INFO("dwell " << i);
      CHECK(r.kind == TrackRecordKind::UPDATE);
      CHECK(r.det_ids.size() == 1);
      CHECK(r.t_post_us == L.ts_us + 1000 * static_cast<Time>(i));
      CHECK(r.m_dim == ((rule == RangePerLook::FIRST_DWELL && i > 0) ? 2 : 3));
      // EQ-11-021: d2 covers the components that the update used; det_d2 always holds the three-component statistic.
      if (r.m_dim == 3) {
        CHECK(r.d2 == r.det_d2.front());
        ++n_range;
      } else {
        CHECK(tt::rel(r.d2, tt::angle_statistic(r.nu_first, r.s_first)) < 1e-12);
        CHECK(r.d2 < r.det_d2.front());
      }
    }
    CHECK(n_range == (rule == RangePerLook::FIRST_DWELL ? 1 : 3));
  }
}

TEST_CASE("TV-TRK-024 BLAIR-OR k = 2 initialisation looks", "[tracker][manager][TV-TRK-024][TST-TRK-015]") {
  TrackerConfig cfg{};
  cfg.init_dwells = 2;
  Scene s(cfg);
  s.tm.on_cue(s.cue(kT1, 1000000, 0), 1000000);
  const TrackId id = s.tm.live_tracks().back();
  // Dwell 0 misses, dwell 1 detects: the look is a hit and the fix is dwell 1's detection.
  LookExec L = s.look(id, core::DwellKind::INIT, 1000000, 2);
  core::Detection d1 = s.det(kT1, L.ts_us, 10);
  s.run(L, {{}, {d1}});
  const Track* t = s.tm.track(id);
  REQUIRE(t != nullptr);
  CHECK(t->acq.n_init_fixes == 1);
  CHECK(t->n_hits == 1);
  CHECK(t->fixes.size() == 2);
  CHECK(t->meas_last.has_value());
  CHECK(t->meas_last->t_meas_us == d1.t_meas_us);
  // A look with only a domain_warn detection is a hit but gives no fix.
  L = s.look(id, core::DwellKind::INIT, 1100000, 2);
  core::Detection dw = s.det(kT1, L.ts_us, 10);
  dw.domain_warn = true;
  s.run(L, {{dw}, {}});
  t = s.tm.track(id);
  REQUIRE(t != nullptr);
  CHECK(t->n_hits == 2);
  CHECK(t->acq.n_init_fixes == 1);
  CHECK(t->status == TrackStatus::INIT);
}

TEST_CASE("Track manager: ACQUIRE at the defaults n_init = 8, init_max_looks = 12 (REQ-TRK-015, REQ-TRK-016)",
          "[tracker][manager][TST-TRK-015][TST-TRK-016]") {
  const TrackerConfig def{};
  REQUIRE(def.n_init == 8);
  REQUIRE(def.init_max_looks == 12);
  // Cue at 1 s; INIT look n (1, 2, ...) starts at 1 s + 0.1 s (n - 1). '1': the look returns a detection near the
  // truth (a fix), '0': it returns nothing.
  const auto acquire = [](Scene& s, std::string_view pattern) {
    s.tm.on_cue(s.cue(kT1, 1000000, 0), 1000000);
    const TrackId id = s.tm.live_tracks().back();
    for (std::size_t n = 0; n < pattern.size(); ++n) {
      const LookExec L = s.look(id, core::DwellKind::INIT, 1000000 + 100000 * static_cast<Time>(n), 1);
      if (pattern[n] == '1') {
        s.run(L, {{s.det(kT1, L.ts_us, 10, (n % 2 == 0 ? 0.1e-3 : -0.1e-3), -0.1e-3)}});
      } else {
        s.run(L, {{}});
      }
    }
    return id;
  };
  constexpr Time kLook12End = 1000000 + 100000 * 11 + 300 + 1000;   // LOOK_END of look 12 (t_s + one dwell)
  {  // Looks 4 - 7 miss: the eighth fix comes with look 12, which completes ACQUIRE and confirms (IMMEDIATE).
    Scene s(def);
    const TrackId id = acquire(s, "111000011111");
    const Track* t = s.tm.track(id);
    REQUIRE(t != nullptr);
    CHECK(t->status == TrackStatus::CONFIRMED);
    CHECK(t->acq.n_init_looks == 12);
    CHECK(t->acq.n_init_fixes == 8);
    CHECK(t->fixes.size() == 9);   // the cue and eight fixes (EQ-07-037)
    REQUIRE(s.sink.confirm_q.size() == 1);
    CHECK(s.sink.confirm_q[0].second == kLook12End);   // REQ-TRK-016
    std::size_t init_states = 0;
    for (const TrackRecord& r : s.sink.recs) {
      if (r.kind != TrackRecordKind::INIT_STATE) continue;
      ++init_states;
      CHECK(r.t_post_us == 1000000 + 100000 * 11 + 300);   // t_ref: the last fix (EQ-07-039)
    }
    CHECK(init_states == 1);
    CHECK(s.sink.host_kind.size() == 11);   // an INIT request after each of looks 1 - 11, none after look 12
    for (const LookKind k : s.sink.host_kind) CHECK(k == LookKind::INIT);
    CHECK(s.sink.ends.empty());
  }
  {  // Seven fixes in twelve looks: the track lives through look 11 and ends with INIT_FAIL at look 12.
    Scene s(def);
    const TrackId id = acquire(s, "11111110000");
    const Track* t = s.tm.track(id);
    REQUIRE(t != nullptr);
    CHECK(t->status == TrackStatus::INIT);
    CHECK(t->acq.n_init_looks == 11);
    CHECK(t->acq.n_init_fixes == 7);
    CHECK(s.sink.host_kind.size() == 11);
    const LookExec L = s.look(id, core::DwellKind::INIT, 1000000 + 100000 * 11, 1);
    s.run(L, {{}});
    CHECK(s.tm.track(id) == nullptr);
    CHECK(s.tm.live_tracks().empty());
    REQUIRE(s.sink.ends.size() == 1);
    CHECK(s.sink.ends[0].reason == EndReason::INIT_FAIL);
    CHECK(s.sink.hook_deleted.empty());     // no hook for a track that was never confirmed
    CHECK(s.sink.confirm_q.empty());
    CHECK(s.sink.host_kind.size() == 11);   // no request after look 12
    REQUIRE(!s.sink.outcomes.empty());
    CHECK(s.sink.outcomes.back().deleted);
  }
}

TEST_CASE("Track manager: prediction queries do not change the run (REQ-TRK-003)", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s1(cfg);
  Scene s2(cfg);
  const auto drive = [](Scene& s, bool query) {
    const TrackId id = start_track(s, kT1, 1000000, 0);
    for (int n = 2; n <= 8; ++n) {
      if (query)
        for (int q = 0; q < 100; ++q) {
          (void)s.tm.predict_state(id, Time{1000000} * n - 37 * q);
          (void)s.tm.predict_pos_cov(id, Time{1000000} * n + 11 * q);
          (void)s.tm.accel_estimate(id, Time{1000000} * n + q);
          (void)s.tm.plan_pd(id, 8, 2, Time{1000000} * n, static_cast<std::uint8_t>(q % 2));
          (void)s.tm.expected_snr_db(id, 8, 1, Time{1000000} * n);
        }
      const LookExec L = s.look(id, core::DwellKind::TRACK, Time{1000000} * n, 1);
      s.run(L, {{s.det(kT1, L.ts_us, 10, 0.3e-3, -0.2e-3)}});
    }
    return id;
  };
  const TrackId a = drive(s1, false);
  const TrackId b = drive(s2, true);
  const TrackView* va = s1.tm.view(a);
  const TrackView* vb = s2.tm.view(b);
  REQUIRE(va != nullptr);
  REQUIRE(vb != nullptr);
  CHECK(std::memcmp(&va->x_upd, &vb->x_upd, sizeof(va->x_upd)) == 0);
  CHECK(std::memcmp(&va->p_upd, &vb->p_upd, sizeof(va->p_upd)) == 0);
  CHECK(std::memcmp(va->mu, vb->mu, sizeof(va->mu)) == 0);
  CHECK(va->p_exist == vb->p_exist);
  CHECK(va->t_last_update_us == vb->t_last_update_us);
}

TEST_CASE("Track manager: predict_pos_cov of an unknown track gives NO_TRACK and NaN in every value",
          "[tracker][manager]") {
  Scene s(tt::two_look_init());
  const PosCovResult r = s.tm.predict_pos_cov(99, 1000000);
  CHECK(r.status == PlanStatus::NO_TRACK);
  std::vector<double> values{r.r_m, r.b_rad, r.e_rad};
  for (int i = 0; i < 3; ++i) {
    values.push_back(r.p_enu_m.v[i]);
    for (int j = 0; j < 3; ++j) {
      values.push_back(r.p_cov_m2.m[i][j]);
      values.push_back(r.s_rbe.m[i][j]);
    }
  }
  CHECK(values.size() == 24);
  for (const double x : values) CHECK(std::isnan(x));
}

TEST_CASE("Track manager: a predicted position at the radar or straight above it stops the planning functions",
          "[tracker][manager]") {
  using Catch::Matchers::Message;
  SECTION("less than 1 m from the radar: GEO_R_MIN in all three functions") {
    // The target flies through the radar site at 60 s. The last look is at a range of 17.7 km.
    const Target tg{Vec<3>{{0.0, 36000.0, 12000.0}}, Vec<3>{{0.0, -600.0, -200.0}}};
    Scene s(tt::two_look_init());
    const TrackId id = track_without_errors(s, tg, 32000000);
    REQUIRE(s.tm.view(id) != nullptr);
    const Time t0 = overhead_time(s, id, 60000000);
    CHECK(std::abs(t0 - 60000000) < 10000);
    int inside = 0;
    int outside = 0;
    for (Time t = t0 - 4000; t <= t0 + 4000; t += 500) {   // 632 m/s: 0.32 m per step
      const PredictResult p = s.tm.predict_state(id, t);   // has no limit
      REQUIRE(p.status == PlanStatus::OK);
      const double* x = p.x_pred.v;
      const double r = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
      INFO("t = " << t << ", predicted range " << r << " m");
      if (r < 1.0) {
        ++inside;
        CHECK_THROWS_MATCHES(s.tm.predict_pos_cov(id, t), geo::DomainError, Message("GEO_R_MIN"));
        CHECK_THROWS_MATCHES(s.tm.expected_snr_db(id, 8, 1, t), geo::DomainError, Message("GEO_R_MIN"));
        CHECK_THROWS_MATCHES(s.tm.plan_pd(id, 8, 1, t, 0), geo::DomainError, Message("GEO_R_MIN"));
      } else {
        ++outside;
        CHECK(s.tm.predict_pos_cov(id, t).status == PlanStatus::OK);
        CHECK(s.tm.expected_snr_db(id, 8, 1, t).status == PlanStatus::OK);
        CHECK(std::isfinite(s.tm.plan_pd(id, 8, 1, t, 0)));
      }
    }
    CHECK(inside > 0);
    CHECK(outside > 0);
  }
  for (const double z : {10000.0, -10000.0}) {
    DYNAMIC_SECTION("on the vertical axis, 10 km " << (z > 0.0 ? "above" : "below")
                                                    << " the radar: GEO_ZENITH in predict_pos_cov only") {
      // The target passes the axis at 50 s.
      const Target tg{Vec<3>{{0.0, 30000.0, z}}, Vec<3>{{0.0, -600.0, 0.0}}};
      Scene s(tt::two_look_init());
      const TrackId id = track_without_errors(s, tg, 25000000);
      REQUIRE(s.tm.view(id) != nullptr);
      const Time t0 = overhead_time(s, id, 50000000);
      CHECK(std::abs(t0 - 50000000) < 10000);
      const PredictResult p = s.tm.predict_state(id, t0);
      REQUIRE(p.status == PlanStatus::OK);
      REQUIRE(std::hypot(p.x_pred.v[0], p.x_pred.v[1]) < 1e-6 * std::abs(p.x_pred.v[2]));
      CHECK_THROWS_MATCHES(s.tm.predict_pos_cov(id, t0), geo::DomainError, Message("GEO_ZENITH"));
      CHECK(s.tm.expected_snr_db(id, 8, 1, t0).status == PlanStatus::OK);
      CHECK(std::isfinite(s.tm.plan_pd(id, 8, 1, t0, 0)));
      CHECK(s.tm.predict_pos_cov(id, t0 + 1000).status == PlanStatus::OK);   // 0.6 m beside the axis
    }
  }
}

TEST_CASE("Track manager: TM_TICK covariance guard and running-look skip (7.10.3)", "[tracker][manager][TST-TRK-022]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId id = start_track(s, kT1, 1000000, 0);
  // A long coast: at 40 s the angle standard deviation exceeds one two-way beamwidth.
  s.sink.running.insert(id);
  s.tm.on_tm_tick(40000000);
  CHECK(s.tm.view(id) != nullptr);  // skipped: a look is running
  s.sink.running.clear();
  s.tm.on_tm_tick(40000000);
  CHECK(s.tm.view(id) == nullptr);
  REQUIRE(!s.sink.ends.empty());
  CHECK(s.sink.ends.back().reason == EndReason::COVARIANCE);
  CHECK(s.sink.ends.back().sigma_ang > 1.0);
}

TEST_CASE("Track manager: scenario end and policy termination effects", "[tracker][manager]") {
  TrackerConfig cfg = tt::two_look_init();
  Scene s(cfg);
  const TrackId a = start_track(s, kT1, 1000000, 0);
  const TrackId b = start_track(s, kT2, 1500000, 1);
  s.tm.terminate_by_policy(a, EndReason::SHED, 2000000);
  CHECK(s.tm.view(a) == nullptr);
  REQUIRE(s.sink.hook_deleted.size() == 1);
  CHECK(s.sink.hook_deleted[0].second == EndReason::SHED);
  s.tm.on_scenario_end(9000000);
  CHECK(s.tm.view(b) == nullptr);
  CHECK(s.sink.hook_deleted.size() == 1);  // no hook at SCENARIO_END
  CHECK(s.sink.ends.back().reason == EndReason::SCENARIO_END);
  CHECK(s.tm.live_tracks().empty());
}
