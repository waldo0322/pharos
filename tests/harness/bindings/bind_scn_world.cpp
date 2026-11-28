// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_scn_world.cpp. Bindings of the CH10 test vectors that the scenario and target units
// answer: TV-SCN-004 (the TargetIds of the resolved scenario after stage S3, EQ-10-006), TV-SCN-006 (the
// BLAIR-PRESET T1 a_h channel of MDL-TGT-BLAIR6-v1), TV-SCN-008 (PD-LEVEL S_req and cue ranges, EQ-10-013), TV-SCN-009
// (the generator's candidates as its observer receives them, redraws, nesting and the redraw limit of stage S3; the
// observer exists in the test-hooks build only, so this binding is evaluated by pu_tv_pipeline_th_tests),
// TV-SCN-010 (EQ-10-017 on the truth grids of two explicit targets), TV-SCN-011 (Algorithm 10.3, the truth of the
// resolved arc target and its maximum range against the receive window) and TV-SCN-015 (the redraws of a 20-member
// group). Keys: the docstring of tools/python/ch10/tv_emit.py.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <pharos/geo.hpp>

#include "bindings/bindings.hpp"
#include "bindings/scn_common.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/num/gammainv.hpp"
#include "core/num/pd_series.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/toml_tree.hpp"
#include "world/radar/link.hpp"
#include "world/radar/waveform.hpp"
#include "world/scenario/arc.hpp"
#include "world/scenario/cue_level.hpp"
#include "world/scenario/element.hpp"
#include "world/scenario/env.hpp"
#include "world/scenario/minsep.hpp"
#include "world/scenario/scenario.hpp"
#include "world/target/aircraft_seg.hpp"
#include "world/target/blair6.hpp"
#include "world/target/findings.hpp"

