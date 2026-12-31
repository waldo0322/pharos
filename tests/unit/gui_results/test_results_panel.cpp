// SPDX-License-Identifier: MIT
// The RESULTS screen in a headless Dear ImGui context (CH13 13.2.12): reading the folder, the TRUTH badge rule per tab
// (13.3.2), Ctrl+C of the cell under the mouse (13.4.4), the buttons (model card, rerun, compare), the series export
// with its overwrite confirmation, the cause filter, selection from a band, and reloading after a rewrite.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <set>
#include <string>

#include "core/serial/json.hpp"
#include "gui/model/run_info.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/results/results_panel.hpp"
#include "gui/replay/run_files.hpp"
#include "unit/gui_results/headless_ui.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui;
using namespace sim::gui::results;
namespace fs = std::filesystem;

namespace {

struct Screen {
  grt::SampleRun run;
  std::string out_root;
  grt::HeadlessUi ui{1600.0f, 900.0f};
  grt::RecordingActions act;
  Strings str{};
  ResultsPanel panel;
  Selection sel;
  std::int64_t wall = 1'000'000;

  explicit Screen(const std::string& name, const grt::SampleOptions& o = {})
      : run(grt::write_sample_run(grt::fresh_dir(name), o)),
        out_root(grt::to_utf8(grt::fresh_dir(name + "_out"))),
        panel(grt::fixed_source(grt::to_utf8(run.dir), out_root)) {}

  ViewModel view(GuiState s, bool truth) {
    ViewModel v;
    v.state = s;
    v.source = s == GuiState::REPLAY ? ViewSource::REPLAY : ViewSource::LIVE;
    v.truth_shown = truth;
    v.wall_us = wall;
    v.selection = &sel;
    return v;
  }
  // One frame; returns ctx.truth_drawn.
  bool frame(GuiState s = GuiState::FINISHED, bool truth = false) {
    wall += 16'667;
    const ViewModel v = view(s, truth);
    bool drawn = false;
    ui.frame([&] {
      PanelContext ctx{v, str, act, ScreenId::RESULTS, 1.0f, false};
      panel.draw(ctx);
      drawn = ctx.truth_drawn;
    });
    return drawn;
  }
  bool frames(int n, GuiState s = GuiState::FINISHED, bool truth = false) {
    bool drawn = false;
    for (int i = 0; i < n; ++i) drawn = frame(s, truth);
    return drawn;
  }
  std::optional<std::string> copy(GuiState s = GuiState::FINISHED, bool truth = false) {
    const ViewModel v = view(s, truth);
    PanelContext ctx{v, str, act, ScreenId::RESULTS, 1.0f, false};
    const std::size_t before = act.copies.size();
    if (!panel.on_shortcut(PanelShortcut::COPY, ctx) || act.copies.size() == before) return std::nullopt;
    return act.copies.back();
  }
  template <class F>
  void with_ctx(GuiState s, bool truth, F&& f) {
    const ViewModel v = view(s, truth);
    PanelContext ctx{v, str, act, ScreenId::RESULTS, 1.0f, false};
    f(ctx);
  }
};

}  // namespace

TEST_CASE("RESULTS reads the run folder and draws headless", "[gui_results][results_panel]") {
  Screen s("panel_draw");
  CHECK_FALSE(s.frames(3));
  REQUIRE(s.panel.model().loaded());
  CHECK(s.panel.model().header().status == "OK");
  CHECK(s.panel.model().notes().empty());
  CHECK(s.panel.model().targets()->rows() == 14);
  for (const ResultsTab t : {ResultsTab::TARGETS, ResultsTab::TRACKS, ResultsTab::BANDS, ResultsTab::SUMMARY}) {
    s.panel.show_tab(t);
    s.frames(2);
    s.frames(2, GuiState::REPLAY, true);
  }
  CHECK(s.act.events.empty());
  CHECK(s.act.copies.empty());
}

