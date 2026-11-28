// SPDX-License-Identifier: MIT
#pragma once

#include <array>

#include "gui/display/symbol_style.hpp"

namespace sim::gui {

// Used by the map, track table and history so that a mark and its record have the same status.
inline constexpr std::array kTrackStatusKeys{
    "panel.tracks.acquiring", "panel.tracks.confirming", "panel.tracks.confirmed",
    "panel.tracks.coasting", "panel.tracks.filter.ended"};

inline const char* track_status_key(display::TrackGlyph glyph) {
  return kTrackStatusKeys.at(static_cast<std::size_t>(glyph));
}

}  // namespace sim::gui
