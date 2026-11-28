// SPDX-License-Identifier: MIT
// The GANTT panel in a headless Dear ImGui context (no window, no renderer): every row mode in single-bar and
// aggregated display, the hover read-out and its exact copy (Ctrl+C), selection by click, the screen shortcuts, the
// "no run" state, and the strings of 13.2.7 in English.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "gui/display/ring_columns.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/model/shell_actions.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/gantt/gantt_panel.hpp"
#include "gui/panels/gantt/gantt_readout.hpp"
#include "gui/panels/gantt/gantt_frame.hpp"
#include "unit/gui_gantt/scene.hpp"

using namespace sim::gui;
using gantt_test::Scene;
using sim::Time;
using sim::TrackId;

namespace {

constexpr float kW = 1600.0f;
constexpr float kH = 900.0f;
constexpr Time kDisp = 2'000'000;

struct Recorder final : ShellActions {
  void raise(GuiEvent, const UserEventArgs&) override {}
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<TrackId> t, std::vector<std::int64_t>) override {
    tracks = std::move(t);
    ++selections;
  }
  void open_screen(ScreenId) override {}
  void copy_text(std::string s) override { copied = std::move(s); }
  std::vector<TrackId> tracks;
  int selections = 0;
  std::string copied;
};

struct ImGuiScope {
  ImGuiScope() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(kW, kH);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // glyphs on demand; nothing uploads them here
    io.Fonts->AddFontDefault();
    ImGui::StyleColorsDark();
  }
  ~ImGuiScope() { ImGui::DestroyContext(); }
  ImGuiScope(const ImGuiScope&) = delete;
  ImGuiScope& operator=(const ImGuiScope&) = delete;
};

// One frame with the panel in a full-size window; returns the vertex count and whether truth was drawn.
struct FrameOut {
  int vertices = 0;
  bool truth = false;
};
FrameOut frame(Panel& p, const ViewModel& vm, const Strings& str, Recorder& rec,
               bool toggle_queue = false, std::string* rendered = nullptr) {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(kW, kH));
  ImGui::Begin("Beam timeline###GANTT", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
  PanelContext ctx{vm, str, rec, ScreenId::GANTT, 1.0f, false};
  if (toggle_queue) {
    ImGui::PushID(&p);
    ImGui::ActivateItemByID(ImGui::GetID("###queue"));
    ImGui::PopID();
  }
  if (rendered) ImGui::LogToBuffer(0);
  p.draw(ctx);
  if (rendered) {
    *rendered = ImGui::GetCurrentContext()->LogBuffer.c_str();
    ImGui::LogFinish();
  }
  ImGui::End();
  ImGui::Render();
  return FrameOut{ImGui::GetDrawData()->TotalVtxCount, ctx.truth_drawn};
}

bool shortcut(Panel& p, PanelShortcut k, const ViewModel& vm, const Strings& str, Recorder& rec) {
  PanelContext ctx{vm, str, rec, ScreenId::GANTT, 1.0f, false};
  return p.on_shortcut(k, ctx);
}

std::vector<std::string> split(const std::string& s, char sep) {
  std::vector<std::string> out(1);
  for (const char c : s) {
    if (c == sep) {
      out.emplace_back();
    } else {
      out.back() += c;
    }
  }
  return out;
}

}  // namespace

TEST_CASE("Queue display limit is independent of received membership", "[gui_gantt]") {
  using gantt::queue_display_count;
  CHECK(queue_display_count(395, 16) == 16);
  CHECK(queue_display_count(12, 16) == 12);
  CHECK(queue_display_count(395, 0) == 0);
  CHECK(queue_display_count(0, 16) == 0);
}

TEST_CASE("The queue keeps plot controls in place and disables their shortcuts until closed", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene scene(1000, 100);
  gantt_test::make_demo_scene(scene, 3'000'000, kDisp);
  const auto vm = scene.view(kDisp);
  Strings strings;
  Recorder actions;
  auto panel = panels::make_gantt_panel();
  frame(*panel, vm, strings, actions, true);
  frame(*panel, vm, strings, actions);
  std::string shown;
  frame(*panel, vm, strings, actions, false, &shown);
  CHECK(shown.find("Display order") != shown.npos);
  CHECK(shown.find("Queued jobs (") != shown.npos);
  CHECK(shown.find("Reset view") != shown.npos);
  CHECK_FALSE(shortcut(*panel, PanelShortcut::FIT, vm, strings, actions));
  CHECK_FALSE(shortcut(*panel, PanelShortcut::FOLLOW, vm, strings, actions));
  frame(*panel, vm, strings, actions, true);
  frame(*panel, vm, strings, actions);
  frame(*panel, vm, strings, actions, false, &shown);
  CHECK(shown.find("Reset view") != shown.npos);
  CHECK(shown.find("Display order") == shown.npos);
  CHECK(shortcut(*panel, PanelShortcut::FIT, vm, strings, actions));
}

