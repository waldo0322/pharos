// SPDX-License-Identifier: MIT
// src/core/config/rules.cpp (sim_core). See rules.hpp.
#include "core/config/rules.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <regex>
#include <set>

#include <pharos/types.hpp>

#include "core/config/fill.hpp"
#include "core/config/values.hpp"
#include "core/constants.hpp"
#include "core/registry/ids.hpp"

namespace sim::core::config {
namespace {

using serial::TomlValue;

// The fixed arrays of the CH06 waveform table (CH10 10.1.7: range "" and len "n-n", the fixed values as default).
constexpr std::string_view kFixedArrayKeys[] = {"radar.waveform.dr_m", "radar.waveform.n_sub", "radar.waveform.tau_e_s"};

// target_model.aircraft.min_speed_mps, v_min of the aircraft segment model: an internal constant of CH05 5.2.9
// (domain lower bound of the speed, ADR-0055), not a configuration key, defined once in core/constants.hpp. Read by
// cross-key rule X10.
constexpr double kAircraftMinSpeedMps = sim::constants::AIRCRAFT_MIN_SPEED_MPS;

std::optional<double> num(const TomlValue* v) {
  if (v == nullptr) return std::nullopt;
  if (v->is_float()) return v->as_float();
  if (v->is_int()) return static_cast<double>(v->as_int());
  return std::nullopt;
}

std::span<const TomlValue> arr(const TomlValue* v) {
  if (v == nullptr || !v->is_array()) return {};
  return v->as_array();
}

class Rules {
 public:
  Rules(const RuleInput& in, ValidationLog& log) : in_(in), c_(in.c), log_(log) {}

  void run() {
    spawn_times();
    fixed_arrays();
    combinations();
    cross_keys();
    lambda();
  }

  std::int64_t k_max() const {
    if (has_may_change("K")) return int_at("radar.max_dwells_per_look").value_or(0);
    std::int64_t k = 0;
    for (const std::string& cls : in_.classes) k = std::max(k, int_at("track_class." + cls + ".dwells").value_or(0));
    for (const std::string& id : in_.used) {
      if (!registry::is_alg_id(id)) continue;
      const std::string s = registry::config_prefix(id);
      for (const std::string& cls : in_.classes) {
        for (const TomlValue& x : arr(c_.find_path("alg." + s + "." + cls + ".k"))) {
          if (x.is_int()) k = std::max(k, x.as_int());
        }
      }
    }
    if (variant("MDL-TRK-CONFIRM-v1") != "IMMEDIATE") k = std::max(k, int_at("track_mgmt.init_dwells").value_or(0));
    return k;
  }

 private:
  // ---------------------------------------------------------------------------------------- access
  const TomlValue* at(std::string_view path) const { return c_.find_path(path); }
  std::optional<std::int64_t> int_at(std::string_view path) const {
    const TomlValue* v = at(path);
    return (v != nullptr && v->is_int()) ? std::optional<std::int64_t>(v->as_int()) : std::nullopt;
  }
  std::string_view str_at(const TomlValue& base, std::string_view path) const {
    const TomlValue* v = base.find_path(path);
    return (v != nullptr && v->is_string()) ? std::string_view(v->as_string()) : std::string_view();
  }
  std::string_view variant(std::string_view id) const {
    const TomlValue* m = c_.find("models");
    const TomlValue* v = m != nullptr ? m->find(id) : nullptr;
    return (v != nullptr && v->is_string()) ? std::string_view(v->as_string()) : std::string_view();
  }
  bool has_may_change(std::string_view token) const {
    for (const TomlValue& x : arr(at("radar_control.policy_may_change"))) {
      if (x.is_string() && x.as_string() == token) return true;
    }
    return false;
  }
  std::span<const TomlValue> elements(std::string_view section) const { return arr(c_.find(section)); }

