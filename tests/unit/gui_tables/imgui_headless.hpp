// SPDX-License-Identifier: MIT
// A Dear ImGui context without a window or renderer, for drawing a screen in a unit test: one full-size window per
// frame, mouse input by events, and a recording ShellActions. The default font of Dear ImGui is enough for layout.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <imgui.h>

#include "gui/app/panel.hpp"

namespace tt {

class RecordingActions final : public sim::gui::ShellActions {
 public:
  void raise(sim::gui::GuiEvent e, const sim::gui::UserEventArgs&) override { events.push_back(e); }
  void set_speed(std::int64_t s_pm) override { speed = s_pm; }
  void set_truth_shown(bool shown) override { truth = shown; }
  void set_selection(std::vector<sim::TrackId> tracks, std::vector<std::int64_t> targets) override {
    selections.push_back(tracks);
    selected_targets = std::move(targets);
  }
  void open_screen(sim::gui::ScreenId id) override { opened.push_back(id); }
  void copy_text(std::string exact) override { copies.push_back(std::move(exact)); }
  void seek_time(sim::Time t_us) override { seeks.push_back(t_us); }

  std::vector<sim::gui::GuiEvent> events;
  std::vector<sim::Time> seeks;
  std::int64_t speed = 0;
  bool truth = false;
  std::vector<std::vector<sim::TrackId>> selections;
  std::vector<std::int64_t> selected_targets;
  std::vector<sim::gui::ScreenId> opened;
  std::vector<std::string> copies;
};

class HeadlessImGui {
 public:
  explicit HeadlessImGui(float width = 1800.0f, float height = 700.0f) {
    ctx_ = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(width, height);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // the atlas builds on demand; no texture is uploaded
    io.Fonts->AddFontDefault();
  }
  ~HeadlessImGui() { ImGui::DestroyContext(ctx_); }
  HeadlessImGui(const HeadlessImGui&) = delete;
  HeadlessImGui& operator=(const HeadlessImGui&) = delete;

  // One frame: body runs inside a window that covers the display, as a docked screen would.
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
  void key_ctrl(bool down) { ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down); }

 private:
  ImGuiContext* ctx_ = nullptr;
};

}  // namespace tt
