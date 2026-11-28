// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/replay/replay_controls_ui.hpp"

#include <algorithm>
#include <string>

#include <imgui.h>

#include "gui/replay/playback_transport.hpp"
#include "gui/model/display_text.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::replay {

namespace {

bool button(const Strings& strings, const char* key, const char* tip, const char* blocked = nullptr,
            bool primary = false, ImVec2 size = {}) {
  std::string label = strings.tr(key);
  const float available = (size.x > 0 ? size.x : ImGui::GetContentRegionAvail().x) -
                          2 * ImGui::GetStyle().FramePadding.x;
  if (ImGui::CalcTextSize(label.c_str()).x > available) {
    std::size_t line = 0;
    for (auto space = label.find(' '); space != label.npos; space = label.find(' ', space + 1)) {
      const auto next = label.find(' ', space + 1);
      const auto end = next == label.npos ? label.size() : next;
      if (ImGui::CalcTextSize(label.data() + line, label.data() + end).x > available) {
        label[space] = '\n';
        line = space + 1;
      }
    }
    label += "###";
    label += strings.tr(key);
  }
  ImGui::BeginDisabled(blocked != nullptr);
  const bool pressed = primary ? ui::primary_action(label.c_str(), size) : ui::ordinary_action(label.c_str(), size);
  ImGui::EndDisabled();
  ui::hover_reason(blocked ? blocked : strings.tr(tip));
  return pressed;
}

bool copy_action(const Strings& s, const char* label, const char* tip, const std::string& value) {
  const auto id = ImGui::GetID(s.tr(label));
  auto* storage = ImGui::GetStateStorage();
  const auto now = static_cast<float>(ImGui::GetTime());
  const bool pressed = ui::ordinary_action(s.tr(label));
  if (pressed) {
    ImGui::SetClipboardText(value.c_str());
    storage->SetFloat(id, now + 1.5f);
  }
  ui::hover_reason(s.tr(tip));
  ui::same_line_if_fits(s.tr("replay.controls.copied"));
  const bool copied = ImGui::GetCurrentContext()->LastActiveId == id && storage->GetFloat(id, -1.f) > now;
  ui::status_slot(copied ? s.tr("replay.controls.copied") : "");
  return pressed;
}

void run_information(ReplayService& svc, const Strings& s) {
  const bool expanded = ui::disclosure(s.tr("replay.controls.info"));
  if (ImGui::IsItemToggledOpen()) svc.clear_time_feedback();
  ui::hover_reason(s.tr("replay.controls.info_tip"));
  if (!expanded) return;
  const auto& folder = svc.index()->folder();
  auto copy = [&](const char* label, const char* help, const std::string& value) {
    if (copy_action(s, label, help, value)) svc.clear_time_feedback();
  };
  auto field = [&](const char* key, const char* help, const std::string& value) {
    ImGui::TextWrapped("%s", s.tr(key));
    ui::hover_reason(s.tr(help));
    const auto short_hash = value.size() > 12 ? value.substr(0, 12) + "\xE2\x80\xA6" : value;
    ImGui::TextUnformatted(short_hash.c_str());
    ui::hover_reason(value.c_str());
    ImGui::PushID(key);
    copy("replay.controls.copy_value", "replay.controls.copy_value_tip", value);
    ImGui::PopID();
  };
  const auto status = variant_text(folder.done_status);
  ImGui::TextWrapped("%s  %s", s.tr("replay.controls.status"), status.name);
  ui::hover_reason(status.tooltip);
  ImGui::TextUnformatted(s.tr("replay.controls.folder"));
  ui::hover_reason(s.tr("replay.controls.folder_tip"));
  const auto path = path_from_utf8(svc.folder());
  ui::path_text(path_to_utf8(path.filename()));
  ui::hover_reason(svc.folder().c_str());
  copy("replay.controls.copy_folder", "replay.controls.copy_folder_tip", svc.folder());
  ImGui::TextUnformatted(s.tr("replay.controls.run_id"));
  ui::hover_reason(s.tr("replay.controls.run_id_tip"));
  const auto& run_id = svc.index()->run_static().run_rel_path;
  const float width = ImGui::GetContentRegionAvail().x;
  std::string shown = run_id;
  const auto slash = run_id.rfind('/');
  if (slash != run_id.npos && ImGui::CalcTextSize(run_id.c_str()).x > width) {
    const auto suffix = "…" + run_id.substr(slash);
    const float room = width - ImGui::CalcTextSize(suffix.c_str()).x;
    if (room >= 0) {
      const char* end = run_id.data();
      ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), room, 0.f, run_id.data(),
                                      run_id.data() + slash, &end);
      shown = std::string(run_id.data(), end) + suffix;
    }
  }
  ImGui::TextWrapped("%s", shown.c_str());
  ui::hover_reason(run_id.c_str());
  if (!folder.result_hash.empty()) field("replay.controls.result_hash", "replay.controls.result_hash_tip", folder.result_hash);
  field("replay.controls.manifest_hash", "replay.controls.manifest_hash_tip", folder.manifest_hash);
  if (const auto* config = folder.manifest.find("config")) {
    if (const auto* digest = config->find("hash"); digest && digest->is_string())
      field("replay.controls.config_hash", "replay.controls.config_hash_tip", digest->as_string());
  }
}

