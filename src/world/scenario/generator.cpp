// SPDX-License-Identifier: MIT
// src/world/scenario/generator.cpp (sim_world). See generator.hpp.
#include "world/scenario/generator.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>

#include <pharos/rng.hpp>

#include "core/config/rules.hpp"
#include "core/constants.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/rng/key.hpp"
#include "world/scenario/arc.hpp"
#include "world/scenario/element.hpp"
#include "world/scenario/tree_access.hpp"
#include "world/target/aircraft_rand.hpp"
#include "world/target/cue.hpp"

namespace sim::world::scenario {
namespace {

using detail::get_int;
using detail::get_real;
using detail::get_reals;
using detail::get_string;
using serial::TomlValue;
using target::Msg;

// The fields of an AIRCRAFT group element (10.3.7): the group rows and the fields a group passes to its members. Any
// other field of C is SCN_GEN_PARAM.
constexpr std::string_view kAircraftGroupFields[] = {
    "name",          "kind",           "count",       "track_class", "label",           "spawn_us",
    "life_us",       "slant_range_m",  "bearing_max_deg", "alt_m",   "speed_mps",       "course_spread_deg",
    "rcs_set_m2",    "rcs_mean_m2",    "turn_g_set",  "maneuver",    "cue_range_rule",  "cue_pd",
    "cue_range_m",   "rcs",            "aircraft"};

std::string text(const Msg& m) { return m.str(); }

// A field the group passes to its members (10.3.7): the group's value, else the registry default of the target key
// for a member of the group (TargetDefaults::passed); without a schema the group's value only.
std::optional<TomlValue> passed(const S3Context& ctx, const TomlValue& gel, std::string_view field) {
  if (ctx.target_defaults != nullptr) return ctx.target_defaults->passed(gel, field);
  if (const TomlValue* v = gel.find_path(field); v != nullptr) return *v;
  return std::nullopt;
}

double passed_real(const S3Context& ctx, const TomlValue& gel, std::string_view field) {
  const std::optional<TomlValue> v = passed(ctx, gel, field);
  if (v && v->is_float()) return v->as_float();
  if (v && v->is_int()) return static_cast<double>(v->as_int());
  return 0.0;
}

std::string passed_string(const S3Context& ctx, const TomlValue& gel, std::string_view field) {
  const std::optional<TomlValue> v = passed(ctx, gel, field);
  return v && v->is_string() ? v->as_string() : std::string();
}

// The messages for the fields without a default that the run's MDL-TGT-AIRRAND-v1 variant needs (CH05 5.4.5) and the
// group does not write.
std::vector<std::string> missing_fields(const S3Context& ctx, const TomlValue& gel,
                                        std::initializer_list<std::string_view> fields) {
  std::vector<std::string> out;
  for (const std::string_view f : fields)
    if (!passed(ctx, gel, f))
      out.push_back(text(Msg() << f << " is required for maneuver = RANDOM with " << ctx.env.airrand_name));
  return out;
}

// The fields of one aircraft group (CH10 10.3.7) and the checks of SCN_GEN_PARAM.
struct GroupSpec {
  std::size_t g = 0;
  std::string name;
  std::int64_t count = 0;
  std::string track_class;  // the class of every member (10.4.1)
  std::int64_t t_a = 0, t_b = 0;
  std::int64_t life_us = -1;
  double r_lo = 0.0, r_hi = 0.0, b_max = 0.0, h_lo = 0.0, h_hi = 0.0, v_lo = 0.0, v_hi = 0.0, dchi = 0.0;
  std::vector<double> rcs_set;
  std::optional<double> rcs_fixed;
  std::vector<double> turn_g;
  bool random = false;
  target::MarkovCtParams mk;
  std::string cue_rule;     // cue_range_rule of the members (registry default PD-LEVEL)
};

bool interval(const TomlValue& el, std::string_view key, double& lo, double& hi) {
  const std::vector<double> v = get_reals(el, key);
  if (v.size() != 2) return false;
  lo = v[0];
  hi = v[1];
  return true;
}

// Parses and checks an AIRCRAFT group; false when SCN_GEN_PARAM or SCN_TRACK_CLASS was written.
bool parse_group(S3Context& ctx, const TomlValue& el, std::size_t g, GroupSpec& gs) {
  const ScenarioEnv& env = ctx.env;
  bool ok = true;
  const auto bad = [&](const Msg& m) {
    ctx.log.group("SCN_GEN_PARAM", Sev::Error, gs.name, el, m.str());
    ok = false;
  };
  gs.g = g;
  gs.name = get_string(el, "name", "");
  gs.count = get_int(el, "count", 0);
  for (const serial::TomlMember& m : el.as_table()) {
    if (std::find(std::begin(kAircraftGroupFields), std::end(kAircraftGroupFields), m.key) ==
        std::end(kAircraftGroupFields))
      bad(Msg() << "field " << m.key << " is not allowed for an AIRCRAFT group (CH10 10.3.7)");
  }
  const std::string maneuver = get_string(el, "maneuver", "NONE");
  gs.random = maneuver == "RANDOM";
  // 10.3.7 passes aircraft.* to the members of a RANDOM group only. Only the table of the run's MDL-TGT-AIRRAND-v1
  // variant is active; the other tables leave C at S2 (W-CFGINACTIVE).
  if (el.find("aircraft") != nullptr && !gs.random)
    bad(Msg() << "field aircraft is not allowed for an AIRCRAFT group with maneuver = " << maneuver << " (CH10 10.3.7)");
  gs.track_class = get_string(el, "track_class", "aircraft");
  if (!class_known(env, gs.track_class)) {
    ctx.log.group("SCN_TRACK_CLASS", Sev::Error, gs.name, el,
                  text(Msg() << "track class " << gs.track_class << " is not declared (CH10 10.2.5)"));
    ok = false;
  }
  const auto spawn = detail::get_ints(el, "spawn_us");
  if (spawn.size() == 2) {
    gs.t_a = spawn[0];
    gs.t_b = spawn[1];
    if (gs.t_a > gs.t_b) bad(Msg() << "spawn_us = [" << gs.t_a << ", " << gs.t_b << "] has lo > hi");
  } else {
    bad(Msg() << "spawn_us needs two elements");
  }
  gs.life_us = get_int(el, "life_us", -1);
  const auto check_interval = [&](std::string_view key, double& lo, double& hi) {
    if (!interval(el, key, lo, hi)) bad(Msg() << key << " needs two elements");
    else if (lo > hi) bad(Msg() << key << " = [" << lo << ", " << hi << "] has lo > hi");
  };
  check_interval("slant_range_m", gs.r_lo, gs.r_hi);
  check_interval("alt_m", gs.h_lo, gs.h_hi);
  check_interval("speed_mps", gs.v_lo, gs.v_hi);
  gs.b_max = get_real(el, "bearing_max_deg", 0.0);
  gs.dchi = get_real(el, "course_spread_deg", 0.0);
  const double hs = env.geo.site.lla.h_m;
  if (!(gs.r_lo > std::max(gs.h_hi - hs, hs - gs.h_lo)))
    bad(Msg() << "slant_range_m lower bound " << gs.r_lo << " is not above the altitude difference "
              << std::max(gs.h_hi - hs, hs - gs.h_lo) << " (CH10 10.3.7)");
  gs.rcs_set = get_reals(el, "rcs_set_m2");
  gs.rcs_fixed = detail::opt_real(el, "rcs_mean_m2");
  const bool has_set = el.find("rcs_set_m2") != nullptr;
  if (has_set && gs.rcs_fixed) bad(Msg() << "rcs_set_m2 and rcs_mean_m2 are both given");
  if (!has_set && !gs.rcs_fixed) bad(Msg() << "the group gives neither rcs_set_m2 nor rcs_mean_m2");
  if (has_set && gs.rcs_set.empty()) bad(Msg() << "rcs_set_m2 is empty");
  gs.turn_g = get_reals(el, "turn_g_set");
  if (el.find("turn_g_set") != nullptr && (!has_set || gs.turn_g.size() != gs.rcs_set.size()))
    bad(Msg() << "turn_g_set needs rcs_set_m2 of the same length");
  if (gs.random && env.airrand == AirrandVariant::MARKOV_CT) {
    gs.mk.mean_straight_s = passed_real(ctx, el, "aircraft.markov.mean_straight_s");
    gs.mk.turn_min_s = passed_real(ctx, el, "aircraft.markov.turn_min_s");
    gs.mk.turn_max_s = passed_real(ctx, el, "aircraft.markov.turn_max_s");
    gs.mk.accel_min_mps2 = passed_real(ctx, el, "aircraft.markov.accel_min_mps2");
    gs.mk.accel_max_mps2 = passed_real(ctx, el, "aircraft.markov.accel_max_mps2");
    target::Findings f;
    if (!target::check_markov(env.aircraft, gs.mk, f, kNoTarget))
      for (const target::Finding& x : f) bad(Msg() << x.message);
    for (const double n : gs.turn_g)
      if (target::ng_accel(env.aircraft.variant, n) < gs.mk.accel_min_mps2)
        bad(Msg() << "turn_g_set element " << n << " gives a(n) below aircraft.markov.accel_min_mps2 (CH10 10.3.7)");
  } else if (gs.random && env.airrand == AirrandVariant::SINGER_LAT) {
    const std::vector<std::string> missing =
        missing_fields(ctx, el, {"aircraft.singer.sigma_mps2", "aircraft.singer.tau_s"});
    for (const std::string& m : missing) bad(Msg() << m);
    target::SingerParams sg{passed_real(ctx, el, "aircraft.singer.sigma_mps2"), passed_real(ctx, el, "aircraft.singer.tau_s")};
    target::Findings f;
    if (missing.empty() && !target::check_singer(env.aircraft, sg, f, kNoTarget))
      for (const target::Finding& x : f) bad(Msg() << x.message);
  }
  gs.cue_rule = passed_string(ctx, el, "cue_range_rule");
  if (gs.cue_rule == "PD-LEVEL" && el.find("cue_range_m") != nullptr)
    bad(Msg() << "cue_range_m cannot be declared with cue_range_rule = PD-LEVEL (CH10 10.3.1)");
  if (gs.cue_rule != "PD-LEVEL" && el.find("cue_range_m") == nullptr)
    bad(Msg() << "cue_range_rule = DECLARED needs cue_range_m in the group");
  return ok;
}

// The member fields of 10.4.1 that do not depend on the redrawn parameters (1, 2, 3, 5).
TomlValue member_template(const S3Context& ctx, const GroupSpec& gs, const TomlValue& gel, TargetId tid,
                          std::string_view name, std::int64_t spawn_us, double rcs_mean, const target::Channel& a_h) {
  const ScenarioEnv& env = ctx.env;
  TomlValue el = TomlValue::table();
  el.set("id", TomlValue::integer(static_cast<std::int64_t>(tid)));
  el.set("name", TomlValue::string(std::string(name)));
  el.set("label", TomlValue::string(""));
  el.set("track_class", TomlValue::string(gs.track_class));
  el.set("spawn_us", TomlValue::integer(spawn_us));
  el.set("spawn_outside_ok", TomlValue::boolean(false));
  if (gs.life_us >= 0) el.set("life_us", TomlValue::integer(gs.life_us));
  el.set("rcs_mean_m2", TomlValue::real(rcs_mean));
  // The group's rcs.* and aircraft.<variant>.* as declared (10.3.7); generate_group adds the per-target defaults.
  if (const TomlValue* rcs = gel.find("rcs"); rcs != nullptr) el.set("rcs", *rcs);
  el.set("cue_range_rule", TomlValue::string(gs.cue_rule));
  if (const std::optional<TomlValue> v = passed(ctx, gel, "cue_pd")) el.set("cue_pd", *v);
  if (const TomlValue* v = gel.find("cue_range_m"); v != nullptr) el.set("cue_range_m", *v);
  const bool random_field = gs.random && env.airrand != AirrandVariant::MARKOV_CT;
  el.set("kind", TomlValue::string(random_field ? "AIRCRAFT-RANDOM" : "AIRCRAFT-SEGMENTS"));
  if (random_field) {
    const char* key = env.airrand == AirrandVariant::SINGER_LAT ? "singer" : "weave";
    if (const TomlValue* v = gel.find_path(std::string("aircraft.") + key); v != nullptr)
      detail::set_path(el, std::string("aircraft.") + key, *v);
  } else {
    detail::set_path(el, "segments.a_t", TomlValue::array());
    detail::set_path(el, "segments.a_h", channel_toml(a_h));
    detail::set_path(el, "segments.q", TomlValue::array());
    detail::set_path(el, "segments.macros", TomlValue::array());
  }
  detail::set_path(el, "segments.path_angle_deg", TomlValue::real(0.0));
  return el;
}

struct Streams {
  std::optional<rng::Stream> s[kParamType + 1];
  double next(std::uint64_t j) { return s[j]->uniform01(); }
};

#if defined(PHAROS_TEST_HOOKS)
// Reports a judged candidate to the test's observer, if one is attached.
void report(const S3Context& ctx, TargetId tid, std::int64_t attempt, AttemptOutcome outcome, double r0, double b0,
            double h0) {
  if (ctx.candidates != nullptr) ctx.candidates->candidate(MemberCandidate{tid, attempt, outcome, r0, b0, h0});
}
#endif

void generate_group(S3Context& ctx, const TomlValue& gel, std::size_t g, GroupStats& st,
                    std::vector<MemberRecord>& members) {
  const ScenarioEnv& env = ctx.env;
  GroupSpec gs;
  if (!parse_group(ctx, gel, g, gs)) return;
  const double e_min_rad = geo::deg_to_rad(env.min_elev_deg);
  const double rg = env.geo.site.rg_m;
  const double hs = env.geo.site.lla.h_m;
  const bool use_type = !gs.rcs_set.empty();
  std::int64_t attempts_accepted = 0;
  std::int64_t n_accepted = 0;
  for (std::int64_t m = 0; m < gs.count; ++m) {
    if (ctx.stop_requested()) break;
    const auto tid = static_cast<TargetId>(core::config::member_target_id(static_cast<std::int64_t>(g), m));
    const std::string name = gs.name + "-" + std::to_string(m);
    MemberRecord rec;
    rec.group = g;
    rec.member = m;
    rec.id = tid;
    // One stream per parameter (10.4.1); index 6 only with a set of mean RCS values (index 7 is reserved). The
    // SCENARIO (1) and TRAJECTORY (2) streams of stage S3 are outside the run ledger (CH02 2.7.4).
    Streams s;
    for (std::uint64_t j = kParamSpawn; j <= kParamType; ++j) {
      if (j == kParamType && !use_type) continue;
      s.s[j].emplace(rng::derive_key(ctx.master, ctx.run, rng::Purpose::Scenario, tid, j));
    }
    const std::int64_t spawn = draw_spawn(gs.t_a, gs.t_b, s.next(kParamSpawn));
    // 10.3.7: a member name that another target has is SCN_TARGET_NAME, at the member's spawn time (10.5.3).
    if (!ctx.names.insert(name).second) {
      ctx.log.target("SCN_TARGET_NAME", Sev::Error, name, tid, spawn,
                     "the member name is also the name of another target (CH10 10.3.7)");
      members.push_back(rec);
      continue;
    }
    double r0 = draw_continuous(gs.r_lo, gs.r_hi, s.next(kParamRange));
    double b0 = draw_continuous(-gs.b_max, gs.b_max, s.next(kParamBearing));
    double h0 = draw_continuous(gs.h_lo, gs.h_hi, s.next(kParamAlt));
    const double v0 = draw_continuous(gs.v_lo, gs.v_hi, s.next(kParamSpeed));
    double dchi = draw_continuous(-gs.dchi, gs.dchi, s.next(kParamCourse));
    const std::size_t type = use_type ? draw_choice(s.next(kParamType), gs.rcs_set.size()) : 0;
    const double rcs_mean = use_type ? gs.rcs_set[type] : gs.rcs_fixed.value_or(0.0);
    const std::int64_t t_stop = target::truth_stop_us(spawn, gs.life_us, env.t_end_us);

    // Manoeuvre: fixed across attempts (TRAJECTORY stream (tid, 0), lifetime and type are not redrawn, 10.4.1).
    target::Channel a_h;
    bool member_ok = true;
    if (gs.random && env.airrand == AirrandVariant::MARKOV_CT) {
      double a_max_i = gs.mk.accel_max_mps2;
      if (!gs.turn_g.empty()) a_max_i = std::min(gs.mk.accel_max_mps2, target::ng_accel(env.aircraft.variant, gs.turn_g[type]));
      const std::vector<target::Macro> turns =
          target::markov_ct_turns(env.aircraft, gs.mk, a_max_i, ctx.master, ctx.run, tid, spawn, t_stop);
      target::ExpandedChannels ch;
      target::Findings f;
      target::expand_macros(env.aircraft, 0.0, {}, {}, {}, turns, ch, f, tid);
      if (target::has_error(f)) {
        ctx.log.findings(f, name, tid, spawn);
        member_ok = false;
      }
      a_h = ch.a_h;
    } else if (gs.random && env.airrand == AirrandVariant::WEAVE) {
      const std::vector<std::string> missing =
          missing_fields(ctx, gel, {"aircraft.weave.amp_radps", "aircraft.weave.freq_radps", "aircraft.weave.end_us"});
      for (const std::string& x : missing) ctx.log.target("SCN_GEN_PARAM", Sev::Error, name, tid, spawn, x);
      member_ok = missing.empty();
      const std::optional<TomlValue> start = passed(ctx, gel, "aircraft.weave.start_us");
      const std::optional<TomlValue> end = passed(ctx, gel, "aircraft.weave.end_us");
      target::WeaveSpec w{passed_real(ctx, gel, "aircraft.weave.amp_radps"), passed_real(ctx, gel, "aircraft.weave.freq_radps"),
                          passed_real(ctx, gel, "aircraft.weave.phase_rad"),
                          start && start->is_int() ? start->as_int() : 0, end && end->is_int() ? end->as_int() : 0};
      target::Findings f;
      if (member_ok && !target::check_weave(env.aircraft, w, v0, spawn, f, tid)) {
        for (const target::Finding& x : f) ctx.log.target("SCN_GEN_PARAM", Sev::Error, name, tid, spawn, x.message);
        member_ok = false;
      }
    }
    TomlValue tmpl = member_template(ctx, gs, gel, tid, name, spawn, rcs_mean, a_h);
    if (ctx.target_defaults != nullptr) ctx.target_defaults->apply(tmpl);
    // PD-LEVEL depends on the mean RCS only, which no redraw changes, so it is resolved once; its messages belong to
    // the accepted member (Algorithm 10.2), or to the member that cannot be generated.
    core::config::ValidationLog cue_store;
    S3Log cue_log(cue_store, ctx.log.scenario_rel());
    if (member_ok) member_ok = resolve_cue_range(ctx, cue_log, tmpl, name, tid, spawn);
    if (!member_ok) {
      ctx.log.append(cue_log);
      members.push_back(rec);
      continue;
    }

    for (std::int64_t attempt = 1; attempt <= kRedrawLimit; ++attempt) {
      const GroundPoint gp = ground_point(env.flat, rg, hs, env.face_az_deg, r0, b0, h0);
      // A cosine outside [-1, 1] from rounding is SCN_GEN_PARAM (CH05 5.11.2).
      if (!gp.ok) {
        ctx.log.target("SCN_GEN_PARAM", Sev::Error, name, tid, spawn,
                       text(Msg() << "the ground-point cosine of CH05 EQ-05-063 is outside [-1, 1] for R0 = " << r0
                                  << " m, h0 = " << h0 << " m"));
        break;
      }
      const double course = member_course_deg(env.face_az_deg, b0, dchi);
      TomlValue el = tmpl;
      detail::set_path(el, "segments.x0_m", TomlValue::real(gp.x0_m));
      detail::set_path(el, "segments.y0_m", TomlValue::real(gp.y0_m));
      detail::set_path(el, "segments.alt_m", TomlValue::real(h0));
      detail::set_path(el, "segments.speed_mps", TomlValue::real(v0));
      detail::set_path(el, "segments.course_deg", TomlValue::real(course));

      // Spawn check S (EQ-10-015) at the spawn position of the written fields (EQ-05-012), not on the grid.
      const target::AircraftInit init{gp.x0_m, gp.y0_m, h0, v0, geo::deg_to_rad(course), geo::deg_to_rad(0.0)};
      const target::State6 y0 = target::aircraft_initial_state(init, env.geo.site, env.geo.earth);
      const Vec<3> p0{{y0.v[0], y0.v[1], y0.v[2]}};
      bool spawn_ok = geo::coverage(env.geo, p0, env.tau_e_s, 0.0).inside;
      if (spawn_ok) spawn_ok = geo::enu_to_rbe(env.geo.site, p0).e_rad >= e_min_rad;
      if (!spawn_ok) {
        rec.attempts.push_back(Attempt{AttemptOutcome::SPAWN, kNoTarget, -1});
#if defined(PHAROS_TEST_HOOKS)
        report(ctx, tid, attempt, AttemptOutcome::SPAWN, r0, b0, h0);
#endif
        ++st.reject_spawn;
        r0 = draw_continuous(gs.r_lo, gs.r_hi, s.next(kParamRange));  // bundle S {1, 2, 3}
        b0 = draw_continuous(-gs.b_max, gs.b_max, s.next(kParamBearing));
        h0 = draw_continuous(gs.h_lo, gs.h_hi, s.next(kParamAlt));
        continue;
      }
      core::config::ValidationLog scratch_log;
      S3Log scratch(scratch_log, ctx.log.scenario_rel());
      TargetCheck c = check_target(ctx, scratch, el, false);
      if (!c.grid) {  // the record itself failed (its times, or a path that is not finite); no redraw changes that
        ctx.log.append(scratch);
        break;
      }
      std::optional<Conflict> conflict;
      if (env.minsep_mode != MinsepMode::OFF) conflict = ctx.index.first_conflict(*c.grid);
      if (conflict && env.minsep_mode == MinsepMode::REDRAW) {
        rec.attempts.push_back(Attempt{AttemptOutcome::MINSEP, conflict->id, conflict->t_us});
#if defined(PHAROS_TEST_HOOKS)
        report(ctx, tid, attempt, AttemptOutcome::MINSEP, r0, b0, h0);
#endif
        ++st.reject_minsep;
        r0 = draw_continuous(gs.r_lo, gs.r_hi, s.next(kParamRange));  // bundle M {1, 2, 3, 5}
        b0 = draw_continuous(-gs.b_max, gs.b_max, s.next(kParamBearing));
        h0 = draw_continuous(gs.h_lo, gs.h_hi, s.next(kParamAlt));
        dchi = draw_continuous(-gs.dchi, gs.dchi, s.next(kParamCourse));
        continue;
      }
      // Accepted: origin and derived (10.4.4), the attempt's messages, W-MINSEP in WARN mode.
      rec.attempts.push_back(Attempt{});
#if defined(PHAROS_TEST_HOOKS)
      report(ctx, tid, attempt, AttemptOutcome::ACCEPTED, r0, b0, h0);
#endif
      rec.accepted = true;
      detail::set_path(el, "origin.kind", TomlValue::string("GROUP"));
      detail::set_path(el, "origin.group", TomlValue::string(gs.name));
      detail::set_path(el, "origin.member", TomlValue::integer(m));
      detail::set_path(el, "origin.attempts", TomlValue::integer(attempt));
      detail::set_path(el, "origin.maneuver", TomlValue::string(gs.random ? env.airrand_name : std::string("NONE")));
      if (use_type) detail::set_path(el, "origin.type_index", TomlValue::integer(static_cast<std::int64_t>(type)));
      if (!gs.turn_g.empty()) detail::set_path(el, "origin.turn_g", TomlValue::real(gs.turn_g[type]));
      write_spawn_derived(el, c);
      ctx.log.append(cue_log);
      ctx.log.append(scratch);
      if (conflict) {
        rec.warned_conflict = conflict->id;
        ctx.log.target("SCN_MINSEP", Sev::Warning, name, tid, conflict->t_us,
                       text(Msg() << "minimum separation ("
                                  << (env.minsep_variant == MinsepVariant::ONE_WAY ? "ONE-WAY" : "TWO-WAY")
                                  << ") violated with target id " << conflict->id));
      }
      attempts_accepted += attempt;
      ++n_accepted;
      c.target.origin_kind = "GROUP";
      accept(ctx, std::move(el), std::move(c));
      break;
    }
    // Algorithm 10.2 goes on with the next member after SCN_REDRAW_LIMIT (the run is REJECTED either way), so every
    // failing member of the group gets its message.
    if (!rec.accepted && static_cast<std::int64_t>(rec.attempts.size()) >= kRedrawLimit)
      ctx.log.target("SCN_REDRAW_LIMIT", Sev::Error, name, tid, spawn,
                     text(Msg() << "member " << m << " of group " << gs.name << " was not accepted in "
                                << kRedrawLimit << " attempts (CH10 10.4.2)"));
    members.push_back(std::move(rec));
  }
  st.attempts_mean = n_accepted > 0 ? static_cast<double>(attempts_accepted) / static_cast<double>(n_accepted) : 0.0;
}

}  // namespace

double draw_continuous(double lo, double hi, double u) { return lo + (hi - lo) * u; }

std::size_t draw_choice(double u, std::size_t k) {
  const double f = std::floor(u * static_cast<double>(k));
  const auto i = static_cast<std::size_t>(f);
  return std::min(i, k - 1);
}

std::int64_t draw_spawn(std::int64_t t_a, std::int64_t t_b, double u) {
  const double a = static_cast<double>(t_a);
  const double b = static_cast<double>(t_b);
  return std::llround(a + (b - a) * u);
}

double member_course_deg(double alpha_f_deg, double b0_deg, double dchi_deg) {
  return fold_0_360(((alpha_f_deg + b0_deg) + 180.0) + dchi_deg);
}

GroundPoint ground_point(bool flat, double rg_m, double hs_m, double alpha_f_deg, double r0_m, double b0_deg,
                         double h0_m) {
  GroundPoint out;
  double s0 = 0.0;
  if (flat) {
    const double d = h0_m - hs_m;
    s0 = std::sqrt(r0_m * r0_m - d * d);
  } else {
    const double a = rg_m + h0_m;
    const double b = rg_m + hs_m;
    const double c = ((a * a + b * b) - r0_m * r0_m) / ((2.0 * a) * b);
    if (!(c >= -1.0 && c <= 1.0)) return out;
    s0 = rg_m * std::acos(c);
  }
  const double alpha0 = (alpha_f_deg + b0_deg) * constants::K_D2R;
  out.ok = true;
  out.x0_m = s0 * std::sin(alpha0);
  out.y0_m = s0 * std::cos(alpha0);
  return out;
}

void generate_groups(S3Context& ctx, const TomlValue& c, std::vector<GroupStats>& stats,
                     std::vector<MemberRecord>& members) {
  const std::vector<TomlValue>& groups = detail::elements(c, "target_group");
  std::set<std::string, std::less<>> group_names;
  for (std::size_t g = 0; g < groups.size(); ++g) {
    if (ctx.stop_requested()) return;
    GroupStats st;
    st.name = get_string(groups[g], "name", "");
    st.count = get_int(groups[g], "count", 0);
    // 10.3.7: group names are unique; a later group with an earlier group's name makes no member.
    if (group_names.insert(st.name).second) {
      generate_group(ctx, groups[g], g, st, members);
    } else {
      ctx.log.group("SCN_TARGET_NAME", Sev::Error, st.name, groups[g],
                    text(Msg() << "group name " << st.name << " is used by more than one target group (CH10 10.3.7)"));
    }
    stats.push_back(std::move(st));
  }
}

}  // namespace sim::world::scenario
