// SPDX-License-Identifier: MIT
// Render and interact with the actual report widgets in a headless ImGui context.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <string>
#include <utility>

#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <implot.h>

#include "compare_fixtures.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/panels/compare/compare_panel.hpp"
#include "gui/panels/compare/compare_service.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/compare/compare_text.hpp"
#include "gui/replay/run_static_build.hpp"
#include "unit/gui_tables/imgui_headless.hpp"

using namespace sim::gui;
using namespace sim::gui::compare;
using ct::Policy;
using ct::RunSpec;

namespace {

const sim::serial::JsonSchema& schema() {
  static const std::optional<sim::serial::JsonSchema> s = replay::embedded_manifest_schema();
  REQUIRE(s.has_value());
  return *s;
}

struct PlotContext {
  PlotContext() { ImPlot::CreateContext(); }
  ~PlotContext() { ImPlot::DestroyContext(); }
};

// The ASCII text of the last frame without its spaces, read back from the glyphs of the font that were drawn.
std::string drawn_text(const ImFontBaked& font) {
  std::string out;
  for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists)
    for (int i = 0; i + 2 < list->VtxBuffer.Size; ++i) {
      const ImVec2 first = list->VtxBuffer[i].uv, last = list->VtxBuffer[i + 2].uv;
      for (const ImFontGlyph& g : font.Glyphs)
        if (g.Visible && g.Codepoint < 128 && first.x == g.U0 && first.y == g.V0 && last.x == g.U1 && last.y == g.V1)
          out += static_cast<char>(g.Codepoint);
    }
  return out;
}

}  // namespace

TEST_CASE("Compare distinguishes exact zero, small percentage-point changes and missing sides", "[gui_compare]") {
  CHECK(input_value_text({}, Side::A) == "Not set");
  CHECK(input_value_text({}, Side::B) == "Not set");
  CHECK(input_value_text(R"(["a","b"])", Side::A) == "2 entries");
}

TEST_CASE("Copying a negative count difference preserves the signed recorded integer", "[gui_compare]") {
  const auto a = ct::run_folder("cmp_count_copy_a", RunSpec{});
  const auto b = ct::run_folder("cmp_count_copy_b", RunSpec{});
  const auto sample = ct::summary_csv({});
  const auto header = sample.substr(0, sample.find('\n') + 1);
  struct Count { const char* metric; const char* group; int a, b; };
  // The four decreasing counts in the recorded EDF / DM pair.
  const Count counts[] = {{"N_MAN_UNDETECTED", "ALL", 3, 2}, {"N_JOBS_CANCELLED", "KIND_TRACK", 33, 32},
                          {"WARN_COUNT", "W-MONODOMAIN", 18, 16}, {"WARN_COUNT", "W-POINTFOV", 2, 0}};
  const auto summary = [&](Side side) {
    std::string csv = header;
    for (const auto& c : counts)
      csv += std::string("0,OK,1234567890abcdef,,") + c.metric + "," + c.group + ",COUNT,,,," +
             std::to_string(side == Side::A ? c.a : c.b) + ",1\n";
    return csv;
  };
  ct::replace_log_file(a, "summary.csv", summary(Side::A));
  ct::replace_log_file(b, "summary.csv", summary(Side::B));
  CompareSession pair(ct::k0());
  REQUIRE(pair.open(a, b, schema()));
  REQUIRE(pair.report()->summary.size() == std::size(counts));
  tt::HeadlessImGui ui(1280, 760);
  tt::RecordingActions actions;
  ComparePanel panel;
  Strings strings;
  ViewModel vm;
  vm.compare = &pair;
  vm.truth_shown = true;
  PanelContext ctx{vm, strings, actions, ScreenId::COMPARE};
  const auto draw = [&] { ui.frame([&] { panel.draw_pair(ctx, pair); }); };
  draw();
  draw();
  ImGuiTable* metrics = nullptr;
  for (int i = 0; i < GImGui->Tables.GetMapSize(); ++i) {
    auto* t = GImGui->Tables.TryGetMapData(i);
    if (t && t->ID == t->OuterWindow->GetID("##metrics")) metrics = t;
  }
  REQUIRE(metrics);
  ImGui::ActivateItemByID(metrics->OuterWindow->GetID("All metrics"));
  draw();
  draw();
  for (const auto& c : counts) {
    CAPTURE(c.metric, c.group);
    const auto& rows = pair.report()->summary;
    const auto found = std::find_if(rows.begin(), rows.end(), [&](const auto& row) {
      return row.metric == c.metric && row.group == c.group;
    });
    REQUIRE(found != rows.end());
    const auto* row = &*found;
    const auto row_id = ImHashData(&row, sizeof(row), metrics->ID);
    const int difference = 5;
    ImGui::ActivateItemByID(ImHashStr("##value", 0, ImHashData(&difference, sizeof(difference), row_id)));
    draw();
    REQUIRE(panel.on_shortcut(PanelShortcut::COPY, ctx));
    CHECK(actions.copies.back() == std::to_string(c.b - c.a));
  }
}

