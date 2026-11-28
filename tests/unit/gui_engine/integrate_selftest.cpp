// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/integrate_selftest.cpp: see integrate_selftest.hpp.
#include "unit/gui_engine/integrate_selftest.hpp"
#include "unit/gui_engine/run_static_compare.hpp"

#include <algorithm>
#include <cstdio>
#include <system_error>
#include <utility>

#include "imgui.h"
#include "imgui_internal.h"

#include "unit/gui_engine/scene_accept.hpp"

#include "gui/model/run_info.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/replay/replay_service.hpp"

namespace gtest {

namespace {

namespace gui = sim::gui;
namespace fs = std::filesystem;
using sim::Time;
using gui::GuiEvent;
using gui::GuiState;
using gui::ScreenId;

constexpr int kStepFrameLimit = 60 * 300;  // 5 min at 60 Hz per step (the busy scenario at maximum speed)
constexpr int kSettleFrames = 24;          // text refresh 4 Hz, plots fitted: every cell redrawn

std::string utf8(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

bool check(bool ok, const std::string& what, int* failures) {
  std::printf("  [%s] %s\n", ok ? "pass" : "FAIL", what.c_str());
  if (!ok) ++*failures;
  return ok;
}

}  // namespace

IntegrateSelfTest::IntegrateSelfTest(IntegrateOptions opt) : opt_(std::move(opt)) { build_steps(); }

void IntegrateSelfTest::fail(const std::string& why) {
  if (failed_) return;
  failed_ = true;
  failure_ = steps_.empty() || step_ >= steps_.size() ? why : steps_[step_].name + ": " + why;
}

void IntegrateSelfTest::add_capture(std::string name, std::function<void(gui::ShellCore&)> layout) {
  steps_.push_back(Step{"capture " + name, [](gui::ShellCore&, int) { return true; }, std::move(name), std::move(layout)});
}

void IntegrateSelfTest::build_steps() {
  const auto state_is = [](GuiState s) { return [s](gui::ShellCore& c, int) { return c.state() == s; }; };
  const auto main_layout = [](gui::ShellCore& c) { c.open_screen(ScreenId::PPI); };

  steps_.push_back(Step{"disabled Run reason", [](gui::ShellCore& c, int frame) {
    if (c.state() != GuiState::EMPTY) return false;
    auto point = widget_center("Run", 0, true);
    collect_widgets();
    if (!point) return false;
    ImGui::GetIO().AddMousePosEvent((*point)[0], (*point)[1]);
    for (auto* w : GImGui->Windows)
      if (frame > 3 && w->WasActive && !w->Hidden && (w->Flags & ImGuiWindowFlags_Tooltip)) return true;
    return false;
  }, {}, {}});
  add_capture("disabled_run_reason", {});
  steps_.push_back(Step{"open", [this](gui::ShellCore& c, int) {
                          ImGui::GetIO().AddMousePosEvent(1, 1);
                          gui::UserEventArgs a;
                          a.path = utf8(opt_.scenario);
                          c.raise(GuiEvent::OPEN_SCENARIO, a);
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"validated", state_is(GuiState::READY), {}, {}});
  add_capture("setup_ready", [](gui::ShellCore& c) { c.open_screen(ScreenId::SCENARIO); });
  steps_.push_back(Step{"start", [](gui::ShellCore& c, int) {
                          c.set_speed(20'000);  // x20 up to the pause, so that it lands near its time
                          c.raise(GuiEvent::START, {});
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"run to the pause time", [this](gui::ShellCore& c, int) {
                          if (c.state() == GuiState::RUNNING && c.view().t_disp_us >= opt_.pause_at_us) {
                            c.raise(GuiEvent::PAUSE, {});
                            return true;
                          }
                          if (c.state() == GuiState::FINISHED) fail("the run ended before the pause time");
                          return false;
                        }, {}, {}});
  steps_.push_back(Step{"paused", [](gui::ShellCore& c, int) {
                          if (c.state() != GuiState::PAUSED) return false;
                          c.set_truth_shown(true);  // the busy picture in the analyst view
                          return true;
                        }, {}, {}});
  add_capture("paused_main", main_layout);
  steps_.push_back(Step{"resume", [](gui::ShellCore& c, int) {
                          c.set_truth_shown(false);
                          c.set_speed(0);  // the rest at maximum speed
                          c.raise(GuiEvent::RESUME, {});
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"finished", [this](gui::ShellCore& c, int) {
                          if (c.state() != GuiState::FINISHED) return false;
                          first_folder_ = std::string(c.view().run_folder);
                          if (c.view().rs != nullptr) live_rs_ = *c.view().rs;
                          for (const ScreenId id : c.take_open_requests()) {  // RESULTS opens later, on its own
                            if (id != ScreenId::RESULTS) c.open_screen(id);
                          }
                          return true;
                        }, {}, {}});
  add_capture("finished_main", main_layout);
  for (const auto& [name, id] : {std::pair{"finished_tabs",ScreenId::B_SCOPE}, {"finished_policy",ScreenId::POLICY},
                                  {"results",ScreenId::RESULTS}, {"manifest", ScreenId::MANIFEST},
                                  {"model_card",ScreenId::MODEL_CARD}}) {
    add_capture(name, [id](gui::ShellCore& c) { c.open_screen(id); });
  }
  steps_.push_back(Step{"select a track", [this](gui::ShellCore& c, int f) {
                          if (f == 1) { c.open_screen(ScreenId::GANTT); return false; }
                          if (f == 2) {
                            const gui::ViewModel& vm = c.view();
                            if (vm.stores != nullptr) {  // the track of the newest track look in the LOOK store
                              const gui::RecordStore& looks = (*vm.stores)[gui::Ring::LOOK];
                              for (std::size_t i = looks.size(); i-- > 0 && detail_track_ == 0;) {
                                const gui::Cell id = looks.row(i)[3];  // looks.csv track_id
                                if (!gui::cell_empty(id) && gui::cell_as_int(id) > 0) {
                                  detail_track_ = static_cast<sim::TrackId>(gui::cell_as_int(id));
                                }
                              }
                            }
                            if (detail_track_ == 0) fail("no track look in the LOOK store");
                            c.set_truth_shown(true);
                            c.set_selection({detail_track_}, {});
                          }
                          return f >= 3;
                        }, {}, {}});
  add_capture("target_detail", [](gui::ShellCore& c) { c.open_screen(ScreenId::TARGET_DETAIL); });
  steps_.push_back(Step{"open archived track history", [this](gui::ShellCore& c, int) {
                          c.set_selection({}, {});
                          c.set_truth_shown(false);
                          gui::UserEventArgs open;
                          open.replay_destination = gui::UserEventArgs::ReplayDestination{
                              c.view().t_disp_us, {{detail_track_}, {}}, ScreenId::TARGET_DETAIL};
                          c.raise(GuiEvent::REPLAY_THIS, open);
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"replay indexed", [this](gui::ShellCore& c, int f) {
                          if (c.state() != GuiState::REPLAY) {
                            if (f > 30) fail("REPLAY_THIS refused (see the notices)");
                            return false;
                          }
                          const gui::ViewModel& vm = c.view();
                          if (vm.rs == nullptr || vm.stores == nullptr) return false;
                          replay_rs_ = *vm.rs;
                          replay_occ_rows_ = (*vm.stores)[gui::Ring::OCC].size();
                          const Time t_end = vm.rs->t_end_us;
                          seek_times_ = {t_end / 4, t_end / 2, t_end - t_end / 10};
                          return true;
                        }, {}, {}});
  add_capture("archived_track_history", {});
  for (int k = 0; k < 3; ++k) {
    steps_.push_back(Step{"seek " + std::to_string(k + 1), [this, k](gui::ShellCore& c, int f) {
                            if (f == 1) {
                              c.set_truth_shown(k == 2);  // the last replay frame in the analyst view
                              c.seek_time(seek_times_[static_cast<std::size_t>(k)]);
                            }
                            return f >= 2;
                          }, {}, {}});
    add_capture("replay_t" + std::to_string(k + 1), main_layout);
  }
  steps_.push_back(Step{"close the replay", [](gui::ShellCore& c, int) {
                          c.set_truth_shown(false);
                          c.raise(GuiEvent::CLOSE, {});
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"back in FINISHED", state_is(GuiState::FINISHED), {}, {}});
  steps_.push_back(Step{"next run index", [](gui::ShellCore& c, int) {
                          c.raise(GuiEvent::NEXT_RUN, {});
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"validated again", state_is(GuiState::READY), {}, {}});
  steps_.push_back(Step{"start the second run", [](gui::ShellCore& c, int) {
                          c.set_speed(0);  // the replay's gui.* (13.3.1 apply moment) set the speed of its run
                          c.raise(GuiEvent::START, {});
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"second run finished", [this](gui::ShellCore& c, int) {
                          if (c.state() != GuiState::FINISHED) return false;
                          second_folder_ = std::string(c.view().run_folder);
                          for (const ScreenId id : c.take_open_requests()) {
                            if (id != ScreenId::RESULTS) c.open_screen(id);
                          }
                          return true;
                        }, {}, {}});
  // REQ-GUI-020: a pair with another run index is refused (the reason is the notice), the state stays FINISHED.
  steps_.push_back(Step{"compare with another run index", [this](gui::ShellCore& c, int f) {
                          if (f == 1) {
                            gui::UserEventArgs a;
                            a.path = first_folder_;
                            c.raise(GuiEvent::COMPARE_WITH, a);
                            return false;
                          }
                          if (f < 3) return false;
                          refused_other_index_ = c.state() == GuiState::FINISHED && !c.notices().empty() &&
                                                 c.notices().back().text.ends_with("B differs from A in run number (A: 1; B: 0).");
                          refusal_text_ = c.notices().empty() ? std::string() : c.notices().back().text;
                          return true;
                        }, {}, {}});
  // The same M and rho again: the folder exists, the run goes under another output root (13.3a.2 overwrite dialog).
  steps_.push_back(Step{"back to the first run index", [](gui::ShellCore& c, int f) {
                          if (f == 1) c.raise(GuiEvent::BACK_TO_EDIT, {});
                          if (f == 3) {
                            gui::UserEventArgs a;
                            a.field = gui::UserEventArgs::RunField::RUN_INDEX;
                            a.value = 0;
                            c.raise(GuiEvent::EDIT_VALUE, a);
                          }
                          return f > 3 && c.state() == GuiState::READY && c.identity().run_index == 0;
                        }, {}, {}});
  steps_.push_back(Step{"start into the existing folder", [](gui::ShellCore& c, int f) {
                          if (f == 1) {
                            c.set_speed(0);
                            c.raise(GuiEvent::START, {});
                          }
                          return c.dialog().has_value() && c.dialog()->kind == gui::DialogKind::OVERWRITE;
                        }, {}, {}});
  steps_.push_back(Step{"another output root", [this](gui::ShellCore& c, int) {
                          other_root_ = utf8(opt_.out_dir / ("gui_out_" + opt_.tag + "_b"));
                          c.answer_dialog(true, gui::UserEventArgs::StartChoice::OTHER_ROOT, other_root_);
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"third run finished", [this](gui::ShellCore& c, int) {
                          if (c.state() != GuiState::FINISHED) return false;
                          third_folder_ = std::string(c.view().run_folder);
                          for (const ScreenId id : c.take_open_requests()) {
                            if (id != ScreenId::RESULTS) c.open_screen(id);
                          }
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"compare with the first run", [this](gui::ShellCore& c, int) {
                          gui::UserEventArgs a;
                          a.path = first_folder_;
                          c.raise(GuiEvent::COMPARE_WITH, a);
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"compare indexed", [this](gui::ShellCore& c, int f) {
                          if (c.state() != GuiState::COMPARE) {
                            if (f > 30) fail("COMPARE_WITH refused (see the notices)");
                            return false;
                          }
                          const gui::compare::CompareSession* s = c.view().compare;
                          if (s == nullptr || !s->is_open()) return false;
                          if (s->axis_phase() == gui::compare::AxisPhase::INDEXING) return false;
                          compare_ok_ = s->axis_phase() == gui::compare::AxisPhase::READY && s->report() != nullptr;
                          compare_detail_ = std::string(c.view().run_folder) + " vs " + first_folder_;
                          return true;
                        }, {}, {}});
  add_capture("compare", [](gui::ShellCore& c) { c.open_screen(ScreenId::COMPARE); });
  steps_.push_back(Step{"compare at mid-run", [](gui::ShellCore& c, int f) {
                          if (f == 1 && c.view().rs != nullptr) c.seek_time(c.view().rs->t_end_us / 2);
                          return f >= 2;
                        }, {}, {}});
  add_capture("compare_time", [](gui::ShellCore&) { select_drawn_tab("time"); });
  const std::string missing = utf8(opt_.out_dir / "missing-recording");
  const auto refused = [this, missing](gui::ShellCore& c, int f) {
    if (f == 1) {
      gui::UserEventArgs open;
      open.path = missing;
      c.raise(GuiEvent::OPEN_RUN, open);
    }
    if (f > 120 && !c.recording_error()) fail("The opener did not expose recording recovery");
    return c.recording_error() && c.recording_error()->folder == missing;
  };
  auto choose_recording = [this](bool other) {
    return [this, other](gui::ShellCore& c, int f) {
      const auto& path = other ? third_folder_ : first_folder_;
      if (f == 1) {
        replacement_ = path;
        auto* modal = ImGui::FindWindowByName("Could not replay this run");
        if (!modal || !modal->WasActive) { fail("The recovery dialog was not visible"); return false; }
        ImGui::ActivateItemByID(modal->GetID(c.strings().tr("replay.controls.choose")));
      }
      if (f > 120 && c.recording_error()) fail("The replacement picker did not change the recording");
      return c.state() == GuiState::REPLAY && c.view().run_folder == path && c.view().replay &&
             c.view().replay->folder() == path && c.view().head;
    };
  };
  steps_.push_back(Step{"refused child recording at comparison", refused, {}, {}});
  add_capture("pair_recording_refusal", {});
  steps_.push_back(Step{"choose first recording", choose_recording(false), {}, {}});
  add_capture("side_recording", main_layout);
  steps_.push_back(Step{"refused replacement keeps the current source", [this, refused](gui::ShellCore& c, int f) {
    if (c.state() != GuiState::REPLAY || c.view().run_folder != first_folder_ ||
        !c.view().replay || c.view().replay->folder() != first_folder_) fail("A refused replacement displaced its opener");
    return refused(c, f);
  }, {}, {}});
  add_capture("replacement_refusal", {});
  steps_.push_back(Step{"cancel the recording picker", [this](gui::ShellCore& c, int f) {
    if (f == 1) {
      replacement_.reset();
      auto* modal = ImGui::FindWindowByName("Could not replay this run");
      if (!modal) { fail("Missing replacement dialog"); return false; }
      ImGui::ActivateItemByID(modal->GetID(c.strings().tr("replay.controls.choose")));
    }
    return f > 3 && c.recording_error() && c.view().replay && c.view().replay->folder() == first_folder_;
  }, {}, {}});
  add_capture("cancelled_replacement_keeps_b", {});
  steps_.push_back(Step{"choose alternate recording", choose_recording(true), {}, {}});
  add_capture("replacement_recording", main_layout);
  add_capture("replacement_files", [](gui::ShellCore& c) { c.open_screen(ScreenId::MANIFEST); });
  steps_.push_back(Step{"close side investigation", [](gui::ShellCore& c, int) {
    c.raise(GuiEvent::CLOSE, {});
    return true;
  }, {}, {}});
  steps_.push_back(Step{"parent comparison restored", [this](gui::ShellCore& c, int f) {
    if (f > 30 && c.state() != GuiState::COMPARE) fail("Closing the replacement did not restore the pair");
    return c.state() == GuiState::COMPARE && c.view().compare && c.view().compare->report() &&
           c.view().compare->report()->runs[1].folder_path == first_folder_;
  }, {}, {}});
  add_capture("restored_pair", {});
  steps_.push_back(Step{"close the pair", [](gui::ShellCore& c, int) {
                          c.raise(GuiEvent::CLOSE, {});
                          return true;
                        }, {}, {}});
  steps_.push_back(Step{"exit", [](gui::ShellCore& c, int f) {
                          if (f == 1) c.request_exit();
                          return c.quit();
                        }, {}, {}});
}

void IntegrateSelfTest::before_draw(gui::ShellCore& core) {
  ++frame_;
  if (frame_ < 2 || (step_ < steps_.size() && steps_[step_].name == "disabled Run reason")) {
    // Keep the last frame available to the probe while collecting the next one.
    GImGui->TestEngineHookItems = true;
  }
  if (done()) return;
  Step& s = steps_[step_];
  if (settle_ >= 0) {  // a capture settles: keep its layout every frame
    if (s.layout) s.layout(core);
    if (++settle_ >= kSettleFrames) capture_now_ = true;
    return;
  }
  ++step_frame_;
  if (step_frame_ > kStepFrameLimit) {
    fail("timed out in state " + std::string(gui::to_token(core.state())));
    return;
  }
  if (!s.act(core, step_frame_)) return;
  if (!s.capture.empty()) {
    settle_ = 0;
    if (s.layout) s.layout(core);
    return;
  }
  step_frames_.emplace_back(s.name, step_frame_);
  ++step_;
  step_frame_ = 0;
}

std::string IntegrateSelfTest::after_draw(gui::ShellCore& core, const gui::ShellUi& ui, ImFont*) {
  const bool startup = !startup_captured_ && core.view().state == GuiState::STARTING && !core.view().head;
  if ((!startup && !capture_now_) || done()) return {};
  if (startup) startup_captured_ = true;
  else capture_now_ = false;
  Frame f;
  f.name = startup ? "starting" : steps_[step_].capture;
  f.png = utf8(opt_.out_dir / (opt_.tag + "_" + f.name + ".png"));
  f.state = core.state();
  f.t_disp_us = core.view().t_disp_us;
  f.drawn = ui.report().visible;
  f.waiting_regions = ui.report().waiting_regions;
  f.replay_bar = ui.report().replay_bar;
  f.run_folder = std::string(core.view().run_folder);
  frames_.push_back(f);
  return f.png;
}

void IntegrateSelfTest::captured(const std::string&, const std::string& error) {
  if (!frames_.empty()) {
    frames_.back().error = error;
    if (frames_.back().name == "starting") return;
  }
  settle_ = -1;
  ++step_;
  step_frame_ = 0;
}

int IntegrateSelfTest::report(const gui::ShellCore& core, const gui::ShellUi&, bool window_never_shown,
                              bool session_first_run_ok, const std::string& session_detail) {
  int failures = 0;
  std::printf("GUI_INTEGRATE_SELF_TEST %s frames=%d\n", opt_.tag.c_str(), frame_);
  check(window_never_shown, "the window was never shown and never took the foreground", &failures);
  check(session_first_run_ok, "first run without session.toml (" + session_detail + ")", &failures);
  check(!failed_, failed_ ? "script: " + failure_ : "script ran to the end", &failures);
  for (const gui::Notice& n : core.notices()) std::printf("  notice: %s\n", n.text.c_str());
  for (const auto& [name, frames] : step_frames_) {
    if (frames > 120) std::printf("  step '%s' took %d frames\n", name.c_str(), frames);
  }

  using S = GuiState;
  std::vector<S> seq{S::EMPTY};
  for (const gui::FsmStep& s : core.history()) {
    if (s.outcome == gui::StepOutcome::TRANSITION && s.to != seq.back()) seq.push_back(s.to);
  }
  std::string seq_text;
  for (S g : seq) seq_text += std::string(gui::to_token(g)) + " ";
  const auto has = [&](std::initializer_list<S> sub) {
    return std::search(seq.begin(), seq.end(), sub.begin(), sub.end()) != seq.end();
  };
  check(has({S::FINISHED, S::REPLAY, S::FINISHED}) && has({S::FINISHED, S::COMPARE}),
        "state sequence: " + seq_text, &failures);

  std::error_code ec;
  check(!first_folder_.empty() && fs::exists(fs::path(std::u8string(first_folder_.begin(), first_folder_.end())), ec),
        "FINISHED: ViewModel::run_folder names the run folder: " + first_folder_, &failures);
  check(!second_folder_.empty() && second_folder_ != first_folder_,
        "the second run (next run index) has its own folder: " + second_folder_, &failures);
  check(refused_other_index_, "REQ-GUI-020: COMPARE of two run indexes refused: " + refusal_text_, &failures);
  const auto normal = [](const std::string& s) {
    const std::u8string u = fs::path(std::u8string(s.begin(), s.end())).make_preferred().lexically_normal().u8string();
    return std::string(u.begin(), u.end());
  };
  check(!third_folder_.empty() && normal(third_folder_).starts_with(normal(other_root_)),
        "the third run (same M and rho) under the other output root: " + third_folder_, &failures);

  for (const Frame& f : frames_) {
    std::string screens;
    for (const gui::ScreenInfo& info : gui::screen_table()) {
      if (f.drawn[static_cast<std::size_t>(info.id)]) screens += " " + std::string(info.token);
    }
    const fs::path png(std::u8string(f.png.begin(), f.png.end()));
    check(f.error.empty() && fs::file_size(png, ec) > 10'000,
          f.name + " (" + std::string(gui::to_token(f.state)) + ", t_disp " + std::to_string(f.t_disp_us) +
              " us): written; screens:" + screens,
          &failures);
  }
  const auto frame_of = [&](const std::string& name) -> const Frame* {
    for (const Frame& f : frames_) {
      if (f.name == name) return &f;
    }
    return nullptr;
  };
  const auto drew = [&](const std::string& name, ScreenId id) {
    const Frame* f = frame_of(name);
    return f != nullptr && f->drawn[static_cast<std::size_t>(id)];
  };
  check(drew("results", ScreenId::RESULTS) && drew("manifest", ScreenId::MANIFEST) &&
            drew("model_card", ScreenId::MODEL_CARD) && drew("target_detail", ScreenId::TARGET_DETAIL),
        "FINISHED: RESULTS, MANIFEST, MODEL-CARD and TARGET-DETAIL drawn", &failures);
  const auto* starting = frame_of("starting");
  check(starting && starting->waiting_regions == std::array{true, true, true},
        "Start presents the Run workspace before the first snapshot", &failures);
  check(drew("archived_track_history", ScreenId::TARGET_DETAIL),
        "The archived subject opened directly in the history inspector", &failures);
  const auto* files = frame_of("replacement_files");
  check(files && files->state == S::REPLAY && files->run_folder == third_folder_ && drew("replacement_files", ScreenId::MANIFEST),
        "Files opened on the replacement recording", &failures);
  const Frame* r1 = frame_of("replay_t1");
  check(r1 != nullptr && r1->replay_bar && r1->state == S::REPLAY && r1->run_folder == first_folder_,
        "REPLAY: the replay controls drawn, the view model names the folder opened", &failures);
  bool times_ok = seek_times_.size() == 3;
  for (std::size_t k = 0; times_ok && k < 3; ++k) {
    const Frame* f = frame_of("replay_t" + std::to_string(k + 1));
    times_ok = f != nullptr && f->t_disp_us == seek_times_[k];
  }
  check(times_ok, "REPLAY: seek_time moved the replay clock to the three times", &failures);
  check(replay_occ_rows_ > 0, "REPLAY: " + std::to_string(replay_occ_rows_) + " occupancy bins (EQ-13-005 in replay)",
        &failures);
  if (live_rs_ && replay_rs_) {
    const std::vector<std::string> diff = run_static_differences(*live_rs_, *replay_rs_);
    std::string list;
    for (const std::string& d : diff) list += " " + d;
    check(diff.empty() && !replay_rs_->radar.eta.empty() && replay_rs_->radar.bw_x.size() == 601,
          "13.2.15: the replay RunStatic equals the live one (one build_run_static); differences:" +
              (list.empty() ? std::string(" none") : list),
          &failures);
  } else {
    check(false, "13.2.15: RunStatic of the live run and of the replay", &failures);
  }
  check(compare_ok_, "COMPARE: the pair is open with its report and time axis: " + compare_detail_, &failures);
  const Frame* cf = frame_of("compare");
  check(cf != nullptr && cf->drawn[static_cast<std::size_t>(ScreenId::COMPARE)], "COMPARE screen drawn", &failures);
  std::printf("RESULT %s\n", failures == 0 ? "PASS" : "FAIL");
  std::fflush(stdout);
  return failures == 0 ? 0 : 4;
}

}  // namespace gtest
