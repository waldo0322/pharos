// SPDX-License-Identifier: MIT
#include "gui/model/shell_core.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "app/platform/platform.hpp"
#include "core/serial/jcs.hpp"
#include "core/utf8_path.hpp"
#include "gui/editor/editor_service.hpp"
#include "gui/panels/runctl/run_folder.hpp"

namespace sim::gui {
namespace fs = std::filesystem;
namespace {
using Field = UserEventArgs::RunField;
std::string utf8(const fs::path& path) {
  const auto s = path.u8string();
  return {s.begin(), s.end()};
}

std::vector<std::string> delivery_order(const editor::EditorService* service) {
  std::vector<std::string> result;
  const auto* checked = service ? service->last_validation() : nullptr;
  const auto* order = checked && checked->valid && checked->config ? checked->config->tree.find_path("policy.order") : nullptr;
  if (order && order->is_array())
    for (const auto& component : order->as_array())
      if (component.is_string()) result.push_back(component.as_string());
  return result;
}

UserEventArgs random_field(Field field, std::int64_t value) {
  UserEventArgs args;
  args.field = field;
  args.value = value;
  return args;
}

constexpr const char* kOtherSettings =
    "Baseline A's source gives other settings in this version of PHAROS. Run it again and use the new run as Baseline A.";

}  // namespace

bool ShellCore::baseline_intact() {
  if (!trial_) return false;
  const auto current = replay_.read_baseline(baseline_folder());
  if (current && current->manifest_hash == trial_->a.manifest_hash) {
    // A retained run may have a relative launch path. Use the folder and identity
    // from this digest verification for the protected destination and its repair.
    trial_->a.folder = current->folder;
    trial_->a.identity = current->identity;
    trial_->a.components = current->components;
    trial_->a.delivery_order = current->delivery_order;
    return true;
  }
  trial_issue_ = "Baseline A moved or its run record changed. Restore the recorded folder and retry.";
  return false;
}

bool ShellCore::commit_trial_edits() {
  if (!commit_typed()) return false;
  // Apply the departing editor's inputs. Other commands can release the displayed source.
  if (std::any_of(queue_.begin(), queue_.end(), [](const Queued& q) { return q.event != GuiEvent::EDIT_VALUE; }))
    return false;
  if (!queue_.empty()) end_frame();
  return true;
}

void ShellCore::change_policy_for_comparison(const std::string& saved_folder) {
  if (!commit_trial_edits()) return;
  if (trial_ || dialog_ || engine_alive(state()) || state() == GuiState::REPLAY || state() == GuiState::COMPARE) return;
  const bool saved = !saved_folder.empty();
  if (!saved && state() != GuiState::FINISHED) return;
  auto a = saved ? replay_.read_baseline(saved_folder) : completed_;
  if (!a || (!saved && (!session().outcome() || a->result_hash != result_hash_hex(session().outcome()->result)))) {
    notice("The completed run record could not be verified.");
    return;
  }
  trial_ = Trial{std::move(*a)};
  if (!baseline_intact()) return;
  if (!saved && choose_source(file_path())) return;
  // Only verified files can open a candidate editor, even when a different scenario is already open.
  for (const auto& [name, digest] : trial_->a.inputs) {
    const auto relative = core::path_from_utf8(name);
    if (relative.has_root_path() || std::find(relative.begin(), relative.end(), "..") != relative.end()) continue;
    const auto library = editor_screens_.template_folder;
    if (choose_source(utf8(library.parent_path() / relative)) || choose_source(utf8(library / relative.filename()))) return;
  }
  for (const auto& recent : session_file_.recent_files) if (choose_source(recent)) return;
  trial_issue_ = trial_->other_settings ? kOtherSettings
      : "Locate the source scenario and presets used by Baseline A, or choose a saved B.";
}

bool ShellCore::choose_source(const std::string& source) {
  if (!editor().verified_source(trial_->a, source, &trial_->other_settings)) return false;
  if (preparing_candidate()) {
    const bool terminal = state() == GuiState::FINISHED || state() == GuiState::ABORTED;
    if (terminal) raise(GuiEvent::BACK_TO_EDIT, {});
    // Rebind the source without losing the choice being retried. A modified copy already has its own file.
    if (!trial_->modified) {
      UserEventArgs policy;
      policy.field = Field::POLICY;
      if (editor().has_policy_override()) {
        policy.policy_plugins = editor().effective_components();
        policy.policy_delivery_order = delivery_order(editor().panel_editor());
      }
      const auto id = editor().identity();
      if (!editor().open(source)) return false;
      raise(GuiEvent::EDIT_VALUE, policy);
      raise(GuiEvent::EDIT_VALUE, random_field(Field::SEED, id.master_seed));
      raise(GuiEvent::EDIT_VALUE, random_field(Field::RUN_INDEX, id.run_index));
    }
    trial_->source = source;
    trial_issue_.clear();
    select_run_policy();
    reveal({ScreenId::POLICY, DestinationKind::FIELD, "policy.plugins"});
    return true;
  }
  auto next = editor().candidate_editor();
  if (!next || !next->open(source)) return false;
  trial_->source = source;
  trial_origins_.push_back(TrialOrigin{fsm_, display_, last_run_id_, last_run_folder_, rerun_, completed_,
      editor_screens_.run_policy, example_job_detail_, apply_gui_pending_, std::move(candidate_editor_),
      std::move(candidate_session_)});
  candidate_editor_ = std::move(next);
  candidate_session_ = std::make_unique<EngineSession>(clock_);
  fsm_ = GuiFsm{};
  EventAttrs opened;
  opened.s0_ok = true;
  history_.push_back(fsm_.apply(GuiEvent::OPEN_SCENARIO, opened));
  last_run_folder_.clear();
  last_run_id_.clear();
  completed_.reset();
  rerun_.reset();
  display_.selection = {};
  trial_issue_.clear();
  select_run_policy();
  reset_candidate();
  restore_random_inputs();
  reveal({ScreenId::POLICY, DestinationKind::FIELD, "policy.plugins"});
  return true;
}

bool ShellCore::locate_trial_source(const std::string& source) {
  if (!commit_trial_edits()) return false;
  if (!trial_ || dialog_ || engine_alive(state()) || state() == GuiState::REPLAY || state() == GuiState::COMPARE ||
      source.empty()) return false;
  if (!baseline_intact()) {
    const auto relocated = replay_.read_baseline(source);
    if (!relocated || relocated->manifest_hash != trial_->a.manifest_hash) return false;
    trial_->a.folder = relocated->folder;
    trial_issue_.clear();
    if (trial_->source.empty() || !editor().verified_source(trial_->a, trial_->source))
      trial_issue_ = "Locate the source scenario and presets used by Baseline A.";
    return true;
  }
  trial_->other_settings = false;
  if (choose_source(source)) return true;
  trial_issue_ = trial_->other_settings ? kOtherSettings : "This source or its presets do not reproduce Baseline A.";
  return false;
}

bool ShellCore::random_inputs_match() const {
  if (!trial_) return true;
  const auto id = editor().identity();
  return id.master_seed == trial_->a.identity.master_seed && id.run_index == trial_->a.identity.run_index;
}

bool ShellCore::policy_changed() const {
  if (!preparing_candidate() || validating() || config_hash().empty()) return false;
  const auto ids = editor().effective_components();
  if (!ids.empty() && ids != trial_->a.components) return true;
  const auto* service = editor().panel_editor();
  if (service && delivery_order(service) != trial_->a.delivery_order.value_or(std::vector<std::string>{})) return true;
  if (!trial_->modified) return false;
  const auto* checked = service ? service->last_validation() : nullptr;
  if (!checked || !checked->valid || !checked->config) return false;
  // The required new copy ID, source path and writer metadata are not experimental changes.
  // Both content hashes identify immutable inputs to this comparison across GUI frames.
  struct Memo { std::string baseline, candidate; bool changed = false; };
  static thread_local Memo memo;
  const auto hash = config_hash();
  if (memo.baseline == trial_->a.manifest_hash && memo.candidate == hash) return memo.changed;
  std::ifstream file(core::path_from_utf8(trial_->a.folder) / "manifest.json", std::ios::binary);
  if (!file) return false;
  const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  auto parsed = serial::parse_json(bytes);
  auto* config = parsed.value.find("config");
  auto* baseline = config ? config->find("resolved") : nullptr;
  if (!parsed.ok || !baseline || !baseline->is_object()) return false;
  auto candidate = serial::to_json(checked->config->tree);
  const std::array<std::string_view,1> excluded{"meta"};
  serial::prune_paths(*baseline, excluded);
  serial::prune_paths(candidate, excluded);
  const auto original = serial::jcs_sha256_hex(*baseline), updated = serial::jcs_sha256_hex(candidate);
  memo = {trial_->a.manifest_hash, hash, !original.empty() && !updated.empty() && original != updated};
  return memo.changed;
}

void ShellCore::reset_candidate() {
  if (!preparing_candidate()) return;
  UserEventArgs args;
  args.field = Field::POLICY;
  args.policy_plugins = trial_->a.components;
  args.policy_delivery_order = trial_->a.delivery_order.value_or(std::vector<std::string>{});
  select_run_policy();
  raise(GuiEvent::EDIT_VALUE, args);
}

void ShellCore::restore_random_inputs() {
  if (!preparing_candidate()) return;
  raise(GuiEvent::EDIT_VALUE, random_field(Field::SEED, trial_->a.identity.master_seed));
  raise(GuiEvent::EDIT_VALUE, random_field(Field::RUN_INDEX, trial_->a.identity.run_index));
}

bool ShellCore::make_candidate_copy(const UserEventArgs& args) {
  if (!preparing_candidate() || !can_edit_scenario(state()) || !commit_typed() || !baseline_intact()) return false;
  if (!editor().verified_source(trial_->a, trial_->source) ||
      (protected_inputs() && (editor().has_unsaved_edits() || !editor().hashes_match()))) {
    trial_issue_ = "Locate the verified source scenario before copying.";
    return false;
  }
  std::error_code ec;
  const auto target = fs::absolute(core::path_from_utf8(args.path), ec);
  auto parent = ec ? fs::path{} : fs::canonical(target.parent_path(), ec);
  if (ec || parent.empty()) { trial_issue_ = "Choose an existing folder for the copy."; return false; }
  const auto baseline = fs::canonical(core::path_from_utf8(baseline_folder()), ec);
  if (ec) { trial_issue_ = "Baseline A's folder is unavailable."; return false; }
  // Both directories are canonical. Only the ancestor at A's depth can be A itself.
  const auto depth = std::distance(baseline.begin(), baseline.end());
  for (auto n = std::distance(parent.begin(), parent.end()); n > depth; --n) parent = parent.parent_path();
  if (fs::equivalent(parent, baseline, ec) || ec) {
    trial_issue_ = "Save the copy outside the Baseline A folder.";
    return false;
  }
  trial_issue_ = editor().copy_candidate(trial_->a, args);
  if (!trial_issue_.empty()) return false;
  trial_->modified = true;
  editor_screens_.run_policy = false;
  process_system({GuiEvent::FILES_CHANGED, {}});
  reveal({ScreenId::POLICY, DestinationKind::SECTION, "alg"});
  return true;
}

bool ShellCore::candidate_destination_is_a(const UserEventArgs& args) const {
  auto root = core::path_from_utf8(args.choice == UserEventArgs::StartChoice::OTHER_ROOT ? args.path : session_file_.out_root);
  if (root.is_relative()) {
    const auto& library = editor_screens_.template_folder;
    root = (library.empty() ? platform::deploy_root() : library.parent_path()) / root;
  }
  const auto id = editor().identity();
  const auto target = runctl::run_folder(utf8(root), config_hash(), id.scenario_id, id.master_seed, id.run_index);
  std::error_code ec;
  if (!target) return false;
  const auto protected_folder = fs::canonical(core::path_from_utf8(baseline_folder()), ec);
  if (ec) return true;
  const auto path = fs::weakly_canonical(core::path_from_utf8(*target), ec);
  if (ec) return true;
  // Protect A, a new folder inside A, and an ancestor whose replacement could erase A.
  const auto contains = [&](fs::path child, const fs::path& ancestor) {
    const auto depth = std::distance(ancestor.begin(), ancestor.end());
    auto remaining = std::distance(child.begin(), child.end());
    if (remaining < depth) return false;
    while (remaining-- > depth) child = child.parent_path();
    if (!fs::exists(child, ec)) return static_cast<bool>(ec);
    const bool same = fs::equivalent(child, ancestor, ec);
    return ec || same;
  };
  if (contains(path, protected_folder)) return true;
  if (!fs::exists(path, ec)) return static_cast<bool>(ec);
  return contains(protected_folder, path);
}

bool ShellCore::check_candidate_start(const UserEventArgs& args) {
  if (!baseline_intact()) return false;
  if (!editor().verified_source(trial_->a, trial_->source))
    trial_issue_ = "Baseline A's source or presets changed. Locate the recorded inputs.";
  else if (!random_inputs_match()) trial_issue_ = "Restore A's random inputs or run independently.";
  else if (candidate_destination_is_a(args)) trial_issue_ = "Choose another output destination to protect Baseline A.";
  else if (!policy_changed()) trial_issue_ = "Choose a different policy.";
  else { trial_issue_.clear(); return true; }
  notice(trial_issue_);
  return false;
}

void ShellCore::retry_candidate() {
  if (!trial_ || !baseline_intact()) return;
  if (!preparing_candidate()) {
    trial_issue_ = "Locate the source scenario and presets used by Baseline A.";
    return;
  }
  if (!editor().verified_source(trial_->a, trial_->source)) {
    trial_issue_ = "Locate the source scenario and presets used by Baseline A.";
    return;
  }
  trial_issue_.clear();
  if (state() == GuiState::FINISHED || state() == GuiState::ABORTED) raise(GuiEvent::BACK_TO_EDIT, {});
  else if (can_edit_scenario(state())) editor().restart_validation();
  select_run_policy();
  reveal({ScreenId::POLICY, DestinationKind::FIELD, "policy.plugins"});
}

void ShellCore::run_independently() {
  if (!preparing_candidate() || !can_edit_scenario(state()) || !commit_typed()) return;
  trial_.reset();
  trial_issue_.clear();
  // Keep the suspended document available when the independent run and scenario are closed.
}

void ShellCore::leave_trial() {
  if (!trial_ || dialog_ || engine_alive(state())) return;
  const bool pending_edit = std::any_of(queue_.begin(), queue_.end(), [](const Queued& q) {
    return q.event == GuiEvent::EDIT_VALUE && q.args.field == Field::NONE;
  });
  if (preparing_candidate() && (has_unsaved_edits() || pending_edit || typed_edit)) {
    leave_pending_ = true;
    dialog_ = PendingDialog{DialogKind::DISCARD_EDITS, GuiEvent::CLOSE, {}, {}};
  } else finish_leave();
}

void ShellCore::finish_leave() {
  const bool restore_editor = !trial_ || preparing_candidate();
  queue_.clear();
  typed_edit.reset();
  open_requests_.clear();
  trial_.reset();
  trial_issue_.clear();
  comparison_refusal_.clear();
  if (restore_editor && !trial_origins_.empty()) {
    auto old = std::move(trial_origins_.back());
    trial_origins_.pop_back();
    candidate_editor_ = std::move(old.editor);
    candidate_session_ = std::move(old.session);
    fsm_ = old.fsm;
    display_ = std::move(old.display);
    last_run_id_ = std::move(old.last_id);
    last_run_folder_ = std::move(old.last_folder);
    completed_ = std::move(old.completed);
    rerun_ = std::move(old.rerun);
    editor_screens_.run_policy = old.run_policy;
    example_job_detail_ = old.example_detail;
    apply_gui_pending_ = old.apply_gui;
    build_view();
  }
  trial_return_ = true;
}

}  // namespace sim::gui
