// SPDX-License-Identifier: MIT
// The GANTT panel in a headless Dear ImGui context (no window, no renderer): every row mode in single-bar and
// aggregated display, the hover read-out and its exact copy (Ctrl+C), selection by click, the screen shortcuts, the
// "no run" state, and the strings of 13.2.7 in English.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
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
#include "gui/replay/open_checks.hpp"
#include "unit/gui_gantt/scene.hpp"

using namespace sim::gui;
using gantt_test::Scene;

TEST_CASE("The selection of one run does not pass to another run or recording", "[gui_gantt][inspection]") {
  RunInspection pane;
  pane.source = "D:/runs/a";
  pane.epoch = 3;
  // A live run: the same place and the same run.
  CHECK_FALSE(pane.outdated("D:/runs/a", "", 3, true));
  CHECK(pane.outdated("D:/runs/a", "", 4, true));
  CHECK(pane.outdated("D:/runs/b", "", 3, true));
  // A recording has no number of a live run. Its hash is unknown while it loads, and the first one is taken as it is.
  CHECK_FALSE(pane.outdated("D:/runs/a", "", 9, false));
  replay::RunFolder first;
  first.result_hash = "63";
  first.manifest_hash = "1f";
  CHECK_FALSE(pane.outdated("D:/runs/a", RunInspection::recording_id(first), 9, false));
  pane.recording = RunInspection::recording_id(first);
  CHECK(pane.recording == first.manifest_hash);
  CHECK_FALSE(pane.outdated("D:/runs/a", "", 9, false));
  CHECK_FALSE(pane.outdated("D:/runs/a", RunInspection::recording_id(first), 9, false));
  // The same result at L3 replaces the L2 recording in this folder.
  replay::RunFolder replacement = first;
  replacement.level = sim::log::LogLevel::L3;
  replacement.manifest_hash = "2e";
  CHECK(pane.outdated("D:/runs/a", RunInspection::recording_id(replacement), 9, false));
}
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

TEST_CASE("GANTT strings of 13.2.7 in English", "[gui_gantt]") {
  Strings en{};
  CHECK(std::string(en.tr("panel.gantt.title")) == "Beam timeline");
  CHECK(en.fmt("panel.gantt.lane.queue", {{"n", "5"}}) == "Queued jobs (5)");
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
      "start_us","end_us","lateness_us","k","dwell_us","wf0","clamped","job_state","end_cause"});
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

TEST_CASE("The timeline says that the policy canceled a job", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene s(1000, 100);
  gantt_test::LookSpec job;
  job.job = 1;
  job.kind = JobKindCode::TRACK;
  job.track = 1;
  job.state = JobStateCode::CANCELLED;
  job.release = kDisp - 120'000;
  job.deadline = kDisp + 60'000;
  job.t_term = kDisp - 70'000;
  job.end_cause = "PLUGIN";
  s.look(job);
  s.gui.gantt_window_past_us = 150'000;
  s.gui.gantt_window_future_us = 150'000;
  const Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  const ViewModel vm = s.view(kDisp);
  RunInspection inspection;
  dynamic_cast<RunObservation&>(*p).investigation = &inspection;
  ImGuiIO& io = ImGui::GetIO();
  frame(*p, vm, str, rec);
  std::string shown;
  // The only job of the run: move the mouse over the plot until its tooltip appears.
  for (float y = 65; y < 395 && shown.find("Recorded look") == shown.npos; y += 6) {
    for (float x = 150; x < kW - 40 && shown.find("Recorded look") == shown.npos; x += 6) {
      io.AddMousePosEvent(x, y);
      frame(*p, vm, str, rec, false, &shown);
    }
  }
  INFO(shown);
  REQUIRE(shown.find("Recorded look") != shown.npos);
  CHECK(shown.find("Canceled by the policy") != shown.npos);
  CHECK(shown.find(variant_text("PLUGIN").name) == shown.npos);
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, true); frame(*p, vm, str, rec);
  io.AddMouseButtonEvent(ImGuiMouseButton_Left, false); frame(*p, vm, str, rec);
  REQUIRE(inspection.selected);
  const auto& fields = inspection.selected->fields;
  const auto cause = std::find_if(fields.begin(), fields.end(), [](const InspectionField& f) { return f.name == "end_cause"; });
  REQUIRE(cause != fields.end());
  CHECK(cause->value == "PLUGIN");
  CHECK(inspected_value(cause->name, cause->value, cause->unit) == "Canceled by the policy");
}