void event_controls(ReplayService& svc, const Strings& s, std::int64_t wall, const ReplayActions& actions) {
  if (!actions.includes_event || !actions.reveal_event) return;
  const auto& style = ImGui::GetStyle();
  const float width = replay_rail_width();
  const float row_width = ImGui::CalcTextSize(s.tr("replay.controls.event")).x +
      ImGui::CalcTextSize(s.tr("replay.controls.prev_event")).x + ImGui::CalcTextSize(s.tr("replay.controls.next_event")).x +
      4 * style.FramePadding.x + 2 * style.ItemSpacing.x;
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(s.tr("replay.controls.event"));
  if (row_width <= width) ImGui::SameLine();
  for (const bool forward : {false, true}) {
    if (forward) ImGui::SameLine();
    const auto row = svc.adjacent_event(forward, wall, actions.includes_event);
    const char* blocked = nullptr;
    if (!row) {
      const bool at_end = forward && svc.t_disp(wall) == svc.clock().t_end();
      blocked = s.tr(at_end ? "replay.controls.no_next_end" :
                     forward ? "replay.controls.no_next" : "replay.controls.no_previous");
    }
    if (button(s, forward ? "replay.controls.next_event" : "replay.controls.prev_event",
               forward ? "replay.controls.next_event_tip" : "replay.controls.prev_event_tip", blocked) &&
        row && svc.jump_event_row(*row, wall))
      actions.reveal_event(*row);
  }
}

void recovery(const std::string& folder, const std::string& error, const Strings& s,
              const ReplayActions& actions, const std::function<void()>& retry, const std::function<void()>& choose, bool modal = false) {
  // The shell can retain last_error() after the original recording service closes.
  // Its first line names the source. Print that path only in the folder field.
  std::string_view reason(error);
  if (reason.starts_with(folder + "\n")) reason.remove_prefix(folder.size() + 1);
  const auto split = reason.find('\n');
  ImGui::PushTextWrapPos(0);
  std::string headline(reason.substr(0, split));
  if (modal && actions.open_results && reason.starts_with("DONE is damaged"))
    headline += " " + std::string(s.tr("replay.controls.malformed_done_results"));
  ui::words_wrapped(headline);
  if (!modal) {
    if (actions.open_results && button(s, "replay.controls.results", "replay.controls.results_tip", nullptr, true)) {
      const auto source = folder;
      actions.open_results(source);
      ImGui::PopTextWrapPos(); return;
    }
    if (choose && button(s, "replay.controls.choose", "replay.controls.choose_tip")) {
      choose();
      ImGui::PopTextWrapPos(); return;
    }
    if (retry && button(s, "replay.controls.retry", "replay.controls.retry_tip")) { retry(); ImGui::PopTextWrapPos(); return; }
  }
  ImGui::TextUnformatted(s.tr("replay.controls.folder"));
  const auto path = path_from_utf8(folder);
  ui::path_text(modal ? folder : path_to_utf8(path.parent_path().filename() / path.filename()));
  ui::hover_reason(folder.c_str());
  if (!modal) {
    ImGui::PushID(folder.c_str());
    copy_action(s, "replay.controls.copy_folder", "replay.controls.copy_folder_tip", folder);
    ImGui::PopID();
  }
  const auto details = split == reason.npos ? std::string_view{} : reason.substr(split + 1);
  if (!details.empty()) {
    const bool expanded = ui::disclosure(s.tr("replay.controls.error_details"));
    ui::hover_reason(s.tr("replay.controls.error_details_tip"));
    if (expanded) {
      ImGui::TextUnformatted(details.data(), details.data() + details.size());
    }
  }
  ImGui::PopTextWrapPos();
  if (modal) {
    const auto* retry_tip = s.tr(reason.starts_with("DONE is damaged")
                                     ? "replay.controls.retry_done_tip" : "replay.controls.retry_tip");
    const int action = ui::dialog_actions({
        {choose ? s.tr("replay.controls.choose") : nullptr, true, s.tr("replay.controls.choose_tip")},
        {actions.open_results ? s.tr("replay.controls.results_anyway") : nullptr, true, s.tr("replay.controls.results_anyway_tip")},
        {retry ? s.tr("replay.controls.retry") : nullptr, true, retry_tip},
        {actions.cancel ? s.tr("replay.controls.cancel") : nullptr, true, s.tr("replay.controls.dismiss_refusal_tip")}}, choose ? 0 : actions.cancel ? 3 : -1);
    if (action == 0) choose();
    else if (action == 1) actions.open_results(folder);
    else if (action == 2) retry();
    else if (action == 3) actions.cancel();
  }
}

}  // namespace

