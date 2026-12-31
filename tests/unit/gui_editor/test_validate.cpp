// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/test_validate.cpp: TST-GUI-005 at model level: the validation loop of CH13 Algorithm 13.3
// (debounce, cancel, saved, H_file, H_in, file watch), REQ-GUI-008 / 036 / 037 on the TV-SCN-012 inputs, REQ-GUI-035,
// the edit lock of queued edits (REQ-GUI-006), and the editor rows of TV-GUI-005 Q1, Q2 and Q8 through the shell's
// state machine with the real editor service.
#include <limits>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <functional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "gui/editor/validate_loop.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/model/strings.hpp"
#include "unit/gui_editor/editor_test_util.hpp"

using namespace edtest;
using sim::gui::GuiState;

namespace {

// A deploy root of its own (presets/ copied from the tree) so that a test may change a preset on disk.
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

using Key = std::tuple<std::string, std::string, std::string, std::string>;  // class, rule, path, value
std::vector<Key> keys(const std::vector<cfg::Message>& m) {
  std::vector<Key> out;
  for (const cfg::Message& x : m) out.emplace_back(x.severity, x.rule, x.path, x.value);
  return out;
}

// --validate <file>: S0 - S2 of the file with M from the file and r = 0 (CH10 10.1.5).
std::vector<cfg::Message> validate_cli(const fs::path& file, const fs::path& root) {
  cfg::ResolveOptions o;
  o.deploy_root = root;
  o.plugins = test_plugins();
  const cfg::ResolveResult r =
      cfg::resolve_config(cfg::ScenarioInput{file, std::nullopt}, o, schema(), test_registry(), cfg::DiskFileSource());
  return {r.log.messages().begin(), r.log.messages().end()};
}

// One expected message of a TV-SCN-012 row: the stage of its rule (CH10 10.5.2 table), the rule and the path CH10
// gives (the row's key, or `-` for CFG_TOML_SYNTAX, 10.5.1); an empty path where CH10 names none.
struct Want {
  cfg::Stage stage = cfg::Stage::kS1;
  std::string rule;
  std::string path;
};

struct Tv012 {
  std::string id;
  std::function<void(std::string&)> edit;
  std::vector<Want> messages;  // the expected multiset of (stage, rule, path)
  bool s0 = false;
  std::function<void(const fs::path& root)> presets;  // edits of the deploy root's presets
};

// Every message matches one expected entry and every entry one message (a multiset comparison).
bool same_messages(const std::vector<cfg::Message>& got, std::vector<Want> want) {
  for (const cfg::Message& m : got) {
    const auto it = std::find_if(want.begin(), want.end(), [&m](const Want& w) {
      return w.stage == m.stage && w.rule == m.rule && (w.path.empty() || w.path == m.path);
    });
    if (it == want.end()) return false;
    want.erase(it);
  }
  return want.empty();
}

void append(std::string& s, std::string_view t) { s.append(t); }

}  // namespace

