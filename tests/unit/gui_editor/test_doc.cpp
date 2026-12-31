// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/test_doc.cpp: the scenario document (scenario layer L3) and its edits (CH13 13.2.1, CH10
// 10.1.3), the 13.3.3 serializer (canonical rules 1 - 4, first line, unknown keys, meta.resolution), the comment scan,
// the standard-scenario rule and the atomic save.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include "core/config/hash.hpp"
#include "gui/editor/atomic_save.hpp"
#include "gui/editor/doc_writer.hpp"
#include "gui/editor/scenario_doc.hpp"
#include "gui/model/strings.hpp"
#include "unit/gui_editor/editor_test_util.hpp"

using namespace edtest;
using ed::EditError;
using ed::ScenarioDoc;
using ed::Section;
using sim::serial::TomlValue;

namespace {

ScenarioDoc open_file(std::string_view name) {
  const fs::path p = scenario_file(name);
  ed::OpenResult r = ed::open_scenario(read_text(p), p, "scenarios/" + std::string(name) + ".toml");
  INFO(lines(std::vector<cfg::Message>(r.log.messages().begin(), r.log.messages().end())));
  REQUIRE(r.doc.has_value());
  return std::move(*r.doc);
}

ScenarioDoc from_text(std::string text) {
  ed::OpenResult r = ed::open_scenario(std::move(text), "x.toml", "x.toml");
  REQUIRE(r.doc.has_value());
  return std::move(*r.doc);
}

}  // namespace

TEST_CASE("Supplied example changes identify the settings a copy would save", "[gui_editor][doc]") {
  auto doc = open_file("scn_load_base");
  REQUIRE(doc.changed_settings().empty());
  REQUIRE(doc.set_value("logging.level", "\"L2\"").ok());
  CHECK(doc.changed_settings() == std::vector<std::string>{"logging.level"});
  REQUIRE(doc.set_value("run.end_us", "1000000").ok());
  CHECK(doc.changed_settings().size() == 2);
  REQUIRE(doc.restore_saved().changed);
  CHECK(doc.changed_settings().empty());
  REQUIRE(doc.set_value("run.extra_input", "3").changed);
  REQUIRE(doc.revert("run.extra_input").changed);
  CHECK(doc.changed_settings().empty());
  const std::string description = doc.supplied_text("meta.description");
  doc.identify_copy("SCN-RECORDING-COPY");
  REQUIRE(doc.find("meta.description"));
  CHECK(doc.find("meta.description")->as_string() == description);
}

TEST_CASE("every supplied scenario has a display title and description", "[gui_editor][doc]") {
  const sim::gui::Strings strings;
  std::size_t count = 0;
  for (const auto& file : fs::directory_iterator(repo_root() / "scenarios")) {
    if (file.path().extension() != ".toml") continue;
    const auto stem = file.path().stem().string();
    INFO(stem);
    ++count;
    auto doc = open_file(stem);
    REQUIRE(doc.standard_origin());
    const auto id = doc.meta_id();
    const auto key = "template." + stem;
    const auto* title = strings.find(key + ".title");
    const auto* description = strings.find(key + ".description");
    REQUIRE(title);
    REQUIRE(description);
    REQUIRE(sim::gui::supplied_template_text(id));
    REQUIRE(sim::gui::supplied_template_text(id, true));
    CHECK(std::string_view(sim::gui::supplied_template_text(id)) == title->en);
    CHECK(std::string_view(sim::gui::supplied_template_text(id, true)) == description->en);
    REQUIRE(sim::gui::supplied_example_title(strings, id));
    if (id == "SCN-ARC-SINGLE" || id == "SCN-LOAD-BASE") continue;
    CHECK(std::string_view(sim::gui::supplied_example_title(strings, id)) == title->en);
    const auto created = ScenarioDoc::from_template(doc, "SCN-NEW");
    CHECK(created.find("meta.title")->as_string() == title->en);
    doc.identify_copy("SCN-COPY");
    CHECK(doc.find("meta.title")->as_string() == std::string(title->en) + " (copy)");
    REQUIRE(doc.find("meta.description"));
    CHECK(doc.find("meta.description")->as_string() == description->en);
  }
  CHECK(count == 11);
}

