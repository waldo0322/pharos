// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/app/map_legend.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/app/shell_ui.hpp"
#include "imgui.h"
#include "gui/app/shell_parts.hpp"
#include "gui/app/file_dialogs.hpp"
#include "core/utf8_path.hpp"
#ifdef PHAROS_SETUP_EDITORS
#include "gui/editor/editor_service.hpp"
#endif
#ifdef PHAROS_RECORDING_SERVICE
#include "gui/replay/replay_controls_ui.hpp"
#endif
#include "gui/panels/results/results_panel.hpp"
#include "gui/model/display_text.hpp"
#include "gui/display/cell_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/runctl/disclosure_button.hpp"
#include "gui/panels/runctl/run_control_model.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cstdio>
#include <cmath>

namespace sim::gui {
using I = ScreenId;
namespace {
bool is_map(I id) { return id == I::PPI || id == I::B_SCOPE || id == I::C_SCOPE; }

const char* projection_help(I id) {
  if (id == I::PPI) return "Plan-position indicator (km, °). The radar is at the origin, bearing sets direction, and the selected range measure sets distance.";
  if (id == I::B_SCOPE) return "Bearing–range display (°, km). Horizontal position gives bearing relative to the radar face and vertical position gives slant range.";
  return "Bearing–elevation display (°, °). Horizontal position gives bearing relative to the radar face and vertical position gives elevation.";
}

struct SelectionPane final : Panel {
  RunInspection state;
  std::int64_t started_at = -1;
  std::optional<std::size_t> jump_event;
  std::optional<std::string> partial_save_status;
  std::string staging_folder;
  std::string folder_feedback;
  int last_folder_frame = -2;
  std::optional<bool> copied_record;
  std::string copied_feedback;
#ifdef PHAROS_SETUP_EDITORS
  bool checked_start_warnings = false;
  std::uint64_t last_warning_sequence = 0;
  std::map<std::uint64_t, std::int64_t> start_warning_partners;