  // ---------------------------------------------------------------------------------------- messages
  void err(std::string_view rule, const std::string& key, const TomlValue* v, std::string text) {
    log_.error(Stage::kS2, rule, in_.d.source_of(key), display_path(in_.d.tree, key), v ? value_text(*v) : "-",
               std::move(text));
  }
  void combo(std::string_view item, std::string text) {
    const std::string key = "models." + std::string(item);
    const TomlValue v = TomlValue::string(std::string(variant(item)));
    err("CFG_COMBINATION", key, &v, std::move(text));
  }
  void cross(const std::string& key, std::string text) { err("CFG_CROSS_KEY", key, at_key(key), std::move(text)); }
  // A value by origin key (element keys "target[i].f" read C's element i).
  const TomlValue* at_key(const std::string& key) const {
    const auto br = key.find('[');
    if (br == std::string::npos) return at(key);
    const auto close = key.find(']', br);
    const std::string section = key.substr(0, br);
    const std::size_t i = std::stoul(key.substr(br + 1, close - br - 1));
    const auto els = elements(section);
    if (i >= els.size()) return nullptr;
    return close + 1 < key.size() ? els[i].find_path(key.substr(close + 2)) : &els[i];
  }

  // ---------------------------------------------------------------------------------------- rules
  void spawn_times() {
    const auto end = int_at("run.end_us");
    if (!end) return;
    const auto targets = elements("target");
    for (std::size_t i = 0; i < targets.size(); ++i) {
      const TomlValue* s = targets[i].find("spawn_us");
      if (s != nullptr && s->is_int() && s->as_int() >= *end) {
        err("SCN_SPAWN_TIME", element_key("target", i, "spawn_us"), s,
            "spawn time at or after run.end_us = " + std::to_string(*end));
      }
    }
    const auto groups = elements("target_group");
    for (std::size_t i = 0; i < groups.size(); ++i) {
      const auto sp = arr(groups[i].find("spawn_us"));
      if (sp.size() == 2 && sp[1].is_int() && sp[1].as_int() >= *end) {
        err("SCN_SPAWN_TIME", element_key("target_group", i, "spawn_us"), groups[i].find("spawn_us"),
            "spawn interval ends at or after run.end_us = " + std::to_string(*end));
      }
    }
  }

  // CH10 10.1.7, CH06 6.3: the arrays of the waveform table are fixed. Their schema elements carry the fixed
  // values as default and only the length (S1); an element that differs from the default is CFG_RANGE at S2.
  void fixed_arrays() {
    for (std::string_view key : kFixedArrayKeys) {
      const Element* e = in_.schema.find(key);
      const TomlValue* v = at(key);
      if (e == nullptr || !e->default_value || v == nullptr || !v->is_array() || !e->default_value->is_array()) continue;
      const serial::TomlArray& got = v->as_array();
      const serial::TomlArray& fixed = e->default_value->as_array();
      for (std::size_t i = 0; i < got.size() && i < fixed.size(); ++i) {
        if (num(&got[i]) == num(&fixed[i])) continue;
        // Report the first differing element and its fixed value (CH10 10.5.2).
        err("CFG_RANGE", std::string(key), v,
            "element " + std::to_string(i) + " differs from the fixed value " + value_text(fixed[i]) + " (CH06 6.3)");
        break;
      }
    }
  }

