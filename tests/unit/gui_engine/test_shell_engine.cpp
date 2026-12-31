// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/test_shell_engine.cpp: the application shell on the services of the GUI program
// (app::GuiEngineServices: the scenario editor on the real resolver with its stage-S3 port, the run launcher on
// run_one), headless. The state machine of 13.3a runs on real condition attributes: the TV-GUI-005 rows of Q2 and Q5
// that involve the engine (START_OK, SCENARIO_END, FINALIZED, START_FOLDER_EXISTS and the overwrite, STOP without and
// with confirmation, RERUN_SAME with the hash comparison) and the editor link of the three editor screens.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <optional>
#include <thread>
#include <vector>

#include "app/plugin_table.hpp"
#include "app/run_launcher.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/json.hpp"
#include "core/utf8_path.hpp"
#include "gui/model/shell_core.hpp"
#include "log/run_folder.hpp"
#include "unit/app/app_test_util.hpp"
#include "unit/gui_engine/engine_test_util.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>

namespace {

namespace gui = sim::gui;
namespace app = sim::app;
namespace fs = std::filesystem;
using S = gui::GuiState;
using E = gui::GuiEvent;

std::string u8(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

void make_junction(const fs::path& link, const fs::path& target) {
  // NTFS mount point with an absolute substitute name and an empty print name.
  const std::wstring name = L"\\??\\" + fs::absolute(target).make_preferred().wstring();
  const auto bytes = static_cast<WORD>(name.size() * sizeof(wchar_t));
  const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
  const WORD fields[]{static_cast<WORD>(8 + bytes + 4), 0, 0, bytes, static_cast<WORD>(bytes + 2), 0};
  std::vector<std::byte> data(16 + bytes + 4);
  std::memcpy(data.data(), &tag, sizeof(tag));
  std::memcpy(data.data() + 4, fields, sizeof(fields));
  std::memcpy(data.data() + 16, name.data(), bytes);
  REQUIRE(fs::create_directory(link));
  const HANDLE h = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  REQUIRE(h != INVALID_HANDLE_VALUE);
  DWORD returned = 0;
  const BOOL ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, data.data(), static_cast<DWORD>(data.size()), nullptr, 0,
                                  &returned, nullptr);
  CloseHandle(h);
  REQUIRE(ok);
  REQUIRE(fs::equivalent(link, target));
}

struct Shell : gui::IRunLauncher {
  bool remove_source_at_launch = false;
  gui::EngineSession::RunFn make_run(const gui::StartRequest& request) override {
    auto launch = request;
    if (std::exchange(remove_source_at_launch, false)) launch.scenario_file += ".missing";
    return services->launcher().make_run(launch);
  }
  gui::SteadyWallClock clock;
  std::unique_ptr<app::GuiEngineServices> services;
  std::unique_ptr<gui::ShellCore> core;

  explicit Shell(const fs::path& out_root) {
    app::GuiEngineSetup setup;
    setup.schema = &apptest::schema();
    setup.registry = &apptest::embedded_registry();
    setup.plugins = app::registration_table();
    setup.deploy_root = apptest::repo_root();
    setup.spec_version = "1.0.0";
    setup.exe_sha256 = gtest::shared_data().exe_sha256;
    setup.default_template = apptest::repo_root() / "scenarios" / "scn_blair_t1.toml";
    setup.threaded_validation = false;   // the validation runs inside poll(): deterministic
    setup.compute_checksum = true;
    gui::Session session;
    session.out_root = u8(out_root);
    session.validate_debounce_us = 0;
    services = std::make_unique<app::GuiEngineServices>(setup, session);
    core = std::make_unique<gui::ShellCore>(clock, services->editor(), *this, services->replay(), session);
    services->attach(*core);
  }
  ~Shell() { core->session().reset(); }

