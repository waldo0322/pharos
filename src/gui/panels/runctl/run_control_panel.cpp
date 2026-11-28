// SPDX-License-Identifier: MIT
#include "gui/panels/runctl/quantity_help.hpp"
#include "gui/panels/runctl/run_control_panel.hpp"

#include "gui/app/widgets.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "gui/display/colors.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/display/draw/theme_style.hpp"
#include "gui/model/display_text.hpp"
#include "gui/model/run_info.hpp"
#include "gui/panels/runctl/run_control_model.hpp"
#include "gui/panels/runctl/run_control_source.hpp"

namespace sim::gui {

namespace runctl {

namespace {

constexpr std::array<Control, 3> kRunButtons{Control::START, Control::PAUSE_RESUME, Control::STOP};
constexpr std::array<Control, 4> kStepButtons{Control::STEP_LOOK, Control::STEP_TRACK_LOOK,
                                              Control::STEP_SELECTED_TRACK, Control::STEP_EVENT};

const char* control_id(Control c) noexcept {
  switch (c) {
    case Control::SEED: return "###runctl_seed";
    case Control::RUN_INDEX: return "###runctl_run_index";
    case Control::OUT_ROOT: return "###runctl_out_root";
    case Control::START: return "###runctl_start";
    case Control::PAUSE_RESUME: return "###runctl_pause_resume";
    case Control::STEP_LOOK: return "###runctl_step_look";
    case Control::STEP_TRACK_LOOK: return "###runctl_step_track_look";
    case Control::STEP_SELECTED_TRACK: return "###runctl_step_selected_track";
    case Control::STEP_EVENT: return "###runctl_step_event";
    case Control::STOP: return "###runctl_stop";
    case Control::SPEED: return "###runctl_speed";
  }
  return "###runctl";
}

void info_row(const char* name, std::string_view value, bool path = false, const char* full_value = nullptr) {
  ImGui::PushID(name);
  if (ImGui::BeginTable("##information", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings)) {
    ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthStretch, .45f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, .55f);
    ImGui::TableNextColumn();
    ImGui::TextWrapped("%s", name);
    ImGui::TableNextColumn();
    if (path && ImGui::CalcTextSize(value.data(), value.data() + value.size()).x > ImGui::GetContentRegionAvail().x) {
      const auto full = std::filesystem::u8path(value);
      const auto short_path = (full.root_path() / L"…" / full.filename()).u8string();
      ui::status_slot(std::string(short_path.begin(), short_path.end()));
    } else {
      ImGui::TextWrapped("%.*s", static_cast<int>(value.size()), value.data());
    }
    if (full_value) ImGui::SetItemTooltip("%s", full_value);
    else ImGui::SetItemTooltip("%.*s", static_cast<int>(value.size()), value.data());
    ImGui::EndTable();
  }
  ImGui::PopID();
}

void folder_path(const char* name, const char* action, std::string_view path, PanelContext& ctx) {
  if (ImGui::CalcTextSize(path.data(), path.data() + path.size()).x > ImGui::GetContentRegionAvail().x * .55f) {
    ImGui::TextUnformatted(name);
    const auto full = std::filesystem::u8path(path);
    const auto shortened = (full.root_path() / L"…" / full.filename()).u8string();
    if (ImGui::CalcTextSize(path.data(), path.data() + path.size()).x <= ImGui::GetContentRegionAvail().x)
      ImGui::TextUnformatted(path.data(), path.data() + path.size());
    else
      ImGui::TextWrapped("%s", std::string(shortened.begin(), shortened.end()).c_str());
    ImGui::SetItemTooltip("%.*s", static_cast<int>(path.size()), path.data());
  } else {
    info_row(name, path, true);
  }
  const bool fits = ImGui::CalcTextSize(action).x + 2 * ImGui::GetStyle().FramePadding.x <= ImGui::GetContentRegionAvail().x;
  const char* compact = name == std::string_view("Output destination") ? "Copy output\ndestination path" :
                        name == std::string_view("Temporary run folder") ? "Copy temporary\nfolder path" : "Copy run\nfolder path";
  const auto label = std::string(fits ? action : compact) + "###copy_path";
  if (ui::ordinary_action(label.c_str())) ctx.actions.copy_text(std::string(path));
  ImGui::SetItemTooltip("%s", action);
}

void wrapped(std::string_view s) {
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(s.data(), s.data() + s.size());
  ImGui::PopTextWrapPos();
}

void colored_wrapped(std::string_view s, const ImVec4& col) {
  ImGui::PushStyleColor(ImGuiCol_Text, col);
  wrapped(s);
  ImGui::PopStyleColor();
}

void tooltip(const std::string& tip) {
  if (!tip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", tip.c_str());
  }
}

// Shortest round-trip representation for both the display and exact clipboard value.
template <typename T>
std::string setting_text(T value) {
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

void display_settings(PanelContext& ctx) {
  if (!ctx.vm.gui || !ui::disclosure("Display settings")) return;
  const auto& g = *ctx.vm.gui;
  if (!ImGui::BeginTable("display settings", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
  auto row = [&](const char* name, const char*, std::string value, const char* unit) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(name);
    ImGui::SetItemTooltip("%s. This setting controls the live display.", name);
    ImGui::TableNextColumn();
    ImGui::Text("%s %s", value.c_str(), unit);
    if (ImGui::IsItemClicked()) ctx.actions.copy_text(value);
  };
  row("Starting speed", "gui.pacing.speed_permille", speed_factor_text(g.pacing_speed_permille), "");
  row("Maximum pace delay", "gui.pacing.max_lag_us", setting_text(g.pacing_max_lag_us), "µs");
  row("Snapshot period", "gui.snapshot_period_us", setting_text(g.snapshot_period_us), "µs");
  row("Dwell buffer capacity", "gui.dwell_ring_size", setting_text(g.dwell_ring_size), "records");
  row("Dwell truth buffer capacity", "gui.dwell_truth_ring_size", setting_text(g.dwell_truth_ring_size), "records");
  row("Look buffer capacity", "gui.look_ring_size", setting_text(g.look_ring_size), "records");
  row("Detection buffer capacity", "gui.det_ring_size", setting_text(g.det_ring_size), "records");
  row("Event buffer capacity", "gui.event_ring_size", setting_text(g.event_ring_size), "records");
  row("Evaluation buffer capacity", "gui.eval_ring_size", setting_text(g.eval_ring_size), "records");
  row("Truth buffer capacity", "gui.truth_ring_size", setting_text(g.truth_ring_size), "records");
  row("Target trail sampling interval", "gui.truth_trail_every", setting_text(g.truth_trail_every), "");
  row("History capacity · dwells", "gui.history.max_dwells", setting_text(g.history_max_dwells), "records");
  row("History capacity · dwell truth", "gui.history.max_dwell_truth", setting_text(g.history_max_dwell_truth), "records");
  row("History capacity · looks", "gui.history.max_looks", setting_text(g.history_max_looks), "records");
  row("History capacity · events", "gui.history.max_events", setting_text(g.history_max_events), "records");
  row("History capacity · truth", "gui.history.max_truth", setting_text(g.history_max_truth), "records");
  row("History capacity · dets", "gui.history.max_dets", setting_text(g.history_max_dets), "records");
  row("History capacity · eval", "gui.history.max_eval", setting_text(g.history_max_eval), "records");
  row("Timeline history", "gui.gantt.window_past_us", setting_text(g.gantt_window_past_us), "µs");
  row("Timeline look-ahead", "gui.gantt.window_future_us", setting_text(g.gantt_window_future_us), "µs");
  row("Maximum queue rows", "gui.gantt.max_queue_rows", setting_text(g.gantt_max_queue_rows), "");
  row("Recent beam wedges", "gui.ppi.wedge_count", setting_text(g.ppi_wedge_count), "");
  row("Trail duration", "gui.ppi.trail_us", setting_text(g.ppi_trail_us), "µs");
  row("Ended track visibility", "gui.track.ended_fade_us", setting_text(g.track_ended_fade_us), "µs");
  row("Beam occupancy interval", "gui.util_bin_us", setting_text(g.util_bin_us), "µs");
  row("Series sampling limit", "gui.series.max_points_per_px", setting_text(g.series_max_points_per_px), "points/px");
  row("Minimum dwell width", "gui.gantt.min_px_per_dwell", setting_text(g.gantt_min_px_per_dwell), "px/dwell");
  row("Map range", "gui.ppi.max_range_m", setting_text(g.ppi_max_range_m), "m");
  row("Range ring spacing", "gui.ppi.ring_step_m", setting_text(g.ppi_ring_step_m), "m");
  row("Velocity leader duration", "gui.ppi.vel_leader_s", setting_text(g.ppi_vel_leader_s), "s");
  row("Uncertainty ellipse probability", "gui.track.ellipse_prob", setting_text(g.track_ellipse_prob), "prob.");
  row("Table refresh rate", "gui.text_refresh_hz", setting_text(g.text_refresh_hz), "Hz");
  row("Paused startup", "gui.pacing.start_paused", g.pacing_start_paused ? "On" : "Off", "");
  row("Analyst view at start", "gui.truth.show", g.truth_show ? "On" : "Off", "");
  row("Extrapolate target positions", "gui.truth.extrapolate", g.truth_extrapolate ? "On" : "Off", "");
  row("Event detail", "gui.console.level", g.console_level == ConsoleLevel::L2 ? "L2" :
      g.console_level == ConsoleLevel::L1 ? "L1" : "L3", "");
  row("Timeline rows", "gui.gantt.rows", g.gantt_rows == GanttRows::KIND ? "Job kind" :
      g.gantt_rows == GanttRows::BEAM ? "Shared beam" : "Selected track", "");
  row("Range", "gui.ppi.range_axis", g.ppi_range_axis == PpiRangeAxis::SLANT ? "Slant range" : "Ground range", "");
  row("Track prediction", "gui.track.predict", g.track_predict == TrackPredict::CV ? "Constant velocity" : "None", "");
  ImGui::EndTable();
}

void retained_records(PanelContext& ctx) {
  if (!ctx.vm.stores || !ImGui::CollapsingHeader("Records kept for display")) return;
  for (Ring ring : {Ring::LOOK, Ring::DWELL, Ring::DET, Ring::EVENT, Ring::OCC, Ring::TRUTH, Ring::DWELL_TRUTH, Ring::EVAL}) {
    if (!ctx.vm.truth_shown && (ring == Ring::TRUTH || ring == Ring::DWELL_TRUTH || ring == Ring::EVAL)) continue;
    const auto& store = (*ctx.vm.stores)[ring];
    const auto name = to_token(ring);
    ImGui::Text("%.*s · %zu retained · %llu missed · %llu dropped", static_cast<int>(name.size()), name.data(),
                store.size(), static_cast<unsigned long long>(store.missed()), static_cast<unsigned long long>(store.dropped()));
    if (const auto cutoff = store.first_time(); cutoff && ring != Ring::OCC)
      ImGui::TextDisabled("Retained from %s s", txt_s(*cutoff).c_str());
  }
}

class RunControlPanel final : public Panel {
 public:
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

 private:
  // One input box (seed, run index, output root): its text, the value it showed last, the message of a rejected
  // commit (the typed text stays until the box is edited again or the value changes elsewhere).
  struct Box {
    std::array<char, 1024> buf{};
    std::string shown;
    std::string error_key;
    bool editing = false;
  };

  void section_rows(const Section& s, const char* table_id, const Strings& str);
  void value_cell(const Row& r);
  void box_row(Control c, const Row& r, Box& b, const PanelContext& ctx);
  void button_group(std::span<const Control> group, const Strings& str);
  void speed_line(const Strings& str);

  ImVec4 muted() const { return display::im_color4(display::muted_text(facts_.theme)); }
  ImVec4 attention() const {  // 13.4.3 rule 1: ORANGE carries text in DARK only; the words say it either way
    const display::Color c = display::text_allowed(display::Color::ORANGE, facts_.theme)
                                 ? display::Color::ORANGE
                                 : display::body_text(facts_.theme);
    return display::im_color4(c);
  }

  RunClock clock_;
  RunControlFacts facts_;
  ScreenText text_;
  std::vector<Intent> intents_;
  std::optional<Field> hover_;
  std::optional<Field> chosen_;
  Box seed_, run_index_, root_;
};

void RunControlPanel::draw(PanelContext& ctx) {
  const Strings& str = ctx.str;
  facts_ = gather_facts(ctx);
  if (facts_.source == ViewSource::LIVE) clock_.observe(ctx.vm.rs, facts_.head);
  text_ = screen_text(facts_, clock_, str);
  intents_.clear();
  hover_.reset();

  // Run: state, M, rho, output root, run folder; the seed / run-index note; the existing-folder question.
  const bool info = ctx.portion == PanelContext::Portion::RunInformation;
  if (info) {
    const auto folder = ctx.navigation ? ctx.navigation->source().folder : std::string(ctx.vm.run_folder);
    if (!ctx.recovery_message.empty()) {
      ui::words_wrapped(ctx.recovery_message);
      if (!ctx.recovery_folder.empty()) {
        folder_path("Temporary run folder", ctx.str.tr("recovery.copy_temporary"), ctx.recovery_folder, ctx);
      }
    } else if (!folder.empty()) {
      const auto path = std::filesystem::u8path(folder);
      std::error_code ec;
      if (std::filesystem::is_directory(path, ec)) {
        folder_path("Run folder", "Copy run folder path", folder, ctx);
      } else if (ec && ec != std::errc::no_such_file_or_directory) {
        ImGui::TextUnformatted("Run folder unavailable");
        ui::hover_reason(ec.message().c_str());
      } else {
        info_row("Run folder", "Created when the run ends");
        auto temporary = path;
        temporary += L".tmp";
        if (std::filesystem::is_directory(temporary, ec)) {
          const auto utf8 = temporary.u8string();
          folder_path("Temporary run folder", ctx.str.tr("recovery.copy_temporary"), std::string(utf8.begin(), utf8.end()), ctx);
        } else {
          folder_path("Output destination", "Copy output destination path", facts_.out_root, ctx);
        }
      }
    }
    auto hash = [&](const char* title, const char* action, const std::string& value) {
      info_row(title, value.substr(0, 12), false, value.c_str());
      if (ui::ordinary_action(action)) ctx.actions.copy_text(value);
    };
    if (ctx.vm.run && !ctx.vm.run->config_hash.empty())
      hash("Configuration hash", "Copy configuration hash", ctx.vm.run->config_hash);
    if (facts_.result) {
      const auto& result = *facts_.result;
      const auto code = to_token(result.status);
      const auto status = variant_text(code);
      info_row("Run status", result.status == RunStatus::ABORT_IO ? "Not saved" : status.name);
      if (result.status != RunStatus::OK && ui::disclosure("Recorded fields"))
        info_row("Recorded value", code);
      if (!result.run_id.empty() && !result.hash_hex.empty() && result.hash_hex.find_first_not_of('0') != std::string::npos)
        hash("Result hash", "Copy result hash", result.hash_hex);
    }
    ImGui::SeparatorText("Timing and pacing");
    for (const auto& section : {&text_.progress}) {
      for (const auto& r : section->rows) {
        if (r.field == Field::T_DISP || r.field == Field::T_END || r.field == Field::ENGINE_SPEED) continue;
        if (r.field == Field::WALL && r.exact == "0" && ctx.vm.t_disp_us > 0)
          info_row(r.label.c_str(), "Unavailable");
        else info_row(r.label.c_str(), r.text);
        caption_help(str, "runctl.label.", r.label);
      }
    }
    if (ui::disclosure("Diagnostics")) {
      for (const auto* section : {&text_.lag, &text_.snapshots})
        for (const auto& r : section->rows) info_row(r.label.c_str(), r.text);
    }
    retained_records(ctx);
    display_settings(ctx);
    for (const Intent& in : intents_) apply(in, ctx.actions);
    return;
  }
  ImGui::SeparatorText(text_.run.title.c_str());
  if (ImGui::BeginTable("##runctl_run", 2, ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 1.7f);
    for (const Row& r : text_.run.rows) {
      switch (r.field) {
        case Field::SEED: box_row(Control::SEED, r, seed_, ctx); break;
        case Field::RUN_INDEX: box_row(Control::RUN_INDEX, r, run_index_, ctx); break;
        case Field::OUT_ROOT: box_row(Control::OUT_ROOT, r, root_, ctx); break;
        case Field::SPEED: break;  // drawn as the speed list below the buttons
        default:
          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(0);
          colored_wrapped(r.label, muted());
          caption_help(str, "runctl.label.", r.label);
          ImGui::TableSetColumnIndex(1);
          value_cell(r);
          break;
      }
    }
    ImGui::EndTable();
  }
  if (text_.question) colored_wrapped(*text_.question, attention());

  // Controls: Start, Pause / Resume, Stop; the four steps; the speed list.
  ImGui::Spacing();
  if (ctx.portion == PanelContext::Portion::RunSettings) {
    if (can_edit_scenario(facts_.state) || facts_.state == GuiState::EMPTY) speed_line(str);
    for (const Intent& in : intents_) apply(in, ctx.actions);
    return;
  }
  if (!ctx.shell_run_controls) button_group(kRunButtons, str);
  if (!ctx.shell_run_controls || (ctx.portion == PanelContext::Portion::Whole && engine_alive(facts_.state)))
    button_group(kStepButtons, str);
  if (!ctx.shell_run_controls || can_edit_scenario(facts_.state)) speed_line(str);

  // Progress, lag, snapshots.
  ImGui::SeparatorText(text_.progress.title.c_str());
  if (text_.fraction) ImGui::ProgressBar(static_cast<float>(*text_.fraction), ImVec2(-1.0f, 0.0f), "");
  if (text_.progress.rows.empty()) {
    colored_wrapped(text_.empty_progress, muted());
  } else {
    section_rows(text_.progress, "##runctl_progress", str);
  }
  if (!text_.lag.rows.empty()) {
    ImGui::SeparatorText(text_.lag.title.c_str());
    section_rows(text_.lag, "##runctl_lag", str);
  }
  if (!text_.snapshots.rows.empty()) {
    ImGui::SeparatorText(text_.snapshots.title.c_str());
    section_rows(text_.snapshots, "##runctl_snapshots", str);
  }
  if (text_.display_note) colored_wrapped(*text_.display_note, attention());

  // Result: status, the 64-digit hash with its copy button, the rerun verdict, run.stop.
  ImGui::SeparatorText(text_.result.title.c_str());
  if (text_.result.rows.empty()) {
    colored_wrapped(text_.empty_result, muted());
  } else {
    section_rows(text_.result, "##runctl_result", str);
  }

  for (const Intent& in : intents_) apply(in, ctx.actions);
}

void RunControlPanel::section_rows(const Section& s, const char* table_id, const Strings& str) {
  if (!ImGui::BeginTable(table_id, 2, ImGuiTableFlags_SizingStretchProp)) return;
  ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch, 1.0f);
  ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 1.7f);
  for (const Row& r : s.rows) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    colored_wrapped(r.label, muted());
    caption_help(str, "runctl.label.", r.label);
    ImGui::TableSetColumnIndex(1);
    value_cell(r);
    if (r.field == Field::HASH) {
      const std::string label = std::string(str.tr("runctl.button.copy")) + "###runctl_copy_hash";
      if (ui::ordinary_action(label.c_str())) {
        if (std::optional<Intent> in = copy(r.exact)) intents_.push_back(*in);
      }
    }
  }
  ImGui::EndTable();
}

void RunControlPanel::value_cell(const Row& r) {
  if (chosen_ && *chosen_ == r.field && !r.exact.empty()) {
    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, ImGui::GetColorU32(ImGuiCol_Header));
  }
  if (r.muted) ImGui::PushStyleColor(ImGuiCol_Text, muted());
  if (r.wrap) {
    wrapped(r.text);
  } else {
    ImGui::TextUnformatted(r.text.c_str());
  }
  if (r.muted) ImGui::PopStyleColor();
  if (r.field == Field::RUN_FOLDER && text_.folder_note) tooltip(*text_.folder_note);  // what the "?" digits are
  if (r.exact.empty()) return;
  // 13.3.6 Ctrl+C: the value under the mouse, else the one last clicked.
  if (ImGui::IsItemHovered()) hover_ = r.field;
  if (ImGui::IsItemClicked()) chosen_ = r.field;
}