namespace sim::test::tv {

namespace {

namespace cfg = sim::core::config;
namespace scn = sim::world::scenario;
namespace target = sim::world::target;
namespace radar = sim::world::radar;

ResolveCase scenario_case(const std::string& text) {
  ResolveCase rc;
  rc.scenario = text;
  return rc;
}

const serial::TomlArray& resolved_targets(const scn::ResolvedScenario& s) {
  const serial::TomlValue* t = s.tree.find("target");
  if (t == nullptr || !t->is_array()) throw TvError("the resolved scenario has no [[target]]");
  return t->as_array();
}

// The ids of the [[target]] elements of the resolved scenario S after stage S3, ascending: the explicit ids that S2
// writes and the member ids the generator assigns (EQ-10-006). Every element must have one (10.3.6).
std::vector<std::int64_t> run_target_ids(const CaseContext& cx, const std::string& scenario) {
  const ScenarioRun r = resolve_scenario(cx, scenario_case(scenario));
  std::vector<std::int64_t> ids;
  for (const serial::TomlValue& t : resolved_targets(accepted(r))) ids.push_back(int_field(t, "id"));
  std::sort(ids.begin(), ids.end());
  return ids;
}

void scn_004(const CaseContext& cx, Actuals& out) {
  const std::string& op = cx.in.str("op");
  std::vector<std::int64_t> ids = run_target_ids(cx, cx.in.str("scenario"));
  if (op == "shared") {
    const std::vector<std::int64_t> other = run_target_ids(cx, cx.in.str("scenario_other"));
    std::vector<std::int64_t> both;
    std::set_intersection(ids.begin(), ids.end(), other.begin(), other.end(), std::back_inserter(both));
    ids = std::move(both);
  } else if (op != "ids") {
    throw TvError("unknown op " + op);
  }
  out.i64s("ids", ids);
}

// T1 - T6 of the BLAIR-PRESET field preset.
int preset_number(const std::string& p) {
  if (p.size() == 2 && p[0] == 'T' && p[1] >= '1' && p[1] <= '6') return p[1] - '0';
  throw TvError("preset " + p + " is not T1 - T6");
}

void scn_006(const CaseContext& cx, Actuals& out) {
  const int n = preset_number(cx.in.str("preset"));
  if (cx.in.str("variant") != "RECON-FIG") throw TvError("variant: only RECON-FIG is bound");
  target::AircraftModelParams prm;
  prm.rise_us = cx.in.i64("rise_us");
  prm.overshoot_us = cx.in.i64("overshoot_us");
  prm.fall_us = cx.in.i64("fall_us");
  // RECON-FIG reads neither the site nor the earth variant (only RECON-TEXT integrates a truth, CH05 5.3.6 rule 1).
  const geo::Site site = geo::make_site(geo::Lla{0.0, 0.0, 0.0}, 0.0, 0.0);
  target::Findings f;
  const target::BlairTarget t =
      target::make_blair_target(n, target::BlairVariant::RECON_FIG, prm, site, geo::EarthVariant::Flat, f);
  if (target::has_error(f)) throw TvError("the Blair target expansion reported an error");
  std::vector<std::int64_t> times;
  std::vector<double> values;
  for (const target::Breakpoint& b : t.motion.a_h) {
    times.push_back(b.t_us);
    values.push_back(b.value);
  }
  out.i64s("a_h_t_us", times);
  out.f64s("a_h_mps2", values);
}

void scn_008(const CaseContext& cx, Actuals& out) {
  const double pfa = cx.in.f64("pfa_lin");
  if (cx.in.str("fluct") != "SW3") throw TvError("fluct: only SW3 is bound");
  const auto snr = scn::cue_snr_required(cx.in.f64("p_star"), pfa, num::Fluct::Scan, 2);   // SW3: scan, m = 2
  if (!snr) throw TvError("the bracket h(-30) < 0 <= h(80) of 10.3.8 does not hold");
  const std::string& op = cx.in.str("op");
  if (op == "s_req") {
    const num::EtaResult eta = num::q_inverse(1, pfa);
    if (eta.status != num::Status::Ok) throw TvError("N4 failed for eta(1, P_fa)");
    out.f64("eta_lin", eta.eta);
    out.f64("hi_db", snr->hi_db);
    out.i64("halvings", snr->halvings);
    out.f64("s_req", snr->s_req);
    out.f64("pd", num::pd_nci(1, eta.eta, num::Fluct::Scan, 2, snr->s_req).pd);
  } else if (op == "r_cue") {
    if (cx.in.str("link") != "PUBLISHED") throw TvError("link: only PUBLISHED is bound");
    const std::int64_t w = cx.in.i64("waveform");
    if (!radar::valid_waveform(static_cast<int>(w))) throw TvError("waveform " + std::to_string(w) + " is no row");
    const scn::CueRange r = scn::cue_range_from_snr(snr->s_req, radar::omega0(radar::LinkVariant::PUBLISHED),
                                                    radar::waveform(static_cast<int>(w)).tau_e_s,
                                                    cx.in.f64("rcs_mean_m2"), cx.in.f64("stc_range_m"),
                                                    cx.in.i64("stc_exponent"));
    out.f64("r_cue_m", r.r_m);
  } else {
    throw TvError("unknown op " + op);
  }
}

const scn::MemberRecord& record_of(const scn::ResolvedScenario& s, std::int64_t tid) {
  for (const scn::MemberRecord& m : s.members)
    if (static_cast<std::int64_t>(m.id) == tid) return m;
  throw TvError("no generator record of TargetId " + std::to_string(tid));
}

std::string outcome_token(scn::AttemptOutcome o) {
  switch (o) {
    case scn::AttemptOutcome::ACCEPTED: return "ACCEPTED";
    case scn::AttemptOutcome::SPAWN: return "SPAWN";
    case scn::AttemptOutcome::MINSEP: return "MINSEP";
  }
  return "?";
}

#if defined(PHAROS_TEST_HOOKS)
// The candidates stage S3 reported while it resolved the case's scenario, in generation order.
class CandidateLog final : public scn::ICandidateObserver {
 public:
  void candidate(const scn::MemberCandidate& c) override { all_.push_back(c); }