TEST_CASE("REQ-GUI-008, 036, 037 on the TV-SCN-012 inputs: S0 rows fail the open, the rest validate as --validate",
          "[gui_editor][validate][TV-SCN-012]") {
  // CH10 TV-SCN-012 rows; stages from the 10.5.2 rule table (S0 for the TOML-level rules), paths from the rows' keys.
  using R = std::vector<Want>;
  using S = cfg::Stage;
  const std::vector<Tv012> rows = {
      {"1", [](std::string& s) { s.insert(0, "\xEF\xBB\xBF"); }, R{{S::kS0, "CFG_BOM", ""}}, true, {}},
      {"2", [](std::string& s) { replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"EXPERIMENT\"\nwhen = 2026-10-23"); },
       R{{S::kS0, "CFG_FORBIDDEN_TYPE", "meta.when"}}, true, {}},
      {"3inf", [](std::string& s) { append(s, "\n[radar_control]\npfa_lin = inf\n"); },
       R{{S::kS0, "CFG_FORBIDDEN_TYPE", "radar_control.pfa_lin"}}, true, {}},
      {"3nan", [](std::string& s) { append(s, "\n[radar_control]\npfa_lin = nan\n"); },
       R{{S::kS0, "CFG_FORBIDDEN_TYPE", "radar_control.pfa_lin"}}, true, {}},
      {"3big", [](std::string& s) { append(s, "\n[radar_control]\npfa_lin = 1e400\n"); },
       R{{S::kS0, "CFG_FORBIDDEN_TYPE", "radar_control.pfa_lin"}}, true, {}},
      {"4", [](std::string& s) { replace(s, "end_us = 180_000_000", "end_us = 180_000_000\nend_us = 1"); },
       R{{S::kS0, "CFG_TOML_SYNTAX", "-"}}, true, {}},
      {"5", [](std::string& s) { replace(s, "[[target]]", "[target]\nname = \"x\"\n\n[[target]]"); },
       R{{S::kS0, "CFG_TOML_SYNTAX", "-"}}, true, {}},
      {"6", [](std::string& s) { replace(s, "master_seed = 1101", "master_seed = 9223372036854775808"); },
       R{{S::kS0, "CFG_TOML_SYNTAX", "-"}}, true, {}},
      {"7", [](std::string& s) { replace(s, "dwells = 2 ", "dwells = 3.0 "); },
       R{{S::kS1, "CFG_TYPE", "track_class.aircraft.dwells"}}, false, {}},
      {"8", [](std::string& s) { append(s, "\n[radar_control]\npfa_lin = 1\n"); },
       R{{S::kS1, "CFG_RANGE", "radar_control.pfa_lin"}}, false, {}},
      {"9", [](std::string& s) { replace(s, "end_us = 180_000_000", "end_us = 0xABA9500"); }, R{}, false, {}},
      {"10", [](std::string& s) {
         replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"", "MDL-RRM-SEARCH-v1 = \"NONE\"\n\"MDL-RAD-LOOKCOMB-v1\" = \"NCI\"");
       }, R{}, false, {}},
      {"11", [](std::string& s) { append(s, "\n[radar]\npfa_lin = 1e-6\n"); },
       R{{S::kS1, "CFG_UNKNOWN_KEY", "radar.pfa_lin"}}, false, {}},
      {"12", [](std::string& s) { replace(s, "format_version = \"1.0\"", "format_version = \"2.0\""); },
       R{{S::kS1, "CFG_FORMAT_VERSION", "meta.format_version"}}, false, {}},
      {"13", [](std::string& s) { replace(s, "period_us = [1_000_000]", "period_us = [50_000]"); },
       R{{S::kS1, "CFG_REVISIT_MIN", "alg.edf.aircraft.period_us"}}, false, {}},
      // Two S1 CFG_RANGE messages at distinct paths; S2 CFG_CROSS_KEY is not evaluated after an S1 E-CFG.
      {"14", [](std::string& s) {
         replace(s, "dwells = 2 ", "dwells = 6 ");
         replace(s, "k = [2]", "k = [6]");
       },
       R{{S::kS1, "CFG_RANGE", "track_class.aircraft.dwells"}, {S::kS1, "CFG_RANGE", "alg.edf.aircraft.k"}}, false, {}},
      {"16", [](std::string& s) {
         replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"EXPERIMENT\"\npresets = [\"blair96_radar\"]");
       }, R{{S::kS1, "CFG_SECTION_NOT_ALLOWED", ""}}, false,
       [](const fs::path& root) {
         std::string p = read_text(root / "presets" / "blair96_radar.toml");
         p += "\n[[target]]\nname = \"x\"\nkind = \"AIRCRAFT-ARC\"\n";
         write_text(root / "presets" / "blair96_radar.toml", p);
       }},
      {"17", [](std::string& s) {
         replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"EXPERIMENT\"\npresets = [\"no_such_preset\"]");
       }, R{{S::kS1, "CFG_PRESET_NOT_FOUND", "meta.presets"}}, false, {}},   // the path of src/core/config/resolve.cpp
      // #18 is a --set input (not a GUI input); #20 - #22 are S3 rows: they pass S0 - S2 here and are checked with the
      // stage-S3 adapter in test_world_preview.cpp.
      {"20", [](std::string& s) {
         replace(s, "[models]\n", "[models]\nMDL-RAD-DWELL-v1 = \"BLAIR\"\n");
         replace(s, "arc.slant_range_m = 90_000.0", "arc.slant_range_m = 150_000.0");
         replace(s, "arc.alt_m = 5000.0", "arc.alt_m = 3000.0");
         const auto a = s.find("arc.turns = [");
         s.erase(a);
         s += "arc.turns = []\n";
       }, R{}, false, {}},
  };
  int inputs = 0;
  for (const Tv012& row : rows) {
    INFO("TV-SCN-012 #" << row.id);
    ++inputs;
    const fs::path root = own_root("tv012_" + row.id);
    if (row.presets) row.presets(root);
    std::string text = read_text(scenario_file("scn_arc_single"));
    if (row.edit) row.edit(text);
    const fs::path file = root / "scenarios" / ("tv012_" + row.id + ".toml");
    write_text(file, text);
    ed::EditorService e(config_at(root));
    const std::vector<cfg::Message> cli = validate_cli(file, root);
    INFO("--validate:\n" << lines(cli));
    CHECK(same_messages(cli, row.messages));
    if (row.s0) {
      // 13.3a.2 row 2: S0 fails, the file is not opened; the open-failure list equals --validate.
      CHECK_FALSE(e.open(utf8(file)));
      CHECK(e.doc() == nullptr);
      CHECK(keys(e.open_failure()) == keys(cli));
      continue;
    }
    REQUIRE(e.open(utf8(file)));
    std::int64_t w = 0;
    const auto ev = settle(e, w);
    REQUIRE(e.last_validation() != nullptr);
    const std::vector<cfg::Message>& gui = e.last_validation()->messages;
    INFO("GUI:\n" << lines(gui));
    CHECK(keys(gui) == keys(cli));                 // REQ-GUI-036
    bool error = false;
    std::size_t with_path = 0;
    for (const cfg::Message& m : gui) {
      error = error || m.error();
      with_path += m.path != "-" ? 1 : 0;
    }
    CHECK(validation_done(ev).attrs.valid == !error);  // REQ-GUI-008: an E-CFG keeps EDIT (rows 8, 9)
    CHECK(validation_done(ev).attrs.saved);
    CHECK(e.highlighted_fields().size() == with_path);  // REQ-GUI-037
  }
  CHECK(inputs == 19);
}