TEST_CASE("comment scan ignores # inside every TOML string form", "[gui_editor][doc]") {
  CHECK(ed::has_toml_comment("a = 1 # c\n"));
  CHECK(ed::has_toml_comment("# head\na = 1\n"));
  CHECK_FALSE(ed::has_toml_comment("a = \"x # y\"\n"));
  CHECK_FALSE(ed::has_toml_comment("a = 'x # y'\n"));
  CHECK_FALSE(ed::has_toml_comment("a = \"\"\"x\n# y\n\"\"\"\n"));
  CHECK_FALSE(ed::has_toml_comment("a = '''x\n# y\n'''\n"));
  CHECK_FALSE(ed::has_toml_comment("a = \"q\\\" # still\"\n"));
  CHECK(ed::has_toml_comment("a = \"q\\\"\" # now\n"));
  CHECK(ed::has_toml_comment("a = \"\"\"x\"\"\"\" # after a closing quote run\n"));
}

TEST_CASE("standard scenario IDs of CH10 10.6.1 are reserved", "[gui_editor][doc]") {
  for (std::string_view id : {"SCN-BLAIR-T1", "SCN-BLAIR-T6", "SCN-BLAIR-ALL", "SCN-ARC-SINGLE", "SCN-LOAD-BASE",
                              "SCN-LOAD-300", "SCN-LOAD-W2-BASE", "SCN-LOAD-W2-100", "SCN-OVERLOAD-DEMO",
                              "SCN-DEMO-50AC"}) {
    INFO(id);
    CHECK(ed::is_standard_scenario_id(id));
  }
  for (std::string_view id : {"SCN-GUI-EDIT-1", "SCN-LOAD-", "SCN-LOAD-x", "SCN-BLAIR-T7", "SCN-NEW"}) {
    INFO(id);
    CHECK_FALSE(ed::is_standard_scenario_id(id));
  }
  const ScenarioDoc d = open_file("scn_arc_single");
  CHECK(d.standard_origin());
  CHECK_FALSE(d.standard_edited());
  CHECK(d.had_comments());
}

TEST_CASE("S0 of one file at open (13.3a.2 row 2)", "[gui_editor][doc]") {
  ed::OpenResult bad = ed::open_scenario(std::string("\xEF\xBB\xBF[meta]\n"), "b.toml", "b.toml");
  CHECK_FALSE(bad.doc.has_value());
  REQUIRE(bad.log.messages().size() == 1);
  CHECK(bad.log.messages()[0].rule == "CFG_BOM");
  ed::OpenResult unreadable = ed::open_scenario(std::nullopt, "c.toml", "c.toml");
  CHECK_FALSE(unreadable.doc.has_value());
  CHECK(unreadable.log.messages()[0].rule == "CFG_TOML_SYNTAX");
}

TEST_CASE("edits of the scenario layer: paths, selectors, revert, elements", "[gui_editor][doc]") {
  ScenarioDoc d = open_file("scn_arc_single");
  const std::uint64_t r0 = d.revision();
  CHECK(d.set_value("radar_control.pfa_lin", "1e-5").changed);
  CHECK(d.revision() == r0 + 1);
  REQUIRE(d.find("radar_control.pfa_lin") != nullptr);
  CHECK(d.find("radar_control.pfa_lin")->as_float() == 1e-5);
  CHECK_FALSE(d.set_value("radar_control.pfa_lin", "1e-5").changed);  // the same value: no change
  CHECK(d.set_value("target[t1].arc.alt_m", "6000.0").ok());
  CHECK(d.element(Section::TARGET, 0)->find_path("arc.alt_m")->as_float() == 6000.0);
  CHECK(d.set_value("target[nobody].arc.alt_m", "1.0").error == EditError::NO_ELEMENT);
  CHECK(d.set_value("target.arc.alt_m", "1.0").error == EditError::PATH);
  CHECK(d.set_value("radar..x", "1").error == EditError::PATH);
  CHECK(d.set_value("radar_control.pfa_lin", "1e-5 x").error == EditError::VALUE);
  CHECK(d.set_value("run.end_us.deeper", "1").error == EditError::CONFLICT);
  CHECK(d.set_value("models.MDL-RAD-LOOKCOMB-v1", "\"BLAIR-OR\"").ok());

  // Revert removes the key and the tables it leaves empty.
  CHECK(d.revert("radar_control.pfa_lin").changed);
  CHECK(d.find("radar_control") == nullptr);
  CHECK_FALSE(d.revert("radar_control.pfa_lin").changed);
  CHECK(d.revert("alg.edf.aircraft").changed);
  CHECK(d.find("alg") == nullptr);

  // Elements: add with a unique name, duplicate, move, delete.
  const std::size_t i = d.add_element(Section::TARGET, "AIRCRAFT-SEGMENTS");
  CHECK(i == 1);
  CHECK(d.element(Section::TARGET, 1)->find("name")->as_string() == "t2");
  CHECK(d.duplicate_element(Section::TARGET, 0).changed);
  CHECK(d.element_count(Section::TARGET) == 3);
  CHECK(d.element(Section::TARGET, 1)->find("name")->as_string() == "t3");
  CHECK(d.element(Section::TARGET, 1)->find_path("arc.alt_m")->as_float() == 6000.0);
  CHECK(d.move_element(Section::TARGET, 2, 0).changed);
  CHECK(d.element(Section::TARGET, 0)->find("name")->as_string() == "t2");
  CHECK(d.element_path(Section::TARGET, 0, "spawn_us") == "target[t2].spawn_us");
  CHECK(d.set_element_field(Section::TARGET, 0, "segments.alt_m", TomlValue::real(3000.0)).changed);
  CHECK(d.find("target[t2].segments.alt_m")->as_float() == 3000.0);
  CHECK(d.revert_element_field(Section::TARGET, 0, "segments.alt_m").changed);
  CHECK(d.element(Section::TARGET, 0)->find("segments") == nullptr);
  CHECK(d.delete_element(Section::TARGET, 0).changed);
  CHECK(d.element_count(Section::TARGET) == 2);
  CHECK(d.delete_element(Section::TARGET, 5).error == EditError::NO_ELEMENT);
  CHECK(d.standard_edited());

  // Presets and the leaf list (SCN-ARC-SINGLE has no presets, CH10 10.7.6).
  CHECK(d.presets().empty());
  CHECK(d.set_presets({"blair96_geometry", "blair96_radar"}).changed);
  CHECK(d.presets() == std::vector<std::string>{"blair96_geometry", "blair96_radar"});
  CHECK(d.set_presets({"blair96_radar", "blair96_geometry"}).changed);
  CHECK(d.presets() == std::vector<std::string>{"blair96_radar", "blair96_geometry"});
  const std::vector<std::string> leaves = d.leaf_paths();
  CHECK(std::find(leaves.begin(), leaves.end(), "meta.presets") != leaves.end());
  CHECK(std::find(leaves.begin(), leaves.end(), "target[0].arc.turns") != leaves.end());
}