  // CFG_COMBINATION rules of CH10 10.5.2 judged here: 2, 4, 5, 6, 8, 16, 17, 24, 25. Rule 11 is in
  // plugin_views.hpp. Rule 19 and the check that PLANNED has an L2 plug-in are in model_rules.hpp, and rule 20 is in
  // apply_test_section. A validation variant is not refused here: it is an exploratory reason (10.1.6, exploratory.hpp).
  void combinations() {
    const std::string_view lookcomb = variant("MDL-RAD-LOOKCOMB-v1");
    const std::string_view fluct = variant("MDL-TGT-RCSFLUCT-v1");
    const std::string_view earth = variant("MDL-GEO-EARTH-v1");
    const std::string_view los = variant("MDL-GEO-LOS-v1");
    const std::string_view assoc = variant("MDL-TRK-ASSOC-v1");
    // 2
    if (variant("MDL-TGT-RCSCORR-v1") == "OU-GRID" && (fluct == "SW2" || fluct == "SW4")) {
      combo("MDL-TGT-RCSCORR-v1", "OU-GRID cannot be combined with pulse-to-pulse fluctuation");
    }
    // 4
    if ((earth == "FLAT" && los != "NONE") || (earth == "CURVED-SPHERE" && los == "NONE")) {
      combo("MDL-GEO-EARTH-v1", std::string(earth) + " cannot be combined with MDL-GEO-LOS-v1:" + std::string(los));
    }
    // 5
    if (assoc == "IPDA-PDA" && str_at(c_, "tracker.assoc.opportunistic") == "ON") {
      combo("MDL-TRK-ASSOC-v1", "IPDA-PDA cannot be combined with tracker.assoc.opportunistic = ON");
    }
    // 6
    if (variant("MDL-RAD-PATTERN-v1") == "GAUSS" && variant("MDL-RAD-MONOPULSE-v1") == "BLAIR-SIGNAL") {
      combo("MDL-RAD-PATTERN-v1", "GAUSS has no difference channel. Select models.MDL-RAD-MONOPULSE-v1 = \"GAUSS-249\".");
    }
    // The calibrated inverse requires the reference array shape (CH06 6.8.4).
    if (variant("MDL-RAD-MONOPULSE-v1") == "BLAIR-CAL") {
      const auto pattern = variant("MDL-RAD-PATTERN-v1");
      if (pattern != "BLAIR-PI")
        combo("MDL-RAD-PATTERN-v1", std::string(pattern) + " has no calibrated difference channel. "
              "Select models.MDL-RAD-MONOPULSE-v1 = \"GAUSS-249\".");
      for (const std::string key : {"radar.n_elem", "radar.pattern.squint0_deg"}) {
        const Element* e = in_.schema.find(key);
        const TomlValue* value = at(key);
        if (e && e->default_value && value && num(value) != num(&*e->default_value))
          err("CFG_COMBINATION", key, value, "BLAIR-CAL needs " + key + " = " + value_text(*e->default_value) +
              ". With BLAIR-PI, select models.MDL-RAD-MONOPULSE-v1 = \"BLAIR-SIGNAL\" for a different array shape.");
      }
    }
    // 8
    const TomlValue* oracle = at("oracle.enabled");
    if (oracle != nullptr && oracle->is_bool() && oracle->as_bool() && str_at(c_, "meta.purpose") == "DEMO") {
      err("CFG_COMBINATION", "oracle.enabled", oracle, "oracle.enabled = true cannot be used with meta.purpose = DEMO");
    }
    // 16
    if (str_at(c_, "tracker.meas.range_per_look") == "ALL-DWELLS" && variant("MDL-RAD-RANGE-v1") != "SNR-GAUSS") {
      err("CFG_COMBINATION", "tracker.meas.range_per_look", at("tracker.meas.range_per_look"),
          "ALL-DWELLS needs MDL-RAD-RANGE-v1:SNR-GAUSS");
    }
    // 17
    const std::int64_t kmax = k_max();
    if (assoc == "IPDA-PDA" && lookcomb == "BLAIR-OR" && kmax >= 2) {
      combo("MDL-TRK-ASSOC-v1", "IPDA-PDA cannot be combined with BLAIR-OR when the maximum dwell count for this "
                                "check is at least two (here " + std::to_string(kmax) + "). Set radar.max_dwells_per_look "
                                "= 1, or omit K from radar_control.policy_may_change and keep all dwell counts at one.");
    }
    // 24
    if (assoc == "IPDA-PDA" && variant("MDL-RAD-FA-v1") == "OFF") {
      combo("MDL-TRK-ASSOC-v1", "IPDA-PDA cannot be combined with MDL-RAD-FA-v1:OFF");
    }
    // 25: the Blair figure frame is defined for the array-face azimuth 0 only (CH04 EQ-04-020, CH10 10.3.2).
    const TomlValue* face = at("site.face_azimuth_deg");
    const auto az = num(face);
    if (az && *az != 0.0) {
      for (const TomlValue& t : elements("target")) {
        if (str_at(t, "kind") != "BLAIR-PRESET") continue;
        err("CFG_COMBINATION", "site.face_azimuth_deg", face,
            "BLAIR-PRESET targets need site.face_azimuth_deg = 0 (CH04 EQ-04-020)");
        break;
      }
    }
  }

