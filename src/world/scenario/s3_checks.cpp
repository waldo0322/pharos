// SPDX-License-Identifier: MIT
// src/world/scenario/s3_checks.cpp (sim_world). See s3_checks.hpp.
#include "world/scenario/s3_checks.hpp"

#include <algorithm>
#include <cmath>

#include "core/errors.hpp"
#include "core/geo/geo_internal.hpp"
#include "world/radar/link.hpp"
#include "world/scenario/element.hpp"
#include "world/scenario/tree_access.hpp"

namespace sim::world::scenario {
namespace {

using detail::get_real;
using detail::get_string;
using serial::TomlValue;
using target::Msg;

std::string text(const Msg& m) { return m.str(); }

}  // namespace

std::optional<CueSnr> S3Context::snr_for(double p_star) {
  const auto it = cue_snr.find(p_star);
  if (it != cue_snr.end()) return it->second;
  const std::optional<CueSnr> s = cue_snr_required(p_star, env.pfa, env.fluct, env.fluct_m);
  cue_snr.emplace(p_star, s);
  return s;
}

bool S3Context::stop_requested() {
  if (!cancelled && cancel != nullptr && cancel->load(std::memory_order_acquire)) cancelled = true;
  return cancelled;
}

bool resolve_cue_range(S3Context& ctx, S3Log& log, TomlValue& el, std::string_view name, TargetId id,
                       std::int64_t t_us) {
  const ScenarioEnv& env = ctx.env;
  if (get_string(el, "cue_range_rule", "DECLARED") != "PD-LEVEL") return true;
  if (el.find("cue_range_m") != nullptr) {
    log.target("SCN_TARGET_FIELD", Sev::Error, name, id, t_us,
               "cue_range_m cannot be declared with cue_range_rule = PD-LEVEL (CH10 10.3.1)");
    return false;
  }
  const double p_star = get_real(el, "cue_pd", 0.0);
  const std::optional<CueSnr> snr = ctx.snr_for(p_star);
  // 10.3.8: for Swerling 0 - 4 inside the key ranges of p* and P_fa the bracket always holds; a failure is an
  // internal error, not a configuration error.
  if (!snr)
    core::abort_run(core::ErrorClass::RES, -1, "INTERNAL", "PD-LEVEL root of target {} not bracketed for p* = {}", id,
                    p_star);
  const double sigma = get_real(el, "rcs_mean_m2", 0.0);
  const CueRange r = cue_range_from_snr(snr->s_req, radar::omega0(env.link, env.ref), env.tau_e_s, sigma,
                                        env.ref.stc_range_m, env.ref.stc_exponent, env.cue_range_max_m);
  if (r.clamped)
    log.target("SCN_CUECLAMP", Sev::Warning, name, id, t_us,
               text(Msg() << "PD-LEVEL cue range " << r.raw_m << " m clamped to " << r.r_m << " m"));
  el.erase("cue_pd");
  el.set("cue_range_rule", TomlValue::string("DECLARED"));
  el.set("cue_range_m", TomlValue::real(r.r_m));
  detail::set_path(el, "origin.cue_range_rule", TomlValue::string("PD-LEVEL"));
  detail::set_path(el, "origin.cue_pd", TomlValue::real(p_star));
  return true;
}

bool class_known(const ScenarioEnv& env, std::string_view cls) {
  return std::find(env.classes.begin(), env.classes.end(), cls) != env.classes.end();
}

TargetCheck check_target(S3Context& ctx, S3Log& log, const TomlValue& el, bool explicit_target) {
  const ScenarioEnv& env = ctx.env;
  TargetCheck c;
  target::Findings f;
  c.target = aircraft_from_element(env, el, ctx.master, ctx.run, f);
  const ScenarioTarget& t = c.target;
  bool error = false;
  if (!class_known(env, t.track_class)) {
    log.target("SCN_TRACK_CLASS", Sev::Error, t.name, t.id, t.t_spawn_us,
                   text(Msg() << "track class " << t.track_class << " is not declared (CH10 10.2.5)"));
    error = true;
  }
  if (target::has_error(f)) {
    log.findings(f, t.name, t.id, t.t_spawn_us);
    return c;
  }
  // Spawn position (EQ-05-012) and its BE coordinates for derived.spawn_* and the spawn checks.
  const target::State6 y0 = target::aircraft_initial_state(t.motion.init, env.geo.site, env.geo.earth);
  const Vec<3> p0{{y0.v[0], y0.v[1], y0.v[2]}};
  if (std::sqrt((p0.v[0] * p0.v[0] + p0.v[1] * p0.v[1]) + p0.v[2] * p0.v[2]) >= kRbeMinRangeM) {
    const geo::Rbe rbe = geo::enu_to_rbe(env.geo.site, p0);
    c.spawn_range_m = rbe.range_m;
    c.spawn_bearing_rad = rbe.b_rad;
    c.spawn_elev_rad = rbe.e_rad;
  }
  std::unique_ptr<target::AircraftTruth> truth = make_truth(env, t);
  truth->report(f, t.id);
  log.findings(f, t.name, t.id, t.t_spawn_us);
  if (truth->checks().first_nonfinite_us >= 0) return c;  // the coverage of a path that is not finite is undefined
  if (target::has_error(f)) error = true;
  if (explicit_target) {
    const geo::Coverage cov = geo::coverage(env.geo, p0, env.tau_e_s, 0.0);
    if (!cov.inside) {
      const bool ok_outside = detail::get_bool(el, "spawn_outside_ok", false);
      log.target("SCN_SPAWN_COVERAGE", ok_outside ? Sev::Warning : Sev::Error, t.name, t.id, t.t_spawn_us,
                     text(Msg() << "the target is outside the coverage at spawn (" << geo::coverage_reason_token(cov.reason)
                                << ")"));
      if (!ok_outside) error = true;
    }
  }
  const std::optional<double> r_cue = t.cue_range_m > 0.0 ? std::optional<double>(t.cue_range_m) : std::nullopt;
  const target::AircraftTruth& tr = *truth;
  c.grid = std::make_unique<TargetGrid>(build_target_grid(
      env, t.id, t.t_spawn_us, t.t_stop_us, [&tr](Time tm) { return tr.query_enu(tm).p; }, r_cue));
  const TargetGrid& g = *c.grid;
  for (std::size_t i = 0; i < g.size(); ++i)
    if (g.cov[i] != 0) c.target.covered_range_max_m = std::max(c.target.covered_range_max_m, g.r_m[i]);
  if (explicit_target && !g.covered && get_string(el, "origin.kind", "") != "GROUP") {
    log.target("SCN_NEVER_COVERED", Sev::Error, t.name, t.id, t.t_spawn_us,
                   "the target is never inside the coverage on its check grid (CH10 10.2.3)");
    error = true;
  }
  // 10.5.2 SCN_NOCUE, CH05 5.9.2: no grid time satisfies EQ-05-060 (a target never covered included); the run does
  // not write the warning again.
  if (r_cue && g.t_cue_us < 0)
    log.target("SCN_NOCUE", Sev::Warning, t.name, t.id, t.t_spawn_us,
                   text(Msg() << "the target is never inside the coverage within cue_range_m = " << *r_cue
                              << " m; it gets no cue (CH05 EQ-05-060)"));
  c.ok = !error;
  return c;
}

void write_spawn_derived(TomlValue& el, const TargetCheck& c) {
  detail::set_path(el, "derived.spawn_range_m", TomlValue::real(c.spawn_range_m));
  detail::set_path(el, "derived.spawn_bearing_deg", TomlValue::real(geo::rad_to_deg(c.spawn_bearing_rad)));
  detail::set_path(el, "derived.spawn_elev_deg", TomlValue::real(geo::rad_to_deg(c.spawn_elev_rad)));
}

void accept(S3Context& ctx, TomlValue el, TargetCheck c) {
  if (ctx.env.minsep_mode != MinsepMode::OFF) ctx.index.add(*c.grid);
  c.target.element = ctx.elements.size();
  ctx.elements.push_back(std::move(el));
  ctx.targets.push_back(std::move(c.target));
  ctx.grids.push_back(std::move(c.grid));
}

}  // namespace sim::world::scenario
