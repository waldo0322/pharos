// SPDX-License-Identifier: MIT
// The seventeen screens of CH13 13.2.0: screen IDs (enumeration tokens, used verbatim in export file names), the
// string-table key of each title, the states in which a screen is visible, and its place in the default layout.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "gui/model/gui_fsm.hpp"

namespace sim::gui {

enum class ScreenId : std::uint8_t {
  SCENARIO, SETTINGS, POLICY, RUN_CONTROL, PPI, B_SCOPE, C_SCOPE, GANTT, TRACKS, RESOURCES, EVENTS,
  TARGET_DETAIL, RESULTS, COMPARE, MANIFEST, MODEL_CARD, CAMPAIGN
};
inline constexpr std::size_t kScreenCount = 17;

// Default dock layout of the 13.2.0 figure.
enum class DockSlot : std::uint8_t {
  LEFT_TOP,             // SCENARIO | SETTINGS | POLICY
  LEFT_BOTTOM,          // RUN-CONTROL
  CENTER,               // PPI | C-SCOPE | B-SCOPE
  RIGHT,                // TRACKS | EVENTS | RESOURCES
  BOTTOM,               // GANTT
  FLOATING              // TARGET-DETAIL, RESULTS, COMPARE, MANIFEST, MODEL-CARD, CAMPAIGN
};

struct ScreenInfo {
  ScreenId id;
  std::string_view token;      // screen ID, e.g. "B-SCOPE"
  std::string_view title_key;  // string-table key, e.g. "panel.b_scope.title"
  DockSlot slot;
  bool open_by_default;        // floating screens open on demand (selection, FINISHED, COMPARE, menu)
};

const std::array<ScreenInfo, kScreenCount>& screen_table() noexcept;
const ScreenInfo& screen_info(ScreenId id) noexcept;
std::optional<ScreenId> screen_from_token(std::string_view token) noexcept;

// 13.2.0: the key of a title is panel.<screen ID in lower case with - replaced by _>.title.
std::string title_key_rule(std::string_view token);

// The "Visible states" column of the 13.2.0 table.
bool visible_in(ScreenId id, GuiState s) noexcept;

}  // namespace sim::gui