TEST_CASE("Algorithm 13.3: H_in at VALIDATION_DONE(saved), Start check, file watch (REQ-GUI-035)",
          "[gui_editor][validate][REQ-GUI-035]") {
  const fs::path root = own_root("hin");
  const fs::path file = root / "scenarios" / "s.toml";
  write_text(file, read_text(scenario_file("scn_blair_t1")));
  ed::EditorService e(config_at(root));
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  auto ev = settle(e, w);
  const SystemEvent& done = validation_done(ev);
  CHECK(done.attrs.valid);
  CHECK(done.attrs.saved);
  CHECK_FALSE(e.hashes_match());  // no H_in before row 8
  e.record_h_in();
  CHECK(e.hashes_match());
  CHECK(e.config_hash().size() == 64);
  // H_in covers every preset read (blair96_geometry, blair96_radar) and the absent first-root candidates.
  const auto& files = e.last_validation()->files;
  CHECK(files.size() >= 3);
  // One byte of a preset changes on disk: Start goes to EDIT (row 12) and the watch raises FILES_CHANGED once.
  std::string p = read_text(root / "presets" / "blair96_geometry.toml");
  p += "\n";
  write_text(root / "presets" / "blair96_geometry.toml", p);
  CHECK_FALSE(e.hashes_match());
  std::vector<SystemEvent> step;
  e.poll(w += 1000, step);
  CHECK(step.size() == 1);
  CHECK(step.at(0).event == GuiEvent::FILES_CHANGED);
  step.clear();
  e.poll(w += 1000, step);
  CHECK(step.empty());
  // A preset that appears in the scenario folder changes the input set as well (CH10 10.1.2 first root).
  e.restart_validation();
  ev = settle(e, w);
  e.record_h_in();
  REQUIRE(e.hashes_match());
  fs::create_directories(root / "scenarios" / "presets");
  write_text(root / "scenarios" / "presets" / "blair96_geometry.toml",
             read_text(root / "presets" / "blair96_geometry.toml"));
  CHECK_FALSE(e.hashes_match());
}

TEST_CASE("Algorithm 13.3: dirty, unsaved positions, save conditions, own save raises nothing",
          "[gui_editor][validate]") {
  const fs::path root = own_root("dirty");
  const fs::path file = root / "scenarios" / "s.toml";
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "id = \"SCN-ARC-SINGLE\"", "id = \"SCN-USER-ARC\"");
  write_text(file, text);
  ed::EditorService e(config_at(root));
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  (void)settle(e, w);
  CHECK(e.comment_question_due(UserEventArgs{}));  // the opened file has comments (13.3.3)
  e.answer_comment_question();
  CHECK_FALSE(e.comment_question_due(UserEventArgs{}));

  e.edit(edit_args("radar_control.pfa_lin", "1"));  // TV-SCN-012 #8 through EDIT_VALUE
  CHECK(e.has_unsaved_edits());
  auto ev = settle(e, w);
  CHECK_FALSE(validation_done(ev).attrs.valid);
  CHECK_FALSE(validation_done(ev).attrs.saved);
  const auto& msgs = e.last_validation()->messages;
  REQUIRE(msgs.size() == 1);
  CHECK(msgs[0].rule == "CFG_RANGE");
  CHECK(msgs[0].source.where == "<unsaved>");  // CH10 10.1.5: positions of unsaved bytes
  CHECK(msgs[0].source.line > 0);
  REQUIRE(e.highlighted_fields().size() == 1);
  CHECK(e.highlighted_fields()[0].field->path == "radar_control.pfa_lin");

  e.edit(edit_args("radar_control.pfa_lin", "1e-5"));
  ev = settle(e, w);
  CHECK(validation_done(ev).attrs.valid);
  // Row 6 conditions: the bytes validated equal the bytes to save, same folder, no E-CFG, nothing pending.
  auto c = e.check_save(UserEventArgs{});
  CHECK(c.valid);
  CHECK(c.same_bytes);
  CHECK(c.same_folder);
  CHECK(c.same_path);
  const fs::path other = scratch("dirty_other") / "s.toml";
  c = e.check_save(save_args(other));
  CHECK(c.same_bytes);
  CHECK_FALSE(c.same_folder);
  CHECK_FALSE(c.same_path);
  e.edit(edit_args("meta.title", "\"pending\""));
  c = e.check_save(UserEventArgs{});
  CHECK_FALSE(c.valid);       // a validation waits (row 7)
  CHECK_FALSE(c.same_bytes);
  ev = settle(e, w);
  e.save(UserEventArgs{});
  REQUIRE(e.last_save().ok());
  CHECK_FALSE(e.has_unsaved_edits());
  e.record_h_in();
  CHECK(e.hashes_match());
  std::vector<SystemEvent> step;
  for (int i = 0; i < 3; ++i) e.poll(w += 1000, step);
  CHECK(step.empty());  // the own save is not a FILES_CHANGED (13.3.4)
  // A change by another program is.
  write_text(file, read_text(file) + "\n# changed elsewhere\n");
  e.poll(w += 1000, step);
  REQUIRE(step.size() == 1);
  CHECK(step[0].event == GuiEvent::FILES_CHANGED);
}

TEST_CASE("Saved random inputs follow file edits until explicitly overridden", "[gui_editor][validate]") {
  ed::EditorService editor(editor_config());
  REQUIRE(editor.open(utf8(scenario_file("scn_arc_single"))));
  std::int64_t wall = 0;
  REQUIRE(validation_done(settle(editor,wall)).attrs.valid);
  UserEventArgs override;
  override.field = UserEventArgs::RunField::SEED;
  override.value = 17;
  editor.edit(override);
  REQUIRE_FALSE(editor.has_unsaved_edits());
  editor.edit(edit_args("run.master_seed","29"));
  editor.edit(edit_args("run.index","8"));
  REQUIRE(validation_done(settle(editor,wall)).attrs.valid);
  CHECK(editor.identity().master_seed == 17);
  CHECK(editor.identity().run_index == 8);
  CHECK(editor.doc()->find("run.master_seed")->as_int() == 29);
  override.value = -1;
  editor.edit(override);
  REQUIRE(validation_done(settle(editor,wall)).attrs.valid);
  CHECK(editor.identity().master_seed == 29);
  CHECK_FALSE(editor.seed_overridden());
  CHECK(editor.last_validation()->input.revision == editor.doc()->revision());
}

