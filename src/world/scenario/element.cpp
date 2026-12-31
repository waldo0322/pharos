// SPDX-License-Identifier: MIT
// src/world/scenario/element.cpp (sim_world). See element.hpp.
#include "world/scenario/element.hpp"

#include <string_view>

#include <pharos/geo.hpp>

#include "world/scenario/tree_access.hpp"
#include "world/target/aircraft_rand.hpp"
#include "world/target/cue.hpp"

namespace sim::world::scenario {
namespace {

using detail::get_int;
using detail::get_real;
using detail::get_string;
using serial::TomlValue;

std::optional<double> real_of(const TomlValue* v) {
  if (v == nullptr) return std::nullopt;
  if (v->is_float()) return v->as_float();
  if (v->is_int()) return static_cast<double>(v->as_int());
  return std::nullopt;
}

std::optional<std::int64_t> int_of(const TomlValue* v) {
  if (v == nullptr || !v->is_int()) return std::nullopt;
  return v->as_int();
}

}  // namespace

TomlValue channel_toml(const target::Channel& c) {
  serial::TomlArray a;
  a.reserve(c.size());
  for (const target::Breakpoint& b : c)
    a.push_back(TomlValue::array({TomlValue::integer(b.t_us), TomlValue::real(b.value)}));
  return TomlValue::array(std::move(a));
}

std::optional<target::Channel> channel_from_toml(const TomlValue* v) {
  target::Channel out;
  if (v == nullptr) return out;
  if (!v->is_array()) return std::nullopt;
  for (const TomlValue& p : v->as_array()) {
    if (!p.is_array() || p.as_array().size() != 2) return std::nullopt;
    const auto t = int_of(&p.as_array()[0]);
    const auto x = real_of(&p.as_array()[1]);
    if (!t || !x) return std::nullopt;
    out.push_back(target::Breakpoint{*t, *x});
  }
  return out;
}

MacroList macros_from_toml(const TomlValue* list, target::AirsegVariant variant) {
  MacroList out;
  if (list == nullptr || !list->is_array()) return out;
  std::size_t idx = 0;
  for (const TomlValue& m : list->as_array()) {
    const auto bad = [&out, idx](std::string_view why) {
      out.errors.push_back((target::Msg() << "segments.macros[" << idx << "]: " << why).str());
    };
    ++idx;
    if (!m.is_table()) {
      bad("not an inline table");
      continue;
    }
    const std::string type = get_string(m, "type", "");
    const auto dir_of = [&m]() -> int { return get_string(m, "dir", "") == "LEFT" ? -1 : +1; };
    const bool dir_ok = get_string(m, "dir", "") == "RIGHT" || get_string(m, "dir", "") == "LEFT";
    const auto a_pl = real_of(m.find("a_pl_mps2"));
    const auto n_g = real_of(m.find("n_g"));
    const auto a_pk = real_of(m.find("a_pk_mps2"));
    if (type == "TURN") {
      if (!dir_ok) {
        bad("dir must be RIGHT or LEFT");
        continue;
      }
      if (a_pl.has_value() == n_g.has_value()) {
        bad("exactly one of a_pl_mps2 and n_g is required");
        continue;
      }
      const auto t_on = int_of(m.find("t_on_us"));
      const auto t_off = int_of(m.find("t_off_us"));
      if (!t_on || !t_off) {
        bad("TURN needs t_on_us and t_off_us");
        continue;
      }
      // The magnitude of a turn is positive: its side comes from dir alone.
      if (a_pl && !(*a_pl > 0.0)) {
        bad((target::Msg() << "a_pl_mps2 = " << *a_pl << " is not positive").str());
        continue;
      }
      if (const char* why = n_g ? target::ng_fault(variant, *n_g) : nullptr) {
        bad((target::Msg() << "n_g = " << *n_g << " is " << why).str());
        continue;
      }
      if (a_pk) {
        if (!a_pl) {
          bad("a_pk_mps2 goes with a_pl_mps2 only");
          continue;
        }
        if (!(*a_pk >= *a_pl)) {
          bad("a_pk_mps2 is below a_pl_mps2");
          continue;
        }
        out.macros.push_back(target::make_turn_peak(*t_on, *t_off, dir_of(), *a_pl, *a_pk));
      } else {
        out.macros.push_back(target::make_turn(*t_on, *t_off, dir_of(), a_pl ? *a_pl : target::ng_accel(variant, *n_g)));
      }
    } else if (type == "PITCH-TRI" || type == "PITCH-TRAP") {
      const auto dgamma = real_of(m.find("dgamma_deg"));
      const bool level = detail::get_bool(m, "level", false);
      if (dgamma.has_value() == level) {
        bad("exactly one of dgamma_deg and level = true is required");
        continue;
      }
      const double dg = dgamma ? geo::deg_to_rad(*dgamma) : 0.0;
      target::Macro p;
      if (type == "PITCH-TRI") {
        const auto t0 = int_of(m.find("t0_us"));
        const auto tp = int_of(m.find("tp_us"));
        const auto t1 = int_of(m.find("t1_us"));
        if (!t0 || !tp || !t1) {
          bad("PITCH-TRI needs t0_us, tp_us and t1_us");
          continue;
        }
        p = target::make_pitch_tri(*t0, *tp, *t1, dg);
      } else {
        const auto t0 = int_of(m.find("t0_us"));
        const auto t1 = int_of(m.find("t1_us"));
        const auto t2 = int_of(m.find("t2_us"));
        const auto t3 = int_of(m.find("t3_us"));
        if (!t0 || !t1 || !t2 || !t3) {
          bad("PITCH-TRAP needs t0_us, t1_us, t2_us and t3_us");
          continue;
        }
        p = target::make_pitch_trap(*t0, *t1, *t2, *t3, dg);
      }
      out.macros.push_back(level ? target::make_level(p) : p);
    } else {
      bad("unknown macro type");
    }
  }
  return out;
}

ScenarioTarget aircraft_from_element(const ScenarioEnv& env, const TomlValue& el, std::uint64_t master,
                                     std::uint64_t run, target::Findings& findings) {
  ScenarioTarget t;
  t.id = static_cast<TargetId>(get_int(el, "id", 0));
  t.name = get_string(el, "name", "");
  t.track_class = get_string(el, "track_class", "aircraft");
  t.origin_kind = get_string(el, "origin.kind", get_string(el, "kind", ""));
  t.t_spawn_us = get_int(el, "spawn_us", 0);
  t.life_us = get_int(el, "life_us", -1);
  t.t_stop_us = target::truth_stop_us(t.t_spawn_us, t.life_us, env.t_end_us);
  t.rcs_mean_m2 = get_real(el, "rcs_mean_m2", 0.0);
  t.cue_range_m = get_real(el, "cue_range_m", 0.0);

  target::AircraftInit& init = t.motion.init;
  init.x0_m = get_real(el, "segments.x0_m", 0.0);
  init.y0_m = get_real(el, "segments.y0_m", 0.0);
  init.alt_m = get_real(el, "segments.alt_m", 0.0);
  init.speed_mps = get_real(el, "segments.speed_mps", 0.0);
  init.course_rad = geo::deg_to_rad(get_real(el, "segments.course_deg", 0.0));
  init.path_angle_rad = geo::deg_to_rad(get_real(el, "segments.path_angle_deg", 0.0));

  const std::string kind = get_string(el, "kind", "");
  if (kind == "AIRCRAFT-RANDOM") {
    if (env.airrand == AirrandVariant::SINGER_LAT) {
      target::SingerParams sg;
      sg.sigma_mps2 = get_real(el, "aircraft.singer.sigma_mps2", 0.0);
      sg.tau_s = get_real(el, "aircraft.singer.tau_s", 0.0);
      const std::int64_t life = t.t_stop_us - t.t_spawn_us;
      t.motion.a_h = target::singer_lat(env.aircraft, sg, master, run, t.id, life).a_h;
    } else if (env.airrand == AirrandVariant::WEAVE) {
      target::WeaveSpec w;
      w.amp_radps = get_real(el, "aircraft.weave.amp_radps", 0.0);
      w.freq_radps = get_real(el, "aircraft.weave.freq_radps", 0.0);
      w.phase_rad = get_real(el, "aircraft.weave.phase_rad", 0.0);
      w.start_us = get_int(el, "aircraft.weave.start_us", 0);
      w.end_us = get_int(el, "aircraft.weave.end_us", 0);
      t.motion.weave = w;
    }
    return t;
  }
  const auto a_t = channel_from_toml(el.find_path("segments.a_t"));
  const auto a_h = channel_from_toml(el.find_path("segments.a_h"));
  const auto q = channel_from_toml(el.find_path("segments.q"));
  if (!a_t || !a_h || !q) {
    target::add_finding(findings, target::kRuleScnMacro, target::Severity::Error, t.id, -1,
                        target::Msg() << "a breakpoint array is not of the form [[t_us, value], ...]");
    return t;
  }
  const MacroList ml = macros_from_toml(el.find_path("segments.macros"), env.aircraft.variant);
  for (const std::string& e : ml.errors)
    target::add_finding(findings, target::kRuleScnMacro, target::Severity::Error, t.id, -1, target::Msg() << e);
  if (!target::check_maneuver_times(env.aircraft, t.t_spawn_us, *a_t, *a_h, *q, ml.macros, findings, t.id)) return t;
  if (ml.macros.empty() && ml.errors.empty()) {
    t.motion.a_t = *a_t;
    t.motion.a_h = *a_h;
    t.motion.q = *q;
    return t;
  }
  target::ExpandedChannels ch;
  target::expand_macros(env.aircraft, init.path_angle_rad, *a_t, *a_h, *q, ml.macros, ch, findings,
                        t.id);
  t.motion.a_t = ch.a_t;
  t.motion.a_h = ch.a_h;
  t.motion.q = ch.q;
  return t;
}

std::unique_ptr<target::AircraftTruth> make_truth(const ScenarioEnv& env, const ScenarioTarget& t) {
  return std::make_unique<target::AircraftTruth>(env.aircraft, env.geo.site, env.geo.earth, t.motion, t.t_spawn_us,
                                                 t.t_stop_us);
}

}  // namespace sim::world::scenario
