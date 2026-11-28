// SPDX-License-Identifier: MIT
// src/app/unit_config.cpp (sim_app). See unit_config.hpp.
#include "app/unit_config.hpp"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "app/bindings/model_bindings.hpp"
#include "core/config/plugin_views.hpp"
#include "core/registry/ids.hpp"
#include "core/serial/toml_tree.hpp"
#include "world/radar/config_check.hpp"
#include "world/target/findings.hpp"

namespace sim::app {

namespace {

namespace cfg = core::config;
namespace wr = world::radar;
namespace wt = world::target;
namespace ct = control;
using serial::TomlValue;

// Typed reads of C by dotted path. A required read of a key that C does not hold, or holds with another type, is
// recorded and answered with a zero value; the caller goes on, so that one pass reports every missing key.
// C holds a key only while the key is active for the run's variants (CH10 10.2.3 step S2), so a key that belongs to
// one variant of its item is read inside the branch of that variant and nowhere else.
class Reader {
 public:
  Reader(const TomlValue& c, cfg::ValidationLog& log) : c_(c), log_(log) {}

  [[nodiscard]] bool failed() const noexcept { return failed_; }

  std::optional<std::int64_t> opt_int(std::string_view path) const {
    const TomlValue* v = c_.find_path(path);
    return v != nullptr && v->is_int() ? std::optional<std::int64_t>(v->as_int()) : std::nullopt;
  }
  // float64 places: an integer value is its exact binary64 (CH10 10.1.1).
  std::optional<double> opt_real(std::string_view path) const {
    const TomlValue* v = c_.find_path(path);
    if (v == nullptr) return std::nullopt;
    if (v->is_float()) return v->as_float();
    if (v->is_int()) return static_cast<double>(v->as_int());
    return std::nullopt;
  }
  std::optional<std::string> opt_string(std::string_view path) const {
    const TomlValue* v = c_.find_path(path);
    return v != nullptr && v->is_string() ? std::optional<std::string>(v->as_string()) : std::nullopt;
  }

  std::int64_t integer(std::string_view path) {
    if (const auto v = opt_int(path)) return *v;
    return missing(path), 0;
  }
  double real(std::string_view path) {
    if (const auto v = opt_real(path)) return *v;
    return missing(path), 0.0;
  }
  std::string string(std::string_view path) {
    if (auto v = opt_string(path)) return std::move(*v);
    return missing(path), std::string();
  }
  bool boolean(std::string_view path) {
    const TomlValue* v = c_.find_path(path);
    if (v != nullptr && v->is_bool()) return v->as_bool();
    return missing(path), false;
  }
  // A two-token enumeration key: true for `on`, false for `off`.
  bool flag(std::string_view path, std::string_view on, std::string_view off) {
    const std::string s = string(path);
    if (s == on) return true;
    if (s != off && !s.empty()) bad_token(path, s);
    return false;
  }
  bool on_off(std::string_view path) { return flag(path, "ON", "OFF"); }
  // An enumeration key: the value paired with the token.
  template <class E>
  E token(std::string_view path, std::initializer_list<std::pair<std::string_view, E>> table) {
    const std::string s = string(path);
    for (const auto& [name, value] : table)
      if (s == name) return value;
    if (!s.empty()) bad_token(path, s);
    return table.begin()->second;
  }
  std::vector<double> reals(std::string_view path) {
    std::vector<double> out;
    const TomlValue* v = c_.find_path(path);
    if (v == nullptr || !v->is_array()) return missing(path), out;
    for (const TomlValue& e : v->as_array()) {
      if (e.is_float()) out.push_back(e.as_float());
      else if (e.is_int()) out.push_back(static_cast<double>(e.as_int()));
      else return missing(path), out;
    }
    return out;
  }
  std::vector<std::int64_t> integers(std::string_view path) {
    std::vector<std::int64_t> out;
    const TomlValue* v = c_.find_path(path);
    if (v == nullptr || !v->is_array()) return missing(path), out;
    for (const TomlValue& e : v->as_array()) {
      if (!e.is_int()) return missing(path), out;
      out.push_back(e.as_int());
    }
    return out;
  }