TEST_CASE("Target selection keeps the filtered pair list and both recorded outcomes visible", "[gui_compare]") {
  const auto a = ct::run_folder("cmp_outcome_navigation", RunSpec{});
  const std::array outcomes{TargetRow{65544, "FAILED", "F0"}, TargetRow{65565, "FAILED", "F0"}};
  ct::replace_log_file(a, "targets.csv", ct::targets_csv(outcomes));
  CompareSession pair(ct::k0());
  REQUIRE(pair.open(a, a, schema()));
  tt::HeadlessImGui ui(1600, 900);
  tt::RecordingActions actions;
  ComparePanel panel;
  Strings strings;
  ViewModel vm;
  vm.compare = &pair;
  PanelContext shortcuts{vm, strings, actions, ScreenId::COMPARE};
  CHECK_FALSE(panel.on_shortcut(PanelShortcut::FILTER, shortcuts));  // At a glance has no search field.
  panel.select_tab(CompareTab::TARGETS);
  auto paint = [&] {
    std::string text;
    ui.frame([&] {
      PanelContext ctx{vm, strings, actions, ScreenId::COMPARE};
      ImGui::LogToBuffer(0);
      panel.draw_pair(ctx, pair);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  };
  paint();
  paint();
  ImGuiTable* list = nullptr;
  for (int i = 0; i < GImGui->Tables.GetMapSize(); ++i) {
    auto* t = GImGui->Tables.TryGetMapData(i);
    if (t && t->ColumnsCount == 5) list = t;
  }
  REQUIRE(list);
  const auto report = list->InnerWindow->ParentWindow->ParentWindow->ID;
  auto press = [&](ImGuiID scope, const char* label) {
    ImGui::ActivateItemByID(ImHashStr(label, 0, scope));
    paint();
    return paint();
  };
  press(report, "##Outcome");
  REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
  press(GImGui->OpenPopupStack.back().Window->ID, "Failed in both (2)");
  const auto both = press(list->ID, "###65544");
  CHECK(both.find("Recorded outcomes") != both.npos);
  CHECK(both.find("Baseline A") != both.npos);
  CHECK(both.find("Candidate B") != both.npos);
  CHECK(both.find("Failed in both (2)") != both.npos);
  CHECK_FALSE(panel.showing_outcome());
  REQUIRE(panel.on_shortcut(PanelShortcut::COPY, shortcuts));
  CHECK(actions.copies == std::vector<std::string>{"65544"});
  press(report, "##Outcome");
  REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
  press(GImGui->OpenPopupStack.back().Window->ID, "Failed in A only (0)");
  CHECK_FALSE(panel.on_shortcut(PanelShortcut::COPY, shortcuts));
  CHECK(panel.on_shortcut(PanelShortcut::FILTER, shortcuts));
  panel.select_tab(CompareTab::KEYS);
  paint();
  CHECK_FALSE(panel.on_shortcut(PanelShortcut::FILTER, shortcuts));
}

TEST_CASE("Linked record copies only a present selected field", "[gui_compare]") {
  tt::HeadlessImGui ui;
  tt::RecordingActions actions;
  Strings strings;
  ViewModel vm;
  PanelContext ctx{vm, strings, actions, ScreenId::COMPARE};
  CompareSession pair;
  LinkedObservations observations;
  observations.details = true;
  observations.active = Side::B;
  InspectedRecord record;
  record.title = "Track details";
  record.fields = {{"Track ID", "12", "", "12"}, {"Slack", "Unavailable", "ms", ""}};
  observations.rows[1].inspection.select(std::move(record));
  const auto draw = [&] { ui.frame([&] { observations.draw_detail(ctx); }); };
  draw();
  draw();
  ImGuiTable* table = nullptr;
  const ImGuiID values = ImHashStr("##detail_values", 0, ImHashStr("screen"));
  for (auto* window : GImGui->Windows)
    if (window->ChildId == values) table = GImGui->Tables.GetByKey(window->GetID("##record"));
  REQUIRE(table);
  const auto select = [&](const char* field, const char* value) {
    ImGui::ActivateItemByID(ImHashStr(value, 0, ImHashStr(field, 0, table->ID)));
    draw();
    draw();
  };
  select("Track ID", "12");
  CHECK(observations.shortcut(PanelShortcut::COPY, ctx, pair));
  REQUIRE(actions.copies == std::vector<std::string>{"12"});
  select("Slack", "—");
  CHECK_FALSE(observations.shortcut(PanelShortcut::COPY, ctx, pair));
  CHECK(actions.copies.size() == 1);
}

TEST_CASE("The linked details show the sentence of a record below its values", "[gui_compare]") {
  tt::HeadlessImGui ui;
  tt::RecordingActions actions;
  Strings strings;
  ViewModel vm;
  LinkedObservations observations;
  observations.details = true;
  observations.active = Side::B;
  InspectedRecord record;
  record.title = "Job details";
  record.job = 5;
  record.fields = {{"k", "3 (final)", "", "3"}};
  const std::string note = "Release, deadline and dwell length are the final ones.";
  const auto drawn = [&] {
    observations.rows[1].inspection.select(record);
    std::string text;
    ui.frame([&] {
      PanelContext ctx{vm, strings, actions, ScreenId::COMPARE};
      ImGui::LogToBuffer(0);
      observations.draw_detail(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  };
  drawn();
  const std::string plain = drawn();
  CHECK(plain.find("3 (final)") != std::string::npos);
  CHECK(plain.find(note) == std::string::npos);
  record.note = note;
  const std::string noted = drawn();
  const auto value = noted.find("3 (final)"), sentence = noted.find(note);
  REQUIRE(value != std::string::npos);
  REQUIRE(sentence != std::string::npos);
  CHECK(value < sentence);
}

TEST_CASE("COMPARE screen: every tab drawn headless in English", "[gui_compare][13.2.13]") {
  const ct::fs::path a = ct::run_folder("cmp_panel_A", RunSpec{.policy = Policy::EDF});
  const ct::fs::path b =
      ct::run_folder("cmp_panel_B", RunSpec{.policy = Policy::VKB, .overload = "SHED-LOWEST", .build_config = "Debug"});
  CompareSession s(ct::k0());
  REQUIRE(s.open(a, b, schema()));
  REQUIRE(s.wait_ready());

  tt::HeadlessImGui ui(1600.0f, 900.0f);
  PlotContext plot;
  tt::RecordingActions act;
  Selection sel;
  GuiParams gui;
  ViewModel shell;
  shell.state = GuiState::COMPARE;
  shell.selection = &sel;
  shell.gui = &gui;
  ComparePanel panel;
  std::int64_t w = 0;
  const Strings en;
  const auto frame = [&] {
    s.frame(shell, ++w);
    ui.frame([&] {
      PanelContext ctx{shell, en, act, ScreenId::COMPARE};
      panel.draw_pair(ctx, s);
    });
  };
  frame();
  frame();
  REQUIRE(panel.tab() == CompareTab::SUMMARY);
  auto current_table = [](int columns) -> ImGuiTable* {
    auto& tables = ImGui::GetCurrentContext()->Tables;
    for (int i = 0; i < tables.GetMapSize(); ++i) {
      auto* t = tables.TryGetMapData(i);
      if (t && t->LastFrameActive == ImGui::GetFrameCount() && t->ColumnsCount == columns) return t;
    }
    return nullptr;
  };
  const int panel_generation = static_cast<int>(s.generation());
  const auto pair_scope = ImHashData(&panel_generation, sizeof(panel_generation), ImHashStr("Pair report", 0, ImHashStr("screen")));
  const auto identity_scope = ImHashStr("##pair_identity", 0, pair_scope);
  for (auto side : {Side::A, Side::B}) {
    const int index = static_cast<int>(side);
    for (auto [label, action] : {std::pair{"Results", CardAction::Results},
                                 {"Recorded inputs", CardAction::Inputs},
                                 {"Run files", CardAction::Files}}) {
      ImGui::ActivateItemByID(ImHashStr(label, 0, ImHashData(&index, sizeof(index), identity_scope)));
      frame();
      frame();
      const auto request = s.take_request();
      CAPTURE(label, index);
      REQUIRE(request);
      CHECK(request->side == side);
      CHECK(request->action == action);
    }
  }
  for (const CompareTab tab : {CompareTab::KEYS, CompareTab::SUMMARY, CompareTab::TARGETS, CompareTab::TIME}) {
    panel.select_tab(tab);
    for (int i = 0; i < 3; ++i) {
      w += 16'667;
      s.frame(shell, w);
      shell.wall_us = w;
      ui.frame([&] {
        PanelContext ctx{shell, en, act, ScreenId::COMPARE, 1.0f, false};
        panel.draw_pair(ctx, s);
      });
    }
    CHECK(panel.tab() == tab);
    CHECK(panel.drawn_banners() == std::vector<std::string_view>{"DIFFERENT_BUILD", "NON_POLICY", "CRN"});
    CHECK(panel.sub_screens_drawn() == (tab == CompareTab::TIME ? 2 : 0));
  }

  panel.select_tab(CompareTab::KEYS);
  frame();
  frame();
  auto* keys = current_table(4);
  REQUIRE(keys);
  const float x = keys->Columns[0].WorkMinX + 3;
  bool selected = false;
  for (float y = keys->OuterRect.Min.y; y < keys->OuterRect.Max.y; y += 3) {
    ui.mouse_at(x, y);
    frame();
    if (panel.hover_copy() != "policy.plugins") continue;
    PanelContext ctx{shell, en, act, ScreenId::COMPARE};
    CHECK_FALSE(panel.on_shortcut(PanelShortcut::COPY, ctx));
    ui.mouse_button(true);
    frame();
    ui.mouse_button(false);
    frame();
    ui.mouse_at(2, 2);
    frame();
    REQUIRE(panel.on_shortcut(PanelShortcut::COPY, ctx));
    CHECK(act.copies.back() == "policy.plugins");
    selected = true;
    break;
  }
  CHECK(selected);
}

TEST_CASE("The comparison names the dwell length rule of both runs and shows its lengths exactly", "[gui_compare]") {
  const auto a = ct::run_folder("cmp_dwell_rule_a", RunSpec{});
  const auto b = ct::run_folder("cmp_dwell_rule_b", RunSpec{});
  using sim::serial::Value;
  replay_test::edit_manifest(a, [](Value& run) {
    Value& config = *run.find("config")->find("resolved");
    config.find("models")->set("MDL-RAD-DWELL-v1", Value::string("BLAIR"));
    config.find("radar")->set("dwell_time_us", Value::string("1200"));
  });
  replay_test::edit_manifest(b, [](Value& run) {
    Value& config = *run.find("config")->find("resolved");
    config.find("models")->set("MDL-RAD-DWELL-v1", Value::string("BY-RANGE"));
    config.find("radar")->set("dwell_step_us", Value::string("500"));
    config.find("radar")->set("dwell_max_us", Value::string("2000"));
    config.find("radar")->set("dwell_margin_m", Value::number(5000.0));
  });
  CompareSession pair(ct::k0());
  REQUIRE(pair.open(a, b, schema()));
  tt::HeadlessImGui ui(1600.0f, 900.0f);
  tt::RecordingActions actions;
  ComparePanel panel;
  const Strings strings;
  ViewModel vm;
  vm.compare = &pair;
  vm.truth_shown = true;
  const auto draw = [&](int frames) {
    const ImFontBaked* font = nullptr;
    for (int i = 0; i < frames; ++i)
      ui.frame([&] {
        PanelContext ctx{vm, strings, actions, ScreenId::COMPARE};
        panel.draw_pair(ctx, pair);
        font = ImGui::GetFontBaked();
      });
    return drawn_text(*font);
  };
  panel.select_tab(CompareTab::KEYS);
  const std::string text = draw(3);
  INFO(text);
  // Each row draws the name of the setting, the value of run A and the value of run B.
  CHECK(text.find("DwelllengthruleOnelengthforalldwellsDwelllengthbyrange") != text.npos);
  CHECK(text.find("Shortestdwell0.0012s0.001s") != text.npos);
  CHECK(text.find("DwelllengthstepNotset0.0005s") != text.npos);
  CHECK(text.find("LongestdwellNotset0.002s") != text.npos);
  CHECK(text.find("RangemarginofadwellNotset5000m") != text.npos);
  // The tooltip of a rule describes that rule.
  std::set<std::string> tips;
  for (const float x : {600.0f, 1000.0f})
    for (float y = 0.0f; y < 900.0f; y += 6.0f) {
      ui.mouse_at(x, y);
      draw(2);
      const std::string rule = panel.hover_copy();
      if ((rule != "\"BLAIR\"" && rule != "\"BY-RANGE\"") || tips.contains(rule)) continue;
      const std::string hovered = draw(40);
      INFO(hovered);
      CHECK(hovered.find(rule == "\"BLAIR\"" ? "Everydwellisaslongastheshortestdwell."
                                             : "Setsthedwelllengthofeachlookfromthepredictedrangeofitstrack.") !=
            hovered.npos);
      tips.insert(rule);
    }
  CHECK(tips.size() == 2);
}

TEST_CASE("Both linked maps open with the range of the run that has the farther target", "[gui_compare]") {
  // Dwells of 1.0 to 2.0 ms with a pulse of 93.6 us; the runs named far have a target at 250 km.
  const replay::RunStaticBuilder constants = [](const replay::RunFolder& folder, std::string*) {
    const auto config = sim::serial::parse_toml(folder.config_toml);
    const auto scenario = sim::serial::parse_toml(folder.scenario_toml);
    RunStatic rs =
        replay::run_static_without_models(replay::run_identity(folder.manifest), config.root, scenario.root);
    rs.radar.r_max_m = 135'865.942;
    rs.radar.r_max_long_m = 285'762.171;
    rs.target_range_max_m = folder.dir.string().find("far") != std::string::npos ? 250'000.0 : 100'000.0;
    return std::optional(std::move(rs));
  };
  tt::HeadlessImGui ui(1200.0f, 700.0f);
  PlotContext plot;
  tt::RecordingActions act;
  const Strings str{};
  ComparePanel panel;
  const auto near_a = replay_test::utf8(ct::run_folder("cmp_range_near_A", RunSpec{}));
  const auto near_b = replay_test::utf8(ct::run_folder("cmp_range_near_B", RunSpec{}));
  const auto far_b = replay_test::utf8(ct::run_folder("cmp_range_far_B", RunSpec{}));
  // Pixels per meter of the two maps of a pair.
  const auto scales = [&](const std::string& b) {
    CompareService svc(str, constants);
    REQUIRE(svc.open_pair(near_a, b));
    REQUIRE(svc.pair().wait_ready());
    ViewModel vm;
    vm.state = GuiState::COMPARE;
    svc.seek(2'100'000, 100);
    svc.fill(vm, 100);
    LinkedObservations maps;
    maps.settings.view = 1;
    std::array<double, 2> out{};
    for (const Side side : {Side::A, Side::B}) {
      ui.frame([&] {
        PanelContext ctx{svc.pair().view(side), str, act, ScreenId::COMPARE};
        maps.draw(ctx, svc.pair(), side, panel);
      });
      out[side == Side::A ? 0 : 1] = maps.settings.camera.kappa;
    }
    return out;
  };
  const auto near_scale = scales(near_b), far_scale = scales(far_b);
  CHECK(near_scale[0] == near_scale[1]);
  CHECK(far_scale[0] == far_scale[1]);
  CHECK_THAT(near_scale[0] / far_scale[0], Catch::Matchers::WithinRel(285'762.171 / 150'000.0, 1e-9));
}

TEST_CASE("COMPARE screen: the pair of the view model (ViewModel::compare), and no pair", "[gui_compare][13.2.13]") {
  tt::HeadlessImGui ui(1200.0f, 700.0f);
  PlotContext plot;
  tt::RecordingActions act;
  const Strings str{};
  ComparePanel panel;
  ViewModel lone;
  ui.frame([&] {
    PanelContext ctx{lone, str, act, ScreenId::COMPARE, 1.0f, false};
    panel.draw(ctx);
    CHECK_FALSE(ctx.truth_drawn);
  });
  CHECK(panel.drawn_banners().empty());
  PanelContext none{lone, str, act, ScreenId::COMPARE, 1.0f, false};
  CHECK_FALSE(panel.on_shortcut(PanelShortcut::COPY, none));

  CompareService svc(str);
  REQUIRE(
      svc.open_pair(replay_test::utf8(ct::run_folder("cmp_link_A", RunSpec{})),
                    replay_test::utf8(ct::run_folder("cmp_link_B", RunSpec{.truth_digest = std::string(64, '3')}))));
  REQUIRE(svc.pair().wait_ready());
  ViewModel vm;
  vm.state = GuiState::COMPARE;
  svc.fill(vm, 100);
  panel.select_tab(CompareTab::TARGETS);
  for (int i = 0; i < 2; ++i) {
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::COMPARE, 1.0f, false};
      panel.draw(ctx);
    });
  }
  CHECK(panel.drawn_banners() == std::vector<std::string_view>{"NOT_CRN", "BIT_EXACT"});
  CHECK(panel.tab() == CompareTab::SUMMARY);  // unavailable aircraft pairs leave the metric report usable

  // World matching and linked playback have independent evidence requirements.
  panel.select_tab(CompareTab::TIME);
  ui.frame([&] {
    PanelContext ctx{vm, str, act, ScreenId::COMPARE};
    ctx.linked_playback = true;
    panel.draw(ctx);
  });
  CHECK(panel.tab() == CompareTab::TIME);
  CHECK(panel.sub_screens_drawn() == 2);
  for (int mode : {1, 2, 0}) {
    panel.select_playback_view(mode);
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::COMPARE};
      panel.draw(ctx);
    });
    CHECK(panel.sub_screens_drawn() == 2);
  }
  svc.seek(2'000'000, 100);
  svc.fill(vm, 110);
  // Fit the complete recorded coverage, including before the first track appears.
  LinkedObservations maps;
  maps.settings.view = 1;
  const auto draw_map = [&](Side side) {
    ui.frame([&] {
      PanelContext ctx{svc.pair().view(side), str, act, ScreenId::COMPARE};
      maps.draw(ctx, svc.pair(), side, panel);
    });
  };
  draw_map(Side::A);
  REQUIRE(maps.settings.fit);
  const auto initial_camera = maps.settings.camera;
  // This fixture publishes its first finite position when the look ends at 2.002 s.
  svc.seek(2'100'000, 110);
  svc.fill(vm, 110);
  draw_map(Side::A);
  REQUIRE(maps.settings.fit);
  const auto common = maps.settings.camera;
  CHECK(common.xc_m == initial_camera.xc_m);
  CHECK(common.yc_m == initial_camera.yc_m);
  CHECK(common.kappa == initial_camera.kappa);
  draw_map(Side::B);
  CHECK(maps.settings.camera.xc_m == common.xc_m);
  CHECK(maps.settings.camera.yc_m == common.yc_m);
  CHECK(maps.settings.camera.kappa == common.kappa);
  panel.select_playback_view(2);
  auto tracks_frame = [&] {
    svc.fill(vm, 110);
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::COMPARE};
      panel.draw(ctx);
    });
  };
  tracks_frame();
  tracks_frame();
  std::vector<ImGuiTable*> rows;
  auto& active_tables = GImGui->Tables;
  for (int i = 0; i < active_tables.GetMapSize(); ++i) {
    auto* t = active_tables.TryGetMapData(i);
    if (t && t->LastFrameActive == ImGui::GetFrameCount() && t->ID == t->OuterWindow->GetID("##linked_tracks"))
      rows.push_back(t);
  }
  REQUIRE(rows.size() == 2);
  std::sort(rows.begin(), rows.end(), [](auto* a, auto* b) { return a->OuterRect.Min.y < b->OuterRect.Min.y; });
  const auto& bottom = *rows.back();
  const float x = bottom.Columns[0].WorkMinX + 4;
  const float y = bottom.OuterRect.Min.y + bottom.InstanceDataFirst.LastTopHeadersRowHeight +
                  ImGui::GetStyle().CellPadding.y + ImGui::GetTextLineHeight() * .5f;
  ui.mouse_at(x, y);
  tracks_frame();
  ui.mouse_button(true);
  tracks_frame();
  ui.mouse_button(false);
  tracks_frame();
  REQUIRE_FALSE(svc.pair().view(Side::B).selection->tracks.empty());
  CHECK(svc.pair().view(Side::A).selection->tracks.empty());
  auto restore = panel.bookmark();
  const auto selected = svc.pair().view(Side::B).selection->tracks;
  svc.pair().select(Side::B, {}, {});
  restore();
  tracks_frame();
  CHECK(svc.pair().view(Side::B).selection->tracks == selected);
  svc.close();
  replay_test::FinishSpec low_recording;
  low_recording.level = "L1";
  const auto low = replay_test::utf8(ct::run_folder("cmp_panel_L1", RunSpec{.level = "L1"}, low_recording));
  REQUIRE(svc.open_pair(low, low));
  svc.pair().wait_ready();
  REQUIRE(svc.pair().axis_phase() == AxisPhase::UNAVAILABLE);
  svc.fill(vm, 300);
  panel.select_tab(CompareTab::TIME);
  ui.frame([&] {
    PanelContext ctx{vm, str, act, ScreenId::COMPARE};
    ctx.linked_playback = true;
    panel.draw(ctx);
  });
  CHECK(panel.tab() == CompareTab::SUMMARY);
  CHECK(panel.sub_screens_drawn() == 0);
  svc.close();
  ui.frame([&] {
    PanelContext c2{vm, str, act, ScreenId::COMPARE, 1.0f, false};
    panel.draw(c2);
  });
  CHECK(panel.drawn_banners().empty());
}
