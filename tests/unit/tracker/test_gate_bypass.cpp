// SPDX-License-Identifier: MIT
// The test seam gate_bypass of CH07 7.6 (CH14 14.5.1, harness gate = BYPASS) through the TrackManager of the test-hooks
// build (PHAROS_TEST_HOOKS, pu_tracker_th): the look's own track takes a detection that ordinary gating rejects and
// that the EQ-07-033 range condition drops, the gate record holds the computed statistics, the other tracks still gate,
// and the IPDA-PDA gate set of the own track takes such a detection as well. The same scenes with the hook off give the
// release behaviour. The seam serves single-source looks (CH14 14.5.7, miss probability 1 - P_d): a detection of
// another origin in a look, also beside an own miss, or the seam without an origin, ends the run with E-RES INTERNAL.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "control/tracker/gate.hpp"
#include "control/tracker/imm.hpp"
#include "control/tracker/measurement.hpp"
#include "control/trackmgmt/track_manager.hpp"
#include "core/errors.hpp"
#include "core/test_hooks.hpp"
#include "gate_expect.hpp"
#include "tracker_test_util.hpp"

#if !defined(PHAROS_TEST_HOOKS)
#error "test_gate_bypass.cpp checks a test-hooks build of the tracker (PHAROS_TEST_HOOKS)"
#endif

using namespace sim;
using namespace sim::control;