TEST_CASE("Recorded outcomes and the names of a policy in the details of a record", "[gui_gantt][labels]") {
  CHECK(inspected_value("end_cause", "PLUGIN", "") == "Canceled by the policy");
  CHECK(inspected_value("reason", "SHED", "") == "Dropped by the policy");
  CHECK(track_end_reason("REJECT") == "Refused by the policy");
  CHECK(track_end_reason("SHED") == "Dropped by the policy");
  CHECK(track_end_reason("EXISTENCE") == "Deleted by the tracker");
  CHECK(track_end_reason("") == "Unavailable");
  CHECK(inspected_value("tag", "VKB-REVISIT", "") == "VKB-REVISIT");
  CHECK(inspected_value("tag", "LOOK", "") == "LOOK");
}

TEST_CASE("The dwell edges of the running look stand at the starts and ends of its own dwells", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene s(1000, 100);
  gantt_test::make_demo_scene(s, 3'000'000, kDisp);
  s.gui.gantt_window_past_us = 10'000;
  s.gui.gantt_window_future_us = 10'000;
  const Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  struct Vertex {
    float x, y;
    ImU32 color;
    bool operator==(const Vertex&) const = default;
  };
  s.beam.running.dwells.clear();   // as in a replay without dwell rows
  const auto drawn = [&](Time first_dwell_us) {
    s.beam.running.first_dwell_us = first_dwell_us;
    for (int i = 0; i < 3; ++i) frame(*p, s.view(kDisp), str, rec);
    std::vector<Vertex> out;   // in drawing order
    for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists)
      for (const ImDrawVert& v : list->VtxBuffer) out.push_back({v.pos.x, v.pos.y, v.col});
    return out;
  };
  JobRow& job = s.beam.running.job;
  // Two dwells of 1000, 1500 and 2000 us after a beam switch of 100 us. The first one has ended, the second one began
  // 300 us before the display time: one edge at each start, and the end of the first is the start of the second.
  for (const Time length : {1000, 1500, 2000}) {
    CAPTURE(length);
    job.start_us = kDisp - 400 - length;
    job.exec_us = 100 + 2 * length;
    s.beam.busy_until_us = job.start_us + job.exec_us;
    const auto without = drawn(kNoTimeUs);
    const auto with = drawn(job.start_us + 100);
    REQUIRE(with.size() > without.size());
    std::size_t first = 0;
    while (first < without.size() && with[first] == without[first]) ++first;
    std::set<int> columns;   // an edge is less than 3 pixels wide, the dwells are more than 50 pixels long
    for (std::size_t i = first; i < first + (with.size() - without.size()); ++i)
      columns.insert(static_cast<int>(with[i].x / 8.0f));
    int edges = 0;
    for (const int c : columns) edges += columns.contains(c - 1) ? 0 : 1;
    CHECK(edges == 2);
  }
}