  void cross_keys() {
    const auto max_dwells = int_at("radar.max_dwells_per_look");
    const auto spacing = int_at("radar.min_set_interval_us");
    for (const std::string& cls : in_.classes) {
      const std::string tc = "track_class." + cls;
      // X1
      const auto dw = int_at(tc + ".dwells");
      if (dw && max_dwells && *dw > *max_dwells) {
        cross(tc + ".dwells", "X1: dwells > radar.max_dwells_per_look = " + std::to_string(*max_dwells));
      }
      // X4
      const auto vmin = num(at(tc + ".v_min_mps")), vmax = num(at(tc + ".v_max_mps"));
      if (vmin && vmax && *vmin > *vmax) cross(tc + ".v_min_mps", "X4: v_min_mps > v_max_mps");
      // X2, X3, X25 (band edges), X28
      const std::string edf = "alg.edf." + cls;
      if (at(edf) == nullptr) continue;
      const auto k = arr(at(edf + ".k"));
      for (const TomlValue& x : k) {
        if (x.is_int() && max_dwells && x.as_int() > *max_dwells) {
          cross(edf + ".k", "X2: band k > radar.max_dwells_per_look = " + std::to_string(*max_dwells));
          break;
        }
      }
      const auto edges = arr(at(edf + ".band_edges_m"));
      const auto periods = arr(at(edf + ".period_us"));
      if (edges.size() != periods.size() || edges.size() != k.size()) {
        cross(edf + ".band_edges_m", "X3: band_edges_m, period_us and k differ in length");
      }
      bool ordered = !edges.empty() && num(&edges[0]) == 0.0;
      for (std::size_t i = 1; i < edges.size(); ++i) ordered &= num(&edges[i]) > num(&edges[i - 1]);
      if (!edges.empty() && !ordered) cross(edf + ".band_edges_m", "X25: band_edges_m starts at 0.0 and increases");
      for (std::size_t i = 0; i < periods.size(); ++i) {
        if (periods[i].is_int() && spacing && periods[i].as_int() < *spacing) {
          cross(edf + ".period_us", "X28: band period " + std::to_string(i) + " = " + std::to_string(periods[i].as_int()) +
                                       " us is shorter than radar.min_set_interval_us = " + std::to_string(*spacing) + " us");
          break;
        }
      }
    }
    // X27, X29, X30
    if (const auto init = int_at("track_mgmt.init_dwells"); init && max_dwells && *init > *max_dwells) {
      cross("track_mgmt.init_dwells", "X27: init_dwells > radar.max_dwells_per_look = " + std::to_string(*max_dwells));
    }
    if (const auto td = int_at("radar.dwell_time_us"); td && *td < 188) {
      cross("radar.dwell_time_us", "X29: shorter than twice the 93.6 us pulse, so no echo can be received");
    }
    // X30: BY-RANGE chooses a length between the two.
    if (variant("MDL-RAD-DWELL-v1") == "BY-RANGE") {
      const auto shortest = int_at("radar.dwell_time_us"), longest = int_at("radar.dwell_max_us");
      if (shortest && longest && *shortest > *longest) {
        cross("radar.dwell_time_us", "X30: the shortest dwell is longer than radar.dwell_max_us = " +
                                         std::to_string(*longest) + " us. Raise radar.dwell_max_us, or select " +
                                         "models.MDL-RAD-DWELL-v1 = \"BLAIR\" for one length of all dwells");
      }
    }
    // X7
    for (const char* s : {"vkb", "wb"}) {
      const std::string base = std::string("alg.") + s;
      const auto a = int_at(base + ".t_min_us"), b = int_at(base + ".t_max_us");
      if (a && b && *a > *b) cross(base + ".t_min_us", "X7: t_min_us > t_max_us");
    }
    // X9
    if (const auto p = num(at("track_mgmt.confirm.p_init"))) {
      const auto lo = num(at("track_mgmt.exist.tau_del")), hi = num(at("track_mgmt.confirm.p_confirm"));
      if (lo && hi && !(*p > *lo && *p < *hi)) {
        cross("track_mgmt.confirm.p_init", "X9: p_init outside (track_mgmt.exist.tau_del, track_mgmt.confirm.p_confirm)");
      }
    }
    element_cross_keys();
    // X18 - X20
    if (const auto a = int_at("track_mgmt.init_max_looks"), b = int_at("track_mgmt.n_init"); a && b && *a < *b) {
      cross("track_mgmt.init_max_looks", "X18: init_max_looks < n_init");
    }
    if (const auto a = int_at("track_mgmt.confirm.m"), b = int_at("track_mgmt.confirm.n"); a && b && *a > *b) {
      cross("track_mgmt.confirm.m", "X19: confirm.m > confirm.n");
    }
    for (const char* key : {"track_mgmt.p0", "track_mgmt.confirm.p_confirm"}) {
      if (const auto p = num(at(key)); p && *p > 1.0 - kExistProbClamp)
        cross(key, "X20: must be at most 1 - 1e-12, the highest existence probability of a track");
    }
    if (const auto tau = num(at("track_mgmt.exist.tau_del")); tau && *tau <= kExistProbClamp) {
      cross("track_mgmt.exist.tau_del", "X20: must be above 1e-12, the lowest existence probability of a track");
    }
    // X22, X23
    if (const auto a = num(at("evaluation.assign.diverge_thr")), b = num(at("evaluation.assign.assign_thr")); a && b && *a < *b) {
      cross("evaluation.assign.diverge_thr", "X22: diverge_thr < assign_thr");
    }
    if (str_at(c_, "evaluation.stat.two_stage") == "ON") {
      const auto a = int_at("evaluation.stat.runs_total_stage2"), b = int_at("evaluation.stat.runs_stage1");
      if (a && b && *a <= *b) cross("evaluation.stat.runs_total_stage2", "X23: runs_total_stage2 <= runs_stage1");
    }
    // X25 (other arrays). The embedded registry marks ALG-QRAM-v1 DEFERRED, so alg.qram.periods_us never reaches C.
    const auto qram = arr(at("alg.qram.periods_us"));
    for (std::size_t i = 1; i < qram.size(); ++i) {
      if (!qram[i].is_int() || !qram[i - 1].is_int()) continue;
      const std::int64_t a = qram[i - 1].as_int(), b = qram[i].as_int();
      if (b <= a || a <= 0 || b % a != 0) {
        cross("alg.qram.periods_us", "X25: periods_us increases and each element is a multiple of the previous one");
        break;
      }
    }
    for (const char* key : {"evaluation.survival.report_times_s", "evaluation.rt.quantiles"}) {
      const auto v = arr(at(key));
      for (std::size_t i = 1; i < v.size(); ++i) {
        if (num(&v[i]) < num(&v[i - 1])) {
          cross(key, "X25: values are in ascending order");
          break;
        }
      }
    }
    wcet_basis();
  }

