// SPDX-License-Identifier: MIT
// src/app/bindings/model_bindings.cpp (sim_app). sim::app::kBindings of CH02 2.8.3. See model_bindings.hpp.
#include "app/bindings/model_bindings.hpp"

#include <algorithm>
#include <array>

#include "app/unit_config.hpp"
#include "core/registry/bindings.hpp"

namespace sim::app {

namespace {

namespace wr = world::radar;
namespace wt = world::target;
namespace ct = control;
namespace rrm = control::rrm;

using U = UnitConfigs;

// A variant that selects no option of a run component: the item has one implemented variant, or its variants are
// read where the comment at the row says (stage S3 reads the scenario and target items from C itself).
constexpr void none(U&) {}

constexpr bool binding_before(const ModelBinding& a, const ModelBinding& b) noexcept {
  return a.id != b.id ? a.id < b.id : a.variant < b.variant;   // byte order: char_traits<char> compares as unsigned
}

// Rows grouped by chapter; the table is put in (id, variant) byte order at compile time below.
constexpr ModelBinding kRows[] = {
    // --- CH04
    {"MDL-GEO-EARTH-v1", "CURVED-SPHERE", [](U& u) { u.earth = geo::EarthVariant::CurvedSphere; }},
    {"MDL-GEO-EARTH-v1", "FLAT", [](U& u) { u.earth = geo::EarthVariant::Flat; }},
    {"MDL-GEO-FOV-v1", "BROADSIDE60", &none},
    {"MDL-GEO-FRAMES-v1", "WGS84", &none},
    {"MDL-GEO-LOS-v1", "SPHERICAL", [](U& u) { u.los = geo::LosVariant::Spherical; }},
    {"MDL-GEO-LOS-v1", "EFFECTIVE-EARTH", [](U& u) { u.los = geo::LosVariant::EffectiveEarth; }},
    {"MDL-GEO-LOS-v1", "NONE", [](U& u) { u.los = geo::LosVariant::None; }},
    // --- CH05: the trajectory, cue and mean-RCS items are read by stage S3 (world::scenario); the run reads the
    //     fluctuation and correlation variants of the RCS sampler
    {"MDL-TGT-AIRRAND-v1", "MARKOV-CT", &none},
    {"MDL-TGT-AIRRAND-v1", "SINGER-LAT", &none},
    {"MDL-TGT-AIRRAND-v1", "WEAVE", &none},
    {"MDL-TGT-AIRSEG-v1", "LATERAL", &none},
    {"MDL-TGT-AIRSEG-v1", "LOADFACTOR", &none},
    {"MDL-TGT-BLAIR6-v1", "RECON-FIG", &none},
    {"MDL-TGT-BLAIR6-v1", "RECON-TEXT", &none},
    {"MDL-TGT-CUE-v1", "SEARCH-FIRST", &none},
    {"MDL-TGT-RCSCORR-v1", "INDEPENDENT", [](U& u) { u.rcs.corr = wt::RcsCorrVariant::INDEPENDENT; }},
    {"MDL-TGT-RCSCORR-v1", "OU-GRID", [](U& u) { u.rcs.corr = wt::RcsCorrVariant::OU_GRID; }},
    {"MDL-TGT-RCSFLUCT-v1", "SW0", [](U& u) { u.rcs.fluct = wt::RcsFluctVariant::SW0; }},
    {"MDL-TGT-RCSFLUCT-v1", "SW1", [](U& u) { u.rcs.fluct = wt::RcsFluctVariant::SW1; }},
    {"MDL-TGT-RCSFLUCT-v1", "SW2", [](U& u) { u.rcs.fluct = wt::RcsFluctVariant::SW2; }},
    {"MDL-TGT-RCSFLUCT-v1", "SW3", [](U& u) { u.rcs.fluct = wt::RcsFluctVariant::SW3; }},
    {"MDL-TGT-RCSFLUCT-v1", "SW4", [](U& u) { u.rcs.fluct = wt::RcsFluctVariant::SW4; }},
    {"MDL-TGT-RCSMEAN-v1", "DECLARED", &none},
    {"MDL-TGT-TRUTHGRID-v1", "RK4-HERMITE5", &none},
    // --- CH06
    {"MDL-RAD-DETECT-v1", "BLAIR-IQ", &none},
    {"MDL-RAD-DOPPLER-v1", "MATCHED", [](U& u) { u.radar.doppler = wr::DopplerVariant::MATCHED; }},
    {"MDL-RAD-DOPPLER-v1", "RESIDUAL", [](U& u) { u.radar.doppler = wr::DopplerVariant::RESIDUAL; }},
    // MDL-RAD-DWELL-v1: the scenario environment builds the rule (world::scenario::make_scenario_env).
    {"MDL-RAD-DWELL-v1", "BLAIR", &none},
    {"MDL-RAD-DWELL-v1", "BY-RANGE", &none},
    {"MDL-RAD-DWELLTIMING-v1", "SEQUENTIAL", &none},
    {"MDL-RAD-ENERGY-v1", "BLAIR", &none},
    // MDL-RAD-FA-v1 also decides EQ-07-043 or EQ-07-044 in the tracker.
    {"MDL-RAD-FA-v1", "OFF",
     [](U& u) {
       u.radar.false_alarm = wr::FalseAlarmVariant::OFF;
       u.tracker.false_alarms_on = false;
     }},
    {"MDL-RAD-FA-v1", "ON",
     [](U& u) {
       u.radar.false_alarm = wr::FalseAlarmVariant::ON;
       u.tracker.false_alarms_on = true;
     }},
    {"MDL-RAD-LINK-v1", "PUBLISHED", [](U& u) { u.radar.link = wr::LinkVariant::PUBLISHED; }},
    {"MDL-RAD-LINK-v1", "EXACT", [](U& u) { u.radar.link = wr::LinkVariant::EXACT; }},
    // MDL-RAD-LOOKCOMB-v1: the sensor's decision rule, the thresholds and dwell commands of the resource manager.
    {"MDL-RAD-LOOKCOMB-v1", "NCI",
     [](U& u) {
       u.radar.combine = core::Combine::NCI;
       u.rrm.look_combine = LookCombine::NCI;
     }},
    {"MDL-RAD-LOOKCOMB-v1", "BLAIR-OR",
     [](U& u) {
       u.radar.combine = core::Combine::BLAIR_OR;
       u.rrm.look_combine = LookCombine::BLAIR_OR;
     }},
    {"MDL-RAD-MONOPULSE-v1", "BLAIR-SIGNAL", [](U& u) { u.radar.monopulse = wr::MonopulseVariant::BLAIR_SIGNAL; }},
    {"MDL-RAD-MONOPULSE-v1", "GAUSS-249", [](U& u) { u.radar.monopulse = wr::MonopulseVariant::GAUSS_249; }},
    {"MDL-RAD-MONOPULSE-v1", "BLAIR-CAL", [](U& u) { u.radar.monopulse = wr::MonopulseVariant::BLAIR_CAL; }},
    // MDL-RAD-MULTITGT-v1: the targets that a look receives, and the tracks that its detections can update.
    {"MDL-RAD-MULTITGT-v1", "SUPERPOSE-ALL",
     [](U& u) {
       u.radar.multi_target = wr::MultiTargetVariant::SUPERPOSE_ALL;
       u.tracker.own_echo = false;
     }},
    {"MDL-RAD-MULTITGT-v1", "OWN-ECHO",
     [](U& u) {
       u.radar.multi_target = wr::MultiTargetVariant::OWN_ECHO;
       u.tracker.own_echo = true;
     }},
    // MDL-RAD-PATTERN-v1: the sensor's pattern and the pointing-loss function of the evaluator (CH11 EQ-11-020).
    {"MDL-RAD-PATTERN-v1", "BLAIR-PI",
     [](U& u) {
       u.radar.pattern = wr::PatternVariant::BLAIR_PI;
       u.eval.pattern = wr::PatternVariant::BLAIR_PI;
     }},
    {"MDL-RAD-PATTERN-v1", "GAUSS",
     [](U& u) {
       u.radar.pattern = wr::PatternVariant::GAUSS;
       u.eval.pattern = wr::PatternVariant::GAUSS;
     }},
    // MDL-RAD-PDCALC-v1 is the offline P_d calculation (role ORACLE); no run component reads its variant.
    {"MDL-RAD-PDCALC-v1", "EXACT", &none},
    {"MDL-RAD-RANGE-v1", "GATE-RELATIVE", [](U& u) { u.radar.range = wr::RangeVariant::GATE_RELATIVE; }},
    {"MDL-RAD-RANGE-v1", "ABS-GRID", [](U& u) { u.radar.range = wr::RangeVariant::ABS_GRID; }},
    {"MDL-RAD-RANGE-v1", "SNR-GAUSS", [](U& u) { u.radar.range = wr::RangeVariant::SNR_GAUSS; }},
    {"MDL-RAD-SCANLOSS-v1", "BLAIR", [](U& u) { u.radar.scan_loss = wr::ScanLossVariant::BLAIR; }},
    {"MDL-RAD-SCANLOSS-v1", "PROJECTED", [](U& u) { u.radar.scan_loss = wr::ScanLossVariant::PROJECTED; }},
    {"MDL-RAD-STC-v1", "BLAIR", &none},
    {"MDL-RAD-WAVEFORM-v1", "BLAIR8", &none},
    // --- CH07
    {"MDL-PLN-PD-v1", "EXACT", &none},
    {"MDL-PLN-SNR-v1", "LINK-R4", &none},
    {"MDL-TRK-ASSOC-v1", "GNN", [](U& u) { u.tracker.assoc = ct::AssocVariant::GNN; }},
    {"MDL-TRK-ASSOC-v1", "IPDA-PDA", [](U& u) { u.tracker.assoc = ct::AssocVariant::IPDA_PDA; }},
    {"MDL-TRK-CONFIRM-v1", "IMMEDIATE", [](U& u) { u.tracker.confirm = ct::ConfirmVariant::IMMEDIATE; }},
    {"MDL-TRK-CONFIRM-v1", "M-OF-N", [](U& u) { u.tracker.confirm = ct::ConfirmVariant::M_OF_N; }},
    {"MDL-TRK-CONFIRM-v1", "EXISTENCE", [](U& u) { u.tracker.confirm = ct::ConfirmVariant::EXISTENCE; }},
    {"MDL-TRK-COVEXIT-v1", "PREDICTED", &none},
    {"MDL-TRK-DELETE-v1", "EXISTENCE", [](U& u) { u.tracker.delete_rule = ct::DeleteRule::EXISTENCE; }},
    {"MDL-TRK-DELETE-v1", "COUNT-K", [](U& u) { u.tracker.delete_rule = ct::DeleteRule::COUNT_K; }},
    {"MDL-TRK-DELETE-v1", "SCORE", [](U& u) { u.tracker.delete_rule = ct::DeleteRule::SCORE; }},
    {"MDL-TRK-DELETE-v1", "NO-UPDATE", [](U& u) { u.tracker.delete_rule = ct::DeleteRule::NO_UPDATE; }},
    {"MDL-TRK-EXIST-v1", "IPDA", &none},
    {"MDL-TRK-GATE-v1", "COMBINED", [](U& u) { u.tracker.gate_form = ct::GateForm::COMBINED; }},
    {"MDL-TRK-GATE-v1", "COMMON-MAX", [](U& u) { u.tracker.gate_form = ct::GateForm::COMMON_MAX; }},
    {"MDL-TRK-GATE-v1", "MODE-UNION", [](U& u) { u.tracker.gate_form = ct::GateForm::MODE_UNION; }},
    {"MDL-TRK-IMM-v1", "CV-CT", [](U& u) { u.tracker.mode_set = ct::ModeSet::CV_CT; }},
    {"MDL-TRK-IMM-v1", "CV-CA", [](U& u) { u.tracker.mode_set = ct::ModeSet::CV_CA; }},
    {"MDL-TRK-IMM-v1", "CV-CT-CA", [](U& u) { u.tracker.mode_set = ct::ModeSet::CV_CT_CA; }},
    {"MDL-TRK-IMM-v1", "CV", [](U& u) { u.tracker.mode_set = ct::ModeSet::CV; }},
    {"MDL-TRK-INIT-v1", "CUE-LS", &none},
    {"MDL-TRK-MEAS-v1", "SPHERICAL-EKF", &none},
    {"MDL-TRK-MOTION-v1", "DWNA", [](U& u) { u.tracker.noise = ct::NoiseTime::DWNA; }},
    {"MDL-TRK-MOTION-v1", "CWNA", [](U& u) { u.tracker.noise = ct::NoiseTime::CWNA; }},
    {"MDL-TRK-PDEST-v1", "CMLE-LB", [](U& u) { u.tracker.pdest = ct::PdEstVariant::CMLE_LB; }},
    {"MDL-TRK-PDEST-v1", "MEDIAN5", [](U& u) { u.tracker.pdest = ct::PdEstVariant::MEDIAN5; }},
    {"MDL-TRK-PDEST-v1", "DESIGN", [](U& u) { u.tracker.pdest = ct::PdEstVariant::DESIGN; }},
    // --- CH08
    {"MDL-RRM-DECOVH-v1", "ZERO", [](U& u) { u.rrm.decision_overhead = rrm::DecisionOverheadVariant::ZERO; }},
    {"MDL-RRM-DECOVH-v1", "HOLD-DECLARED",
     [](U& u) { u.rrm.decision_overhead = rrm::DecisionOverheadVariant::HOLD_DECLARED; }},
    {"MDL-RRM-DECOVH-v1", "RESERVE-ONLY",
     [](U& u) { u.rrm.decision_overhead = rrm::DecisionOverheadVariant::RESERVE_ONLY; }},
    {"MDL-RRM-DISPATCH-v1", "NP-EDF", &none},
    {"MDL-RRM-HOSTJOB-v1", "STANDARD", &none},
    {"MDL-RRM-JOB-v1", "BLAIR", &none},
    {"MDL-RRM-OVERLOAD-v1", "DEFER-MINREV", &none},
    {"MDL-RRM-PFA-v1", "DECLARED", &none},
    // MDL-RRM-POINTING-v1: the dispatcher's prediction time and the evaluator's aim comparison (CH11 11.3).
    {"MDL-RRM-POINTING-v1", "LOOK-START",
     [](U& u) {
       u.rrm.pointing = rrm::PointingVariant::LOOK_START;
       u.eval.pointing = eval::PointingVariant::LOOK_START;
     }},
    {"MDL-RRM-POINTING-v1", "REQUEST-TIME",
     [](U& u) {
       u.rrm.pointing = rrm::PointingVariant::REQUEST_TIME;
       u.eval.pointing = eval::PointingVariant::REQUEST_TIME;
     }},
    {"MDL-RRM-RELOOK-v1", "NOMINAL", &none},
    {"MDL-RRM-SEARCH-v1", "SCHEDULED", [](U& u) { u.rrm.search.variant = rrm::SearchVariant::SCHEDULED; }},
    {"MDL-RRM-SEARCH-v1", "RESERVED", [](U& u) { u.rrm.search.variant = rrm::SearchVariant::RESERVED; }},
    {"MDL-RRM-SEARCH-v1", "NONE", [](U& u) { u.rrm.search.variant = rrm::SearchVariant::NONE; }},
    {"MDL-RRM-TIMELINE-v1", "WORK-CONSERVING", [](U& u) { u.rrm.timeline = rrm::TimelineVariant::WORK_CONSERVING; }},
    // --- CH10: read by stage S3 (world::scenario)
    {"MDL-SCN-ARC-v1", "STANDARD", &none},
    {"MDL-SCN-MINSEP-v1", "ONE-WAY", &none},
    {"MDL-SCN-MINSEP-v1", "TWO-WAY", &none},
    {"MDL-SCN-MIXGEN-v1", "BLAIR-SPEC", &none},
    // --- CH11
    {"MDL-EVL-ACC-v1", "STANDARD", &none},
    {"MDL-EVL-ASSIGN-v1", "PROVENANCE", &none},
    {"MDL-EVL-CAP-v1", "STANDARD", &none},
    {"MDL-EVL-COST-v1", "BLAIR", &none},
    {"MDL-EVL-FAIL-v1", "FIRST-EVENT", &none},
    {"MDL-EVL-GOSPA-v1", "STANDARD", &none},
    {"MDL-EVL-LOST-v1", "AXIS", [](U& u) { u.eval.lost = eval::LostVariant::AXIS; }},
    {"MDL-EVL-RT-v1", "STANDARD", &none},
    {"MDL-EVL-SAMPLE-v1", "GRID-PREDWELL-EVENT",
     [](U& u) { u.eval.sample = eval::SampleVariant::GRID_PREDWELL_EVENT; }},
    {"MDL-EVL-STAT-v1", "STANDARD", &none},
};

constexpr auto kBindings = [] {
  std::array<ModelBinding, std::size(kRows)> t{};
  for (std::size_t i = 0; i < t.size(); ++i) t[i] = kRows[i];
  std::sort(t.begin(), t.end(), binding_before);
  return t;
}();

}  // namespace

std::span<const ModelBinding> model_bindings() noexcept { return kBindings; }

const ModelBinding* find_model_binding(std::string_view id, std::string_view variant) noexcept {
  const ModelBinding key{id, variant, &none};
  const auto it = std::lower_bound(kBindings.begin(), kBindings.end(), key, binding_before);
  return it != kBindings.end() && it->id == id && it->variant == variant ? &*it : nullptr;
}

std::vector<std::string> check_model_bindings(const core::registry::Registry& reg) {
  return core::registry::check_binding_table<ModelBinding>(reg, kBindings);
}

}  // namespace sim::app
