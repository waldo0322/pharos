// SPDX-License-Identifier: MIT
#pragma once

#include <array>
#include <string_view>
#include "gui/model/screen_id.hpp"

namespace sim::gui::editor {

enum class SetupPage {
  Overview, Audit, Flights, Search, Details, Presets, Policy, Site, AircraftModels,
  Radar, Tracking, Classes, Evaluation, Run, Recording, Repair, None
};

struct SetupDestination {
  SetupPage page;
  const char* group;
  const char* name;
  ScreenId screen;
};

inline constexpr std::array setup_destinations{
    SetupDestination{SetupPage::Overview, "Review", "Experiment overview", ScreenId::SCENARIO},
    SetupDestination{SetupPage::Audit, "Review", "Input audit", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Flights, "Workload", "Targets and flights", ScreenId::SCENARIO},
    SetupDestination{SetupPage::Search, "Workload", "Search workload", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Details, "Workload", "Scenario details", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Presets, "Workload", "Presets", ScreenId::SCENARIO},
    SetupDestination{SetupPage::Policy, "Scheduling", "Scheduling policy", ScreenId::POLICY},
    SetupDestination{SetupPage::Site, "Models and evaluation", "Site and coverage", ScreenId::SETTINGS},
    SetupDestination{SetupPage::AircraftModels, "Models and evaluation", "Target models", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Radar, "Models and evaluation", "Radar model", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Tracking, "Models and evaluation", "Tracking model", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Classes, "Models and evaluation", "Track classes", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Evaluation, "Models and evaluation", "Evaluation rules", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Run, "Run options", "Run settings", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Recording, "Run options", "Recording", ScreenId::SETTINGS},
    SetupDestination{SetupPage::Repair, "Repair", "Unrecognized inputs", ScreenId::SCENARIO}};

constexpr const SetupDestination& destination(SetupPage page) {
  return setup_destinations[static_cast<unsigned>(page)];
}

struct FieldOwner {
  SetupPage page;
  const char* group;
};

constexpr FieldOwner field_owner(std::string_view p) {
  using P = SetupPage;
  if (p == "meta.presets") return {P::Presets, "Presets"};
  if (p == "meta.kind" || p == "meta.format_version" || p.starts_with("meta.campaign.") || p == "meta.generator" || p == "meta.resolution" || p == "meta.resolved_from")
    return {P::Details, "Source details"};
  if (p.starts_with("meta.")) return {P::Details, "Scenario details"};
  if (p.starts_with("scenario.") || p.starts_with("models.MDL-SCN-")) return {P::Details, "Scenario constraints"};
  if (p.starts_with("target.") || p.starts_with("target[")) return {P::Flights, "Individual targets"};
  if (p.starts_with("target_group.") || p.starts_with("target_group[")) return {P::Flights, "Target groups"};
  if (p.starts_with("search.") || p == "models.MDL-RRM-SEARCH-v1") return {P::Search, "Search jobs"};
  if (p.starts_with("cue.")) return {P::Search, "Initial cues"};
  if (p.starts_with("site.")) return {P::Site, "Radar site"};
  if (p.starts_with("geo.") || p.starts_with("models.MDL-GEO-")) return {P::Site, "Coverage and geometry"};
  if (p.starts_with("models.MDL-TGT-RCS")) return {P::AircraftModels, "Radar cross section (RCS) fluctuations"};
  if (p.starts_with("target_model.") || p.starts_with("models.MDL-TGT-")) return {P::AircraftModels, "Random target motion"};
  if (p == "radar.beam_switch_us" || p == "radar.dwell_time_us" || p == "radar.max_dwells_per_look" ||
      p == "radar.min_set_interval_us" || p == "models.MDL-RRM-POINTING-v1" || p == "models.MDL-RRM-TIMELINE-v1")
    return {P::Radar, "Beam timing and pointing"};
  if (p.starts_with("radar.waveform.") || p.starts_with("radar.range.") || p.starts_with("radar.stc.") ||
      p == "models.MDL-RAD-RANGE-v1") return {P::Radar, "Waveform and range"};
  if (p.starts_with("radar.") || p == "radar_control.pfa_lin" || p.starts_with("models.MDL-RAD-"))
    return {P::Radar, "Signal and measurement"};
  if (p.starts_with("track_mgmt.") || p == "models.MDL-TRK-CONFIRM-v1" || p == "models.MDL-TRK-DELETE-v1" ||
      p == "models.MDL-TRK-PDEST-v1") return {P::Tracking, "Track creation and deletion"};
  if (p.starts_with("tracker.") || p.starts_with("models.MDL-TRK-")) return {P::Tracking, "Association and filtering"};
  if (p.starts_with("track_class.")) return {P::Classes, "Track classes"};
  if (p.starts_with("policy.")) return {P::Policy, "Components and policy name"};
  if (p == "radar_control.policy_may_change") return {P::Policy, "Policy permissions"};
  if (p.starts_with("plugins.")) return {P::Policy, "Plug-in behavior"};
  if (p.starts_with("alg.")) return {P::Policy, "Policy parameters"};
  if (p.starts_with("models.ALG-") || p == "models.MDL-RRM-DECOVH-v1" || p == "models.MDL-RRM-OVERLOAD-v1" ||
      p == "models.MDL-RRM-RELOOK-v1") return {P::Policy, "Scheduling options"};
  if (p.starts_with("evaluation.acc.") || p.starts_with("evaluation.assign.") || p.starts_with("evaluation.gospa.") ||
      p == "evaluation.misassoc_count" || p == "models.MDL-EVL-SAMPLE-v1") return {P::Evaluation, "Accuracy and assignment"};
  if (p.starts_with("evaluation.fail.") || p.starts_with("evaluation.lost.") || p.starts_with("evaluation.survival.") ||
      p == "models.MDL-EVL-LOST-v1") return {P::Evaluation, "Failure and coverage"};
  if (p.starts_with("evaluation.cap.") || p.starts_with("evaluation.cost.")) return {P::Evaluation, "Capacity and cost"};
  if (p.starts_with("evaluation.rt.") || p.starts_with("evaluation.stat.")) return {P::Evaluation, "Timing and statistics"};
  if (p.starts_with("oracle.") || p == "models.MDL-VV-HARNESS-v1") return {P::Evaluation, "Verification and oracle access"};
  if (p.starts_with("run.")) return {P::Run, p == "run.end_us" ? "Duration" : "Random inputs"};
  if (p == "logging.detail_runs_per_cell") return {P::Audit, "Campaign recording"};
  if (p.starts_with("logging.")) return {P::Recording, "Recording"};
  return {P::None, ""};
}
}  // namespace sim::gui::editor