  void error(std::string_view rule, std::string_view path, std::string value, std::string text) {
    log_.error(cfg::Stage::kS2, rule, cfg::Source::registry(), std::string(path), std::move(value), std::move(text));
    failed_ = true;
  }
  // An error about one target of S, in the form of the stage S3 target messages (source target[<name>]#<id>@<t>),
  // with the path of the target's field.
  void target_error(std::string_view rule, const world::scenario::ScenarioTarget& t, std::string_view field,
                    std::string value, std::string text) {
    cfg::Message m;
    m.stage = cfg::Stage::kS3;
    m.severity = "E-CFG";
    m.rule = std::string(rule);
    m.source.rank = cfg::SourceRank::kTarget;
    m.source.where = "target[" + t.name + "]#" + std::to_string(t.id) + "@" + std::to_string(t.t_spawn_us);
    m.target_id = static_cast<std::int64_t>(t.id);
    m.t_us = t.t_spawn_us;
    m.path = "target[" + t.name + "]." + std::string(field);
    m.value = std::move(value);
    m.text = std::move(text);
    log_.add(std::move(m));
    failed_ = true;
  }

 private:
  void missing(std::string_view path) {
    error("CFG_REQUIRED", path, "-", "run assembly: the resolved configuration holds no value for this key");
  }
  void bad_token(std::string_view path, const std::string& s) {
    error("CFG_ENUM", path, "\"" + s + "\"", "run assembly: no code for this value");
  }

