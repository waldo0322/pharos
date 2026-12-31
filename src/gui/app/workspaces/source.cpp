// SPDX-License-Identifier: MIT
#include "gui/display/policy_identity.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/file_dialogs.hpp"
#include "app/platform/platform.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "core/utf8_path.hpp"
#include <algorithm>
#include <fstream>
#include "gui/panels/runctl/run_control_model.hpp"
#ifdef PHAROS_RECORDING_SERVICE
#include "gui/replay/replay_service.hpp"
#endif
#ifdef PHAROS_COMPARE_PANEL
#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/compare/compare_folder.hpp"
#endif

namespace sim::gui {
namespace fs = std::filesystem;
namespace {
std::string value(const serial::Value* object, const char* name) {
  const auto* v = object ? object->find(name) : nullptr;
  if (v && v->is_string()) return v->as_string();
  if (v && v->is_int()) return std::to_string(v->as_int());
  return {};
}
}
const ShellUi::SaveFailureReason& ShellUi::save_failure_reason() {
  if (failed_save_) return *failed_save_;
  auto& reason = failed_save_.emplace();
  reason.message = "Not saved: the run folder could not be completed. No cause was recorded.";
  reason.retained = "No temporary run folder was found. Choose a writable output destination in Setup and run again.";
  const auto* outcome = core_.session().outcome();
  if (!outcome) return reason;
  if (!outcome->result.output_error.empty()) {
    reason.message = "Not saved: " + outcome->result.output_error;
    reason.retained = "This attempt wrote no run files.";
    return reason;
  }
  const auto& attempted = outcome->diagnosis.destination;
  const auto& path = !attempted.empty() ? attempted :
      !outcome->run_folder.empty() ? outcome->run_folder : core_.view().run_folder;
  std::error_code ec;
  const std::string work = std::string(path) + ".tmp";
  const fs::path temporary = core::path_from_utf8(work);
  if (!outcome->result.recovery_error.empty()) {
    reason.message = "Not saved: " + outcome->result.recovery_error;
    reason.retained = "You can also choose a different output destination in Setup.";
    if (!path.empty() && fs::is_directory(temporary, ec)) reason.temporary = work;
    return reason;
  }
  if (!path.empty()) {
    if (fs::is_directory(temporary, ec)) {
      reason.temporary = work;
      const bool blocked_marker = fs::is_directory(temporary / "DONE", ec);
      const bool blocked_manifest = fs::is_directory(temporary / "manifest.json", ec);
      bool complete = false;
#ifdef PHAROS_COMPARE_PANEL
      static const auto schema = replay::embedded_manifest_schema();
      compare::CompareFolder verified;
      complete = schema && compare::check_staging_folder(temporary, *schema, verified).ok();
#endif
      std::string advice = "Choose a different output destination before running again.";
      if (blocked_manifest || blocked_marker) {
        const std::string name = blocked_manifest ? "manifest.json" : "DONE";
        reason.message = "Not saved: the run folder could not be completed because a folder named " + name +
            (blocked_manifest ? " stands where the run manifest is written." : " stands where the completion file is written.");
        advice = "Before the next run saves to this run folder, remove the folder named " + name + " from it.";
      } else if (outcome->diagnosis.stop && !outcome->diagnosis.stop->message.empty()) {
        reason.message = "Not saved: " + outcome->diagnosis.stop->message;
      } else if (complete) {
        reason.message = fs::is_regular_file(temporary / "DONE", ec) ?
            "Not saved: the completed temporary folder could not be moved to its destination." :
            "Not saved: the completion file could not be put in place.";
      }
      if (complete) reason.retained = "All records of this run are in the temporary run folder.";
      else {
        std::vector<std::string> files;
        for (fs::directory_iterator it(temporary, ec), end; !ec && it != end; it.increment(ec)) {
          if (it->is_regular_file(ec)) {
            const auto filename = it->path().filename().u8string();
            files.emplace_back(filename.begin(), filename.end());
          }
        }
        std::sort(files.begin(), files.end());
        std::string names;
        for (const auto& file : files) {
          if (!names.empty()) names += ", ";
          names += file;
        }
        if (ec) reason.retained = "The temporary run folder could not be fully inspected.";
        else if (names.empty()) reason.retained = "No files were found in the temporary run folder.";
        else reason.retained = "Files written before the failure: " + names + ".";
        if (!names.empty())
          reason.retained += blocked_manifest ? " They may be incomplete; the run manifest was not written." :
                                                " They may be incomplete.";
      }
      reason.retained += " " + advice;
      return reason;
    }
  }
  if (!core_.view().out_root.empty() && fs::is_regular_file(core::path_from_utf8(core_.view().out_root), ec))
    reason.message = "Not saved: the run folder could not be completed because a file already has the name of the chosen output folder.";
  else if (outcome->result.reject == RejectRule::OUTPUT_EXISTS)
    reason.message = "Not saved: the run folder could not be completed because the destination already contains a run.";
  else if (outcome->diagnosis.stop && !outcome->diagnosis.stop->message.empty())
    reason.message = "Not saved: " + outcome->diagnosis.stop->message;
  return reason;
}

const ShellUi::FolderFacts& ShellUi::folder_facts(const std::string& path, bool verify) const {
  auto [it, fresh] = folder_facts_.try_emplace(path);
  auto& facts = it->second;
  auto folder = core::path_from_utf8(path);
  if (fresh) {
    facts.saved = saved_time(path);
    std::ifstream input(folder / "manifest.json", std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    const auto parsed = serial::parse_json(bytes);
    const auto* run = parsed.value.find("run");
    facts.policy = display::policy_identity(parsed.value);
    facts.result_hash = value(parsed.value.find("results"), "result_hash");
    const auto* config = parsed.value.find("config");
    const auto* resolved = config ? config->find("resolved") : nullptr;
    if (!resolved || !resolved->is_object()) {
      std::ifstream fallback(folder / "config.resolved.toml", std::ios::binary);
      const bool readable = fallback.is_open();
      const std::string toml{std::istreambuf_iterator<char>(fallback), {}};
      if (!readable || !serial::parse_toml(toml).ok())
        facts.inputs = Eligibility::unavailable("Neither the manifest nor config.resolved.toml supplies readable recorded inputs.");
    }
    const auto level = value(parsed.value.find("log"), "level");
    facts.scenario = value(run, "scenario_id");
    facts.seed = value(run, "master_seed");
    facts.number = value(run, "run_index");
    facts.status = value(run, "status");
    facts.level = level;
    facts.duration_us = display::recorded_duration(parsed.value);
    facts.label = run_identity(facts.scenario, facts.policy, facts.seed, facts.number,
        facts.duration_us, level, facts.status);
    if (facts.scenario.empty() || facts.policy.empty()) {
      const auto name = folder.filename().u8string();
      facts.label = std::string(name.begin(), name.end()) + " · " + facts.label;
    }
    if (level != "L2" && level != "L3") {
      facts.replay = Eligibility::unavailable(level.empty() ? "Recording level is unavailable." :
          "This run uses Recording level " + level + ". Replay requires Recording level L2 or higher.");
      facts.replay_checked = true;
    }
  }
  if (verify && !facts.replay_checked) {
#ifdef PHAROS_RECORDING_SERVICE
    static const auto schema = replay::embedded_manifest_schema();
    replay::RunFolder recording;
    if (!schema) facts.replay = Eligibility::unavailable("The recording schema is unavailable.");
    else if (auto error = replay::check_run_folder(folder, *schema, recording); !error.ok())
      facts.replay = Eligibility::unavailable(error.reason == replay::OpenFailure::DONE_FORMAT ? error.detail :
          core_.strings().fmt(replay::message_key(error.reason), {{"file", error.file}, {"detail", error.detail}}));
#else
    facts.replay = Eligibility::unavailable("Recording service unavailable in this build.");
#endif
    facts.replay_checked = true;
  }
  return facts;
}
static std::filesystem::path recent_picker_folder(const Session& session, bool scenario) {
  const auto& entries = scenario ? session.recent_files : session.recent_results;
  std::error_code ec;
  for (const auto& entry : entries) {
    const auto parent = core::path_from_utf8(entry).parent_path();
    if (fs::is_directory(parent, ec)) return parent;
  }
  return platform::deploy_root() / (scenario ? fs::path("scenarios") : core::path_from_utf8(session.out_root));
}
std::optional<std::string> pick_shell_path(HWND__* owner, ShellCore& core, ShellPicker purpose,
    const fs::path& directory, std::string scenario_id) {
  const auto& session = core.session_file();
  const auto& strings = core.strings();
  const auto open_scenario = purpose == ShellPicker::OpenScenario;
  if (open_scenario || purpose == ShellPicker::LocateSource)
    return pick_path(owner, PickKind::OPEN_FILE, open_scenario ? "Open scenario" : "Locate source scenario",
                     strings.tr("filedlg.scenario"), recent_picker_folder(session, true));
  if (purpose == ShellPicker::SaveCopy || purpose == ShellPicker::SaveScenario) {
    for (char& c : scenario_id) {
      if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
      if (c == '-') c = '_';
    }
    return pick_path(owner, PickKind::SAVE_FILE, purpose == ShellPicker::SaveCopy ? "Save scenario copy" : "Save scenario as",
                     strings.tr("filedlg.scenario"), directory, scenario_id.empty() ? "" : scenario_id + ".toml");
  }
  if (purpose == ShellPicker::OutputFolder)
    return pick_path(owner, PickKind::FOLDER, strings.tr("filedlg.out_root"), {},
                     directory.empty() ? core::path_from_utf8(session.out_root) : directory);
  const char* title = nullptr;
  switch (purpose) {
    case ShellPicker::LocateBaseline: title = "Locate Baseline A's run folder"; break;
    case ShellPicker::Candidate: title = "Choose Candidate B's run folder (a completed run)"; break;
    case ShellPicker::Baseline: title = "Choose Baseline A's run folder (a completed run)"; break;
    case ShellPicker::Results: title = "Choose a run folder to open in Results"; break;
    case ShellPicker::Replay: title = "Choose a run folder to replay"; break;
    default: return {};
  }
  return pick_path(owner, PickKind::FOLDER, title, {}, recent_picker_folder(session, false));
}

std::string ShellUi::side_folder(Evidence side) const {
  return side == Evidence::Candidate ? core_.candidate_folder() : std::string(core_.view().run_folder);
}
void ShellUi::select_side(Evidence side) {
  if (core_.state() == GuiState::COMPARE && side != selected_side_ &&
      (side == Evidence::Baseline || side == Evidence::Candidate)) {
    core_.restore_selection({});
    selected_side_ = side;
  }
}
WorkspaceSource ShellUi::source() const {
  WorkspaceSource id;
  auto state = core_.state();
  if (location_.evidence == Evidence::Saved) {
    id.kind = SourceKind::SavedFolder;
    id.folder = location_.folder;
    if (core_.choosing_policy() && id.folder == core_.baseline_folder()) id.side = Evidence::Baseline;
    return id;
  }
  if (state == GuiState::COMPARE) {
    id.kind = SourceKind::PairSide;
    id.side = location_.evidence == Evidence::Current ? selected_side_ : location_.evidence;
    id.baseline_folder = side_folder(Evidence::Baseline);
    id.candidate_folder = side_folder(Evidence::Candidate);
    id.folder = side_folder(id.side);
  } else if (state == GuiState::REPLAY) {
    id.kind = SourceKind::Recording;
    id.folder = core_.view().run_folder;
    if (origin_ && (origin_->source.folder == id.folder || origin_->source.baseline_folder == id.folder ||
                    origin_->source.candidate_folder == id.folder)) {
      id.side = origin_->source.folder == id.folder ? origin_->source.side :
          origin_->source.candidate_folder == id.folder ? Evidence::Candidate : Evidence::Baseline;
      id.baseline_folder = origin_->source.baseline_folder;
      id.candidate_folder = origin_->source.candidate_folder;
    }
  } else if (state != GuiState::EMPTY) {
    id.scenario_path = core_.file_path();
    if (core_.choosing_policy()) { id.side = Evidence::Candidate; id.baseline_folder = core_.baseline_folder(); }
    if (default_workspace(state) == Workspace::Setup) {
      id.kind = SourceKind::EditableScenario;
      id.serial = document_serial_;
    } else {
      id.kind = engine_alive(state) ? SourceKind::LiveRun : SourceKind::RetainedRun;
      id.serial = run_serial_;
      id.folder = core_.view().run_folder;
      if (id.folder.empty() && core_.view().rs) {
        const auto path = (core::path_from_utf8(core_.view().out_root) / core::path_from_utf8(core_.view().rs->run_rel_path)).u8string();
        id.folder.assign(path.begin(), path.end());
      }
    }
  }
  return id;
}
bool ShellUi::select(const WorkspaceSource& owner, Selection selection) {
  if (owner != source()) return false;
  if (!core_.display().truth_shown) selection.targets.clear();
  core_.restore_selection(selection);
  return true;
}
bool ShellUi::set_viewpoint(const WorkspaceSource& owner, bool analyst) {
  if (owner != source()) return false;
  core_.set_truth_shown(analyst);
  return true;
}
bool ShellUi::has_retained_side(const Location& dest) const {
  if (dest.workspace != Workspace::Run || (dest.evidence != Evidence::Baseline && dest.evidence != Evidence::Candidate)) return false;
  const auto* outcome = core_.session().outcome();
  if (!outcome || !core_.session().snapshot() || outcome->run_folder.empty() || dest.folder.empty()) return false;
  std::error_code ec;
  return fs::equivalent(core::path_from_utf8(outcome->run_folder), core::path_from_utf8(dest.folder), ec) &&
         folder_facts(dest.folder).result_hash == result_hash_hex(outcome->result);
}
Eligibility ShellUi::location_eligibility(const Location& dest) const {
  const auto st = core_.state();
  if (engine_alive(st) && (dest.workspace == Workspace::Compare || dest.workspace == Workspace::Results))
    return Eligibility::unavailable("Available after the current run finishes saving.");
  if (dest.workspace == Workspace::Compare && st == GuiState::REPLAY && suspended_children_.empty())
    return Eligibility::unavailable("Close the replay before opening a comparison.");
  if (st == GuiState::REPLAY && dest.evidence == Evidence::Current && dest.workspace == Workspace::Setup) return folder_facts(std::string(core_.view().run_folder)).inputs;
  if (dest.evidence != Evidence::Current) {
    if (dest.workspace == Workspace::Setup) return folder_facts(dest.folder).inputs;
    if (dest.workspace == Workspace::Run && !has_retained_side(dest)) return folder_facts(dest.folder, true).replay;
  }
  if (dest.workspace == Workspace::Run && !can_browse(dest.workspace, st))
    return Eligibility::unavailable("Start a run to open its observations.");
  return {};
}
Eligibility ShellUi::eligibility(Workspace dest) const {
  auto next = location_;
  next.workspace = dest;
  if (core_.state() == GuiState::COMPARE && dest != Workspace::Compare) {
    next.evidence = selected_side_; next.folder = side_folder(selected_side_);
  }
  return location_eligibility(next);
}
CommandState ShellUi::command(FrameCommand action) const {
  using C = FrameCommand;
  const auto state = core_.state();
  const bool setup = workspace() == Workspace::Setup && location_.evidence == Evidence::Current &&
                     default_workspace(state) == Workspace::Setup;
  const bool run = workspace() == Workspace::Run;
  switch (action) {
    case C::NewScenario: case C::OpenScenario: return {(setup && !core_.choosing_policy()) || state == GuiState::COMPARE, {}};
    case C::Save: case C::SaveAs: return {setup && can_edit_scenario(state), {}};
    case C::Start: {
      if (!setup || !can_edit_scenario(state)) return {};
      const auto why = core_.start_blocker();
      return {true, {why.empty(), why}};
    }
    case C::Stop: return {run && GuiFsm::defined(state, GuiEvent::STOP), {}};
    case C::PauseResume: {
#ifdef PHAROS_COMPARE_PANEL
      if (workspace() == Workspace::Compare && state == GuiState::COMPARE) {
        const auto* pair = core_.view().compare;
        return {pair && pair->showing_playback && pair->axis_phase() == compare::AxisPhase::READY, {}};
      }
#endif
      if (run && state == GuiState::REPLAY) return {core_.view().head != nullptr, {}};
      if (!run || !GuiFsm::defined(state, GuiEvent::STOP)) return {};
      const auto* head = core_.view().head;
      const bool ready = state == GuiState::STEPPING || (head && (state == GuiState::PAUSED) == (head->run_state == RunState::PAUSED));
      return {true, ready ? Eligibility{} : Eligibility::unavailable("Waiting for the run to acknowledge the command.")};
    }
    default:
      if (!run || state != GuiState::PAUSED) return {};
      if (!runctl::step_ready(core_.view())) return {true, Eligibility::unavailable("Waiting for the acknowledged pause.")};
      if (action == C::StepSelectedTrack && !runctl::step_track_available(core_.view()))
        return {true, Eligibility::unavailable("Select one current track.")};
      return {true, {}};
  }
}
bool ShellUi::invoke(FrameCommand action) {
  using C = FrameCommand;
  if (core_.dialog()) return false;
  if (action == C::Start && command(action).visible && !core_.commit_typed()) return false;
  const auto gate = command(action);
  if (!gate.visible || !gate.availability.enabled) return false;
  UserEventArgs args;
  switch (action) {
    case C::NewScenario: template_requested_ = true; break;
    case C::OpenScenario: if (!script_mode_) pick_scenario(); break;
    case C::Save: case C::SaveAs: save_scenario(action == C::SaveAs); break;
    case C::Start: raise(GuiEvent::START); break;
    case C::Stop: raise(GuiEvent::STOP); break;
    case C::PauseResume:
#ifdef PHAROS_COMPARE_PANEL
      if (core_.state() == GuiState::COMPARE) { core_.view().compare->toggle(core_.view().wall_us); break; }
#endif
      if (core_.state() == GuiState::REPLAY) core_.replay_service().toggle(core_.view().wall_us);
      else raise(core_.state() == GuiState::PAUSED ? GuiEvent::RESUME : GuiEvent::PAUSE);
      break;
    case C::StepEvent: raise(GuiEvent::STEP_EVENT); break;
    default:
      if (action == C::StepTracking) args.filter = StepFilter::TRACK;
      if (action == C::StepSelectedTrack) {
        args.filter = StepFilter::TRACK_ID; args.track = core_.display().selection.tracks.front();
      }
      raise(GuiEvent::STEP_LOOK, args);
      break;
  }
  return true;
}
void ShellUi::pause_playback() {
  const auto& vm = core_.view();
#ifdef PHAROS_RECORDING_SERVICE
  if (vm.replay) vm.replay->pause(vm.wall_us);
#endif
#ifdef PHAROS_COMPARE_PANEL
  if (vm.compare && vm.compare->clock().playing()) vm.compare->toggle(vm.wall_us);
#endif
}
}  // namespace sim::gui