TEST_CASE("Selecting a waiting job gives the reservation that holds at the display time", "[gui_gantt]") {
  // A recording at 1.2 s. Job 5 waits for 1.6 s with two dwells of 1.5 ms. Its row holds what an update at 1.3 s
  // changes: the release 1.5028 s, at which its look begins, and dwells of 2 ms.
  ImGuiScope imgui;
  Scene s(1000, 100);
  s.look({.job = 5, .kind = JobKindCode::TRACK, .track = 1, .t_req = 1'000'000, .release = 1'502'800,
          .deadline = 2'000'000, .start = 1'502'800, .end = 1'506'900, .k = 2, .dwell = 2'000});
  JobRow waiting;
  waiting.id = 5;
  waiting.kind = JobKindCode::TRACK;
  waiting.track = 1;
  waiting.state = JobStateCode::PENDING;
  waiting.release_req_us = waiting.release_us = 1'600'000;
  waiting.deadline_us = 2'000'000;
  waiting.k = 2;
  waiting.exec_us = 3'100;
  s.unstarted = {waiting};
  s.selection.tracks = {1};
  s.gui.gantt_rows = GanttRows::TRACK;
  s.gui.gantt_window_past_us = 200'000;
  s.gui.gantt_window_future_us = 900'000;
  const Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  RunInspection inspection;
  dynamic_cast<RunObservation&>(*p).investigation = &inspection;
  const ViewModel vm = s.view(1'200'000);
  frame(*p, vm, str, rec);
  frame(*p, vm, str, rec);
  const auto field = [&](std::string_view name) {
    for (const auto& f : inspection.selected->fields) if (f.name == name) return f.value;
    return std::string("missing");
  };
  ImGuiIO& io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiKey_RightBracket, true);
  frame(*p, vm, str, rec);
  io.AddKeyEvent(ImGuiKey_RightBracket, false);
  frame(*p, vm, str, rec);
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->job == sim::JobId{5});
  CHECK(field("release_us") == "1600000");
  CHECK(field("dwell_us") == "1500");
  // Every place to the right of the future look that selects the job by its release-deadline bar gives the same
  // reservation.
  int bars = 0;
  for (float y = 60; y < kH; y += 3) {
    for (const float x : {950.0f, 1050.0f, 1150.0f, 1250.0f}) {
      inspection.clear_selection();
      io.AddMousePosEvent(x, y);
      frame(*p, vm, str, rec);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      frame(*p, vm, str, rec);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      frame(*p, vm, str, rec);
      if (!inspection.selected || !inspection.selected->job) continue;
      INFO("x " << x << " y " << y);
      ++bars;
      CHECK(inspection.selected->job == sim::JobId{5});
      CHECK(field("release_us") == "1600000");
      CHECK(field("dwell_us") == "1500");
    }
  }
  CHECK(bars > 0);
}

