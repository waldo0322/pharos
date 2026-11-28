// SPDX-License-Identifier: MIT
#include "gui/model/screen_id.hpp"

#include "gui/model/strings.hpp"

namespace sim::gui {

namespace {

using D = DockSlot;
using I = ScreenId;

constexpr std::array<ScreenInfo, kScreenCount> kScreens{{
    {I::SCENARIO, "SCENARIO", K("panel.scenario.title"), D::LEFT_TOP, true},
    {I::SETTINGS, "SETTINGS", K("panel.settings.title"), D::LEFT_TOP, true},
    {I::POLICY, "POLICY", K("panel.policy.title"), D::LEFT_TOP, true},
    {I::RUN_CONTROL, "RUN-CONTROL", K("panel.run_control.title"), D::LEFT_BOTTOM, true},
    {I::PPI, "PPI", K("panel.ppi.title"), D::CENTER, true},
    {I::B_SCOPE, "B-SCOPE", K("panel.b_scope.title"), D::CENTER, true},
    {I::C_SCOPE, "C-SCOPE", K("panel.c_scope.title"), D::CENTER, true},
    {I::GANTT, "GANTT", K("panel.gantt.title"), D::BOTTOM, true},
    {I::TRACKS, "TRACKS", K("panel.tracks.title"), D::RIGHT, true},
    {I::RESOURCES, "RESOURCES", K("panel.resources.title"), D::RIGHT, true},
    {I::EVENTS, "EVENTS", K("panel.events.title"), D::RIGHT, true},
    {I::TARGET_DETAIL, "TARGET-DETAIL", K("panel.target_detail.title"), D::FLOATING, false},
    {I::RESULTS, "RESULTS", K("panel.results.title"), D::FLOATING, false},
    {I::COMPARE, "COMPARE", K("panel.compare.title"), D::FLOATING, false},
    {I::MANIFEST, "MANIFEST", K("panel.manifest.title"), D::FLOATING, false},
    {I::MODEL_CARD, "MODEL-CARD", K("panel.model_card.title"), D::FLOATING, false},
    {I::CAMPAIGN, "CAMPAIGN", K("panel.campaign.title"), D::FLOATING, false},
}};

using S = GuiState;

}  // namespace

const std::array<ScreenInfo, kScreenCount>& screen_table() noexcept { return kScreens; }

const ScreenInfo& screen_info(ScreenId id) noexcept { return kScreens[static_cast<std::size_t>(id)]; }

std::optional<ScreenId> screen_from_token(std::string_view token) noexcept {
  for (const ScreenInfo& s : kScreens) {
    if (s.token == token) return s.id;
  }
  return std::nullopt;
}

std::string title_key_rule(std::string_view token) {
  std::string k = "panel.";
  for (char c : token) {
    if (c == '-') {
      k.push_back('_');
    } else if (c >= 'A' && c <= 'Z') {
      k.push_back(static_cast<char>(c - 'A' + 'a'));
    } else {
      k.push_back(c);
    }
  }
  k += ".title";
  return k;
}

bool visible_in(ScreenId id, GuiState s) noexcept {
  const bool display = run_display_state(s) || s == S::REPLAY || s == S::COMPARE;  // "Run states, REPLAY, COMPARE"
  switch (id) {
    case I::SCENARIO:
    case I::SETTINGS:
    case I::POLICY: return s != S::EMPTY;  // "All except EMPTY" (editing only in EDIT, READY)
    case I::RUN_CONTROL: return true;
    case I::PPI:
    case I::B_SCOPE:
    case I::C_SCOPE:
    case I::GANTT:
    case I::TRACKS:
    case I::RESOURCES:
    case I::TARGET_DETAIL: return display;
    case I::EVENTS: return display || can_edit_scenario(s);  // validation messages in EDIT and READY
    case I::RESULTS: return s == S::FINISHED || s == S::ABORTED || s == S::REPLAY;
    case I::COMPARE: return s == S::COMPARE;
    case I::MANIFEST:
    case I::MODEL_CARD: return s == S::FINISHED || s == S::ABORTED || s == S::REPLAY || s == S::COMPARE;
    case I::CAMPAIGN:
      return s == S::EMPTY || s == S::EDIT || s == S::READY || s == S::FINISHED || s == S::ABORTED;
  }
  return false;
}

}  // namespace sim::gui
