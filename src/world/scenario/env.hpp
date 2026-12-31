// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/env.hpp (sim_world). The typed values of the resolved configuration C that stage S3 reads
// (CH10 10.2.3, 10.3 - 10.5): site and earth (CH04), the aircraft model keys (CH05 5.2.9), the radar reference values
// and variants of the coverage, beamwidth and cue-range computations (CH06), the search occupancy (CH08 EQ-08-025),
// the static-period tables of the load estimate (CH09 9.2, CH10 10.5.4) and the scenario keys of the generator and
// of the minimum-separation check. Built once per resolved configuration; campaign threads can share it (it holds no
// run state).

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "core/config/resolve.hpp"
#include "core/dwell_rule.hpp"
#include "core/num/pd_series.hpp"
#include "core/serial/toml_tree.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_params.hpp"
#include "world/target/aircraft_seg.hpp"
#include "world/target/blair6.hpp"
#include "world/target/cue.hpp"

namespace sim::world::scenario {

// Internal constants of stage S3 (CH10 10.2.3 internal constants; not configuration keys).
inline constexpr std::int64_t kCheckGridUs = 50000;  // scenario.check_grid_us (Delta_g): the S3 truth check grid
inline constexpr std::int64_t kRedrawLimit = 100;    // scenario.redraw_limit (N_rd): attempts per member (10.4.2)

enum class MinsepMode : std::uint8_t { REDRAW = 0, WARN = 1, OFF = 2 };          // scenario.minsep.mode
enum class MinsepVariant : std::uint8_t { ONE_WAY = 0, TWO_WAY = 1 };           // MDL-SCN-MINSEP-v1
enum class SearchVariant : std::uint8_t { NONE = 0, SCHEDULED = 1, RESERVED = 2 };  // MDL-RRM-SEARCH-v1
enum class AirrandVariant : std::uint8_t { MARKOV_CT = 0, SINGER_LAT = 1, WEAVE = 2 };  // MDL-TGT-AIRRAND-v1

// alg.edf.<class>.* (CH09 9.2.3): band edges (m), periods (us) and dwell counts, one entry per band.
struct EdfClassTable {
  std::vector<double> band_edges_m;
  std::vector<Time> period_us;
  std::vector<std::int64_t> k;
};
using EdfTables = std::map<std::string, EdfClassTable, std::less<>>;

// The usable alg.edf.<class> tables of a configuration tree: the three arrays present with one element per band (X3)
// and every element inside the domain of CH09 9.2.3 (1 - 16 bands, edges from 0.0 strictly increasing (X25), periods
// in [100 000, 10 000 000] us, k in [1, 5]). A class whose table fails has no table (no load estimate, CH10 10.5.4).
EdfTables edf_tables(const serial::TomlValue& tree);

// The static-period tables of the load estimate (CH10 10.5.4): the alg.edf.<class>.* declarations of a base scenario
// file and its presets, layers 2 - 3, before stage S2 drops the keys of an item outside U. The base is the scenario
// file of a single run and campaign.base of a campaign cell; layers 4 - 5 (campaign set, arm, axis, --set) do not
// enter, and neither does policy.plugins. The files are read as stage S0 reads them: the scenario bytes (the unsaved
// bytes when given), then the presets of its meta.presets in that order from the two roots of CH10 10.1.2 (the
// scenario's folder, then deploy_root); a resolved file reads none (10.1.8). Layers merge per key, presets first and
// the scenario file last, and the merged table of each class passes the checks of edf_tables before it is kept: an
// incomplete or unusable merged table is no table. A file that cannot be read or parsed contributes nothing. An empty
// result is the explicitly empty baseline: no class has a table and no load is estimated.
EdfTables base_edf_tables(const core::config::ScenarioInput& base, const std::filesystem::path& deploy_root,
                          const core::config::FileSource& files);

struct ScenarioEnv {
  // run and scenario keys (CH10 10.2.3)
  Time t_end_us = 0;                         // run.end_us
  double min_elev_deg = 0.5;                 // scenario.min_elev_deg (E_min)
  MinsepMode minsep_mode = MinsepMode::REDRAW;
  MinsepVariant minsep_variant = MinsepVariant::ONE_WAY;
  std::int64_t range_bins = 2;               // scenario.minsep.range_bins (n_r)