TEST_CASE("NEW from a template: meta.id replaced, logging.level = L3, unsaved (13.2.1)",
          "[gui_editor][doc]") {
  const ScenarioDoc t = open_file("scn_blair_t1");
  const ScenarioDoc n = ScenarioDoc::from_template(t, "SCN-GUI-EDIT-1");
  CHECK(n.meta_id() == "SCN-GUI-EDIT-1");
  CHECK(n.find("logging.level")->as_string() == "L3");
  CHECK(n.file().empty());
  CHECK(n.base_path() == t.base_path());
  CHECK_FALSE(n.standard_origin());
  CHECK_FALSE(n.had_comments());
}

TEST_CASE("13.3.3 serializer: first line, canonical rules 1 - 4, no meta.resolution", "[gui_editor][doc]") {
  const ScenarioDoc d = open_file("scn_arc_single");
  const std::string text = ed::save_text(d.tree(), schema(), kVersion);
  CHECK(text.rfind("# saved by PHAROS 0.0.0-pilot\n\n[meta]\n", 0) == 0);  // rule 2: a blank line before a header
  CHECK(text.find("SPDX") == std::string::npos);
  CHECK(text.find('\r') == std::string::npos);
  // Sections in the 10.2.1 order, the element keys dotted and in byte order, integers without separators.
  const auto at = [&](std::string_view s) { return text.find(s); };
  CHECK(at("[meta]") < at("[run]"));
  CHECK(at("[run]") < at("[models]"));
  CHECK(at("[models]") < at("[track_class.aircraft]"));
  CHECK(at("[track_class.aircraft]") < at("[alg.edf.aircraft]"));
  CHECK(at("[alg.edf.aircraft]") < at("[[target]]"));
  CHECK(at("end_us = 180000000\n") != std::string::npos);
  CHECK(at("arc.alt_m = 5000.0\n") < at("arc.center_bearing_deg = 0.0\n"));
  CHECK(at("arc.turns = [{ angle_deg = 360.0, n_g = 3.0, side = \"TOWARD\", t_on_us = 40000000 }, "
           "{ angle_deg = 360.0, n_g = 5.0, side = \"AWAY\", t_on_us = 110000000 }]\n") != std::string::npos);
  // The text parses to the same tree, and resolving it gives the H_cfg of the original file.
  const sim::serial::TomlParseResult re = sim::serial::parse_toml(text);
  REQUIRE(re.ok());
  CHECK(cfg::config_hash(re.root, {}) == cfg::config_hash(d.tree(), {}));

  ScenarioDoc r = d;
  r.set("meta.resolution", TomlValue::string("CONFIG"));
  CHECK(ed::save_text(r.tree(), schema(), kVersion).find("resolution") == std::string::npos);
}