  void index_start_warnings(const ViewModel& vm, const editor::ValidationResult* validation) {
    if (checked_start_warnings || !vm.stores || !vm.run || !vm.rs || !validation || !validation->config) return;
    const auto& events = (*vm.stores)[Ring::EVENT];
    constexpr int time_col = display::column_index(Ring::EVENT, "t_us");
    if (!events.size() || last_warning_sequence == events.last_seq()) return;
    last_warning_sequence = events.last_seq();
    const auto last_time = events.row(events.size() - 1)[time_col];
    checked_start_warnings = !cell_empty(last_time) && cell_as_int(last_time) > 0;
    const auto& config = *validation->config;
    if (!validation->valid || config.config_hash != vm.run->config_hash || config.master_seed != vm.rs->master_seed ||
        config.run_index != vm.rs->run_index || events.missed() || events.dropped()) return;
    // The engine emits startup input warnings in validation order. Repeated subjects keep their own partner.
    constexpr int event_col = display::column_index(Ring::EVENT, "event");
    constexpr int code_col = display::column_index(Ring::EVENT, "code");
    constexpr int target_col = display::column_index(Ring::EVENT, "target_id");
    auto finding = validation->messages.begin();
    const auto end = validation->messages.end();
    const auto separation = [](const auto& entry) { return entry.severity == "W-MINSEP"; };
    std::map<std::uint64_t, std::int64_t> verified;
    for (std::size_t i = 0; i < events.size(); ++i) {
      const auto* row = events.row(i);
      if (!cell_empty(row[time_col]) && cell_as_int(row[time_col]) > 0) break;
      if (vm.stores->strings.text(row[event_col]) != "CFG_WARNING" || vm.stores->strings.text(row[code_col]) != "W-MINSEP") continue;
      finding = std::find_if(finding, end, separation);
      if (finding == end || cell_empty(row[target_col]) || cell_as_int(row[target_col]) != finding->target_id) return;
      constexpr std::string_view marker = "with target id ";
      const auto at = finding->text.rfind(marker);
      if (at != std::string::npos) {
        std::int64_t partner = -1;
        const auto* finish = finding->text.data() + finding->text.size();
        const auto parsed = std::from_chars(finding->text.data() + at + marker.size(), finish, partner);
        if (parsed.ec == std::errc{} && parsed.ptr == finish && partner >= 0 && partner != finding->target_id)
          verified.emplace(events.seq(i), partner);
      }
      ++finding;
    }
    if (std::none_of(finding, end, separation)) {
      start_warning_partners = std::move(verified);
      checked_start_warnings = true;
    }
  }
#endif
  int last_details_frame = -1;
  std::optional<std::int64_t> last_target;
#ifdef PHAROS_RECORDING_SERVICE
  const replay::ReplayIndex* outcome_source = nullptr;
  std::map<std::int64_t, std::pair<Time, std::string>> recorded_failures;
  void load_recorded_failures(const ViewModel& vm) {
    const auto* index = vm.replay ? vm.replay->index() : nullptr;
    if (index == outcome_source) return;
    outcome_source = index;
    recorded_failures.clear();
    if (!index) return;
    auto bytes = replay::read_whole_file(core::path_from_utf8(vm.run_folder) / "targets.csv");
    if (!bytes) return;
    const auto targets = results::CsvText::parse(std::move(*bytes));
    if (!targets) return;
    for (std::size_t row = 0; row < targets->rows(); ++row) {
      if (targets->at(row, "state") != "FAILED") continue;
      const auto id = results::cell_int(targets->at(row, "target_id"));
      const auto decided = results::cell_int(targets->at(row, "t_evt_us"));
      if (id && decided && *decided >= 0)
        recorded_failures.emplace(*id, std::pair{*decided, variant_cell(targets->at(row, "cause"))});
    }
  }
#endif
  std::uint64_t last_inspection_revision = 0;
  Restore bookmark() override { return remember(state); }
  void draw(PanelContext& ctx) override;
};

SelectionPane& inspection(std::map<std::string, std::unique_ptr<Panel>>& panels, const ViewModel& vm, const WorkspaceSource& owner) {
  const bool replay = vm.state == GuiState::REPLAY;
  const auto source = replay || !vm.rs ? vm.run_folder : std::string_view(vm.rs->run_rel_path);
  const auto address = replay || owner.kind == SourceKind::PairSide ? owner.folder : std::to_string(owner.serial);
  auto& entry = panels["Investigation/" + address + "/" + std::to_string(static_cast<int>(owner.side))];
  if (!entry) entry = std::make_unique<SelectionPane>();
  auto& pane = static_cast<SelectionPane&>(*entry);
  std::string recording;
#ifdef PHAROS_RECORDING_SERVICE
  if (const auto* index = replay && vm.replay ? vm.replay->index() : nullptr)
    recording = RunInspection::recording_id(index->folder());
#endif
  // A new run can have replaced the recording in the same folder.
  if (pane.state.outdated(source, recording, vm.gui_epoch, !replay) || vm.state == GuiState::STARTING) {
    pane.state = {};
#ifdef PHAROS_SETUP_EDITORS
    pane.checked_start_warnings = false;
    pane.last_warning_sequence = 0;
    pane.start_warning_partners.clear();
#endif
    pane.partial_save_status.reset();
    pane.staging_folder.clear();
    pane.folder_feedback.clear();
    pane.last_target.reset();
#ifdef PHAROS_RECORDING_SERVICE
    pane.outcome_source = nullptr;
    pane.recorded_failures.clear();
#endif
    pane.last_inspection_revision = 0;
    pane.state.source = source;
    pane.state.epoch = vm.gui_epoch;
  }
  if (!recording.empty()) pane.state.recording = recording;
  if (!vm.truth_shown) pane.state.restrict_viewpoint();
  return pane;
}
void SelectionPane::draw(PanelContext& ctx) {
  const int frame = ImGui::GetFrameCount();
  if (last_details_frame != frame - 1 || ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
      ImGui::IsKeyPressed(ImGuiKey_Tab) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    copied_record.reset();
  last_details_frame = frame;
  std::optional<InspectedRecord> jumped;
  auto record = [&](const InspectedRecord& r, bool pinned) {
    ImGui::PushID(pinned ? "pinned" : "selected");

    const bool event = r.title == "Event details";
    std::string subject, related;
    std::string decision_time_suffix;
    if (r.interval) subject = interval_heading(r.interval->first, r.interval->second);
    else if (event) subject = r.outcome;
    else if (r.title == "Detection details") subject = r.outcome;
    else if (r.title == "Look details") {
      const auto job = std::find_if(r.fields.begin(), r.fields.end(), [](const auto& field) { return field.name == "job_id"; });
      subject = job == r.fields.end() || job->value.empty() || job->value == "Unavailable" ? "Look" : "Look " + job->value;
    } else if (r.job) {
      subject = "Job " + std::to_string(*r.job);
      const auto kind = std::find_if(r.fields.begin(), r.fields.end(), [](const auto& f) { return f.name == "task_kind"; });
      if (kind != r.fields.end()) related = inspected_value(kind->name, kind->value, kind->unit) + " job";
    }
    else if (r.track) {
      subject = "Track " + std::to_string(r.track);
      const auto status = std::find_if(r.fields.begin(), r.fields.end(), [](const auto& field) { return field.name == "Status"; });
      if (status != r.fields.end()) related = status->value;
    }
    else if (r.aircraft) {
      subject = "Target " + target_label(ctx.vm.truth_shown ? ctx.vm.rs : nullptr, *r.aircraft);
      const auto outcome = std::find_if(r.fields.begin(), r.fields.end(), [](const auto& field) { return field.name == "Outcome"; });
      if (outcome != r.fields.end() && outcome->value != "Unavailable" && outcome->value != "—") related = outcome->value == "Not decided yet" ? "outcome not decided yet" : outcome->value;
      const auto decided = std::find_if(r.fields.begin(), r.fields.end(), [](const auto& field) { return field.name == "Outcome decided at"; });
      if (decided != r.fields.end()) {
        if (decided->exact == std::to_string(r.inspected)) decision_time_suffix = " · outcome decided at " + decided->value;
        else related += " · Outcome decided at " + decided->value;
      }
    }
    else subject = r.title;
    if (r.track && r.title != "Track details") related += (related.empty() ? "" : " · ") + std::string("Track ") + std::to_string(r.track);
    if (r.title == "Job details" && !r.outcome.empty()) related += (related.empty() ? "" : " · ") + r.outcome;
    if (r.aircraft && (r.track || event)) {
      const std::string target = "Target " + target_label(ctx.vm.truth_shown ? ctx.vm.rs : nullptr, *r.aircraft);
      const auto name = target_label(ctx.vm.truth_shown ? ctx.vm.rs : nullptr, *r.aircraft);
      if (!subject.ends_with(target) && subject.find(target + " ") == std::string::npos &&
          !(event && subject.find(name) != std::string::npos))
        related += (related.empty() ? "" : " · ") + (event ? name : target);
    }
    const auto field_us = [&](std::string_view name) -> std::optional<Time> {
      const auto field = std::find_if(r.fields.begin(), r.fields.end(), [&](const auto& f) { return f.name == name; });
      if (field == r.fields.end()) return std::nullopt;
      Time us{};
      const auto end = field->value.data() + field->value.size();
      const auto parsed = std::from_chars(field->value.data(), end, us);
      return parsed.ec == std::errc{} && parsed.ptr == end ? std::optional<Time>{us} : std::nullopt;
    };
    // A release later than the inspected time but within the same printed millisecond: both to the microsecond.
    bool fine_release = false;
    if (r.job && r.outcome == "Not released yet")
      if (const auto release = field_us("release_us")) fine_release = time_readout(*release) == time_readout(r.inspected);
    std::string stamp, time_label = "inspected at";
    if (!ctx.final_timeline && decision_time_suffix.empty())
      stamp = fine_release ? txt_s(r.inspected) + " s" : time_readout(r.inspected);
    if (ctx.final_timeline && !r.interval) {
      // The run ended before the release of this job: the time is the one planned for it.
      const char* release = r.outcome == "Not released yet" ? "release at" : "released at";
      for (const auto& [key, label] : {std::pair{"end_us","finished at"}, {"t_term_us","ended at"},
           {"t_evt_us","at"}, {"t_us","at"}, {"start_us","started at"}, {"release_us",release}}) {
        const auto field = std::find_if(r.fields.begin(), r.fields.end(), [&](const auto& f) { return f.name == key; });
        if (field == r.fields.end()) continue;
        const auto& raw = field->exact ? *field->exact : field->value;
        Time us{};
        const auto end = raw.data() + raw.size();
        const auto parsed = std::from_chars(raw.data(), end, us);
        if (parsed.ec == std::errc{} && parsed.ptr == end && us >= 0) {
          stamp = time_readout(us); time_label = label; break;
        }
      }
      if (event && stamp.empty() && r.inspected >= 0) { stamp = time_readout(r.inspected); time_label = "at"; }
    }
    const auto width = [](const std::string& text) { return ImGui::CalcTextSize(text.c_str()).x; };
    const auto fit = [&](const std::string& text, float room) {
      if (text.empty() || width(text) <= room) return text;
      const char* end = text.c_str();
      ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), std::max(0.f, room - width("…")),
                                      0.f, text.c_str(), nullptr, &end);
      return std::string(text.c_str(), end) + "…";
    };
    const float room = ImGui::GetContentRegionAvail().x - width(decision_time_suffix) -
                       (stamp.empty() ? 0.f : width(" · " + time_label + " " + stamp)) -
                       (pinned ? width("Pinned ") : 0.f);
    const float gap = related.empty() ? 0.f : width(" · ");
    const bool wrap_at_time = r.title == "Target details" || r.title == "Job details";
    const bool wrap_heading = (ctx.scale > 1.f || wrap_at_time || (event && subject.starts_with(ctx.str.tr("finding.separation_event")))) &&
                              width(subject) + gap + width(related) > room;
    const auto short_related = wrap_heading ? related : fit(related, room - gap - width(subject));
    const auto short_subject = wrap_heading ? subject : fit(subject, room - gap - width(short_related));
    if (wrap_heading && wrap_at_time && !stamp.empty()) {
      ui::detail_heading(pinned ? "Pinned" : "", subject, related);
      ImGui::TextUnformatted((time_label + " " + stamp).c_str());
    } else {
      ui::detail_heading(pinned ? "Pinned" : "", short_subject, short_related + decision_time_suffix, stamp, time_label);
    }
    if (short_subject != subject || short_related != related)
      ImGui::SetItemTooltip("%s%s%s%s", subject.c_str(), related.empty() ? "" : " · ", (related + decision_time_suffix).c_str(),
                           (stamp.empty() ? std::string{} : " · " + time_label + " " + stamp).c_str());
    else if (!event && !r.outcome.empty()) ui::hover_reason(r.outcome.c_str());
    else ImGui::SetItemTooltip("Simulation time of the selected record.");
    ui::detail_actions();
    auto history = [&](bool aircraft, bool in_menu = false) {
      const char* name = aircraft ? "Target history" : "Track history";
      if (in_menu ? ImGui::MenuItem(name) : ui::link(name)) {
        if (ctx.navigation) ctx.navigation->remember_location();
        Selection history_subject;
        if (aircraft) history_subject.targets.push_back(*r.aircraft);
        else history_subject.tracks.push_back(r.track);
        state.history_selection = std::move(history_subject);
      }
      ImGui::SetItemTooltip("Show the recorded looks and history plots in this pane.");
    };
    if (r.track) history(false);
    else if (r.aircraft && ctx.vm.truth_shown) history(true);
    if (pinned || !state.pinned) {
      const char* label = pinned ? "Unpin record" : "Pin record";
      if (r.track || r.aircraft) ui::same_line_if_fits(label);
      if (ui::ordinary_action(label)) {
        if (pinned) {
          state.pinned.reset();
          if (state.copied_from_pin) state.detail_copy.reset();
          ImGui::PopID();
          return;
        }
        state.pinned = r;
        state.pinned_is_current = true;
        if (state.detail_copy) state.copied_from_pin = true;
      }
      ImGui::SetItemTooltip("%s", pinned ? "Release this pinned record." : "Keep this record in the details pane while inspecting another selection.");
    }
    const bool can_copy = state.detail_copy && state.copied_from_pin == pinned;
    const bool can_clear = state.selected && (!pinned || state.pinned_is_current);
    const bool finished = ctx.final_timeline || ctx.vm.state == GuiState::FINISHED || ctx.vm.state == GuiState::ABORTED;
    const bool inspecting_earlier = r.inspected < ctx.vm.t_disp_us ||
        (r.interval && r.interval->first < ctx.vm.t_disp_us);
    const bool can_return = inspecting_earlier && (finished || (event && ctx.vm.source == ViewSource::LIVE));
    const bool nearby = !pinned && state.nearby && state.nearby->job;
    const bool replay_jump = ctx.vm.replay && (r.title == "Track details" || (r.title == "Target details" && ctx.vm.truth_shown));
    bool clear = false, return_live = false, inspect_nearby = false;
    if (can_clear) {
      ui::same_line_if_fits("Clear selection");
      clear = ui::ordinary_action("Clear selection");
      ui::hover_reason("Clear active marks and keep any pinned record.");
    }
    ui::same_line_if_fits("More actions");
    if (disclosure_button("More actions###record_menu")) ImGui::OpenPopup("##record_actions");
    if (ImGui::IsPopupOpen("##record_actions"))
      ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y}, ImGuiCond_Appearing);
    if (ImGui::BeginPopup("##record_actions")) {
      if (r.track && r.aircraft && ctx.vm.truth_shown) history(true, true);
      auto action = [&](const char* name, bool enabled, const char* help) {
        ImGui::BeginDisabled(!enabled);
        const bool clicked = ImGui::MenuItem(name);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", help);
        return clicked;
      };
#ifdef PHAROS_RECORDING_SERVICE
      if (replay_jump) {
        Selection history_subject;
        if (r.title == "Track details" && r.track) history_subject.tracks.push_back(r.track);
        if (r.title == "Target details" && r.aircraft && ctx.vm.truth_shown) history_subject.targets.push_back(*r.aircraft);
        auto& recording = *ctx.vm.replay;
        if (replay::draw_replay_subject_jump(recording, ctx.str, history_subject, ctx.vm.wall_us)) {
          const auto after = recording.clock().t_disp(ctx.vm.wall_us);
          jump_event = recording.event_cursor();
          jumped.emplace();
          ImGui::CloseCurrentPopup();
          jumped->title = r.title;
          jumped->track = r.track;
          jumped->aircraft = r.aircraft;
          jumped->analyst = !history_subject.targets.empty();
          jumped->inspected = after;
          jumped->outcome = history_subject.targets.empty() ? "Recorded track creation" : "Recorded target appearance";
        }
      }
#endif
      if (action("Copy exact value", can_copy, can_copy ? "Copy the selected field at its recorded precision." : "Select a value row first.")) {
        ctx.actions.copy_text(*state.detail_copy);
        copied_record = pinned;
        for (const auto& field : r.fields) {
          if (state.selected_field != field.name && state.selected_field != field.recorded_key) continue;
          const auto label = record_label(field.name, ctx.vm.rs, r.title == "Look details" || r.title == "Detection details",
                                          r.record_row && r.record_row->first == Ring::EVAL).label;
          copied_feedback = copy_confirmation(label, *state.detail_copy,
              field.copy_unit.empty() ? field.unit : field.copy_unit);
          break;
        }
      }
      if (can_return) return_live = action(finished ? "Back to end of run" : "Return to live time", true, finished ? "Show the final state of this run again." : "Follow new events from the current run.");
      if (r.interval && action("Zoom to jobs in this interval", true, "Show the selected interval on the Beam timeline.")) {
        state.zoom_slot = r.slot;
        state.zoom_interval = r.interval;
      }
      if (nearby) inspect_nearby = action("Inspect nearby job", true, "Show the job nearest to the selected time.");
      ImGui::EndPopup();
    }
    if (clear || return_live) {
      if (return_live) ++state.follow_request;
      state.clear_selection();
      ctx.actions.set_selection({}, {});
      ImGui::PopID();
      return;
    }
    if (inspect_nearby) {
      auto selected = std::move(*state.nearby);
      ctx.actions.set_selection(selected.track ? std::vector<TrackId>{selected.track} : std::vector<TrackId>{}, {});
      state.select(std::move(selected));
      ImGui::PopID();
      return;
    }
    if (copied_record == pinned && can_copy) {
      ui::same_line_if_fits(copied_feedback.c_str());
      ImGui::TextWrapped("%s", copied_feedback.c_str());
    }
    const bool split_records = state.selected && state.pinned && !state.pinned_is_current;
    const float available_height = ImGui::GetContentRegionAvail().y * (split_records && !pinned ? .4f : 1.f);
    const float row_height = ui::row_height();
    const float height = std::max(1.f, std::floor(available_height / row_height) * row_height);
    if (ui::begin_detail_values(height)) {
      if (ctx.vm.stores) if (auto cutoff = r.retained_from(*ctx.vm.stores))
        ImGui::TextWrapped("History retained from %s", time_readout(*cutoff).c_str());
      const bool track_details = r.title == "Track details";
      const bool dwell = r.title == "Look details" || r.title == "Detection details";
      const bool evaluator = r.record_row && r.record_row->first == Ring::EVAL;
      constexpr std::array groups{"Track", "Last job", "Measurement", "Estimate", "Covariance (6×6)"};
      auto group_for = [&](const InspectionField& f) {
        if (static_cast<std::size_t>(&f - r.fields.data()) < r.observation_fields_begin) return 0;
        const auto& key = f.name;
        if (key.starts_with("cov_")) return 4;
        if (key.starts_with("x_") || key.starts_with("v_") || key.starts_with("mu_") || key.starts_with("est_") || key.starts_with("t_upd")) return 3;
        if (key.ends_with("_us") || key == "job_id" || key == "job_state" || key == "task_kind" || key == "k" || key == "clamped") return 1;
        return 2;
      };
      for (int group = 0; group < (track_details ? static_cast<int>(groups.size()) : 1); ++group) {
        if (track_details) {
          if (std::none_of(r.fields.begin(), r.fields.end(), [&](const auto& f) { return group_for(f) == group; })) continue;
          if (group && !ui::disclosure(groups[group])) continue;
        }
        ImGui::PushID(group);
        const auto visible = [&](const auto& field) {
            if (field.exact_only || (field.analyst && !ctx.vm.truth_shown)) return false;
            if (r.job && (field.name == "job_id" || (!r.track && field.name == "track_id"))) return false;
            if (track_details && group_for(field) != group) return false;
            const bool waveform_id = field.name == "waveform" || field.name == "next_waveform" ||
                (field.name.size() == 3 && field.name.starts_with("wf"));
            if (waveform_id && !(r.title == "Job details" && field.name == "wf0") && !field.value.empty() && field.value != "Unavailable" && field.value != "—") return false;
            return true;
        };
        float label_width = 0.f;
        for (const auto& field : r.fields) if (visible(field)) {
          const auto label = record_label(field.name, ctx.vm.rs, dwell, evaluator).label;
          label_width = std::max(label_width, ImGui::CalcTextSize(label.data(), label.data() + label.size()).x);
        }
        const float table_width = ImGui::GetContentRegionAvail().x;
        if (ImGui::BeginTable("fields", 2, ImGuiTableFlags_RowBg)) {
          ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthFixed, std::min(table_width * .65f, label_width + 16.f * ctx.scale));
          ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
          for (const auto& field : r.fields) {
            if (!visible(field)) continue;
            ImGui::TableNextColumn();
            const auto label = record_label(field.name, ctx.vm.rs, dwell, evaluator);
            ImGui::TextWrapped("%.*s", static_cast<int>(label.label.size()), label.label.data());
            if (!label.description.empty()) ImGui::SetItemTooltip("%.*s", static_cast<int>(label.description.size()), label.description.data());
            if (field.name == "Outcome" && field.value == "Not decided yet")
              ImGui::SetItemTooltip("The target is still under evaluation. No final outcome has been recorded.");
            if (field.name == "Associated tracks")
              ImGui::SetItemTooltip("%s", field.value == "None" ? "No track was linked to this target at the inspected time." :
                    "Tracks linked to this target at the inspected time.");
            if (field.name == "Target" && field.value == "Unavailable")
              ImGui::SetItemTooltip("This event does not record the target.");
            if (field.name == "GUI-estimated position (km)")
              ImGui::SetItemTooltip("East, north and up from the radar, estimated at the inspected time.");
            ImGui::TableNextColumn();
            const bool available = !field.value.empty() && field.value != "Unavailable" && field.value != "—" && field.value != "-";
            auto value = inspected_value(field.name, field.value, field.unit);
            if (!available && value == "Unavailable" && field.missing_hint.empty()) value = "—";
            if (r.title == "Job details" && field.name == "wf0" && available)
              value = "Waveform " + field.value;
            if (fine_release && (field.name == "release_us" || field.name == "release_req_us"))
              if (const auto us = field_us(field.name)) value = txt_s(*us) + " s";
            if (field.name == "idx" && available) {
              const auto total = std::find_if(r.fields.begin(), r.fields.end(), [](const auto& other) { return other.name == "k"; });
              if (total != r.fields.end() && !total->value.empty()) value += " of " + total->value;
            }
            if (r.job && !available && (r.outcome == "Waiting" || r.outcome == "Not released yet" || r.outcome == "Running")) {
              if (field.name == "start_us") value = r.outcome == "Running" ? "Pending" : "Not started yet";
              else if (field.name == "wf0" || field.name == "end_us" || field.name == "planned_end_us" || field.name == "lateness_us") value = "Pending";
              else if (field.name == "end_cause") value = "—";
            }
            ImGui::PushID(field.name.c_str());
            const bool cut = ImGui::CalcTextSize(value.c_str()).x > ImGui::GetContentRegionAvail().x;
            const bool active = can_copy && state.selected_field == field.name;
            ImGui::BeginDisabled(!available);
            if (ImGui::Selectable(value.c_str(), active)) {
              state.detail_copy = exact_value(field.exact.value_or(field.value));
              state.selected_field = field.name;
              state.copied_from_pin = pinned;
              state.copy_analyst = r.analyst || field.analyst;
            }
            ImGui::EndDisabled();
            if (!available && !field.missing_hint.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
              ImGui::SetTooltip("%s", field.missing_hint.c_str());
            else if (!available && field.name == "Associated tracks" && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
              if (ctx.vm.rs && (ctx.vm.rs->log_level == "L0" || ctx.vm.rs->log_level == "L1"))
                ImGui::SetTooltip("Not recorded at Recording level %s.", ctx.vm.rs->log_level.c_str());
              else ImGui::SetTooltip("No association evidence is available at this inspection time.");
            } else if (!available && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
              ImGui::SetTooltip("%s", value == "—" ? "This record has no value for this field." : "The job has not reached this point.");
            else if (cut) ImGui::SetItemTooltip("%s", (value + (field.explanation.empty() ? "" : "\n" + field.explanation)).c_str());
            else if (!field.explanation.empty()) ImGui::SetItemTooltip("%s", field.explanation.c_str());
            ImGui::PopID();
          }
          ImGui::EndTable();
        }
        ImGui::PopID();
      }
      if (!event && !r.job && !r.outcome.empty() && r.outcome != subject && r.title != "Look details" && r.title != "Target details")
        ImGui::TextWrapped("%s", r.outcome.c_str());
      if (!r.note.empty()) ImGui::TextWrapped("%s", r.note.c_str());
      if (ui::exact_values() && ImGui::BeginTable("##exact_record", 2, ImGuiTableFlags_RowBg)) {
        if (!ctx.final_timeline) ui::detail_identity("Inspection time", exact_time(r.inspected));
        if (r.interval) ui::detail_identity("Interval", exact_time(r.interval->first) + "–" + exact_time(r.interval->second));
        if (r.job) ui::detail_identity("Job ID", std::to_string(*r.job));
        if (r.track) ui::detail_identity("Track ID", std::to_string(r.track));
        if (ctx.vm.truth_shown && r.aircraft) ui::detail_identity("Target ID", std::to_string(*r.aircraft));
        for (const auto& field : r.fields) {
          if (field.analyst && !ctx.vm.truth_shown) continue;
          const auto& raw = field.exact ? *field.exact : field.value;
          const auto& key = field.recorded_key.empty() ? field.name : field.recorded_key;
          ImGui::PushID(key.c_str());
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(key.c_str());
          ImGui::TableNextColumn();
          const bool recorded = !raw.empty() && raw != "Unavailable" && raw != "Not started yet" &&
                                raw != "Pending" && raw != "—" && raw != "-";
          if (!recorded) ImGui::TextDisabled("%s", raw.empty() ? "—" : raw.c_str());
          else if (ImGui::Selectable((raw + "###exact").c_str(), can_copy && state.selected_field == key)) {
            state.detail_copy = raw;
            state.selected_field = key;
            state.copied_from_pin = pinned;
            state.copy_analyst = r.analyst || field.analyst;
          }
          ImGui::PopID();
        }
        ImGui::EndTable();
      }
    }
    ImGui::EndChild();
    ImGui::PopID();
  };
  if (state.history_selection) {
    if (ui::link(state.history_selection->targets.empty() ? "Back to track details" : "Back to target details")) state.history_selection.reset();
    ImGui::SetItemTooltip("Return to the selected record and its measured fields.");
    return;
  }
  const bool single_target = ctx.vm.truth_shown && ctx.vm.selection && ctx.vm.selection->tracks.empty() &&
                             ctx.vm.selection->targets.size() == 1;
  const std::optional<std::int64_t> target_id = single_target ? std::optional(ctx.vm.selection->targets.front()) : std::nullopt;
  // A cursor jump or navigation command can change the subject without selecting a new observation record.
  const bool target_changed = target_id != last_target && state.selection_revision == last_inspection_revision;
  last_target = target_id;
  last_inspection_revision = state.selection_revision;
  if (target_id && ((!state.selected && !state.pinned) ||
      (state.selected && state.selected->title == "Track details") ||
      (state.selected && (target_changed || state.selected->title == "Target details") && state.selected->aircraft != target_id))) {
    InspectedRecord target;
    target.title = "Target details";
    target.aircraft = ctx.vm.selection->targets.front();
    target.analyst = true;
    target.inspected = ctx.vm.t_disp_us;
    state.select(std::move(target));
  }
  if (state.selected && ctx.vm.truth_shown && state.selected->title == "Target details" &&
      state.selected->aircraft && ctx.vm.rs) {
    auto& target = *state.selected;
    const auto found = std::find_if(ctx.vm.rs->targets.begin(), ctx.vm.rs->targets.end(),
        [&](const auto& candidate) { return candidate.target_id == *target.aircraft; });
    if (found != ctx.vm.rs->targets.end() &&
        std::none_of(target.fields.begin(), target.fields.end(), [](const auto& field) { return field.name == "Appeared at"; })) {
      std::vector<InspectionField> fields;
      fields.push_back({"Class", variant_cell(found->cls), {}, found->cls, true});
      const bool appeared = found->t_spawn_us <= target.inspected;
      fields.push_back({"Appeared at", appeared ? time_readout(found->t_spawn_us) : "Pending", {},
                        appeared ? std::optional(std::to_string(found->t_spawn_us)) : std::nullopt, true, false, {}, "µs"});
      // Bindings are available at the displayed instant. A target can have several associated tracks.
      std::string tracks;
      if (target.inspected == ctx.vm.t_disp_us) for (const auto& binding : ctx.vm.eval_tracks) {
        if (binding.target_id != *target.aircraft) continue;
        if (!tracks.empty()) tracks += ", ";
        tracks += std::to_string(binding.id);
      }
      const bool at_display_time = target.inspected == ctx.vm.t_disp_us;
      const bool has_associations = ctx.vm.source == ViewSource::LIVE ||
          (ctx.vm.rs && (ctx.vm.rs->log_level == "L2" || ctx.vm.rs->log_level == "L3"));
      const auto association_missing = missing_readout("Associations are known only at the displayed time.",
          !has_associations && ctx.vm.rs ? ctx.vm.rs->log_level : "");
      fields.push_back({"Associated tracks", !tracks.empty() ? tracks :
          at_display_time && has_associations ? "None" : association_missing.value, {}, std::nullopt, true,
          false, {}, {}, association_missing.hint});
      std::string outcome = appeared ? "Unavailable" : "Pending";
      constexpr int target_column = display::column_index(Ring::TRUTH, "target_id");
      if (target.inspected == ctx.vm.t_disp_us) for (const auto& truth : ctx.vm.truth) {
        if (cell_empty(truth.cells[target_column]) || cell_as_int(truth.cells[target_column]) != *target.aircraft) continue;
        switch (truth.state) {
          case TargetEvalState::PRE: outcome = "Pending"; break;
          case TargetEvalState::OPEN: outcome = "Not decided yet"; break;
          case TargetEvalState::HELD: outcome = "Held"; break;
          case TargetEvalState::FAILED: outcome = "Failed"; break;
          case TargetEvalState::CENSORED: outcome = "Ended without scored failure"; break;
          case TargetEvalState::EXCLUDED: outcome = "Excluded"; break;
        }
        break;
      }
      std::optional<Time> outcome_decided;
#ifdef PHAROS_RECORDING_SERVICE
      load_recorded_failures(ctx.vm);
      const auto failure = recorded_failures.find(*target.aircraft);
      if (failure != recorded_failures.end() && failure->second.first <= target.inspected) {
        const auto& [decided, cause] = failure->second;
        outcome = "Failed: " + cause;
        outcome_decided = decided;
      }
#endif
      if (outcome == "Unavailable") {
        const auto missing = missing_readout("No evaluation state is available at this inspection time.");
        fields.push_back({"Outcome", missing.value, {}, std::nullopt, true, false, {}, {}, missing.hint});
      } else fields.push_back({"Outcome", outcome, {}, std::nullopt, true});
      if (outcome_decided)
        fields.push_back({"Outcome decided at", time_readout(*outcome_decided), {}, std::to_string(*outcome_decided), true, false, "t_evt_us", "µs"});
      // Use the latest recorded error for this target at or before the inspection instant.
      std::string error_value = "Unavailable";
      std::optional<std::string> exact_error;
      if (ctx.vm.stores) {
        const auto& looks = (*ctx.vm.stores)[Ring::LOOK];
        constexpr int bound = display::column_index(Ring::LOOK, "truth_target_id");
        constexpr int error = display::column_index(Ring::LOOK, "est_err_pos_m");
        const int clock = kRingTimeColumn[ring_index(Ring::LOOK)];
        for (std::size_t i = looks.size(); i > 0; --i) {
          const auto* row = looks.row(i - 1);
          if (cell_empty(row[clock]) || cell_as_int(row[clock]) > target.inspected || cell_empty(row[bound]) ||
              cell_as_int(row[bound]) != *target.aircraft || cell_empty(row[error])) continue;
          exact_error = display::cell_exact_text(row[error], 'F', ctx.vm.stores->strings).text;
          error_value = decimal_text(cell_as_float(row[error]), 3) + " m";
          break;
        }
      }
      const auto error_missing = missing_readout(at_display_time && has_associations && tracks.empty() ?
          "No track followed this target, so no position error was measured." :
          "No position error was measured for this target at or before the selected time.",
          !has_associations && ctx.vm.rs ? ctx.vm.rs->log_level : "");
      fields.push_back({"Last measured position error", exact_error ? error_value : error_missing.value, {},
                        exact_error, true, false, {}, "m", exact_error ? "" : error_missing.hint});
      auto insert = target.fields.begin();
      if (insert != target.fields.end() && insert->name == "GUI-estimated position (km)") ++insert;
      target.fields.insert(insert, fields.begin(), fields.end());
    }
  }
  if (state.selected && !(state.pinned && state.pinned_is_current)) record(*state.selected, false);
  if (state.pinned) record(*state.pinned, true);
  if (jumped) {
    state.select(std::move(*jumped));
    const auto& subject = *state.selected;
    ctx.actions.set_selection(subject.track ? std::vector<TrackId>{subject.track} : std::vector<TrackId>{},
        subject.aircraft && ctx.vm.truth_shown ? std::vector<std::int64_t>{*subject.aircraft} : std::vector<std::int64_t>{});
  }
  if (!state.selected && !state.pinned && ctx.vm.selection &&
      (!ctx.vm.selection->tracks.empty() || !ctx.vm.selection->targets.empty())) {
#ifdef PHAROS_RECORDING_SERVICE
    if (ctx.vm.replay)
      replay::draw_replay_subject_jump(*ctx.vm.replay, ctx.str, *ctx.vm.selection, ctx.vm.wall_us);
#endif
    if (ui::link(ctx.vm.selection->tracks.empty() ? "Target history" : "Track history"))
      state.history_selection = *ctx.vm.selection;
    ui::same_line_if_fits("Clear selection");
    if (ui::ordinary_action("Clear selection")) {
      state.clear_selection();
      ctx.actions.set_selection({}, {});
    }
  }
}
}  // namespace