TEST_CASE("seed and run-index boxes revalidate without dirty (13.2.4, TV-GUI-005 Q8 end)", "[gui_editor][validate]") {
  const fs::path dir = scratch("seed");
  const fs::path file = dir / "s.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")));
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  (void)settle(e, w);
  CHECK(e.master_seed() == 1101);  // the file's run.master_seed is the box's first value
  CHECK(e.identity().master_seed == 1101);
  CHECK(e.identity().scenario_id == "SCN-ARC-SINGLE");
  CHECK(e.identity().policy_name == "Static+EDF");
  UserEventArgs seed;
  seed.field = UserEventArgs::RunField::SEED;
  seed.value = 77;
  e.edit(seed);
  CHECK_FALSE(e.has_unsaved_edits());
  const auto ev = settle(e, w);
  CHECK(validation_done(ev).attrs.valid);
  CHECK(validation_done(ev).attrs.saved);
  CHECK(e.last_validation()->config->master_seed == 77);
  CHECK(e.doc()->find("run.master_seed")->as_int() == 1101);  // the file is not changed
  UserEventArgs run;
  run.field = UserEventArgs::RunField::RUN_INDEX;
  run.value = 4;
  e.edit(run);
  (void)settle(e, w);
  CHECK(e.last_validation()->config->run_index == 4);
  CHECK(e.can_next_seed());
  e.next_seed();
  CHECK(e.master_seed() == 78);
  const sim::gui::StartRequest req = e.start_request(UserEventArgs::StartChoice::OTHER_ROOT, "elsewhere");
  CHECK(req.out_root == "elsewhere");
  CHECK(req.master_seed == 78);
  CHECK(req.run_index == 4);
  CHECK(req.scenario_file == utf8(fs::absolute(file).lexically_normal()));
  seed.value = std::numeric_limits<std::int64_t>::max();
  run.value = std::numeric_limits<std::uint32_t>::max();
  e.edit(seed);
  e.edit(run);
  CHECK_FALSE(e.can_next_seed());
  CHECK_FALSE(e.can_next_run());
  e.next_seed();
  e.next_run();
  CHECK(e.master_seed() == seed.value);
  CHECK(e.run_index() == run.value);
}

TEST_CASE("a run policy with no L1 owner reports the resolver action and clears without a save",
          "[gui_editor][validate][REQ-GUI-008]") {
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(scenario_file("scn_arc_single"))));
  std::int64_t w = 0;
  REQUIRE(validation_done(settle(e, w)).attrs.valid);
  const auto original = e.config_hash();
  UserEventArgs selection;
  selection.field = UserEventArgs::RunField::POLICY;
  selection.policy_plugins = std::vector<std::string>{"ALG-DM-v1"};
  e.edit(selection);
  CHECK_FALSE(validation_done(settle(e, w)).attrs.valid);
  const auto messages = e.validation_messages();
  const auto missing = std::find_if(messages.begin(), messages.end(), [](const auto& m) {
    return m.rule == "CFG_PLUGIN" && m.path == "policy.plugins";
  });
  REQUIRE(missing != messages.end());
  CHECK(missing->text == "no plugin takes layer L1. Add one L1 owner, for example ALG-EDF-v1.");
  CHECK_FALSE(e.has_unsaved_edits());
  selection.policy_plugins.reset();
  e.edit(selection);
  const auto restored = settle(e, w);
  REQUIRE(validation_done(restored).attrs.valid);
  CHECK(validation_done(restored).attrs.saved);
  CHECK(e.config_hash() == original);
  CHECK_FALSE(e.has_policy_override());
}

TEST_CASE("queued screen edits reach the document only through EDIT_VALUE (REQ-GUI-006 edit lock)",
          "[gui_editor][validate][REQ-GUI-006]") {
  const fs::path dir = scratch("lock");
  const fs::path file = dir / "s.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")));
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  (void)settle(e, w);
  const std::uint64_t rev = e.doc()->revision();
  e.queue_edit([](ed::ScenarioDoc& d) { return d.set_value("meta.title", "\"x\""); });
  std::vector<SystemEvent> step;
  e.poll(w += 1000, step);  // the state machine ignored the EDIT_VALUE: the edit is dropped
  e.edit(UserEventArgs{});
  CHECK(e.doc()->revision() == rev);
  CHECK_FALSE(e.has_unsaved_edits());
  e.queue_edit([](ed::ScenarioDoc& d) { return d.set_value("meta.title", "\"x\""); });
  e.edit(UserEventArgs{});
  CHECK(e.doc()->find("meta.title")->as_string() == "x");
  CHECK(e.has_unsaved_edits());
}

TEST_CASE("an edited standard scenario saves only under another name with a new meta.id (13.2.1)",
          "[gui_editor][validate][save]") {
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(scenario_file("scn_arc_single"))));
  std::int64_t w = 0;
  (void)settle(e, w);
  e.edit(edit_args("meta.title", "\"x\""));
  (void)settle(e, w);
  const auto c = e.check_save(UserEventArgs{});
  CHECK_FALSE(c.valid);  // row 7: the save is refused, the state stays EDIT
  e.save(UserEventArgs{});
  CHECK(e.last_save().error == ed::SaveError::STANDARD_FILE);
  std::vector<SystemEvent> step;
  e.poll(w += 1000, step);
  REQUIRE_FALSE(step.empty());
  CHECK(step.front().event == GuiEvent::FILES_CHANGED);
  const fs::path out = scratch("standard") / "mine.toml";
  CHECK_FALSE(e.check_save(save_args(out, "SCN-BLAIR-T1")).valid);  // a standard ID is refused too
  e.save(save_args(out, "SCN-MINE-1"));
  REQUIRE(e.last_save().ok());
  CHECK(e.doc()->meta_id() == "SCN-MINE-1");
  CHECK_FALSE(e.doc()->standard_origin());
}