TEST_CASE("RESULTS TRUTH badge: summary rows of the 13.3.2 list, evaluator columns, bands; not the target table",
          "[gui_results][results_panel][truth]") {
  Screen s("panel_truth");
  s.panel.show_tab(ResultsTab::SUMMARY);
  CHECK_FALSE(s.frames(3, GuiState::FINISHED, false));
  CHECK(s.frames(2, GuiState::FINISHED, true));
  s.panel.show_tab(ResultsTab::TARGETS);
  CHECK_FALSE(s.frames(3, GuiState::FINISHED, true));    // 13.3.2: shown in both views, no truth element
  CHECK_FALSE(s.frames(2, GuiState::FINISHED, false));
  s.panel.show_tab(ResultsTab::TRACKS);
  CHECK_FALSE(s.frames(3, GuiState::FINISHED, true));  // The initial columns contain only recorded track fields.
  CHECK_FALSE(s.frames(2, GuiState::FINISHED, false));
  s.panel.show_tab(ResultsTab::BANDS);
  CHECK(s.frames(3, GuiState::REPLAY, true));
  CHECK_FALSE(s.frames(2, GuiState::REPLAY, false));
}

TEST_CASE("RESULTS without a folder or outside the 13.2.0 states shows one line", "[gui_results][results_panel]") {
  Screen s("panel_nofolder");
  ResultsPanel none(RunFolderSource{});
  bool drawn = true;
  const ViewModel v = s.view(GuiState::FINISHED, true);
  s.ui.frame([&] {
    PanelContext ctx{v, s.str, s.act, ScreenId::RESULTS, 1.0f, false};
    none.draw(ctx);
    drawn = ctx.truth_drawn;
  });
  CHECK_FALSE(drawn);
  CHECK_FALSE(none.model().loaded());
  ResultsPanel shell(view_model_run_folder());   // the shell's source: ViewModel::run_folder, empty here
  s.ui.frame([&] {
    PanelContext ctx{v, s.str, s.act, ScreenId::RESULTS, 1.0f, false};
    shell.draw(ctx);
  });
  CHECK_FALSE(shell.model().loaded());
  ViewModel with_folder = v;                     // FINISHED with the run's folder (the shell sets it)
  const std::string folder = grt::to_utf8(s.run.dir);
  with_folder.run_folder = folder;
  with_folder.out_root = "out";
  s.ui.frame([&] {
    PanelContext ctx{with_folder, s.str, s.act, ScreenId::RESULTS, 1.0f, false};
    shell.draw(ctx);
  });
  CHECK(shell.model().loaded());
  s.frames(2, GuiState::EDIT);
  CHECK_FALSE(s.panel.model().loaded());
}

TEST_CASE("Metrics copies the selected recorded value and the identity disclosure copies the whole hash",
          "[gui_results][results_panel][req_gui_045]") {
  Screen s("panel_copy");
  s.panel.show_tab(ResultsTab::SUMMARY);
  s.frames(3);
  const auto table = grt::child_window_pos("##summary");
  REQUIRE(table);
  s.ui.mouse_at(table->x + 20, table->y + 30);
  s.frame();
  CHECK_FALSE(s.copy());
  s.ui.mouse_button(true); s.frame();
  s.ui.mouse_button(false); s.frame();
  s.ui.mouse_at(-100, -100); s.frame();
  const auto copied = s.copy();
  REQUIRE(copied);
  const auto& csv = s.panel.model().summary()->csv();
  bool found = false;
  for (std::size_t i = 0; i < csv.rows(); ++i) found |= !s.panel.model().summary_hidden(i) && csv.at(i, "metric") == *copied;
  CHECK(found);
  // Select the Value cell by keyboard, move the pointer across a different column, then copy.
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  s.ui.mouse_at(table->x + 20, table->y + 30);
  s.ui.mouse_button(true); s.frame();
  s.ui.mouse_button(false); s.frame();
  auto key = [&](ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true); s.frame();
    ImGui::GetIO().AddKeyEvent(k, false); s.frames(2);
  };
  key(ImGuiKey_RightArrow); key(ImGuiKey_Enter);
  s.ui.mouse_at(table->x + 22, table->y + 32); s.frame();
  s.ui.mouse_at(-100, -100); s.frame();
  const auto value = s.copy();
  REQUIRE(value);
  bool exact_match = false;
  for (std::size_t i = 0; i < csv.rows(); ++i)
    exact_match |= csv.at(i, "metric") == *copied && csv.at(i, "value") == *value;
  CHECK(exact_match);
  s.panel.show_tab(ResultsTab::OVERVIEW); s.frames(2);
  auto* window = ImGui::FindWindowByName("screen");
  REQUIRE(window);
  ImGui::ActivateItemByID(window->GetID("Run identity and limitations"));
  s.frames(2);
  const auto hashes = window->GetID("##fingerprints");
  const auto result = ImHashStr("Result hash", 0, hashes);
  ImGui::ActivateItemByID(ImHashStr("Copy###Copy result hash", 0, result));
  s.frames(2);
  REQUIRE_FALSE(s.act.copies.empty());
  CHECK(s.act.copies.back() == s.run.result_hash);
}