void ShellUi::step_menu() {
  const auto vm = panel_view();
  if (core_.state() == GuiState::STARTING || core_.state() == GuiState::FINALIZING) return;
  const bool ready = runctl::step_ready(vm);
  const auto& sel = core_.display().selection.tracks;
  const bool one = runctl::step_track_available(vm);
  const auto& s = core_.strings();
  for (const auto& [key, filter] : {std::pair{"runctl.button.step_look", StepFilter::ANY},
                                    {"runctl.button.step_track_look", StepFilter::TRACK},
                                    {"runctl.button.step_selected_track", StepFilter::TRACK_ID}}) {
    const bool specific = filter == StepFilter::TRACK_ID;
    const std::string name = specific && one ? s.fmt("runctl.button.step_track_id", {{"id", std::to_string(sel.front())}}) : s.tr(key);
    if (ImGui::MenuItem(name.c_str(), specific ? "Ctrl+Shift+." : filter == StepFilter::TRACK ? "Ctrl+." : ".", false, ready && (!specific || one))) {
      invoke(specific ? FrameCommand::StepSelectedTrack :
             filter == StepFilter::TRACK ? FrameCommand::StepTracking : FrameCommand::StepObservation);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", !ready ? "Pause and wait for the engine." : specific && !one ? "Select one current track." :
          s.tr(std::string(key) + "_tip"));
  }
  if (ImGui::MenuItem(s.tr("runctl.button.step_event"), "Shift+.", false, ready)) invoke(FrameCommand::StepEvent);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", ready ? s.tr("runctl.button.step_event_tip") : "Pause and wait for the engine.");
}
void ShellUi::show_run_view(int slot, I id) {
  if (is_map(id)) slot = 1;
  else if (id == I::GANTT) slot = 0;
  else if (id == I::TRACKS || id == I::EVENTS || id == I::RESOURCES) slot = 2;
  else if (id == I::TARGET_DETAIL) slot = 3;
  else return;
  layout().views[slot] = id;
  layout().visible |= 1u << slot;
  if (!run_slot_visible(slot)) layout().expanded = run_regions_tight() ? (slot == 3 ? 2 : slot) : -1;
  focus_slot_ = slot;
  layout_changed();
}
void ShellUi::open_selection_history() {
  auto& details = inspection(panels_, panel_view(), source());
  details.state.history_selection = core_.display().selection;
  show_run_view(3, I::TARGET_DETAIL);
}