  // The registry default of a target field that a group passes to its members (CH10 10.3.7, fill.hpp).
  std::optional<double> group_member_default(const TomlValue& group, std::string_view field) const {
    const Element* e = in_.schema.find("target." + std::string(field));
    if (e == nullptr) return std::nullopt;
    VariantMap variants;
    if (const TomlValue* m = c_.find("models"); m != nullptr && m->is_table()) {
      for (const serial::TomlMember& x : m->as_table()) {
        if (x.value.is_string()) variants[x.key] = x.value.as_string();
      }
    }
    const TreeContext ctx(in_.d.tree, in_.schema, variants);
    const auto v = member_default(*e, group, ctx);
    return v ? num(&*v) : std::nullopt;
  }

  // Rows of 10.5.2a judged per [[target]] / [[target_group]] element.
  void element_cross_keys() {
    const auto lat_limit = num(at("target_model.aircraft.lat_limit_mps2"));
    const auto site_h = num(at("site.height_m"));
    const auto rise = int_at("target_model.aircraft.rise_us");
    for (std::string_view section : {"target", "target_group"}) {
      const auto els = elements(section);
      for (std::size_t i = 0; i < els.size(); ++i) {
        const TomlValue& el = els[i];
        auto key = [&](std::string_view f) { return element_key(section, i, f); };
        // A group that passes aircraft.markov.* fields gives its members the registry default of every field it
        // does not write (CH10 10.3.7), so the group rows compare with those defaults.
        const bool markov_group = section == "target_group" && el.find_path("aircraft.markov") != nullptr;
        auto f = [&](std::string_view p) {
          if (const auto v = num(el.find_path(p))) return v;
          if (markov_group && p.substr(0, 16) == "aircraft.markov.") return group_member_default(el, p);
          return std::optional<double>();
        };
        // X6, X13, X14
        const auto tmin = f("aircraft.markov.turn_min_s"), tmax = f("aircraft.markov.turn_max_s");
        const auto amin = f("aircraft.markov.accel_min_mps2"), amax = f("aircraft.markov.accel_max_mps2");
        if (tmin && tmax && *tmin > *tmax) cross(key("aircraft.markov.turn_min_s"), "X6: turn_min_s > turn_max_s");
        if (amin && amax && *amin > *amax) cross(key("aircraft.markov.accel_min_mps2"), "X6: accel_min_mps2 > accel_max_mps2");
        if (amax && lat_limit && *amax > *lat_limit) {
          cross(key("aircraft.markov.accel_max_mps2"), "X13: accel_max_mps2 > target_model.aircraft.lat_limit_mps2");
        }
        if (const auto sg = f("aircraft.singer.sigma_mps2"); sg && lat_limit && *sg > *lat_limit) {
          cross(key("aircraft.singer.sigma_mps2"), "X13: sigma_mps2 > target_model.aircraft.lat_limit_mps2");
        }
        // X14: tau_r = sec(target_model.aircraft.rise_us) (EQ-03-003), independent of the turn size (CH05 5.2.7).
        if (tmin && rise && *tmin < sim::to_seconds(*rise)) {
          cross(key("aircraft.markov.turn_min_s"), "X14: turn_min_s < the rise time target_model.aircraft.rise_us");
        }
        // X15
        const auto ws = el.find_path("aircraft.weave.start_us"), we = el.find_path("aircraft.weave.end_us");
        if (ws != nullptr && we != nullptr && ws->is_int() && we->is_int() && we->as_int() <= ws->as_int()) {
          cross(key("aircraft.weave.end_us"), "X15: weave end_us <= start_us");
        }
        const auto amp = f("aircraft.weave.amp_radps"), freq = f("aircraft.weave.freq_radps");
        if (amp && freq && !(*amp < *freq * (sim::constants::PI / 2.0))) {
          cross(key("aircraft.weave.amp_radps"), "X15: amp_radps >= freq_radps * pi / 2");
        }
        if (section == "target_group") continue;
        if (!kind_is_aircraft(str_at(el, "kind"))) continue;
        // X10 - X12 (explicit aircraft targets)
        for (const char* sp : {"segments.speed_mps", "arc.speed_mps"}) {
          if (const auto v = f(sp); v && *v < kAircraftMinSpeedMps) {
            cross(key(sp), "X10: speed below v_min = 50 m/s (target_model.aircraft.min_speed_mps, CH05 5.2.3)");
          }
        }
        if (const auto x = f("segments.x0_m"), y = f("segments.y0_m"); x && y && std::sqrt(*x * *x + *y * *y) > 500000.0) {
          cross(key("segments.x0_m"), "X11: initial horizontal distance above 500000 m");
        }
        if (const auto r = f("arc.slant_range_m"), h = f("arc.alt_m"); r && h && site_h && !(*r > std::abs(*h - *site_h))) {
          cross(key("arc.slant_range_m"), "X12: arc.slant_range_m <= |arc.alt_m - site.height_m|");
        }
      }
    }
  }