TEST_CASE("RESULTS buttons: rerun and compare raise their events only where 13.3a.2 defines them",
          "[gui_results][results_panel]") {
  Screen s("panel_events");
  s.frames(2);
  s.with_ctx(GuiState::REPLAY, false, [&](PanelContext& ctx) {
    s.panel.rerun_same(ctx);
    s.panel.open_compare(ctx, "D:/other");
  });
  CHECK(s.act.events.empty());
  CHECK(s.panel.model().loaded());
  s.with_ctx(GuiState::FINISHED, false, [&](PanelContext& ctx) {
    s.panel.open_compare(ctx, "");
    s.panel.open_compare(ctx, "D:/other");
    s.panel.rerun_same(ctx);
  });
  REQUIRE(s.act.events.size() == 2);
  CHECK(s.act.events[0] == GuiEvent::COMPARE_WITH);
  CHECK(s.act.args[0].path == "D:/other");
  CHECK(s.act.events[1] == GuiEvent::RERUN_SAME);
  CHECK(s.act.args[1].choice == UserEventArgs::StartChoice::NONE);   // the shell asks overwrite / other root
  CHECK_FALSE(s.panel.model().loaded());   // 13.3a.2: the folder's data is dropped before the event
  s.frames(1);
  CHECK(s.panel.model().loaded());
  s.with_ctx(GuiState::ABORTED, false, [&](PanelContext& ctx) { s.panel.rerun_same(ctx); });
  CHECK(s.act.events.size() == 2);   // row 28 is FINISHED only
}

TEST_CASE("Make model card writes only the missing files and never replaces one (13.2.12)",
          "[gui_results][results_panel][model_card]") {
  Screen s("panel_card");
  s.frames(2);
  const std::string md_before = grt::read_file(s.run.dir / "model_card.md");
  s.panel.make_model_card();
  // The pilot's registry hash differs from TV-LOG-006's, so the card carries W-REGISTRY (CH12 12.9.1).
  CHECK(s.panel.message().key == "panel.results.msg.card_written_w");
  CHECK(s.panel.message().a == "model_card.tex");
  CHECK(fs::exists(s.run.dir / "model_card.tex"));
  CHECK(grt::read_file(s.run.dir / "model_card.md") == md_before);
  s.frames(2);
  CHECK(s.panel.model().files().model_card_tex);
  s.panel.make_model_card();
  CHECK(s.panel.message().key == "panel.results.msg.card_none");

  grt::SampleOptions none;
  none.card_md = false;
  Screen t("panel_card_none", none);
  t.frames(2);
  t.panel.make_model_card();
  CHECK(t.panel.message().a == "model_card.md, model_card.tex");
  CHECK(grt::read_file(t.run.dir / "model_card.md").find("- Warning: W-REGISTRY") != std::string::npos);
  CHECK(grt::read_file(t.run.dir / "model_card.tex").find("\\begin{longtable}") != std::string::npos);
}

TEST_CASE("Make model card refuses a manifest the card function refuses", "[gui_results][results_panel][model_card]") {
  grt::SampleOptions o;
  o.card_md = false;
  o.status = "REJECTED";
  Screen s("panel_card_rejected", o);
  s.frames(2);
  s.panel.make_model_card();
  CHECK(s.panel.message().key == "panel.results.msg.card_failed");
  CHECK_FALSE(s.panel.message().a.empty());
  CHECK_FALSE(fs::exists(s.run.dir / "model_card.md"));
  CHECK_FALSE(fs::exists(s.run.dir / "model_card.tex"));
}

