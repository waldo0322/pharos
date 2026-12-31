// SPDX-License-Identifier: MIT
#include "gui/display/time_axis.hpp"
#include "gui/panels/results/results_panel.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include "gui/model/run_info.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/observation_history.hpp"
#include "gui/panels/results/file_guide.hpp"
#include "gui/panels/results/json_tree.hpp"
#include "gui/replay/open_checks.hpp"
#include <utility>

#include <imgui.h>

#include "core/registry/embedded.hpp"
#include "gui/display/colors.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/summary_statistic.hpp"
#include "gui/model/gui_fsm.hpp"
#include "gui/panels/results/model_card_doc.hpp"
#include "gui/panels/tables/table_draw.hpp"
#include "gui/panels/tables/table_common.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::results {

namespace {

namespace dsp = display;
using dsp::Color;

std::string with_id(const char* text, const char* id) { return std::string(text) + "###" + id; }

ImU32 im(Color c, double alpha = 1.0) { return dsp::im_color(c, alpha); }

void tip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::GetIO().NavVisible && ImGui::IsItemFocused()))
    ImGui::SetTooltip("%s", text);
}

std::string metric_text(const Strings& strings, std::string_view table, std::string_view metric) {
  if (metric == "OCC_OVERHEAD_FRAC" && table == "compare.metric_tip.") return "Decision-hold occupancy (%). Share of the run spent in recorded decision holds.";
  if (metric == "N_LOOKS") {
    if (table == "compare.metric.") return strings.tr("panel.resources.counter.looks");
    if (table == "compare.metric_tip.") return strings.tr("panel.results.metric.executed_jobs_tip");
  }
  if (metric == "DEADLINE_MISS_REQ_FRAC") {
    if (table == "compare.metric.") return strings.tr("panel.results.metric.requested_deadline_miss");
    if (table == "compare.metric_tip.") return strings.tr("panel.results.metric.requested_deadline_miss_tip");
  }
  if (metric == "WARN_COUNT") {
    if (table == "compare.metric.") return "Recorded warnings";
    if (table == "compare.metric_tip.") return "Number of recorded warnings of the indicated kind.";
    return {};
  }
  std::string key(table);
  if (metric.starts_with("KM_")) metric = "survival";
  if (metric.starts_with("AJ_")) metric = "incidence";
  for (char c : metric) key += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
  const std::string_view text = strings.tr(key);
  return text == key ? std::string{} : std::string(text);
}



// The selection of a target row: its primary track, and the target itself in the analyst view (13.2.0).
Selection outcome_selection(const TextTable& t, std::size_t row, bool analyst) {
  Selection selection;
  if (const std::optional<std::int64_t> p = cell_int(t.csv().at(row, "primary_track_id")); p && *p >= 0) {
    selection.tracks.push_back(static_cast<TrackId>(*p));
  }
  if (analyst) {
    if (const auto g = cell_int(t.csv().at(row, "target_id"))) selection.targets.push_back(*g);
  }
  return selection;
}

void select_target(PanelContext& ctx, const TextTable& t, std::size_t row) {
  auto selection = outcome_selection(t, row, ctx.vm.truth_shown);
  if (ctx.navigation) ctx.navigation->select(ctx.navigation->source(), std::move(selection));
  else ctx.actions.set_selection(std::move(selection.tracks), std::move(selection.targets));
}

void history_button(PanelContext& ctx, std::optional<std::int64_t> id, bool aircraft,
                    const std::set<std::int64_t>& recorded, const std::string& folder, Time time,
                    bool after_action = false) {
  if (!id || *id < 0 || (aircraft && !ctx.vm.truth_shown)) return;
  const bool retained = has_observation_history(ctx.vm, *id, aircraft);
  const auto event = ctx.read_only_report ? GuiEvent::OPEN_RUN : GuiEvent::REPLAY_THIS;
  if (!retained && (!recorded.contains(*id) || !GuiFsm::defined(ctx.vm.state, event))) return;
  const char* label = aircraft ? "Target history" : "Track history";
  if (after_action) ui::same_line_if_fits(label);
  if (ui::link(label)) {
    Selection s;
    if (aircraft) s.targets.push_back(*id); else s.tracks.push_back(static_cast<TrackId>(*id));
    if (!retained) {
      UserEventArgs args;
      args.path = folder;
      args.replay_destination = UserEventArgs::ReplayDestination{time, std::move(s), ScreenId::TARGET_DETAIL};
      ctx.actions.raise(event, args);
      return;
    }
    if (ctx.navigation) {
      const auto owner = ctx.navigation->source();
      ctx.navigation->browse(Workspace::Run);
      ctx.navigation->select(owner, std::move(s));
    } else ctx.actions.set_selection(std::move(s.tracks), std::move(s.targets));
    ctx.actions.open_screen(ScreenId::TARGET_DETAIL);
  }
  tip("Open the recorded look history for this selection.");
}

}  // namespace

ResultsPanel::ResultsPanel(RunFolderSource source) : source_(std::move(source)) {}

void ResultsPanel::set_cause_filter(std::optional<std::size_t> bar) noexcept {
  cause_ = bar && *bar <= kEvaluatedFilter ? bar : std::nullopt;
  population_ = cause_ && *cause_ < 5 ? kFailuresFilter : cause_;
}

void ResultsPanel::reload(const PanelContext& ctx) {
  copied_hash_.clear();
  saved_stamp_ = saved_time(ref_->folder);
  std::string previous_aircraft;
  if (model_.files().folder == ref_->folder && model_.targets() && outcome_ && *outcome_ < model_.targets()->rows())
    previous_aircraft = model_.targets()->csv().at(*outcome_, "target_id");
  const Time t_end_hint = !ctx.read_only_report && ctx.vm.rs != nullptr ? ctx.vm.rs->t_end_us : -1;
  model_.load(load_run_files(replay::path_from_utf8(ref_->folder)), t_end_hint);
  qualifications_ = run_qualifications(model_.files().manifest ? &*model_.files().manifest : nullptr, replay::path_from_utf8(ref_->folder));
  start_warnings_.reset();
  start_warning_kinds_.clear();
  if (const auto& record = model_.files().manifest) {
    const auto* checks = record->find("validation");
    if (checks && checks->is_array()) {
      start_warnings_ = 0;
      bool all_separation = true;
      for (const auto& finding : validation_rows(*record)) {
        if (!finding.cls.starts_with("W-")) continue;
        ++*start_warnings_;
        all_separation &= finding.cls == "W-MINSEP";
      }
      if (*start_warnings_ && all_separation)
        start_warning_kinds_ = std::string(" (") + ctx.str.tr("variant.v_w_minsep.name") + ")";
    }
  }
  recording_ = {};
  replay_blocker_ = "Replay requires Recording level L2 or higher.";
  if (model_.header().log_level == "L2" || model_.header().log_level == "L3") {
    replay_blocker_ = "Checking playback files…";
    replay_check_ = std::async(std::launch::async, [folder = ref_->folder, strings = ctx.str] {
      const auto schema = replay::embedded_manifest_schema();
      RecordingEvidence evidence;
      if (!schema) { evidence.error = "The recording schema is unavailable."; return evidence; }
      replay::RunFolder recording;
      const auto error = replay::check_run_folder(replay::path_from_utf8(folder), *schema, recording);
      if (!error.ok()) evidence.error = strings.fmt(replay::message_key(error.reason), {{"file", error.file}, {"detail", error.detail}});
      else if (auto& bytes = recording.csv[core::file_id::kLooks]; bytes) {
        if (auto looks = CsvText::parse(std::move(*bytes))) {
          const auto track = looks->column("track_id"), target = looks->column("truth_target_id");
          for (std::size_t row = 0; row < looks->rows(); ++row) {
            if (track) if (auto id = cell_int(looks->cell(row,*track)); id && *id >= 0) evidence.tracks.insert(*id);
            if (target) if (auto id = cell_int(looks->cell(row,*target)); id && *id >= 0) evidence.aircraft.insert(*id);
          }
        }
      }
      return evidence;
    });
  } else replay_check_ = {};
  for (Sort* s : {&summary_sort_, &target_sort_, &track_sort_}) {
    s->valid = false;
    s->width_samples.clear();
  }
  copy_.reset();
  evidence_.reset();
  outcome_.reset();
  if (!previous_aircraft.empty() && model_.targets()) {
    for (std::size_t row = 0; row < model_.targets()->rows(); ++row)
      if (model_.targets()->csv().at(row, "target_id") == previous_aircraft) { outcome_ = row; break; }
  }
}

std::span<const std::size_t> ResultsPanel::order(const TextTable& t, Sort& s, const Strings* labels) {
  if (!s.valid) {
    s.order = t.sorted(static_cast<std::size_t>(s.col), s.desc);
    const auto col = static_cast<std::size_t>(s.col);
    if (labels && (t.find("metric") == col || t.find("form") == col || t.find("group") == col)) {
      std::vector<std::string> names;
      names.reserve(t.rows());
      for (std::size_t r = 0; r < t.rows(); ++r) {
        if (t.find("metric") == col) names.push_back(metric_name(*labels, r));
        else if (t.find("form") == col) names.push_back(statistic(*labels, r));
        else names.emplace_back(reporting_population(t.csv().at(r, "group")));
      }
      std::stable_sort(s.order.begin(), s.order.end(), [&](auto a, auto b) {
        return s.desc ? names[a] > names[b] : names[a] < names[b];
      });
    }
    s.valid = true;
  }
  return s.order;
}

std::vector<std::size_t> ResultsPanel::shown_targets() {
  const TextTable* t = model_.targets();
  if (t == nullptr) return {};
  return target_rows(*t, order(*t, target_sort_), cause_);
}

void ResultsPanel::prepare_source(PanelContext& ctx) {
  if (source_) {
    if (auto ref = source_(ctx)) prepare_source(ctx, std::move(*ref));
  }
}

