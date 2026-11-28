// SPDX-License-Identifier: MIT
#include "gui/model/demo_services.hpp"

#include <filesystem>

namespace sim::gui {

namespace {

std::string folder_of(const std::string& path) {
  return std::filesystem::path(std::u8string(path.begin(), path.end())).parent_path().generic_string();
}

}  // namespace

bool DemoEditor::prepare_open(const std::string& path) {
  open_messages_.clear();
  if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".bad") == 0) {
    open_messages_.push_back("E-CFG  CFG_TOML_SYNTAX  " + path + ":1:1  -  -  the file is not TOML 1.0");
    return false;
  }
  return true;
}

bool DemoEditor::open(const std::string& path) {
  if (!prepare_open(path)) return false;
  loaded_ = true;
  path_ = path;
  scenario_id_ = "SCN-FAKE-DEMO";
  dirty_ = false;
  validated_ = false;
  edits_ = 0;
  validated_edits_ = 0;
  restart_validation();
  return true;
}

void DemoEditor::create(const UserEventArgs& args) {
  loaded_ = true;
  path_.clear();
  scenario_id_ = args.text.empty() ? "SCN-USER-1" : args.text;
  dirty_ = true;  // NEW leaves the document unsaved (13.3.4)
  validated_ = false;
  ++edits_;
  restart_validation();
}

void DemoEditor::edit(const UserEventArgs& args) {
  if (args.field == UserEventArgs::RunField::SEED) {
    seed_ = args.value;  // the run-control box: no dirty (13.2.4)
  } else if (args.field == UserEventArgs::RunField::RUN_INDEX) {
    run_index_ = static_cast<std::uint32_t>(args.value);
  } else {
    ++edits_;
    dirty_ = true;
  }
  restart_validation();
}

IEditorService::SaveCheck DemoEditor::check_save(const UserEventArgs& args) const {
  SaveCheck c;
  c.valid = validated_ && !validating_;
  c.same_bytes = validated_ && validated_edits_ == edits_;
  c.same_path = args.path.empty() || args.path == path_;
  c.same_folder = c.same_path || folder_of(args.path) == folder_of(path_);
  return c;
}

void DemoEditor::save(const UserEventArgs& args) {
  if (!args.path.empty()) path_ = args.path;
  dirty_ = false;
}

void DemoEditor::restart_validation() {
  validating_ = true;
  restart_pending_ = true;
}

void DemoEditor::close() {
  loaded_ = false;
  path_.clear();
  scenario_id_.clear();
  dirty_ = false;
  validating_ = false;
  validated_ = false;
}

void DemoEditor::poll(std::int64_t wall_us, std::vector<SystemEvent>& out) {
  if (!loaded_ || !validating_) return;
  if (restart_pending_) {  // Algorithm 13.3: the debounce runs from the last edit
    restart_pending_ = false;
    restart_at_ = wall_us;
  }
  if (wall_us - restart_at_ < debounce_us_) return;
  validating_ = false;
  validated_ = true;
  validated_edits_ = edits_;
  SystemEvent e{GuiEvent::VALIDATION_DONE, {}};
  e.attrs.valid = true;
  e.attrs.saved = !dirty_;
  out.push_back(e);
}

ScenarioIdentity DemoEditor::identity() const {
  ScenarioIdentity id;
  id.scenario_id = scenario_id_;
  id.master_seed = seed_;
  id.run_index = run_index_;
  id.policy_name = loaded_ ? "EDF" : "";
  return id;
}

StartRequest DemoEditor::start_request(UserEventArgs::StartChoice choice, const std::string& other_root) const {
  StartRequest r;
  r.scenario_file = path_;
  r.master_seed = seed_;
  r.run_index = run_index_;
  r.out_root = choice == UserEventArgs::StartChoice::OTHER_ROOT && !other_root.empty() ? other_root : out_root_;
  r.overwrite = choice == UserEventArgs::StartChoice::OVERWRITE;
  r.speed_pm = speed_pm_;
  r.gui = gui_;
  return r;
}

EngineSession::RunFn FakeLauncher::make_run(const StartRequest& req) {
  FakeRunConfig cfg = base_;
  cfg.master_seed = req.master_seed;
  cfg.run_index = req.run_index;
  cfg.gui = req.gui;
  cfg.observer.speed_pm = req.speed_pm;
  const auto key = std::make_tuple(req.out_root, req.master_seed, req.run_index);
  if (started_.contains(key) && !req.overwrite) {
    cfg.reject_output_exists = true;  // the run folder exists (13.3a.2 row 16)
  } else {
    started_.insert(key);
  }
  return [cfg](EngineChannels& ch) { return run_fake(ch, cfg); };
}

}  // namespace sim::gui