void ShellUi::run_view_menu(int slot) {
  // A retained report embeds these two observation surfaces in its own layout.
  const auto id = workspace() == Workspace::Results ? (slot == 0 ? I::GANTT : I::TARGET_DETAIL) : layout().views[slot];
  const auto& str = core_.strings();
  auto& details = inspection(panels_, panel_view(), source());
  auto& state = details.state;
  if (auto* view = dynamic_cast<RunObservation*>(&panel_adapter(slot, id))) {
    view->investigation = &state;
    view->run_slot = slot;
    if (id == I::EVENTS) {
#ifdef PHAROS_SETUP_EDITORS
      const auto vm = panel_view();
      if (vm.source == ViewSource::LIVE)
        if (const auto* editor = core_.editor_screens().editor) details.index_start_warnings(vm, editor->displayed_validation());
#endif
      view->separation_partner = [&details](const ViewModel& vm, std::size_t row) -> std::optional<std::int64_t> {
#ifdef PHAROS_RECORDING_SERVICE
        if (vm.source == ViewSource::REPLAY && vm.replay && vm.replay->index()) return vm.replay->index()->separation_partner(row);
#endif
#ifdef PHAROS_SETUP_EDITORS
        if (vm.source == ViewSource::LIVE && vm.stores) {
          const auto& events = (*vm.stores)[Ring::EVENT];
          if (row < events.size()) {
            const auto it = details.start_warning_partners.find(events.seq(row));
            if (it != details.start_warning_partners.end()) return it->second;
          }
        }
#endif
        return {};
      };
    }
    if (id == I::TRACKS) {
      view->open_recorded_tracks = {};
      const auto vm = panel_view();
      std::error_code error;
      const auto* outcome = core_.session().outcome();
      const bool unsaved = !vm.replay && outcome && outcome->result.status == RunStatus::ABORT_IO;
      if (!unsaved && !vm.run_folder.empty() && eligibility(Workspace::Results).enabled &&
          std::filesystem::is_regular_file(core::path_from_utf8(vm.run_folder) / "tracks.csv", error)) {
        view->open_recorded_tracks = [this] {
          browse(Workspace::Results);
          if (auto* report = dynamic_cast<results::ResultsPanel*>(&panel_adapter(0, I::RESULTS)))
            report->show_tab(results::ResultsTab::TRACKS);
        };
      }
    }
  }
#ifdef PHAROS_RECORDING_SERVICE
  if (slot == 0) {
    const auto vm = panel_view();
    if (vm.replay) replay::draw_replay_scrubber(*vm.replay, str, vm.wall_us);
  }
#endif
  if (slot == 2 || slot == 1) {
    const bool map = slot == 1;
    const std::array tabs = map ? std::array{I::PPI, I::B_SCOPE, I::C_SCOPE} : std::array{I::TRACKS, I::EVENTS, I::RESOURCES};
    float required = -ImGui::GetStyle().ItemSpacing.x;
    for (const auto tab : tabs)
      required += ImGui::CalcTextSize(str.tr(screen_info(tab).title_key)).x + 2 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x;
    const bool compact_tabs = required > ImGui::GetContentRegionAvail().x;
    if (compact_tabs) ImGui::SetNextItemWidth(-FLT_MIN);
    const bool opened = compact_tabs && ui::value_combo("##run_views", str.tr(screen_info(id).title_key));
    if (!compact_tabs || opened) for (const auto tab : tabs) {
      const char* name = str.tr(screen_info(tab).title_key);
      if ((compact_tabs ? ImGui::Selectable(name, id == tab) : ui::tab(name, id == tab, tab == tabs.front())) && tab != id) {
        remember_location();
        show_run_view(slot, tab);
      }
      ImGui::SetItemTooltip("%s", map ? projection_help(tab) : tab == I::TRACKS ? "Inspect the current and ended tracks." :
          tab == I::EVENTS ? "Inspect recorded simulation events." : "Inspect beam time, scheduling measurements and counters.");
    }
    if (opened) ImGui::EndCombo();
    if (map) {
      viewpoint_visible_ = true;
      auto* projection = dynamic_cast<RunObservation*>(&panel_adapter(slot, id));
      if (!projection) return;
      projection->draw_map_viewpoint = [this, projection] {
        if (scale_ >= 1.5f || ImGui::GetWindowWidth() > 700.f * scale_)
          ui::same_line_if_fits("Viewpoint  Radar observations       ");
        draw_viewpoint();
        if (!core_.display().truth_shown && projection->investigation) projection->investigation->restrict_viewpoint();
      };
    }
  }
  if (slot == 3) {
    const auto vm = panel_view();
    PanelContext ctx{vm, str, core_, I::TARGET_DETAIL, scale_};
    ctx.navigation = this;
    if (auto* tracks = dynamic_cast<RunObservation*>(&panel_adapter(2, I::TRACKS)))
      tracks->refresh_track(ctx, state);
    ctx.final_timeline = workspace() == Workspace::Results;
    if (workspace() == Workspace::Run && layout().views[2] == I::RESOURCES && resource_details_ &&
        ui::link("Hide details")) resource_details_ = false;
    details.draw(ctx);
    if (details.jump_event && vm.stores) {
      const auto row = *details.jump_event;
      details.jump_event.reset();
      auto* events = dynamic_cast<RunObservation*>(&panel_adapter(2, I::EVENTS));
      const auto& store = (*vm.stores)[Ring::EVENT];
      if (events && row < store.size()) {
        events->investigation = &state;
        events->run_slot = 2;
        if (events->reveal_event(ctx, store.seq(row))) show_run_view(2, I::EVENTS);
      }
    }
  }
}
void ShellUi::run_actions() {
  using S = GuiState;
  const auto vm = panel_view();
  const auto st = vm.state;
  const auto& str = core_.strings();
  if (st == S::REPLAY) {
#ifdef PHAROS_RECORDING_SERVICE
    if (vm.replay) {
      replay::ReplayActions actions;
      if (auto* events = dynamic_cast<RunObservation*>(&panel_adapter(2,I::EVENTS)); events && vm.stores) {
        events->investigation = &inspection(panels_,vm,source()).state;
        events->run_slot = 2;
        events->seek_recorded_event = [this](std::size_t row) {
          const auto active = panel_view();
          if (active.replay) active.replay->jump_event_row(row, active.wall_us);
        };
        actions.includes_event = [&, events](std::size_t row) { return events->includes_event(vm,row); };
        actions.reveal_event = [&, events](std::size_t row) {
          const auto& store = (*vm.stores)[Ring::EVENT];
          if (row >= store.size()) return;
          remember_location();
          show_run_view(2,I::EVENTS);
          PanelContext context{vm,str,core_,I::EVENTS,scale_}; context.navigation = this;
          events->reveal_event(context,store.seq(row));
        };
      }
      actions.open_files = [this](const std::string& path) {
        if (path == folder()) focus_screen(I::MANIFEST);
        else { open_results(path); if (folder() == path) focus_screen(I::MANIFEST); }
      };
      actions.choose_replacement = [this] {
        auto path = results_picker ? results_picker() : script_mode_ ? std::nullopt :
            pick_shell_path(hwnd_, core_, ShellPicker::Replay);
        if (path) { UserEventArgs args; args.path = *path; raise(GuiEvent::OPEN_RUN, args); }
      };
      actions.cancel = [this] {
        const auto path = folder();
        if (named_return()) return_to_parent(); else close_child();
        acknowledge_replay_cancel(path, false, true);
      };
      const auto failed = vm.replay->failed_folder();
      if (!failed.empty() && results::has_report_files(core::path_from_utf8(failed)))
        actions.open_results = [this](const std::string& path) { open_results(path); };
      actions.retry_open = [this](const std::string& path) {
        UserEventArgs args; args.path = path; raise(GuiEvent::OPEN_RUN, args);
      };
      report_.replay_bar = true;
      replay::draw_replay_controls(*vm.replay, str, vm.selection, vm.wall_us, scale_, actions);
    }
#else
    report_.replay_bar = draw_replay_controls_bar(vm, str, scale_);
#endif
    return;
  }
  if (st == S::STARTING) {
    rate_.reset();
    auto& started = inspection(panels_, vm, source()).started_at;
    if (started < 0) started = vm.wall_us;
    ImGui::TextUnformatted("Waiting for first data");
    ImGui::Text("Elapsed %s", duration_readout(vm.wall_us - started).c_str());
    ImGui::TextWrapped("Requested speed  %s", runctl::speed_label(core_.display().speed_pm, str).c_str());
    return;
  }
  const bool terminal = default_workspace(st) == Workspace::Results;
  const bool guided = source().side == Evidence::Candidate && core_.preparing_candidate();
  const bool ack = vm.head && vm.head->run_state == RunState::PAUSED;
  if (terminal) {
    const auto* outcome = core_.session().outcome();
    const bool stopped = outcome && outcome->result.status == RunStatus::ABORT_USER;

    if (outcome && (stopped || outcome->result.status == RunStatus::ABORT_IO)) {
      auto& evidence = inspection(panels_, vm, source());
      auto& status = evidence.partial_save_status;
      if (!status) {
        const auto& path = outcome->run_folder.empty() ? vm.run_folder : outcome->run_folder;
        const auto folder = core::path_from_utf8(path);
        std::error_code ec;
        const bool has_marker = !path.empty() && std::filesystem::is_regular_file(folder / "DONE", ec);
        auto staging = folder;
        staging += L".tmp";
        const bool io_error = outcome->result.status == RunStatus::ABORT_IO;
        if (io_error) {
          const auto& failure = save_failure_reason();
          status = failure.message;
          evidence.staging_folder = failure.temporary;
        } else status = has_marker ? "The recorded part of the run was saved." : "PHAROS could not verify the saved records.";
        if (!io_error && !path.empty() && !has_marker) {
          const auto partial = results::has_partial_files(staging) ? staging : folder;
          if (results::has_partial_files(partial)) {
            const auto full = std::filesystem::absolute(partial, ec);
            const auto utf8 = (ec ? partial : full).lexically_normal().u8string();
            evidence.staging_folder.assign(utf8.begin(), utf8.end());
          }
        }
      }
      if (outcome->result.status == RunStatus::ABORT_IO) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::text_color(ui::Tone::Error));
        ImGui::TextWrapped("%s", status->c_str());
        ImGui::PopStyleColor();
      } else ImGui::TextWrapped("%s", status->c_str());
      if (outcome->result.status == RunStatus::ABORT_IO)
        ui::words_wrapped(save_failure_reason().retained);
      if (!evidence.staging_folder.empty()) {
        if (outcome->result.status != RunStatus::ABORT_IO) ImGui::TextUnformatted("Temporary run folder");
        ImGui::SetItemTooltip("%s", evidence.staging_folder.c_str());
        const int frame = ImGui::GetFrameCount();
        if (evidence.last_folder_frame != frame - 1 || ImGui::IsMouseClicked(ImGuiMouseButton_Left))
          evidence.folder_feedback.clear();
        evidence.last_folder_frame = frame;
        if (outcome->result.status == RunStatus::ABORT_IO && ui::primary_action("Open temporary run folder")) {
          const bool opened = open_directory(evidence.staging_folder);
          evidence.folder_feedback = opened ? "Folder opened." : "Could not open the folder.";
        }
        if (ui::ordinary_action(core_.strings().tr("recovery.copy_temporary"))) {
          core_.copy_text(evidence.staging_folder);
          evidence.folder_feedback = "Copied folder path.";
        }
        ui::status_slot(evidence.folder_feedback);
      }
    } else if (outcome && st == S::ABORTED) {
      const auto& stop = outcome->diagnosis.stop;
      const auto& detail = stop ? stop : vm.head ? vm.head->stop : stop;
      if (detail && !detail->message.empty())
        ImGui::TextWrapped("%s", detail->message.c_str());
    }
  }

  const auto now = std::max<Time>(0, vm.t_disp_us);
  const auto simulation_time = [&] {
    scene_line("Simulation time");
    scene_line(vm.rs ? time_readout(now) + " / " + time_readout(vm.rs->t_end_us) : time_readout(now));
    ImGui::SetItemTooltip("Simulation time in seconds since the start of this run.");
  };
  simulation_time();
  if (vm.display_failed) ImGui::TextWrapped("Display stopped at %s. Terminal results will be available when saving finishes.", time_readout(now).c_str());
  else if (last_update(vm)) ImGui::TextWrapped("%s", str.tr("scene.last_update_note"));

  if (terminal) {
    const auto& baseline = core_.baseline_folder();
    const bool pair_available = guided && st == S::FINISHED && !baseline.empty() && !vm.run_folder.empty() &&
        baseline != vm.run_folder && !folder_facts(baseline).result_hash.empty() && core_.session().outcome();
    if (!(parent_entry() && std::string_view(named_return()) == "Back to results")) {
      const bool unsaved = core_.session().outcome() && core_.session().outcome()->result.status == RunStatus::ABORT_IO;
      const char* open = unsaved ? "Show in Results" : guided ? "Open B results" : "Open results";
      const bool temporary_action = st == S::ABORTED && core_.session().outcome() &&
          core_.session().outcome()->result.status == RunStatus::ABORT_IO &&
          !inspection(panels_, vm, source()).staging_folder.empty();
      if (pair_available || temporary_action ? ui::ordinary_action(open) : ui::primary_action(open)) browse(Workspace::Results);
    }
    if (pair_available && ui::primary_action("Open comparison")) {
      UserEventArgs args; args.path = core_.baseline_folder(); args.path2 = vm.run_folder; raise(GuiEvent::OPEN_PAIR,args);
    }
  } else if (st != S::FINALIZING) {
    const bool paused = st == S::PAUSED;
    const auto gate = command(FrameCommand::PauseResume);
    const char* control = str.tr(paused ? (ack ? "menu.run.resume" : "scene.pausing") :
                                         (ack && st != S::STEPPING ? "scene.resuming" : "menu.run.pause"));
    record_text(control);
    ImGui::BeginDisabled(!gate.availability.enabled);
    if (ui::ordinary_action(control)) invoke(FrameCommand::PauseResume);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", !gate.availability.enabled ? gate.availability.reason.c_str() :
          paused ? "Resume the simulation." : "Pause at the next safe boundary.");
    if (paused && ack) {
      ui::same_line_if_fits("Step ▾");
      if (disclosure_button("Step###Step")) ImGui::OpenPopup("step");
      ImGui::SetItemTooltip("Advance to a selected simulation boundary.");
      if (ImGui::IsPopupOpen("step")) ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y}, ImGuiCond_Appearing);
      if (ImGui::BeginPopup("step")) { step_menu(); ImGui::EndPopup(); }
    }
    if (ui::ordinary_action(str.tr("menu.run.stop"))) invoke(FrameCommand::Stop);
    ImGui::SetItemTooltip("Stop this run and save the records collected so far.");
    if (!ack && st == S::RUNNING && vm.head) rate_.add(vm.head->seq, vm.head->t_us, vm.head->wall_us);
    else rate_.reset();
    const auto requested = core_.display().speed_pm;
    auto label = [&](std::int64_t pm) { return runctl::speed_label(pm, str); };
    const auto& style = ImGui::GetStyle();
    const auto edge = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - style.WindowPadding.x - style.ScrollbarSize;
    auto combo_label = [&](const char* caption, float value_width) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(caption);
      const auto box_width = value_width + ImGui::GetFrameHeight() + 2 * style.FramePadding.x;
      if (edge - ImGui::GetItemRectMax().x >= box_width + style.ItemSpacing.x) ImGui::SameLine();
      ImGui::SetNextItemWidth(std::max(ImGui::GetFrameHeight(), edge - ImGui::GetCursorScreenPos().x));
    };
    const auto speed_text = label(requested);
    record_text("Requested speed  " + speed_text);
    combo_label("Requested speed", ImGui::CalcTextSize(speed_text.c_str()).x);
    if (ui::value_combo("##speed", speed_text.c_str())) {
      for (auto pm : kSpeedSteps) if (ImGui::Selectable(label(pm).c_str(), pm == requested)) core_.set_speed(pm);
      ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("%s", str.tr("runctl.label.speed_tip"));
    const auto speed = rate_.rate();
    scene_line(st == GuiState::PAUSED ? "Actual speed  — (paused)" :
               speed ? "Actual speed  ×" + plain_number(std::round(*speed * 100) / 100) : "Actual speed  —");
    ImGui::SetItemTooltip("%s", str.tr("runctl.label.engine_speed_tip"));
    const char* destination = guided ? "Open comparison" : "Open results";
    combo_label("When done", std::max(ImGui::CalcTextSize(destination).x, ImGui::CalcTextSize("Stay in Run").x));
    if (ui::value_combo("##completion", layout().keep ? "Stay in Run" : destination)) {
      for (bool stay : {false, true}) if (ImGui::Selectable(stay ? "Stay in Run" : destination, stay == layout().keep)) {
        layout().keep = core_.keep_run_view = stay;
        layout_changed();
      }
      ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Choose the destination when the run finishes saving.");
  }


}