TEST_CASE("Series export of the band figure: write, confirm before replacing, analyst view only",
          "[gui_results][results_panel][export]") {
  Screen s("panel_export");
  s.frames(2, GuiState::FINISHED, true);
  s.with_ctx(GuiState::FINISHED, false, [&](PanelContext& ctx) { s.panel.export_series(ctx); });
  CHECK(s.panel.message().empty());   // operator view: the bands are not shown, nothing is exported
  CHECK_FALSE(s.panel.export_pending());
  s.with_ctx(GuiState::FINISHED, true, [&](PanelContext& ctx) { s.panel.export_series(ctx); });
  REQUIRE(s.panel.export_pending());
  s.panel.confirm_export(true);
  CHECK(s.panel.message().key == "panel.results.msg.export_done");
  CHECK(s.panel.message().a == "4");
  CHECK(replay::path_from_utf8(s.panel.message().b) == fs::path("gui_export") / "h0e801a888bd5");
  const fs::path dir = replay::path_from_utf8(s.out_root) / "gui_export" / "h0e801a888bd5";
  const fs::path covered = dir / "SCN-BLAIR-T1_s20261023-r00007_RESULTS_COVERED_TARGETS.csv";
  const fs::path tracked = dir / "SCN-BLAIR-T1_s20261023-r00007_RESULTS_TRACKED_TARGETS.csv";
  REQUIRE(fs::exists(covered));
  REQUIRE(fs::exists(tracked));
  REQUIRE(fs::exists(dir / "SCN-BLAIR-T1_s20261023-r00007_RESULTS_COVERED_TARGETS.json"));
  const std::string first = grt::read_file(covered);
  CHECK(first.rfind("t_us,value\n0,0\n750000,1\n", 0) == 0);   // target 65536 enters coverage at 0.75 s
  CHECK(grt::read_file(dir / "SCN-BLAIR-T1_s20261023-r00007_RESULTS_TRACKED_TARGETS.json").find("\"ANALYST\"") !=
        std::string::npos);
  // Same names again: the screen asks; Cancel leaves the files as they are.
  s.panel.set_cause_filter(1);   // F1 targets only
  s.with_ctx(GuiState::FINISHED, true, [&](PanelContext& ctx) { s.panel.export_series(ctx); });
  REQUIRE(s.panel.export_pending());
  s.frames(2, GuiState::FINISHED, true);   // the confirmation popup is drawn
  s.panel.confirm_export(false);
  CHECK(s.panel.message().key == "panel.results.msg.export_cancelled");
  CHECK(grt::read_file(covered) == first);
  s.with_ctx(GuiState::FINISHED, true, [&](PanelContext& ctx) { s.panel.export_series(ctx); });
  REQUIRE(s.panel.export_pending());
  s.panel.confirm_export(true);
  CHECK(s.panel.message().key == "panel.results.msg.export_done");
  const std::string f1 = grt::read_file(covered);
  CHECK(f1 != first);
  CHECK(f1.find(",2\n") != std::string::npos);    // both F1 targets at once
  CHECK(f1.find(",3\n") == std::string::npos);
}

TEST_CASE("RESULTS: the cause filter, a click on a band selects the target and its primary track",
          "[gui_results][results_panel]") {
  Screen s("panel_select");
  s.frames(2);
  s.panel.set_cause_filter(1);
  const auto first_report = s.panel.bookmark();
  s.panel.set_cause_filter(3);
  const auto second_report = s.panel.bookmark();
  first_report();
  CHECK(s.panel.cause_filter() == 1);
  second_report();
  CHECK(s.panel.cause_filter() == 3);
  s.panel.set_cause_filter(9);
  CHECK_FALSE(s.panel.cause_filter());
  s.panel.set_cause_filter(2);
  CHECK(s.panel.cause_filter() == 2u);
  s.panel.set_cause_filter(std::nullopt);
  s.panel.show_tab(ResultsTab::BANDS);
  s.frames(3, GuiState::REPLAY, true);
  const std::optional<ImVec2> top = grt::child_window_pos("##bands");
  REQUIRE(top);
  s.ui.mouse_at(top->x + 400.0f, top->y + 20.0f);   // the second band row (rows are 1.25 lines high)
  s.frame(GuiState::REPLAY, true);
  s.ui.mouse_button(true);
  s.frame(GuiState::REPLAY, true);
  s.ui.mouse_button(false);
  s.frame(GuiState::REPLAY, true);
  REQUIRE(s.act.selections == 1);
  REQUIRE(s.act.targets.size() == 1);
  CHECK(s.act.targets[0] >= 65536);
  CHECK(s.act.targets[0] < 65536 + 14);
  const int i = static_cast<int>(s.act.targets[0] - 65536);
  if (i % 7 == 0 || i % 7 == 6) {
    CHECK(s.act.tracks.empty());   // F0 and excluded targets have no primary track
  } else {
    CHECK(s.act.tracks == std::vector<sim::TrackId>{static_cast<sim::TrackId>(1 + i)});
  }
  // Ctrl+C over the band copies the target's targets.csv row.
  const std::optional<std::string> row = s.copy(GuiState::REPLAY, true);
  REQUIRE(row);
  CHECK(row->rfind("7," + std::to_string(s.act.targets[0]) + ",", 0) == 0);
}