TEST_CASE("A job is what it was at the display time, however it is selected", "[gui_gantt]") {
  // A recording at 1.5 s with 61 waiting jobs. Job 100 is the last of them by release: an update at 1.501 s will move
  // its release from 1.6 s to 1.5028 s and its dwells from 1.5 ms to 2 ms, and its look runs at once. The queue lane
  // draws 16 rows, so that only this later look names the job. Job 101 is requested at 1.505 s.
  ImGuiScope imgui;
  Scene s(1000, 100);
  constexpr Time now = 1'500'000;
  s.look({.job = 99, .kind = JobKindCode::TRACK, .track = 1, .t_req = 900'000, .release = 1'498'000,
          .deadline = 2'000'000, .start = 1'498'000, .end = 1'499'100});
  s.look({.job = 100, .kind = JobKindCode::TRACK, .track = 1, .t_req = 1'000'000, .release = 1'502'800,
          .deadline = 2'000'000, .start = 1'502'800, .end = 1'506'900, .k = 2, .dwell = 2'000});
  s.look({.job = 101, .kind = JobKindCode::TRACK, .track = 1, .t_req = 1'505'000, .release = 1'507'000,
          .deadline = 2'000'000, .start = 1'507'000, .end = 1'511'100, .k = 4});
  const auto waits = [&s](sim::JobId id, JobKindCode kind, TrackId track, Time release, std::int8_t k, Time exec) {
    JobRow job;
    job.id = id;
    job.kind = kind;
    job.track = track;
    job.state = JobStateCode::PENDING;
    job.release_req_us = job.release_us = release;
    job.deadline_us = 2'000'000;
    job.k = k;
    job.exec_us = exec;
    s.unstarted.push_back(job);
  };
  waits(100, JobKindCode::TRACK, 1, 1'600'000, 2, 3'100);
  for (sim::JobId id = 110; id < 170; ++id)
    waits(id, JobKindCode::SEARCH, 0, 1'520'000 + 1'000 * static_cast<Time>(id - 110), 1, 1'100);
  s.selection.tracks = {1};
  const Strings str{};
  Recorder rec;
  RunInspection inspection;
  ImGuiIO& io = ImGui::GetIO();
  const auto value = [](const InspectedRecord& record, std::string_view name) {
    for (const auto& f : record.fields) if (f.name == name) return f.value;
    return std::string("missing");
  };
  const auto check_waiting = [&](const InspectedRecord& record) {
    CHECK(record.outcome == "Not released yet");
    CHECK(value(record, "job_state") == "PENDING");
    CHECK(value(record, "release_us") == "1600000");
    CHECK(value(record, "dwell_us") == "1500");
    CHECK(value(record, "end_us").empty());
  };
  const auto seed = [&](GanttRows rows, Time past, Time future) {
    s.gui.gantt_rows = rows;
    s.gui.gantt_window_past_us = past;
    s.gui.gantt_window_future_us = future;
    ++s.gui_epoch;
  };

  // The keys, in every layout, with single bars and with sums.
  for (const GanttRows rows : {GanttRows::KIND, GanttRows::BEAM, GanttRows::TRACK}) {
    for (const Time window : {Time{12'000}, Time{600'000}}) {
      INFO("rows " << static_cast<int>(rows) << " window " << window);
      seed(rows, window, window);
      std::unique_ptr<Panel> p = panels::make_gantt_panel();
      dynamic_cast<RunObservation&>(*p).investigation = &inspection;
      InspectedRecord finished;
      finished.title = "Job details";
      finished.job = 99;
      inspection.select(finished);
      const ViewModel vm = s.view(now);
      frame(*p, vm, str, rec);
      frame(*p, vm, str, rec);
      const auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame(*p, vm, str, rec);
        io.AddKeyEvent(key, false);
        frame(*p, vm, str, rec);
      };
      press(ImGuiKey_RightBracket);
      REQUIRE(inspection.selected);
      CHECK(inspection.selected->job == sim::JobId{100});
      check_waiting(*inspection.selected);
      // Job 101 does not exist yet at 1.5 s.
      press(ImGuiKey_RightBracket);
      REQUIRE(inspection.selected);
      CHECK(inspection.selected->job == sim::JobId{110});
      CHECK(inspection.selected->outcome == "Not released yet");
      press(ImGuiKey_LeftBracket);
      press(ImGuiKey_LeftBracket);
      REQUIRE(inspection.selected);
      CHECK(inspection.selected->job == sim::JobId{99});
      CHECK(inspection.selected->outcome == "Deadline met");
    }
  }

  // The pointer. A click on the later look itself gives what the recording holds of it.
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  dynamic_cast<RunObservation&>(*p).investigation = &inspection;
  const auto click = [&](const ViewModel& vm, float x, float y) {
    inspection.clear_selection();
    inspection.nearby.reset();
    io.AddMousePosEvent(x, y);
    frame(*p, vm, str, rec);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame(*p, vm, str, rec);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame(*p, vm, str, rec);
  };
  seed(GanttRows::KIND, 12'000, 12'000);
  ViewModel vm = s.view(now);
  vm.source = ViewSource::REPLAY;
  vm.state = GuiState::REPLAY;
  frame(*p, vm, str, rec);
  std::optional<float> lane;
  for (float y = 60; y < 400 && !lane; y += 4) {
    for (float x = 700; x < kW - 40 && !lane; x += 30) {
      click(vm, x, y);
      if (inspection.selected && inspection.selected->job == sim::JobId{100}) lane = y;
    }
  }
  REQUIRE(lane);
  CHECK(inspection.selected->outcome == "Deadline met");
  CHECK(value(*inspection.selected, "start_us") == "1502800");
  for (float x = 700; x < kW - 40; x += 30) {
    click(vm, x, *lane);
    if (inspection.selected && inspection.selected->job == sim::JobId{101}) break;
  }
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->job == sim::JobId{101});
  CHECK(value(*inspection.selected, "start_us") == "1507000");
  // A sum offers the nearest job only if it has already been requested.
  seed(GanttRows::KIND, 600'000, 600'000);
  vm.gui_epoch = s.gui_epoch;
  frame(*p, vm, str, rec);
  int offered = 0;
  bool over_future = false;
  for (float x = 700; x < kW - 40; x += 2) {
    click(vm, x, *lane);
    if (inspection.selected && inspection.selected->interval) {
      const auto [a, b] = *inspection.selected->interval;
      if (a >= 1'507'100 && b <= 1'511'100) {  // entirely within job 101, after its beam switch
        over_future = true;
        CHECK(inspection.selected->title == "Interval totals");
        CHECK_FALSE(inspection.nearby);
        const auto& fields = inspection.selected->fields;
        const auto track = std::find_if(fields.begin(), fields.end(), [](const auto& f) { return f.name == "TRACK"; });
        REQUIRE(track != fields.end());
        CHECK(track->exact == std::to_string(b - a));
        std::string shown;
        frame(*p, vm, str, rec, false, &shown);
        CHECK(shown.find(time_readout(a)) != shown.npos);
        CHECK(shown.find("Recorded look") == shown.npos);
        CHECK(shown.find("Deadline met") == shown.npos);
      }
    }
    if (!inspection.nearby || inspection.nearby->job != sim::JobId{100}) continue;
    ++offered;
    REQUIRE(inspection.selected);
    CHECK(inspection.selected->title == "Interval totals");
    check_waiting(*inspection.nearby);
  }
  CHECK(offered > 0);
  CHECK(over_future);
}

TEST_CASE("The queue says when a recording does not hold the waiting jobs", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene s(1000, 100);
  s.look({.job = 1, .release = 1'000, .deadline = 90'000, .start = 1'000, .end = 2'100});
  s.rs.t_end_us = 1'000'000;
  s.rs.log_level = "L2";
  const Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  ViewModel vm = s.view(1'000'000);
  vm.source = ViewSource::REPLAY;
  const std::string sentence =
      "Jobs that still waited when the run stopped are not recorded at Recording level L2 and are missing here.";
  std::string shown;
  // A finished run without a waiting job: a zero that is recorded.
  frame(*p, vm, str, rec, true);
  frame(*p, vm, str, rec);
  frame(*p, vm, str, rec, false, &shown);
  CHECK(shown.find("Jobs waiting at end (0)") != shown.npos);
  CHECK(shown.find("None") != shown.npos);
  CHECK(shown.find(sentence) == shown.npos);
  // The run was stopped: the same empty list means that the jobs are not recorded.
  vm.waiting_recorded = false;
  frame(*p, vm, str, rec);
  frame(*p, vm, str, rec, false, &shown);
  CHECK(shown.find("Jobs waiting at end (not recorded)") != shown.npos);
  CHECK(shown.find("None") == shown.npos);
  // The text is wrapped, so it is compared without its line breaks.
  std::string joined;
  for (const char c : shown) if (c != '\n' && c != '\r') joined += c;
  std::string plain, expected;
  for (const char c : joined) if (c != ' ') plain += c;
  for (const char c : sentence) if (c != ' ') expected += c;
  CHECK(plain.find(expected) != plain.npos);
  // Before the end, the jobs that left the queue before the stop are still recorded while they wait.
  JobRow waiting;
  waiting.id = 7;
  waiting.release_us = 500'000;
  waiting.deadline_us = 900'000;
  s.unstarted = {waiting};
  vm = s.view(400'000);
  vm.source = ViewSource::REPLAY;
  vm.waiting_recorded = false;
  frame(*p, vm, str, rec);
  frame(*p, vm, str, rec, false, &shown);
  CHECK(shown.find("Queued jobs (1 recorded)") != shown.npos);
}

TEST_CASE("The queue of a run that ended after its last snapshot names the time of its number", "[gui_gantt]") {
  // An error of the policy ended the run. The window holds the snapshot of 1.471 s, not one of the end.
  ImGuiScope imgui;
  Scene s(1000, 100);
  JobRow waiting;
  waiting.id = 5;
  waiting.kind = JobKindCode::TRACK;
  waiting.track = 1;
  waiting.state = JobStateCode::PENDING;
  waiting.release_req_us = waiting.release_us = 1'600'000;
  waiting.deadline_us = 2'000'000;
  waiting.k = 2;
  waiting.exec_us = 3'100;
  s.unstarted = {waiting};
  s.selection.tracks = {1};
  s.gui.gantt_rows = GanttRows::TRACK;
  s.gui.gantt_window_past_us = 200'000;
  s.gui.gantt_window_future_us = 900'000;
  SnapshotHeader head;
  head.t_us = 1'471'100;
  const Strings str{};
  Recorder rec;
  struct Shown {
    std::string queue, note;
  };
  const auto shown = [&](GuiState state, Boundary boundary) {
    std::unique_ptr<Panel> p = panels::make_gantt_panel();
    RunInspection inspection;
    dynamic_cast<RunObservation&>(*p).investigation = &inspection;
    head.boundary = boundary;
    ViewModel vm = s.view(head.t_us);
    vm.head = &head;
    vm.state = state;
    frame(*p, vm, str, rec);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_RightBracket, true);
    frame(*p, vm, str, rec);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_RightBracket, false);
    REQUIRE(inspection.selected);
    CHECK(inspection.selected->job == sim::JobId{5});
    CHECK(inspection.selected->outcome == "Not released yet");
    Shown out{{}, inspection.selected->note};
    frame(*p, vm, str, rec, true);   // opens the queue
    frame(*p, vm, str, rec, false, &out.queue);
    return out;
  };
  const Shown failed = shown(GuiState::ABORTED, Boundary::INSTANT);
  CHECK(failed.queue.find("Jobs waiting at 1.471 s, the last update before the run ended (1)") != std::string::npos);
  CHECK(failed.queue.find("Jobs waiting at end") == std::string::npos);
  CHECK(failed.note == "This job is shown as it was at 1.471 s, the last update before the run ended.");
  for (const GuiState state : {GuiState::ABORTED, GuiState::FINISHED}) {
    const Shown ended = shown(state, Boundary::END);
    CHECK(ended.queue.find("Jobs waiting at end (1)") != std::string::npos);
    CHECK(ended.queue.find("last update") == std::string::npos);
    CHECK(ended.note.empty());
  }
  const Shown running = shown(GuiState::PAUSED, Boundary::INSTANT);
  CHECK(running.queue.find("Queued jobs (1)") != std::string::npos);
  CHECK(running.note.empty());
}