  // The candidates of one member, attempt 1, 2, ... in order. They must agree with the generator's attempt record
  // of the member: one candidate per recorded attempt, with the recorded outcome.
  std::vector<scn::MemberCandidate> of(const scn::MemberRecord& rec) const {
    std::vector<scn::MemberCandidate> v;
    for (const scn::MemberCandidate& c : all_)
      if (c.id == rec.id) v.push_back(c);
    const std::string tid = std::to_string(rec.id);
    if (v.size() != rec.attempts.size())
      throw TvError("TargetId " + tid + ": " + std::to_string(v.size()) + " candidates reported, " +
                    std::to_string(rec.attempts.size()) + " attempts recorded");
    for (std::size_t k = 0; k < v.size(); ++k)
      if (v[k].attempt != static_cast<std::int64_t>(k + 1) || v[k].outcome != rec.attempts[k].outcome)
        throw TvError("TargetId " + tid + ": the candidate reported as attempt " + std::to_string(v[k].attempt) +
                      " is not attempt " + std::to_string(k + 1) + " of the generator's record");
    return v;
  }

 private:
  std::vector<scn::MemberCandidate> all_;
};

std::string jcs_of(const serial::TomlValue& v) {
  std::string s;
  if (!serial::write_jcs(serial::to_json(v), s).ok()) throw TvError("JCS refused a resolved target");
  return s;
}

// The samples R0, B0 and h0 are those of the candidates the generator judged, as its observer received them.
void scn_009(const CaseContext& cx, Actuals& out) {
  const std::string& op = cx.in.str("op");
  CandidateLog candidates;
  ResolveCase rc = scenario_case(cx.in.str("scenario"));
  rc.candidates = &candidates;
  const ScenarioRun r = resolve_scenario(cx, rc);
  if (op == "limit") {
    if (!r.s || r.s->ok) throw TvError("the scenario resolved");
    for (const cfg::Message& m : r.log.messages()) {
      if (m.stage != cfg::Stage::kS3 || m.severity != "E-CFG") continue;
      out.str("error", m.rule);
      out.i64("target_id", m.target_id);
      out.i64("attempts", static_cast<std::int64_t>(record_of(*r.s, m.target_id).attempts.size()));
      return;
    }
    throw TvError("stage S3 reported no E-CFG");
  }
  const scn::ResolvedScenario& s = accepted(r);
  const serial::TomlArray& el = resolved_targets(s);
  if (op == "members") {
    std::vector<std::int64_t> id, spawn, attempts;
    std::vector<double> r0, b0, alt, speed, course, rcs, x0, y0, elev;
    for (const serial::TomlValue& t : el) {
      const std::int64_t tid = int_field(t, "id");
      const std::int64_t n = int_field(t, "origin.attempts");
      const std::vector<scn::MemberCandidate> cand = candidates.of(record_of(s, tid));
      if (cand.empty() || cand.back().attempt != n || cand.back().outcome != scn::AttemptOutcome::ACCEPTED)
        throw TvError("TargetId " + std::to_string(tid) + ": no accepted candidate at origin.attempts");
      id.push_back(tid);
      spawn.push_back(int_field(t, "spawn_us"));
      attempts.push_back(n);
      r0.push_back(cand.back().r0_m);
      b0.push_back(cand.back().b0_deg);
      alt.push_back(real_field(t, "segments.alt_m"));
      speed.push_back(real_field(t, "segments.speed_mps"));
      course.push_back(real_field(t, "segments.course_deg"));
      rcs.push_back(real_field(t, "rcs_mean_m2"));
      x0.push_back(real_field(t, "segments.x0_m"));
      y0.push_back(real_field(t, "segments.y0_m"));
      elev.push_back(real_field(t, "derived.spawn_elev_deg"));
    }
    out.i64s("target_id", id);
    out.i64s("spawn_us", spawn);
    out.f64s("r0_m", r0);
    out.f64s("b0_deg", b0);
    out.f64s("alt_m", alt);
    out.f64s("speed_mps", speed);
    out.f64s("course_deg", course);
    out.f64s("rcs_mean_m2", rcs);
    out.i64s("attempts", attempts);
    out.f64s("x0_m", x0);
    out.f64s("y0_m", y0);
    out.f64s("spawn_elev_deg", elev);
  } else if (op == "attempts") {
    const std::int64_t m = cx.in.i64("member");
    if (m < 0 || static_cast<std::size_t>(m) >= el.size()) throw TvError("member " + std::to_string(m));
    const serial::TomlValue& t = el[static_cast<std::size_t>(m)];
    const std::int64_t tid = int_field(t, "id");
    std::vector<std::string> outcomes;
    std::vector<double> r0, b0, alt;
    for (const scn::MemberCandidate& k : candidates.of(record_of(s, tid))) {
      outcomes.push_back(outcome_token(k.outcome));
      r0.push_back(k.r0_m);
      b0.push_back(k.b0_deg);
      alt.push_back(k.h0_m);
    }
    out.i64("target_id", tid);
    out.strs("outcomes", outcomes);
    out.f64s("r0_m", r0);
    out.f64s("b0_deg", b0);
    out.f64s("alt_m", alt);
    out.f64("course_deg", real_field(t, "segments.course_deg"));
    out.f64("spawn_elev_deg", real_field(t, "derived.spawn_elev_deg"));
  } else if (op == "nesting") {
    const ScenarioRun big = resolve_scenario(cx, scenario_case(cx.in.str("scenario_larger")));
    const serial::TomlArray& el_big = resolved_targets(accepted(big));
    const auto attempts_of = [](const serial::TomlArray& a) {
      std::vector<std::int64_t> v;
      for (const serial::TomlValue& t : a) v.push_back(int_field(t, "origin.attempts"));
      return v;
    };
    bool same = el.size() <= el_big.size();
    for (std::size_t i = 0; same && i < el.size(); ++i) same = jcs_of(el[i]) == jcs_of(el_big[i]);
    out.i64s("attempts", attempts_of(el));
    out.i64s("attempts_larger", attempts_of(el_big));
    out.boolean("same_members", same);
  } else {
    throw TvError("unknown op " + op);
  }
}

constexpr EvalFn kScn009 = scn_009;
#else
// TV-SCN-009 reads the candidates of the generator, which only the test-hooks build reports.
constexpr EvalFn kScn009 = nullptr;
#endif

void scn_010(const CaseContext& cx, Actuals& out) {
  const ScenarioRun r = resolve_scenario(cx, scenario_case(cx.in.str("scenario")), true);
  const scn::ResolvedScenario& s = accepted(r);
  if (s.grids.size() != 2) throw TvError("the scenario has " + std::to_string(s.grids.size()) + " targets, not 2");
  const scn::PairViolation v = scn::pair_violation(scn::minsep_params(*s.env), s.grids[0], s.grids[1]);
  out.i64("first_violation_us", v.first_us);
  out.i64("last_violation_us", v.last_us);
}

geo::EarthVariant earth_of(const std::string& e) {
  if (e == "CURVED-SPHERE") return geo::EarthVariant::CurvedSphere;
  if (e == "FLAT") return geo::EarthVariant::Flat;
  throw TvError("earth " + e);
}

target::AirsegVariant airseg_of(const std::string& v) {
  if (v == "LATERAL") return target::AirsegVariant::LATERAL;
  if (v == "LOADFACTOR") return target::AirsegVariant::LOADFACTOR;
  throw TvError("airseg " + v);
}

void arc_expand(const CaseContext& cx, Actuals& out) {
  scn::ArcSpec a;
  a.slant_range_m = cx.in.f64("slant_range_m");
  a.alt_m = cx.in.f64("alt_m");
  a.speed_mps = cx.in.f64("speed_mps");
  a.center_bearing_deg = cx.in.f64("center_bearing_deg");
  const std::string& dir = cx.in.str("direction");
  if (dir != "CW" && dir != "CCW") throw TvError("direction " + dir);
  a.ccw = dir == "CCW";
  for (const serial::TomlValue& t : cx.in.raw("turns").as_array()) {
    scn::ArcTurn turn;
    turn.t_on_us = int_field(t, "t_on_us");
    turn.has_n_g = true;
    turn.n_g = real_field(t, "n_g");
    turn.angle_deg = real_field(t, "angle_deg");
    const std::string& side = string_field(t, "side");
    if (side != "TOWARD" && side != "AWAY") throw TvError("side " + side);
    turn.away = side == "AWAY";
    a.turns.push_back(turn);
  }
  const double face_az_deg = cx.in.f64("face_azimuth_deg");
  // The elevation tilt e_b of the site does not enter Algorithm 10.3.
  const geo::Site site = geo::make_site(geo::Lla{geo::deg_to_rad(cx.in.f64("site_lat_deg")), 0.0,
                                                 cx.in.f64("site_height_m")},
                                        geo::deg_to_rad(face_az_deg), 0.0);
  target::AircraftModelParams prm;
  prm.variant = airseg_of(cx.in.str("airseg"));
  const scn::ArcExpansion ex = scn::expand_arc(a, site, earth_of(cx.in.str("earth")), face_az_deg, prm,
                                               cx.in.i64("life_us"));
  if (!ex.ok) throw TvError("SCN_TEMPLATE: " + (ex.errors.empty() ? std::string() : ex.errors.front()));
  std::vector<std::int64_t> t_off(ex.t_off_us.begin(), ex.t_off_us.end()), times;
  std::vector<double> values;
  for (const target::Breakpoint& b : ex.a_h) {
    times.push_back(b.t_us);
    values.push_back(b.value);
  }
  out.f64("psi_rad", ex.psi_rad);
  out.f64("s_a_m", ex.s_a_m);
  out.f64("a_arc_mps2", ex.a_arc_mps2);
  out.i64s("t_off_us", t_off);
  out.f64("lambda_rad", ex.lambda_rad);
  out.f64("a0_deg", geo::rad_to_deg(ex.a0_rad));
  out.f64("x0_m", ex.x0_m);
  out.f64("y0_m", ex.y0_m);
  out.f64("course_deg", ex.course_deg);
  out.i64s("a_h_t_us", times);
  out.f64s("a_h_mps2", values);
}

// [min, max] of the slant range of a truth on the check grid inside the half-open window [lo, hi) of w.
std::pair<double, double> range_span(const scn::ResolvedScenario& s, const target::AircraftTruth& truth,
                                     const serial::TomlValue& w) {
  if (!w.is_array() || w.as_array().size() != 2) throw TvError("a window is not [lo, hi]");
  const std::int64_t lo = w.as_array()[0].as_int(), hi = w.as_array()[1].as_int();
  double r_lo = INFINITY, r_hi = -INFINITY;
  for (std::int64_t t = (lo + scn::kCheckGridUs - 1) / scn::kCheckGridUs * scn::kCheckGridUs; t < hi;
       t += scn::kCheckGridUs) {
    const double r = geo::enu_to_rbe(s.env->geo.site, truth.query_enu(t).p).range_m;
    r_lo = std::min(r_lo, r);
    r_hi = std::max(r_hi, r);
  }
  if (!(r_lo <= r_hi)) throw TvError("a window holds no grid time");
  return {r_lo, r_hi};
}

// The slant range of the resolved arc target's truth on the check grid: its deviation from R_a inside the three
// windows, and whether its maximum inside range_window_us stays strictly below range_limit_m (the receive-window
// condition of the TV-SCN-011 acceptance).
void arc_trajectory(const CaseContext& cx, Actuals& out) {
  ResolveCase rc = scenario_case(cx.in.str("scenario"));
  rc.set = cx.in.strs("set");
  const ScenarioRun r = resolve_scenario(cx, rc);
  const scn::ResolvedScenario& s = accepted(r);
  if (s.targets.size() != 1) throw TvError("the scenario has " + std::to_string(s.targets.size()) + " targets, not 1");
  const auto truth = scn::make_truth(*s.env, s.targets[0]);
  const double r_a = cx.in.f64("arc_range_m");
  const serial::TomlValue& windows = cx.in.raw("windows_us");
  if (!windows.is_array() || windows.as_array().size() != 3) throw TvError("windows_us is not three windows");
  std::vector<std::pair<double, double>> dev;   // [min, max] of R - R_a per window
  for (const serial::TomlValue& w : windows.as_array()) {
    const auto [lo, hi] = range_span(s, *truth, w);
    dev.emplace_back(lo - r_a, hi - r_a);
  }
  const double r_max = range_span(s, *truth, cx.in.raw("range_window_us")).second;
  out.f64("maxdev_before_m", std::max(std::fabs(dev[0].first), std::fabs(dev[0].second)));
  out.f64s("dev_after1_m", std::array<double, 2>{dev[1].first, dev[1].second});
  out.f64s("dev_after2_m", std::array<double, 2>{dev[2].first, dev[2].second});
  out.boolean("range_max_below_limit", r_max < cx.in.f64("range_limit_m"));
}

void scn_011(const CaseContext& cx, Actuals& out) {
  const std::string& op = cx.in.str("op");
  if (op == "expand") {
    arc_expand(cx, out);
  } else if (op == "trajectory") {
    arc_trajectory(cx, out);
  } else {
    throw TvError("unknown op " + op);
  }
}

void scn_015(const CaseContext& cx, Actuals& out) {
  const ScenarioRun r = resolve_scenario(cx, scenario_case(cx.in.str("scenario")));
  const scn::ResolvedScenario& s = accepted(r);
  const serial::TomlArray& el = resolved_targets(s);
  std::vector<std::string> cls, first;
  std::vector<std::int64_t> attempts;
  serial::TomlArray conflicts;
  for (std::size_t m = 0; m < el.size(); ++m) {
    const std::int64_t tid = int_field(el[m], "id");
    const scn::MemberRecord& rec = record_of(s, tid);
    cls.push_back(string_field(el[m], "track_class"));
    attempts.push_back(int_field(el[m], "origin.attempts"));
    first.push_back(outcome_token(rec.attempts.at(0).outcome));
    for (const scn::Attempt& a : rec.attempts) {
      if (a.outcome != scn::AttemptOutcome::MINSEP) continue;
      conflicts.push_back(serial::TomlValue::array({serial::TomlValue::integer(static_cast<std::int64_t>(m)),
                                                    serial::TomlValue::integer(a.conflict),
                                                    serial::TomlValue::integer(a.conflict_us)}));
    }
  }
  std::vector<double> x0, y0, alt, course, speed, elev;
  for (const std::int64_t m : cx.in.i64s("members")) {
    if (m < 0 || static_cast<std::size_t>(m) >= el.size()) throw TvError("member " + std::to_string(m));
    const serial::TomlValue& t = el[static_cast<std::size_t>(m)];
    x0.push_back(real_field(t, "segments.x0_m"));
    y0.push_back(real_field(t, "segments.y0_m"));
    alt.push_back(real_field(t, "segments.alt_m"));
    course.push_back(real_field(t, "segments.course_deg"));
    speed.push_back(real_field(t, "segments.speed_mps"));
    elev.push_back(real_field(t, "derived.spawn_elev_deg"));
  }
  out.strs("track_class", cls);
  out.i64s("attempts", attempts);
  out.strs("first_outcome", first);
  out.set("minsep_conflicts", serial::TomlValue::array(std::move(conflicts)));
  out.f64s("x0_m", x0);
  out.f64s("y0_m", y0);
  out.f64s("alt_m", alt);
  out.f64s("course_deg", course);
  out.f64s("speed_mps", speed);
  out.f64s("spawn_elev_deg", elev);
}

constexpr std::array<Binding, 7> kScnWorld = {{
    {"TV-SCN-004", Runner::kEngine, scn_004},
    {"TV-SCN-006", Runner::kEngine, scn_006},
    {"TV-SCN-008", Runner::kEngine, scn_008},
    {"TV-SCN-009", Runner::kTestHooks, kScn009},
    {"TV-SCN-010", Runner::kEngine, scn_010},
    {"TV-SCN-011", Runner::kEngine, scn_011},
    {"TV-SCN-015", Runner::kEngine, scn_015},
}};

}  // namespace

std::span<const Binding> scn_world_bindings() { return kScnWorld; }

}  // namespace sim::test::tv
