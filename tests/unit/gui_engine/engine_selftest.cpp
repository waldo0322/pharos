// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/engine_selftest.cpp: see engine_selftest.hpp.
#include "unit/gui_engine/engine_selftest.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <system_error>

#include "imgui.h"
#include "imgui_internal.h"

#include "app/run.hpp"
#include "core/serial/json.hpp"

namespace gtest {

namespace {

namespace gui = sim::gui;
namespace fs = std::filesystem;
using sim::Time;

constexpr int kPhaseFrameLimit = 3600;               // 60 s at 60 Hz per phase
constexpr std::int64_t kSpeed = 20'000;              // x20: SCN-BLAIR-T1 (165 s) runs in about 8 s
constexpr std::array<Time, 2> kStops{30'000'000, 90'000'000};
constexpr int kSettleFrames = 20;                    // text refresh 4 Hz: every cell has been redrawn
constexpr std::array<gui::ScreenId, 4> kScreens{gui::ScreenId::PPI, gui::ScreenId::GANTT, gui::ScreenId::TRACKS,
                                                gui::ScreenId::TARGET_DETAIL};
constexpr std::array<std::string_view, 5> kStreams{"truth", "timeline", "meas", "track", "eval"};

bool check(bool ok, const std::string& what, int* failures) {
  std::printf("  [%s] %s\n", ok ? "pass" : "FAIL", what.c_str());
  if (!ok) ++*failures;
  return ok;
}

std::string utf8(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

std::string read_file(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string member(const std::string& json, std::string_view a, std::string_view b, std::string_view c,
                   std::string_view d) {
  const sim::serial::JsonParseResult r = sim::serial::parse_json(json);
  if (!r.ok) return {};
  const sim::serial::Value* v = r.value.find(a);
  for (std::string_view k : {b, c, d}) {
    if (v == nullptr || k.empty()) break;
    v = v->find(k);
  }
  return v != nullptr && v->is_string() ? v->as_string() : std::string();
}

std::string hex(const std::array<std::uint8_t, 32>& h) {
  gui::RunResult r{};
  r.result_hash = h;
  return gui::result_hash_hex(r);
}

}  // namespace

EngineSelfTest::EngineSelfTest(fs::path out_dir, fs::path scenario, const sim::app::SharedData* shared)
    : out_dir_(std::move(out_dir)), scenario_(std::move(scenario)), shared_(shared) {}

void EngineSelfTest::go(Phase p) {
  phase_ = p;
  phase_frame_ = 0;
}

void EngineSelfTest::fail(const std::string& why) {
  if (failed_) return;
  failed_ = true;
  failure_ = why;
}

void EngineSelfTest::before_draw(gui::ShellCore& core) {
  ++frame_;
  ++phase_frame_;
  if (failed_ || phase_ == Phase::DONE) return;
  if (phase_frame_ > kPhaseFrameLimit) {
    fail("phase " + std::to_string(static_cast<int>(phase_)) + " timed out in state " +
         std::string(gui::to_token(core.state())));
    return;
  }
  const gui::GuiState s = core.state();
  const gui::ViewModel& vm = core.view();
  switch (phase_) {
    case Phase::OPEN: {
      gui::UserEventArgs a;
      a.path = utf8(scenario_);
      core.raise(gui::GuiEvent::OPEN_SCENARIO, a);
      go(Phase::WAIT_READY);
      break;
    }
    case Phase::WAIT_READY:   // S0 - S3 of the editor on the real resolver (VALIDATION_DONE, row 8)
      if (s == gui::GuiState::READY) {
        core.set_speed(kSpeed);
        core.raise(gui::GuiEvent::START, {});
        go(Phase::WAIT_RUNNING);
      }
      break;
    case Phase::WAIT_RUNNING:
      if (s == gui::GuiState::RUNNING) go(Phase::RUN_TO);
      break;
    case Phase::RUN_TO:
      if (s == gui::GuiState::RUNNING && vm.t_disp_us >= kStops[stop_index_]) {
        core.raise(gui::GuiEvent::PAUSE, {});
        go(Phase::WAIT_PAUSED);
      }
      break;
    case Phase::WAIT_PAUSED:
      if (s == gui::GuiState::PAUSED && vm.head != nullptr && vm.head->run_state == gui::RunState::PAUSED) {
        paused_t_ = vm.t_disp_us;
        if (!vm.tracks.empty()) core.set_selection({vm.tracks.front().id}, {});
        if (stop_index_ == 1) core.set_truth_shown(true);   // the second and third frames show the analyst view
        go(Phase::SETTLE);
      }
      break;
    case Phase::SETTLE:
      paused_held_ = paused_held_ && vm.t_disp_us == paused_t_;
      if (phase_frame_ >= kSettleFrames) go(Phase::CAPTURE);
      break;
    case Phase::CAPTURE:
      break;   // after_draw asks for the PNG
    case Phase::RESUME:
      core.raise(gui::GuiEvent::RESUME, {});
      ++stop_index_;
      go(stop_index_ < kStops.size() ? Phase::RUN_TO : Phase::WAIT_FINISHED);
      break;
    case Phase::WAIT_FINISHED:
      if (s == gui::GuiState::FINISHED) {
        core.open_screen(gui::ScreenId::GANTT);  // Inspect final view after the default Results landing.
        go(Phase::SETTLE_END);
      }
      break;
    case Phase::SETTLE_END:
      if (phase_frame_ >= kSettleFrames) go(Phase::CAPTURE_END);
      break;
    case Phase::CAPTURE_END:
      break;
    case Phase::EXIT:
      if (phase_frame_ == 1) core.request_exit();   // FINISHED, nothing unsaved: quits at once (13.3a.2)
      if (core.quit()) go(Phase::DONE);
      break;
    case Phase::DONE:
      break;
  }
}

void EngineSelfTest::record_screens(const gui::ShellCore& core, const gui::ShellUi& ui, Frame& f) const {
  const gui::ViewModel& vm = core.view();
  f.t_disp_us = vm.t_disp_us;
  f.state = core.state();
  f.tracks = vm.tracks.size();
  f.look_rows = vm.stores != nullptr ? (*vm.stores)[gui::Ring::LOOK].size() : 0;
  f.occ_rows = vm.stores != nullptr ? (*vm.stores)[gui::Ring::OCC].size() : 0;
  f.wedges = vm.wedges.size();
  f.truth_shown = core.display().truth_shown;
  for (std::size_t i = 0; i < kScreens.size(); ++i) {
    const gui::ScreenInfo& info = gui::screen_info(kScreens[i]);
    const std::string id = ui.window_name(info.id);
    const ImGuiWindow* w = ImGui::FindWindowByName(id.c_str());
    const bool drawn = ui.report().submitted[static_cast<std::size_t>(kScreens[i])];
    f.visible[i] = drawn && w != nullptr && w->WasActive && !w->Hidden && w->Size.x > 50.0f && w->Size.y > 50.0f;
    f.dock[i] = drawn && w != nullptr ? w->DockId : 0;
    if (w != nullptr) f.rect[i] = {w->Pos.x, w->Pos.y, w->Size.x, w->Size.y};
  }
}

std::string EngineSelfTest::after_draw(gui::ShellCore& core, const gui::ShellUi& ui, ImFont*) {
  if (phase_ != Phase::CAPTURE && phase_ != Phase::CAPTURE_END) return {};
  Frame f;
  record_screens(core, ui, f);
  const std::string name = phase_ == Phase::CAPTURE_END
                               ? "gui_engine_frame_3_end.png"
                               : "gui_engine_frame_" + std::to_string(stop_index_ + 1) + "_t" +
                                     std::to_string(kStops[stop_index_] / 1'000'000) + "s.png";
  f.png = utf8(out_dir_ / name);
  frames_.push_back(f);
  return f.png;
}

void EngineSelfTest::captured(const std::string&, const std::string& error) {
  if (!frames_.empty()) frames_.back().error = error;
  if (phase_ == Phase::CAPTURE) {
    go(Phase::RESUME);
  } else if (phase_ == Phase::CAPTURE_END) {
    go(Phase::EXIT);
  }
}

int EngineSelfTest::report(const gui::ShellCore& core, const gui::ShellUi&, bool window_never_shown,
                           bool session_first_run_ok, const std::string& session_detail) {
  int failures = 0;
  std::printf("GUI_ENGINE_SELF_TEST frames=%d\n", frame_);
  check(window_never_shown, "the window was never shown and never took the foreground", &failures);
  check(session_first_run_ok, "first run without session.toml (" + session_detail + ")", &failures);
  check(!failed_, failed_ ? "script: " + failure_ : "script ran to the end", &failures);

  using S = gui::GuiState;
  std::vector<S> seq{S::EMPTY};
  for (const gui::FsmStep& s : core.history()) {
    if (s.outcome == gui::StepOutcome::TRANSITION && s.to != seq.back()) seq.push_back(s.to);
  }
  const std::vector<S> want{S::EMPTY,  S::EDIT,    S::READY,   S::STARTING,   S::RUNNING, S::PAUSED,
                            S::RUNNING, S::PAUSED, S::RUNNING, S::FINALIZING, S::FINISHED};
  std::string seq_text;
  for (S g : seq) seq_text += std::string(gui::to_token(g)) + " ";
  check(seq == want, "state sequence: " + seq_text, &failures);
  check(paused_held_, "PAUSED: t_disp held at t_hold while the frames settled", &failures);

  const gui::EngineSession& ses = core.session();
  const gui::RunOutcome* o = ses.outcome();
  check(o != nullptr && o->result.status == sim::log::RunStatus::OK && o->perf.size() == 4,
        "the run ended OK with the four pacing entries of env.perf (13.3b.2)", &failures);
  check(ses.checksum_errors() == 0 && ses.seq_decreases() == 0 && ses.consumed() >= 10,
        std::to_string(ses.consumed()) + " snapshots consumed, 0 checksum errors, 0 sequence decreases", &failures);
  const gui::Snapshot* last = ses.snapshot();
  check(last != nullptr && last->head.boundary == gui::Boundary::END && gui::check_snapshot(*last).empty(),
        "the last snapshot is the END snapshot and passes check_snapshot", &failures);
  bool stores_ok = last != nullptr;
  for (std::size_t q = 0; last != nullptr && q < gui::kRingCount; ++q) {
    stores_ok = stores_ok && last->ring_head[q] == ses.stores().rings[q].received() + ses.stores().rings[q].missed();
  }
  check(stores_ok, "every ring has ring_head = received + missed (REQ-GUI-027)", &failures);

  check(frames_.size() == 3, std::to_string(frames_.size()) + " frames captured", &failures);
  for (const Frame& f : frames_) {
    const fs::path png = fs::path(std::u8string(f.png.begin(), f.png.end()));
    std::error_code ec;
    check(f.error.empty() && fs::file_size(png, ec) > 10'000, "frame written: " + f.png + " " + f.error, &failures);
    std::string screens;
    bool all = true;
    for (std::size_t i = 0; i < kScreens.size(); ++i) {
      all = all && f.visible[i] && f.dock[i] != 0;
      char buf[128];
      std::snprintf(buf, sizeof buf, " %s[%s %.0fx%.0f at %.0f,%.0f]",
                    std::string(gui::screen_info(kScreens[i]).token).c_str(), f.visible[i] ? "shown" : "HIDDEN",
                    f.rect[i][2], f.rect[i][3], f.rect[i][0], f.rect[i][1]);
      screens += buf;
    }
    check(all, "t_disp " + std::to_string(f.t_disp_us) + " us, state " + std::string(gui::to_token(f.state)) +
                   ": map, timeline, tracks and selection details visible." + screens,
          &failures);
    check(f.look_rows > 0 && f.occ_rows > 0 && f.wedges > 0,
          "content: " + std::to_string(f.tracks) + " tracks, " + std::to_string(f.look_rows) + " looks, " +
              std::to_string(f.occ_rows) + " closed occupancy bins, " + std::to_string(f.wedges) + " wedges" +
              (f.truth_shown ? ", truth shown" : ""),
          &failures);
  }
  if (frames_.size() >= 2) {
    check(frames_[0].tracks >= 1 && frames_[1].tracks >= 1, "a live track at 30 s and at 90 s", &failures);
  }

  // REQ-ARC-011 / REQ-GUI-002: the same scenario, M and rho through --run (run_one without an observer).
  if (o != nullptr && shared_ != nullptr && !o->run_folder.empty()) {
    sim::app::RunSpec spec{};
    spec.mode = sim::app::RunMode::RUN;
    spec.scenario_file = scenario_;
    spec.master_seed = core.identity().master_seed;
    spec.run_index = core.identity().run_index;
    spec.out_root = out_dir_ / "run_out";
    spec.overwrite = false;
    spec.allow_unknown_keys = false;
    std::error_code ec;
    fs::remove_all(spec.out_root, ec);
    const sim::app::RunResult r = sim::app::run_one(spec, *shared_, nullptr);
    const std::string gui_manifest =
        read_file(fs::path(std::u8string(o->run_folder.begin(), o->run_folder.end())) / "manifest.json");
    const std::string run_manifest = read_file(spec.out_root / fs::path(r.run_id) / "manifest.json");
    check(r.status == sim::log::RunStatus::OK && hex(r.result_hash) == hex(o->result.result_hash),
          "REQ-ARC-011: GUI result hash " + hex(o->result.result_hash).substr(0, 16) + " = --run " +
              hex(r.result_hash).substr(0, 16),
          &failures);
    bool streams = !gui_manifest.empty();
    for (const std::string_view st : kStreams) {
      streams = streams && member(gui_manifest, "results", "streams", st, "digest") ==
                               member(run_manifest, "results", "streams", st, "digest");
    }
    check(streams, "REQ-ARC-011: the five stream digests equal --run", &failures);
    check(read_file(fs::path(std::u8string(o->run_folder.begin(), o->run_folder.end())) / "config.resolved.toml") ==
              read_file(spec.out_root / fs::path(r.run_id) / "config.resolved.toml"),
          "REQ-GUI-003: config.resolved.toml byte for byte", &failures);
  } else {
    check(false, "REQ-ARC-011: no GUI run folder to compare", &failures);
  }
  std::printf("RESULT %s\n", failures == 0 ? "PASS" : "FAIL");
  std::fflush(stdout);
  return failures == 0 ? 0 : 4;
}

}  // namespace gtest