TEST_CASE("GANTT strings of 13.2.7 in English (the queue note is the spec sentence)", "[gui_gantt]") {
  Strings en{};
  CHECK(std::string(en.tr("panel.gantt.title")) == "Beam timeline");
  CHECK(std::string(en.tr("panel.gantt.queue_note")) == "Order is for display only, not the policy's execution order");
  CHECK(en.fmt("panel.gantt.lane.more", {{"n", "5"}}) == "+5");
  CHECK(en.fmt("panel.gantt.aggregated", {{"q", "10 ms"}}) == "Bars: beam time per 10 ms");
}

TEST_CASE("GANTT panel draws every row mode, single bars and aggregated, without truth", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene s(1000, 100);
  gantt_test::make_demo_scene(s, 3'000'000, kDisp);
  s.selection.tracks = {1, 2, 4};
  Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  const auto no_run_vertices = frame(*p, ViewModel{}, str, rec).vertices;
  for (const GanttRows rows : {GanttRows::KIND, GanttRows::BEAM, GanttRows::TRACK}) {
    for (const Time past : {Time{150'000}, Time{5'000'000}}) {
      s.gui.gantt_rows = rows;
      s.gui.gantt_window_past_us = past;
      s.gui.gantt_window_future_us = past;
      ++s.gui_epoch;  // an apply moment: the panel re-seeds its choices
      const ViewModel vm = s.view(kDisp);
      frame(*p, vm, str, rec);
      const FrameOut out = frame(*p, vm, str, rec);
      INFO("rows " << static_cast<int>(rows) << " window " << 2 * past);
      CHECK(out.vertices > no_run_vertices + 1000);
      CHECK_FALSE(out.truth);  // the beam timeline shows no truth element (13.3.2)
    }
  }
}

TEST_CASE("GANTT panel: hover read-out and exact copy, click selects the track, F and Home", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene s(1000, 100);
  gantt_test::make_demo_scene(s, 3'000'000, kDisp);
  s.gui.gantt_window_past_us = 150'000;
  s.gui.gantt_window_future_us = 150'000;
  Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  const ViewModel vm = s.view(kDisp);
  ImGuiIO& io = ImGui::GetIO();
  RunInspection inspection;
  dynamic_cast<RunObservation&>(*p).investigation = &inspection;
  auto pick = [&](ImVec2 point) {
    io.AddMousePosEvent(point.x, point.y);
    frame(*p, vm, str, rec);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true); frame(*p, vm, str, rec);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false); frame(*p, vm, str, rec);
  };
  std::optional<ImVec2> search, tracking;
  for (float y = 70; y < 270 && (!search || !tracking); y += 4) {
    for (float x = 150; x < kW-40 && (!search || !tracking); x += 19) {
      inspection.clear_selection();
      pick({x,y});
      if (!inspection.selected || !inspection.selected->job || inspection.selected->outcome != "Deadline met") continue;
      if (inspection.selected->track) tracking = ImVec2(x,y);
      else search = ImVec2(x,y);
    }
  }
  REQUIRE(tracking);
  pick(*tracking);
  REQUIRE(inspection.selected);
  REQUIRE(inspection.selected->job);
  const auto track = inspection.selected->track;
  CHECK(rec.tracks == std::vector<TrackId>{track});
  inspection.pinned = inspection.selected;
  REQUIRE(search);
  pick(*search);
  REQUIRE(inspection.selected);
  REQUIRE(inspection.selected->job);
  CHECK(inspection.selected->track == 0);
  CHECK(rec.tracks.empty());
  CHECK(inspection.pinned->track == track);
  REQUIRE(shortcut(*p, PanelShortcut::COPY, vm, str, rec));
  const auto lines = split(rec.copied,'\n');
  REQUIRE(lines.size() == 2);
  CHECK(split(lines[0],'\t') == std::vector<std::string>{"job_id","task_kind","track_id","release_req_us","release_us","deadline_us",
      "start_us","end_us","lateness_us","k","wf0","clamped","job_state","end_cause"});
  CHECK(split(lines[1],'\t').front() == std::to_string(*inspection.selected->job));
  const auto initial = inspection.selected->fields.front().value;
  io.AddKeyEvent(ImGuiKey_RightBracket, true);
  frame(*p, vm, str, rec);
  io.AddKeyEvent(ImGuiKey_RightBracket, false);
  if (inspection.selected->fields.front().value == initial) {
    io.AddKeyEvent(ImGuiKey_LeftBracket, true);
    frame(*p, vm, str, rec);
    io.AddKeyEvent(ImGuiKey_LeftBracket, false);
  }
  CHECK(inspection.selected->fields.front().value != initial);
  // The exact job remains selected after the pointer leaves the timeline.
  io.AddMousePosEvent(5.0f, kH - 5.0f);
  frame(*p, vm, str, rec);
  REQUIRE(shortcut(*p, PanelShortcut::COPY, vm, str, rec));
  CHECK(split(split(rec.copied,'\n').at(1),'\t').front() == std::to_string(*inspection.selected->job));
  CHECK(shortcut(*p, PanelShortcut::FOLLOW, vm, str, rec));
  CHECK(shortcut(*p, PanelShortcut::FIT, vm, str, rec));
  CHECK_FALSE(shortcut(*p, PanelShortcut::FILTER, vm, str, rec));
}