void ResultsPanel::prepare_source(PanelContext& ctx, RunFolderRef ref) {
  const bool new_folder = !ref_ || ref_->folder != ref.folder;
  ref_ = std::move(ref);
  if (watch_.due(ref_->folder, ctx.vm.wall_us) || new_folder || !model_.loaded()) reload(ctx);

  if (analyst_copy_ != ctx.vm.truth_shown) {
    analyst_copy_ = ctx.vm.truth_shown;
    copy_.reset();
    evidence_.reset();
    event_record_.reset();
    if (!analyst_copy_) { pending_.reset(); open_confirm_ = false; if (metric_row_ && model_.summary_hidden(*metric_row_)) metric_row_.reset(); }
  }
  if (new_folder) {
    selected_column_.reset();
    metric_row_.reset();
    set_cause_filter({});
    recorded_track_.reset();
    message_ = {};
    pending_.reset();
    export_directory_.clear();
    last_export_recovery.clear();
    earlier_export_unchanged = false;
    if (!show_tab_) show_tab_ = ResultsTab::OVERVIEW;
  }
  if (replay_check_.valid() && replay_check_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    { recording_ = replay_check_.get(); replay_blocker_ = recording_.error; }
}

void ResultsPanel::draw(PanelContext& ctx) {
  std::optional<RunFolderRef> ref;
  if ((ctx.read_only_report || shows_run_files(ctx.vm.state)) && source_) ref = source_(ctx);
  if ((!has_saved_folder || !ref) && !ctx.read_only_report && (ctx.vm.state == GuiState::ABORTED || ctx.vm.state == GuiState::FINISHED)) {
    ref_.reset();
    if (model_.loaded()) model_.clear();
    pending_.reset();
    copy_.reset();
    if (ctx.shell_run_controls && !retained_evidence) {
      if (timeline_height > 0)
        ImGui::Dummy({0, std::max(0.f, ImGui::GetContentRegionAvail().y - timeline_height)});
      return;
    }
    if (timeline_height > 0)
      ImGui::BeginChild("##terminal_report", {0, std::max(80.f, ImGui::GetContentRegionAvail().y - timeline_height)});
    if (ctx.shell_run_controls) {
      if (retained_evidence) retained_evidence(true);
      if (timeline_height > 0) ImGui::EndChild();
      return;
    }
    const bool wide_evidence = retained_evidence && ImGui::GetMainViewport()->WorkSize.x >= 1440.f * ctx.scale;
    if (wide_evidence) ImGui::BeginChild("##terminal_diagnosis", {ImGui::GetContentRegionAvail().x * .75f, 0});
    const auto* outcome = ctx.vm.run ? ctx.vm.run->outcome : nullptr;
    const auto* final_stop = outcome && outcome->diagnosis.stop ? &*outcome->diagnosis.stop :
        ctx.vm.head && ctx.vm.head->stop ? &*ctx.vm.head->stop : nullptr;
    if (final_stop) {
      const auto& stop = *final_stop;
      if (stop.t_us >= 0) ImGui::Text("Stopped at %s s", dsp::txt_s(stop.t_us).c_str());
      if (outcome && outcome->result.status == RunStatus::ABORT_PLUGIN)
        ImGui::TextWrapped("%s", stop_reason("ABORT_PLUGIN", stop.message, stop.rule).c_str());
      else if (!stop.message.empty() && !stop.message.starts_with("STOP_USER") &&
          !stop.message.starts_with("step=")) ImGui::TextWrapped("%s", stop.message.c_str());
      if (ImGui::TreeNode("Stop details")) {
        if (stop.code) ImGui::TextUnformatted(stop.code->c_str());
        if (!stop.rule.empty() && !stop.message.starts_with(stop.rule)) ImGui::TextUnformatted(stop.rule.c_str());
        ImGui::TextWrapped("%s", stop.message.c_str());
        ImGui::TreePop();
      }
    }
    if (const auto* run = ctx.vm.run; run && run->outcome && !final_stop) {
      switch (run->outcome->result.status) {
        case RunStatus::ABORT_PLUGIN: ImGui::TextWrapped("%s", stop_reason("ABORT_PLUGIN", "", "").c_str()); break;
        case RunStatus::ABORT_NUMERIC: ImGui::TextWrapped("A numerical error stopped the simulation."); break;
        case RunStatus::ABORT_RESOURCE: ImGui::TextWrapped("The engine reached a resource limit."); break;
        default: break;
      }
      if (run->outcome->result.status != RunStatus::OK && run->outcome->result.reject == RejectRule::NONE &&
          ImGui::TreeNode("Stop details")) {
        const auto token = sim::gui::to_token(run->outcome->result.status);
        ImGui::TextUnformatted(token.data(), token.data() + token.size());
        ImGui::TextWrapped("No further diagnostic was passed to this report.");
        ImGui::TreePop();
      }
    }
    const auto folder = replay::path_from_utf8(std::string(ctx.vm.run_folder));
    auto staging = folder;
    staging += ".tmp";
    std::error_code ec;
    if (!folder.empty() && std::filesystem::is_directory(staging, ec)) {
      ImGui::TextWrapped("Temporary run folder · %s", replay::path_to_utf8(staging).c_str());
      if (std::filesystem::is_directory(staging / "DONE", ec))
        ImGui::TextWrapped("The run folder could not be completed because a folder named DONE stands where the completion file is written. Remove that folder before saving another run there.");
      if (ImGui::Button("Open temporary run folder") && !open_in_explorer(replay::path_to_utf8(staging)))
        message_ = ActionMessage{K("panel.results.msg.open_failed"), {}, {}};
      tip("Open the surviving staging folder in Windows Explorer.");
      if (!message_.empty()) ImGui::TextWrapped("%s", ctx.str.tr(message_.key));
    } else if (!folder.empty() && has_partial_files(folder))
      ImGui::TextWrapped("Partial result files remain in the run folder.");
    else ImGui::TextUnformatted("No run folder was saved.");
    if (wide_evidence) {
      ImGui::EndChild();
      ImGui::SameLine();
      if (ImGui::BeginChild("##terminal_evidence")) retained_evidence(false);
      ImGui::EndChild();
    } else if (retained_evidence) retained_evidence(false);
    if (timeline_height > 0) ImGui::EndChild();
    return;
  }
  if (draw_no_folder(ctx, ref.has_value())) {
    if (model_.loaded()) model_.clear();
    ref_.reset();
    return;
  }
  prepare_source(ctx, std::move(*ref));
  auto& navigation = ctx.actions.navigation;
  if (navigation && navigation->pending && navigation->to.screen == ScreenId::RESULTS) {
    if (navigation->to.path == "lifetimes" && ctx.vm.truth_shown && model_.targets()) {
      show_tab(ResultsTab::BANDS);
      navigation->pending = false; navigation->seen = true;
    } else if (navigation->to.target_id >= 0 && model_.targets()) {
      const auto& targets = *model_.targets();
      for (std::size_t r = 0; r < targets.rows(); ++r)
        if (cell_int(targets.csv().at(r, "target_id")) == navigation->to.target_id) {
          set_cause_filter({}); outcome_ = r; evidence_.reset(); show_tab(ResultsTab::TARGETS);
          navigation->pending = false; navigation->seen = true; break;
        }
    }
  }
  if (!ctx.shell_run_controls) {
    ImGui::TextWrapped("%s", identity_text().c_str());
    draw_tabs(ctx.str, ctx.vm.truth_shown, ctx.navigation);
  }
  if (!ctx.vm.truth_shown && active_tab_ == ResultsTab::BANDS) active_tab_ = ResultsTab::TARGETS;
  if (timeline_height > 0) {
    // Each report page retains its own scroll position when the user changes tabs.
    const auto page = "##report_page_" + std::to_string(static_cast<int>(active_tab_));
    ImGui::BeginChild(page.c_str(), ImVec2(0, std::max(80.f, ImGui::GetContentRegionAvail().y - timeline_height)));
  }
  const float evidence_width = 28 * ImGui::GetFontSize();
  const bool side_by_side = retained_evidence && active_tab_ == ResultsTab::OVERVIEW &&
                            ImGui::GetContentRegionAvail().x > evidence_width + 24 * ImGui::GetFontSize();
  if (side_by_side) ImGui::BeginChild("##foreground_summary", {ImGui::GetContentRegionAvail().x - evidence_width - ImGui::GetStyle().ItemSpacing.x, 0});
  if (!message_.empty() && active_tab_ != ResultsTab::BANDS)
    ImGui::TextWrapped("%s", ctx.str.fmt(message_.key, {{"a", message_.a}, {"b", message_.b}}).c_str());
  for (const Note& n : model_.notes()) if (n.kind != NoteKind::DONE_FORMAT || active_tab_ != ResultsTab::OVERVIEW) draw_file_note(ctx.str, note_key(n.kind), n.file, n.detail);
  switch (active_tab_) {
    case ResultsTab::OVERVIEW: draw_overview(ctx, retained_evidence && !side_by_side); break;
    case ResultsTab::TARGETS: draw_targets(ctx); break;
    case ResultsTab::TRACKS: draw_tracks(ctx); break;
    case ResultsTab::SUMMARY: draw_summary(ctx); break;
    case ResultsTab::BANDS: draw_bands(ctx); break;
  }
  if (retained_evidence && active_tab_ != ResultsTab::OVERVIEW) retained_evidence(true);
  if (side_by_side) {
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##retained_evidence")) retained_evidence(false);
    ImGui::EndChild();
  }
  if (timeline_height > 0) ImGui::EndChild();
  draw_export_confirm(ctx);
}

Panel::Restore ResultsPanel::bookmark() {
  auto restore = remember(population_, cause_, summary_filter_, outcome_, recorded_track_, metric_row_, copy_, analyst_copy_, selected_column_,
                          summary_sort_.col, summary_sort_.desc, target_sort_.col, target_sort_.desc,
                          track_sort_.col, track_sort_.desc);
  return [this, restore, tab = active_tab_] {
    restore();
    summary_sort_.valid = target_sort_.valid = track_sort_.valid = false;
    evidence_.reset();
    event_record_.reset();
    active_tab_ = tab;
    show_tab_.reset();
  };
}

std::string ResultsPanel::identity_text() const {
  if (!model_.loaded()) return {};
  const auto& h = model_.header();
  const bool verified = verified_record();
  const char* status = !verified ? "Unverified run record" : h.status == "OK" ? "Completed" :
                       h.status == "ABORT_USER" ? "Stopped by user" : "Failed";
  if (!model_.files().manifest)
    return std::format("{} · Unverified run record · {}", source_label, model_.files().folder);
  const auto& record = model_.files().manifest;
  const auto* run = record ? record->find("run") : nullptr;
  const auto* index = run ? run->find("run_index") : nullptr;
  const auto run_number = index && index->is_int() && index->as_int() >= 0 && index->as_int() <= UINT32_MAX ?
      std::to_string(index->as_int()) : std::string("Unavailable");
  const auto identity = run_identity(h.scenario_id, h.policy_name, h.master_seed, run_number,
      h.t_end_us >= 0 ? std::optional<std::int64_t>(h.t_end_us) : std::nullopt, h.log_level, status);
  return std::string(source_label) + " · " + identity;
}

void ResultsPanel::draw_tabs(const Strings& strings, bool analyst, WorkspaceNavigation* nav) {
  if (auto request = std::exchange(show_tab_, std::nullopt); request && active_tab_ != *request) {
    message_ = {};
    copied_hash_.clear();
    active_tab_ = *request;
    selected_column_.reset();
    copy_.reset();
  }
  if (!analyst && active_tab_ == ResultsTab::BANDS) active_tab_ = ResultsTab::TARGETS;
  auto available = [&](ResultsTab id) {
    switch (id) {
      case ResultsTab::TARGETS:
      case ResultsTab::BANDS: return model_.targets() != nullptr;
      case ResultsTab::TRACKS: return model_.tracks() != nullptr;
      case ResultsTab::SUMMARY: return model_.summary() != nullptr;
      default: return true;
    }
  };
  if (!available(active_tab_)) active_tab_ = ResultsTab::OVERVIEW;
  struct Page { ResultsTab id; const char* key; const char* help; };
  constexpr Page pages[] = {
      {ResultsTab::OVERVIEW, "panel.results.tab.overview", "Inspect outcomes and run limitations."},
      {ResultsTab::TARGETS, "panel.results.tab.targets", "Inspect each target’s scored outcome or exclusion."},
      {ResultsTab::TRACKS, "panel.results.tab.tracks", "Inspect track histories summarized at run end."},
      {ResultsTab::SUMMARY, "panel.results.tab.summary", "Inspect saved performance measures and sample counts."},
      {ResultsTab::BANDS, "panel.results.tab.bands", "Compare coverage, track lifetimes and outcome marks over simulation time."},
  };
  float width = 0.f;
  const char* current = "";
  for (const auto& page : pages) {
    if (!available(page.id)) continue;
    const char* label = strings.tr(page.key);
    width += ui::tab_width(label);
    if (page.id == active_tab_) current = label;
  }
  const float room = ImGui::GetContentRegionAvail().x - ui::viewpoint_width() - ImGui::GetStyle().ItemSpacing.x;
  const bool overflow = width > room;
  if (overflow && !ui::value_combo("##report_pages", current, std::min(std::max(room, ImGui::GetFrameHeight()*3), ui::tab_width(current)+ImGui::GetFrameHeight()))) return;
  for (const auto& [id, key, help] : pages) {
    if (!available(id)) continue;
    const char* label = strings.tr(key);
    const bool enabled = id != ResultsTab::BANDS || analyst;
    ImGui::BeginDisabled(!enabled);
    const bool selected = overflow ? ImGui::Selectable(label, active_tab_ == id) : ui::tab(label, active_tab_ == id, id == ResultsTab::OVERVIEW);
    ImGui::EndDisabled();
    tip(enabled ? help : "Needs Analyst view: choose it in Viewpoint at the right of this row.");
    if (selected && id != active_tab_) {
      if (nav) nav->remember_location();
      message_ = {};
      copied_hash_.clear();
      active_tab_ = id;
      selected_column_.reset();
      copy_.reset();
    }
  }
  if (overflow) ImGui::EndCombo();
}

void ResultsPanel::draw_overview(PanelContext& ctx, bool inline_evidence) {
  const auto& h = model_.header();
  if (h.status != "OK" && !h.status.empty()) ImGui::TextUnformatted("Recorded before stop");
  if (h.stop) {
    const auto time = cell_int(h.stop->t_us);
    if (time && *time >= 0) ImGui::Text("Stopped at %s", time_readout(*time).c_str());
    if (h.status != "ABORT_USER") {
      const auto reason = stop_reason(h.status, h.stop->message, h.stop->rule);
      if (!reason.empty()) ImGui::TextWrapped("%s", reason.c_str());
    }
    if (ui::disclosure("Stop details")) {
      if (!h.stop->code.empty()) ImGui::TextWrapped("Code   %s", h.stop->code.c_str());
      if (!h.stop->rule.empty() && !h.stop->message.starts_with(h.stop->rule))
        ImGui::TextWrapped("Rule   %s", h.stop->rule.c_str());
      ImGui::TextWrapped("Recorded message   %s", h.stop->message.c_str());
    }
  }
  const auto* targets = model_.targets();
  if (targets && !targets->rows()) ImGui::TextWrapped("targets.csv contains no target outcome records.");
  if (!verified_record()) {
    std::string provenance;
    for (const auto& note : model_.notes()) if (note.kind == NoteKind::DONE_FORMAT)
      provenance = "DONE is damaged (" + note.detail + "). ";
    if (targets && model_.summary()) provenance += "Target counts come from targets.csv and measurements from summary.csv.";
    else if (targets) provenance += "Target counts come from targets.csv.";
    else if (model_.summary()) provenance += "Measurements come from summary.csv.";
    if (!provenance.empty()) ui::warning_text(provenance.c_str());
  }
  if (targets && targets->find("state") && (h.status == "OK" || targets->rows() > 0)) {
    const auto& counts = model_.causes();
    const auto failures = counts.failed;
    const auto evaluated = failures + counts.n.back();
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.25f);
    if (failures) {
      ImGui::TextUnformatted("Tracking failed for");
      ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
      ImGui::TextColored(ui::text_color(ui::Tone::Error), "%s", grouped_integer(failures).c_str());
      ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
      ImGui::Text("of %s evaluated targets.", grouped_integer(evaluated).c_str());
    } else ImGui::TextWrapped("No scored tracking failure among %s evaluated target%s.",
                              grouped_integer(evaluated).c_str(), evaluated == 1 ? "" : "s");
    ImGui::PopFont();
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("Evaluated targets %s · Ended without scored failure %s · Excluded %s",
        grouped_integer(evaluated).c_str(), grouped_integer(counts.n.back()).c_str(), grouped_integer(counts.excluded).c_str());
    constexpr auto destination = "Open in Target outcomes";
    ui::same_line_if_fits(destination);
    if (ui::link(destination)) {
      if (ctx.navigation) ctx.navigation->remember_location();
      set_cause_filter(failures ? std::optional<std::size_t>(kFailuresFilter) : std::nullopt);
      outcome_.reset();
      show_tab(ResultsTab::TARGETS);
    }
    tip("Inspect this population in Target outcomes.");
    if (failures) {
      ui::detail_heading("Failures (" + grouped_integer(failures) + ")", {});
      const auto rows = target_rows(*targets, order(*targets, target_sort_), kFailuresFilter);
      if (auto r = draw_table("##overview_rows", *targets, rows, target_sort_, ctx, nullptr, 0))
        choose_outcome(ctx, *targets, *r);
      if (outcome_ && std::find(rows.begin(), rows.end(), *outcome_) != rows.end()) draw_outcome(ctx);
    }
  }
  if (ImGui::BeginTable("##warning_counts", 2)) {
    ui::table_column("Measurement", false, "Tracking deadline-miss ratio");
    ui::table_column("Value", true);
    auto label = [](const char* text) {
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(text);
      ImGui::TableNextColumn();
      ImGui::AlignTextToFramePadding();
    };
    if (const auto* metrics = model_.summary()) {
      std::int64_t warning_count = 0;
      std::int64_t analyst_warnings = 0;
      bool warnings_recorded = false;
      std::vector<std::string> warning_groups;
      for (std::size_t r = 0; r < metrics->rows(); ++r) {
        const auto& csv = metrics->csv();
        if (csv.at(r, "metric") == "WARN_COUNT") {
          if (const auto n = cell_int(csv.at(r, "value")); n && *n >= 0) {
            warnings_recorded = true;
            if (!ctx.vm.truth_shown && model_.summary_hidden(r)) analyst_warnings += *n;
            else {
              warning_count += *n;
              if (*n > 0) warning_groups.push_back(reporting_population(csv.at(r, "group")));
            }
          }
        }
        if (csv.at(r, "group") != "ALL") continue;
        const auto metric = csv.at(r, "metric");
        const auto value = cell_real(csv.at(r, "value"));
        if (!value) continue;
        if (metric == "DEADLINE_MISS_FRAC") {
          std::string fraction;
          const auto a = cell_int(csv.at(r, "a")), b = cell_int(csv.at(r, "b"));
          if (a && b) {
            fraction = std::format(" ({} of {} jobs)", grouped_integer(*a), grouped_integer(*b));
          }
          label("Tracking deadline-miss ratio");
          ImGui::TextWrapped("%s%s", share_text(*value).c_str(), fraction.c_str());
          tip("Fraction of tracking jobs missing their effective deadline.");
        } else if (metric == "U_NOM_MEAN_FRAC") {
          label("Mean requested utilization");
          ImGui::Text("%s", share_text(*value).c_str());
          tip("Estimates average demand from deadlines. It represents requested beam time only when deadlines fall one revisit interval after release.");
        }
      }
      label("Warnings during the run");
      if (warning_groups.empty()) {
        ImGui::TextUnformatted(warnings_recorded ? "None" : "Unavailable");
        if (!warnings_recorded) tip("This run did not record warning counts.");
      } else {
        std::string names;
        for (const auto& group : warning_groups) {
          if (!names.empty()) names += ", ";
          names += group;
        }
        ImGui::TextWrapped("%s (%s)", grouped_integer(warning_count).c_str(), names.c_str());
      }
      if (analyst_warnings) {
        const auto more = "· " + grouped_integer(analyst_warnings) + " more in Analyst view";
        ui::same_line_if_fits(more.c_str());
        if (ui::link(more.c_str())) {
          if (ctx.navigation) ctx.navigation->set_viewpoint(ctx.navigation->source(), true);
          else ctx.actions.set_truth_shown(true);
        }
        tip("Include warnings found against the simulated targets.");
      }
      if (warning_count) {
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize("· Show in Metrics").x +
            2 * ImGui::GetStyle().FramePadding.x <= right) {
          ImGui::SameLine();
          ImGui::TextUnformatted("·"); ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
        }
        if (ui::link("Show in Metrics")) {
          if (ctx.navigation) ctx.navigation->remember_location();
          summary_filter_ = metric_text(ctx.str, "compare.metric.", "WARN_COUNT");
          metric_row_.reset();
          show_tab(ResultsTab::SUMMARY);
        }
        tip("Show the warning counts by kind for this run.");
      }
    }
    label("Warnings at start");
    const auto start = !start_warnings_ ? std::string("Unavailable") :
        *start_warnings_ ? grouped_integer(*start_warnings_) + start_warning_kinds_ : std::string("None");
    ImGui::TextWrapped("%s", start.c_str());
    if (!start_warnings_) tip("This run has no readable record of its input checks.");
    if (start_warnings_.value_or(0) && open_start_checks) {
      ui::same_line_if_fits("· Show checks at start");
      ImGui::TextUnformatted("·"); ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
      if (ui::link("Show checks at start")) open_start_checks();
      tip("Open this run’s input checks in Run files.");
    }
    ImGui::EndTable();
  }
  if (ui::disclosure("Run identity and limitations")) draw_header(ctx);
  if (inline_evidence) retained_evidence(false);
}