TEST_CASE("The totals of an interval say why they lack the idle time of a stopped run", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene s(1000, 100);
  for (sim::JobId id = 1; id <= 40; ++id) {
    const Time start = 10'000 * static_cast<Time>(id);
    s.look({.job = id, .kind = JobKindCode::TRACK, .track = 1, .release = start, .deadline = start + 100'000,
            .start = start, .end = start + 2'100, .k = 2});
  }
  s.rs.t_end_us = 1'000'000;
  s.rs.log_level = "L2";
  s.gui.gantt_window_past_us = 4'000'000;
  s.gui.gantt_window_future_us = 4'000'000;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  RunInspection inspection;
  dynamic_cast<RunObservation&>(*p).investigation = &inspection;
  const Strings str{};
  Recorder rec;
  // The run stopped after the last recorded look, which ends at 0.4021 s.
  ViewModel vm = s.view(402'100);
  vm.source = ViewSource::REPLAY;
  vm.state = GuiState::REPLAY;
  vm.waiting_recorded = false;
  ImGuiIO& io = ImGui::GetIO();
  frame(*p, vm, str, rec);
  int known = 0, unknown = 0;
  for (float x = 100; x < kW - 40; x += 2) {
    inspection.clear_selection();
    io.AddMousePosEvent(x, 120);
    frame(*p, vm, str, rec);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame(*p, vm, str, rec);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame(*p, vm, str, rec);
    if (!inspection.selected || inspection.selected->title != "Interval totals") continue;
    const auto& record = *inspection.selected;
    const auto idle = std::find_if(record.fields.begin(), record.fields.end(),
                                   [](const InspectionField& f) { return f.name == "Idle"; });
    REQUIRE(idle != record.fields.end());
    if (record.interval->first < 0) continue;
    if (record.interval->second <= 402'100) {
      ++known;
      CHECK(idle->missing_hint.empty());
    } else {
      ++unknown;
      CHECK(idle->missing_hint == "The last look before the run stopped can be missing here, so idle time is known only "
                                  "up to the last recorded look.");
    }
  }
  CHECK(known > 0);
  CHECK(unknown > 0);
}

TEST_CASE("The details of a waiting job mark the values that a later revision can have set", "[gui_gantt]") {
  // A recording holds the final number of dwells of a job, and below L3 also only its final reservation.
  ImGuiScope imgui;
  Scene s(1000, 100);
  JobRow waiting;
  waiting.id = 5;
  waiting.kind = JobKindCode::TRACK;
  waiting.track = 1;
  waiting.state = JobStateCode::PENDING;
  waiting.release_req_us = waiting.release_us = 1'600'000;
  waiting.deadline_us = 2'000'000;
  waiting.k = 3;
  waiting.exec_us = 4'600;
  s.selection.tracks = {1};
  s.gui.gantt_rows = GanttRows::TRACK;
  s.gui.gantt_window_past_us = 200'000;
  s.gui.gantt_window_future_us = 900'000;
  const Strings str{};
  Recorder rec;
  struct Shown {
    std::string count, exact, tip, note, copied;
  };
  const auto shown = [&](std::string_view level, bool final) {
    s.rs.log_level = level;
    waiting.k_final = final;
    s.unstarted = {waiting};
    std::unique_ptr<Panel> p = panels::make_gantt_panel();
    RunInspection inspection;
    dynamic_cast<RunObservation&>(*p).investigation = &inspection;
    ViewModel vm = s.view(1'200'000);
    vm.source = ViewSource::REPLAY;
    vm.state = GuiState::REPLAY;
    frame(*p, vm, str, rec);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_RightBracket, true);
    frame(*p, vm, str, rec);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_RightBracket, false);
    REQUIRE(inspection.selected);
    Shown out;
    out.note = inspection.selected->note;
    for (const auto& f : inspection.selected->fields) {
      if (f.name != "k") continue;
      out.count = f.value;
      out.exact = f.exact.value_or(f.value);
      out.tip = f.explanation;
    }
    // The queue row of the job selects the same details.
    frame(*p, vm, str, rec, true);
    std::optional<InspectedRecord> clicked;
    ImGuiIO& io = ImGui::GetIO();
    for (float y = 40; y < kH - 20 && !clicked; y += 6) {
      inspection.clear_selection();
      io.AddMousePosEvent(200, y);
      frame(*p, vm, str, rec);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      frame(*p, vm, str, rec);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      frame(*p, vm, str, rec);
      if (inspection.selected && inspection.selected->job == sim::JobId{5}) clicked = inspection.selected;
    }
    REQUIRE(clicked);
    CHECK(clicked->note == out.note);
    for (const auto& f : clicked->fields) if (f.name == "k") CHECK(f.value == out.count);
    return out;
  };
  const std::string tip = "The recording keeps only the final number of dwells, which a later revision of this job can "
                          "have set.";
  const Shown l2 = shown("L2", true);
  CHECK(l2.count == "3 (final)");
  CHECK(l2.exact == "3");
  CHECK(l2.tip == tip);
  CHECK(l2.note == "Release, deadline and dwell length are the final ones, because only Recording level L3 records "
                   "their revisions.");
  const Shown l3 = shown("L3", true);
  CHECK(l3.count == "3 (final)");
  CHECK(l3.exact == "3");
  CHECK(l3.tip == tip);
  CHECK(l3.note.empty());
  for (const std::string_view level : {"L2", "L3"}) {
    const Shown plain = shown(level, false);
    CHECK(plain.count == "3");
    CHECK(plain.tip.empty());
    CHECK(plain.note.empty());
  }
}

TEST_CASE("The details of a job of a stopped run say that its number of dwells is not recorded", "[gui_gantt]") {
  ImGuiScope imgui;
  Scene s(1000, 100);
  JobRow waiting;
  waiting.id = 5;
  waiting.kind = JobKindCode::TRACK;
  waiting.track = 1;
  waiting.state = JobStateCode::PENDING;
  waiting.release_req_us = waiting.release_us = 1'600'000;
  waiting.deadline_us = 2'000'000;
  waiting.k = 0;
  waiting.dwell_us = 1'500;
  s.unstarted = {waiting};
  s.selection.tracks = {1};
  s.gui.gantt_rows = GanttRows::TRACK;
  s.gui.gantt_window_past_us = 200'000;
  s.gui.gantt_window_future_us = 900'000;
  const Strings str{};
  Recorder rec;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  RunInspection inspection;
  dynamic_cast<RunObservation&>(*p).investigation = &inspection;
  const ViewModel vm = s.view(1'200'000);
  frame(*p, vm, str, rec);
  frame(*p, vm, str, rec);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_RightBracket, true);
  frame(*p, vm, str, rec);
  REQUIRE(inspection.selected);
  bool found = false;
  for (const auto& f : inspection.selected->fields) {
    if (f.name == "dwell_us") CHECK(f.value == "1500");
    if (f.name != "k") continue;
    found = true;
    CHECK(f.value == "Unavailable");
    CHECK(f.missing_hint == "Not recorded: the run stopped while this job waited, and no recorded event gives its number of "
                            "dwells at this time.");
  }
  CHECK(found);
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

TEST_CASE("A dwell length reads in milliseconds, a time of the run in seconds", "[gui_gantt][labels]") {
  CHECK(inspected_value("dwell_us", "1000", "µs") == "1.000 ms");
  CHECK(inspected_value("dwell_us", "1500", "µs") == "1.500 ms");
  CHECK(inspected_value("dwell_us", "2000", "µs") == "2.000 ms");
  CHECK(inspected_value("start_us", "1500000", "µs") == "1.500 s");
}

TEST_CASE("A duration shorter than a millisecond keeps its microseconds in the details", "[gui_gantt][labels]") {
  CHECK(inspected_value("lateness_us", "400", "µs") == "0.0004 s");
  CHECK(inspected_value("lateness_us", "-400", "µs") == "−0.0004 s");
  CHECK(inspected_value("lateness_us", "0", "µs") == "0.000 s");
  CHECK(inspected_value("start_delay_us", "4800", "µs") == "0.005 s");
  CHECK(inspected_value("wait_us", "7", "µs") == "0.000007 s");
  CHECK(inspected_value("occ_sw_us", "100", "µs") == "0.0001 s");
  // Points in time end at the millisecond.
  for (const char* time : {"release_us", "deadline_us", "start_us", "end_us", "release_req_us"})
    CHECK(inspected_value(time, "400", "µs") == "0.000 s");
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