  // geometry (CH04); its receive window is that of the longest dwell: no look exists at stage S3
  geo::GeoConfig geo{};
  double face_az_deg = 0.0;                  // site.face_azimuth_deg (alpha_f), as declared
  bool flat = false;                         // MDL-GEO-EARTH-v1 = FLAT

  // targets (CH05)
  target::AircraftModelParams aircraft;      // target_model.aircraft.* and the MDL-TGT-AIRSEG-v1 variant
  AirrandVariant airrand = AirrandVariant::MARKOV_CT;
  std::string airrand_name;                  // the variant name (origin.maneuver)
  target::BlairVariant blair = target::BlairVariant::RECON_FIG;
  std::string blair_name;
  target::BeamSpacingMode cue_mode = target::BeamSpacingMode::BEAMWIDTH;
  double cue_spacing_rad = 0.0;

  // radar (CH06)
  int waveform_id = 8;                       // radar.waveform.id (w_kappa)
  double tau_e_s = 0.0;                      // radar.waveform.tau_e_s[w]
  double dr_m = 0.0;                         // radar.waveform.dr_m[w]
  Time beam_switch_us = 0;                   // radar.beam_switch_us (t_sw)
  core::DwellRule dwell;                     // MDL-RAD-DWELL-v1 (EQ-06-092)
  double cue_range_max_m = 200000.0;         // upper limit of the PD-LEVEL cue range (CH10 10.3.8)
  // The reference keys of CH06 that S3 reads: the seven link inputs (Omega_0, 6.2), radar.stc.range_m and
  // radar.stc.exponent (EQ-06-002, EQ-10-013), radar.dwell_time_us (the shortest dwell, the one of search) and the
  // pattern keys N, c_N, theta_sq0.
  radar::RadarReference ref;
  radar::LinkVariant link = radar::LinkVariant::PUBLISHED;
  std::shared_ptr<const radar::AntennaPattern> pattern;  // the run's pattern variant: beamwidth tables (EQ-06-027)
  double pfa = 1.0e-6;                       // radar_control.pfa_lin
  num::Fluct fluct = num::Fluct::Scan;       // MDL-TGT-RCSFLUCT-v1 as an N5 fluctuation (k = 1)
  std::int64_t fluct_m = 2;                  // its m

  // search occupancy (CH08 EQ-08-025)
  SearchVariant search = SearchVariant::NONE;
  Time frame_us = 0;                         // search.frame_us (T_f)
  std::int64_t dwells_per_frame = 0;         // search.dwells_per_frame (n_s)
  Time block_us = 0;                         // search.block_us (B_s)
  Time block_period_us = 0;                  // search.block_period_us (P_s)

  // classes (CH10 10.2.5) and the static-period tables of the load estimate (CH10 10.5.4)
  std::vector<std::string> classes;          // class_names() of C, byte order
  EdfTables edf;

  const radar::BeamwidthTable& minsep_table() const {
    return minsep_variant == MinsepVariant::ONE_WAY ? pattern->one_way() : pattern->two_way();
  }
  // The cue parameters of the run's targets (CH05 5.9.2); the tables point into pattern.
  target::CueParams cue_params() const;
};

// Reads the S3 values of C. C has passed S2, so every key is present or inactive and every variant is known.
// base_edf: the static-period tables of the base scenario (CH10 10.5.4); without it the tables of C itself, which are
// the same for a run whose layers 4 - 5 leave alg.edf.* alone and whose policy list keeps ALG-EDF-v1.
ScenarioEnv make_scenario_env(const core::config::ResolvedConfig& c, const EdfTables* base_edf = nullptr);

}  // namespace sim::world::scenario
