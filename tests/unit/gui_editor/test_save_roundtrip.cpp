// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/test_save_roundtrip.cpp: TST-GUI-018 (REQ-GUI-024, REQ-GUI-034) and the model level of
// TST-GUI-002 (REQ-GUI-003) through the editor service: open a scenario file of the tree, edit, validate unsaved,
// save, reopen and validate the saved file.
#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <vector>

#include "core/config/hash.hpp"
#include "core/config/writer.hpp"
#include "unit/gui_editor/editor_test_util.hpp"

using namespace edtest;

namespace {

struct Resolved {
  std::string h_cfg;      // EQ-10-003
  std::string h_full;     // manifest config.hash (EQ-02-002)
  std::string resolved;   // config.resolved.toml bytes
};

Resolved resolved_of(const ed::ValidationResult& r) {
  REQUIRE(r.config.has_value());
  const auto tree = cfg::config_file_tree(r.config->tree, kVersion);
  return {r.config->config_hash, cfg::full_config_hash(tree), cfg::write_canonical(tree, kVersion)};
}

// The --run / --validate path: resolve the file on disk with M from the file and r = 0 (CH10 Algorithm 10.1).
Resolved batch_resolve(const fs::path& file) {
  cfg::ResolveOptions o;
  o.deploy_root = repo_root();
  o.plugins = test_plugins();
  const cfg::ResolveResult res =
      cfg::resolve_config(cfg::ScenarioInput{file, std::nullopt}, o, schema(), test_registry(), cfg::DiskFileSource());
  INFO(lines(std::vector<cfg::Message>(res.log.messages().begin(), res.log.messages().end())));
  REQUIRE(res.config.has_value());
  const auto tree = cfg::config_file_tree(res.config->tree, kVersion);
  return {res.config->config_hash, cfg::full_config_hash(tree), cfg::write_canonical(tree, kVersion)};
}

const ed::ValidationResult& validated(ed::EditorService& e, std::int64_t& w, bool want_saved) {
  const auto ev = settle(e, w);
  const SystemEvent& done = validation_done(ev);
  REQUIRE(e.last_validation() != nullptr);
  INFO(lines(e.last_validation()->messages));
  REQUIRE(done.attrs.valid);
  CHECK(done.attrs.saved == want_saved);
  return *e.last_validation();
}

constexpr std::string_view kFiles[] = {"scn_blair_t1", "scn_blair_t2", "scn_blair_t3",   "scn_blair_t4",
                                       "scn_blair_t5", "scn_blair_t6", "scn_arc_single", "scn_load_base",
                                       "scn_load_w2",  "scn_overload_demo"};

struct Edit {
  std::string key;
  std::string text;
};

// Five edits per file, 50 cases: a hash-excluded string, a selector-free integer, a real of a section the file may not
// have, a hash-excluded integer, a class key.
const Edit kEdits[] = {
    {"meta.title", "\"edited in the GUI\""},
    {"run.end_us", "120_000_000"},
    {"radar_control.pfa_lin", "1e-5"},
    {"logging.detail_runs_per_cell", "3"},
    {"track_class.aircraft.weight", "2.0"},
};

}  // namespace

TEST_CASE("TST-GUI-018: 50 edit / save / reopen cases keep H_cfg, config.hash and the scenario-layer key set",
          "[gui_editor][TST-GUI-018][REQ-GUI-024][REQ-GUI-034]") {
  const fs::path dir = scratch("tst_gui_018");
  int k = 0;
  for (std::string_view name : kFiles) {
    for (const Edit& edit : kEdits) {
      ++k;
      INFO("case " << k << ": " << name << " " << edit.key << " = " << edit.text);
      std::int64_t w = 0;
      ed::EditorService e(editor_config());
      REQUIRE(e.open(utf8(scenario_file(name))));
      (void)validated(e, w, true);
      const std::string id = "SCN-RT-" + std::to_string(k);
      e.edit(edit_args("meta.id", "\"" + id + "\""));  // an edited standard file is saved under a new meta.id
      e.edit(edit_args(edit.key, edit.text));
      REQUIRE(e.last_edit_error() == ed::EditError::NONE);
      CHECK(e.has_unsaved_edits());
      const Resolved before = resolved_of(validated(e, w, false));
      const std::vector<std::string> layer = e.doc()->leaf_paths();

      const fs::path out = dir / fs::path("case_" + std::to_string(k) + ".toml");  // ASCII name
      e.save(save_args(out, id));
      REQUIRE(e.last_save().ok());
      CHECK_FALSE(e.has_unsaved_edits());

      ed::EditorService again(editor_config());
      REQUIRE(again.open(utf8(out)));
      const Resolved after = resolved_of(validated(again, w, true));
      CHECK(after.h_cfg == before.h_cfg);
      CHECK(after.h_full == before.h_full);
      CHECK(after.resolved == before.resolved);
      // REQ-GUI-034: the saved file holds exactly the scenario-layer keys (none from the registry or a preset).
      CHECK(again.doc()->leaf_paths() == layer);
    }
  }
  CHECK(k == 50);
}