void ResultsPanel::choose_outcome(PanelContext& ctx, const TextTable& table, std::size_t row) {
  if (ctx.navigation && outcome_ != row) ctx.navigation->remember_location();
  outcome_ = row;
  event_record_.reset();
  message_ = {};
  evidence_.reset();
  if (!ctx.read_only_report || ctx.vm.stores) select_target(ctx, table, row);
}

void ResultsPanel::draw_outcome(PanelContext& ctx) {
  const auto* t = model_.targets();
  if (!t || !outcome_ || *outcome_ >= t->rows()) return;
  const auto row = *outcome_;
  const auto* manifest = model_.files().manifest ? &*model_.files().manifest : nullptr;
  const auto label = recorded_target(manifest, cell_int(t->csv().at(row, "target_id")).value_or(-1));
  const auto fixed = cell_int(t->csv().at(row, "t_evt_us"));
  ui::detail_heading("Target", label, cell_screen_text(t->csv().at(row, "state"), {"state"}),
                     fixed && *fixed >= 0 ? time_readout(*fixed) : "", "outcome decided at");

  ui::detail_actions();
  if (fixed && *fixed >= 0) {
    const bool local = ctx.vm.stores && (!ctx.read_only_report || ctx.vm.state == GuiState::REPLAY);
    const auto* looks = local ? &(*ctx.vm.stores)[Ring::LOOK] : nullptr;
    const auto first = looks ? looks->first_time() : std::nullopt;
    const bool retained = local && ctx.vm.head && (ctx.vm.head->t_us == *fixed || ctx.vm.state == GuiState::REPLAY);
    const auto event = ctx.read_only_report ? GuiEvent::OPEN_RUN : GuiEvent::REPLAY_THIS;
    const bool can_open = (GuiFsm::defined(ctx.vm.state, event)) && replay_blocker_.empty();
    ImGui::BeginDisabled(!retained && !can_open);
    if (ui::ordinary_action("Inspect this time")) {
      auto subject = outcome_selection(*t, row, true);
      subject.tracks.clear();
      if (retained) {
        ctx.actions.set_truth_shown(true);
        ctx.actions.set_selection({}, subject.targets);
        ctx.actions.seek_time(*fixed);
        ctx.actions.open_screen(ScreenId::GANTT);
      } else {
        UserEventArgs args;
        args.path = ref_->folder;
        args.replay_destination = UserEventArgs::ReplayDestination{*fixed, std::move(subject)};
        ctx.actions.raise(event, args);
      }
    }
    tip(retained ? "Center the timeline on the time this target’s outcome was decided." : can_open ? "Open this recording at the time this target’s outcome was decided." :
        !replay_blocker_.empty() ? replay_blocker_.c_str() : "Close the current comparison to open this recording.");
    ImGui::EndDisabled();
    if (!retained && !can_open && !replay_blocker_.empty()) {
      ui::same_line_if_fits(replay_blocker_.c_str());
      ImGui::TextDisabled("%s", replay_blocker_.c_str());
    }
    history_button(ctx, cell_int(t->csv().at(row, "primary_track_id")), false, recording_.tracks, ref_->folder, *fixed);
    history_button(ctx, cell_int(t->csv().at(row, "target_id")), true, recording_.aircraft, ref_->folder, *fixed);
    if (local && first) ImGui::TextDisabled("Retained looks from %s", time_readout(*first).c_str());
  }
  if (ImGui::BeginTable("##outcome_identity", 2)) {
    ui::table_column("Field", false, "Outcome decided at");
    ui::table_column("Value", true);
    for (auto [key, name] : {std::pair{"class", "Class"}, {"cause","Cause"}, {"sub","Detailed reason"}, {"primary_track_id",ctx.str.tr("outcome.primary_track")}}) {
      const auto raw = t->csv().at(row, key);
      if (std::string_view(key) == "sub" && (raw.empty() || raw == "NONE" ||
          raw == t->csv().at(row, "cause") || (raw == "NOT_CONFIRMED" && t->csv().at(row, "cause") == "F0"))) continue;
      const auto variant = cell_meaning(raw, {key});
      auto shown = variant.recognized ? std::string(variant.name) : std::string{};
      if (std::string_view(key) == "primary_track_id") shown = raw.empty() || raw == "-1" ? "—" : std::string(raw);
      else if (raw == "NOT_CONFIRMED") shown = "Not confirmed";
      else if (raw.empty() || raw == "NONE") shown = "—";
      else if (std::string_view(key) == "cause") shown = cell_screen_text(raw, {"cause"});
      ui::detail_identity(name, shown.empty() ? "See exact values" : shown);
      if (std::string_view(key) == "sub" && variant.recognized) tip(variant.tooltip);
      if (std::string_view(key) == "primary_track_id" && shown == "—") tip(ctx.str.tr("outcome.no_primary_track"));
    }
    if (fixed && *fixed >= 0) ui::detail_identity("Outcome decided at", time_readout(*fixed));
    ImGui::EndTable();
  }
  auto evidence = [&]() -> const OutcomeEvidence& {
    if (!evidence_) evidence_ = read_outcome_evidence(replay::path_from_utf8(ref_->folder), t->csv(), row, ctx.vm.truth_shown, manifest);
    return *evidence_;
  };
  if (ui::disclosure("Evaluation record")) {
    const auto& e = evidence();
    ImGui::Indent(ImGui::GetTreeNodeToLabelSpacing());
    if (e.outcome_matched && fixed && *fixed >= 0)
      ImGui::TextWrapped("Matches the evaluator's decision in eval_events.csv at %s.", time_readout(*fixed).c_str());
    else ImGui::TextWrapped("%s", e.outcome_matched ? "Matches the evaluator's decision in eval_events.csv." :
        e.evaluator_available ? "No decision in eval_events.csv matches this outcome." : "eval_events.csv is unavailable for this run.");
    ImGui::Unindent(ImGui::GetTreeNodeToLabelSpacing());
  }
  if (ui::disclosure("Recorded events near this time")) {
    const auto& e = evidence();
    ImGui::Indent(ImGui::GetTreeNodeToLabelSpacing());
    ImGui::TextDisabled("Events within 1 s of when the outcome was decided");
    for (std::size_t i = 0; i < e.events.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::Selectable(e.events[i].c_str(), event_record_ == e.event_records[i])) event_record_ = e.event_records[i];
      ImGui::PopID();
    }
    if (e.events.empty()) ImGui::TextWrapped("%s", e.events_available ? "No recorded event links this target or its primary track to this time." : "Engine events unavailable.");
    ImGui::Unindent(ImGui::GetTreeNodeToLabelSpacing());
  }
  if (ui::exact_values()) {
    ImGui::Indent(ImGui::GetTreeNodeToLabelSpacing());
    if (event_record_) ImGui::Text("Selected event record   %s", grouped_integer(*event_record_).c_str());
    if (ImGui::BeginTable("##exact_outcome", 2)) {
      ui::table_column("Field", false, "primary_track_id");
      ui::table_column("Value", true);
      for (std::size_t col = 0; col < t->columns().size(); ++col) {
        const auto& field = t->columns()[col];
        const auto exact = t->exact(row, col);
        ImGui::TableNextColumn();
        if (ui::selected_row(std::string(field.name).c_str(), selected_column_ == col)) {
          selected_column_ = col;
          copy_ = exact;
        }
        ImGui::TableNextColumn();
        if (exact.empty()) ImGui::TextDisabled("(empty)");
        else ImGui::TextUnformatted(exact.data(), exact.data() + exact.size());
      }
      ImGui::EndTable();
    }
    if (ctx.vm.truth_shown && !evidence().evaluation.empty()) {
      ctx.truth_drawn = true;
      ImGui::TextWrapped("%s", evidence().evaluation.c_str());
    }
    ImGui::Unindent(ImGui::GetTreeNodeToLabelSpacing());
  }
}