void RunControlPanel::box_row(Control c, const Row& r, Box& b, const PanelContext& ctx) {
  const Strings& str = ctx.str;
  const bool enabled = control_enabled(c, facts_);
  ImGui::TableNextRow();
  ImGui::TableSetColumnIndex(0);
  colored_wrapped(r.label, muted());
  caption_help(str, "runctl.label.", r.label);
  ImGui::TableSetColumnIndex(1);
  // The box shows the current value unless the user is typing or a rejected text is held; a value changed elsewhere
  // (NEXT_SEED, a new scenario, a run) replaces the held text.
  if (!b.editing && (b.error_key.empty() || !enabled) && b.shown != r.text) {
    b.error_key.clear();
    b.shown = r.text;
    const std::size_t n = std::min(r.text.size(), b.buf.size() - 1);
    std::memcpy(b.buf.data(), r.text.data(), n);
    b.buf[n] = '\0';
  } else if (!enabled) {
    b.error_key.clear();
  }
  ImGui::SetNextItemWidth(-1.0f);
  ImGui::BeginDisabled(!enabled);
  const bool changed = ImGui::InputText(control_id(c), b.buf.data(), b.buf.size());
  const unsigned id = ImGui::GetItemID();
  const bool left = ImGui::IsItemDeactivatedAfterEdit();
  ImGui::EndDisabled();
  b.editing = ImGui::IsItemActive();
  tooltip(control_tip(c, facts_, str));
  auto& actions = ctx.actions;
  auto& nav = actions.navigation;
  if (nav && nav->to.screen == ctx.id && nav->to.path == control_id(c)) reveal_last_item(*nav);
  if (enabled && changed && (!actions.typed_edit || actions.typed_edit->owner.widget == id || actions.commit_typed())) {
    const std::string text(b.buf.data());
    const BoxCommit cm = c == Control::SEED      ? commit_seed(text)
                         : c == Control::RUN_INDEX ? commit_run_index(text)
                                                   : commit_out_root(text);
    b.error_key = cm.error_key;
    TypedEdit draft{{ctx.id, DestinationKind::FIELD, control_id(c)}};
    draft.owner.widget = id;
    if (cm.ok) {
      const auto intent = edit_box(c, cm.value, facts_);
      draft.apply = [&actions, intent, c, text] {
        if (c == Control::OUT_ROOT) actions.set_out_root(text);
        else if (intent) apply(*intent, actions);
      };
    }
    actions.typed_edit = std::move(draft);
  }
  if (left && actions.typed_edit && actions.typed_edit->owner.widget == id) actions.commit_typed();
  if (!b.error_key.empty() && ui::ordinary_action(str.tr("navigation.discard"))) {
    actions.typed_edit.reset();
    b = {};
  }
  if (!b.error_key.empty()) colored_wrapped(str.tr(b.error_key), attention());
}