TEST_CASE("RESULTS shortcuts and reload after the folder was rewritten", "[gui_results][results_panel]") {
  Screen s("panel_reload");
  s.frames(2);
  s.with_ctx(GuiState::FINISHED, false, [&](PanelContext& ctx) {
    CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::FILTER, ctx)); // The summary page has no filter.
    CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::FIT, ctx));
    CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::FOLLOW, ctx));
  });
  s.frames(1);
  // The folder rewritten (RERUN_SAME with overwrite): a new manifest.json and the DONE that authenticates it.
  sim::serial::JsonParseResult m = sim::serial::parse_json(s.run.manifest);
  REQUIRE(m.ok);
  m.value.find("run")->set("status", sim::serial::Value::string("ABORT_USER"));
  m.value.find("results")->set("result_hash", sim::serial::Value::string(std::string(64, '1')));
  m.value.find("results")->set("result_hash16", sim::serial::Value::string(std::string(16, '1')));
  std::string manifest;
  REQUIRE(sim::serial::write_json(m.value, manifest).ok());
  grt::write_file(s.run.dir / "manifest.json", manifest);
  grt::write_file(s.run.dir / "DONE", "status=ABORT_USER\nresult_hash=" + std::string(64, '1') +
                                          "\nmanifest_sha256=" + replay::sha256_hex(manifest) + "\n");
  s.frames(1);
  CHECK(s.panel.model().header().status == "OK");   // checked at most once a second
  s.wall += 2 * FolderWatch::kCheckPeriodUs;
  s.frames(1);
  CHECK(s.panel.model().header().status == "ABORT_USER");
  CHECK(s.panel.model().header().result_hash == std::string(64, '1'));
}

TEST_CASE("The details of a target tell that the policy refused or dropped its track", "[gui_results][results_panel]") {
  const struct {
    const char *sub, *shown, *explanation;
  } cases[]{{"REJECT", "Refused by the policy", "The policy refused to admit the track."},
            {"SHED", "Dropped by the policy", "The policy dropped a previously admitted track."}};
  for (const auto& c : cases) {
    CAPTURE(c.sub);
    Screen s(std::string("panel_policy_end_") + c.sub);
    auto targets = grt::read_file(s.run.dir / "targets.csv");
    const std::string_view recorded = ",F3,MISASSOC,";   // the first target of this cause gets the end by the policy
    const auto at = targets.find(recorded);
    REQUIRE(at != targets.npos);
    targets.replace(at, recorded.size(), std::string(",F3,") + c.sub + ",");
    grt::write_file(s.run.dir / "targets.csv", targets);
    const auto text = [&] {
      const ViewModel v = s.view(GuiState::FINISHED, false);
      std::string all;
      s.ui.frame([&] {
        PanelContext ctx{v, s.str, s.act, ScreenId::RESULTS, 1.f, false};
        ImGui::LogToBuffer(0);
        s.panel.draw(ctx);
        all = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
      });
      return all;
    };
    s.frames(1);   // loads the run
    s.panel.show_tab(ResultsTab::TARGETS);
    s.panel.set_cause_filter(4);   // F3 targets only
    s.frames(3);
    const auto list = grt::child_window_pos("##targets");
    REQUIRE(list);
    s.ui.mouse_at(list->x + 30, list->y + 30);
    s.frame();
    s.ui.mouse_button(true);
    s.frame();
    s.ui.mouse_button(false);
    s.frames(2);
    s.ui.mouse_at(-100, -100);
    const auto details = text();
    INFO(details);
    const auto label = details.find("Detailed reason");
    REQUIRE(label != details.npos);
    CHECK(details.find(c.shown, label) != details.npos);
    CHECK(details.find(c.explanation) == details.npos);
    // The mouse rests on the value: third row of the table (class, cause, detailed reason, primary track, time).
    const ImGuiTable* table = nullptr;
    for (ImGuiWindow* w : GImGui->Windows)
      if (const auto* t = ImGui::TableFindByID(w->GetID("##outcome_identity")); t && t->LastFrameActive == GImGui->FrameCount) table = t;
    REQUIRE(table);
    s.ui.mouse_at(table->Columns[1].WorkMinX + 3, table->OuterRect.Min.y + 2.5f * table->OuterRect.GetHeight() / 5);
    s.frames(30);
    const auto hovered = text();
    INFO(hovered);
    CHECK(hovered.find(c.explanation) != hovered.npos);
  }
}