TEST_CASE("REQ-GUI-024: a file opened and saved without an edit resolves to the original H_cfg", "[gui_editor][TST-GUI-018]") {
  const fs::path dir = scratch("tst_gui_018_plain");
  for (std::string_view name : kFiles) {
    INFO(name);
    std::int64_t w = 0;
    ed::EditorService e(editor_config());
    REQUIRE(e.open(utf8(scenario_file(name))));
    const Resolved original = resolved_of(validated(e, w, true));
    const fs::path out = dir / fs::path(std::u8string(name.begin(), name.end()) + u8".toml");
    e.save(save_args(out));
    REQUIRE(e.last_save().ok());
    const Resolved saved = batch_resolve(out);
    CHECK(saved.h_cfg == original.h_cfg);
    CHECK(saved.h_full == original.h_full);
    CHECK(saved.resolved == original.resolved);
  }
}

TEST_CASE("Save preserves literal dots in test keys and table names", "[gui_editor][save]") {
  const auto dir = scratch("quoted_keys");
  const auto source = dir / "source.toml";
  const auto saved = dir / "saved.toml";
  auto bytes = read_text(scenario_file("scn_arc_single"));
  replace(bytes, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\"");
  bytes += "\n[test]\n\"a.b\" = 1\nc.d = 2\n[test.\"c.d\"]\n\"x.y\" = 3\n";
  write_text(source, bytes);
  const auto original = batch_resolve(source);
  ed::EditorService editor(editor_config());
  REQUIRE(editor.open(utf8(source)));
  editor.save(save_args(saved));
  REQUIRE(editor.last_save().ok());
  const auto text = read_text(saved);
  CHECK(text.find("\n\"a.b\" = 1\n") != std::string::npos);
  CHECK(text.find("\n[test.c]\nd = 2\n") != std::string::npos);
  CHECK(text.find("\n[test.\"c.d\"]\n\"x.y\" = 3\n") != std::string::npos);
  const auto after = batch_resolve(saved);
  CHECK(after.h_cfg == original.h_cfg);
  CHECK(after.h_full == original.h_full);
  CHECK(after.resolved == original.resolved);
}

TEST_CASE("Save keeps quoted unknown names distinct from dotted target fields", "[gui_editor][save]") {
  const auto dir = scratch("quoted_fields");
  const auto source = dir / "source.toml";
  const auto saved = dir / "saved.toml";
  write_text(source, "\"top.key\" = 1\n[meta]\nkind = \"SCENARIO\"\nformat_version = \"1.0\"\nid = \"SCN-X\"\n"
                     "[\"extra.table\"]\n\"a.b\" = 2\n[[target_group]]\nname = \"g\"\n\"x.y\".z = 3\n"
                     "[[target]]\nname = \"t\"\narc.alt_m = 5000.0\n\"arc.alt_m\" = 4\n");
  ed::EditorService editor(editor_config());
  REQUIRE(editor.open(utf8(source)));
  editor.save(save_args(saved));
  REQUIRE(editor.last_save().ok());
  const auto text = read_text(saved);
  CHECK(text.find("\n\"top.key\" = 1\n") != std::string::npos);
  CHECK(text.find("\n[\"extra.table\"]\n\"a.b\" = 2\n") != std::string::npos);
  CHECK(text.find("\n\"x.y\".z = 3\n") != std::string::npos);
  CHECK(text.find("\narc.alt_m = 5000.0\n") != std::string::npos);
  CHECK(text.find("\n\"arc.alt_m\" = 4\n") != std::string::npos);
  CHECK(sim::serial::parse_toml(text).ok());
}

TEST_CASE("Save protects an unedited supplied example at its own path", "[gui_editor][save]") {
  ed::EditorService editor(editor_config());
  const auto source = scenario_file("scn_arc_single");
  REQUIRE(editor.open(utf8(source)));
  REQUIRE(editor.save_requires_copy());
  const auto bytes = read_text(source);
  // Check the refusal without attempting to write into the supplied scenario library.
  const auto check = editor.check_save(save_args(source));
  CHECK_FALSE(check.same_bytes);
  CHECK(read_text(source) == bytes);
}