void ResultsPanel::draw_header(PanelContext& ctx) {
  const auto& h = model_.header();
  ImGui::Indent();
  draw_qualifications(qualifications_);
  auto hash = [&](const char* label, const std::string& value, const char* help) {
    if (value.empty()) return;
    ImGui::PushID(label);
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(value.data(), value.data() + std::min<std::size_t>(12, value.size()));
    ui::hover_reason(value.c_str());
    ImGui::TableNextColumn();
    const auto copy = std::string("Copy###Copy ") + (std::string_view(label) == "Result hash" ? "result hash" : "hash");
    if (ui::ordinary_action(copy.c_str())) {
      ctx.actions.copy_text(value);
      copied_hash_ = std::string(label) + " copied.";
    }
    ui::hover_reason(help);
    if (copied_hash_ == std::string(label) + " copied.") {
      ImGui::SameLine();
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted("Copied");
    }
    ImGui::PopID();
  };
  const auto revision = h.commit.empty() || h.commit.find_first_not_of('0') == h.commit.npos ? std::string{} :
      h.commit.substr(0, 12) + (h.dirty ? *h.dirty ? " · modified" : " · unmodified" : "") +
      " · " + (h.tag.empty() ? "no tag" : h.tag);
  if (ImGui::BeginTable("##fingerprints", 3)) {
    const auto longest = std::max_element(qualifications_.begin(), qualifications_.end(), [](const auto& a, const auto& b) {
      return ImGui::CalcTextSize(a.first.c_str()).x < ImGui::CalcTextSize(b.first.c_str()).x;
    });
    ui::table_column("Field", false, longest == qualifications_.end() ? "Export configuration hash" : longest->first.c_str());
    ui::table_column("Value", false, revision.empty() ? "000000000000" : revision.c_str());
    ui::table_column("Action", true);
    hash("Result hash", h.result_hash, "Copy the full fingerprint of the run results.");
    hash("Configuration hash", h.config_hash, "Copy the full fingerprint of the resolved inputs.");
    hash("Export configuration hash", h.h_cfg, "Identifies the configuration shared by exports across seeds and run numbers.");
    if (!revision.empty()) {
      ui::detail_identity("Build revision", revision);
      ImGui::TableNextColumn();
    }
    ImGui::EndTable();
  }
  if (!ctx.read_only_report && ctx.vm.run && ctx.vm.run->rerun) {
    const auto& repeat = *ctx.vm.run->rerun;
    ui::subheading("Repeat verification");
    ImGui::TextUnformatted(repeat.finished ? (repeat.same() ? "Matching results" : "Different results") : "Pending");
    if (ImGui::BeginTable("##repeat_hashes", 3)) {
      ui::table_column("Field", false, "Previous hash");
      ui::table_column("Value", false, "000000000000");
      ui::table_column("Action", true);
      hash("Previous hash", repeat.old_hash, "Copy the original result fingerprint.");
      if (repeat.finished) hash("New hash", repeat.new_hash, "Copy the repeated run’s result fingerprint.");
      ImGui::EndTable();
    }
  }

  ImGui::Unindent();
}

void ResultsPanel::make_model_card() {
  const RunFiles& f = model_.files();
  if (!ref_ || !f.manifest_json.ok()) return;
  const CardWrite w = make_missing_model_card(replay::path_from_utf8(ref_->folder), f.manifest_json.bytes,
                                              core::registry::embedded::registry_hash_hex());
  switch (w.result) {
    case CardWrite::Result::NOTHING_TO_DO: message_ = ActionMessage{K("panel.results.msg.card_none"), {}, {}}; break;
    case CardWrite::Result::WRITTEN: {
      std::string names;
      for (const std::string& n : w.written) names += (names.empty() ? "" : ", ") + n;
      message_ = ActionMessage{w.w_registry ? K("panel.results.msg.card_written_w") : K("panel.results.msg.card_written"),
                               names, {}};
      break;
    }
    case CardWrite::Result::FAILED: message_ = ActionMessage{K("panel.results.msg.card_failed"), w.error, {}}; break;
  }
  watch_.forget();   // the next frame reads the folder again (MODEL-CARD and the button state follow)
}

void ResultsPanel::rerun_same(PanelContext& ctx) {
  if (!GuiFsm::defined(ctx.vm.state, GuiEvent::RERUN_SAME)) return;
  // 13.3a.2 (ADR-0134): the screen's data of the folder is dropped before the event; the shell asks overwrite or
  // another root first. Nothing of the folder is open (files are read whole), and the next frame reads it again.
  model_.clear();
  watch_.forget();
  pending_.reset();
  ctx.actions.raise(GuiEvent::RERUN_SAME, UserEventArgs{});
}

void ResultsPanel::open_compare(PanelContext& ctx, const std::string& other_folder) {
  if (other_folder.empty() || !GuiFsm::defined(ctx.vm.state, GuiEvent::COMPARE_WITH)) return;
  UserEventArgs a;
  a.path = other_folder;
  ctx.actions.raise(GuiEvent::COMPARE_WITH, a);
}

void ResultsPanel::export_series(const PanelContext& ctx) {
  pending_.reset();
  if (!ref_ || !ctx.vm.truth_shown || !verified_record() || model_.targets() == nullptr) return;
  PendingExport p;
  p.id = model_.export_identity();
  const auto shown = shown_targets();
  p.row_count = shown.size();
  p.filter = cause_ ? outcome_labels[*cause_] : "All targets";
  p.series = band_series(model_.bands(), shown);   // bands are in targets.csv row order
  p.plan = plan_export(ref_->out_root, p.id, ScreenId::RESULTS, p.series);
  if (!p.plan.ok()) {
    last_export_recovery = p.plan.error + " Check the export folder, then export again:";
    earlier_export_unchanged = false;
    message_ = ActionMessage{K("panel.results.msg.export_failed"),
        p.plan.error + " Check the export folder, then export again with Export displayed series...", {}};
    return;
  }
  pending_ = std::move(p);
  open_confirm_ = true;
}

void ResultsPanel::confirm_export(bool replace) {
  if (!pending_) return;
  if (!replace) {
    pending_.reset();
    message_ = ActionMessage{K("panel.results.msg.export_cancelled"), {}, {}};
    return;
  }
  // A second export can create a file while the preview is open.
  for (auto& file : pending_->plan.files) {
    std::error_code ec;
    if (!file.exists && std::filesystem::exists(file.path, ec)) {
      pending_->plan = plan_export(ref_->out_root, pending_->id, ScreenId::RESULTS, pending_->series);
      open_confirm_ = true;
      return;
    }
  }
  const ExportResult r = write_export(pending_->plan, pending_->id, ExportView::ANALYST, pending_->series);
  const auto directory = pending_->plan.files.front().path.parent_path();
  std::error_code ec;
  export_directory_ = std::filesystem::is_directory(directory, ec) ? display_path(directory) : std::string{};
  last_export_recovery = r.ok() ? std::string{} : r.error + (r.recovery.empty() ? "" : " " + r.recovery);
  earlier_export_unchanged = !r.ok() && r.originals_restored && pending_->plan.any_exists();
  // A sharing or lock violation names the file; access denied may be an open file or the folder's permissions.
  const bool in_use = !r.blocked_file.empty();
  const bool denied = !in_use && r.error.find("open or access was denied") != std::string::npos;
  const std::string remedy = in_use ? "Close the file in the other program, then export again" :
      denied ? "Close the file in the other program or check folder permissions, then export again" :
      "Check the export folder, then export again";
  if (!r.ok()) {
    if (in_use && earlier_export_unchanged)
      last_export_recovery = r.blocked_file + " is open in another program. Your earlier files are unchanged. " + remedy + ":";
    else last_export_recovery += " " + remedy + ":";
  }
  if (r.ok()) {

    message_ = ActionMessage{K("panel.results.msg.export_done"), grouped_integer(r.written),
                             replay::path_to_utf8(directory.parent_path().filename() / directory.filename())};
  } else {
    message_ = ActionMessage{K("panel.results.msg.export_failed"),
        (in_use ? r.blocked_file + " is open in another program. " :
         denied ? r.error.substr(0, r.error.find('\n')) + " " : std::string{}) + remedy + " with Export displayed series...", {}};
  }
  pending_.reset();
}

