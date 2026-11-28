// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <array>
#include <string>
#include <string_view>

namespace sim::gui::editor_panels {
// The standalone editor has no logging service. The schema inventory test checks this presentation
// table against every shipped CSV schema. File descriptions come directly from the run-folder guide.
struct RecordingFile { std::string_view filename; int minimum_level; };
inline constexpr RecordingFile recording_csvs[] = {
    {"summary.csv",0}, {"quant.csv",0}, {"targets.csv",0},
    {"tracks.csv",1}, {"events.csv",1}, {"eval_events.csv",1},
    {"looks.csv",2}, {"truth.csv",2}, {"grid_err.csv",2}, {"gospa.csv",2},
    {"detections.csv",3}, {"dwells.csv",3}, {"updates.csv",3},
};

inline std::string recording_description(std::string_view level) {
  if (level == "L0") return "L0 · scores and target outcomes, no replay";
  if (level == "L1") return "L1 · results, tracks and events; no replay";
  if (level == "L2") return "L2 · adds looks and target positions; replay possible";
  if (level == "L3") return "L3 · adds dwells, detections and track updates; replay possible";
  return "Unavailable";
}

constexpr bool recorded_csv(std::string_view name,int level,bool gospa_enabled) {
  for (const auto& file : recording_csvs) if (file.filename == name)
    return level >= file.minimum_level && (name != "gospa.csv" || gospa_enabled);
  return false;
}
}  // namespace sim::gui::editor_panels