TEST_CASE("the layer of each validated value and no preview without stage S3", "[gui_editor][validate]") {
  const fs::path dir = scratch("gui_values");
  const fs::path file = dir / "s.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")));
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  (void)settle(e, w);
  REQUIRE(e.validated_gui() != nullptr);
  CHECK(e.validated_gui()->ppi_max_range_m == 150000.0);
  CHECK(e.preview() == nullptr);
  CHECK(e.last_validation()->last_stage == cfg::Stage::kS2);
  // The layer of each value (13.2.1 key rows). SCN-ARC-SINGLE has no presets (CH10 10.7.6).
  {
    const auto& prov = *e.last_validation()->provenance;
    REQUIRE(prov.of("radar_control.pfa_lin"));
    CHECK(prov.of("radar_control.pfa_lin")->tag() == "registry");
    REQUIRE(prov.of("radar.dwell_time_us"));
    CHECK(prov.of("radar.dwell_time_us")->tag() == "registry");
    REQUIRE(prov.of("track_class.aircraft.dwells"));
    CHECK(prov.of("track_class.aircraft.dwells")->tag() == "scenario");
    REQUIRE(prov.of("alg.edf.aircraft.k"));
    CHECK(prov.of("alg.edf.aircraft.k")->tag() == "scenario");
    REQUIRE(prov.of_element(ed::Section::TARGET, 0, "arc.alt_m"));
    CHECK(prov.of_element(ed::Section::TARGET, 0, "arc.alt_m")->tag() == "scenario");
    REQUIRE(prov.of_element(ed::Section::TARGET, 0, "track_class"));
    CHECK(prov.of_element(ed::Section::TARGET, 0, "track_class")->tag() == "registry");
    CHECK(prov.resolved_index(ed::Section::TARGET, 0) == 0u);
  }
  // A key that a preset sets and the scenario also sets takes the scenario's value (13.2.1); a key that only the
  // preset sets keeps the preset's layer. SCN-BLAIR-T1 reads blair96_geometry, which sets the site (CH10 10.7.1).
  const fs::path blair = dir / "b.toml";
  std::string text = read_text(scenario_file("scn_blair_t1"));
  text += "\n[site]\nlon_deg = 1.0\n";
  write_text(blair, text);
  ed::EditorService b(editor_config());
  REQUIRE(b.open(utf8(blair)));
  (void)settle(b, w);
  REQUIRE(b.last_validation() != nullptr);
  REQUIRE(b.last_validation()->provenance.has_value());
  const auto& prov = *b.last_validation()->provenance;
  REQUIRE(prov.of("site.lat_deg"));
  CHECK(prov.of("site.lat_deg")->tag() == "preset:blair96_geometry");
  REQUIRE(prov.of("site.lon_deg"));
  CHECK(prov.of("site.lon_deg")->tag() == "scenario");
}