void ResultsPanel::draw_export_confirm(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const bool collision = pending_ && pending_->plan.any_exists();
  const std::string title = with_id(collision ? s.tr("panel.results.confirm.title") : "Export displayed series", "export_confirm");
  if (open_confirm_) {
    ImGui::OpenPopup(title.c_str());
    open_confirm_ = false;
  }
  if (!ui::begin_dialog(title.c_str(), true)) return;
  if (!pending_) {   // answered by confirm_export() from outside (a script, a test)
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  if (ctx.read_only_report) ui::saved_identity(identity_text(), saved_stamp_, ref_->folder);
  else ui::identity_line(identity_text());
  if (ImGui::BeginTable("##export_preview", 2)) {
    ui::table_column("Field", false, "Export folder");
    ui::table_column("Value", true);
    auto row = [](const char* label) {
      ImGui::TableNextColumn(); ImGui::TextDisabled("%s", label); ImGui::TableNextColumn();
    };
    row("Run folder"); ui::path_text(ref_->folder);
    row("Viewpoint"); ImGui::TextUnformatted("Analyst view");
    row("Targets"); ImGui::Text("%s (filter: %s)", grouped_integer(pending_->row_count).c_str(), pending_->filter.c_str());
    row("Export folder"); ui::path_text(display_path(pending_->plan.files.front().path.parent_path()));
    tip("Named after the configuration hash, so exports of different settings use separate folders.");
    ImGui::EndTable();
  }
  if (collision) ImGui::TextUnformatted(s.tr("panel.results.confirm.text"));
  for (std::size_t i = 0; i < pending_->series.size(); ++i) {
    ui::subheading(series_label(pending_->series[i].token).c_str());
    for (const auto& f : std::span(pending_->plan.files).subspan(2 * i, 2))
      ui::path_text(replay::path_to_utf8(f.path.filename()));
  }
  const auto* submit = collision ? s.tr("panel.results.confirm.replace") : "Export";
  const auto* cancel = s.tr("panel.results.confirm.cancel");
  const int choice = ui::dialog_actions({
      {submit, true, collision ? "Replace the listed files with this filtered population." : "Write the listed files.", collision},
      {cancel, true, collision ? "Close without writing and keep the existing files." : "Close without writing files."}});
  if (choice != -1 || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    confirm_export(choice == 0);
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

std::optional<std::size_t> ResultsPanel::draw_table(const char* id, const TextTable& t,
                                                    std::span<const std::size_t> rows, Sort& sort,
                                                    const PanelContext& ctx,
                                                    const std::vector<std::int64_t>* selected_ids, std::size_t id_col) {
  const auto* manifest = model_.files().manifest ? &*model_.files().manifest : nullptr;
  const bool metrics = &t == model_.summary();
  const bool tracks = &t == model_.tracks();
  std::vector<std::size_t> cols;
  auto add = [&](std::initializer_list<const char*> names) {
    for (auto name : names) if (auto c = t.find(name)) cols.push_back(*c);
  };
  if (metrics) add({"metric", "value", "group", "form"});
  else if (tracks) add({"track_id", "end_status", "t_create_us", "t_confirm_us", "t_end_us", "end_reason"});
  else add({"target_id", "state", "cause", "t_evt_us", "primary_track_id"});
  if (cols.empty()) { ImGui::TextUnformatted("Required report columns unavailable."); return {}; }
  const bool overview = active_tab_ == ResultsTab::OVERVIEW;
  const bool has_details = metrics ? metric_row_.has_value() : tracks ? recorded_track_.has_value() : outcome_.has_value();
  const float reserved = (has_details ? ImGui::GetContentRegionAvail().y * .40f : 0.f) +
                         (overview ? 3 * ImGui::GetFrameHeightWithSpacing() : 0.f);
  const float height = ui::table_height(static_cast<int>(rows.size()), 1, reserved);
  const auto flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                     ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
  const auto display_value = [&](std::size_t r, std::size_t c) {
    const auto& key = t.columns()[c].name;
    std::string value = t.screen(r, c);
    if (key == "target_id") {
      if (const auto target = cell_int(t.exact(r, c))) value = recorded_target(manifest, *target);
    }
    else if (key == "metric") value = metric_name(ctx.str, r);
    else if (key == "value" && !value.empty()) {
      const auto metric = t.csv().at(r, "metric");
      const auto unit = metric_text(ctx.str, "compare.metric_unit.", metric);
      const auto exact = t.exact(r, c);
      if (metric == "WARN_COUNT" && cell_int(exact))
        value = count_text(*cell_int(exact), "warning", "warnings");
      else if (const auto number = cell_real(exact); number &&
          (metric.ends_with("_FRAC") || unit == "ratio" || unit == "fraction" || unit == "%" || unit == "prob."))
        value = share_text(*number);
      else if (dsp::summary_unit(metric).empty() && !unit.empty()) {
        if (const auto count = cell_int(exact); count && t.csv().at(r, "form") == "COUNT") value = grouped_integer(*count);
        value += " " + unit;
      }
    } else if (key == "form") value = statistic(ctx.str, r);
    else if (key == "group") value = reporting_population(t.csv().at(r, "group"));
    else if (key == "primary_track_id" && (value.empty() || value == "-1")) value = "—";
    else if (key == "cause" && t.exact(r, c) == "NONE") value = "—";
    else if (key.starts_with("t_")) {
      if (const auto time = cell_int(t.exact(r, c))) {
        value = time_readout(*time);
        value.resize(value.size() - 2);  // The column heading supplies the unit.
      }
    }
    if (value.find_first_of("eE") != value.npos)
      if (const auto number = cell_real(value)) value = plain_number(*number);
    if (value.empty()) value = key == "value" ? "Unavailable" : "—";
    return value;
  };
  const auto numeric_column = [&](std::size_t c) {
    const auto& key = t.columns()[c].name;
    return key.ends_with("_id") || key.ends_with("_us") || key == "value" || key == "state" || key == "end_status";
  };
  if (sort.width_samples.empty() || sort.font_size != ImGui::GetFontSize() || sort.analyst != ctx.vm.truth_shown) {
    sort.width_samples.assign(t.columns().size(), {});
    sort.font_size = ImGui::GetFontSize();
    sort.analyst = ctx.vm.truth_shown;
    for (auto c : cols) {
      if (!numeric_column(c)) continue;
      float widest = 0;
      for (std::size_t r = 0; r < t.rows(); ++r) {
        if (metrics && !ctx.vm.truth_shown && model_.summary_hidden(r)) continue;
        auto value = display_value(r, c);
        const float width = ImGui::CalcTextSize(value.c_str()).x;
        if (width > widest) { widest = width; sort.width_samples[c] = std::move(value); }
      }
    }
  }
  const float report_width = ImGui::GetContentRegionAvail().x;
  if (!ImGui::BeginTable(id, static_cast<int>(cols.size()), flags, {0, height})) return {};
  ImGui::TableSetupScrollFreeze(0, 1);
  for (auto c : cols) {
    auto label = column_head_text(t.columns()[c]);

    if (metrics && (t.columns()[c].name == "metric" || t.columns()[c].name == "group")) {
      // Anchor the column starts to the report width even when filtering removes the scrollbar.
      const auto fraction = t.columns()[c].name == "metric" ? .50f : .22f;
      ImGui::TableSetupColumn(label.c_str(), ImGuiTableColumnFlags_WidthFixed, report_width * fraction, static_cast<ImGuiID>(c));
    } else if (numeric_column(c)) {
      const auto width = std::max(ImGui::CalcTextSize(sort.width_samples[c].c_str()).x,
                                  ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight());
      ImGui::TableSetupColumn(label.c_str(), ImGuiTableColumnFlags_WidthFixed, width, static_cast<ImGuiID>(c));
    } else ui::table_column(label.c_str(), true, "", static_cast<ImGuiID>(c));
  }
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (std::size_t n = 0; n < cols.size(); ++n) {
    ImGui::TableSetColumnIndex(static_cast<int>(n));
    ImGui::TableHeader(ImGui::TableGetColumnName());
    const auto d = guide_column(metrics ? "summary.csv" : tracks ? "tracks.csv" : "targets.csv", t.columns()[cols[n]].name);
    const auto key = t.columns()[cols[n]].name;
    if (key == "t_evt_us") tip("Time the evaluator decided this target’s outcome, at failure or the end of evaluation.");
    else if (key == "primary_track_id") tip("The track the evaluator matched to this target to score its accuracy.");
    else if (key == "end_status") tip(ctx.str.tr("panel.results.track.last_state_tip"));
    else if (!d.meaning.empty()) tip(std::string(d.meaning).c_str());
  }
  if (auto* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsDirty && specs->SpecsCount) {
    sort.col = specs->Specs[0].ColumnUserID;
    sort.desc = specs->Specs[0].SortDirection == ImGuiSortDirection_Descending;
    sort.valid = false;
    specs->SpecsDirty = false;
  }
  const auto selection_it = std::find_if(rows.begin(), rows.end(), [&](auto row) {
    if (metrics) return metric_row_ == row;
    if (tracks) return recorded_track_ && id_col < t.columns().size() && cell_int(t.exact(row, id_col)) == recorded_track_;
    return outcome_ == row;
  });
  const int selected_index = selection_it == rows.end() ? -1 : static_cast<int>(selection_it - rows.begin());
  const bool reveal = reveal_selection(selected_index);
  std::optional<std::size_t> clicked;
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(rows.size()));
  if (reveal) clipper.IncludeItemByIndex(selected_index);
  while (clipper.Step()) for (int j = clipper.DisplayStart; j < clipper.DisplayEnd; ++j) {
    const auto r = rows[j];
    const auto id_value = id_col < t.columns().size() ? cell_int(t.exact(r, id_col)) : std::nullopt;
    bool selected = selected_ids && id_value && std::find(selected_ids->begin(), selected_ids->end(), *id_value) != selected_ids->end();
    const bool selected_record = metrics ? metric_row_ == r : tracks ? id_value && recorded_track_ == id_value : outcome_ == r;
    ImGui::TableNextRow();
    if (selected || selected_record) ui::fill_selected_row();
    ImGui::PushID(static_cast<int>(r));
    for (std::size_t n = 0; n < cols.size(); ++n) {
      ImGui::TableSetColumnIndex(static_cast<int>(n));
      const auto c = cols[n];
      const auto key = t.columns()[c].name;
      const auto value = display_value(r, c);
      ImGui::PushID(static_cast<int>(c));
      if (n == 0 && focus_first_outcome_ && !metrics && !tracks && j == 0) {
        ImGui::SetKeyboardFocusHere();
        focus_first_outcome_ = false;
      }
      // Keep the row-entry address on the leading cell for workspace navigation.
      const auto cell_label = value + (n == 0 ? "###row" : "###cell");
      const bool numeric = key.ends_with("_us") || key == "value" || key == "track_id" || key == "primary_track_id";
      if (numeric) ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, {1, 0});
      if (ImGui::Selectable(cell_label.c_str(), false)) {
        selected_column_ = c;
        clicked = r;
        copy_ = t.exact(r, c);
      }
      if (n == 0 && reveal && j == selected_index) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
      if (numeric) ImGui::PopStyleVar();
      ImGui::PopID();
      if (metrics && key == "metric") tip(metric_text(ctx.str, "compare.metric_tip.", t.exact(r, c)).c_str());
      else if (key == "primary_track_id" && value == "—") tip(ctx.str.tr("outcome.no_primary_track"));
      else if (key == "form" && value == "Share" && t.csv().at(r, "metric").starts_with("OCC_"))
        tip("Share of the measured run duration spent in this antenna activity.");
      else if (key == "form" && t.exact(r, c) == "RATIO") tip(value == "Mean" ? "Pooled over the whole run: the sum over all samples divided by their number." : "Pooled over the whole run: the total numerator divided by the total denominator.");
      else if (value == "Unavailable") tip("This run did not record this value.");
      else if (const auto v = cell_meaning(t.exact(r, c), t.columns()[c]); v.recognized) tip(v.tooltip);
    }
    ImGui::PopID();
  }
  ImGui::EndTable();
  return clicked;
}

std::string ResultsPanel::metric_name(const Strings& strings, std::size_t row) const {
  const auto& csv = model_.summary()->csv();
  const auto metric = csv.at(row, "metric");
  auto name = metric_text(strings, "compare.metric.", metric);
  if (name.empty()) name = "Unrecognized metric";
  const auto e = cell_int(csv.at(row, "e")).value_or(-1);
  const bool survival = metric.starts_with("KM_") && e >= 100 && e <= 109;
  const bool incidence = metric.starts_with("AJ_") && e >= 200 && e <= 249;
  if (survival || incidence) {
    if (incidence) name += std::string(" · ") + outcome_labels[(e - 200) / 10];
    const auto* times = model_.files().manifest ? &*model_.files().manifest : nullptr;
    for (auto key : {"config","resolved","evaluation","survival","report_times_s"}) times = times ? times->find(key) : nullptr;
    const auto index = static_cast<std::size_t>(e % 10);
    if (times && times->is_array() && index < times->as_array().size()) {
      const auto& t = times->as_array()[index];
      if (t.is_number()) return name + std::format(" at {:g} s", t.as_double());
      if (t.is_string() && cell_real(t.as_string())) return name + " at " + t.as_string() + " s";
    }
    return name + std::format(" · report time {} unavailable", index + 1);
  }
  if (metric.starts_with("RMSE_") && metric.find("MAN") != metric.npos) {
    const auto at = metric.find("MAN") + 3;
    if (at < metric.size() && (metric[at] == '0' || metric[at] == '1')) {
      const auto i = static_cast<std::size_t>(metric[at] - '0');
      const auto* thresholds = model_.files().manifest ? &*model_.files().manifest : nullptr;
      for (const auto key : {"config","resolved","evaluation","acc","maneuver_thr_mps2"})
        thresholds = thresholds ? thresholds->find(key) : nullptr;
      std::string value = "unavailable";
      if (thresholds && thresholds->is_array() && i < thresholds->as_array().size()) {
        const auto& item = thresholds->as_array()[i];
        const auto number = item.is_number() ? std::optional<double>{item.as_double()} :
            item.is_string() ? cell_real(item.as_string()) : std::nullopt;
        if (number) value = plain_number(*number) + " m/s²";
      }
      name += value == "unavailable" ? " · Acceleration threshold unavailable" : " · Threshold " + value;
    }
  }
  if (metric.starts_with("LATENESS_Q") && metric.size() == std::string_view("LATENESS_Q0_US").size()) {
    const int i = metric[10] - '0';
    const auto* v = model_.files().manifest ? &*model_.files().manifest : nullptr;
    for (auto key : {"config", "resolved", "evaluation", "rt", "quantiles"}) v = v ? v->find(key) : nullptr;
    if (v && v->is_array() && i >= 0 && i < static_cast<int>(v->as_array().size())) {
      const auto& q = v->as_array()[i];
      const auto p = q.is_number() ? std::optional<double>(q.as_double()) :
          q.is_string() ? cell_real(q.as_string()) : std::nullopt;
      if (p) name = std::format("Tracking lateness P{:g}", *p * 100);
    }
  }
  return name;
}

std::string ResultsPanel::statistic(const Strings& labels, std::size_t row) const {
  const auto& csv = model_.summary()->csv();
  const auto form = csv.at(row, "form");
  const auto metric = csv.at(row, "metric");
  const auto name = metric_name(labels, row);
  const auto marker = name.rfind(" P");
  const auto percentile = marker == name.npos ? std::string_view{} : std::string_view(name).substr(marker + 1);
  return display::summary_statistic(metric, form, name, percentile);
}

void ResultsPanel::draw_summary(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const TextTable* t = model_.summary();
  if (t == nullptr) {
    ImGui::TextDisabled("%s", s.tr("panel.results.info.no_table"));
    return;
  }
  ui::label_control(s.tr("panel.results.filter.metric"));
  if (focus_filter_) {   // Ctrl+F (13.3.6)
    ImGui::SetKeyboardFocusHere();
    focus_filter_ = false;
  }
  tables::text_box("##summary_filter", summary_filter_, s.tr("panel.results.hint.metric"), 12.0f * ImGui::GetFontSize());
  const auto sorted = order(*t, summary_sort_, &s);
  std::vector<std::size_t> rows(sorted.begin(), sorted.end());
  if (!summary_filter_.empty()) {
    std::erase_if(rows, [&](std::size_t row) {
      const auto metric = t->csv().at(row, "metric");
      const auto caption = metric_name(s, row);
      return !tables::contains_ascii_nocase(metric, summary_filter_) &&
             !tables::contains_ascii_nocase(t->csv().at(row, "group"), summary_filter_) &&
             !tables::contains_ascii_nocase(reporting_population(t->csv().at(row, "group")), summary_filter_) &&
             !tables::contains_ascii_nocase(caption, summary_filter_);
    });
  }
  const auto hidden = ctx.vm.truth_shown ? 0 : std::erase_if(rows, [&](auto row) { return model_.summary_hidden(row); });
  ImGui::SameLine();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(count_text(rows.size(), summary_filter_.empty() ? "metric" : "matching metric", summary_filter_.empty() ? "metrics" : "matching metrics").c_str());
  if (!ctx.vm.truth_shown && hidden > 0) {
    bool analyst = false;
    const auto label = "Show " + count_text(hidden, summary_filter_.empty() ? "more metric" : "more matching metric",
        summary_filter_.empty() ? "more metrics" : "more matching metrics") + " (switch to Analyst view)";
    ui::same_line_if_fits(label.c_str());
    if (ui::analyst_link(analyst, label.c_str())) ctx.actions.set_truth_shown(analyst);
    tip("Switch to Analyst view to inspect metrics derived from the simulated world.");
  }
  if (ctx.vm.truth_shown) {   // a row of the 13.3.2 list on screen is a truth element
    for (const std::size_t r : rows) {
      if (model_.summary_hidden(r)) {
        ctx.truth_drawn = true;
        break;
      }
    }
  }
  if (metric_row_ && std::find(rows.begin(), rows.end(), *metric_row_) == rows.end()) { metric_row_.reset(); copy_.reset(); }
  if (const auto selected = draw_table("##summary", *t, rows, summary_sort_, ctx, nullptr, 0)) {
    if (ctx.navigation) ctx.navigation->remember_location();
    metric_row_ = selected;
  }
  if (!metric_row_) return;
  ImGui::BeginChild("##metric_details");
  const auto row = *metric_row_;
  const auto token = t->csv().at(row, "metric");
  ui::detail_heading("Metric", metric_name(s, row), statistic(s, row));
  ui::detail_actions();
  if (copy_ && ui::ordinary_action("Copy exact value")) ctx.actions.copy_text(*copy_);
  ImGui::TextWrapped("%s", metric_text(s, "compare.metric_tip.", token).c_str());
  if (ImGui::BeginTable("##metric_fields", 2)) {
    ui::table_column("Field", false, "Sample count");
    ui::table_column("Value", true);
    for (auto [key, label] : {std::pair{"group","Group"}, {"a","Numerator"}, {"b","Denominator"}, {"n","Sample count"}}) {
      if ((std::string_view(key) == "a" || std::string_view(key) == "b") && t->csv().at(row, "form") != "RATIO") continue;
      const auto exact = t->csv().at(row, key);
      const auto column = t->find(key);
      const auto integer = cell_int(exact);
      const auto shown = std::string_view(key) == "group" ? reporting_population(exact) :
          integer ? grouped_integer(*integer) : cell_real(exact) ? plain_number(*cell_real(exact)) : std::string(exact);
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(label);
      ImGui::TableNextColumn();
      ImGui::PushID(key);
      if (ImGui::Selectable(shown.empty() ? "Unavailable" : shown.c_str(), column && selected_column_ == column) && column) {
        selected_column_ = column;
        copy_ = exact;
      }
      if (shown.empty()) ui::hover_reason("This run did not record this value.");
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (ui::exact_values()) for (const auto key : {"metric", "value"}) {
    const auto value = t->csv().at(row, key);
    const auto column = t->find(key);
    const auto caption = std::string(std::string_view(key) == "metric" ? "Recorded identifier   " : "Recorded value   ") + std::string(value);
    if (ImGui::Selectable(caption.c_str(), selected_column_ == column)) { selected_column_ = column; copy_ = value; }
  }
  ImGui::EndChild();
}

void ResultsPanel::draw_cause_bars(PanelContext& ctx) {
  auto choose = [&](std::optional<std::size_t> value, bool keep_population = false) {
    if (ctx.navigation) ctx.navigation->remember_location();
    message_ = {};
    if (keep_population) cause_ = value;
    else set_cause_filter(value);
    outcome_.reset(); evidence_.reset(); copy_.reset();
  };
  const bool cause = cause_ && *cause_ < 5;
  ui::label_control("Outcome");
  ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, 15 * ImGui::GetFontSize()));
  if (focus_filter_) { ImGui::SetKeyboardFocusHere(); focus_filter_ = false; }
  if (ui::value_combo("##outcome", population_ ? outcome_labels[*population_] : "All targets")) {
    if (ImGui::Selectable("All targets", !population_)) choose({});
    for (auto i : {kEvaluatedFilter, kFailuresFilter, std::size_t{5}, kExcludedFilter})
      if (ImGui::Selectable(outcome_labels[i], population_ == i)) choose(i);
    ImGui::EndCombo();
  }
  tip("Restrict targets to the selected scored population.");
  if (model_.causes().failed && (!cause_ || cause || *cause_ == kFailuresFilter || *cause_ == kEvaluatedFilter)) {
    ui::same_line_if_fits("Failure cause   Primary track deleted near target      ");
    ui::label_control("Failure cause");
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, 15 * ImGui::GetFontSize()));
    if (ui::value_combo("##failure_cause", cause ? outcome_labels[*cause_] : "All")) {
      if (ImGui::Selectable("All", !cause)) choose(population_, true);
      for (std::size_t i = 0; i < 5; ++i)
        if (model_.causes().n[i] && ImGui::Selectable(outcome_labels[i], cause_ == i)) choose(i, true);
      ImGui::EndCombo();
    }
    tip("Restrict failures to the selected recorded cause.");
  }
  if (cause_) {
    ui::same_line_if_fits("Show all targets");
    if (ui::ordinary_action("Show all targets")) choose({});
    tip("Clear both population and failure-cause filters.");
  }
}