void draw_replay_open_error(const std::string& folder, const std::string& error,
                            const Strings& s, const ReplayActions& actions) {
  if (error.empty()) return;
  std::function<void()> retry;
  if (actions.retry_open) retry = [&] { actions.retry_open(folder); };
  recovery(folder, error, s, actions, retry, actions.choose_folder, true);
}

void draw_replay_controls(ReplayService& svc, const Strings& s, const Selection*, std::int64_t wall,
                          float, const ReplayActions& actions) {
  const auto progress = svc.progress();
  if (progress.phase == ReplayPhase::INDEXING) {
    ImGui::TextWrapped("%s", s.tr("replay.controls.indexing"));
    ui::hover_reason(s.tr("replay.controls.indexing_tip"));
    const float bar_width = std::max(1.f, ImGui::GetContentRegionAvail().x -
        ImGui::CalcTextSize("100 %").x - ImGui::GetStyle().ItemSpacing.x);
    ui::measured_progress(bar_width, static_cast<float>(progress.fraction()));
    ui::hover_reason(s.tr("replay.controls.progress_tip"));
    ImGui::SameLine();
    ImGui::Text("%s %%", decimal_text(progress.fraction() * 100, 0).c_str());
    ui::hover_reason(s.tr("replay.controls.progress_tip"));
    if (actions.cancel && button(s, "replay.controls.cancel_index", "replay.controls.cancel_tip")) actions.cancel();
    return;
  }
  if (progress.phase == ReplayPhase::FAILED) {
    const auto folder = svc.folder();
    recovery(folder, svc.index_failure(), s, actions,
             [&] { svc.open_run(folder); }, actions.choose_replacement);
    return;
  }
  if (progress.phase == ReplayPhase::CLOSED) {
    if (!svc.open_error().ok()) draw_replay_open_error(svc.failed_folder(), svc.last_error(), s, actions);
    return;
  }
  if (!svc.ready()) return;
  ImGui::PushID(svc.folder().c_str());
  ImGui::PushID(svc.index()->folder().manifest_hash.c_str());
  draw_playback_fields(svc, s, wall, svc.time_feedback(), false);
  event_controls(svc, s, wall, actions);
  if (actions.open_files) {
    const bool open_files = ui::link(s.tr("replay.controls.files"));
    ui::hover_reason(s.tr("replay.controls.files_tip"));
    if (open_files) {
      svc.clear_time_feedback();
      const auto source = svc.folder();
      ImGui::PopID();
      ImGui::PopID();
      actions.open_files(source);
      return;
    }
  }
  run_information(svc, s);
  ImGui::PopID();
  ImGui::PopID();
}

void draw_replay_scrubber(ReplayService& svc, const Strings& s, std::int64_t wall) {
  if (!svc.ready()) return;
  draw_playback_bar(svc, s, wall, svc.time_feedback(),
                    s.fmt("replay.controls.endpoint", {{"time", plain_number(svc.clock().t_end() / 1e6)}}));
}

bool draw_replay_subject_jump(ReplayService& svc, const Strings& s, const Selection& subject, std::int64_t wall) {
  if (!svc.ready()) return false;
  if (subject.tracks.size() == 1 && subject.targets.empty()) {
    const auto id = subject.tracks.front();
    const auto time = svc.index()->track_start(id);
    if (button(s, "replay.controls.jump_track", "replay.controls.jump_track_tip",
               !time || *time < 0 || *time > svc.clock().t_end() ? s.tr("replay.controls.no_creation") : nullptr))
      return svc.jump_track(id, wall);
  } else if (svc.analyst_view() && subject.targets.size() == 1 && subject.tracks.empty()) {
    const auto id = subject.targets.front();
    const auto time = svc.index()->target_spawn(id);
    if (button(s, "replay.controls.jump_target", "replay.controls.jump_target_tip",
               !time || *time < 0 || *time > svc.clock().t_end() ? s.tr("replay.controls.no_appearance") : nullptr))
      return svc.jump_target(id, wall);
  }
  return false;
}

}  // namespace sim::gui::replay
