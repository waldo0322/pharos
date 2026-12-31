// SPDX-License-Identifier: MIT
// src/world/scenario/env.cpp (sim_world). See env.hpp.
#include "world/scenario/env.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "core/config/resolve.hpp"
#include "core/config/s1.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/serial/toml_tree.hpp"
#include "world/scenario/cue_level.hpp"
#include "world/scenario/tree_access.hpp"

namespace sim::world::scenario {
namespace {

using detail::get_int;
using detail::get_real;
using detail::get_string;

geo::EarthVariant earth_of(std::string_view v) {
  return v == "FLAT" ? geo::EarthVariant::Flat : geo::EarthVariant::CurvedSphere;
}

geo::LosVariant los_of(std::string_view v) {
  if (v == "NONE") return geo::LosVariant::None;
  if (v == "EFFECTIVE-EARTH") return geo::LosVariant::EffectiveEarth;
  return geo::LosVariant::Spherical;
}

radar::PatternVariant pattern_of(std::string_view v) {
  return v == "GAUSS" ? radar::PatternVariant::GAUSS : radar::PatternVariant::BLAIR_PI;
}

// MDL-TGT-RCSFLUCT-v1 for one dwell (k = 1): scan and pulse forms coincide, so SW1/SW2 are m = 1 and SW3/SW4 m = 2
// (CH03 3.10.5, CH10 10.3.8).
void set_fluct(ScenarioEnv& env, std::string_view v) {
  if (v == "SW0") {
    env.fluct = num::Fluct::None;
    env.fluct_m = 1;
  } else if (v == "SW1") {
    env.fluct = num::Fluct::Scan;
    env.fluct_m = 1;
  } else if (v == "SW2") {
    env.fluct = num::Fluct::Pulse;
    env.fluct_m = 1;
  } else if (v == "SW4") {
    env.fluct = num::Fluct::Pulse;
    env.fluct_m = 2;
  } else {
    env.fluct = num::Fluct::Scan;
    env.fluct_m = 2;
  }
}

// The reference keys of CH06 that S3 reads (env.hpp); the others keep their registry defaults.
radar::RadarReference radar_reference(const serial::TomlValue& c) {
  radar::RadarReference r;
  r.pt_w = get_real(c, "radar.pt_w", r.pt_w);
  r.gain_lin = get_real(c, "radar.gain_lin", r.gain_lin);
  r.wavelength_m = get_real(c, "radar.wavelength_m", r.wavelength_m);
  r.prop_factor_lin = get_real(c, "radar.prop_factor_lin", r.prop_factor_lin);
  r.loss_tot_lin = get_real(c, "radar.loss_tot_lin", r.loss_tot_lin);
  r.t0_k = get_real(c, "radar.t0_k", r.t0_k);
  r.noise_figure_lin = get_real(c, "radar.noise_figure_lin", r.noise_figure_lin);
  r.stc_range_m = get_real(c, "radar.stc.range_m", r.stc_range_m);
  r.stc_exponent = get_int(c, "radar.stc.exponent", r.stc_exponent);
  r.dwell_time_us = get_int(c, "radar.dwell_time_us", r.dwell_time_us);
  r.n_elem = get_int(c, "radar.n_elem", r.n_elem);
  r.pattern_norm_const_lin = get_real(c, "radar.pattern.norm_const_lin", r.pattern_norm_const_lin);
  r.pattern_squint0_deg = get_real(c, "radar.pattern.squint0_deg", r.pattern_squint0_deg);
  return r;
}

namespace fs = std::filesystem;

// The pattern of a meta.presets element (CH10 10.2.2); stage S1 refuses any other.
bool preset_name_ok(std::string_view s) noexcept {
  if (s.empty()) return false;
  for (const char c : s)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  return true;
}

// The absolute, lexically normal form of a path, as stage S0 forms the scenario path and the deploy root.
fs::path normal_abs(const fs::path& p) {
  if (p.empty()) return p;
  std::error_code ec;
  const fs::path a = fs::absolute(p, ec);
  return (ec ? p : a).lexically_normal();
}

// The tree of a file's bytes; nullopt when there are none or they do not parse.
std::optional<serial::TomlValue> parsed(const std::optional<std::string>& bytes) {
  if (!bytes) return std::nullopt;
  serial::TomlParseResult r = serial::parse_toml(*bytes);
  if (!r.ok()) return std::nullopt;
  return std::move(r.root);
}

// The alg.edf.<class>.* declarations of one file layer into `edf` (the alg.edf table being merged): a key of this
// layer replaces the value an earlier layer declared for it.
void merge_edf(serial::TomlValue& edf, const serial::TomlValue& layer) {
  const serial::TomlValue* tables = layer.find_path("alg.edf");
  if (tables == nullptr || !tables->is_table()) return;
  for (const serial::TomlMember& m : tables->as_table()) {
    if (!m.value.is_table()) continue;
    serial::TomlValue* cls = edf.find(m.key);
    if (cls == nullptr) cls = &edf.set(m.key, serial::TomlValue::table());
    for (const std::string_view key : {std::string_view("band_edges_m"), std::string_view("period_us"),
                                       std::string_view("k")}) {
      if (const serial::TomlValue* v = m.value.find(key)) cls->set(key, *v);
    }
  }
}

// The domain of the three alg.edf.<class> keys (CH09 9.2.3, CH10 10.2.7): 1 - 16 bands, edges in [0, inf) starting at
// 0.0 and strictly increasing (X25), periods in [100 000, 10 000 000] us, dwell counts in [1, 5], one element of each
// array per band (X3).
constexpr std::size_t kMaxBands = 16;
constexpr std::int64_t kPeriodMinUs = 100'000;
constexpr std::int64_t kPeriodMaxUs = 10'000'000;
constexpr std::int64_t kDwellsMin = 1;
constexpr std::int64_t kDwellsMax = 5;

// One alg.edf.<class> table when every element of its three arrays is present and inside that domain; nullopt
// otherwise. An incomplete or unusable table is no table: a target of its class has none, so no load is estimated
// (10.5.4).
std::optional<EdfClassTable> usable_table(const serial::TomlValue& cls) {
  const serial::TomlValue* edges = cls.find("band_edges_m");
  const serial::TomlValue* periods = cls.find("period_us");
  const serial::TomlValue* dwells = cls.find("k");
  if (edges == nullptr || periods == nullptr || dwells == nullptr || !edges->is_array() || !periods->is_array() ||
      !dwells->is_array()) {
    return std::nullopt;
  }
  const std::size_t n = edges->as_array().size();
  if (n == 0 || n > kMaxBands || periods->as_array().size() != n || dwells->as_array().size() != n)
    return std::nullopt;
  EdfClassTable t;
  for (std::size_t j = 0; j < n; ++j) {
    const serial::TomlValue& e = edges->as_array()[j];
    const serial::TomlValue& p = periods->as_array()[j];
    const serial::TomlValue& k = dwells->as_array()[j];
    if (!(e.is_float() || e.is_int()) || !p.is_int() || !k.is_int()) return std::nullopt;
    const double edge = e.is_float() ? e.as_float() : static_cast<double>(e.as_int());
    const bool edge_ok = std::isfinite(edge) && (j == 0 ? edge == 0.0 : edge > t.band_edges_m.back());
    if (!edge_ok || p.as_int() < kPeriodMinUs || p.as_int() > kPeriodMaxUs || k.as_int() < kDwellsMin ||
        k.as_int() > kDwellsMax) {
      return std::nullopt;
    }
    t.band_edges_m.push_back(edge);
    t.period_us.push_back(p.as_int());
    t.k.push_back(k.as_int());
  }
  return t;
}

}  // namespace

EdfTables base_edf_tables(const core::config::ScenarioInput& base, const fs::path& deploy_root,
                          const core::config::FileSource& files) {
  const fs::path scenario = normal_abs(base.path);
  const std::optional<serial::TomlValue> file = parsed(base.unsaved_bytes ? base.unsaved_bytes : files.read(scenario));
  if (!file) return {};
  serial::TomlValue edf = serial::TomlValue::table();
  const serial::TomlValue* list = file->find_path("meta.presets");
  if (core::config::read_resolution(*file) == core::config::Resolution::kNone && list != nullptr && list->is_array()) {
    const fs::path root = normal_abs(deploy_root);
    std::set<std::string, std::less<>> seen;
    for (const serial::TomlValue& name : list->as_array()) {
      if (!name.is_string() || !preset_name_ok(name.as_string()) || !seen.insert(name.as_string()).second) continue;
      const std::string& n = name.as_string();
      const fs::path rel(std::u8string(reinterpret_cast<const char8_t*>(n.data()), n.size()) + u8".toml");
      const fs::path first = (scenario.parent_path() / "presets" / rel).lexically_normal();
      std::optional<std::string> bytes = files.read(first);
      if (!bytes && !root.empty()) bytes = files.read((root / "presets" / rel).lexically_normal());
      if (const std::optional<serial::TomlValue> preset = parsed(bytes)) merge_edf(edf, *preset);
    }
  }
  merge_edf(edf, *file);
  serial::TomlValue tree = serial::TomlValue::table();
  tree.set("alg", serial::TomlValue::table()).set("edf", std::move(edf));
  return edf_tables(tree);
}

EdfTables edf_tables(const serial::TomlValue& tree) {
  EdfTables out;
  const serial::TomlValue* tables = tree.find_path("alg.edf");
  if (tables == nullptr || !tables->is_table()) return out;
  for (const serial::TomlMember& m : tables->as_table()) {
    if (!m.value.is_table()) continue;
    if (std::optional<EdfClassTable> t = usable_table(m.value)) out.emplace(m.key, std::move(*t));
  }
  return out;
}

target::CueParams ScenarioEnv::cue_params() const {
  target::CueParams p;
  p.search_waveform = static_cast<std::uint8_t>(waveform_id);
  p.tau_e_s = tau_e_s;
  p.dr_m = dr_m;
  p.mode = cue_mode;
  p.spacing_rad = cue_spacing_rad;
  // 5.9.2: one-way beamwidths at |B| and |E - e_b|; one table serves both axes under BE-SEPARABLE (radar unit).
  p.bw_one_way_b = &pattern->one_way();
  p.bw_one_way_e = &pattern->one_way();
  return p;
}

ScenarioEnv make_scenario_env(const core::config::ResolvedConfig& cfg, const EdfTables* base_edf) {
  const serial::TomlValue& c = cfg.tree;
  ScenarioEnv env;
  env.t_end_us = get_int(c, "run.end_us", 0);
  env.min_elev_deg = get_real(c, "scenario.min_elev_deg", env.min_elev_deg);
  const std::string mode = get_string(c, "scenario.minsep.mode", "REDRAW");
  env.minsep_mode = mode == "WARN" ? MinsepMode::WARN : (mode == "OFF" ? MinsepMode::OFF : MinsepMode::REDRAW);
  env.minsep_variant = cfg.variant_of("MDL-SCN-MINSEP-v1") == "TWO-WAY" ? MinsepVariant::TWO_WAY : MinsepVariant::ONE_WAY;
  env.range_bins = get_int(c, "scenario.minsep.range_bins", 2);
  env.ref = radar_reference(c);

  // Site and geometry configuration: CH04 make_site / make_geo_config with every angle converted once (EQ-04-012).
  // The receive window is always enforced (CH04 EQ-04-037).
  const geo::Lla lla{geo::deg_to_rad(get_real(c, "site.lat_deg", 0.0)), geo::deg_to_rad(get_real(c, "site.lon_deg", 0.0)),
                     get_real(c, "site.height_m", 0.0)};
  env.face_az_deg = get_real(c, "site.face_azimuth_deg", 0.0);
  const geo::Site site =
      geo::make_site(lla, geo::deg_to_rad(env.face_az_deg), geo::deg_to_rad(get_real(c, "site.face_tilt_deg", 15.0)));
  const geo::EarthVariant earth = earth_of(cfg.variant_of("MDL-GEO-EARTH-v1"));
  env.flat = earth == geo::EarthVariant::Flat;
  env.beam_switch_us = get_int(c, "radar.beam_switch_us", 0);
  // The dwell rule (EQ-06-092): one length with BLAIR, lengths up to radar.dwell_max_us with BY-RANGE.
  const bool by_range = cfg.variant_of("MDL-RAD-DWELL-v1") == "BY-RANGE";
  env.dwell.shortest_us = env.ref.dwell_time_us;
  env.dwell.longest_us = by_range ? get_int(c, "radar.dwell_max_us", env.ref.dwell_time_us) : env.ref.dwell_time_us;
  env.dwell.step_us = get_int(c, "radar.dwell_step_us", env.dwell.step_us);
  env.dwell.margin_m = get_real(c, "radar.dwell_margin_m", env.dwell.margin_m);
  env.cue_range_max_m = by_range ? kCueRangeMaxByRangeM : kCueRangeMaxM;
  env.geo = geo::make_geo_config(site, earth, los_of(cfg.variant_of("MDL-GEO-LOS-v1")),
                                 get_real(c, "geo.los.dndh_perm", -3.9e-8), sim::to_seconds(env.dwell.longest_us));

  // Aircraft model keys (CH05 5.2.9); the truth step, v_min and epsilon_vz are the targets unit's constants.
  target::AircraftModelParams& a = env.aircraft;
  a.variant = cfg.variant_of("MDL-TGT-AIRSEG-v1") == "LOADFACTOR" ? target::AirsegVariant::LOADFACTOR
                                                                   : target::AirsegVariant::LATERAL;
  a.rise_us = get_int(c, "target_model.aircraft.rise_us", a.rise_us);
  a.overshoot_us = get_int(c, "target_model.aircraft.overshoot_us", a.overshoot_us);
  a.fall_us = get_int(c, "target_model.aircraft.fall_us", a.fall_us);
  a.lat_limit_mps2 = get_real(c, "target_model.aircraft.lat_limit_mps2", a.lat_limit_mps2);
  a.lon_limit_mps2 = get_real(c, "target_model.aircraft.lon_limit_mps2", a.lon_limit_mps2);

  const std::string_view airrand = cfg.variant_of("MDL-TGT-AIRRAND-v1");
  env.airrand_name = airrand.empty() ? "MARKOV-CT" : std::string(airrand);
  env.airrand = airrand == "SINGER-LAT" ? AirrandVariant::SINGER_LAT
                                        : (airrand == "WEAVE" ? AirrandVariant::WEAVE : AirrandVariant::MARKOV_CT);
  const std::string_view blair = cfg.variant_of("MDL-TGT-BLAIR6-v1");
  env.blair_name = blair.empty() ? "RECON-FIG" : std::string(blair);
  env.blair = blair == "RECON-TEXT" ? target::BlairVariant::RECON_TEXT : target::BlairVariant::RECON_FIG;
  env.cue_mode = get_string(c, "cue.beam_spacing_mode", "BEAMWIDTH") == "DECLARED" ? target::BeamSpacingMode::DECLARED
                                                                                     : target::BeamSpacingMode::BEAMWIDTH;
  env.cue_spacing_rad = get_real(c, "cue.beam_spacing_rad", 0.0);

  // Radar values (CH06): the coverage waveform w_kappa = radar.waveform.id (10.2.3).
  env.waveform_id = static_cast<int>(get_int(c, "radar.waveform.id", 8));
  const auto taus = detail::get_reals(c, "radar.waveform.tau_e_s");
  const auto drs = detail::get_reals(c, "radar.waveform.dr_m");
  const auto w = static_cast<std::size_t>(env.waveform_id - 1);
  env.tau_e_s = w < taus.size() ? taus[w] : 0.0;
  env.dwell.tau_e_s = env.tau_e_s;
  env.dr_m = w < drs.size() ? drs[w] : 0.0;
  env.link = cfg.variant_of("MDL-RAD-LINK-v1") == "EXACT" ? radar::LinkVariant::EXACT : radar::LinkVariant::PUBLISHED;
  const radar::AngleArg arg = get_string(c, "radar.pattern.angle_arg", "BE-SEPARABLE") == "UV-EXACT"
                                  ? radar::AngleArg::UV_EXACT
                                  : radar::AngleArg::BE_SEPARABLE;
  const radar::PatternNorm norm = get_string(c, "radar.pattern.norm", "PUBLISHED") == "UNIT-BORESIGHT"
                                      ? radar::PatternNorm::UNIT_BORESIGHT
                                      : radar::PatternNorm::PUBLISHED;
  env.pattern = std::make_shared<const radar::AntennaPattern>(pattern_of(cfg.variant_of("MDL-RAD-PATTERN-v1")), arg,
                                                              norm, site, 0, radar::pattern_params(env.ref));
  env.pfa = get_real(c, "radar_control.pfa_lin", 1.0e-6);
  set_fluct(env, cfg.variant_of("MDL-TGT-RCSFLUCT-v1"));

  // Search occupancy (EQ-08-025).
  const std::string_view search = cfg.variant_of("MDL-RRM-SEARCH-v1");
  env.search = search == "SCHEDULED" ? SearchVariant::SCHEDULED
                                     : (search == "RESERVED" ? SearchVariant::RESERVED : SearchVariant::NONE);
  env.frame_us = get_int(c, "search.frame_us", 0);
  env.dwells_per_frame = get_int(c, "search.dwells_per_frame", 0);
  env.block_us = get_int(c, "search.block_us", 0);
  env.block_period_us = get_int(c, "search.block_period_us", 0);

  env.classes = cfg.classes;
  env.edf = base_edf != nullptr ? *base_edf : edf_tables(c);
  return env;
}

}  // namespace sim::world::scenario