TEST_CASE("A resolved file without a dwell rule keeps one length of all dwells after an edit", "[gui_editor][doc]") {
  const std::string head = "[meta]\nkind = \"SCENARIO\"\nformat_version = \"1.0\"\nid = \"SCN-OLD\"\ntitle = \"old\"\n";
  const std::string radar = "[radar]\ndwell_time_us = 1200\n";
  const auto rule = [](const ScenarioDoc& d) {
    const TomlValue* v = d.find("models.MDL-RAD-DWELL-v1");
    return v ? v->as_string() : std::string();
  };
  for (const std::string kind : {"CONFIG", "FULL"}) {
    CAPTURE(kind);
    const std::string mark = "resolution = \"" + kind + "\"\n";
    ScenarioDoc d = from_text(head + mark + "[models]\nMDL-RRM-SEARCH-v1 = \"NONE\"\n" + radar);
    CHECK(rule(d) == "BLAIR");
    CHECK(d.changed_settings().empty());
    REQUIRE(d.set_value("meta.title", "\"new\"").ok());
    const std::string text = ed::save_text(d.tree(), schema(), kVersion);
    CHECK(text.find("MDL-RAD-DWELL-v1 = \"BLAIR\"\nMDL-RRM-SEARCH-v1 = \"NONE\"\n") != std::string::npos);
    CHECK(text.find("resolution") == std::string::npos);
    CHECK(rule(from_text(text)) == "BLAIR");
    CHECK(rule(from_text(head + mark + radar)) == "BLAIR");  // without a [models] section
    CHECK(rule(from_text(head + mark + "[models]\nMDL-RAD-DWELL-v1 = \"BY-RANGE\"\n" + radar)) == "BY-RANGE");
  }
  // An ordinary scenario gets nothing: the default applies to it.
  CHECK(rule(from_text(head + radar)).empty());
}

TEST_CASE("The document of a resolved file has no records that only a resolved file may hold", "[gui_editor][doc]") {
  const std::string head = "[meta]\nkind = \"SCENARIO\"\nformat_version = \"1.0\"\nid = \"SCN-OLD\"\ntitle = \"old\"\n";
  const std::string targets =
      "[[target]]\nderived.spawn_range_m = 50000.0\nid = 65536\nkind = \"AIRCRAFT-SEGMENTS\"\nname = \"ac-0\"\n"
      "origin.group = \"ac\"\norigin.kind = \"GROUP\"\norigin.member = 0\nspawn_us = 5\n"
      "[[target]]\nid = 65537\nkind = \"AIRCRAFT-ARC\"\nname = \"t1\"\norigin.kind = \"AIRCRAFT-ARC\"\n";
  for (const std::string kind : {"CONFIG", "FULL"}) {
    CAPTURE(kind);
    ScenarioDoc d = from_text(head + "resolution = \"" + kind + "\"\n" + targets);
    CHECK(d.changed_settings().empty());
    REQUIRE(d.element_count(Section::TARGET) == 2);
    CHECK(d.element(Section::TARGET, 0)->as_table().size() == 4);
    CHECK(d.element(Section::TARGET, 1)->as_table().size() == 3);
    REQUIRE(d.set_value("meta.title", "\"new\"").ok());
    CHECK(d.changed_settings() == std::vector<std::string>{"meta.title"});
    const std::string text = ed::save_text(d.tree(), schema(), kVersion);
    INFO(text);
    CHECK(text.ends_with("[[target]]\nid = 65536\nkind = \"AIRCRAFT-SEGMENTS\"\nname = \"ac-0\"\nspawn_us = 5\n\n"
                         "[[target]]\nid = 65537\nkind = \"AIRCRAFT-ARC\"\nname = \"t1\"\n"));
  }
  // An ordinary scenario keeps what its author wrote, and the input checks refuse it.
  const ScenarioDoc d = from_text(head + targets);
  REQUIRE(d.element(Section::TARGET, 0)->find_path("origin.group") != nullptr);
  CHECK(d.element(Section::TARGET, 0)->find_path("derived.spawn_range_m") != nullptr);
}