namespace {

struct Use {
  DetectionId det;
  core::records::Assoc assoc;
  TrackId track;
};

struct RecSink final : TrackManagerSink {
  std::vector<LookOutcome> outcomes;
  std::vector<TrackRecord> recs;
  std::vector<DetectionId> unassoc;
  std::vector<Use> uses;
  JobId request_host_look(TrackId, LookKind, Time) override { return 1; }
  void track_record(const TrackRecord& r) override { recs.push_back(r); }
  void look_outcome(const LookOutcome& o, const LookFacts&) override { outcomes.push_back(o); }
  void unassociated(DetectionId d, JobId, Time) override { unassoc.push_back(d); }
  void detection_use(DetectionId d, core::records::Assoc a, TrackId t, Time) override { uses.push_back(Use{d, a, t}); }
  [[nodiscard]] std::vector<TrackRecord> updates() const {
    std::vector<TrackRecord> u;
    for (const TrackRecord& r : recs)
      if (r.kind == TrackRecordKind::UPDATE) u.push_back(r);
    return u;
  }
  [[nodiscard]] const Use* use_of(DetectionId d) const {
    for (const Use& u : uses)
      if (u.det == d) return &u;
    return nullptr;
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

const Target kT1{Vec<3>{{0.0, 80000.0, 5000.0}}, Vec<3>{{250.0, 0.0, 0.0}}};
const Target kT2{Vec<3>{{40000.0, 60000.0, 4000.0}}, Vec<3>{{-150.0, 100.0, 0.0}}};

ClassId aircraft() {
  ClassId c{};
  std::memcpy(c.name, "aircraft", 9);
  return c;
}

// The test's origin of the detections of a look: those listed in `foreign` come from another source than the look's
// target, every other one from the look's target.
struct Origin final : core::test_hooks::IDetectionOrigin {
  std::vector<DetectionId> foreign;
  [[nodiscard]] bool from_look_target(const core::Detection& d) const override {
    return std::find(foreign.begin(), foreign.end(), d.id) == foreign.end();
  }
};

// A track manager with the FakeRadar of the unit and one class, its test hooks set at construction (with the
// detection origin of the scene, or none).
struct Scene {
  tt::FakeRadar radar;
  TrackerConfig cfg;
  std::vector<ClassParams> classes;
  RecSink sink;
  Origin origin;
  TrackManager tm;
  DetectionId next_det = 1;
  JobId next_job = 100;
  Scene(const TrackerConfig& c, bool bypass, bool with_origin = true)
      : cfg(c), classes(make_classes()), tm(cfg, radar, classes) {
    tm.connect(sink);
    core::test_hooks::TrackerHooks h;
    h.gate_bypass = bypass;
    h.origin = with_origin ? &origin : nullptr;
    tm.set_test_hooks(h);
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
  LookExec look(TrackId id, core::DwellKind kind, Time t0) {
    LookExec L{};
    L.job = next_job++;
    L.kind = kind;
    L.track = id;
    L.t0_us = t0;
    L.ts_us = t0 + 300;
    L.k = 1;
    L.combine = 1;
    L.threshold_lin = -std::log(1e-6);
    const PosCovResult pc = tm.predict_pos_cov(id, L.ts_us);
    for (int i = 0; i < 5; ++i) {
      L.waveform[i] = static_cast<std::int8_t>(i < 1 ? 8 : 0);
      L.r_hat_m[i] = pc.r_m;
      L.b_hat_rad[i] = pc.b_rad;
      L.e_hat_rad[i] = pc.e_rad;
    }
    return L;
  }
  // One look with one dwell; `foreign` lists the detections of dwell0 that do not come from the look's target.
  void run(const LookExec& L, const std::vector<core::Detection>& dwell0, std::vector<DetectionId> foreign = {}) {
    origin.foreign = std::move(foreign);
    core::LookReturn ret{};
    ret.look_start_us = L.ts_us;
    ret.k = L.k;
    ret.combine = core::Combine::BLAIR_OR;
    ret.dwells[0].key = DwellKey{L.ts_us, 0};
    ret.dwells[0].executed = true;
    ret.dwells[0].det = dwell0;
    tm.on_look_end(L, ret, L.ts_us + 1000);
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

// Cue and two INIT looks 0.1 s apart (n_init = 2 of tt::two_look_init), then `looks` TRACK looks 1 s apart with a
// detection near the truth each. Every detection is inside every gate, so the hook does not change the state.
TrackId mature_track(Scene& s, const Target& tg, Time t_cue, std::uint32_t cue_id, int looks) {
  s.tm.on_cue(s.cue(tg, t_cue, cue_id), t_cue);
  const TrackId id = s.tm.live_tracks().back();
  for (int n = 0; n < 2; ++n) {
    const LookExec L = s.look(id, core::DwellKind::INIT, t_cue + 100000 * n);
    s.run(L, {s.det(tg, L.ts_us, 10, 0.1e-3 * (n == 0 ? 1.0 : -1.0), -0.1e-3)});
  }
  for (int n = 0; n < looks; ++n) {
    const LookExec L = s.look(id, core::DwellKind::TRACK, t_cue + 1000000 * (n + 1));
    const double sgn = (n % 2 == 0) ? 1.0 : -1.0;
    s.run(L, {s.det(tg, L.ts_us, 10, 0.2e-3 * sgn, -0.1e-3 * sgn)});
    REQUIRE(s.sink.outcomes.back().job_id == L.job);
    REQUIRE(s.sink.outcomes.back().detected);
  }
  return id;
}

bool same_bits(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

// The RunAbort that f throws, as "<class> <source> <rule>: <message>"; "" if nothing is thrown.
template <class F>
std::string abort_of(F&& f) {
  try {
    f();
  } catch (const core::RunAbort& e) {
    const bool res = e.error().cls == core::ErrorClass::RES;
    const bool tracker = e.error().src == core::Source::TRACKER;
    return std::string(res ? "RES " : "other ") + (tracker ? "TRACKER " : "other ") + e.what();
  }
  return "";
}

// EQ-07-033 for the MODE-UNION form on a one-detection dwell: false when the range condition drops the track.
bool range_keeps(const Scene& s, const Track& c, const core::Detection& d) {
  const tt::RangePreds rp = tt::range_preds(s.radar.geo().site, c, d.t_meas_us);
  const double rr = detection_meas(d).r.m[0][0];
  return form_range_candidate(GateForm::MODE_UNION, rp.comb, std::span<const RangePred>(rp.mode.data(), 2), rr, 16.0,
                              d.range_m, d.range_m);
}

constexpr Time kLook = 11000000;

}  // namespace

TEST_CASE("gate_bypass (CH07 7.6, CH14 14.5.1): the own track takes a detection that its gate and the range condition "
          "reject",
          "[tracker][seam][gate_bypass]") {
  // A track after eight TRACK looks; a detection of its own look 3 km beyond the truth in range: d2_g > gamma_3 and
  // outside the EQ-07-033 interval of every mode. Without the hook it is a miss (release behaviour); with the hook
  // the own track is updated with it and the records hold the computed statistics.
  for (const bool bypass : {false, true}) {
    INFO("gate_bypass " << bypass);
    Scene s(tt::two_look_init(), bypass);
    const TrackId id = mature_track(s, kT1, 1000000, 0, 8);
    const Track before = *s.tm.track(id);
    REQUIRE(before.model.n == 2);
    const LookExec L = s.look(id, core::DwellKind::TRACK, kLook);
    core::Detection d = s.det(kT1, L.ts_us, 10);
    d.range_m += 3000.0;
    const PairGate g = tt::expected_gate(s.radar.geo().site, before, GateForm::MODE_UNION, d);
    INFO("d2_c " << g.comb.d2 << " d2_g " << g.d2_g);
    REQUIRE(g.d2_g > 16.0);
    REQUIRE_FALSE(range_keeps(s, before, d));
    const std::size_t n_upd = s.sink.updates().size();
    s.run(L, {d});
    const LookOutcome& o = s.sink.outcomes.back();
    REQUIRE(o.job_id == L.job);
    const Use* u = s.sink.use_of(d.id);
    REQUIRE(u != nullptr);
    if (!bypass) {
      CHECK_FALSE(o.detected);
      CHECK(s.sink.updates().size() == n_upd);
      REQUIRE_FALSE(s.sink.unassoc.empty());
      CHECK(s.sink.unassoc.back() == d.id);
      CHECK(u->assoc == core::records::Assoc::NO_ASSOC);
      CHECK(s.tm.view(id)->consecutive_misses == 1);
      continue;
    }
    CHECK(o.detected);
    for (const DetectionId x : s.sink.unassoc) CHECK(x != d.id);
    CHECK(u->assoc == core::records::Assoc::OWN);
    CHECK(u->track == id);
    CHECK(s.tm.view(id)->consecutive_misses == 0);
    // The gate record of the pair (7.6.4) with the statistics the gate computed: d2_c in LookOutcome.nis and nis_last,
    // d2_c, d2_g and the deciding mode in the update record.
    CHECK(same_bits(o.nis, g.comb.d2));
    CHECK(same_bits(s.tm.view(id)->nis_last, g.comb.d2));
    const std::vector<TrackRecord> ups = s.sink.updates();
    REQUIRE(ups.size() == n_upd + 1);
    const TrackRecord& r = ups.back();
    REQUIRE(r.det_ids.size() == 1);
    CHECK(r.det_ids[0] == d.id);
    CHECK(same_bits(r.det_d2[0], g.comb.d2));
    CHECK(same_bits(r.d2, g.comb.d2));
    CHECK(same_bits(r.det_d2g[0], g.d2_g));
    REQUIRE(g.mode_g >= 0);
    CHECK(r.det_mode[0] == before.model.kind[static_cast<std::size_t>(g.mode_g)]);
    // The update is the ordinary IMM update with that detection (EQ-07-064, 7.4.6).
    ImmState st = before.imm;
    MeasEntry e{};
    e.comps = MeasComps::RBE;
    e.m = detection_meas(d);
    REQUIRE(imm_update(before.model, st, d.t_meas_us, e).status == num::Status::Ok);
    const Track& after = *s.tm.track(id);
    for (std::size_t j = 0; j < 2; ++j) {
      CHECK(same_bits(after.imm.mu[j], st.mu[j]));
      for (int a = 0; a < 6; ++a) CHECK(same_bits(after.imm.m[j].x.v[a], st.m[j].x.v[a]));
    }
  }
}

// The scene of the next two tests: T1 after eight TRACK looks, then T2 after two INIT looks that follow T1's last look.
struct TwoTracks {
  TrackId t1 = 0;
  TrackId t2 = 0;
};

TwoTracks two_tracks(Scene& s) {
  TwoTracks k;
  k.t1 = mature_track(s, kT1, 1000000, 0, 8);
  s.tm.on_cue(s.cue(kT2, 9500000, 1), 9500000);
  k.t2 = s.tm.live_tracks().back();
  for (int n = 0; n < 2; ++n) {
    const LookExec L = s.look(k.t2, core::DwellKind::INIT, 9500000 + 100000 * n);
    s.run(L, {s.det(kT2, L.ts_us, 10, 0.1e-3 * (n == 0 ? 1.0 : -1.0), -0.1e-3)});
  }
  REQUIRE(k.t2 != k.t1);
  return k;
}

TEST_CASE("gate_bypass (CH07 7.6, CH14 14.5.1): the own track takes the smallest d2_g of the dwell; other tracks gate "
          "as in the release build",
          "[tracker][seam][gate_bypass]") {
  // Own track T1 (eight TRACK looks), second track T2 (two INIT looks after T1's last look). One dwell of T1's look in
  // bin order: A (bin 5) 4 km beyond T1 and B (bin 10) 2 km beyond T1, both from T1's target, and in the release run C
  // (bin 40), a detection of T2's target. A and B are outside T1's gate with d2_g(B) < d2_g(A); A is outside T2's gate
  // and C inside it. Under the hook (a single-source look: A and B) T1 takes B, and the GNN of the other tracks leaves
  // A unassociated. Without the hook T1 takes neither and the GNN gives C to T2. C under the hook is the harness error
  // of the next test.
  for (const bool bypass : {false, true}) {
    INFO("gate_bypass " << bypass);
    Scene s(tt::two_look_init(), bypass);
    const TwoTracks k = two_tracks(s);
    const Track c1 = *s.tm.track(k.t1);
    const Track c2 = *s.tm.track(k.t2);
    const LookExec L = s.look(k.t1, core::DwellKind::TRACK, kLook);
    core::Detection a = s.det(kT1, L.ts_us, 5);
    a.range_m += 4000.0;
    core::Detection b = s.det(kT1, L.ts_us, 10);
    b.range_m += 2000.0;
    const core::Detection c = s.det(kT2, L.ts_us, 40);
    const geo::Site& site = s.radar.geo().site;
    const PairGate ga = tt::expected_gate(site, c1, GateForm::MODE_UNION, a);
    const PairGate gb = tt::expected_gate(site, c1, GateForm::MODE_UNION, b);
    const PairGate gc = tt::expected_gate(site, c1, GateForm::MODE_UNION, c);
    INFO("T1: d2_g A " << ga.d2_g << " B " << gb.d2_g << " C " << gc.d2_g);
    REQUIRE(gb.d2_g > 16.0);
    REQUIRE(gb.d2_g < ga.d2_g);
    REQUIRE(gb.d2_g < gc.d2_g);
    REQUIRE(c2.imm_ready);
    REQUIRE(tt::expected_gate(site, c2, GateForm::MODE_UNION, a).d2_g > 16.0);
    REQUIRE(tt::expected_gate(site, c2, GateForm::MODE_UNION, c).d2_g <= 16.0);
    if (bypass) {
      s.run(L, {a, b});
    } else {
      s.run(L, {a, b, c}, {c.id});
    }
    const LookOutcome& o = s.sink.outcomes.back();
    REQUIRE(o.job_id == L.job);
    const Use* ua = s.sink.use_of(a.id);
    const Use* ub = s.sink.use_of(b.id);
    REQUIRE(ua != nullptr);
    REQUIRE(ub != nullptr);
    CHECK(ua->assoc == core::records::Assoc::NO_ASSOC);
    if (bypass) {
      CHECK(o.detected);
      CHECK(ub->assoc == core::records::Assoc::OWN);
      CHECK(ub->track == k.t1);
      CHECK(same_bits(o.nis, gb.comb.d2));
      CHECK(s.sink.use_of(c.id) == nullptr);
    } else {
      CHECK_FALSE(o.detected);
      CHECK(ub->assoc == core::records::Assoc::NO_ASSOC);
      const Use* uc = s.sink.use_of(c.id);
      REQUIRE(uc != nullptr);
      CHECK(uc->track == k.t2);
      CHECK(uc->assoc != core::records::Assoc::NO_ASSOC);
      CHECK(uc->assoc != core::records::Assoc::OWN);
    }
  }
}

TEST_CASE("OWN-ECHO leaves the other detection unassigned after gate bypass", "[tracker][gate_bypass][REQ-RAD-038]") {
  TrackerConfig cfg = tt::two_look_init();
  cfg.own_echo = true;
  Scene s(cfg, true);
  const TwoTracks k = two_tracks(s);
  const auto L = s.look(k.t1, core::DwellKind::TRACK, kLook);
  // Both detections represent the look target. The second falls in the neighbor's gate.
  const auto first = s.det(kT1, L.ts_us, 10);
  const auto second = s.det(kT2, L.ts_us, 40);
  s.run(L, {first, second});
  const auto* a = s.sink.use_of(first.id);
  const auto* b = s.sink.use_of(second.id);
  REQUIRE(a != nullptr);
  REQUIRE(b != nullptr);
  CHECK(a->assoc == core::records::Assoc::OWN);
  CHECK(a->track == k.t1);
  CHECK(b->assoc == core::records::Assoc::NO_ASSOC);
  CHECK(b->track == 0);
  CHECK(s.sink.outcomes.back().n_opp_updates == 0);
}

TEST_CASE("gate_bypass (CH14 14.5.7): a detection of another origin is a harness error, also beside an own miss; the "
          "seam needs an origin",
          "[tracker][seam][gate_bypass]") {
  // The scene of the previous test. T1's look returns only C, a detection of T2's target inside T2's gate: T1's own
  // target missed. Without the hook T1 misses and the GNN gives C to T2. Under the hook the seam would make C a hit of
  // T1, so the look ends the run with E-RES INTERNAL (source TRACKER) before any association: no outcome, no use.
  for (const bool bypass : {false, true}) {
    INFO("gate_bypass " << bypass);
    Scene s(tt::two_look_init(), bypass);
    const TwoTracks k = two_tracks(s);
    const LookExec L = s.look(k.t1, core::DwellKind::TRACK, kLook);
    const core::Detection c = s.det(kT2, L.ts_us, 40);
    REQUIRE(tt::expected_gate(s.radar.geo().site, *s.tm.track(k.t2), GateForm::MODE_UNION, c).d2_g <= 16.0);
    const std::size_t outcomes = s.sink.outcomes.size();
    const std::string text = abort_of([&] { s.run(L, {c}, {c.id}); });
    if (!bypass) {
      CHECK(text.empty());
      REQUIRE(s.sink.outcomes.size() == outcomes + 1);
      CHECK(s.sink.outcomes.back().job_id == L.job);
      CHECK_FALSE(s.sink.outcomes.back().detected);
      const Use* uc = s.sink.use_of(c.id);
      REQUIRE(uc != nullptr);
      CHECK(uc->track == k.t2);
      CHECK(uc->assoc != core::records::Assoc::NO_ASSOC);
      CHECK(uc->assoc != core::records::Assoc::OWN);
      continue;
    }
    CHECK(text == "RES TRACKER INTERNAL: gate_bypass: detection " + std::to_string(c.id) + " of job " +
                      std::to_string(L.job) + " is not from the target of the look");
    CHECK(s.sink.outcomes.size() == outcomes);
    CHECK(s.sink.use_of(c.id) == nullptr);
  }
  // C beside A and B of the previous test, which come from T1's target: the same harness error.
  {
    Scene s(tt::two_look_init(), true);
    const TwoTracks k = two_tracks(s);
    const LookExec L = s.look(k.t1, core::DwellKind::TRACK, kLook);
    core::Detection a = s.det(kT1, L.ts_us, 5);
    a.range_m += 4000.0;
    core::Detection b = s.det(kT1, L.ts_us, 10);
    b.range_m += 2000.0;
    const core::Detection c = s.det(kT2, L.ts_us, 40);
    const std::size_t outcomes = s.sink.outcomes.size();
    CHECK(abort_of([&] { s.run(L, {a, b, c}, {c.id}); }) ==
          "RES TRACKER INTERNAL: gate_bypass: detection " + std::to_string(c.id) + " of job " + std::to_string(L.job) +
              " is not from the target of the look");
    CHECK(s.sink.outcomes.size() == outcomes);
    CHECK(s.sink.use_of(b.id) == nullptr);
  }
  // The seam without an origin cannot tell: the first look it serves, the first INIT look of a track, ends the run.
  {
    Scene s(tt::two_look_init(), true, false);
    s.tm.on_cue(s.cue(kT1, 1000000, 0), 1000000);
    const TrackId id = s.tm.live_tracks().back();
    const LookExec L = s.look(id, core::DwellKind::INIT, 1000000);
    const core::Detection d = s.det(kT1, L.ts_us, 10);
    CHECK(abort_of([&] { s.run(L, {d}); }) ==
          "RES TRACKER INTERNAL: gate_bypass without a detection origin, job " + std::to_string(L.job));
  }
}

TEST_CASE("gate_bypass (CH07 7.6.7, CH14 14.5.1): the IPDA-PDA gate set of the own track takes a detection outside "
          "its gate",
          "[tracker][seam][gate_bypass]") {
  // IPDA-PDA with false alarms ON (7.6.7) on a track after eight TRACK looks: one detection inside the gate and one
  // whose range offset puts its d2_g between 25 and 100. Without the hook the gate set is the first detection and the
  // second is unassociated; with the hook both are in the gate set, in bin order, with their computed statistics.
  for (const bool bypass : {false, true}) {
    INFO("gate_bypass " << bypass);
    TrackerConfig cfg = tt::two_look_init();
    cfg.assoc = AssocVariant::IPDA_PDA;
    cfg.false_alarms_on = true;
    cfg.opportunistic = false;
    Scene s(cfg, bypass);
    const TrackId id = mature_track(s, kT1, 1000000, 0, 8);
    const Track c = *s.tm.track(id);
    const LookExec L = s.look(id, core::DwellKind::TRACK, kLook);
    const core::Detection in = s.det(kT1, L.ts_us, 10, 0.1e-3, -0.1e-3, 60.0);
    core::Detection out{};
    PairGate go{};
    for (int n = 1; n <= 10000; ++n) {
      out = s.det(kT1, L.ts_us, 12, 0.0, 0.0, 20.0);
      out.range_m += 2.0 * n;
      go = tt::expected_gate(s.radar.geo().site, c, GateForm::MODE_UNION, out);
      if (go.d2_g > 25.0) break;
    }
    INFO("d2_g of the outside detection " << go.d2_g);
    REQUIRE(go.d2_g > 25.0);
    REQUIRE(go.d2_g < 100.0);
    const PairGate gi = tt::expected_gate(s.radar.geo().site, c, GateForm::MODE_UNION, in);
    REQUIRE(gi.d2_g <= 16.0);
    const std::size_t rec0 = s.sink.recs.size();
    s.run(L, {in, out});
    REQUIRE(s.sink.recs.size() == rec0 + 1);
    const TrackRecord& rec = s.sink.recs.back();
    CHECK(s.sink.outcomes.back().detected);
    const Use* uo = s.sink.use_of(out.id);
    REQUIRE(uo != nullptr);
    if (!bypass) {
      REQUIRE(rec.det_ids.size() == 1);
      CHECK(rec.det_ids[0] == in.id);
      CHECK(uo->assoc == core::records::Assoc::NO_ASSOC);
      continue;
    }
    REQUIRE(rec.det_ids.size() == 2);
    CHECK(rec.det_ids[0] == in.id);
    CHECK(rec.det_ids[1] == out.id);
    CHECK(same_bits(rec.det_d2[1], go.comb.d2));
    CHECK(same_bits(rec.det_d2g[1], go.d2_g));
    CHECK(uo->assoc == core::records::Assoc::OWN);
    CHECK(uo->track == id);
  }
}