  const TomlValue& c_;
  cfg::ValidationLog& log_;
  bool failed_ = false;
};

ClassId class_id(std::string_view name) {
  ClassId c{};
  std::memcpy(c.name, name.data(), std::min<std::size_t>(name.size(), sizeof c.name));
  return c;
}

// The radar keys of CH06 6.2 - 6.12 that the sensor reads: the variants came through the binding table, the reference
// keys (6.2 - 6.8) and the waveform keys (6.3) are read here. The E-CFG conditions CH06 puts on them
// (world::radar::check_radar_config) refuse the run before the sensor is built.
void fill_radar(Reader& r, UnitConfigs& u) {
  wr::RadarConfig& c = u.radar;
  c.angle_arg = r.token<wr::AngleArg>("radar.pattern.angle_arg", {{"BE-SEPARABLE", wr::AngleArg::BE_SEPARABLE},
                                                                  {"UV-EXACT", wr::AngleArg::UV_EXACT}});
  c.norm = r.token<wr::PatternNorm>("radar.pattern.norm", {{"PUBLISHED", wr::PatternNorm::PUBLISHED},
                                                           {"UNIT-BORESIGHT", wr::PatternNorm::UNIT_BORESIGHT}});
  c.sigma_model = r.token<wr::SigmaModel>("radar.monopulse.sigma_model", {{"BLAIR-249", wr::SigmaModel::BLAIR_249},
                                                                          {"OFFAXIS", wr::SigmaModel::OFFAXIS}});
  c.max_dwells_per_look = static_cast<int>(r.integer("radar.max_dwells_per_look"));
  if (c.range == wr::RangeVariant::SNR_GAUSS) {
    c.range_snr_k_lin = r.real("radar.range.snr_k_lin");
    c.range_snr_fixed_frac_lin = r.real("radar.range.snr_fixed_frac_lin");
  }
  wr::RadarReference& ref = c.ref;
  ref.pt_w = r.real("radar.pt_w");
  ref.gain_lin = r.real("radar.gain_lin");
  ref.wavelength_m = r.real("radar.wavelength_m");
  ref.prop_factor_lin = r.real("radar.prop_factor_lin");
  ref.loss_tot_lin = r.real("radar.loss_tot_lin");
  ref.t0_k = r.real("radar.t0_k");
  ref.noise_figure_lin = r.real("radar.noise_figure_lin");
  if (c.link == wr::LinkVariant::PUBLISHED) ref.omega0_db = r.real("radar.omega0_db");
  ref.stc_range_m = r.real("radar.stc.range_m");
  ref.stc_exponent = r.integer("radar.stc.exponent");
  ref.dwell_time_us = r.integer("radar.dwell_time_us");
  ref.n_elem = r.integer("radar.n_elem");
  ref.pattern_norm_const_lin = r.real("radar.pattern.norm_const_lin");
  ref.pattern_squint0_deg = r.real("radar.pattern.squint0_deg");
  ref.monopulse_km0_prad = r.real("radar.monopulse.km0_prad");
  ref.monopulse_r_max_lin = r.real("radar.monopulse.r_max_lin");
  ref.track_gate_half_m = r.real("radar.range.track_gate_half_m");
  wr::WaveformKeys& w = c.waveform_keys;
  w.id = r.integer("radar.waveform.id");
  w.tau_e_s = r.reals("radar.waveform.tau_e_s");
  w.n_sub = r.integers("radar.waveform.n_sub");
  w.dr_m = r.reals("radar.waveform.dr_m");
  if (r.failed()) return;
  for (const wr::ConfigFinding& f : wr::check_radar_config(c))
    r.error(f.rule, f.key, "-",
            std::string("run assembly: the sensor model cannot run this radar configuration (CH06)") + f.hint);
}

void fill_tracker(Reader& r, UnitConfigs& u) {
  ct::TrackerConfig& t = u.tracker;
  t.range_per_look = r.token<ct::RangePerLook>("tracker.meas.range_per_look",
                                               {{"FIRST-DWELL", ct::RangePerLook::FIRST_DWELL},
                                                {"ALL-DWELLS", ct::RangePerLook::ALL_DWELLS}});
  t.sojourn_cv_s = r.real("tracker.imm.sojourn_cv_s");
  t.sojourn_ct_s = r.real("tracker.imm.sojourn_ct_s");
  if (t.mode_set == ct::ModeSet::CV_CA || t.mode_set == ct::ModeSet::CV_CT_CA)
    t.sojourn_ca_s = r.real("tracker.imm.sojourn_ca_s");
  t.mixing = r.token<ct::MixingRule>("tracker.imm.mixing", {{"AUGMENT-OWN", ct::MixingRule::AUGMENT_OWN},
                                                            {"ZERO-FILL", ct::MixingRule::ZERO_FILL}});
  t.zero_fill_var_omega = r.real("tracker.imm.zero_fill_var_omega_rad2ps2");
  t.zero_fill_var_acc = r.real("tracker.imm.zero_fill_var_acc_m2ps4");
  if (t.mode_set == ct::ModeSet::CV) t.single_cv_sigma_mps2 = r.real("tracker.imm.single_cv_sigma_mps2");
  t.gate_gamma = r.real("tracker.gate.gamma");
  t.opportunistic = r.on_off("tracker.assoc.opportunistic");
  t.nonassign_cost_frac = r.real("tracker.assoc.nonassign_cost_frac");
  t.cost = r.token<ct::AssocCost>("tracker.assoc.cost", {{"MAHAL", ct::AssocCost::MAHAL},
                                                         {"MAHAL-LOGDET", ct::AssocCost::MAHAL_LOGDET}});
  t.init_dwells = r.integer("track_mgmt.init_dwells");
  t.n_init = r.integer("track_mgmt.n_init");
  t.init_max_looks = r.integer("track_mgmt.init_max_looks");
  t.vel_prior_sigma_frac = r.real("track_mgmt.init.vel_prior_sigma_frac");
  if (t.confirm == ct::ConfirmVariant::M_OF_N) {
    t.confirm_m = r.integer("track_mgmt.confirm.m");
    t.confirm_n = r.integer("track_mgmt.confirm.n");
  } else if (t.confirm == ct::ConfirmVariant::EXISTENCE) {
    t.p_confirm = r.real("track_mgmt.confirm.p_confirm");
    t.p_init = r.real("track_mgmt.confirm.p_init");
  }
  t.lambda_per_s = r.real("track_mgmt.exist.lambda_per_s");
  t.tau_del = r.real("track_mgmt.exist.tau_del");
  t.exist_pg = r.real("track_mgmt.exist.pg");
  // track_mgmt.p0 has the conditional default 1 - epsilon_p (CH07 7.7.5): C holds the key only when it was declared.
  t.p0 = r.opt_real("track_mgmt.p0").value_or(1.0 - ct::kExistPClamp);
  t.beam_spacing = r.token<ct::BeamSpacing>("cue.beam_spacing_mode", {{"BEAMWIDTH", ct::BeamSpacing::BEAMWIDTH},
                                                                      {"DECLARED", ct::BeamSpacing::DECLARED}});
  if (t.beam_spacing == ct::BeamSpacing::DECLARED) t.cue_beam_spacing_rad = r.real("cue.beam_spacing_rad");
  t.pdest_window = r.integer("track_mgmt.pdest.window");
  t.pd_cap = r.real("track_mgmt.pdest.pd_cap");
  t.fluct = r.token<ct::PdFluct>("track_mgmt.pdest.fluct", {{"SW3", ct::PdFluct::SW3}, {"SW1", ct::PdFluct::SW1}});
  if (t.pdest == ct::PdEstVariant::MEDIAN5) {
    t.median_window = r.integer("track_mgmt.pdest.median_window");
    t.median_miss_offset_db = r.real("track_mgmt.pdest.median_miss_offset_db");
  } else if (t.pdest == ct::PdEstVariant::DESIGN) {
    t.pd_design = r.real("track_mgmt.pd_design");
  }
  if (t.delete_rule == ct::DeleteRule::COUNT_K) t.count_k = r.integer("track_mgmt.delete.count_k");
  else if (t.delete_rule == ct::DeleteRule::SCORE) t.score_dl = r.real("track_mgmt.delete.score_dl");
  else if (t.delete_rule == ct::DeleteRule::NO_UPDATE) t.no_update_s = r.real("track_mgmt.delete.no_update_s");
  t.covguard = r.on_off("track_mgmt.covguard");
  t.covguard_factor = r.real("track_mgmt.covguard_factor");
}

void fill_classes(Reader& r, const cfg::ResolvedConfig& c, UnitConfigs& u) {
  for (const std::string& name : c.classes) {
    const std::string p = "track_class." + name + ".";
    ct::ClassParams k;
    k.id = class_id(name);
    k.a_lat_max_mps2 = r.real(p + "a_lat_max_mps2");
    k.a_lon_max_mps2 = r.real(p + "a_lon_max_mps2");
    k.v_min_mps = r.real(p + "v_min_mps");
    k.v_max_mps = r.real(p + "v_max_mps");
    k.cv_sigma_frac = r.real(p + "cv_sigma_frac");
    k.man_sigma_frac = r.real(p + "man_sigma_frac");
    k.omega_tau_s = r.real(p + "omega_tau_s");
    k.weight = r.real(p + "weight");
    k.ct_sigma_basis = r.token<ct::CtSigmaBasis>(p + "ct_sigma_basis", {{"TOTAL", ct::CtSigmaBasis::TOTAL},
                                                                        {"LON", ct::CtSigmaBasis::LON}});
    k.dwells = static_cast<std::int8_t>(r.integer(p + "dwells"));
    u.classes.push_back(k);
  }
}

void fill_rrm(Reader& r, UnitConfigs& u) {
  namespace rrm = ct::rrm;
  rrm::RrmConfig& c = u.rrm;
  c.t_end_us = u.t_end_us;
  c.dwell_us = u.radar.ref.dwell_time_us;
  c.max_dwells_per_look = u.radar.max_dwells_per_look;
  c.min_revisit_us = r.integer("radar.min_set_interval_us");
  c.beam_switch_us = r.integer("radar.beam_switch_us");
  c.waveform_id = static_cast<std::int8_t>(u.radar.waveform_keys.id);
  const std::vector<double>& tau_e = u.radar.waveform_keys.tau_e_s;
  const auto w = static_cast<std::size_t>(c.waveform_id - 1);
  if (w < tau_e.size()) c.waveform_tau_e_s = tau_e[w];
  else r.error("CFG_RANGE", "radar.waveform.id", "-", "run assembly: no radar.waveform.tau_e_s element for the waveform");
  c.init_dwells = static_cast<int>(u.tracker.init_dwells);
  c.acq_deadline_us = r.integer("track_mgmt.acq_deadline_us");
  c.pfa = r.real("radar_control.pfa_lin");
  c.track_gate_half_m = u.radar.ref.track_gate_half_m;
  rrm::SearchConfig& s = c.search;
  s.weight = r.real("search.weight");
  if (s.variant == rrm::SearchVariant::SCHEDULED) {
    s.phase_us = r.integer("search.phase_us");
    s.frame_us = r.integer("search.frame_us");
    s.dwells_per_frame = r.integer("search.dwells_per_frame");
  } else if (s.variant == rrm::SearchVariant::RESERVED) {
    s.phase_us = r.integer("search.phase_us");
    s.block_us = r.integer("search.block_us");
    s.block_period_us = r.integer("search.block_period_us");
  }
  c.geo = u.geo;
}

void fill_plugins(Reader& r, const cfg::ResolvedConfig& c, const core::registry::Registry& reg, UnitConfigs& u) {
  u.host.error_mode = r.token<ct::plugin_host::ErrorMode>("plugins.error_mode",
                                                          {{"STRICT", ct::plugin_host::ErrorMode::STRICT},
                                                           {"LENIENT", ct::plugin_host::ErrorMode::LENIENT}});
  u.host.may_change = cfg::may_change_mask(c.tree);
  u.host.oracle_enabled = r.boolean("oracle.enabled");
  // Optional keys of the policy interface: absent from the resolved configuration unless a file sets them.
  if (const TomlValue* order = c.tree.find_path("policy.order"); order != nullptr && order->is_array()) {
    for (const TomlValue& v : order->as_array())
      if (v.is_string()) u.host.order.push_back(v.as_string());
  }
  if (const TomlValue* v = c.tree.find_path("policy.admission_defer_max_us"); v != nullptr && v->is_int())
    u.host.admission_defer_max_us = v->as_int();
  for (std::size_t i = 0; i < c.plugins.size(); ++i) {
    PluginUnit p;
    p.alg_id = c.plugins[i];
    p.short_name = core::registry::short_name(p.alg_id);
    p.variant = std::string(c.variant_of(p.alg_id));
    if (const core::registry::Entry* e = reg.find(p.alg_id)) p.layers = e->layers;
    // The L3 plug-in of the run: track management writes its index and ALG ID to the TRACK_DELETE tag and the
    // TRACK_SHED / TRACK_REJECT rows (CH12 12.3.2).
    if (std::find(p.layers.begin(), p.layers.end(), "L3") != p.layers.end()) {
      u.tracker.l3_plugin_index = static_cast<std::uint16_t>(i);
      u.tracker.l3_alg_id = p.alg_id;
    }
    u.plugins.push_back(std::move(p));
  }
}

void fill_eval(Reader& r, const cfg::ResolvedConfig& c, const world::scenario::ResolvedScenario& s, UnitConfigs& u) {
  eval::EvaluatorConfig& e = u.eval;
  e.t_end_us = u.t_end_us;
  e.t_d_us = u.rrm.dwell_us;
  e.t_sw_us = u.rrm.beam_switch_us;
  const std::int64_t m_c = u.tracker.confirm == ct::ConfirmVariant::IMMEDIATE
                               ? 0
                               : (u.tracker.confirm == ct::ConfirmVariant::EXISTENCE ? 1 : u.tracker.confirm_m);
  // T_min of the earliest confirmation: the look spacing the resource manager uses (radar.min_set_interval_us).
  e.t_cm_us = eval::confirm_min_time_us(u.tracker.n_init, m_c, u.tracker.init_dwells, u.rrm.min_revisit_us, e.t_d_us,
                                        e.t_sw_us);
  e.rho_s = ct::rrm::rho_search(u.rrm);
  e.pt_w = u.radar.ref.pt_w;
  e.tau_e_s = u.rrm.waveform_tau_e_s;
  e.waveform_id = static_cast<std::uint8_t>(u.rrm.waveform_id);
  e.geo = u.geo;
  // The pattern of the run's sensor (stage S3 built it from C): its variant, angle argument and norm are checked
  // against the binding table above; its parameters N, c_N and theta_sq0 are taken from it as they are.
  e.angle_arg = u.radar.angle_arg;
  e.pattern_norm = u.radar.norm;
  e.pattern_params = s.env->pattern->params();
  // test.eval.prepoint_off exists only in a configuration of purpose TEST (CH11 11.3, CH10 rule 20).
  if (const TomlValue* v = c.tree.find_path("test.eval.prepoint_off"); v != nullptr && v->is_bool())
    e.prepoint_off = v->as_bool();
  e.bw_source = r.token<eval::BwSource>("evaluation.lost.bw_source", {{"MODEL", eval::BwSource::MODEL},
                                                                      {"TEXT", eval::BwSource::TEXT}});
  e.range_gates = r.real("evaluation.lost.range_gates");
  e.gate_len_m = r.real("evaluation.lost.gate_len_m");
  e.vis_range_m = r.real("evaluation.fail.vis_range_m");
  e.vis_bw_frac = r.real("evaluation.fail.vis_bw_frac");
  e.covexit_rule = r.token<eval::CovexitRule>("evaluation.fail.covexit_rule", {{"CENSOR", eval::CovexitRule::CENSOR},
                                                                               {"GRACE", eval::CovexitRule::GRACE}});
  if (e.covexit_rule == eval::CovexitRule::GRACE) e.covexit_grace_us = r.integer("evaluation.fail.covexit_grace_us");
  e.misassoc_count = r.integer("evaluation.misassoc_count");
  e.assign_thr = r.real("evaluation.assign.assign_thr");
  e.diverge_thr = r.real("evaluation.assign.diverge_thr");
  e.acc_sample_set = r.token<eval::AccSampleSet>("evaluation.acc.sample_set",
                                                 {{"MAINTAINED", eval::AccSampleSet::MAINTAINED},
                                                  {"PRE-FAILURE", eval::AccSampleSet::PRE_FAILURE}});
  e.maneuver_thr_mps2 = r.reals("evaluation.acc.maneuver_thr_mps2");
  e.maneuver_hold_us = r.integer("evaluation.acc.maneuver_hold_us");
  e.cost_sample_set = r.token<eval::CostSampleSet>("evaluation.cost.sample_set",
                                                   {{"MAINTAINED", eval::CostSampleSet::MAINTAINED},
                                                    {"ALL", eval::CostSampleSet::ALL}});
  e.c1_time_weight_w = r.real("evaluation.cost.c1_time_weight_w");
  e.c2_time_weight_w = r.real("evaluation.cost.c2_time_weight_w");
  e.rt_quantiles = r.reals("evaluation.rt.quantiles");
  e.gospa_enable = r.on_off("evaluation.gospa.enable");
  if (e.gospa_enable) e.gospa_c_m = r.real("evaluation.gospa.c_m");
  // The target registry of the evaluator (CH11 11.0.3 "scenario" row): every scenario target, TargetId ascending,
  // with the weight of its declared class.
  for (const world::scenario::ScenarioTarget& t : s.targets) {
    eval::EvalTargetInfo info{t.id, t.track_class, 1.0};
    bool found = false;
    for (std::size_t i = 0; i < c.classes.size() && i < u.classes.size(); ++i) {
      if (c.classes[i] != t.track_class) continue;
      info.weight = u.classes[i].weight;
      found = true;
    }
    if (!found)
      r.error("CFG_REQUIRED", "track_class." + t.track_class + ".weight", "-",
              "run assembly: the class of a scenario target is not a class of the run");
    e.targets.push_back(std::move(info));
  }
  u.files.gospa_enable = e.gospa_enable;
}

// target.rcs.* of every scenario target (CH05 5.8.3), read from the target's element of S: explicit targets carry
// what they declare and the defaults of stage S2, generated targets what their group passes and the per-target
// defaults of stage S3 (CH10 10.3.7). A key that the run's variants need is required for every target, also for the
// members of a group that does not declare it; the combination rules of CH05 5.8.2 are checked per target with its
// own values.
void fill_rcs_targets(Reader& r, const world::scenario::ResolvedScenario& s, UnitConfigs& u) {
  const TomlValue* section = s.tree.find("target");
  const std::vector<TomlValue>* elements = section != nullptr && section->is_array() ? &section->as_array() : nullptr;
  const bool ou_grid = u.rcs.corr == wt::RcsCorrVariant::OU_GRID;
  for (const world::scenario::ScenarioTarget& t : s.targets) {
    const TomlValue* e = elements != nullptr && t.element < elements->size() ? &(*elements)[t.element] : nullptr;
    if (e == nullptr) {
      r.target_error("CFG_REQUIRED", t, "rcs", "-", "run assembly: the resolved scenario has no element for the target");
      continue;
    }
    const auto real = [e](std::string_view field) -> std::optional<double> {
      const TomlValue* v = e->find_path(field);
      if (v == nullptr) return std::nullopt;
      if (v->is_float()) return v->as_float();
      if (v->is_int()) return static_cast<double>(v->as_int());
      return std::nullopt;
    };
    wt::RcsTargetParams p;
    bool complete = true;
    if (ou_grid) {
      if (const auto v = real("rcs.tau_c_s")) {
        p.tau_c_s = *v;
      } else {
        r.target_error("CFG_REQUIRED", t, "rcs.tau_c_s", "-",
                       "run assembly: MDL-TGT-RCSCORR-v1:OU-GRID needs this key for every target (CH05 5.8.3)");
        complete = false;
      }
    }
    if (complete) {
      // The errors of the 5.8.2 rules with this target's values. Their W-OUSTEP is stage S2's, which reports every
      // target and group element that declares rcs.tau_c_s, so it is not repeated here.
      wt::Findings findings;
      (void)wt::check_rcs_params(wt::with_target(u.rcs, p), findings);
      for (const wt::Finding& f : findings)
        if (f.severity == wt::Severity::Error) r.target_error(f.rule, t, "rcs", "-", "run assembly: " + f.message);
    }
    u.rcs_targets.push_back(RcsTarget{t.id, p});
  }
}

void fill_logging(Reader& r, UnitConfigs& u) {
  log::LoggingConfig& l = u.logging;
  const std::string level = r.string("logging.level");
  if (const auto v = log::parse_level(level)) l.level = *v;
  else if (!level.empty()) r.error("CFG_ENUM", "logging.level", "-", "run assembly: no code for this value");
  l.detail_runs_per_cell = r.integer("logging.detail_runs_per_cell");
}

}  // namespace

bool build_unit_configs(const cfg::ResolvedConfig& c, const world::scenario::ResolvedScenario& s,
                        const core::registry::Registry& reg, UnitConfigs& u, cfg::ValidationLog& log) {
  u = UnitConfigs{};
  Reader r(c.tree, log);

  // 1. Run variants of the model items, through the code binding table (CH02 2.8.3). Algorithm items are made by
  //    the plug-in registration table; an infrastructure item with one variant has no option to select.
  for (const std::string& id : c.used_items) {
    const core::registry::Entry* e = reg.find(id);
    if (e == nullptr || e->is_alg()) continue;
    if (e->is_inf() && e->variants.size() <= 1) continue;
    const std::string_view variant = c.variant_of(id);
    if (const ModelBinding* b = find_model_binding(id, variant)) {
      b->apply(u);
    } else {
      r.error("CFG_MODEL_ID", "models." + id, "\"" + std::string(variant) + "\"",
              "run assembly: this variant has no code binding in this build");
    }
  }

  // 2. Run identity.
  u.scenario_id = r.string("meta.id");
  u.master_seed = c.master_seed;
  u.run_index = static_cast<std::uint32_t>(c.run_index);
  u.t_end_us = r.integer("run.end_us");

  // 3. Geometry and antenna pattern: the objects stage S3 built from C, so that the run and the scenario checks use
  //    one construction; the variants of the binding table must agree with them.
  if (s.env == nullptr || s.env->pattern == nullptr) {
    r.error("CFG_COMBINATION", "run", "-", "run assembly: the resolved scenario has no environment");
    log.sort();
    return false;
  }
  u.geo = s.env->geo;
  if (u.geo.earth != u.earth || u.geo.los != u.los)
    r.error("CFG_COMBINATION", "models.MDL-GEO-EARTH-v1", "-",
            "run assembly: the geometry of stage S3 differs from the run variants");
  if (s.env->pattern->variant() != u.radar.pattern)
    r.error("CFG_COMBINATION", "models.MDL-RAD-PATTERN-v1", "-",
            "run assembly: the antenna pattern of stage S3 differs from the run variant");

  // 4. The units, in dependency order of the shared values.
  fill_rcs_targets(r, s, u);
  fill_radar(r, u);
  if (s.env->pattern->angle_arg() != u.radar.angle_arg || s.env->pattern->norm() != u.radar.norm)
    r.error("CFG_COMBINATION", "radar.pattern.angle_arg", "-",
            "run assembly: the antenna pattern of stage S3 differs from the radar keys");
  fill_tracker(r, u);
  fill_classes(r, c, u);
  fill_rrm(r, u);
  // The run assembler is the last check before the run: the CH08 8.16.3 combinations of the resource manager. Stage
  // S2 refuses the same configurations today; this keeps the two from drifting apart.
  if (!r.failed()) {
    if (const std::optional<std::string> why = ct::rrm::check_config(u.rrm))
      r.error("CFG_COMBINATION", "radar_control", "-", "run assembly: the resource manager cannot run " + *why);
  }
  fill_plugins(r, c, reg, u);
  fill_eval(r, c, s, u);
  fill_logging(r, u);

  if (r.failed()) log.sort();
  return !r.failed();
}

}  // namespace sim::app