TEST_CASE("Picking an aggregate retains its bounds separately from the nearby job", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene scene(1000, 100);
  gantt_test::make_demo_scene(scene, 3'000'000, kDisp);
  scene.gui.gantt_window_past_us = 4'000'000;
  scene.gui.gantt_window_future_us = 4'000'000;
  auto panel = panels::make_gantt_panel();
  RunInspection inspection;
  dynamic_cast<RunObservation&>(*panel).investigation = &inspection;
  Recorder recorder;
  Strings strings;
  const auto vm = scene.view(kDisp);
  auto& io = ImGui::GetIO();
  frame(*panel, vm, strings, recorder);
  for (float y = 65; y < 395 && !inspection.nearby; y += 4) {
    for (float x = 190; x < kW - 50 && !inspection.nearby; x += 45) {
      io.AddMousePosEvent(x, y);
      frame(*panel, vm, strings, recorder);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      frame(*panel, vm, strings, recorder);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      frame(*panel, vm, strings, recorder);
    }
  }
  REQUIRE(inspection.nearby);
  REQUIRE(inspection.selected);
  REQUIRE(inspection.selected->interval);
  CHECK(inspection.selected->interval->second > inspection.selected->interval->first);
  CHECK(inspection.selected->title == "Interval totals");
  CHECK(inspection.nearby->title == "Job details");
  const auto [first, last] = *inspection.selected->interval;
  io.AddMousePosEvent(5.0f, kH - 5.0f);
  frame(*panel, vm, strings, recorder);
  REQUIRE(shortcut(*panel, PanelShortcut::COPY, vm, strings, recorder));
  CHECK(recorder.copied == "[" + std::to_string(first) + ", " + std::to_string(last) + ") µs");
}

TEST_CASE("GANTT panel without a run shows its notice and copies nothing", "[gui_gantt]") {
  ImGuiScope imgui;
  Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  const ViewModel vm;
  CHECK(frame(*p, vm, str, rec).vertices > 0);
  CHECK_FALSE(shortcut(*p, PanelShortcut::COPY, vm, str, rec));
}

TEST_CASE("Timeline deadline outcomes distinguish equality, expiry and cancellation", "[gui_gantt]") {
  sim::gui::gantt::LookRec look;
  look.start = 100;
  look.end = look.deadline = 200;
  CHECK(sim::gui::gantt::deadline_outcome(look) == "panel.gantt.met");
  ++look.end;
  CHECK(sim::gui::gantt::deadline_outcome(look) == "panel.gantt.missed");
  look.state = sim::gui::JobStateCode::CANCELLED;
  look.t_term = 199;
  CHECK(sim::gui::gantt::deadline_outcome(look) == "panel.gantt.unresolved");
  look.state = sim::gui::JobStateCode::DISCARDED;
  look.t_term = 201;
  CHECK(sim::gui::gantt::deadline_outcome(look) == "panel.gantt.missed");
}

TEST_CASE("Radar viewpoint keeps ordinary pinned evidence and clears analyst-only clipboard and history", "[gui_gantt]") {
  RunInspection inspection;
  InspectedRecord track;
  track.title = "Track details";
  track.track = 10;
  track.fields = {{"Track ID", "10", ""}, {"Target ID", "3", "", {}, true}};
  track.observation_fields_begin = track.fields.size();
  inspection.select(track);
  inspection.pinned = track;
  inspection.copy_analyst = true;
  inspection.detail_copy = "3";
  inspection.history_selection = Selection{};
  inspection.history_selection->targets.push_back(3);
  inspection.restrict_viewpoint();
  REQUIRE(inspection.selected);
  REQUIRE(inspection.pinned);
  CHECK(inspection.selected->fields.size() == 1);
  CHECK(inspection.pinned->observation_fields_begin == 1);
  CHECK(inspection.pinned->fields.front().value == "10");
  CHECK_FALSE(inspection.detail_copy);
  CHECK_FALSE(inspection.history_selection);
  inspection.clear_selection();
  CHECK_FALSE(inspection.selected);
  CHECK(inspection.pinned->track == 10);
}

TEST_CASE("Every recorded observation column has a readable label and explanation", "[gui_gantt][labels]") {
  for (std::size_t index = 0; index < kRingCount; ++index) {
    for (const auto& column : display::ring_columns(static_cast<Ring>(index))) {
      CAPTURE(index, column.name);
      const auto caption = record_label(column.name);
      CHECK_FALSE(caption.label.empty());
      CHECK(caption.label.find('_') == std::string_view::npos);
      CHECK_FALSE(caption.description.empty());
    }
  }
}