TEST_CASE("The file of a run stays as it is, and its copy is an ordinary scenario without the presets",
          "[gui_editor][save]") {
  const fs::path dir = scratch("run_file_copy");
  // A scenario of the user that names a preset. The file of its run holds the values of that preset.
  std::string own = read_text(scenario_file("scn_load_base"));
  replace(own, "id = \"SCN-LOAD-BASE\"", "id = \"SCN-OWN-LOAD\"");
  write_text(dir / "own.toml", own);
  const Resolved run = batch_resolve(dir / "own.toml");
  REQUIRE(run.resolved.find("presets = [") != std::string::npos);
  REQUIRE(run.resolved.find("resolution = \"CONFIG\"") != std::string::npos);
  const fs::path file = dir / "config.resolved.toml";
  write_text(file, run.resolved);

  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(file)));
  REQUIRE(e.doc() != nullptr);
  CHECK(e.doc()->from_run());
  CHECK_FALSE(e.doc()->standard_origin());
  CHECK(e.save_requires_copy());
  CHECK_FALSE(e.needs_new_id());
  const std::string title = e.doc()->tree().find_path("meta.title")->as_string();
  // In place the save is refused under every spelling of the path, with or without a new ID.
  for (const fs::path& target : {file, dir / "." / "config.resolved.toml", dir / "CONFIG.RESOLVED.TOML"}) {
    INFO(utf8(target));
    for (const char* id : {"", "SCN-RUN-COPY"}) {
      e.save(save_args(target, id));
      CHECK(e.last_save().error == ed::SaveError::STANDARD_FILE);
    }
  }
  CHECK(read_text(file) == run.resolved);
  CHECK(e.doc()->from_run());
  // Under another name: no mark of a run, no presets, the recorded title and the new ID.
  const fs::path copy = dir / "copy.toml";
  e.save(save_args(copy, "SCN-RUN-COPY"));
  REQUIRE(e.last_save().ok());
  CHECK(read_text(file) == run.resolved);
  CHECK_FALSE(e.doc()->from_run());
  CHECK_FALSE(e.save_requires_copy());
  const std::string text = read_text(copy);
  CHECK(text.find("presets") == std::string::npos);
  CHECK(text.find("resolution") == std::string::npos);
  ed::EditorService again(editor_config());
  REQUIRE(again.open(utf8(copy)));
  CHECK_FALSE(again.doc()->from_run());
  CHECK(again.doc()->meta_id() == "SCN-RUN-COPY");
  CHECK(again.doc()->tree().find_path("meta.title")->as_string() == title);
  // The copy passes the input checks on its own, and it may be saved in place.
  batch_resolve(copy);
  again.save(save_args(copy));
  CHECK(again.last_save().ok());
  // A run file can take the place of an ordinary document after the save check.
  again.edit(edit_args("meta.title", "\"Unsaved changes\""));
  std::int64_t wall = 0;
  validated(again, wall, false);
  REQUIRE(again.check_save({}).valid);
  write_text(copy, run.resolved);
  again.save({});
  CHECK(again.last_save().error == ed::SaveError::STANDARD_FILE);
  CHECK(again.save_error().find("If you changed a supplied example, also choose a new scenario ID.") != std::string::npos);
  CHECK(again.has_unsaved_edits());
  CHECK_FALSE(again.check_save({}).valid);
  CHECK(read_text(copy) == run.resolved);
}

TEST_CASE("An unreadable or reserved template preserves the active draft and its validation", "[gui_editor][template]") {
  ed::EditorService editor(editor_config());
  REQUIRE(editor.open(utf8(scenario_file("scn_load_base"))));
  editor.edit(edit_args("meta.title", "\"Unsaved title\""));
  std::int64_t wall = 0;
  const auto& validation = validated(editor,wall,false);
  const auto revision = editor.doc()->revision();
  const auto dir = scratch("template_failure");
  const auto broken = dir / "broken.toml";
  write_text(broken,"[meta\nnot a table");
  for (auto file : {broken,dir / "missing.toml"}) {
    UserEventArgs args;
    args.path = utf8(file); args.text = "SCN-NEW-COPY";
    CHECK_FALSE(editor.prepare_template(args));
    CHECK_FALSE(editor.open_messages().empty());
    editor.create(args);
    REQUIRE(editor.doc());
    CHECK(editor.doc()->revision() == revision);
    CHECK(editor.doc()->find("meta.title")->as_string() == "Unsaved title");
    CHECK(editor.last_validation() == &validation);
    CHECK(editor.has_unsaved_edits());
  }
  UserEventArgs reserved;
  reserved.path = utf8(scenario_file("scn_arc_single")); reserved.text = "SCN-LOAD-BASE";
  CHECK_FALSE(editor.prepare_template(reserved));
  CHECK(editor.doc()->revision() == revision);
}

