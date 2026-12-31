// SPDX-License-Identifier: MIT
// src/world/scenario/resolver.cpp (sim_world). See resolver.hpp.
#include "world/scenario/resolver.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <numeric>
#include <optional>
#include <utility>

#include "core/config/hash.hpp"
#include "core/config/values.hpp"
#include "core/config/writer.hpp"
#include "core/errors.hpp"
#include "core/geo/geo_internal.hpp"
#include "world/scenario/arc.hpp"
#include "world/scenario/element.hpp"
#include "world/scenario/generator.hpp"
#include "world/scenario/s3_checks.hpp"
#include "world/scenario/target_defaults.hpp"
#include "world/scenario/tree_access.hpp"
#include "world/target/aircraft_rand.hpp"
#include "world/target/blair6.hpp"

namespace sim::world::scenario {
namespace {

namespace cfg = core::config;
using detail::get_int;
using detail::get_real;
using detail::get_string;
using detail::set_path;
using serial::TomlValue;
using target::Msg;

std::string text(const Msg& m) { return m.str(); }

struct Interval {
  std::int64_t t0_us;
  std::int64_t t1_us;
};

// A FULL input (10.1.8 re-reading) keeps the origin.* of its elements; derived.spawn_* are computed again from the
// same written fields and give the same values. derived.arc_* of an expanded arc are kept as read.
void set_origin_kind(TomlValue& el, std::string_view kind) {
  if (el.find_path("origin.kind") == nullptr) set_path(el, "origin.kind", TomlValue::string(std::string(kind)));
}

void write_segments(TomlValue& el, const target::AircraftInit& init, double course_deg, const target::Channel& a_t,
                    const target::Channel& a_h, const target::Channel& q) {
  el.set("kind", TomlValue::string("AIRCRAFT-SEGMENTS"));
  set_path(el, "segments.x0_m", TomlValue::real(init.x0_m));
  set_path(el, "segments.y0_m", TomlValue::real(init.y0_m));
  set_path(el, "segments.alt_m", TomlValue::real(init.alt_m));
  set_path(el, "segments.speed_mps", TomlValue::real(init.speed_mps));
  set_path(el, "segments.course_deg", TomlValue::real(course_deg));
  set_path(el, "segments.path_angle_deg", TomlValue::real(0.0));
  set_path(el, "segments.a_t", channel_toml(a_t));
  set_path(el, "segments.a_h", channel_toml(a_h));
  set_path(el, "segments.q", channel_toml(q));
  set_path(el, "segments.macros", TomlValue::array());
}

ArcSpec arc_spec(const TomlValue& el) {
  ArcSpec a;
  a.slant_range_m = get_real(el, "arc.slant_range_m", 0.0);
  a.alt_m = get_real(el, "arc.alt_m", 0.0);
  a.speed_mps = get_real(el, "arc.speed_mps", 0.0);
  a.center_bearing_deg = get_real(el, "arc.center_bearing_deg", 0.0);
  a.ccw = get_string(el, "arc.direction", "CW") == "CCW";
  if (const TomlValue* turns = el.find_path("arc.turns"); turns != nullptr && turns->is_array()) {
    for (const TomlValue& t : turns->as_array()) {
      ArcTurn tn;
      tn.t_on_us = get_int(t, "t_on_us", 0);
      if (const auto n = detail::opt_real(t, "n_g")) {
        tn.has_n_g = true;
        tn.n_g = *n;
      }
      if (const auto a_pl = detail::opt_real(t, "a_pl_mps2")) {
        tn.has_a_pl = true;
        tn.a_pl_mps2 = *a_pl;
      }
      tn.angle_deg = get_real(t, "angle_deg", 360.0);
      tn.away = get_string(t, "side", "TOWARD") == "AWAY";
      a.turns.push_back(tn);
    }
  }
  return a;
}

// The 10.3.1 kind matrix on C's element keys (SCN_TARGET_FIELD). Fill adds a target field only for the kinds whose
// row allows it (10.1.6a), so a field of C outside the kind's row was declared: a "—" cell. A manoeuvre table of
// another MDL-TGT-AIRRAND-v1 variant is not active in the run and never reaches C (W-CFGINACTIVE at S2).
bool kind_fields_ok(S3Context& ctx, const TomlValue& el, std::string_view kind, std::string_view name, TargetId id,
                    std::int64_t spawn) {
  static constexpr std::string_view kCommon[] = {"name",   "id",      "kind",   "track_class", "spawn_us",
                                                 "life_us", "label",  "cue_range_rule", "cue_pd", "cue_range_m",
                                                 "spawn_outside_ok", "rcs_mean_m2", "rcs", "origin", "derived"};
  bool ok = true;
  const auto bad = [&](std::string_view field) {
    ctx.log.target("SCN_TARGET_FIELD", Sev::Error, name, id, spawn,
                   text(Msg() << "field " << field << " is not allowed for kind " << kind << " (CH10 10.3.1)"));
    ok = false;
  };
  for (const serial::TomlMember& m : el.as_table()) {
    if (std::find(std::begin(kCommon), std::end(kCommon), m.key) != std::end(kCommon)) continue;
    if (m.key == "preset" && kind == "BLAIR-PRESET") continue;
    if (m.key == "arc" && kind == "AIRCRAFT-ARC") continue;
    if (m.key == "segments" && kind == "AIRCRAFT-SEGMENTS") continue;
    if (m.key == "segments" && kind == "AIRCRAFT-RANDOM" && m.value.is_table()) {
      for (const serial::TomlMember& s : m.value.as_table())
        if (s.key == "a_t" || s.key == "a_h" || s.key == "q" || s.key == "macros") bad("segments." + s.key);
      continue;
    }
    if (m.key == "aircraft" && kind == "AIRCRAFT-RANDOM") continue;
    bad(m.key);
  }
  return ok;
}

// W-BLAIRGEO: BLAIR-PRESET off FLAT is an experimental combination (10.3.2); its rule token is an
// EXPERIMENTAL_VARIANT mark (10.1.6).
void blair_geo(S3Context& ctx, std::string_view name, TargetId id, std::int64_t spawn) {
  ctx.log.target("SCN_BLAIRGEO", Sev::Warning, name, id, spawn, "BLAIR-PRESET on an earth other than FLAT (CH10 10.3.2)");
  ctx.experimental_marks.emplace("SCN_BLAIRGEO");
}

// Expansion of one explicit target of C into its S element (10.4.4). False on an E-CFG.
bool expand_explicit(S3Context& ctx, TomlValue& el, std::vector<Interval>& away) {
  const ScenarioEnv& env = ctx.env;
  const auto id = static_cast<TargetId>(get_int(el, "id", 0));
  const std::string name = get_string(el, "name", "");
  const std::int64_t spawn = get_int(el, "spawn_us", 0);
  const std::string kind = get_string(el, "kind", "");
  if (!kind_fields_ok(ctx, el, kind, name, id, spawn)) return false;
  if (kind == "BLAIR-PRESET") {
    const std::string preset = get_string(el, "preset", "");
    const int n = (preset.size() == 2 && preset[0] == 'T' && preset[1] >= '1' && preset[1] <= '6') ? preset[1] - '0' : 0;
    if (n == 0) {
      ctx.log.target("SCN_TARGET_FIELD", Sev::Error, name, id, spawn, "BLAIR-PRESET needs preset = T1 ... T6");
      return false;
    }
    if (!env.flat) blair_geo(ctx, name, id, spawn);
    target::Findings f;
    const target::BlairTarget bt = target::make_blair_target(n, env.blair, env.aircraft, env.geo.site, env.geo.earth, f, id);
    ctx.log.findings(f, name, id, spawn);
    if (target::has_error(f)) return false;
    el.erase("preset");
    write_segments(el, bt.motion.init, target::blair_preset(n).course_deg, bt.motion.a_t, bt.motion.a_h, bt.motion.q);
    set_origin_kind(el, "BLAIR-PRESET");
    set_path(el, "origin.preset", TomlValue::string(preset));
    set_path(el, "origin.variant", TomlValue::string(env.blair_name));
  } else if (kind == "AIRCRAFT-ARC") {
    const ArcSpec spec = arc_spec(el);
    const std::int64_t life = el.find("life_us") != nullptr ? get_int(el, "life_us", 0) : env.t_end_us - spawn;
    const ArcExpansion ex = expand_arc(spec, env.geo.site, env.geo.earth, env.face_az_deg, env.aircraft, life);
    for (const std::string& e : ex.errors) ctx.log.target("SCN_TEMPLATE", Sev::Error, name, id, spawn, e);
    if (!ex.ok) return false;
    el.erase("arc");
    const target::AircraftInit init{ex.x0_m, ex.y0_m, spec.alt_m, spec.speed_mps, 0.0, 0.0};
    write_segments(el, init, ex.course_deg, {}, ex.a_h, {});
    set_origin_kind(el, "AIRCRAFT-ARC");
    set_path(el, "derived.arc_s_m", TomlValue::real(ex.s_a_m));
    set_path(el, "derived.arc_a_mps2", TomlValue::real(ex.a_arc_mps2));
    set_path(el, "derived.arc_a0_deg", TomlValue::real(geo::rad_to_deg(ex.a0_rad)));
    const std::int64_t fall = env.aircraft.fall_us;
    for (std::size_t j = 0; j < spec.turns.size(); ++j) {
      if (!spec.turns[j].away) continue;
      const std::int64_t t_on = spec.turns[j].t_on_us;
      const std::int64_t t_end = ex.t_off_us[j] + fall;
      away.push_back(Interval{spawn + t_on, spawn + t_end});
    }
  } else if (kind == "AIRCRAFT-SEGMENTS") {
    const TomlValue* macros = el.find_path("segments.macros");
    if (macros != nullptr && macros->is_array() && !macros->as_array().empty()) {
      target::Findings f;
      const ScenarioTarget t = aircraft_from_element(env, el, ctx.master, ctx.run, f);  // EQ-10-007 composition
      ctx.log.findings(f, name, id, spawn);
      if (target::has_error(f)) return false;
      set_path(el, "segments.a_t", channel_toml(t.motion.a_t));
      set_path(el, "segments.a_h", channel_toml(t.motion.a_h));
      set_path(el, "segments.q", channel_toml(t.motion.q));
      set_path(el, "segments.macros", TomlValue::array());
    }
    // Rereading an expanded BLAIR-PRESET target off FLAT preserves the warning and experimental mark (CH05 5.3.2).
    if (!env.flat && get_string(el, "origin.kind", "") == "BLAIR-PRESET") blair_geo(ctx, name, id, spawn);
    set_origin_kind(el, "AIRCRAFT-SEGMENTS");
  } else if (kind == "AIRCRAFT-RANDOM") {
    target::Findings f;
    if (env.airrand == AirrandVariant::MARKOV_CT) {
      target::MarkovCtParams mk;
      mk.mean_straight_s = get_real(el, "aircraft.markov.mean_straight_s", 0.0);
      mk.turn_min_s = get_real(el, "aircraft.markov.turn_min_s", 0.0);
      mk.turn_max_s = get_real(el, "aircraft.markov.turn_max_s", 0.0);
      mk.accel_min_mps2 = get_real(el, "aircraft.markov.accel_min_mps2", 0.0);
      mk.accel_max_mps2 = get_real(el, "aircraft.markov.accel_max_mps2", 0.0);
      if (!target::check_markov(env.aircraft, mk, f, id)) {
        for (const target::Finding& x : f) ctx.log.target("SCN_GEN_PARAM", Sev::Error, name, id, spawn, x.message);
        return false;
      }
      const std::int64_t t_stop = target::truth_stop_us(spawn, get_int(el, "life_us", -1), env.t_end_us);
      const std::vector<target::Macro> turns =
          target::markov_ct_turns(env.aircraft, mk, mk.accel_max_mps2, ctx.master, ctx.run, id, spawn, t_stop);
      const double g0 = geo::deg_to_rad(get_real(el, "segments.path_angle_deg", 0.0));
      target::ExpandedChannels ch;
      target::expand_macros(env.aircraft, g0, {}, {}, {}, turns, ch, f, id);
      ctx.log.findings(f, name, id, spawn);
      if (target::has_error(f)) return false;
      el.erase("aircraft");
      set_path(el, "segments.a_t", channel_toml(ch.a_t));
      set_path(el, "segments.a_h", channel_toml(ch.a_h));
      set_path(el, "segments.q", channel_toml(ch.q));
      set_path(el, "segments.macros", TomlValue::array());
      el.set("kind", TomlValue::string("AIRCRAFT-SEGMENTS"));  // 10.3.5: MARKOV-CT is written as breakpoints
    } else if (env.airrand == AirrandVariant::SINGER_LAT) {
      const target::SingerParams sg{get_real(el, "aircraft.singer.sigma_mps2", 0.0), get_real(el, "aircraft.singer.tau_s", 0.0)};
      if (!target::check_singer(env.aircraft, sg, f, id)) {
        for (const target::Finding& x : f) ctx.log.target("SCN_GEN_PARAM", Sev::Error, name, id, spawn, x.message);
        return false;
      }
    } else {
      const target::WeaveSpec w{get_real(el, "aircraft.weave.amp_radps", 0.0), get_real(el, "aircraft.weave.freq_radps", 0.0),
                                get_real(el, "aircraft.weave.phase_rad", 0.0), get_int(el, "aircraft.weave.start_us", 0),
                                get_int(el, "aircraft.weave.end_us", 0)};
      if (!target::check_weave(env.aircraft, w, get_real(el, "segments.speed_mps", 0.0), spawn, f, id)) {
        for (const target::Finding& x : f) ctx.log.target("SCN_GEN_PARAM", Sev::Error, name, id, spawn, x.message);
        return false;
      }
    }
    set_origin_kind(el, "AIRCRAFT-RANDOM");
  }
  return resolve_cue_range(ctx, ctx.log, el, name, id, spawn);
}

// The AWAY receive-window check of 10.3.4 (SCN_TEMPLATE) on the target's grid.
void check_away(S3Context& ctx, const TargetGrid& g, const std::vector<Interval>& away, std::string_view name) {
  const double r_max = geo::range_window_m(ctx.env.geo, ctx.env.tau_e_s).second;
  for (const Interval& iv : away) {
    const IndexRange ir = grid_indices(g, iv.t0_us, iv.t1_us);
    for (std::size_t i = ir.first; i < ir.last; ++i) {
      if (g.r_m[i] > r_max) {
        ctx.log.target("SCN_TEMPLATE", Sev::Error, name, g.id, g.time_at(i),
                       text(Msg() << "the AWAY turn takes the slant range to " << g.r_m[i]
                                  << " m, beyond the receive window upper limit " << r_max << " m (CH10 10.3.4)"));
        break;
      }
    }
  }
}

std::string minsep_name(MinsepVariant v) { return v == MinsepVariant::ONE_WAY ? "ONE-WAY" : "TWO-WAY"; }

}  // namespace

ResolvedScenario ScenarioResolver::resolve(const cfg::ResolvedConfig& c, std::int64_t master_seed,
                                           std::uint32_t run_index, cfg::ValidationLog& log,
                                           const std::atomic<bool>* cancel) const {
  ResolvedScenario out;
  std::string rel = opt_.scenario_source;
  if (rel.empty() && !c.files.empty()) rel = c.files.front().rel_path;
  S3Log s3(log, rel);
  try {
    out.env = std::make_shared<const ScenarioEnv>(make_scenario_env(c, opt_.base_edf ? &*opt_.base_edf : nullptr));
  } catch (const core::RunAbort& e) {
    if (e.error().rule != "RAD_BW_BRACKET") throw;
    s3.scenario("CFG_COMBINATION", Sev::Error, -1,
                "no beamwidth can be computed from radar.n_elem = " + cfg::value_text(*c.find("radar.n_elem")) +
                    ", radar.pattern.squint0_deg = " + cfg::value_text(*c.find("radar.pattern.squint0_deg")) +
                    " and radar.pattern.norm_const_lin = " + cfg::value_text(*c.find("radar.pattern.norm_const_lin")));
    log.sort();
    return out;
  }
  const ScenarioEnv& env = *out.env;
  S3Context ctx(env, static_cast<std::uint64_t>(master_seed), run_index, s3, cancel);
  std::optional<TargetDefaults> defaults;
  if (opt_.schema != nullptr) ctx.target_defaults = &defaults.emplace(*opt_.schema, c);
#if defined(PHAROS_TEST_HOOKS)
  ctx.candidates = opt_.candidates;
#endif
  const TomlValue& tree = c.tree;
  const std::vector<TomlValue>& explicit_targets = detail::elements(tree, "target");
  const std::vector<TomlValue>& groups = detail::elements(tree, "target_group");
  if (explicit_targets.empty() && groups.empty() && !cfg::has_expanded_targets(c.resolution, tree))
    s3.scenario("SCN_NO_TARGET", Sev::Error, -1, "the scenario declares no target and no target group (CH10 10.2.1)");

  // 1. Explicit targets in ascending TargetId (Algorithm 10.2 line 1; C is in TargetId order). A name
  // that a target with a smaller TargetId already has is SCN_TARGET_NAME on the later target (10.3.1).
  for (const TomlValue& e : explicit_targets) {
    if (ctx.stop_requested()) break;
    const std::string name = get_string(e, "name", "");
    if (!ctx.names.insert(name).second) {
      s3.target("SCN_TARGET_NAME", Sev::Error, name, static_cast<TargetId>(get_int(e, "id", 0)),
                get_int(e, "spawn_us", 0),
                text(Msg() << "target name " << name << " is used by more than one target (CH10 10.3.1)"));
      continue;
    }
    TomlValue el = e;
    std::vector<Interval> away;
    if (!expand_explicit(ctx, el, away)) continue;
    TargetCheck tc = check_target(ctx, s3, el, true);
    if (!tc.grid) continue;
    check_away(ctx, *tc.grid, away, tc.target.name);
    write_spawn_derived(el, tc);
    accept(ctx, std::move(el), std::move(tc));
  }
  // 2. Minimum separation of explicit pairs: warnings only (10.5), one W-MINSEP per violating pair with the
  // larger TargetId as its source (10.5.2 SCN_MINSEP; the generator writes one per member).
  if (!ctx.stop_requested() && env.minsep_mode != MinsepMode::OFF) {
    const MinsepParams mp = minsep_params(env);
    const std::size_t n_explicit = ctx.targets.size();
    for (std::size_t j = 1; j < n_explicit; ++j) {
      for (std::size_t i = 0; i < j; ++i) {
        const PairViolation pv = pair_violation(mp, *ctx.grids[i], *ctx.grids[j]);
        if (pv.first_us < 0) continue;
        const ScenarioTarget& a = ctx.targets[i];
        const ScenarioTarget& b = ctx.targets[j];
        const ScenarioTarget& hi = a.id > b.id ? a : b;
        const ScenarioTarget& lo = a.id > b.id ? b : a;
        s3.target("SCN_MINSEP", Sev::Warning, hi.name, hi.id, pv.first_us,
                  text(Msg() << "minimum separation (" << minsep_name(env.minsep_variant)
                             << ") violated with target id " << lo.id));
      }
    }
  }
  // 3. Groups (Algorithm 10.2).
  if (!ctx.stop_requested()) generate_groups(ctx, tree, out.groups, out.members);
  if (ctx.stop_requested()) {
    out.cancelled = true;
    log.sort();
    return out;
  }

  // 4. Load estimate (10.5.4): only when every class of the targets has an alg.edf.<class> table.
  std::vector<LoadTarget> lt;
  bool tables = true;
  for (std::size_t i = 0; i < ctx.targets.size(); ++i) {
    const auto it = env.edf.find(ctx.targets[i].track_class);
    if (it == env.edf.end()) {
      tables = false;
      break;
    }
    lt.push_back(LoadTarget{ctx.grids[i].get(), &it->second});
  }
  if (tables) {
    out.load_series =
        load_series(search_occupancy(env), env.dwell, env.beam_switch_us, kCheckGridUs, env.t_end_us, lt);
    out.load = load_summary(out.load_series, kCheckGridUs, env.t_end_us);
    if (high_load(out.load->max))
      s3.scenario("SCN_HIGHLOAD", Sev::Warning, out.load->t_max_us,
                  text(Msg() << "the nominal utilization estimate reaches " << out.load->max << " at "
                             << out.load->t_max_us << " us (CH10 EQ-10-019)"));
  }

  // 5. S (10.4.4): groups removed, targets in TargetId order, meta of the FULL file.
  std::vector<std::size_t> order(ctx.targets.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::sort(order.begin(), order.end(),
            [&ctx](std::size_t a, std::size_t b) { return ctx.targets[a].id < ctx.targets[b].id; });
  serial::TomlArray sorted_el;
  sorted_el.reserve(order.size());
  for (std::size_t k = 0; k < order.size(); ++k) {
    sorted_el.push_back(std::move(ctx.elements[order[k]]));
    out.targets.push_back(std::move(ctx.targets[order[k]]));
    out.targets.back().element = k;
    if (opt_.keep_grids) out.grids.push_back(std::move(*ctx.grids[order[k]]));
  }
  out.tree = tree;
  out.tree.erase("target_group");
  if (sorted_el.empty()) out.tree.erase("target");
  else out.tree.set("target", TomlValue::array(std::move(sorted_el)));
  set_path(out.tree, "meta.resolution", TomlValue::string("FULL"));
  set_path(out.tree, "meta.generator", TomlValue::string(opt_.version));
  if (!(c.resolution == cfg::Resolution::kFull && !opt_.set_list_used))
    set_path(out.tree, "meta.resolved_from", TomlValue::string(c.config_hash));
  if (opt_.schema != nullptr) out.scenario_hash = cfg::config_hash(out.tree, cfg::hash_exclusions(*opt_.schema));
  out.experimental_marks.assign(ctx.experimental_marks.begin(), ctx.experimental_marks.end());
  out.ok = !s3.error();
  log.sort();
  return out;
}

void add_scenario_marks(cfg::ResolvedConfig& c, const ResolvedScenario& s) {
  for (const std::string& m : s.experimental_marks) c.exploratory.add_experimental_mark(m);
}

std::string full_file_text(const ResolvedScenario& s, std::string_view version) {
  return cfg::write_canonical(s.tree, version);
}

std::vector<target::AircraftTargetSpec> target_specs(const ResolvedScenario& s) {
  std::vector<target::AircraftTargetSpec> out;
  out.reserve(s.targets.size());
  for (const ScenarioTarget& t : s.targets) {
    target::AircraftTargetSpec a;
    a.id = t.id;
    a.t_spawn_us = t.t_spawn_us;
    a.life_us = t.life_us;
    a.motion = t.motion;
    a.rcs.declared_m2 = t.rcs_mean_m2;   // MDL-TGT-RCSMEAN-v1:DECLARED (CH05 5.7.1)
    a.cue_range_m = t.cue_range_m;
    std::memset(a.class_id.name, 0, sizeof a.class_id.name);
    std::memcpy(a.class_id.name, t.track_class.data(), std::min(t.track_class.size(), sizeof a.class_id.name - 1));
    out.push_back(std::move(a));
  }
  return out;
}

target::TargetSimConfig target_sim_config(const ResolvedScenario& s, std::uint64_t master, std::uint64_t run) {
  target::TargetSimConfig cfgs;
  cfgs.geo = s.env->geo;
  cfgs.aircraft = s.env->aircraft;
  cfgs.cue = s.env->cue_params();
  cfgs.t_scn_end_us = s.env->t_end_us;
  cfgs.master = master;
  cfgs.run = run;
  return cfgs;
}

}  // namespace sim::world::scenario