  void frame() {
    core->begin_frame(clock.now_us());
    core->end_frame();
  }
  bool until(S s, int limit_ms = 120'000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(limit_ms);
    while (std::chrono::steady_clock::now() < end) {
      frame();
      if (core->state() == s) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::fprintf(stderr, "until(%s): still %s; last steps:", std::string(gui::to_token(s)).c_str(),
                 std::string(gui::to_token(core->state())).c_str());
    const auto& h = core->history();
    for (std::size_t i = h.size() > 8 ? h.size() - 8 : 0; i < h.size(); ++i) {
      std::fprintf(stderr, " %s(row %d)", std::string(gui::to_token(h[i].event)).c_str(), h[i].row);
    }
    std::fprintf(stderr, "\n");
    return false;
  }
  std::size_t transitions(E e) const {
    std::size_t n = 0;
    for (const gui::FsmStep& s : core->history()) n += s.event == e && s.outcome == gui::StepOutcome::TRANSITION;
    return n;
  }
};

}  // namespace

TEST_CASE("The shell on the real editor and engine: Q2 / Q5 rows with the engine, RERUN_SAME, Stop",
          "[gui_engine][shell][TV-GUI-005]") {
  const fs::path out = gtest::test_out_root() / "shell";
  std::error_code ec;
  fs::remove_all(out, ec);
  const apptest::RunOut run = apptest::run(apptest::Case{.scenario = "scn_blair_t1", .tag = "shell_run", .observe = false});
  REQUIRE(run.result.status == sim::log::RunStatus::OK);
  Shell sh(out);
  gui::ShellCore& core = *sh.core;

  // The editor link of SCENARIO, SETTINGS and POLICY (gui/panels/editor/editor_link.hpp).
  const gui::editor_panels::EditorScreens link = core.editor_screens();
  CHECK(link.editor == &sh.services->editor_service());
  CHECK(link.registry == &apptest::embedded_registry());
  CHECK(link.schema == &apptest::schema());

  gui::UserEventArgs open;
  open.path = u8(apptest::repo_root() / "scenarios" / "scn_blair_t1.toml");
  core.raise(E::OPEN_SCENARIO, open);
  sh.frame();
  CHECK(core.state() == S::EDIT);
  REQUIRE(sh.until(S::READY));   // VALIDATION_DONE (valid, saved): S0 - S3 on the real resolver
  CHECK(core.identity().scenario_id == "SCN-BLAIR-T1");
  REQUIRE(core.view().preview != nullptr);   // the stage-S3 port gave the preview (Algorithm 13.7)

  core.set_speed(0);
  core.raise(E::START, {});
  sh.frame();
  CHECK(core.state() == S::STARTING);
  REQUIRE(sh.until(S::FINISHED));
  REQUIRE(core.session().outcome() != nullptr);
  const gui::RunOutcome first = *core.session().outcome();
  CHECK(first.result.status == sim::log::RunStatus::OK);
  CHECK(first.result.result_hash == run.result.result_hash);   // REQ-ARC-011 through the shell
  CHECK(first.perf.size() == 4);
  CHECK(fs::exists(sim::core::path_from_utf8(first.run_folder) / "DONE"));
  CHECK(sh.transitions(E::START_OK) == 1);
  CHECK(sh.transitions(E::SCENARIO_END) == 1);
  CHECK(sh.transitions(E::FINALIZED) == 1);

  // Q5: START into the existing folder -> START_FOLDER_EXISTS -> READY with the overwrite question; overwrite.
  core.raise(E::BACK_TO_EDIT, {});
  sh.frame();
  REQUIRE(sh.until(S::READY));
  core.raise(E::START, {});
  sh.frame();
  REQUIRE(sh.until(S::READY));
  CHECK(sh.transitions(E::START_FOLDER_EXISTS) == 1);
  REQUIRE(core.dialog().has_value());
  CHECK(core.dialog()->kind == gui::DialogKind::OVERWRITE);
  core.answer_dialog(true, gui::UserEventArgs::StartChoice::OVERWRITE);
  sh.frame();
  REQUIRE(sh.until(S::FINISHED));
  CHECK(core.session().outcome()->result.result_hash == first.result.result_hash);

  // RERUN_SAME (row 28): the remembered hash and the new one compare equal.
  gui::UserEventArgs rerun;
  rerun.choice = gui::UserEventArgs::StartChoice::OVERWRITE;
  core.raise(E::RERUN_SAME, rerun);
  sh.frame();
  REQUIRE(sh.until(S::FINISHED));
  REQUIRE(core.rerun().has_value());
  CHECK(core.rerun()->finished);
  CHECK(core.rerun()->same());

  // Q2: STOP without confirmation keeps RUNNING (row 23); confirmed STOP -> FINALIZING -> ABORTED (rows 22, 27).
  core.raise(E::BACK_TO_EDIT, {});
  sh.frame();
  REQUIRE(sh.until(S::READY));
  core.set_speed(1000);   // x1: the run lasts 165 s, so it is still going when Stop arrives
  gui::UserEventArgs overwrite;   // the folder exists: Start with the overwrite answer (a script's choice, 13.3b.9)
  overwrite.choice = gui::UserEventArgs::StartChoice::OVERWRITE;
  core.raise(E::START, overwrite);
  sh.frame();
  REQUIRE(sh.until(S::RUNNING));
  gui::UserEventArgs no;
  no.confirm = gui::UserEventArgs::Answer::NO;
  core.raise(E::STOP, no);
  sh.frame();
  CHECK(core.state() == S::RUNNING);
  CHECK(core.history().back().row == 23);
  CHECK(core.history().back().outcome == gui::StepOutcome::STAY);
  gui::UserEventArgs yes;
  yes.confirm = gui::UserEventArgs::Answer::YES;
  core.raise(E::STOP, yes);
  sh.frame();
  REQUIRE(sh.until(S::ABORTED));
  CHECK(core.session().outcome()->result.status == sim::log::RunStatus::ABORT_USER);
  CHECK(sh.transitions(E::STOP) == 1);
}

TEST_CASE("The example opens with defaults and the setup status follows the validated document", "[gui_engine][setup]") {
  const auto root = gtest::test_out_root() / "setup";
  fs::create_directories(root);
  Shell sh(root);
  auto& core = *sh.core;
  REQUIRE(core.state() == S::EMPTY);
  auto screens = core.editor_screens();
  const auto installed = screens;
  screens.template_folder = root / "missing";
  core.set_editor_screens(screens);
  core.open_example();
  REQUIRE(core.dialog());
  CHECK(core.dialog()->messages.front() == "Example file not found.");
  CHECK(core.dialog()->args.path.ends_with("scn_arc_single.toml"));
  core.answer_dialog(false);
  core.set_editor_screens(installed);
  core.open_example();
  sh.frame();
  REQUIRE(core.state() == S::EDIT);
  const auto status = [&] { return std::string(core.strings().tr(core.setup_status())); };
  CHECK(status() == "Checking inputs…");
  REQUIRE(sh.until(S::READY));
  CHECK(status() == "Ready to run");
  CHECK(core.identity().master_seed == 1101);
  CHECK(core.identity().run_index == 0);
  CHECK(core.identity().scenario_id == "SCN-ARC-SINGLE");

  const auto edit = [&](const char* key, const char* text) {
    gui::UserEventArgs a;
    a.key = key;
    a.text = text;
    core.raise(E::EDIT_VALUE, a);
    sh.frame();
    REQUIRE(core.validating());
    for (int i = 0; i < 20 && core.validating(); ++i) sh.frame();
    REQUIRE_FALSE(core.validating());
  };
  edit("run.end_us", "-1");
  CHECK(core.state() == S::EDIT);
  CHECK(status() == "Fix the highlighted setting.");
  CHECK(core.field_screen("run.end_us") == gui::ScreenId::SETTINGS);
  edit("run.end_us", "180000000");
  CHECK(status() == "Ready to run");
  CHECK_FALSE(core.needs_new_id());
  edit("run.end_us", "179500000");
  CHECK(status() == "Save your changes to start.");
  CHECK(core.needs_new_id());
  CHECK_FALSE(core.id_error("SCN-ARC-SINGLE").empty());
  gui::UserEventArgs copy;
  copy.path = u8(root / "copy.toml");
  copy.text = "SCN-GUI-COPY";
  core.raise(E::SAVE, copy);
  sh.frame();
  REQUIRE(sh.until(S::READY));
  CHECK(core.identity().scenario_id == copy.text);
}

TEST_CASE("Opening another scenario verifies the requested file before discarding a draft", "[gui_engine][setup]") {
  const auto root = gtest::test_out_root() / "open-draft";
  fs::create_directories(root);
  Shell sh(root);
  auto& core = *sh.core;
  core.open_example();
  REQUIRE(sh.until(S::READY));
  gui::UserEventArgs edit;
  edit.key = "meta.title";
  edit.text = "\"Uncommitted draft\"";
  core.raise(E::EDIT_VALUE, edit);
  sh.frame();
  REQUIRE(core.has_unsaved_edits());
  const auto original = core.file_path();

  const auto candidate = root / "replacement.toml";
  std::ofstream(candidate) << "toml === invalid\n";
  gui::UserEventArgs open;
  open.path = u8(candidate);
  core.raise(E::OPEN_SCENARIO, open);
  sh.frame();
  REQUIRE(core.dialog());
  CHECK(core.dialog()->kind == gui::DialogKind::OPEN_FAILED);
  CHECK(core.file_path() == original);
  CHECK(core.has_unsaved_edits());
  core.answer_dialog(false);

  fs::copy_file(apptest::repo_root() / "scenarios/scn_blair_t1.toml", candidate, fs::copy_options::overwrite_existing);
  core.raise(E::OPEN_SCENARIO, open);
  sh.frame();
  REQUIRE(core.dialog());
  REQUIRE(core.dialog()->kind == gui::DialogKind::DISCARD_EDITS);
  std::ofstream(candidate) << "disk changed after preflight\n";
  core.answer_dialog(true);
  CHECK(core.file_path() == open.path);
  CHECK(core.identity().scenario_id == "SCN-BLAIR-T1");
}

TEST_CASE("The saved copy of a resolved scenario passes the input checks and repeats the run", "[gui_engine][setup]") {
  const auto root = gtest::test_out_root() / "resolved-copy";
  fs::remove_all(root);
  fs::create_directories(root);
  const auto run = [](const char* tag, const std::optional<fs::path>& file) {
    apptest::Case c;
    c.observe = false;
    c.tag = tag;
    c.scenario = "scn_load_base";
    c.scenario_file = file;
    if (!file) c.set_list = {"target_group[ac].count=4", "run.end_us=30000000"};
    return apptest::run(c);
  };
  const auto original = run("resolved_original", {});
  REQUIRE(original.status() == "OK");
  // A run of a file that lists the targets writes them with their records into config.resolved.toml too.
  const auto repeated = run("resolved_repeated", original.run_dir / "scenario.resolved.toml");
  REQUIRE(repeated.status() == "OK");
  struct Source {
    fs::path file;
    bool group;   // the file declares the group instead of its members
  };
  int number = 0;
  for (const Source& source : {Source{original.run_dir / "config.resolved.toml", true},
                               Source{original.run_dir / "scenario.resolved.toml", false},
                               Source{repeated.run_dir / "config.resolved.toml", false}}) {
    CAPTURE(u8(source.file));
    CHECK((apptest::read_text(source.file).find("origin.group = \"ac\"\n") == std::string::npos) == source.group);
    Shell sh(root / "runs");
    auto& core = *sh.core;
    const auto& editor = *core.editor_screens().editor;
    // The preview names every target and leads to the entry that the document holds: the group or the target itself.
    const auto check_preview = [&] {
      REQUIRE(editor.preview());
      REQUIRE(editor.preview()->targets.size() == 4);
      for (std::size_t i = 0; i < 4; ++i)
        CHECK(std::string(editor.preview()->targets[i].label) == "ac-" + std::to_string(i));
      CHECK(editor.last_validation()->source_groups.size() == (source.group ? 4u : 0u));
    };
    gui::UserEventArgs open;
    open.path = u8(source.file);
    core.raise(E::OPEN_SCENARIO, open);
    REQUIRE(sh.until(S::READY));
    CHECK_FALSE(core.has_unsaved_edits());
    check_preview();
    CHECK(editor.save_requires_copy());  // the file of a run stays as it is
    const auto recorded = apptest::read_text(source.file);
    auto parsed = sim::serial::parse_toml(recorded);
    REQUIRE(parsed.ok());
    CHECK(gui::editor::recent_scenario_title(core.strings(), parsed.root) ==
          "Load ladder base: n aircraft, k = 2, shared static periods, scheduled search");
    parsed.root.find("meta")->erase("title");
    CHECK(gui::editor::recent_scenario_title(core.strings(), parsed.root).empty());
    parsed.root.find("meta")->erase("resolution");
    CHECK(gui::editor::recent_scenario_title(core.strings(), parsed.root) == "100 targets sharing one antenna");

    gui::UserEventArgs edit;
    edit.key = "meta.title";
    edit.text = "\"A copy\"";
    core.raise(E::EDIT_VALUE, edit);
    sh.frame();
    for (int i = 0; i < 20 && core.validating(); ++i) sh.frame();
    REQUIRE_FALSE(core.validating());
    std::string messages;
    for (const auto& m : editor.last_validation()->messages) messages += m.line() + "\n";
    INFO(messages);
    CHECK(editor.last_validation()->valid);
    check_preview();

    gui::UserEventArgs save;
    save.path = u8(root / ("copy" + std::to_string(number++) + ".toml"));
    save.text = "SCN-RESOLVED-COPY";
    core.raise(E::SAVE, save);
    sh.frame();
    REQUIRE(sh.until(S::READY));
    CHECK(core.identity().scenario_id == save.text);
    check_preview();
    CHECK(apptest::read_text(sim::core::path_from_utf8(save.path)).find("resolution = ") == std::string::npos);
    CHECK(apptest::read_text(sim::core::path_from_utf8(save.path)).find("presets") == std::string::npos);
    CHECK(apptest::read_text(source.file) == recorded);
    const auto copy = run("resolved_copy", sim::core::path_from_utf8(save.path));
    REQUIRE(copy.status() == "OK");
    CHECK(copy.result_hash() == original.result_hash());
  }
}

TEST_CASE("Save and Save As protect both resolved inputs even after saving an ordinary copy", "[gui_engine][setup]") {
  const auto root = gtest::test_out_root() / "save-destinations";
  fs::remove_all(root);
  fs::create_directories(root);
  const auto input = root / "user.toml";
  auto source = apptest::read_text(apptest::repo_root() / "scenarios/scn_arc_single.toml");
  constexpr std::string_view id = R"("SCN-ARC-SINGLE")";
  source.replace(source.find(id), id.size(), R"("SCN-USER-TEST")");
  std::ofstream(input, std::ios::binary) << source;
  const auto run = apptest::run({.tag = "save_destinations", .observe = false, .scenario_file = input});
  REQUIRE(run.status() == "OK");
  const auto scenario = run.run_dir / "scenario.resolved.toml";
  const auto config = run.run_dir / "config.resolved.toml";
  const auto full = apptest::read_text(scenario);
  const auto settings = apptest::read_text(config);
  REQUIRE_FALSE(settings.empty());
  Shell sh(root / "runs");
  auto& editor = sh.services->editor_service();
  REQUIRE(editor.open(u8(scenario)));
  REQUIRE(editor.doc()->from_run());
  REQUIRE_FALSE(editor.doc()->standard_origin());
  gui::UserEventArgs save;
  save.text = "SCN-USER-NEW";
  SECTION("Save As to the companion file with a new ID") {
    save.path = u8(config);
    editor.save(save);
    CHECK(editor.last_save().error == gui::editor::SaveError::STANDARD_FILE);
    CHECK(editor.doc()->file() == scenario);
    CHECK(editor.doc()->meta_id() == "SCN-USER-TEST");
  }
  SECTION("The companion file allows replacement but cannot be read") {
    const HANDLE held = CreateFileW(config.c_str(), GENERIC_READ, FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(held != INVALID_HANDLE_VALUE);
    save.path = u8(config);
    editor.save(save);
    CloseHandle(held);
    CHECK_FALSE(editor.last_save().ok());
    CHECK(editor.doc()->file() == scenario);
  }
  SECTION("An ordinary copy may replace ordinary files only") {
    const auto copy = root / "copy.toml";
    save.path = u8(copy);
    editor.save(save);
    REQUIRE(editor.last_save().ok());
    REQUIRE_FALSE(editor.save_requires_copy());
    gui::UserEventArgs edit;
    edit.key = "meta.title";
    edit.text = R"("Edited copy")";
    editor.edit(edit);
    editor.save({});
    REQUIRE(editor.last_save().ok());
    const auto saved = apptest::read_text(copy);
    REQUIRE(saved.find("Edited copy") != saved.npos);
    save.text.clear();
    SECTION("direct path") { save.path = u8(scenario); }
    SECTION("junction to the run") {
      make_junction(root / "alias", run.run_dir);
      save.path = u8(root / "alias" / scenario.filename());
    }
    editor.save(save);
    CHECK(editor.last_save().error == gui::editor::SaveError::STANDARD_FILE);
    CHECK(editor.doc()->file() == copy);
    CHECK(apptest::read_text(copy) == saved);
    save.path = u8(input);
    editor.save(save);
    CHECK(editor.last_save().ok());
    CHECK(apptest::read_text(input) == saved);
  }
  CHECK(apptest::read_text(scenario) == full);
  CHECK(apptest::read_text(config) == settings);
}

TEST_CASE("The policy selector and the executable registration table agree in every layer", "[gui_engine][policy]") {
  Shell sh(gtest::test_out_root());
  const auto& policy = sh.services->editor_service().policy();
  const auto table = app::registration_table();
  for (const auto slot : {gui::editor::Slot::L1, gui::editor::Slot::L2, gui::editor::Slot::L3}) {
    const auto items = policy.items(slot);
    const auto layer = "L" + std::to_string(static_cast<int>(slot) + 1);
    std::vector<std::string> expected, shown;
    for (const auto& entry : apptest::embedded_registry().entries()) {
      if (!entry.is_alg() || entry.status != sim::core::registry::Status::kActive) continue;
      if (std::find(entry.layers.begin(), entry.layers.end(), layer) == entry.layers.end()) continue;
      if (std::any_of(table.begin(), table.end(), [&](const auto* reg) { return reg && reg->alg_id == entry.id; }))
        expected.push_back(entry.id);
    }
    for (const auto& item : items) shown.push_back(item.alg_id);
    CHECK(shown == expected);
  }
}

TEST_CASE("paired trials verify archived inputs, protect A, retry B and restore the original editor", "[gui_engine][trial]") {
  using Args = gui::UserEventArgs;
  fs::create_directories(gtest::test_out_root());
  fs::path dir;
  for (unsigned i = 0;; ++i) {
    dir = gtest::test_out_root() / ("paired_trial_" + std::to_string(i));
    if (fs::create_directory(dir)) break;
  }
  struct Cleanup {
    fs::path path;
    ~Cleanup() { std::error_code ec; fs::remove_all(path, ec); }
  } cleanup{dir};
  fs::create_directory(dir / "presets");
  const auto source = dir / "a.toml";
  const auto preset = dir / "presets" / "paired_test.toml";
  auto bytes = apptest::read_text(apptest::repo_root() / "scenarios/scn_arc_single.toml");
  bytes.insert(bytes.find("[run]"), "presets = [\"paired_test\"]\n\n");
  std::ofstream(source, std::ios::binary) << bytes;
  const std::string preset_bytes = "[meta]\nkind = \"PRESET\"\nformat_version = \"1.0\"\ntitle = \"Paired trial preset\"\n";
  std::ofstream(preset, std::ios::binary) << preset_bytes;
  Shell sh(dir / "runs");
  auto& c = *sh.core;
  const auto ready = [&] {
    sh.frame();
    const bool valid = sh.until(S::READY, 5000);
    if (!valid) for (const auto& m : c.editor_screens().editor->validation_messages())
      WARN(m.rule << " " << m.path << " " << m.text);
    REQUIRE(valid);
    REQUIRE_FALSE(c.validating());
  };
  Args a;
  a.path = u8(source);
  c.raise(E::OPEN_SCENARIO, a);
  ready();
  Args policy;
  policy.field = Args::RunField::POLICY;
  policy.policy_plugins = std::vector<std::string>{"ALG-EDF-v1", "ALG-DM-v1"};
  c.raise(E::EDIT_VALUE, policy);
  ready();
  c.set_speed(0);
  c.raise(E::START, {});
  REQUIRE(sh.until(S::FINISHED));
  const auto folder = c.session().outcome()->run_folder;
  const auto marker = sim::core::path_from_utf8(folder) / "DONE";
  const auto original_done = apptest::read_text(marker);
  const auto untouched = [&] {
    CHECK(apptest::read_text(source) == bytes);
    CHECK(apptest::read_text(marker) == original_done);
  };

  SECTION("repeat uses the run-only dispatch override and preserves the original input and baseline") {
    const auto first_hash = c.session().outcome()->result.result_hash;
    c.raise(E::RERUN_SAME, {});
    sh.frame();
    REQUIRE(c.dialog());
    REQUIRE(c.dialog()->kind == gui::DialogKind::OVERWRITE);
    c.answer_dialog(true, Args::StartChoice::OTHER_ROOT, u8(dir / "repeat"));
    REQUIRE(sh.until(S::FINISHED));
    REQUIRE(c.rerun());
    CHECK(c.rerun()->finished);
    CHECK(c.rerun()->same());
    const auto& repeated = *c.session().outcome();
    CHECK(repeated.result.result_hash == first_hash);
    CHECK(repeated.run_folder != folder);
    CHECK(repeated.diagnosis.policy == "Static+DM");
    REQUIRE(c.view().rs);
    CHECK(std::any_of(c.view().rs->plugins.begin(), c.view().rs->plugins.end(),
                      [](const auto& p) { return p.alg_id == "ALG-DM-v1"; }));
    untouched();
  }

  SECTION("a baseline whose source has other settings in this program names the remedy") {
    // As recorded by a version with other settings: the same inputs, another configuration hash.
    auto manifest = sim::serial::parse_json(apptest::read_text(sim::core::path_from_utf8(folder) / "manifest.json"));
    REQUIRE(manifest.ok);
    manifest.value.find("config")->set("hash", sim::serial::Value::string(std::string(64, '0')));
    std::string recorded;
    REQUIRE(sim::serial::write_json(manifest.value, recorded).ok());
    std::ofstream(sim::core::path_from_utf8(folder) / "manifest.json", std::ios::binary) << recorded;
    std::ofstream(marker, std::ios::binary) << sim::log::done_text("OK", manifest.value.find("results")->find("result_hash")->as_string(),
        sim::hash::to_hex(sim::hash::sha256(recorded)));
    c.change_policy_for_comparison(folder);
    REQUIRE(c.choosing_policy());
    CHECK_FALSE(c.locate_trial_source(u8(source)));
    const std::string other_settings =
        "Baseline A's source gives other settings in this version of PHAROS. Run it again and use the new run as Baseline A.";
    CHECK(c.trial_issue() == other_settings);
    std::ofstream(preset, std::ios::app) << "# changed\n";
    CHECK_FALSE(c.locate_trial_source(u8(source)));
    CHECK(c.trial_issue() == "This source or its presets do not reproduce Baseline A.");
    CHECK_FALSE(c.preparing_candidate());
  }

  SECTION("an unrelated dirty editor survives a failed source lookup, protected copy and discard") {
    Args other;
    other.path = u8(apptest::repo_root() / "scenarios/scn_blair_t1.toml");
    c.raise(E::OPEN_SCENARIO, other);
    ready();
    Args edit;
    edit.key = "meta.title";
    edit.text = "\"Uncommitted draft\"";
    c.raise(E::EDIT_VALUE, edit);  // Still queued when the archived report opens a trial.
    std::ofstream(preset, std::ios::app) << "# changed\n";
    c.change_policy_for_comparison(folder);
    REQUIRE(c.choosing_policy());
    CHECK_FALSE(c.preparing_candidate());
    CHECK_FALSE(c.locate_trial_source(other.path));
    CHECK_FALSE(c.locate_trial_source(u8(source)));
    CHECK(c.trial_issue() == "This source or its presets do not reproduce Baseline A.");
    CHECK(c.has_unsaved_edits());
    std::ofstream(preset, std::ios::binary) << preset_bytes;
    REQUIRE(c.locate_trial_source(u8(source)));
    ready();
    REQUIRE(c.protected_inputs());
    CHECK(c.candidate_components() == *policy.policy_plugins);
    CHECK_FALSE(c.policy_changed());
    c.raise(E::EDIT_VALUE, edit);
    sh.frame();
    CHECK_FALSE(c.has_unsaved_edits());
    Args copy;
    copy.path = u8(source);
    copy.text = "SCN-TRIAL-COPY";
    CHECK_FALSE(c.make_candidate_copy(copy));
    copy.path = u8(marker.parent_path() / "copy.toml");
    CHECK_FALSE(c.make_candidate_copy(copy));
    CHECK_FALSE(fs::exists(sim::core::path_from_utf8(copy.path)));
    copy.path = u8(dir / "other" / "copy.toml");
    fs::create_directories(dir / "other");
    CHECK_FALSE(c.make_candidate_copy(copy));
    CHECK_FALSE(fs::exists(sim::core::path_from_utf8(copy.path)));
    copy.path = u8(dir / "copy.toml");
    copy.text = "SCN-ARC-SINGLE";
    CHECK_FALSE(c.make_candidate_copy(copy));
    copy.text = "SCN-TRIAL-COPY";
    const bool copied = c.make_candidate_copy(copy);
    INFO(c.trial_issue());
    REQUIRE(copied);
    ready();
    CHECK(c.modified_trial());
    CHECK(fs::equivalent(sim::core::path_from_utf8(c.file_path()), sim::core::path_from_utf8(copy.path)));
    CHECK(apptest::read_text(sim::core::path_from_utf8(copy.path)).find("paired_test") != std::string::npos);
    CHECK(apptest::read_text(sim::core::path_from_utf8(copy.path)).find("[logging]") == std::string::npos);
    Args save_as;
    save_as.path = u8(source);
    c.raise(E::SAVE, save_as);
    sh.frame();
    untouched();
    save_as.path = u8(dir / "another-copy.toml");
    c.raise(E::SAVE, save_as);
    ready();
    CHECK(fs::equivalent(sim::core::path_from_utf8(c.file_path()), sim::core::path_from_utf8(save_as.path)));
    c.raise(E::EDIT_VALUE, edit);
    sh.frame();
    c.leave_trial();
    REQUIRE(c.dialog());
    c.answer_dialog(false);
    CHECK(c.modified_trial());
    c.leave_trial();
    c.answer_dialog(true);
    CHECK_FALSE(c.choosing_policy());
    CHECK(c.state() == S::EDIT);
    CHECK(c.has_unsaved_edits());
    CHECK(fs::equivalent(sim::core::path_from_utf8(c.file_path()), sim::core::path_from_utf8(other.path)));
    REQUIRE(c.editor_screens().editor->doc()->find("meta.title"));
    CHECK(c.editor_screens().editor->doc()->find("meta.title")->as_string() == "Uncommitted draft");
    untouched();
  }

  SECTION("running independently releases pairing and keeps the original report for Close") {
    c.change_policy_for_comparison();
    ready();
    Args index;
    index.field = Args::RunField::RUN_INDEX;
    index.value = 3;
    c.raise(E::EDIT_VALUE, index);
    ready();
    c.run_independently();
    CHECK_FALSE(c.choosing_policy());
    CHECK(c.baseline_folder().empty());
    c.raise(E::START, {});
    REQUIRE(sh.until(S::FINISHED));
    CHECK(c.session().outcome()->run_folder != folder);
    CHECK(c.identity().run_index == 3);
    c.change_policy_for_comparison(folder);
    ready();
    REQUIRE(c.preparing_candidate());
    CHECK(c.identity().run_index == 0);
    c.leave_trial();
    REQUIRE(c.state() == S::FINISHED);
    CHECK(c.identity().run_index == 3);
    c.raise(E::CLOSE, {});
    sh.frame();
    REQUIRE(c.state() == S::FINISHED);
    CHECK(c.session().outcome()->run_folder == folder);
    untouched();
  }

  SECTION("A survives clear, reset, same-folder start, random mismatch, rejection, abort and retry") {
    c.change_policy_for_comparison();
    ready();
    REQUIRE(c.preparing_candidate());
    CHECK_FALSE(c.policy_changed());
    Args force;
    force.choice = Args::StartChoice::OVERWRITE;
    c.raise(E::START, force);
    sh.frame();
    CHECK(c.state() == S::READY);
    CHECK_FALSE(c.dialog());
    REQUIRE_FALSE(c.session().active());
    untouched();
    Args clear;
    clear.field = Args::RunField::POLICY;
    c.raise(E::EDIT_VALUE, clear);
    ready();
    CHECK(c.policy_changed());
    c.reset_candidate();
    ready();
    CHECK_FALSE(c.policy_changed());
    CHECK(c.candidate_components() == *policy.policy_plugins);
    c.raise(E::EDIT_VALUE, clear);
    ready();
    Args index;
    index.field = Args::RunField::RUN_INDEX;
    index.value = 2;
    c.raise(E::EDIT_VALUE, index);
    ready();
    c.raise(E::START, {});
    sh.frame();
    CHECK_FALSE(c.random_inputs_match());
    CHECK_FALSE(c.session().active());
    c.restore_random_inputs();
    ready();
    REQUIRE(c.random_inputs_match());
    std::ofstream(preset, std::ios::app) << "# changed\n";
    c.raise(E::START, {});
    sh.frame();
    CHECK_FALSE(c.session().active());
    std::ofstream(preset, std::ios::binary) << preset_bytes;
    sh.remove_source_at_launch = true;
    c.raise(E::START, {});
    sh.frame();
    REQUIRE(sh.until(S::READY, 5000));
    REQUIRE(c.session().outcome());
    CHECK(c.session().outcome()->result.status == gui::RunStatus::REJECTED);
    c.set_out_root(u8(dir / "candidate"));
    c.retry_candidate();
    ready();
    c.session_file().start_paused = true;
    c.raise(E::START, {});
    REQUIRE(sh.until(S::PAUSED, 5000));
    Args stop;
    stop.confirm = Args::Answer::YES;
    c.raise(E::STOP, stop);
    REQUIRE(sh.until(S::ABORTED));
    REQUIRE(c.choosing_policy());
    const auto aborted = c.session().outcome()->run_folder;
    Args pair;
    pair.path = c.baseline_folder();
    pair.path2 = aborted;
    c.raise(E::OPEN_PAIR, pair);
    sh.frame();
    CHECK(c.state() == S::ABORTED);
    CHECK_FALSE(c.trial_issue().empty());
    fs::rename(marker, marker.parent_path() / "moved-DONE");
    c.retry_candidate();
    CHECK(c.state() == S::ABORTED);
    fs::rename(marker.parent_path() / "moved-DONE", marker);
    c.retry_candidate();
    ready();
    CHECK(c.candidate_components() == std::vector<std::string>{"ALG-EDF-v1"});
    c.session_file().start_paused = false;
    c.keep_run_view = true;
    c.raise(E::START, force);
    REQUIRE(sh.until(S::FINISHED));
    sh.frame();
    REQUIRE(c.state() == S::FINISHED);
    REQUIRE(c.session().outcome());
    const auto saved_b = c.session().outcome()->run_folder;
    pair.path2 = saved_b;
    c.raise(E::OPEN_PAIR, pair);
    REQUIRE(sh.until(S::COMPARE));
    CHECK(c.guided_pair());
    CHECK(c.candidate_folder() == saved_b);
    c.raise(E::CLOSE, {});
    REQUIRE(sh.until(S::FINISHED));
    c.leave_trial();
    CHECK_FALSE(c.choosing_policy());
    CHECK(c.session().outcome()->run_folder == folder);
    CHECK(c.has_policy_override());

    // A saved B remains usable from A's archived report with no verified editable source.
    Args other;
    other.path = u8(apptest::repo_root() / "scenarios/scn_blair_t1.toml");
    c.raise(E::OPEN_SCENARIO, other);
    ready();
    std::ofstream(preset, std::ios::app) << "# changed\n";
    c.change_policy_for_comparison(folder);
    REQUIRE(c.choosing_policy());
    REQUIRE_FALSE(c.preparing_candidate());
    pair.path = c.baseline_folder();
    c.raise(E::OPEN_PAIR, pair);
    REQUIRE(sh.until(S::COMPARE));
    CHECK(c.guided_pair());
    CHECK(c.candidate_folder() == saved_b);
    c.raise(E::CLOSE, {});
    REQUIRE(sh.until(S::READY));
    pair.path2 = pair.path;
    c.raise(E::OPEN_PAIR, pair);
    REQUIRE(sh.until(S::COMPARE));
    CHECK(c.guided_pair());
    CHECK(c.candidate_folder() == c.baseline_folder());
    c.raise(E::CLOSE, {});
    REQUIRE(sh.until(S::READY));
    c.leave_trial();
    CHECK_FALSE(c.choosing_policy());
    CHECK(fs::equivalent(sim::core::path_from_utf8(c.file_path()), sim::core::path_from_utf8(other.path)));
    untouched();
  }
}