TEST_CASE("Template confirmation consumes the parsed selection even if the source subsequently changes", "[gui_editor][template]") {
  ed::EditorService editor(editor_config());
  const auto path = scratch("confirmed_template") / "selected.toml";
  write_text(path,read_text(scenario_file("scn_arc_single")));
  UserEventArgs args;
  args.path = utf8(path); args.text = "SCN-ARC-COPY";
  REQUIRE(editor.prepare_template(args));
  write_text(path,"broken [");
  editor.create(args);
  REQUIRE(editor.doc());
  CHECK(editor.doc()->meta_id() == "SCN-ARC-COPY");
  CHECK(editor.doc()->element_count(ed::Section::TARGET) == 1);
  CHECK(editor.doc()->find("logging.level")->as_string() == "L3");
  CHECK(editor.doc()->file().empty());
  CHECK(editor.has_unsaved_edits());
}

TEST_CASE("A policy parameter copy keeps the effective composition and cannot replace its source", "[gui_editor][policy][copy]") {
  ed::EditorService editor(editor_config());
  std::int64_t wall = 0;
  const auto source = scenario_file("scn_arc_single");
  const auto original = read_text(source);
  REQUIRE(editor.open(utf8(source)));
  validated(editor,wall,true);
  UserEventArgs change;
  change.field = UserEventArgs::RunField::POLICY;
  change.policy_plugins = std::vector<std::string>{"ALG-EDF-v1","ALG-DM-v1"};
  editor.edit(change);
  validated(editor,wall,true);
  const auto folder = scratch("effective_policy_copy");
  UserEventArgs copy;
  copy.path = utf8(source);
  copy.text = "SCN-NEW-PARAMETERS";
  CHECK_FALSE(editor.copy_scenario(copy).empty());
  CHECK(read_text(source) == original);
  copy.path = utf8(folder / "policy-parameters.toml");
  copy.text = editor.doc()->meta_id();
  CHECK_FALSE(editor.copy_scenario(copy).empty());
  copy.text = "SCN-NEW-PARAMETERS";
  REQUIRE(editor.copy_scenario(copy).empty());
  validated(editor,wall,true);
  CHECK(editor.effective_components() == *change.policy_plugins);
  CHECK_FALSE(editor.copy_scenario(copy).empty());
  CHECK(read_text(source) == original);
  ed::EditorService reopened(editor_config());
  REQUIRE(reopened.open(copy.path));
  validated(reopened,wall,true);
  CHECK(reopened.effective_components() == *change.policy_plugins);
}

TEST_CASE("TST-GUI-002 at model level: NEW from template, one EDIT_VALUE, SAVE; the saved file resolves as the GUI "
          "validated it", "[gui_editor][REQ-GUI-003]") {
  struct Row {
    int n;
    std::string_view tmpl;
    std::string id;
    std::string key;
    std::string text;
  };
  // 13.9 tv-input table; row 3 has no template file yet and is not run.
  const Row rows[] = {
      {1, "scn_blair_t1", "SCN-GUI-EDIT-1", "meta.title", "\"edited in the GUI\""},
      {2, "scn_arc_single", "SCN-GUI-EDIT-2", "policy.plugins", "[\"ALG-EDF-v1\", \"ALG-DM-v1\"]"},
      {4, "scn_load_base", "SCN-GUI-EDIT-4", "target_group[ac].count", "100"},
      {5, "scn_overload_demo", "SCN-GUI-EDIT-5", "policy.name", "\"edited policy name\""},
  };
  const fs::path dir = scratch("tst_gui_002");
  for (const Row& row : rows) {
    INFO("row " << row.n);
    std::int64_t w = 0;
    ed::EditorService e(editor_config());
    UserEventArgs n;
    n.path = utf8(scenario_file(row.tmpl));
    n.text = row.id;
    e.create(n);
    CHECK(e.has_unsaved_edits());
    CHECK(e.doc()->meta_id() == row.id);
    (void)validated(e, w, false);
    e.edit(edit_args(row.key, row.text));
    REQUIRE(e.last_edit_error() == ed::EditError::NONE);
    const Resolved gui = resolved_of(validated(e, w, false));
    const fs::path out = dir / fs::path("scn_gui_edit_" + std::to_string(row.n) + ".toml");
    e.save(save_args(out));
    REQUIRE(e.last_save().ok());
    const Resolved run = batch_resolve(out);
    CHECK(run.resolved == gui.resolved);
    CHECK(run.h_cfg == gui.h_cfg);
    // The saved file starts with the 13.3.3 line and has logging.level = "L3" (CH12 12.1a).
    const std::string text = read_text(out);
    CHECK(text.rfind("# saved by PHAROS v1.2.3\n", 0) == 0);
    CHECK(text.find("[logging]\nlevel = \"L3\"\n") != std::string::npos);
  }
}