TEST_CASE("13.3.3 unknown keys: after the known keys of their table; unknown sections after the known ones",
          "[gui_editor][doc]") {
  const ScenarioDoc d = from_text(
      "[meta]\nkind = \"SCENARIO\"\nformat_version = \"1.0\"\nid = \"SCN-X\"\n"
      "[radar_control]\naaa_unknown = 1\npfa_lin = 1e-5\n"
      "[zeta]\nb = 2\n[alpha]\na = 1\n[gui.ppi]\nmax_range_m = 1.0\n[logging]\nlevel = \"L2\"\n"
      "[[target_group]]\nname = \"g\"\nzz = true\nkind = \"AIRCRAFT\"\n"
      "[[target]]\nname = \"t\"\nkind = \"AIRCRAFT-ARC\"\nmystery.x = 3\n");
  const std::string text = ed::save_text(d.tree(), schema(), kVersion);
  INFO(text);
  CHECK(text.find("pfa_lin = 1e-05\naaa_unknown = 1\n") != std::string::npos);
  CHECK(text.find("[logging]") < text.find("[alpha]"));
  CHECK(text.find("[alpha]") < text.find("[gui.ppi]"));
  CHECK(text.find("[gui.ppi]") < text.find("[zeta]"));
  CHECK(text.find("[zeta]") < text.find("[[target_group]]"));
  CHECK(text.find("name = \"g\"\nzz = true\n") != std::string::npos);
  CHECK(text.find("name = \"t\"\nmystery.x = 3\n") != std::string::npos);
  CHECK(ed::unknown_keys(d.tree(), schema()) ==
        std::vector<std::string>{"radar_control.aaa_unknown", "alpha.a", "gui.ppi.max_range_m", "zeta.b",
                                 "target_group[0].zz", "target[0].mystery.x"});
}

TEST_CASE("targets are written in TargetId order: declared ids when every target has one", "[gui_editor][doc]") {
  const ScenarioDoc d = from_text(
      "[meta]\nkind = \"SCENARIO\"\n[[target]]\nname = \"b\"\nid = 7\n[[target]]\nname = \"a\"\nid = 3\n");
  const std::string text = ed::save_text(d.tree(), schema(), kVersion);
  CHECK(text.find("name = \"a\"") < text.find("name = \"b\""));
  const ScenarioDoc f = from_text("[meta]\nkind = \"SCENARIO\"\n[[target]]\nname = \"b\"\n[[target]]\nname = \"a\"\n");
  const std::string t2 = ed::save_text(f.tree(), schema(), kVersion);
  CHECK(t2.find("name = \"b\"") < t2.find("name = \"a\""));  // file order is the TargetId order (EQ-10-006)
}

TEST_CASE("atomic save through sim_platform: new file, replaced file, failure leaves the original",
          "[gui_editor][doc][save]") {
  const fs::path dir = scratch("atomic");
  const fs::path f = dir / "s.toml";
  REQUIRE(ed::save_file_atomic(f, "a = 1\n").ok());
  CHECK(read_text(f) == "a = 1\n");
  write_text(dir / "s.toml.tmp", "scratch");
  write_text(dir / "s.toml.old", "backup");
  fs::create_directory(dir / "s.toml.new");
  REQUIRE(ed::save_file_atomic(f, "a = 2\n").ok());
  CHECK(read_text(f) == "a = 2\n");
  CHECK(read_text(dir / "s.toml.tmp") == "scratch");
  CHECK(read_text(dir / "s.toml.old") == "backup");
  {
    std::ifstream hold(f);
    REQUIRE(hold.is_open());
    const auto blocked = ed::save_file_atomic(f, "blocked");
    CHECK(blocked.error == ed::SaveError::RENAME);
    CHECK(blocked.os_error != 0);
  }
  CHECK(read_text(f) == "a = 2\n");
  const auto permissions = fs::status(f).permissions();
  fs::permissions(f, fs::perms::owner_read);
  const auto denied = ed::save_file_atomic(f, "denied");
  fs::permissions(f, permissions);
  CHECK(denied.error == ed::SaveError::RENAME);
  CHECK(denied.os_error != 0);
  CHECK(read_text(f) == "a = 2\n");
  CHECK(ed::save_file_atomic(f, "collision", false).error == ed::SaveError::CREATE);
  const ed::SaveOutcome bad = ed::save_file_atomic(dir / "no_such_folder" / "x.toml", "a = 3\n");
  CHECK(bad.error == ed::SaveError::WRITE);
  CHECK(bad.os_error != 0);
  CHECK(read_text(f) == "a = 2\n");
  fs::remove(f);
  REQUIRE(ed::save_file_atomic(f, "copy", false).ok());
  CHECK(read_text(f) == "copy");
  CHECK(read_text(dir / "s.toml.tmp") == "scratch");
  CHECK(read_text(dir / "s.toml.old") == "backup");
  CHECK(fs::is_directory(dir / "s.toml.new"));
  CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}) == 4);
}