void RunControlPanel::button_group(std::span<const Control> group, const Strings& str) {
  const ImGuiStyle& st = ImGui::GetStyle();
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  float prev_right = 0.0f;
  bool first = true;
  for (Control c : group) {
    const std::string label = control_label(c, facts_, str);
    const float w = ImGui::CalcTextSize(label.c_str()).x + 2.0f * st.FramePadding.x;
    if (!first && fits_on_line(prev_right, st.ItemSpacing.x, w, right)) ImGui::SameLine();
    first = false;
    const bool enabled = control_enabled(c, facts_);
    ImGui::BeginDisabled(!enabled);
    const std::string id = label + control_id(c);
    if (c == Control::START ? ui::primary_action(id.c_str()) : ui::ordinary_action(id.c_str())) {
      if (std::optional<Intent> in = press(c, facts_)) intents_.push_back(*in);
    }
    ImGui::EndDisabled();
    tooltip(control_tip(c, facts_, str));
    prev_right = ImGui::GetItemRectMax().x;
  }
}

void RunControlPanel::speed_line(const Strings& str) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(control_label(Control::SPEED, facts_, str).c_str());
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-1.0f);
  const std::string preview = speed_label(facts_.speed_pm, str);
  if (ui::value_combo(control_id(Control::SPEED), preview.c_str())) {
    for (std::int64_t pm : kSpeedSteps) {
      const bool selected = pm == facts_.speed_pm;
      const std::string item = speed_label(pm, str) + "###runctl_pm" + std::to_string(pm);
      if (ImGui::Selectable(item.c_str(), selected)) {
        if (std::optional<Intent> in = choose_speed(pm, facts_)) intents_.push_back(*in);
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  tooltip(control_tip(Control::SPEED, facts_, str));
}

bool RunControlPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  if (k != PanelShortcut::COPY) return false;
  if (!chosen_) return false;
  const Field field = *chosen_;
  std::optional<Intent> in = copy(exact_of(text_, field));
  if (!in) return false;
  apply(*in, ctx.actions);
  return true;
}

}  // namespace

}  // namespace runctl

std::unique_ptr<Panel> panels::make_run_control_panel() { return std::make_unique<runctl::RunControlPanel>(); }

}  // namespace sim::gui
