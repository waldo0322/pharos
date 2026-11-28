// SPDX-License-Identifier: MIT
// Placeholder screen for a screen whose unit is not in the build: title, screen ID, "not built yet", and a few live
// numbers of the view model, so that the snapshot contract is visible on screen.
#include <charconv>
#include <string>

#include "imgui.h"

#include "gui/app/panel.hpp"
#include "gui/model/display_text.hpp"

namespace sim::gui {

namespace {

std::string num(std::uint64_t v) { return std::to_string(v); }

std::string general4(double v) {
  char buf[32];
  const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, 4);
  return std::string(buf, r.ptr);
}

const RecordStore* store_of(ScreenId id, const ViewModel& vm) {
  if (vm.stores == nullptr) return nullptr;
  switch (id) {
    case ScreenId::PPI:
    case ScreenId::B_SCOPE:
    case ScreenId::C_SCOPE: return &(*vm.stores)[Ring::DWELL];
    case ScreenId::GANTT:
    case ScreenId::TARGET_DETAIL:
    case ScreenId::TRACKS: return &(*vm.stores)[Ring::LOOK];
    case ScreenId::EVENTS: return &(*vm.stores)[Ring::EVENT];
    case ScreenId::RESOURCES: return &(*vm.stores)[Ring::OCC];
    default: return nullptr;
  }
}

bool draws_truth(ScreenId id) {  // screens with analyst-view elements (13.3.2)
  return id == ScreenId::PPI || id == ScreenId::B_SCOPE || id == ScreenId::C_SCOPE || id == ScreenId::TRACKS ||
         id == ScreenId::EVENTS || id == ScreenId::TARGET_DETAIL || id == ScreenId::RESOURCES;
}

class PlaceholderPanel final : public Panel {
 public:
  explicit PlaceholderPanel(ScreenId id) : id_(id) {}

  void draw(PanelContext& ctx) override {
    const Strings& s = ctx.str;
    const ScreenInfo& info = screen_info(id_);
    ImGui::TextUnformatted(s.tr(info.title_key));
    ImGui::TextDisabled("%s", s.fmt("placeholder.screen_id", {{"id", info.token}}).c_str());
    ImGui::TextUnformatted(s.tr("placeholder.not_built"));
    ImGui::Separator();
    const ViewModel& vm = ctx.vm;
    if (vm.source != ViewSource::LIVE || vm.head == nullptr) {
      ImGui::TextDisabled("%s", s.tr("placeholder.no_run"));
      return;
    }
    const std::string t = txt_s(vm.t_disp_us < 0 ? 0 : vm.t_disp_us);
    ImGui::TextUnformatted(
        s.fmt("placeholder.snapshot", {{"seq", num(vm.seq)}, {"t", t}, {"state", to_token(vm.head->run_state)}}).c_str());
    const std::string beam = vm.beam != nullptr ? std::string(to_token(vm.beam->state)) : std::string("-");
    ImGui::TextUnformatted(s.fmt("placeholder.tables", {{"tracks", num(vm.tracks.size())},
                                                         {"ended", num(vm.ended.size())},
                                                         {"jobs", num(vm.unstarted.size())},
                                                         {"beam", beam}})
                               .c_str());
    if (id_ == ScreenId::PPI || id_ == ScreenId::B_SCOPE || id_ == ScreenId::C_SCOPE) {
      ImGui::TextUnformatted(s.fmt("placeholder.wedges", {{"n", num(vm.wedges.size())}}).c_str());
    }
    if (id_ == ScreenId::RESOURCES && vm.beam != nullptr) {
      ImGui::TextUnformatted(
          s.fmt("placeholder.occupancy", {{"bins", num(vm.occ_open.size())}, {"u", general4(vm.beam->u_nom)}}).c_str());
    }
    if (const RecordStore* st = store_of(id_, vm)) {
      ImGui::TextUnformatted(
          s.fmt("placeholder.stores", {{"rows", num(st->size())}, {"missed", num(st->missed())}}).c_str());
    }
    if (vm.truth_shown && draws_truth(id_) && !vm.truth.empty()) {
      ImGui::TextUnformatted(s.fmt("placeholder.truth", {{"targets", num(vm.truth.size())}}).c_str());
      ctx.truth_drawn = true;
    }
  }

 private:
  ScreenId id_;
};

}  // namespace

std::unique_ptr<Panel> make_placeholder_panel(ScreenId id) { return std::make_unique<PlaceholderPanel>(id); }

}  // namespace sim::gui
