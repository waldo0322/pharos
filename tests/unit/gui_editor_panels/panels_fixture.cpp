// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/panels_fixture.cpp: see panels_fixture.hpp.
#include "unit/gui_editor_panels/panels_fixture.hpp"

#include <catch2/catch_test_macros.hpp>

namespace eptest {

void LinkedActions::raise(GuiEvent e, const UserEventArgs& a) {
  events.push_back(e);
  args.push_back(a);
  if (apply_ && editor_ != nullptr && e == GuiEvent::EDIT_VALUE) editor_->edit(a);  // rows 5 and 10
}

sim::gui::editor_panels::EditorScreens LinkedActions::editor_screens() {
  sim::gui::editor_panels::EditorScreens s;
  s.editor = editor_;
  s.registry = &test_registry();
  s.schema = &schema();
  s.template_folder = template_folder;
  return s;
}

HeadlessUi::HeadlessUi(float width, float height) {
  ctx_ = ImGui::CreateContext();
  plot_ = ImPlot::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(width, height);
  io.DeltaTime = 1.0f / 60.0f;
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;  // the atlas builds on demand; no texture is uploaded
  io.Fonts->AddFontDefault();
}

HeadlessUi::~HeadlessUi() {
  ImPlot::DestroyContext(plot_);
  ImGui::DestroyContext(ctx_);
}

void HeadlessUi::frame(const std::function<void()>& body) {
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
  ImGui::Begin("screen", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);
  body();
  ImGui::End();
  ImGui::Render();
}

void HeadlessUi::click(float x, float y, const std::function<void()>& body) {
  mouse_at(x, y);
  frame(body);
  ImGui::GetIO().AddMouseButtonEvent(0, true);
  frame(body);
  ImGui::GetIO().AddMouseButtonEvent(0, false);
  frame(body);
}

fs::path own_root(std::string_view name) {
  const fs::path root = scratch(name);
  fs::create_directories(root / "presets");
  fs::create_directories(root / "scenarios");
  for (const auto& e : fs::directory_iterator(repo_root() / "presets")) {
    fs::copy_file(e.path(), root / "presets" / e.path().filename());
  }
  return root;
}

ed::EditorConfig config_at(const fs::path& root) {
  ed::EditorConfig c = editor_config();
  c.deploy_root = root;
  return c;
}

void open_settled(ed::EditorService& e, const fs::path& file, std::int64_t& wall_us) {
  REQUIRE(e.open(utf8(file)));
  (void)validation_done(settle(e, wall_us));
}

void apply_settled(ed::EditorService& e, std::int64_t& wall_us) {
  e.edit(UserEventArgs{});
  (void)validation_done(settle(e, wall_us));
}

namespace {

// TV-SCN-012 #20: the arc at 150 km, beyond the receive window of the one dwell length, without turns.
void edit_row_20(std::string& s) {
  replace(s, "[models]\n", "[models]\nMDL-RAD-DWELL-v1 = \"BLAIR\"\n");
  replace(s, "arc.slant_range_m = 90_000.0", "arc.slant_range_m = 150_000.0");
  replace(s, "arc.alt_m = 5000.0", "arc.alt_m = 3000.0");
  s.erase(s.find("arc.turns = ["));
  s += "arc.turns = []\n";
}

}  // namespace

std::vector<Tv012Row> tv012_s1_s3_rows() {
  // CH10 TV-SCN-012 rows; stages from the 10.5.2 rule table, paths from the rows' keys (#17: the meta.presets path of
  // CFG_PRESET_NOT_FOUND, src/core/config/resolve.cpp).
  using M = std::vector<Tv012Message>;
  using S = cfg::Stage;
  const auto append = [](std::string t) { return [t](std::string& s) { s += t; }; };
  return {
      {"7", [](std::string& s) { replace(s, "dwells = 2 ", "dwells = 3.0 "); }, {},
       M{{S::kS1, "CFG_TYPE", "track_class.aircraft.dwells"}}},
      {"8", append("\n[radar_control]\npfa_lin = 1\n"), {}, M{{S::kS1, "CFG_RANGE", "radar_control.pfa_lin"}}},
      {"9", [](std::string& s) { replace(s, "end_us = 180_000_000", "end_us = 0xABA9500"); }, {}, M{}},
      {"10",
       [](std::string& s) {
         replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\n\"MDL-RAD-LOOKCOMB-v1\" = \"NCI\"");
       },
       {}, M{}},
      {"11", append("\n[radar]\npfa_lin = 1e-6\n"), {}, M{{S::kS1, "CFG_UNKNOWN_KEY", "radar.pfa_lin"}}},
      {"12", [](std::string& s) { replace(s, "format_version = \"1.0\"", "format_version = \"2.0\""); }, {},
       M{{S::kS1, "CFG_FORMAT_VERSION", "meta.format_version"}}},
      {"13", [](std::string& s) { replace(s, "period_us = [1_000_000]", "period_us = [50_000]"); }, {},
       M{{S::kS1, "CFG_REVISIT_MIN", "alg.edf.aircraft.period_us"}}},
      {"14",
       [](std::string& s) {
         replace(s, "dwells = 2 ", "dwells = 6 ");
         replace(s, "k = [2]", "k = [6]");
       },
       {}, M{{S::kS1, "CFG_RANGE", "track_class.aircraft.dwells"}, {S::kS1, "CFG_RANGE", "alg.edf.aircraft.k"}}},
      {"16",
       [](std::string& s) {
         replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"EXPERIMENT\"\npresets = [\"blair96_radar\"]");
       },
       [](const fs::path& root) {
         std::string p = read_text(root / "presets" / "blair96_radar.toml");
         p += "\n[[target]]\nname = \"x\"\nkind = \"AIRCRAFT-ARC\"\n";
         write_text(root / "presets" / "blair96_radar.toml", p);
       },
       M{{S::kS1, "CFG_SECTION_NOT_ALLOWED", "", "preset:blair96_radar"}}},
      {"17",
       [](std::string& s) {
         replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"EXPERIMENT\"\npresets = [\"no_such_preset\"]");
       },
       {}, M{{S::kS1, "CFG_PRESET_NOT_FOUND", "meta.presets"}}},
      {"20", edit_row_20, {}, M{}},
  };
}

std::vector<Tv012Row> tv012_s3_rows() {
  // CH10 TV-SCN-012: #20 SCN_SPAWN_COVERAGE, SCN_NEVER_COVERED and W-NOCUE (rule SCN_NOCUE); #21 W-SPAWNOUT (rule
  // SCN_SPAWN_COVERAGE with spawn_outside_ok = true), SCN_NEVER_COVERED and W-NOCUE; #22 SCN_TEMPLATE. S2 passes in all
  // three, so these are all their messages.
  using M = std::vector<Tv012Message>;
  const auto target = [](std::string rule) {
    return Tv012Message{cfg::Stage::kS3, std::move(rule), "target[t1]", "target[t1].name"};
  };
  return {
      {"20", edit_row_20, {}, M{target("SCN_SPAWN_COVERAGE"), target("SCN_NEVER_COVERED"), target("SCN_NOCUE")}},
      {"21",
       [](std::string& s) {
         edit_row_20(s);
         replace(s, "spawn_us = 0", "spawn_us = 0\nspawn_outside_ok = true");
       },
       {}, M{target("SCN_SPAWN_COVERAGE"), target("SCN_NEVER_COVERED"), target("SCN_NOCUE")}},
      {"22", [](std::string& s) { replace(s, "t_on_us = 110_000_000", "t_on_us = 90_000_000"); }, {},
       M{target("SCN_TEMPLATE")}},
  };
}

}  // namespace eptest