  // X26 (CH08 8.13.2 forms of alg.<s>.wcet_basis by the wcet_source of the same position).
  void wcet_basis() {
    static const std::regex kMeasured(R"([0-9a-f]{64} \S.*)");
    static const std::regex kPublished(R"([A-Za-z0-9_-]+, \S.*)");
    static const std::regex kDesign(R"((CH[0-9]{2}|ALG-EXT(-[A-Z0-9]+)+-v(0|[1-9][0-9]*)) \S.*)");
    for (const std::string& id : in_.used) {
      if (!registry::is_alg_id(id)) continue;
      const std::string base = "alg." + registry::config_prefix(id);
      const auto basis = arr(at(base + ".wcet_basis"));
      std::vector<std::string> source;
      for (const TomlValue& v : arr(at(base + ".wcet_source"))) source.push_back(v.is_string() ? v.as_string() : "");
      for (std::size_t i = 0; i < basis.size(); ++i) {
        if (!basis[i].is_string() || basis[i].as_string().empty()) continue;
        const std::string& b = basis[i].as_string();
        const std::string s(wcet_source_at(source, i));
        const std::regex& form = s == "MEASURED" ? kMeasured : (s == "PUBLISHED" ? kPublished : kDesign);
        if (std::regex_match(b, form)) continue;
        const bool stated = i < source.size() && !source[i].empty();
        cross(base + ".wcet_basis", "X26: element " + std::to_string(i) + " does not have the form that source " + s + " requires" +
                                        (stated ? "" : " (wcet_source has no entry for this element)"));
      }
    }
  }