void ShellUi::run_workspace() {
  const auto current = frame();
  const auto& vm = current.view;
  const auto st = vm.state;
  auto& details = inspection(panels_, vm, current.source);
  frame_panels_.push_back(&details);
  const auto show = [&](int slot) { return run_slot_visible(slot); };
  if (show(4)) {
    if (begin_pane(4, "Run")) {
      const auto& id = current.source;
      std::string status = state_label(core_.strings(), st);
      if (st == GuiState::STARTING) status = "Starting run";
      if (st == GuiState::REPLAY) status = "Recorded run";
      if (st == GuiState::ABORTED) {
        const auto* outcome = core_.session().outcome();
        status = outcome && outcome->result.status == RunStatus::ABORT_USER ? "Stopped by user" :
            outcome && outcome->result.status == RunStatus::ABORT_IO ? "Not saved" : "Run failed";
      }
      if (st == GuiState::STEPPING && !core_.step_boundary().empty()) status = "Stepping";
      if (vm.head && st == GuiState::PAUSED && vm.head->run_state != RunState::PAUSED) status = "Pausing";
      if (vm.head && st == GuiState::RUNNING && vm.head->run_state == RunState::PAUSED) status = "Resuming";
      record_text(status);
      const bool side = id.side == Evidence::Baseline || id.side == Evidence::Candidate;
      std::string identity;
      if (st == GuiState::REPLAY) {
        const auto& facts = folder_facts(id.folder);
        identity = run_identity(facts.scenario, facts.policy, facts.seed, facts.number, facts.duration_us, facts.level);
      }
      else if (vm.rs) {
        const auto& run = *vm.rs;
        identity = run_identity(run.scenario_id, display::policy_identity(run), std::to_string(run.master_seed),
            std::to_string(run.run_index), run.t_end_us, run.log_level);
      } else identity = st == GuiState::STARTING ? configured_run_identity() :
          !id.folder.empty() ? folder_facts(id.folder).label : std::string{};
      if (side) scene_line(id.side == Evidence::Candidate ? "Candidate B" : "Baseline A");
      const auto show_identity = [&] {
        if (st == GuiState::REPLAY) ImGui::BeginGroup();
        const auto lines = rail_identity(identity);
        for (std::size_t i = 0; i < lines.size(); ++i) if (!lines[i].empty()) {
          ui::identity_line(lines[i]);
          if (i == 1 && vm.rs) ui::hover_reason(display::policy_layers(*vm.rs).c_str());
        }
        if (st == GuiState::REPLAY) {
          auto saved = folder_facts(id.folder).saved;
          if (saved.starts_with("saved ")) saved.front() = 'S';
          ImGui::TextDisabled("%s", saved.c_str());
          ImGui::EndGroup();
          ui::hover_reason(id.folder.c_str());
        }
      };
      if (scale_ < 2.f) show_identity();
      const auto tone = st == GuiState::ABORTED ? (status == "Stopped by user" ? ui::Tone::Warning : ui::Tone::Error) :
          st == GuiState::FINISHED ? ui::Tone::Success : st == GuiState::PAUSED ? ui::Tone::Warning : ui::Tone::Active;
      if (status != "Not saved" && st != GuiState::REPLAY)
        ui::subheading(status.c_str(), st == GuiState::REPLAY || st == GuiState::STARTING ? ui::Tone::Normal : tone);
      if (st == GuiState::STEPPING && !core_.step_boundary().empty())
        ImGui::TextWrapped("To next %s", core_.step_boundary().c_str());
      run_actions();
      if (scale_ >= 2.f) show_identity();
      const auto& history = core_.history();
      const auto transition = std::find_if(history.rbegin(), history.rend(), [](const auto& entry) {
        return entry.from != entry.to;
      });
      std::string message = core_.status_message().text;
      if (st == GuiState::PAUSED && transition != history.rend() && transition->from == GuiState::STEPPING &&
          transition->event == GuiEvent::PAUSE)
        message = "Step stopped at " + time_readout(vm.t_disp_us) + " (paused by user).";

      if (st == GuiState::REPLAY && message == "Close the replay before opening a comparison.") {
        ImGui::TextWrapped("Close this replay to choose a comparison.");
        if (ui::link("Close replay###comparison_repair")) close_child();
      } else if (!message.empty()) {
        ImGui::TextWrapped("%s", message.c_str());
        ImGui::SetItemTooltip("%s", message.c_str());
      }
      if (st != GuiState::STARTING && st != GuiState::REPLAY) {
        ImGui::SetNextItemOpen(run_info_, ImGuiCond_Always);
        run_info_ = ui::disclosure("Run information");
        ImGui::SetItemTooltip("Inspect the run folder, timing and display updates.");
      }
    }
    end_pane();
  }
  if (run_info_ && st != GuiState::REPLAY && st != GuiState::STARTING) panel(4, I::RUN_CONTROL, "Run");
  if (st == GuiState::STARTING || (st == GuiState::REPLAY && !vm.head)) {
    std::string failure;
#ifdef PHAROS_RECORDING_SERVICE
    if (vm.replay && vm.replay->progress().phase == replay::ReplayPhase::FAILED) {
      failure = vm.replay->index_failure();
      const auto prefix = vm.replay->folder() + "\n";
      if (failure.starts_with(prefix)) failure.erase(0, prefix.size());
      failure = failure.substr(0, failure.find('\n'));
    }
#endif
    const auto waiting = [&](int slot, const char* subject) {
      const std::string line = !failure.empty() ? failure :
          std::string(subject) + (st == GuiState::STARTING ? " when the first simulation data arrive." : " when indexing finishes.");
      scene_line(line);
      if (script_mode_) {
        const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        report_.waiting_regions[slot] = ImGui::IsItemVisible() && hi.x > lo.x && hi.y > lo.y;
      }
    };
    if (show(1)) {
      if (begin_pane(1, "Track map")) {
        run_view_menu(1);
        waiting(0, "The map fills in");
        // A projection has no drawable layers until its first snapshot.
      }
      end_pane();
    }
    if (show(2)) {
      if (begin_pane(2, "Observations")) {
        run_view_menu(2);
        waiting(1, layout().views[2] == I::EVENTS ? "Events appear" :
            layout().views[2] == I::RESOURCES ? "Resource measurements appear" : "Tracks appear");
      }
      end_pane();
    }
    if (show(0)) {
      if (begin_pane(0, "Beam timeline")) { ui::subheading("Beam timeline"); waiting(2, "Jobs appear"); }
      end_pane();
    }
    return;
  }
  panel(1, is_map(layout().views[1]) ? layout().views[1] : I::PPI, "Track map");
  panel(0, I::GANTT, "Beam timeline");
  const auto evidence = layout().views[2];
  panel(2, evidence == I::EVENTS || evidence == I::RESOURCES ? evidence : I::TRACKS, "Observations");
  const auto& sel = details.state;
  if (evidence != I::RESOURCES) resource_details_ = false;
  if (show(3) && evidence == I::RESOURCES && !resource_details_) {
    if (begin_pane(3, "Details")) {
      if (sel.selected || sel.pinned || (vm.selection && !vm.selection->tracks.empty())) {
        ImGui::AlignTextToFramePadding();
        if (sel.selected || sel.pinned) ImGui::Text("%s selected ·", inspected_subject(sel.selected ? *sel.selected : *sel.pinned, vm.rs).c_str());
        else ImGui::Text("Track %u selected ·", unsigned(vm.selection->tracks.front()));
        ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
        if (ui::link("Show details")) { resource_details_ = true; last_split_root_ = 0; }
      } else ImGui::TextDisabled("No selection");
    }
    end_pane();
  } else if (sel.history_selection || sel.selected || sel.pinned ||
      (vm.selection && (!vm.selection->tracks.empty() || (vm.truth_shown && !vm.selection->targets.empty())))) {
    const char* title = sel.history_selection ? (sel.history_selection->targets.empty() ? "Track history" : "Target history") :
        sel.selected ? sel.selected->title.c_str() : sel.pinned ? sel.pinned->title.c_str() :
        (vm.selection && vm.selection->tracks.empty() ? "Target details" : "Track details");
    panel(3, I::TARGET_DETAIL, title);
  } else if (show(3)) {
    // Keep the native splitter and list geometry stable before the first selection.
    if (begin_pane(3, "Details")) ImGui::TextWrapped("Select a job, interval, track or event to see its details.");
    end_pane();
  }
}
}  // namespace sim::gui