TEST_CASE("A policy error names the check that stopped the run", "[gui_results][results_panel][terminal]") {
  // PHAROS found the error after the policy component had returned: no refused action, no failed function.
  const std::string diagnosis = "ALG-EDF-v1: metadata after init: variant is not the selected one";
  const std::string message = "PLUGIN_META: " + diagnosis;
  const auto check = [&](const std::string& text) {
    INFO(text);
    const auto reason = text.find("PHAROS stopped the run after a policy error.");
    REQUIRE(reason != text.npos);
    CHECK(text.find(diagnosis, reason) != text.npos);
    CHECK(text.find("refused an action") == text.npos);
    CHECK(text.find("PLUGIN_META") == text.npos);   // the rule stands in the closed stop details
  };
  const auto draw = [](Screen& s, const ViewModel& v) {
    std::string text;
    s.ui.frame([&] {
      PanelContext ctx{v, s.str, s.act, ScreenId::RESULTS, 1.f, false};
      ImGui::LogToBuffer(0);
      s.panel.draw(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  };
  SECTION("Saved run") {
    Screen s("policy_stop_saved", {.status = "ABORT_PLUGIN"});
    auto manifest = sim::serial::parse_json(s.run.manifest);
    REQUIRE(manifest.ok);
    using sim::serial::Value;
    Value stop = Value::object();
    stop.set("t_us", Value::string("0"));
    stop.set("code", Value::string("E-PLG"));
    stop.set("rule", Value::string("PLUGIN_META"));
    stop.set("message", Value::string(message));
    manifest.value.find("run")->set("stop", std::move(stop));
    std::string bytes;
    REQUIRE(sim::serial::write_json(manifest.value, bytes).ok());
    grt::write_file(s.run.dir / "manifest.json", bytes);
    grt::write_file(s.run.dir / "DONE", "status=ABORT_PLUGIN\nresult_hash=" + s.run.result_hash +
                                            "\nmanifest_sha256=" + replay::sha256_hex(bytes) + "\n");
    s.frames(3);
    REQUIRE(s.panel.model().header().status == "ABORT_PLUGIN");
    check(draw(s, s.view(GuiState::FINISHED, false)));
  }
  SECTION("Run without a folder") {
    Screen s("policy_stop_unsaved");
    s.panel.has_saved_folder = false;
    RunOutcome outcome;
    outcome.result.status = RunStatus::ABORT_PLUGIN;
    outcome.diagnosis.stop = StopInfo{0, "E-PLG", "PLUGIN_META", message};
    RunInfo info;
    info.outcome = &outcome;
    auto view = s.view(GuiState::ABORTED, false);
    view.run = &info;
    check(draw(s, view));
  }
}

TEST_CASE("The stop details of a saved run give the rule once", "[gui_results][results_panel]") {
  Screen s("panel_stop_details");
  sim::serial::JsonParseResult m = sim::serial::parse_json(s.run.manifest);
  REQUIRE(m.ok);
  using sim::serial::Value;
  Value stop = Value::object();
  stop.set("t_us", Value::string("1000"));
  stop.set("code", Value::string("E-NUM"));
  stop.set("rule", Value::string("RAD_MONO_CAL"));
  stop.set("message", Value::string("RAD_MONO_CAL: bin 0"));
  m.value.find("run")->set("status", Value::string("ABORT_NUMERIC"));
  m.value.find("run")->set("stop", std::move(stop));
  std::string manifest;
  REQUIRE(sim::serial::write_json(m.value, manifest).ok());
  grt::write_file(s.run.dir / "manifest.json", manifest);
  grt::write_file(s.run.dir / "DONE", "status=ABORT_NUMERIC\nresult_hash=" + s.run.result_hash +
                                          "\nmanifest_sha256=" + replay::sha256_hex(manifest) + "\n");
  s.frames(3);
  REQUIRE(s.panel.model().header().status == "ABORT_NUMERIC");
  ImGui::ActivateItemByID(ImGui::FindWindowByName("screen")->GetID("Stop details"));
  s.frames(2);
  const ViewModel v = s.view(GuiState::FINISHED, false);
  std::string text;
  s.ui.frame([&] {
    PanelContext ctx{v, s.str, s.act, ScreenId::RESULTS, 1.f, false};
    ImGui::LogToBuffer(0);
    s.panel.draw(ctx);
    text = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  CHECK(text.find("Code   E-NUM") != text.npos);
  const auto rule = text.find("RAD_MONO_CAL");
  REQUIRE(rule != text.npos);
  CHECK(text.substr(rule).starts_with("RAD_MONO_CAL: bin 0"));
  CHECK(text.find("RAD_MONO_CAL", rule + 1) == text.npos);
}

TEST_CASE("Saved L0 and L1 reports open in an empty session and stay on their own side", "[gui_results][results_panel]") {
  Screen screen("saved_report_a");
  const auto b = grt::write_sample_run(grt::fresh_dir("saved_report_b"), {.n_targets = 3, .tracks = false});
  auto manifest = sim::serial::parse_json(b.manifest);
  REQUIRE(manifest.ok);
  manifest.value.find("log")->set("level", sim::serial::Value::string("L0"));
  std::string bytes;
  REQUIRE(sim::serial::write_json(manifest.value, bytes).ok());
  grt::write_file(b.dir / "manifest.json", bytes);
  grt::write_file(b.dir / "DONE", "status=OK\nresult_hash=" + b.result_hash + "\nmanifest_sha256=" +
                                  replay::sha256_hex(bytes) + "\n");
  auto archived = ResultsPanel(view_model_run_folder());
  std::string path = grt::to_utf8(screen.run.dir);
  auto show = [&] {
    ViewModel vm = screen.view(GuiState::EMPTY, false);
    vm.run_folder = path;
    screen.ui.frame([&] {
      PanelContext ctx{vm, screen.str, screen.act, ScreenId::RESULTS};
      ctx.read_only_report = true;
      archived.draw(ctx);
    });
  };
  show();
  REQUIRE(archived.model().tracks());
  CHECK(archived.model().header().log_level == "L1");
  path = grt::to_utf8(b.dir);
  show();
  CHECK(archived.model().header().log_level == "L0");
  REQUIRE(archived.model().targets());
  CHECK(archived.model().targets()->rows() == 3);
  CHECK_FALSE(archived.model().tracks());
  CHECK(screen.act.events.empty());
}

TEST_CASE("The summary opens Target outcomes and excluded aircraft can be selected without a primary track",
          "[gui_results][results_panel]") {
  Screen s("report_headline");
  s.frames(3);
  auto* window = ImGui::FindWindowByName("screen");
  REQUIRE(window);
  ImGui::ActivateItemByID(window->GetID("Open in Target outcomes"));
  s.frames(2);
  REQUIRE(s.panel.cause_filter() == kFailuresFilter);
  s.panel.set_cause_filter(kExcludedFilter);
  REQUIRE(s.panel.cause_filter() == kExcludedFilter);
  s.frames(3);
  const auto table = grt::child_window_pos("##targets");
  REQUIRE(table);
  s.ui.mouse_at(table->x + 30, table->y + 30);
  s.frame();
  s.ui.mouse_button(true);
  s.frame();
  s.ui.mouse_button(false);
  s.frame();
  CHECK(s.act.selections == 1);
  CHECK(s.act.tracks.empty());
  // Radar observations still permit the scored row without selecting a truth object.
  CHECK(s.act.targets.empty());
}

TEST_CASE("Selecting one lifetime retains both never-confirmed aircraft in the export preview",
          "[gui_results][results_panel][export]") {
  Screen s("filtered_export_preview");
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  s.frames(2);
  s.panel.set_cause_filter(0);
  s.panel.show_tab(ResultsTab::BANDS);
  s.frames(3, GuiState::FINISHED, true);
  const auto top = grt::child_window_pos("##bands");
  REQUIRE(top);
  s.ui.mouse_at(top->x + 160, top->y + 8);
  s.frame(GuiState::FINISHED, true);
  s.ui.mouse_button(true);
  s.frame(GuiState::FINISHED, true);
  s.ui.mouse_button(false);
  s.frame(GuiState::FINISHED, true);
  REQUIRE(s.act.targets == std::vector<std::int64_t>{65536});
  s.ui.mouse_at(-100, -100);
  for (const auto key : {ImGuiKey_DownArrow, ImGuiKey_Enter}) {
    ImGui::GetIO().AddKeyEvent(key, true);
    s.frame(GuiState::FINISHED, true);
    ImGui::GetIO().AddKeyEvent(key, false);
    s.frames(2, GuiState::FINISHED, true);
  }
  REQUIRE(s.act.targets == std::vector<std::int64_t>{65543});
  s.with_ctx(GuiState::FINISHED, true, [&](PanelContext& ctx) { s.panel.export_series(ctx); });
  REQUIRE(s.panel.export_pending());
  s.frames(2, GuiState::FINISHED, true);
  std::string text;
  s.ui.frame([&] {
    const auto view = s.view(GuiState::FINISHED, true);
    PanelContext ctx{view, s.str, s.act, ScreenId::RESULTS, 1.f, false};
    ImGui::LogToBuffer(0);
    s.panel.draw(ctx);
    text = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  CHECK(text.find("2 (filter: Never confirmed)") != text.npos);
  CHECK(text.find("Never confirmed") != text.npos);
  CHECK(text.find("COVERED_TARGETS.csv") != text.npos);
  CHECK(text.find("TRACKED_TARGETS.json") != text.npos);
}

TEST_CASE("A damaged completion marker leaves readable rows but cannot verify the report or publish exports",
          "[gui_results][results_panel][files]") {
  Screen s("damaged_marker");
  grt::write_file(s.run.dir / "DONE", "status=OK\nresult_hash=invalid\n");
  s.frames(3, GuiState::FINISHED, true);
  CHECK_FALSE(s.panel.comparable());
  REQUIRE(s.panel.model().targets());
  CHECK(s.panel.model().targets()->rows() == 14);
  s.with_ctx(GuiState::FINISHED, true, [&](PanelContext& ctx) { s.panel.export_series(ctx); });
  CHECK_FALSE(s.panel.export_pending());
}

TEST_CASE("An unsaved stop presents its retained time and reason and clears the previous report",
          "[gui_results][results_panel][terminal]") {
  Screen s("unsaved_stop");
  s.frames(2);
  REQUIRE(s.panel.model().loaded());
  s.panel.has_saved_folder = false;
  SnapshotHeader header;
  header.stop = StopInfo{2'301'000, std::nullopt, "STOP_USER", "The operator stopped the run."};
  auto view = s.view(GuiState::ABORTED, false);
  view.head = &header;
  std::string text;
  s.ui.frame([&] {
    PanelContext ctx{view, s.str, s.act, ScreenId::RESULTS, 1.f, false};
    ImGui::LogToBuffer(0);
    s.panel.draw(ctx);
    text = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  CHECK(text.find("No run folder was saved") != text.npos);
  CHECK(text.find("2.301") != text.npos);
  CHECK(text.find("The operator stopped the run.") != text.npos);
  CHECK(text.find("Copy result hash") == text.npos);
  CHECK(text.find("Export displayed series") == text.npos);
  CHECK_FALSE(s.panel.model().loaded());
}

TEST_CASE("A terminal failure without a snapshot identifies the known cause and surviving staging output",
          "[gui_results][results_panel][terminal]") {
  Screen screen("terminal_without_snapshot");
  screen.panel.has_saved_folder = false;
  const auto destination = screen.run.dir / "attempt";
  const std::string folder = grt::to_utf8(destination);
  RunOutcome outcome;
  RunInfo info;
  info.outcome = &outcome;
  auto view = screen.view(GuiState::ABORTED, false);
  view.run = &info;
  view.run_folder = folder;
  const auto check = [&](const char* expected) {
    std::string text;
    screen.ui.frame([&] {
      PanelContext ctx{view, screen.str, screen.act, ScreenId::RESULTS, 1.f, false};
      ImGui::LogToBuffer(0);
      screen.panel.draw(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    CHECK(text.find(expected) != text.npos);
    CHECK((text.find("Open temporary run folder") != text.npos) == (outcome.result.status == RunStatus::ABORT_IO));
  };
  SECTION("Resource abort") {
    outcome.result.status = RunStatus::ABORT_RESOURCE;
    check("The engine reached a resource limit.");
  }
  SECTION("Final marker collides with a directory") {
    outcome.result.status = RunStatus::ABORT_IO;
    std::filesystem::create_directories(screen.run.dir / "attempt.tmp" / "DONE");
    check("a folder named DONE stands where the completion file is written.");
  }
}