  // CH07 7.8.3, EQ-07-046: the 1 % false-deletion bound is stated per 180 s. A run length more than 20 % away from it
  // gets W-LAMBDA with the bound of its own length, lambda (T_end / 10^6) tau_del / (1 - tau_del), from the resolved
  // lambda and tau_del. The warning changes no value.
  void lambda() {
    const std::string key = "track_mgmt.exist.lambda_per_s";
    const TomlValue* lam = at(key);
    const auto l = num(lam), tau_del = num(at("track_mgmt.exist.tau_del"));
    const auto end = int_at("run.end_us");
    if (!l || !tau_del || !end) return;
    if (!(std::abs(static_cast<double>(*end) / 180000000.0 - 1.0) > 0.2)) return;
    const double bound = ((*l * (static_cast<double>(*end) / 1e6)) * *tau_del) / (1.0 - *tau_del);
    log_.warning(Stage::kS2, "CFG_LAMBDA", in_.d.source_of(key), key, value_text(*lam),
                 "run.end_us = " + std::to_string(*end) + " us is not within 20 % of 180 s; the false-deletion bound " +
                     "lambda (T_end / 1e6) tau_del / (1 - tau_del) of this length is " +
                     value_text(TomlValue::real(bound)) + " (CH07 EQ-07-046)");
  }

  const RuleInput& in_;
  const TomlValue& c_;
  ValidationLog& log_;
};

}  // namespace

void assign_explicit_target_ids(TomlValue& c, const Merged& d, ValidationLog& log) {
  const TomlValue* groups = c.find("target_group");
  const bool has_groups = groups != nullptr && groups->is_array() && !groups->as_array().empty();
  // CH10 10.3.6: at most 2^16 - 2 groups, so that the member TargetIds of EQ-10-006 stay in uint32.
  // S2 reports this bound and the explicit target limit as SCN_TARGET_ID (CH10 10.5.2).
  constexpr std::size_t kMaxGroups = (std::size_t{1} << 16) - 2;
  if (has_groups && groups->as_array().size() > kMaxGroups) {
    const std::string key = element_key("target_group", kMaxGroups);
    log.error(Stage::kS2, "SCN_TARGET_ID", d.source_of(key), display_path(d.tree, key), "-",
              "more than 65534 target groups: member TargetIds would leave uint32 (CH10 10.3.6, EQ-10-006)");
  }
  TomlValue* targets = c.find("target");
  if (targets == nullptr || !targets->is_array()) return;
  serial::TomlArray& ts = targets->as_array();
  std::size_t declared = 0;
  for (const TomlValue& t : ts) declared += t.find("id") != nullptr ? 1 : 0;
  auto fail = [&](std::size_t i, std::string text) {
    const std::string key = element_key("target", i, "id");
    const TomlValue* id = ts[i].find("id");
    log.error(Stage::kS2, "SCN_TARGET_ID", d.source_of(id != nullptr ? key : element_key("target", i)),
              display_path(d.tree, key), id != nullptr ? value_text(*id) : "-", std::move(text));
  };
  if (has_groups && static_cast<std::int64_t>(ts.size()) > kTargetIdBlock) {
    fail(0, "more than 65536 explicit targets in a file with groups (CH10 10.3.6)");
  }
  if (declared == 0) {
    for (std::size_t i = 0; i < ts.size(); ++i) ts[i].set("id", TomlValue::integer(static_cast<std::int64_t>(i)));
    return;
  }
  if (declared != ts.size()) {
    for (std::size_t i = 0; i < ts.size(); ++i) {
      if (ts[i].find("id") == nullptr) fail(i, "explicit targets declare id all or none (CH10 10.3.6)");
    }
    return;
  }
  std::set<std::int64_t> seen;
  for (std::size_t i = 0; i < ts.size(); ++i) {
    const std::int64_t id = ts[i].find("id")->as_int();
    if (!seen.insert(id).second) fail(i, "id is declared twice (CH10 10.3.6)");
    if (has_groups && id >= kTargetIdBlock) fail(i, "id must be below 65536 when the file has groups (CH10 10.3.6)");
  }
}

void sort_targets_by_id(TomlValue& c) {
  TomlValue* targets = c.find("target");
  if (targets == nullptr || !targets->is_array()) return;
  auto id_of = [](const TomlValue& t) {
    const TomlValue* id = t.find("id");
    return (id != nullptr && id->is_int()) ? id->as_int() : std::int64_t{-1};
  };
  std::stable_sort(targets->as_array().begin(), targets->as_array().end(),
                   [&](const TomlValue& a, const TomlValue& b) { return id_of(a) < id_of(b); });
}

void check_global_rules(const RuleInput& in, ValidationLog& log) { Rules(in, log).run(); }

std::int64_t k_max_cfg(const RuleInput& in) {
  ValidationLog unused;
  return Rules(in, unused).k_max();
}

}  // namespace sim::core::config