TEST_CASE("ValidationLoop reports a thrown check once and accepts the next edit", "[gui_editor][validate]") {
  for (const bool threaded : {false, true}) {
    INFO(threaded);
    ed::ValidationLoop loop(
        [](ed::ValidationInput in, const std::atomic<bool>&) {
          if (in.job == 1) throw 1;
          ed::ValidationResult r;
          r.input = std::move(in);
          r.valid = true;
          return r;
        },
        [] {
          ed::ValidationInput in;
          in.revision = 7;
          in.path = "s.toml";
          return in;
        },
        {0, threaded});
    for (std::uint64_t job = 1; job <= 2; ++job) {
      loop.request();
      std::shared_ptr<const ed::ValidationResult> r;
      for (int i = 0; i < 2000 && !r; ++i) {
        r = loop.poll(i);
        if (!r) std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      REQUIRE(r);
      CHECK(r->input.job == job);
      CHECK(r->input.revision == 7);
      CHECK(r->input.path == "s.toml");
      CHECK(r->valid == (job == 2));
      if (job == 1) {
        REQUIRE(r->messages.size() == 1);
        CHECK(r->messages.front().error());
        CHECK(r->messages.front().rule == "INTERNAL");
        CHECK(r->messages.front().text == "The input check stopped: E-RES INTERNAL");
      }
      CHECK_FALSE(loop.busy());
      CHECK_FALSE(loop.poll(2001));
    }
  }
}

TEST_CASE("ValidationLoop: debounce from the last request, cancel of the running job, latest result only",
          "[gui_editor][validate]") {
  std::atomic<int> ran{0};
  std::atomic<int> entered{0};
  std::atomic<int> cancelled{0};
  std::atomic<bool> hold{true};
  int made = 0;
  ed::ValidationLoop loop(
      [&](ed::ValidationInput in, const std::atomic<bool>& cancel) {
        ed::ValidationResult r;
        ++entered;
        while (hold.load() && !cancel.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        r.cancelled = cancel.load();
        cancelled += r.cancelled ? 1 : 0;
        ++ran;
        r.input = std::move(in);
        r.valid = true;
        return r;
      },
      [&] {
        ed::ValidationInput in;
        in.bytes = std::to_string(++made);
        return in;
      },
      ed::ValidationLoop::Options{300000, true});
  loop.request();
  CHECK(loop.poll(0) == nullptr);           // the window starts at the first poll after the request
  CHECK(loop.poll(200000) == nullptr);
  loop.request();                          // a new edit restarts the window
  CHECK(loop.poll(250000) == nullptr);
  CHECK(loop.poll(500000) == nullptr);
  CHECK(loop.jobs_started() == 0);
  CHECK(loop.poll(550000) == nullptr);     // 300 ms after the second request: job 1 starts
  CHECK(loop.jobs_started() == 1);
  CHECK(loop.busy());
  for (int i = 0; i < 5000 && entered.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  REQUIRE(entered.load() == 1);            // job 1 runs on the worker thread
  loop.request();                          // cancels job 1
  (void)loop.poll(600000);
  CHECK(loop.poll(900000) == nullptr);     // job 2 starts
  CHECK(loop.jobs_started() == 2);
  hold = false;
  std::shared_ptr<const ed::ValidationResult> r;
  for (int i = 0; i < 2000 && r == nullptr; ++i) {
    r = loop.poll(900000 + i);
    if (r == nullptr) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  REQUIRE(r != nullptr);
  CHECK(r->input.job == 2);
  CHECK(r->input.bytes == "2");
  CHECK(cancelled.load() == 1);
  CHECK_FALSE(loop.busy());
}

TEST_CASE("the editor service with its worker thread", "[gui_editor][validate]") {
  const fs::path dir = scratch("threaded");
  const fs::path file = dir / "s.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")));
  ed::EditorConfig c = editor_config();
  c.threaded = true;
  ed::EditorService e(c);
  REQUIRE(e.open(utf8(file)));
  std::vector<SystemEvent> out;
  for (int i = 0; i < 20000 && out.empty(); ++i) {
    e.poll(i * 1000, out);
    if (out.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  REQUIRE(out.size() == 1);
  CHECK(out[0].event == GuiEvent::VALIDATION_DONE);
  CHECK(out[0].attrs.valid);
  CHECK(out[0].attrs.saved);
}

// ---------------------------------------------------------------------------------------------- TV-GUI-005

namespace {

struct ShellRig {
  sim::gui::SteadyWallClock clock;
  std::unique_ptr<ed::EditorService> editor;
  sim::gui::FakeLauncher launcher{[] {
    sim::gui::FakeRunConfig c;
    c.n_targets = 2;
    c.t_end_us = 1'000'000;
    return c;
  }()};
  sim::gui::NoReplay replay;
  sim::gui::Session session;
  std::unique_ptr<sim::gui::ShellCore> core;

  explicit ShellRig(ed::EditorConfig c, sim::gui::IReplayService* recording = nullptr) {
    editor = std::make_unique<ed::EditorService>(std::move(c));
    core = std::make_unique<sim::gui::ShellCore>(clock, *editor, launcher, recording ? *recording : replay, session);
    core->set_speed(0);  // maximum speed for the fake run
  }
  void frame() {
    core->begin_frame(clock.now_us());
    core->end_frame();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  bool until_state(GuiState s, int limit = 20000) {
    for (int i = 0; i < limit; ++i) {
      frame();
      if (core->state() == s) return true;
    }
    return false;
  }
  void raise(GuiEvent e, UserEventArgs a = {}) {
    core->raise(e, a);
    frame();
  }
  // The (event, state after) pairs of the history since index from.
  std::vector<std::pair<std::string, std::string>> since(std::size_t from) const {
    std::vector<std::pair<std::string, std::string>> out;
    const auto& h = core->history();
    for (std::size_t i = from; i < h.size(); ++i) {
      out.emplace_back(std::string(sim::gui::to_token(h[i].event)), std::string(sim::gui::to_token(h[i].to)));
    }
    return out;
  }
};

using Steps = std::vector<std::pair<std::string, std::string>>;

}  // namespace

TEST_CASE("closing a recording restores a stable start decision for the open scenario", "[gui_editor][validate][replay]") {
  struct Recording : sim::gui::IReplayService {
    bool open_run(const std::string&) override { return true; }
    bool open_pair(const std::string&, const std::string&) override { return false; }
    std::string last_error() const override { return {}; }
    void fill(sim::gui::ViewModel&, std::int64_t) override {}
    void close() override {}
  } recording;
  const auto root = own_root("return_from_recording");
  const auto file = root / "scenarios" / "watched.toml";
  const auto bytes = read_text(scenario_file("scn_arc_single"));
  write_text(file, bytes);
  ShellRig rig(config_at(root), &recording);
  UserEventArgs scenario;
  scenario.path = utf8(file);
  rig.raise(GuiEvent::OPEN_SCENARIO, scenario);
  REQUIRE(rig.until_state(GuiState::READY));
  UserEventArgs open;
  open.path = utf8(root / "recording");
  rig.raise(GuiEvent::OPEN_RUN, open);
  REQUIRE(rig.core->state() == GuiState::REPLAY);
  bool changed = false;
  SECTION("the file is untouched") {}
  SECTION("the file is edited during replay") {
    changed = true;
    write_text(file, bytes + "\n# External edit\n");
  }
  rig.frame();
  rig.raise(GuiEvent::CLOSE);
  for (int i = 0; i < 18; ++i) rig.frame();
  CHECK_FALSE(rig.core->validating());
  CHECK(rig.core->state() == (changed ? GuiState::EDIT : GuiState::READY));
  CHECK(rig.editor->changed_file().filename() == (changed ? file.filename() : fs::path{}));
  if (changed) {
    CHECK(rig.core->setup_status() == "scene.changed");
    rig.raise(GuiEvent::OPEN_SCENARIO, scenario);
    REQUIRE(rig.until_state(GuiState::READY));
    CHECK(rig.editor->changed_file().empty());
  }
}

TEST_CASE("an unsaved edit of a writable scenario finishes its validation, with and without a dialog open",
          "[gui_editor][validate]") {
  const auto root = own_root("unsaved_edit_validates");
  const auto file = root / "scenarios" / "private.toml";
  const auto other = root / "scenarios" / "other.toml";
  auto bytes = read_text(scenario_file("scn_arc_single"));
  const auto id = bytes.find("\"SCN-ARC-SINGLE\"");
  REQUIRE(id != std::string::npos);
  bytes.replace(id + 1, 14, "SCN-PRIVATE-EDIT");
  write_text(file, bytes);
  write_text(other, bytes);
  ed::EditorConfig c = config_at(root);
  c.threaded = true;
  c.debounce_us = sim::gui::Session{}.validate_debounce_us;
  ShellRig rig(std::move(c));
  UserEventArgs scenario;
  scenario.path = utf8(file);
  rig.raise(GuiEvent::OPEN_SCENARIO, scenario);
  REQUIRE(rig.until_state(GuiState::READY));
  rig.raise(GuiEvent::EDIT_VALUE, edit_args("meta.title", "\"Changed title\""));
  REQUIRE(rig.core->has_unsaved_edits());
  CHECK(rig.core->validating());
  bool dialog = false;
  SECTION("no dialog open") {}
  SECTION("the unsaved-changes dialog open") {
    dialog = true;
    UserEventArgs next;
    next.path = utf8(other);
    rig.raise(GuiEvent::OPEN_SCENARIO, next);
    REQUIRE(rig.core->dialog());
    REQUIRE(rig.core->dialog()->kind == sim::gui::DialogKind::DISCARD_EDITS);
  }
  const auto from = rig.clock.now_us();
  while (rig.core->validating() && rig.clock.now_us() - from < 10'000'000) rig.frame();
  const auto took_us = rig.clock.now_us() - from;
  CAPTURE(dialog, took_us);
  CHECK_FALSE(rig.core->validating());
  CHECK(took_us < 3'000'000);
  CHECK(rig.core->state() == GuiState::EDIT);
  CHECK(rig.core->setup_status() == "scene.save");
  CHECK(rig.core->start_blocker() == rig.core->strings().tr("scene.save"));
  CHECK_FALSE(rig.core->needs_new_id());
  CHECK(rig.editor->changed_file().empty());
  CHECK(rig.core->dialog().has_value() == dialog);
  for (int i = 0; i < 40; ++i) rig.frame();
  CHECK(rig.core->setup_status() == "scene.save");
}

TEST_CASE("TV-GUI-005 Q8 with the real editor: NEW, SAVE to another folder, SAVE same path, SAVE other path, seed",
          "[gui_editor][validate][TV-GUI-005]") {
  const fs::path a = scratch("q8_a");
  const fs::path b = scratch("q8_b");
  write_text(a / "template.toml", read_text(scenario_file("scn_arc_single")));
  ShellRig r(editor_config());
  UserEventArgs n;
  n.path = utf8(a / "template.toml");
  n.text = "SCN-Q8";
  r.raise(GuiEvent::NEW, n);
  REQUIRE(r.until_state(GuiState::EDIT));
  for (int i = 0; i < 5; ++i) r.frame();  // VALIDATION_DONE(valid, unsaved) -> EDIT
  r.raise(GuiEvent::SAVE, save_args(b / "q8.toml"));  // same bytes, another folder -> EDIT (row 7)
  REQUIRE(r.until_state(GuiState::READY));          // VALIDATION_DONE(valid, saved) -> READY (row 8)
  r.raise(GuiEvent::SAVE, save_args(b / "q8.toml"));  // same path -> READY, nothing written (row 39)
  r.raise(GuiEvent::SAVE, save_args(a / "q8_other.toml"));  // another path -> EDIT (row 40)
  REQUIRE(r.until_state(GuiState::READY));
  UserEventArgs seed;
  seed.field = UserEventArgs::RunField::SEED;
  seed.value = 5;
  r.raise(GuiEvent::EDIT_VALUE, seed);
  REQUIRE(r.until_state(GuiState::READY));
  const Steps expect = {{"NEW", "EDIT"},          {"VALIDATION_DONE", "EDIT"}, {"SAVE", "EDIT"},
                        {"VALIDATION_DONE", "READY"}, {"SAVE", "READY"},      {"SAVE", "EDIT"},
                        {"VALIDATION_DONE", "READY"}, {"EDIT_VALUE", "EDIT"}, {"VALIDATION_DONE", "READY"}};
  CHECK(r.since(0) == expect);
  CHECK(fs::exists(b / "q8.toml"));
  CHECK(fs::exists(a / "q8_other.toml"));
  CHECK_FALSE(r.core->has_unsaved_edits());
}

TEST_CASE("TV-GUI-005 Q1 and Q2 editor rows with the real editor: Start checks H_in (REQ-GUI-035)",
          "[gui_editor][validate][TV-GUI-005][REQ-GUI-035]") {
  const fs::path root = own_root("q2");
  const fs::path file = root / "scenarios" / "q2.toml";
  std::string text = read_text(scenario_file("scn_blair_t1"));
  replace(text, "id = \"SCN-BLAIR-T1\"", "id = \"SCN-Q2\"");
  write_text(file, text);
  ed::EditorConfig slow_watch = config_at(root);
  slow_watch.watch_interval_us = std::int64_t{1} << 50;  // the watch would see the change first (row 10)
  ShellRig r(slow_watch);
  UserEventArgs o;
  o.path = utf8(file);
  r.raise(GuiEvent::OPEN_SCENARIO, o);
  REQUIRE(r.until_state(GuiState::READY));
  // A preset byte changes: START goes to EDIT (row 12), the run folder is not made, validation restarts.
  std::string p = read_text(root / "presets" / "blair96_radar.toml");
  write_text(root / "presets" / "blair96_radar.toml", p + "\n");
  r.raise(GuiEvent::START);
  CHECK(r.core->state() == GuiState::EDIT);
  REQUIRE(r.until_state(GuiState::READY));
  r.raise(GuiEvent::START);
  CHECK(r.core->state() != GuiState::EDIT);
  REQUIRE(r.until_state(GuiState::FINISHED, 60000));
  const Steps head = {{"OPEN_SCENARIO", "EDIT"}, {"VALIDATION_DONE", "READY"}, {"START", "EDIT"}};
  const Steps all = r.since(0);
  REQUIRE(all.size() >= 5);
  CHECK(Steps(all.begin(), all.begin() + 3) == head);
  CHECK(std::find(all.begin(), all.end(), std::pair<std::string, std::string>{"START", "STARTING"}) != all.end());
  // Q1: NEW, EDIT_VALUE, VALIDATION_DONE(valid, unsaved), SAVE(valid, same bytes) -> READY, START -> STARTING.
  ShellRig q1(config_at(root));
  UserEventArgs n;
  n.path = utf8(file);
  n.text = "SCN-Q1";
  q1.core->raise(GuiEvent::NEW, n);  // one frame: the validation of the new document starts after the edit
  q1.raise(GuiEvent::EDIT_VALUE, edit_args("meta.title", "\"q1\""));
  for (int i = 0; i < 5; ++i) q1.frame();
  q1.raise(GuiEvent::SAVE, save_args(root / "scenarios" / "q1.toml"));
  CHECK(q1.core->state() == GuiState::READY);
  q1.raise(GuiEvent::START);
  REQUIRE(q1.until_state(GuiState::FINISHED, 60000));
  const Steps q1_head = {{"NEW", "EDIT"}, {"EDIT_VALUE", "EDIT"}, {"VALIDATION_DONE", "EDIT"}, {"SAVE", "READY"},
                         {"START", "STARTING"}};
  const Steps q1_all = q1.since(0);
  REQUIRE(q1_all.size() >= 5);
  CHECK(Steps(q1_all.begin(), q1_all.begin() + 5) == q1_head);
}

TEST_CASE("a failed save keeps the edits, records no H_in and raises FILES_CHANGED (13.3.3)", "[gui_editor][validate][save]") {
  const fs::path dir = scratch("save_fail").make_preferred();
  const fs::path file = dir / "s.toml";
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "id = \"SCN-ARC-SINGLE\"", "id = \"SCN-USER-FAIL\"");
  write_text(file, text);
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  (void)settle(e, w);
  e.record_h_in();
  REQUIRE(e.hashes_match());
  e.edit(edit_args("meta.title", "\"x\""));
  (void)settle(e, w);
  e.save(save_args(dir / "no_such_folder" / "s.toml"));
  CHECK(e.last_save().error == ed::SaveError::WRITE);
  CHECK(e.has_unsaved_edits());
  CHECK(e.doc()->file() == fs::absolute(file).lexically_normal());
  e.record_h_in();  // row 6 would call it after the write
  CHECK_FALSE(e.hashes_match());
  std::vector<SystemEvent> step;
  e.poll(w += 1000, step);
  REQUIRE_FALSE(step.empty());
  CHECK(step.front().event == GuiEvent::FILES_CHANGED);
  const std::string reason = sim::gui::Strings{}.tr("editor.save.write_failed");
  CHECK(e.save_error().find(reason) != std::string::npos);
  CHECK(e.save_error().find(utf8(dir / "no_such_folder" / "s.toml")) != std::string::npos);
  CHECK(e.save_error().find("OS error 3") != std::string::npos);  // ERROR_PATH_NOT_FOUND
  CHECK(read_text(file) == text);
  SECTION("editing clears the message") {
    e.edit(edit_args("meta.title", "\"another title\""));
    CHECK(e.save_error().empty());
  }
  SECTION("a successful save clears the message") {
    e.save(save_args(file));
    REQUIRE(e.last_save().ok());
    CHECK(e.save_error().empty());
  }
  SECTION("opening a document clears the message") {
    const auto demo = dir / "demo.toml";
    write_text(demo, read_text(scenario_file("scn_demo_50ac")));
    REQUIRE(e.open(utf8(demo)));
    CHECK(e.save_error().empty());
    e.save({});
    CHECK(e.last_save().error == ed::SaveError::STANDARD_FILE);
  }
  SECTION("a failed copy includes the same reason and destination") {
    const auto path = dir / "no_such_folder" / "copy.toml";
    const auto message = e.copy_scenario(save_args(path, "SCN-COPY"));
    INFO(message);
    CHECK(message.find(reason) != std::string::npos);
    CHECK(message.find(utf8(path)) != std::string::npos);
    CHECK(message.find("OS error 3") != std::string::npos);
  }
}

TEST_CASE("naming the sole variant of a model is a recognized input", "[gui_editor][validate]") {
  const fs::path root = own_root("sole_variant");
  const fs::path file = root / "scenarios" / "sole.toml";
  std::string text = read_text(repo_root() / "scenarios" / "scn_arc_single.toml");
  const auto at = text.find("[models]\n");
  REQUIRE(at != std::string::npos);
  text.insert(at + 9, "MDL-RRM-OVERLOAD-v1 = \"DEFER-MINREV\"\nMDL-RRM-RELOOK-v1 = \"NOMINAL\"\n");
  write_text(file, text);
  ed::EditorService editor(config_at(root));
  REQUIRE(editor.open(utf8(file)));
  CHECK(editor.unknown_keys().empty());
  text.replace(text.find("\"NOMINAL\""), 9, "\"OTHER\"");
  text.insert(at + 9, "MDL-NONE-v1 = \"A\"\n");
  write_text(file, text);
  REQUIRE(editor.open(utf8(file)));
  CHECK(editor.unknown_keys() == std::vector<std::string>{"models.MDL-NONE-v1", "models.MDL-RRM-RELOOK-v1"});
}

TEST_CASE("registry info: VS level and the common policy variants on the POLICY screen", "[gui_editor][form]") {
  const ed::FormModel form(schema());
  CHECK(form.find("models.MDL-RRM-OVERLOAD-v1") == nullptr);
  CHECK(form.find("models.MDL-RRM-RELOOK-v1") == nullptr);
  for (std::string_view id : ed::kCommonPolicyModels) {
    INFO(id);
    const ed::FieldSpec* f = form.find("models." + std::string(id));
    REQUIRE(f != nullptr);
    CHECK(f->screen == ed::Screen::POLICY);
  }
  ed::EditorService e(editor_config());
  CHECK_FALSE(e.high_load_warning());
}
