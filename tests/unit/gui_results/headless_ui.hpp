// SPDX-License-Identifier: MIT
// A Dear ImGui context without a window or renderer, for drawing the RESULTS, MANIFEST and MODEL-CARD screens in a unit
// test (one full-size window per frame, mouse by events), a recording ShellActions, and a view model of a finished run
// with a fixed run-folder source.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <cstring>

#include <imgui.h>
#include <imgui_internal.h>

#include "gui/app/panel.hpp"
#include "gui/panels/results/run_folder_source.hpp"

namespace grt {

class RecordingActions final : public sim::gui::ShellActions {
 public:
  void raise(sim::gui::GuiEvent e, const sim::gui::UserEventArgs& a) override {
    events.push_back(e);
    args.push_back(a);
  }
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId> t, std::vector<std::int64_t> g) override {
    tracks = std::move(t);
    targets = std::move(g);
    ++selections;
  }
  void open_screen(sim::gui::ScreenId id) override { opened.push_back(id); }
  void copy_text(std::string exact) override { copies.push_back(std::move(exact)); }

  std::vector<sim::gui::GuiEvent> events;
  std::vector<sim::gui::UserEventArgs> args;
  std::vector<sim::TrackId> tracks;
  std::vector<std::int64_t> targets;
  int selections = 0;
  std::vector<sim::gui::ScreenId> opened;
  std::vector<std::string> copies;
};

class HeadlessUi {
 public:
  explicit HeadlessUi(float width = 1600.0f, float height = 900.0f) {
    ctx_ = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(width, height);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;   // the atlas builds on demand; nothing is uploaded
    io.Fonts->AddFontDefault();
  }
  ~HeadlessUi() { ImGui::DestroyContext(ctx_); }
  HeadlessUi(const HeadlessUi&) = delete;
  HeadlessUi& operator=(const HeadlessUi&) = delete;

  void frame(const std::function<void()>& body) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("screen", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
    body();
    ImGui::End();
    ImGui::Render();
  }
  void mouse_at(float x, float y) { ImGui::GetIO().AddMousePosEvent(x, y); }
  void mouse_button(bool down) { ImGui::GetIO().AddMouseButtonEvent(0, down); }

 private:
  ImGuiContext* ctx_ = nullptr;
};

// Top-left corner of the child window whose name contains id (for example "##bands"), after a frame.
inline std::optional<ImVec2> child_window_pos(const char* id) {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  for (ImGuiWindow* w : g.Windows) {
    if (w->Active && (w->Flags & ImGuiWindowFlags_ChildWindow) != 0 && std::strstr(w->Name, id) != nullptr)
      return w->Pos;
  }
  return std::nullopt;
}

// A source that always gives the same folder and output root.
inline sim::gui::results::RunFolderSource fixed_source(std::string folder, std::string out_root) {
  return [folder = std::move(folder), out_root = std::move(out_root)](const sim::gui::PanelContext&) {
    return std::optional<sim::gui::results::RunFolderRef>(sim::gui::results::RunFolderRef{folder, out_root});
  };
}

}  // namespace grt