void ResultsPanel::draw_targets(PanelContext& ctx) {
  const TextTable* t = model_.targets();
  if (t == nullptr) {
    ImGui::TextDisabled("%s", ctx.str.tr("panel.results.info.no_table"));
    return;
  }
  draw_cause_bars(ctx);
  const std::vector<std::size_t> rows = shown_targets();
  if (cause_) {
    const auto count = ctx.str.fmt("panel.results.info.bands_shown", {{"n", grouped_integer(rows.size())}, {"total", grouped_integer(t->rows())}});
    ui::same_line_if_fits(count.c_str());
    ImGui::TextDisabled("%s", count.c_str());
  }
  std::vector<std::int64_t> selected;
  if (outcome_ && *outcome_ < t->rows()) {
    if (auto id = cell_int(t->csv().at(*outcome_, "target_id"))) selected.push_back(*id);
  }
  const auto id_col = t->find("target_id").value_or(t->columns().size());
  if (const auto r = draw_table("##targets", *t, rows, target_sort_, ctx, &selected, id_col)) choose_outcome(ctx, *t, *r);
  if (outcome_) {
    if (ImGui::BeginChild("##outcome_details")) draw_outcome(ctx);
    ImGui::EndChild();
  }
}

void ResultsPanel::draw_tracks(PanelContext& ctx) {
  const TextTable* t = model_.tracks();
  if (t == nullptr) {
    ImGui::TextDisabled("%s", model_.header().log_level == "L0" ? "Track histories were not recorded at L0." : ctx.str.tr("panel.results.info.no_table"));
    return;
  }
  std::vector<std::int64_t> selected;
  const bool independent = ctx.read_only_report && !ctx.vm.stores;
  if (independent) {
    if (recorded_track_) selected.push_back(*recorded_track_);
  } else if (ctx.vm.selection != nullptr) {
    for (const TrackId id : ctx.vm.selection->tracks) selected.push_back(static_cast<std::int64_t>(id));
  }
  const std::size_t id_col = t->find("track_id").value_or(t->columns().size());
  if (const std::optional<std::size_t> r = draw_table("##tracks", *t, order(*t, track_sort_), track_sort_, ctx,
                                                      &selected, id_col)) {
    if (const std::optional<std::int64_t> id = cell_int(t->csv().at(*r, "track_id")); id && *id >= 0) {
      if (ctx.navigation) ctx.navigation->remember_location();
      recorded_track_ = *id;
      if (!independent) {
        Selection track;
        track.tracks = {static_cast<TrackId>(*id)};
        if (ctx.navigation) ctx.navigation->select(ctx.navigation->source(), std::move(track));
        else ctx.actions.set_selection({static_cast<TrackId>(*id)}, {});
      }
    }
  }
  if (recorded_track_) {
    ImGui::BeginChild("##track_details");
    for (std::size_t row = 0; row < t->rows(); ++row) {
      if (cell_int(t->csv().at(row, "track_id")) != recorded_track_) continue;
      const auto ended = cell_int(t->csv().at(row, "t_end_us"));
      ui::detail_heading("Track", std::to_string(*recorded_track_), cell_screen_text(t->csv().at(row, "end_reason"), {"end_reason"}),
                         ended ? time_readout(*ended) : "", "ended at");
      ui::detail_actions();
      if (copy_ && ui::ordinary_action("Copy exact value")) ctx.actions.copy_text(*copy_);
      history_button(ctx, recorded_track_, false, recording_.tracks, ref_->folder,
                     cell_int(t->csv().at(row, "t_end_us")).value_or(0), copy_.has_value());
      if (ended && replay_blocker_.empty() &&
          GuiFsm::defined(ctx.vm.state, ctx.read_only_report ? GuiEvent::OPEN_RUN : GuiEvent::REPLAY_THIS)) {
        if (ui::ordinary_action("Inspect this time")) {
          Selection s; s.tracks.push_back(static_cast<TrackId>(*recorded_track_));
          UserEventArgs args; args.path = ref_->folder;
          args.replay_destination = UserEventArgs::ReplayDestination{*ended, std::move(s)};
          ctx.actions.raise(ctx.read_only_report ? GuiEvent::OPEN_RUN : GuiEvent::REPLAY_THIS, args);
        }
        tip("Open the verified recording at this track’s recorded end time.");
      }
      const float row_height = ui::row_height();
      const float height = std::max(1.f, std::floor(ImGui::GetContentRegionAvail().y / row_height) * row_height);
      ui::begin_detail_values(height);
      if (ImGui::BeginTable("##track_fields", 2, ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Value");
        for (std::size_t c = 0; c < t->columns().size(); ++c) {
          const auto& col = t->columns()[c];
          if (col.name == "run" || (col.analyst && !ctx.vm.truth_shown)) continue;
          if (std::ranges::none_of(track_columns(), [&](const auto& known) { return known.name == col.name; })) continue;
          ctx.truth_drawn |= col.analyst;
          ImGui::PushID(static_cast<int>(c));
          ImGui::TableNextColumn();
          auto label = column_head_text(col);
          if (col.quantity == display::Quantity::TIME && label.ends_with(" (s)")) label.resize(label.size() - 4);
          ImGui::TextUnformatted(label.c_str());
          ImGui::TableNextColumn();
          auto shown = t->screen(row, c);
          const auto exact = t->exact(row, c);
          if (col.quantity == display::Quantity::TIME) if (auto at = cell_int(exact)) {
            shown = time_readout(*at);
          }
          const auto value = cell_meaning(exact, col);
          if (col.name == "bind_target_id") {
            const auto id = cell_int(exact);
            shown = id && *id >= 0 ? recorded_target(model_.files().manifest ? &*model_.files().manifest : nullptr, *id) : "—";
          } else if (value.recognized && col.quantity == display::Quantity::TOKEN && col.name != "end_reason" && col.name != "end_status")
            shown = exact == "NONE" ? "—" : value.name;
          if (col.quantity == display::Quantity::PROBABILITY)
            if (const auto p = cell_real(exact)) shown = probability_text(*p);
          if (shown.find_first_of("eE") != shown.npos)
            if (const auto number = cell_real(shown)) shown = plain_number(*number);
          if (ImGui::Selectable((shown.empty() ? "—" : shown.c_str()), selected_column_ == c)) {
            selected_column_ = c;
            copy_ = exact;
          }
          if (value.recognized) tip(value.tooltip);
          ImGui::PopID();
        }
        ImGui::EndTable();
      }
      if (ui::exact_values()) {
        ImGui::Indent(ImGui::GetTreeNodeToLabelSpacing());
        for (std::size_t c = 0; c < t->columns().size(); ++c) {
          const auto& column = t->columns()[c];
          if (column.analyst && !ctx.vm.truth_shown) continue;
          const auto line = std::string(column.name) + "   " + std::string(t->exact(row, c));
          if (ImGui::Selectable(line.c_str(), selected_column_ == c)) { selected_column_ = c; copy_ = t->exact(row, c); }
        }
        ImGui::Unindent(ImGui::GetTreeNodeToLabelSpacing());
      }
      ImGui::EndChild();
      break;
    }
    ImGui::EndChild();
  }
}

void ResultsPanel::draw_bands(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const TextTable* t = model_.targets();
  if (t == nullptr) {
    ImGui::TextDisabled("%s", s.tr("panel.results.info.no_table"));
    return;
  }
  if (!ctx.vm.truth_shown) {   // 13.3.2: coverage intervals and F1 marks are analyst elements
    bool analyst = false;
    if (ui::analyst_link(analyst)) ctx.actions.set_truth_shown(analyst);
    return;
  }
  draw_cause_bars(ctx);
  const std::vector<std::size_t> rows = shown_targets();
  if (!rows.empty()) ctx.truth_drawn = true;
  const auto* manifest = model_.files().manifest ? &*model_.files().manifest : nullptr;
  const Theme theme = ctx.theme;
  const float fs = ImGui::GetFontSize();
  const float lh = ImGui::GetTextLineHeight();
  ImDrawList* dl = ImGui::GetWindowDrawList();

  // Legend: every colour has a shape twin (13.4.2).
  enum class Mark { Appeared, Decided, Ended, Deleted, Censored, NeverConfirmed, Loss };
  const float radius = std::max(3.5f, lh * .24f);
  auto marker = [&](ImDrawList* draw, Mark type, ImVec2 c) {
    const auto ink = im(dsp::body_text(theme));
    const auto loss = dsp::series_color(Color::VERMILLION, theme);
    const float r = radius;
    switch (type) {
      case Mark::Appeared: // Flag at the start of the target record.
        draw->AddLine({c.x-r,c.y+r}, {c.x-r,c.y-r}, ink, 1.5f);
        draw->AddLine({c.x-r,c.y-r}, {c.x+r,c.y-r}, ink, 1.5f);
        break;
      case Mark::Decided: draw->AddCircle(c, r, ink, 0, 1.5f); break;
      case Mark::Ended: draw->AddRect({c.x-r,c.y-r}, {c.x+r,c.y+r}, ink); break;
      case Mark::Deleted:
        draw->AddLine({c.x-r,c.y-r}, {c.x+r,c.y+r}, ink, 1.5f);
        draw->AddLine({c.x-r,c.y+r}, {c.x+r,c.y-r}, ink, 1.5f);
        break;
      case Mark::Censored: draw->AddTriangle({c.x-r,c.y-r}, {c.x-r,c.y+r}, {c.x+r,c.y}, ink, 1.5f); break;
      case Mark::NeverConfirmed: draw->AddCircleFilled(c, r, loss); break;
      case Mark::Loss: draw->AddQuad({c.x,c.y-r}, {c.x+r,c.y}, {c.x,c.y+r}, {c.x-r,c.y}, loss, 2.f); break;
    }
  };
  auto legend = [&](int kind, std::string_view key) {
    const float width = 2.8f * fs + ImGui::CalcTextSize(s.tr(key)).x;
    if (kind && ImGui::GetItemRectMax().x + width + fs < ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x)
      ImGui::SameLine(0.f, fs);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 a(p.x, p.y + 0.2f * lh);
    const ImVec2 b(p.x + 1.6f * fs, p.y + 0.8f * lh);
    const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    switch (kind) {
      case 0:
        dl->AddRectFilled(a, b, im(Color::GREY_60, 0.25));
        dl->AddRect(a, b, dsp::series_color(Color::GREY_60, theme));
        break;
      case 1: dl->AddRectFilled(ImVec2(a.x, c.y - 0.2f * lh), ImVec2(b.x, c.y + 0.2f * lh), dsp::series_color(Color::SKY_BLUE, theme)); break;
      case 2: dl->AddRect(ImVec2(a.x, c.y - 0.12f * lh), ImVec2(b.x, c.y + 0.12f * lh), dsp::series_color(Color::SKY_BLUE, theme)); break;
      case 3: marker(dl, Mark::Loss, c); break;
      case 4: marker(dl, Mark::Deleted, c); break;
      case 5: marker(dl, Mark::Censored, c); break;
      case 6: marker(dl, Mark::NeverConfirmed, c); break;
    }
    ImGui::Dummy(ImVec2(1.8f * fs, lh));
    ImGui::SameLine();
    ImGui::TextUnformatted(s.tr(key));
    constexpr std::array tips{"Shows when this target was in coverage.", "Shows the track selected as primary by the evaluator.",
        "Shows another track the evaluator associated with this target.", "Marks the evaluator’s position-error failure time.",
        "Marks the end of the primary track.", "Marks a target whose evaluation ended without a scored failure.", "Marks when the outcome of a never-confirmed target was decided."};
    tip(tips[kind]);
  };
  legend(0, K("panel.results.legend.coverage"));
  legend(1, K("panel.results.legend.primary"));
  legend(2, K("panel.results.legend.other"));
  legend(3, K("panel.results.legend.f1"));
  legend(4, K("panel.results.legend.deleted"));
  legend(5, K("panel.results.legend.censored"));
  legend(6, K("panel.results.legend.never_confirmed"));
  auto run_boundary = [&](ImDrawList* draw, float x, float y, float height) {
    for (int dash : {0, 2, 4})
      draw->AddLine({x, y + dash * height / 5}, {x, y + (dash + 1) * height / 5}, im(dsp::muted_text(theme)), 2);
  };
  for (auto [lane, name] : {std::pair{0, "Target appears"}, {1, "Outcome decided"}, {2, "Target ends"}, {3, "End of run"}}) {
    const float width = fs + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(name).x;
    if (lane && ImGui::GetItemRectMax().x + fs + width <= ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x)
      ImGui::SameLine(0, fs);
    const auto pos = ImGui::GetCursorScreenPos();
    const float x = pos.x + fs * .5f;
    if (lane == 3) {
      run_boundary(dl, x, pos.y, lh);
    } else {
      dl->AddLine({pos.x, pos.y + lh * .5f}, {pos.x + fs, pos.y + lh * .5f}, im(dsp::muted_text(theme)));
      marker(dl, lane == 0 ? Mark::Appeared : lane == 1 ? Mark::Decided : Mark::Ended, {x, pos.y + lh * .5f});
    }
    ImGui::Dummy({fs, lh}); ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x); ImGui::TextUnformatted(name);
    if (lane == 2) tip("The simulated target leaves the scenario, or is still present at run end. It may have left coverage earlier.");
    if (lane == 3) tip("Simulation time at the end of the run.");
  }
  ImGui::BeginDisabled(!verified_record() || ref_->out_root.empty() || rows.empty());
  if (ui::primary_action(with_id(s.tr("panel.results.button.export"), "export").c_str())) export_series(ctx);
  ImGui::EndDisabled();
  tip(!verified_record() ? "Export requires a verified run identity." :
      ref_->out_root.empty() ? s.tr("panel.results.tip.no_out_root") : rows.empty() ? "No targets match this filter." :
      "Export the series for every target in the filtered population.");
  ImGui::SameLine();
  ImGui::TextDisabled("%s", s.fmt("panel.results.info.bands_shown", {{"n", grouped_integer(rows.size())},
                                                                     {"total", grouped_integer(t->rows())}}).c_str());
  tip("The lifetime view follows the outcome table’s filter and row order.");

  if (outcome_ && *outcome_ < t->rows()) {
    ImGui::SameLine();
    ImGui::Text("Selected target %s", recorded_target(manifest, model_.bands()[*outcome_].target_id).c_str());
  }
  const float feedback_y = ImGui::GetCursorPosY();
  const bool failed = message_.key == "panel.results.msg.export_failed";
  if (!export_directory_.empty()) {
      if (ui::ordinary_action("Show export folder in Explorer")) {
        const bool opened = folder_opener ? folder_opener(export_directory_) : open_in_explorer(export_directory_);
        message_ = {opened ? K("panel.results.msg.export_opened") : K("panel.results.msg.export_open_failed"), {}, {}};
      }
      tip("Open the folder with the exported series in Windows Explorer.");
      ImGui::SameLine();
  }
  if (failed) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("Export failed: %s", message_.a.c_str());
    if (open_exports) {
      ui::same_line_if_fits("Details");
      if (ui::link("Details")) open_exports();
      tip("Read the export error and the recovery status of the files.");
    }
  } else {
    const auto status = message_.empty() ? std::string{} : s.fmt(message_.key, {{"a", message_.a}, {"b", message_.b}});
    ui::status_slot(status);
  }

  ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), feedback_y + ImGui::GetFrameHeightWithSpacing()));
  float label_w = ImGui::CalcTextSize("Target").x;
  for (auto row : rows)
    label_w = std::max(label_w, ImGui::CalcTextSize(recorded_target(manifest, model_.bands()[row].target_id).c_str()).x);
  const float left = ImGui::GetCursorPosX();
  ImGui::TextUnformatted("Target");
  ImGui::SameLine(left + label_w + fs + std::max(0.f, (ImGui::GetContentRegionAvail().x - label_w - ImGui::CalcTextSize("Time (s)").x) * .5f));
  ImGui::TextUnformatted("Time (s)");
  const ImVec2 top = ImGui::GetCursorScreenPos();
  const float avail = ImGui::GetContentRegionAvail().x;
  const float scroll_w = ImGui::GetStyle().ScrollbarSize;
  const TimeAxis axis{model_.t_end(), top.x + label_w + fs, std::max(avail - label_w - 2.0f * fs - scroll_w, 4.0f * fs)};
  const ImU32 muted = im(dsp::muted_text(theme));
  const auto ticks = display::axis_ticks(0, axis.t_end, static_cast<int>(axis.width), display::time_tick_spacing * ctx.scale);
  for (int i = 0; i < ticks.count; ++i) {
    const Time tick = ticks.first + i * ticks.step;
    const float x = axis.x(tick);
    dl->AddLine(ImVec2(x, top.y + lh), ImVec2(x, top.y + lh + 0.4f * lh), muted);
    const std::string label = display::tick_label(tick, ticks.step);
    const float label_width = ImGui::CalcTextSize(label.c_str()).x;
    dl->AddText({std::clamp(x - label_width * .5f, top.x, top.x + std::max(0.f, avail - label_width)), top.y},
                muted, label.c_str());
  }
  ImGui::Dummy(ImVec2(avail, 1.5f * lh));

  // One row per shown target (the target table's filter and order).
  const float row_h = 1.25f * lh;
  const float band_height = outcome_ ? std::min(ImGui::GetContentRegionAvail().y * .55f,
      rows.size() * (row_h + ImGui::GetStyle().ItemSpacing.y) + ImGui::GetStyle().ItemSpacing.y) : 0.f;
  ImGui::BeginChild("##bands", ImVec2(0.0f, band_height), ImGuiChildFlags_None);
  ImDrawList* cdl = ImGui::GetWindowDrawList();
  const std::span<const LifetimeBand> bands = model_.bands();
  std::vector<std::int64_t> selected;
  if (ctx.vm.selection != nullptr) selected = ctx.vm.selection->targets;
  ImGuiListClipper clipper;
  const auto lane = outcome_ ? std::find(rows.begin(), rows.end(), *outcome_) : rows.end();
  const int selected_index = lane == rows.end() ? -1 : static_cast<int>(lane - rows.begin());
  const bool reveal = reveal_selection(selected_index);
  clipper.Begin(static_cast<int>(rows.size()), row_h + ImGui::GetStyle().ItemSpacing.y);
  if (reveal) clipper.IncludeItemByIndex(selected_index);
  while (clipper.Step()) {
    for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
      const std::size_t r = rows[static_cast<std::size_t>(k)];
      const LifetimeBand& b = bands[r];
      ImGui::PushID(static_cast<int>(r));
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const bool marked = outcome_ == r || std::find(selected.begin(), selected.end(), b.target_id) != selected.end();
      const bool clicked = ImGui::Selectable("##band", marked, ImGuiSelectableFlags_None, {std::max(avail - scroll_w, 1.0f), row_h});
      if (reveal && k == selected_index) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
      const bool hovered = ImGui::IsItemHovered();
      const float y0 = p.y + 0.12f * row_h;
      const float y1 = p.y + 0.88f * row_h;
      const float ym = 0.5f * (y0 + y1);
      const auto id = recorded_target(manifest, b.target_id);
      cdl->AddText(ImVec2(p.x + 2, p.y + 0.5f * (row_h - lh)),
                   marked ? ImGui::GetColorU32(ImGuiCol_TextLink) : im(dsp::body_text(theme)), id.c_str());
      if (b.excluded) {
        const std::string why = "Excluded";
        cdl->AddText(ImVec2(axis.x0, p.y + 0.5f * (row_h - lh)), muted, why.c_str());
      }
      if (b.coverage) {
        const ImVec2 a(axis.x(b.coverage->a), y0);
        const ImVec2 c(axis.x(b.coverage->b), y1);
        cdl->AddRectFilled(a, c, im(Color::GREY_60, 0.25));
        cdl->AddRect(a, c, dsp::series_color(Color::GREY_60, theme));
      }
      // Two lanes inside the coverage box: the primary track above the middle, other bound tracks below it, so an
      // other track that overlaps the primary in time stays visible.
      for (const TimeSpan& o : b.others) {
        cdl->AddRect(ImVec2(axis.x(o.a), p.y + 0.58f * row_h),
                     ImVec2(std::max(axis.x(o.b), axis.x(o.a) + 1.0f), p.y + 0.80f * row_h), dsp::series_color(Color::SKY_BLUE, theme));
      }
      if (b.primary) {
        cdl->AddRectFilled(ImVec2(axis.x(b.primary->a), p.y + 0.22f * row_h),
                           ImVec2(std::max(axis.x(b.primary->b), axis.x(b.primary->a) + 1.0f), p.y + 0.52f * row_h),
                           dsp::series_color(Color::SKY_BLUE, theme));
      }
      // Keep coincident symbols in time order inside the plot, including at the last tick.
      std::vector<std::pair<float, Mark>> marks;
      auto add_mark = [&](std::optional<Time> time, Mark kind) {
        if (time && *time >= 0) marks.emplace_back(axis.x(*time), kind);
      };
      const auto decided = cell_int(t->csv().at(r, "t_evt_us"));
      add_mark(cell_int(t->csv().at(r, "t_spawn_us")), Mark::Appeared);
      add_mark(decided, Mark::Decided);
      add_mark(b.del, Mark::Deleted);
      add_mark(b.censor, Mark::Censored);
      if (t->csv().at(r, "cause") == "F0") add_mark(decided, Mark::NeverConfirmed);
      add_mark(b.f1, Mark::Loss);
      const auto target_end = cell_int(t->csv().at(r, "t_end_us"));
      add_mark(target_end, Mark::Ended);
      std::stable_sort(marks.begin(), marks.end(), [](auto a, auto b) { return a.first < b.first; });
      const float spacing = 2 * radius + 2;
      float next = axis.x0 + radius;
      for (auto& [x, kind] : marks) {
        x = std::max(x, next);
        next = x + spacing;
      }
      float last_x = axis.x(axis.t_end);
      for (auto it = marks.rbegin(); it != marks.rend(); ++it) {
        const float x = it->second == Mark::Ended ? axis.x(*target_end) : std::min(it->first, last_x);
        marker(cdl, it->second, {x, ym});
        last_x = x - spacing;
      }
      // Draw the run boundary over the coverage bars, at the same coordinate as the last tick.
      run_boundary(cdl, axis.x(axis.t_end), p.y, row_h);
      if (hovered) {
        ImGui::BeginTooltip();
        ImGui::Text("Target %s", id.c_str());
        const auto& csv = t->csv();
        const auto state = variant_text(csv.at(r, "state"));
        const auto cause = cause_bar(csv.at(r, "state"), csv.at(r, "cause"));
        if (state.recognized)
          ImGui::Text("Outcome   %s%s%s", state.name, cause && *cause < 5 ? " · " : "",
                      cause && *cause < 5 ? outcome_labels[*cause] : "");
        if (b.coverage) ImGui::Text("In coverage   %s", time_range(b.coverage->a, b.coverage->b).c_str());
        if (auto at = cell_int(csv.at(r, "t_evt_us")); at && *at >= 0)
          ImGui::Text("Outcome decided at   %s", time_readout(*at).c_str());
        if (t->find("primary_track_id")) {
          const auto track = cell_int(csv.at(r, "primary_track_id"));
          ImGui::Text("%s   %s", ctx.str.tr("outcome.primary_track"), track && *track >= 0 ? std::to_string(*track).c_str() : "—");
          if (!track || *track < 0) tip(ctx.str.tr("outcome.no_primary_track"));
        }
        ImGui::EndTooltip();
      }
      if (clicked) copy_ = t->csv().row_text(r);
      if (clicked) choose_outcome(ctx, *t, r);
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  if (outcome_ && *outcome_ < t->rows()) {
    if (ui::link("Open in Target outcomes")) {
      if (ctx.navigation) ctx.navigation->remember_location();
      show_tab(ResultsTab::TARGETS);
    }
    draw_outcome(ctx);
  }
}

bool ResultsPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  switch (k) {
    case PanelShortcut::COPY: {
      if (analyst_copy_ && !ctx.vm.truth_shown) return false;
      if (!copy_) return false;
      ctx.actions.copy_text(*copy_);
      return true;
    }
    case PanelShortcut::FILTER:
      if (active_tab_ != ResultsTab::SUMMARY && active_tab_ != ResultsTab::TARGETS && active_tab_ != ResultsTab::BANDS)
        return false;
      focus_filter_ = true;
      return true;
    default: return false;
  }
}

std::unique_ptr<Panel> make_results_panel(RunFolderSource source) {
  return std::make_unique<ResultsPanel>(std::move(source));
}

}  // namespace sim::gui::results

namespace sim::gui::panels {

std::unique_ptr<Panel> make_results_panel() { return results::make_results_panel(results::view_model_run_folder()); }

}  // namespace sim::gui::panels
