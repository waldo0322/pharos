// SPDX-License-Identifier: MIT
#include "gui/panels/compare/compare_panel.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include "gui/model/truth_filter.hpp"
#include <cstdint>
#include <system_error>
#include <tuple>
#include <utility>

#include <imgui.h>
#include <imgui_internal.h>

#include "gui/app/widgets.hpp"
#include "gui/replay/playback_transport.hpp"
#include "gui/display/colors.hpp"
#include "gui/display/draw/text_cell.hpp"
#include "gui/display/draw/theme_style.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/summary_statistic.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/model/display_text.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/panels/gantt/gantt_layout.hpp"
#include "gui/panels/compare/compare_text.hpp"

#include "gui/panels/compare/linked_observations.inc"

namespace sim::gui::compare {

namespace {

using display::Color;

std::string with_id(const char* text, const char* id) { return std::string(text) + "###" + id; }

std::size_t fingerprint_length(std::string_view a, std::string_view b, std::size_t minimum) {
  if (a == b) return minimum;
  const auto first = std::mismatch(a.begin(), a.end(), b.begin(), b.end()).first;
  return std::max(minimum, static_cast<std::size_t>(first - a.begin()) + 1);
}

void tip(const Strings& str, std::string_view key) {
  ImGui::SetItemTooltip("%s", str.tr(key));
}

std::string field_key(std::string path) {
  for (char& c : path) {
    if (c == '.' || c == '-') c = '_';
    else if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
  }
  return path;
}

std::string setting_name(const Strings& strings, const std::string& path) {
  if (const auto* field = strings.find("editor_fields." + field_key(path))) return field->en;
  if (path == "target") return "Individual targets";
  if (path == "target_group") return "Target groups";
  if (path == "models.MDL-RRM-SEARCH-v1") return "Search method";
  if (path == "models.MDL-TGT-AIRRAND-v1") return "Target maneuver model";
  if (path == "models.MDL-RRM-DECOVH-v1") return "Scheduling overhead";
  if (path == "models.ALG-WB-v1") return "WB variant";
  if (path == "models.ALG-VKB-v1") return "VKB variant";
  if (path.starts_with("models.")) return "Model selection";
  return "Recorded setting · " + path.substr(path.rfind('.') + 1);
}

// The world check can exclude an inactive input. It still belongs to its
// original category in the inventory of differing recorded settings.
bool policy_setting(const KeyDiff& difference) {
  return difference.cls == KeyClass::POLICY;
}

// TableHeader keeps native keyboard, resize and reorder behavior.
void headers(const Strings& str, std::initializer_list<std::string_view> keys) {
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (const auto key : keys) {
    ImGui::TableNextColumn();
    ImGui::TableHeader(ImGui::TableGetColumnName());
    tip(str, key);
  }
}

class PlaybackActions final : public ShellActions {
 public:
  PlaybackActions(CompareSession& session, Side side, ShellActions& shell)
      : session_(session), side_(side), shell_(shell) {}
  void set_selection(std::vector<TrackId> tracks, std::vector<std::int64_t> targets) override {
    session_.select(side_, std::move(tracks), std::move(targets));
  }
  void copy_text(std::string text) override { shell_.copy_text(std::move(text)); }
  void seek_time(Time t) override { shell_.seek_time(t); }
  void set_speed(std::int64_t speed) override { shell_.set_speed(speed); }
  void set_truth_shown(bool shown) override { shell_.set_truth_shown(shown); }
  void open_screen(ScreenId id) override { shell_.open_screen(id); }
  void raise(GuiEvent event, const UserEventArgs& args) override { shell_.raise(event, args); }

 private:
  CompareSession& session_;
  Side side_;
  ShellActions& shell_;
};

}  // namespace

Panel::Restore ComparePanel::bookmark() {
  auto restore = remember(chosen_copy_, chosen_cell_, metric_filter_, id_filter_, selected_pair_, outcome_filter_,
                          outcome_side_, all_metrics_, selected_path_, raw_a_, raw_b_, last_truth_, info_, checks_open_,
                          selections_, linked_.settings, linked_.active, linked_.details, linked_.rows[0].inspection,
                          linked_.rows[1].inspection, linked_.rows[0].queue, linked_.rows[1].queue);
  return [this, generation = generation_, tab = tab_, restore] {
    if (generation != generation_) return;
    restore();
    restore_selections_ = true;
    tab_ = tab;
    pending_tab_ = tab;
  };
}

void ComparePanel::draw(PanelContext& ctx) {
  CompareSession* s = ctx.vm.compare;  // set by the compare service's fill() in COMPARE
  if (s == nullptr || !s->is_open()) {
    hover_copy_.clear();
    copy_feedback_.clear();
    chosen_copy_.clear();

    drawn_banners_.clear();
    subs_drawn_ = 0;
    ImGui::TextDisabled("%s", ctx.str.tr("compare.no_pair"));
    return;
  }
  draw_pair(ctx, *s);
}

void ComparePanel::draw_pair(PanelContext& ctx, CompareSession& s) {
  hover_copy_.clear();
  if (ctx.vm.wall_us >= copy_feedback_until_ || ImGui::IsMouseClicked(ImGuiMouseButton_Left)) copy_feedback_.clear();

  subs_drawn_ = 0;
  drawn_banners_.clear();
  const auto* r = s.report();
  if (!r) {
    ImGui::TextDisabled("%s", ctx.str.tr("compare.no_pair"));
    return;
  }
  if (generation_ && generation_ != s.generation()) *this = ComparePanel{};
  generation_ = s.generation();
  const bool compact_spacing = ImGui::GetFontSize() > 20.f;
  if (compact_spacing) {
    auto spacing = ImGui::GetStyle().ItemSpacing, padding = ImGui::GetStyle().FramePadding;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {spacing.x, std::min(2.f, spacing.y)});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {padding.x, std::min(3.f, padding.y)});
  }
  ImGui::PushID("Pair report");
  ImGui::PushID(static_cast<int>(generation_));
  if (std::exchange(restore_selections_, false)) {
    for (auto side : {Side::A, Side::B}) {
      const auto& sel = selections_[side_index(side)];
      s.restore_selection(side, sel);
    }
  }
  if (last_truth_ != ctx.vm.truth_shown) {
    chosen_copy_.clear();
    chosen_cell_ = 0;
    last_truth_ = ctx.vm.truth_shown;
  }
  head(ctx, s);
  banner_list(ctx, s);
  if (!r->verdict.crn && r->verdict.truth_a && r->verdict.truth_b) {
    const bool same_id = r->runs[0].scenario_id == r->runs[1].scenario_id;
    std::string warning = same_id ? "Warning: The worlds differ despite matching scenario, seed and run number." :
        "Warning: A and B simulated different worlds.";
    const bool same_policy = r->runs[0].policy_name == r->runs[1].policy_name && !r->verdict.n_policy &&
        std::all_of(r->role_changes.begin(), r->role_changes.end(), [](const auto& change) { return change == "Same"; });
    warning += same_policy ? " The recorded policy is the same on both sides." : " B − A can reflect world and policy differences.";
    ImGui::AlignTextToFramePadding();
    ui::warning_text(warning.c_str());
    ui::same_line_if_fits("Input differences");
    if (ui::link("Input differences") && tab_ != CompareTab::KEYS) {
      if (ctx.navigation) ctx.navigation->remember_location();
      pending_tab_ = CompareTab::KEYS;
    }
  }
  const auto axis_reason = time_axis_text(ctx.str, *r, s.axis_phase(), s.axis_error_side(), s.axis_error());
  if (ctx.linked_playback && axis_reason.empty()) pending_tab_ = CompareTab::TIME;
  const auto world_reason = r->verdict.crn ? std::string{} : pairs_blocked_text(ctx.str, r->verdict);
  const auto enabled = [&](CompareTab t) {
    return (t != CompareTab::TIME || axis_reason.empty()) && (t != CompareTab::TARGETS || world_reason.empty());
  };
  auto requested = std::exchange(pending_tab_, std::nullopt);
  if (requested && !enabled(*requested)) requested.reset();
  if (!enabled(tab_)) requested = CompareTab::SUMMARY;
  constexpr std::array reports{
      std::tuple{CompareTab::SUMMARY, "summary", K("compare.tip.tab.summary")},
      std::tuple{CompareTab::TARGETS, "targets", K("compare.tip.tab.targets")},
      std::tuple{CompareTab::KEYS, "keys", K("compare.tip.tab.keys")},
      std::tuple{CompareTab::TIME, "time", K("compare.tip.tab.time")}};
  if (ImGui::BeginTable("##report_navigation", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX)) {
    ImGui::TableSetupColumn("Reports", ImGuiTableColumnFlags_WidthStretch);
    const auto viewpoint_width = ImGui::CalcTextSize("Viewpoint  Radar observations").x + 2 * ImGui::GetFrameHeight();
    ImGui::TableSetupColumn("Evidence", ImGuiTableColumnFlags_WidthFixed, viewpoint_width);
    ImGui::TableNextColumn();
    const auto tab_edge = ImGui::GetCursorScreenPos();
    CompareTab selected = tab_;
    float tabs_width = 0;
    std::string current_page;
    for (const auto& [tab, key, hint] : reports) {
      const char* name = ctx.str.tr("compare.tab." + std::string(key));
      tabs_width += ui::tab_width(name);
      if (tab == requested.value_or(tab_)) current_page = name;
    }
    if (s.axis_phase() == AxisPhase::INDEXING) tabs_width += ImGui::CalcTextSize(" (indexing 100 %)").x;
    const bool overflow = tabs_width > ImGui::GetContentRegionAvail().x;
    const bool menu = overflow && ui::value_combo("##compare_pages", current_page.c_str(),
        std::min(ImGui::GetContentRegionAvail().x, ui::tab_width(current_page.c_str()) + ImGui::GetFrameHeight()));
    if (!overflow || menu) for (const auto& [tab, key, hint] : reports) {
      auto label = std::string(ctx.str.tr("compare.tab." + std::string(key)));
      if (tab == CompareTab::TIME && s.axis_phase() == AxisPhase::INDEXING)
        label += " (indexing " + std::to_string(static_cast<int>(s.axis_progress() * 100)) + " %)";
      label += "###" + std::string(key);
      ImGui::BeginDisabled(!enabled(tab));
      if (menu ? ImGui::Selectable(label.c_str(), requested.value_or(tab_) == tab) :
          ui::tab(label.c_str(), requested.value_or(tab_) == tab, tab == CompareTab::SUMMARY)) selected = tab;
      ImGui::EndDisabled();
      const auto& reason = tab == CompareTab::TIME ? axis_reason : world_reason;
      field_help(enabled(tab) ? ctx.str.tr(hint) : reason.c_str());
    }
    if (menu) ImGui::EndCombo();
    selected = requested.value_or(selected);
    if (selected != tab_) {
      if (ctx.navigation && !requested) ctx.navigation->remember_location();
      if (tab_ == CompareTab::TIME && s.clock().playing()) s.toggle(ctx.vm.wall_us);
      tab_ = selected;
      source_message_.clear();
      copy_feedback_.clear();
      chosen_copy_.clear();
      chosen_cell_ = 0;
      selected_path_.clear();
    }
    ImGui::TableNextColumn();
    {
      const char* reason = tab_ == CompareTab::KEYS ? "Input differences do not depend on the viewpoint." :
          tab_ == CompareTab::TARGETS ? "Target outcomes are always scored against the simulated targets." : nullptr;
      bool analyst = ctx.vm.truth_shown;
      if (ui::viewpoint(analyst, reason)) {
        if (ctx.navigation) ctx.navigation->set_viewpoint(ctx.navigation->source(), analyst);
        else ctx.actions.set_truth_shown(analyst);
      }
    }
    const auto end = ImGui::GetItemRectMax();
    ImGui::EndTable();
    ui::tab_underline(tab_edge.x, ImGui::GetItemRectMax().x, end.y);
  }
  s.showing_playback = tab_ == CompareTab::TIME;
  if (ImGui::BeginChild("##report")) switch (tab_) {
      case CompareTab::SUMMARY:
        summary_tab(ctx, *r);
        break;
      case CompareTab::KEYS:
        keys_tab(ctx, *r);
        break;
      case CompareTab::TARGETS:
        targets_tab(ctx, *r);
        break;
      case CompareTab::TIME:
        time_tab(ctx, s);
        break;
    }
  ImGui::EndChild();
  for (auto side : {Side::A, Side::B})
    if (const auto* sel = s.view(side).selection) selections_[side_index(side)] = *sel;
  ImGui::PopID();
  ImGui::PopID();
  if (compact_spacing) ImGui::PopStyleVar(2);
}
void ComparePanel::cell(std::string_view shown, std::string_view exact, bool align_right) {
  const auto id = ImGui::GetID("##value");
  const auto pos = ImGui::GetCursorScreenPos();
  const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
  const float height = std::max(ImGui::GetTextLineHeight(),
                                ImGui::CalcTextSize(shown.data(), shown.data() + shown.size(), false, width).y);
  const bool selected = chosen_cell_ == id;
  if (ImGui::Selectable("##value", selected, ImGuiSelectableFlags_None, {width, height})) {
    chosen_cell_ = id;
    chosen_copy_.assign(exact);
  }
  if (ImGui::IsItemHovered()) hover_copy_.assign(exact);
  if (chosen_cell_ == id) ui::fill_selected_row();
  auto text_pos = pos;
  if (align_right) text_pos.x += std::max(0.f, width - ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x);
  ImGui::GetWindowDrawList()->AddText(nullptr, 0.f, text_pos, ImGui::GetColorU32(ImGuiCol_Text), shown.data(),
                                      shown.data() + shown.size(), width);
}

namespace {
bool begin_identity_table(const char* id) {
  if (!ImGui::BeginTable(id, 3, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) return false;
  ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed,
                          std::min(ImGui::GetContentRegionAvail().x * .36f,
                                   ImGui::CalcTextSize("Admission and resources (L3)").x));
  ImGui::TableSetupColumn("Baseline A", ImGuiTableColumnFlags_WidthStretch, 2.5f);
  ImGui::TableSetupColumn("Candidate B", ImGuiTableColumnFlags_WidthStretch, 2.5f);
  return true;
}
void identity_row(const char* label, const std::string& a, const std::string& b, bool folder_path = false) {
  ImGui::TableNextColumn();
  ImGui::TextWrapped("%s", label);
  if (*label && a != b) {
    ui::same_line_if_fits("Differs");
    ImGui::TextDisabled("Differs");
    field_help("A and B differ here.");
  }
  for (const auto* value : {&a, &b}) {
    ImGui::TableNextColumn();
    if (folder_path) ui::path_text(*value);
    else ImGui::TextWrapped("%s", value->c_str());
    if (*value == "—" && std::string_view(label) == Strings{}.tr("outcome.primary_track"))
      field_help(Strings{}.tr("outcome.no_primary_track"));
  }
}
}  // namespace

void ComparePanel::side_notice(PanelContext& ctx, Side side) {
  if (ctx.navigation && ctx.navigation->source().side != (side == Side::A ? Evidence::Baseline : Evidence::Candidate)) {
    source_message_ = std::string("Now showing ") + side_name(side) + ".";
    source_message_until_ = ctx.vm.wall_us + 4'000'000;
  }
}

void ComparePanel::source_controls(PanelContext& ctx, CompareSession& session) {
  const auto current = ctx.navigation ? ctx.navigation->source().side : Evidence::Baseline;
  ui::label_control("Show in other workspaces");
  for (int i = 0; i < 2; ++i) {
    if (i) ImGui::SameLine();
    const auto side = i ? Evidence::Candidate : Evidence::Baseline;
    if (ImGui::RadioButton(i ? "B" : "A", side == current) && ctx.navigation && side != current) {
      ctx.navigation->remember_location();
      ctx.navigation->select_side(side);
    }
    field_help(i ? "Open Candidate B’s inputs, observations and results." :
                   "Open Baseline A’s inputs, observations and results.");
  }
  if (ctx.navigation && session.independent_exit) {
    ImGui::SameLine();
    if (ui::link("Close comparison")) session.request(Side::A, CardAction::Close);
  }
  ImGui::SameLine();
  ui::status_slot(ctx.vm.wall_us < source_message_until_ ? source_message_ : "");
}

void ComparePanel::head(PanelContext& ctx, CompareSession& session) {
  const auto& runs = session.report()->runs;
  const bool compact = tab_ == CompareTab::TIME && ImGui::GetFontSize() > 20.f;
  if (!compact) source_controls(ctx, session);
  const float links_width = ImGui::CalcTextSize("Results    Recorded inputs    Run files    Choose another Candidate B...").x;
  const float action_width = compact ? std::min(links_width + 4 * ImGui::GetFrameHeight(), ImGui::GetContentRegionAvail().x * .64f) :
                                       std::min(links_width, ImGui::GetContentRegionAvail().x * .43f);
  if (!ImGui::BeginTable("##pair_identity", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX)) return;
  ImGui::TableSetupColumn("Identity", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn("Evidence", ImGuiTableColumnFlags_WidthFixed, action_width);
  for (auto side : {Side::A, Side::B}) {
    const auto& run = runs[side_index(side)];
    const auto identity = std::string(side_name(side)) + " · " + run.identity;
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::PushID(static_cast<int>(side));
    if (compact) {
      ImGui::Text("%s · %s · %s", side_name(side), run.policy_name.c_str(), run.scenario_id.c_str());
      field_help((identity + " · " + run.saved + "\n" + run.layers + "\n" + run.folder_path).c_str());
    } else {
      ui::saved_identity(identity, run.saved, run.folder_path);
      field_help((run.layers + "\n" + run.folder_path).c_str());
    }
    ImGui::TableNextColumn();
    for (auto [label, action, help] :
         {std::tuple{"Results", CardAction::Results, "Read this run's report."},
          {"Recorded inputs", CardAction::Inputs, "Inspect the recorded settings for this run."},
          {"Run files", CardAction::Files, "Inspect the contents of this run folder."}}) {
      if (action != CardAction::Results && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x +
                                                   ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x <
                                               ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
        ImGui::SameLine();
      if (ui::link(label)) {
        side_notice(ctx, side);
        session.request(side, action);
      }
      ImGui::SetItemTooltip("%s", help);
    }
    if (side == Side::B && ctx.navigation) {
      ui::same_line_if_fits("Choose another Candidate B...");
      if (ui::link("Choose another Candidate B...")) session.request(side, CardAction::Replace);
      field_help("Keep Baseline A and choose a replacement for Candidate B.");
    }
    ImGui::PopID();
  }
  ImGui::EndTable();
}

void ComparePanel::banner_list(PanelContext& ctx, CompareSession& session) {
  const auto& r = *session.report();

  const auto& v = r.verdict;
  const auto worlds = v.crn ? "Matching" : v.truth_a && v.truth_b ? "Different" : "Fingerprint unavailable";
  std::string names;
  std::size_t radar_settings = 0;
  for (const auto& difference : r.keys) {
    if (policy_setting(difference)) continue;
    if (radar_settings++) names += ", ";
    names += setting_name(ctx.str, difference.path);
  }
  std::string outside;
  if (radar_settings)
    outside = count_text(radar_settings, "radar and scenario setting differs", "radar and scenario settings differ") +
              " (" + names + ")";
  if (!r.build.empty()) {
    if (!outside.empty()) outside += " · ";
    outside += count_text(r.build.size(), "build setting differs", "build settings differ");
  }
  std::string summary = "Comparison checks";
  if (!checks_open_) {
    summary += " · Simulated worlds: " + std::string(worlds);
    if (!r.search.reason.empty()) summary += " · Search share: " + r.search.status;
    if (r.same_folder) summary += " · Same folder on both sides";
    if (v.policy_only && outside.empty()) {
      const bool dispatch_only = r.role_changes[0] == "Same" && r.role_changes[2] == "Same" &&
                                 r.runs[0].dispatch != r.runs[1].dispatch &&
                                 r.keys.size() == 1 && r.keys.front().path == "policy.plugins";
      summary += dispatch_only ? " · Differs: Job dispatch (L2)" : " · Only policy settings differ";
    }
    if (radar_settings) {
      summary += " · " + count_text(radar_settings, "radar and scenario setting differs", "radar and scenario settings differ");
      if (radar_settings == 1) summary += " (" + names + ")";
    }
    if (v.static_table_differs) summary += " · Requested periods: Different";
    if (!r.build.empty()) summary += " · " + count_text(r.build.size(), "build setting differs", "build settings differ");
    else if (v.different_build) summary += " · Builds: Different";
    if (v.decovh_differs) summary += " · Scheduling overhead: Different";
  }
  const bool compact = tab_ == CompareTab::TIME && ImGui::GetFontSize() > 20.f;
  const float start_x = ImGui::GetCursorScreenPos().x;
  float check_offset = 0.f;
  if (ImGui::BeginTable("##qualification_controls", compact ? 3 : 2, ImGuiTableFlags_SizingStretchProp)) {
    if (compact)
      ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthFixed,
          ImGui::CalcTextSize("Show in other workspaces   A   B").x + 3 * ImGui::GetFrameHeight());
    ImGui::TableSetupColumn("Information", ImGuiTableColumnFlags_WidthFixed,
                            ImGui::CalcTextSize("Run information").x + 2.f * ImGui::GetFrameHeight());
    ImGui::TableSetupColumn("Checks", ImGuiTableColumnFlags_WidthStretch);
    if (compact) {
      ImGui::TableNextColumn();
      source_controls(ctx, session);
    }
    ImGui::TableNextColumn();
    ImGui::SetNextItemOpen(info_);
    info_ = ui::disclosure("Run information");
    tip(ctx.str, K("compare.tip.card.details"));
    ImGui::TableNextColumn();
    check_offset = ImGui::GetCursorScreenPos().x - start_x;
    ImGui::SetNextItemOpen(checks_open_);
    checks_open_ = ui::disclosure((summary + "###checks").c_str());
    tip(ctx.str, K("compare.tip.check.title"));
    ImGui::EndTable();
  }
  if (info_ && begin_identity_table("##run_information")) {
    const auto& runs = r.runs;
    identity_row("", "Baseline A", "Candidate B");
    identity_row("Scenario", runs[0].scenario_id, runs[1].scenario_id);
    identity_row("Policy", runs[0].policy_name, runs[1].policy_name);
    const std::array roles{ctx.str.tr("editor_panels.policy.slot_l1"), ctx.str.tr("editor_panels.policy.slot_l2"), ctx.str.tr("editor_panels.policy.slot_l3")};
    for (int i = 0; i < 3; ++i) identity_row(roles[i], runs[0].owners[i], runs[1].owners[i]);
    identity_row("Seed", runs[0].master_seed, runs[1].master_seed);
    identity_row("Run number", std::to_string(runs[0].run_index), std::to_string(runs[1].run_index));
    identity_row("Run folder", runs[0].folder_path, runs[1].folder_path, true);
    identity_row("Run ID", runs[0].run_id, runs[1].run_id);
    identity_row("Recording level", runs[0].level, runs[1].level);
    identity_row("Run status", variant_text(runs[0].status).name, variant_text(runs[1].status).name);
    const auto fingerprint_row = [&](const char* name, const std::string& a, const std::string& b) {
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(name);
      if (a != b) { ui::same_line_if_fits("Differs"); ImGui::TextDisabled("Differs"); field_help("A and B differ here."); }
      ImGui::PushID(name);
      for (int i = 0; i < 2; ++i) {
        ImGui::TableNextColumn();
        const auto& value = i ? b : a;
        if (value.size() < 12 || value.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
          ImGui::TextUnformatted("Unavailable");
          field_help("This run did not record a fingerprint.");
          continue;
        }
        ImGui::PushID(i);
        const auto keep = fingerprint_length(a, b, 12);
        const auto label = value.substr(0, keep) + (value.size() > keep ? "…" : "") +
                           (i ? a == b ? " (same as A)" : " (differs from A)" : "");
        if (ui::link(label.c_str())) copy_selected(ctx, value);
        field_help((value + "\nCopy the full fingerprint.").c_str());
        ImGui::PopID();
      }
      ImGui::PopID();
    };
    ImGui::TableNextColumn();
    const bool exact = ui::exact_values();
    ImGui::TableNextColumn();
    ImGui::TableNextColumn();
    if (exact) {
      fingerprint_row("Result hash", runs[0].result_hash, runs[1].result_hash);
      fingerprint_row("Build", runs[0].build, runs[1].build);
    }
    ImGui::TableNextColumn();
    for (auto side : {Side::A, Side::B}) {
      ImGui::TableNextColumn();
      ImGui::PushID(static_cast<int>(side));
      if (ui::ordinary_action("Show run folder in Explorer")) {
        side_notice(ctx, side);
        session.request(side, CardAction::ShowFolder);
      }
      tip(ctx.str, K("compare.tip.card.folder"));
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  for (const auto& b : banners(ctx.str, r)) drawn_banners_.push_back(b.id);
  if (!checks_open_) return;
  {
    ImGui::Indent(check_offset);
    if (ImGui::BeginTable("##checks_table", 2, ImGuiTableFlags_SizingStretchProp)) {
      const auto requested_label = ctx.str.tr("compare.check.requested_deadlines");
      float label_width = 0;
      for (const char* label : {"Simulated worlds", "Search share", "Requested utilization", "Deadlines", requested_label, "Requested periods",
                                "Settings outside the policy", "Builds", "Scheduling overhead", "Results identical", "Linked playback"})
        label_width = std::max(label_width, ImGui::CalcTextSize(label).x);
      ImGui::TableSetupColumn("Check", ImGuiTableColumnFlags_WidthFixed, label_width);
      ImGui::TableSetupColumn("Result", ImGuiTableColumnFlags_WidthStretch);
      const auto check = [](const char* name, const std::string& value) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(name);
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", value.c_str());
      };
      check("Simulated worlds", worlds);
      if (v.truth_a || v.truth_b) {
        ImGui::PushID("world");
        ui::same_line_if_fits("Exact values");
        if (ui::exact_values()) for (auto side : {Side::A, Side::B}) {
          const auto& hash = side == Side::A ? v.truth_a : v.truth_b;
          const auto label = std::string(side_name(side)) + "  " + hash.value_or("Unavailable");
          if (hash) {
            if (ui::link(label.c_str())) copy_selected(ctx, *hash);
            field_help("Copy the full simulated-world fingerprint.");
          } else ImGui::TextWrapped("%s", label.c_str());
        }
        ImGui::PopID();
      }
      check("Search share", r.search.conclusion());
      field_help(ctx.str.tr("compare.overview.search_tip"));
      check("Deadlines", r.deadlines.conclusion());
      field_help(ctx.str.tr("compare.overview.gate_tip"));
      if (r.requested_deadlines.conclusion() != r.deadlines.conclusion())
        check(requested_label, r.requested_deadlines.conclusion());
      check("Requested utilization", r.utilization.conclusion());
      field_help(ctx.str.tr("compare.overview.utilization_tip"));
      if (v.static_table_differs) check("Requested periods", "Different");
      if (outside.empty()) check("Settings outside the policy", "None differ");
      else {
        check("Settings outside the policy", outside);
        ui::same_line_if_fits("Show in Input differences");
        if (ui::link("Show in Input differences")) {
          if (ctx.navigation) ctx.navigation->remember_location();
          pending_tab_ = CompareTab::KEYS;
        }
      }
      if (v.different_build) {
        auto config = std::find_if(r.build.begin(), r.build.end(), [](const auto& x) { return x.field == "build.config"; });
        std::string value = config == r.build.end() ? "Different builds" :
            "A " + input_value_text(config->a, Side::A) + ", B " + input_value_text(config->b, Side::B);
        check("Builds", "Different. " + value + ". Measured overhead times are not comparable.");
      }
      if (v.decovh_differs) {
        for (const auto& d : r.keys) if (d.path == "models.MDL-RRM-DECOVH-v1")
          check("Scheduling overhead", "A " + input_value_text(d.a, Side::A) + ", B " + input_value_text(d.b, Side::B));
      }
      if (v.bit_exact) {
        check("Results identical", "Yes (result hashes match)");
        field_help("The recorded result hashes match and the compared settings agree. The simulated-world fingerprint is checked separately.");
      }
      const auto reason = time_axis_text(ctx.str, r, session.axis_phase(), session.axis_error_side(), session.axis_error());
      check("Linked playback", reason.empty() ? "Available" : reason);
      ImGui::EndTable();
    }
    ImGui::Unindent(check_offset);
  }
}

void ComparePanel::copy_selected(PanelContext& ctx, const std::string& value) {
  ctx.actions.copy_text(value);
  copy_feedback_ = "Copied: " + value;
  copy_feedback_until_ = ctx.vm.wall_us + 4'000'000;
}
void ComparePanel::copy_button(PanelContext& ctx) {
  const bool available = chosen_cell_ && !chosen_copy_.empty();
  ImGui::BeginDisabled(!available);
  if (ui::ordinary_action("Copy exact value")) copy_selected(ctx, chosen_copy_);
  ImGui::EndDisabled();
  ui::hover_reason(available ? "Copy the selected cell at its recorded precision." : "Select a row first.");
}

void ComparePanel::keys_tab(PanelContext& ctx, const CompareReport& r) {
  const auto& s = ctx.str;
  const bool dispatch_only = r.keys.size() == 1 && r.keys.front().path == "policy.plugins" && r.build.empty() &&
      r.role_changes[0] == "Same" && r.role_changes[2] == "Same" && r.runs[0].dispatch != r.runs[1].dispatch;
  if (ImGui::BeginTable("##role_owners", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame)) {
    for (const char* label : {"Policy layer", "Baseline A", "Candidate B", "Change"}) ImGui::TableSetupColumn(label);
    ImGui::TableHeadersRow();
    const std::array layers{ctx.str.tr("editor_panels.policy.slot_l1"), ctx.str.tr("editor_panels.policy.slot_l2"), ctx.str.tr("editor_panels.policy.slot_l3")};
    for (int i = 0; i < 3; ++i) {
      std::string changes;
      for (const auto& [recorded, key] : {std::pair{"Same", "same"}, {"Owner changed", "owner"},
          {"Variant changed", "variant"}, {"Parameters changed", "params"}, {"Class dwell counts changed", "dwells"},
          {"Owned roles changed", "layers"},
          {"Interface changed", "interface"}, {"Subscriptions changed", "events"},
          {"Policy folder changed", "folder"}, {"Ownership unavailable", "unknown"}}) {
        if (r.role_changes[i].find(recorded) == std::string::npos) continue;
        if (!changes.empty()) changes += " · ";
        changes += s.tr("compare.role." + std::string(key));
      }
      const std::array values{layers[i], r.runs[0].owners[i].c_str(), r.runs[1].owners[i].c_str(), changes.c_str()};
      for (int col = 0; col < values.size(); ++col) {
        const char* text = values[col];
        ImGui::TableNextColumn();
        const std::string_view raw(text);
        const char* shown = raw == "No admission plug-in" ? "No admission component" :
            raw == "Ownership unavailable" ? "Unavailable" : text;
        if (dispatch_only && i == 1) {
          const auto& diff = r.keys.front();
          const auto exact = col == 0 ? diff.path : col == 1 ? diff.a.value_or("") :
              col == 2 ? diff.b.value_or("") : changes;
          ImGui::PushID(col);
          cell(shown, exact);
          if (chosen_cell_ == ImGui::GetItemID()) {
            selected_path_ = diff.path;
            raw_a_ = diff.a.value_or("Not set");
            raw_b_ = diff.b.value_or("Not set");
          }
          ImGui::PopID();
        } else ImGui::TextWrapped("%s", shown);
        if (col == 3) field_help("Which aspects of this layer differ between A and B.");
        if (raw == "Unavailable" || raw == "Ownership unavailable")
          ImGui::SetItemTooltip("The run did not record the component information needed for this comparison.");
      }
    }
    ImGui::EndTable();
  }
  if (r.keys.empty() && r.build.empty()) {
    ImGui::TextUnformatted(s.tr("compare.keys.none"));
    return;
  }
  std::string counts;
  const auto count = [&](std::size_t n, const char* name) {
    if (n) { std::string lower(name); lower[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lower[0]))); counts += (counts.empty() ? "" : " · ") + grouped_integer(n) + " " + lower; }
  };
  const auto policy_count = std::count_if(r.keys.begin(), r.keys.end(), policy_setting);
  count(policy_count, s.tr("compare.class.policy"));
  count(r.keys.size() - policy_count, s.tr("compare.class.non_policy"));
  count(r.build.size(), "Build");
  const auto total = r.keys.size() + r.build.size();
  ImGui::TextWrapped("%s %s: %s.", grouped_integer(total).c_str(), total == 1 ? "setting differs" : "settings differ", counts.c_str());
  {
    const float width = ImGui::CalcTextSize("Copy exact value").x + ImGui::CalcTextSize("Copy setting path").x +
        4 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x;
    const float right = ImGui::GetWindowContentRegionMax().x - width;
    if (right > ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetStyle().ItemSpacing.x)
      ImGui::SameLine(right);
    copy_button(ctx);
    ImGui::BeginDisabled(selected_path_.empty());
    ImGui::SameLine();
    if (ui::ordinary_action("Copy setting path")) copy_selected(ctx, selected_path_);
    ImGui::EndDisabled();
    field_help(selected_path_.empty() ? "Select a setting cell first." : "Copy the original recorded path for this setting.");
  }
  ui::status_slot(copy_feedback_);
  const auto exact_record = [&] {
    if (!selected_path_.empty() && ui::exact_values()) {
      ImGui::TextWrapped("Setting path   %s", selected_path_.c_str());
      ImGui::TextWrapped("Baseline A   %s", raw_a_.c_str());
      ImGui::TextWrapped("Candidate B   %s", raw_b_.c_str());
      if (selected_path_ == "policy.plugins")
        ImGui::TextWrapped("These lists include components from every policy layer. Job dispatch (L2): A uses %s. B uses %s.",
                           r.runs[0].dispatch.c_str(), r.runs[1].dispatch.c_str());
    }
  };
  if (dispatch_only) {
    ImGui::TextUnformatted("No other setting differs.");
    exact_record();
    return;
  }
  if (!ImGui::BeginTable("##keys", 4,
                         ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame))
    return;
  for (const auto* name : {"Setting", "Baseline A", "Candidate B", "Difference type"}) ImGui::TableSetupColumn(name);
  headers(s, {K("compare.tip.keys.key"), K("compare.tip.side.a"), K("compare.tip.side.b"), K("compare.tip.keys.class")});
  const auto line = [&](const std::string& path, const std::string& name, const std::string& kind, const std::string& a,
                        const std::string& b, const std::string& sa, const std::string& sb) {
    ImGui::PushID(path.c_str());
    const bool indistinguishable = sa == sb && sa != "Unavailable" && a != b && !a.empty() && !b.empty();
    const auto distinct_value = [&](const std::string& raw, const std::string& shown) {
      return indistinguishable ? raw : shown;
    };
    const std::array labels{name, kind, distinct_value(a, sa), distinct_value(b, sb)};
    const std::array raw{path, kind, a, b};
    for (int i : {0, 2, 3, 1}) {
      ImGui::TableNextColumn();
      ImGui::PushID(i);
      cell(labels[i], raw[i]);
      if (i == 0) {
        if (const auto* tip = s.find("editor_field_tips." + field_key(path))) field_help(tip->en);
        else if (path.starts_with("alg.") || path.starts_with("models.ALG-")) {
          const auto owner = path.starts_with("alg.wb.") || path == "models.ALG-WB-v1" ? "Watson–Blair" :
              path.starts_with("alg.vkb.") || path == "models.ALG-VKB-v1" ? "the Van Keuk–Blackman revisit rule" : "the recorded policy component";
          field_help(("Parameter of " + std::string(owner) + ".").c_str());
        }
        else if (name.starts_with("Recorded setting · ")) field_help(path.c_str());
      }
      if ((i == 1 && kind.ends_with("unavailable")) || (i >= 2 && labels[i] == "Unavailable")) {
        field_help(sa == "Unavailable" && sb == "Unavailable" ? "Neither run recorded a usable value for this setting." :
                   sa == "Unavailable" ? "Baseline A did not record a usable value for this setting." :
                                         "Candidate B did not record a usable value for this setting.");
      } else if (i == 1) field_help(kind.ends_with("world check") ? "The other run marks this input inactive. It is listed here but excluded from the simulated-world check." :
          kind.ends_with("one side only") ? "Only one run explicitly recorded this input." :
          kind == "Policy" ? "A scheduling component or one of its settings differs." :
          kind == "Radar and scenario" ? "The two runs used different non-policy inputs." :
          kind == "Build" ? "The runs used different build settings." : "This field is excluded from the input comparison count.");
      if (i >= 2 && kind == "Build" && labels[i].ends_with("…")) {
        const auto full = input_value_text(raw[i], i == 2 ? Side::A : Side::B);
        field_help(full.c_str());
      } else if (i >= 2) {
        const auto parsed = serial::parse_json(raw[i]);
        if (parsed.ok && parsed.value.is_string()) {
          const auto variant = variant_text(parsed.value.as_string(), path.starts_with("models.") ? path.substr(7) : std::string{});
          if (variant.recognized) field_help(variant.tooltip);
        }
      }
      if (chosen_cell_ == ImGui::GetItemID()) {
        selected_path_ = path;
        raw_a_ = a.empty() ? "Not set" : a;
        raw_b_ = b.empty() ? "Not set" : b;
      }
      ImGui::PopID();
    }
    ImGui::PopID();
  };
  for (const auto& d : r.keys) {
    const bool policy = d.path == "policy.plugins";
    std::string name = d.path;
    std::string a = d.a.value_or(""), b = d.b.value_or("");
    std::string sa = input_value_text(d.a, Side::A), sb = input_value_text(d.b, Side::B);
    if (d.path == "policy.order") {
      name = "Policy delivery order";
      const auto delivery = [](const std::optional<std::string>& raw) {
        if (!raw) return std::string("Not set");
        const auto parsed = serial::parse_json(*raw);
        if (!parsed.ok || !parsed.value.is_array()) return std::string("Unavailable");
        std::string order;
        for (const auto& item : parsed.value.as_array()) if (item.is_string()) {
          if (!order.empty()) order += " → ";
          order += display::component_label(item.as_string(), "Recorded component");
        }
        return order.empty() ? std::string("Default order") : order;
      };
      sa = delivery(d.a);
      sb = delivery(d.b);
    } else if (policy && r.role_changes[0] == "Same" && r.role_changes[2] == "Same" && r.runs[0].dispatch != r.runs[1].dispatch) {
      name = "Job dispatch (L2)";
      sa = r.runs[0].dispatch;
      sb = r.runs[1].dispatch;
    } else if (policy) {
      name = "Scheduling policy";
      sa = r.runs[0].policy_name;
      sb = r.runs[1].policy_name;
    } else {
      name = setting_name(s, d.path);
    }
    if (d.path.ends_with("_us")) {
      const auto seconds = [](std::string& value) {
        Time t{};
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, t);
        if (parsed.ec == std::errc{} && parsed.ptr == end)
          value = setting_duration(t);
      };
      seconds(sa);
      seconds(sb);
    }
    sa = with_setting_unit(d.path, std::move(sa));
    sb = with_setting_unit(d.path, std::move(sb));
    if (d.path.starts_with("models.")) {
      const auto display_variant = [&](const std::optional<std::string>& raw, std::string& shown) {
        if (!raw) return;
        const auto parsed = serial::parse_json(*raw);
        if (parsed.ok && parsed.value.is_string() && !parsed.value.as_string().empty()) {
          const auto& code = parsed.value.as_string();
          const auto variant = variant_text(code, d.path.substr(7));
          if (variant.recognized) shown = variant.name;
          else if (code == "HOLD") shown = "Hold";
        }
      };
      display_variant(d.a, sa);
      display_variant(d.b, sb);
    }
    std::string kind = s.tr(policy_setting(d) ? "compare.class.policy" : "compare.class.non_policy");
    if (sa == "Unavailable" || sb == "Unavailable") kind += " · value unavailable";
    else if (d.one_side()) kind += " · set on one side only";
    if (d.cls == KeyClass::NOT_COUNTED) kind += " · excluded from world check";
    line(d.path, name, kind, a, b, sa, sb);
  }
  for (const auto& d : r.build) {
    const auto a = d.a.value_or(""), b = d.b.value_or("");
    constexpr std::pair<std::string_view, const char*> names[]{
        {"tool.code.commit", "Build commit"}, {"tool.spec_version", "Specification version"},
        {"registry.hash", "Model catalog fingerprint"}, {"build.config", "Build configuration"},
        {"build.msc_full_ver", "Compiler version"}, {"build.windows_sdk", "Windows SDK"},
        {"build.crt_link", "Runtime library linkage"}, {"build.compile_options", "Compiler options"},
        {"build.cmake_version", "CMake version"}, {"build.generator", "Build generator"},
        {"build.exe_sha256", "Executable fingerprint"}};
    const auto field = std::find_if(std::begin(names), std::end(names), [&](const auto& item) { return item.first == d.field; });
    auto sa = input_value_text(d.a, Side::A), sb = input_value_text(d.b, Side::B);
    if (d.field == "build.exe_sha256" || d.field == "registry.hash" || d.field == "tool.code.commit") {
      const auto keep = fingerprint_length(sa, sb, 8);
      for (auto* value : {&sa, &sb})
        if (value->size() > keep && value->find_first_not_of("0123456789abcdefABCDEF") == value->npos)
          *value = value->substr(0, keep) + "…";
    }
    line(d.field, field == std::end(names) ? "Build setting" : field->second, "Build", a, b, sa, sb);
  }
  ImGui::EndTable();
  exact_record();
}
void ComparePanel::summary_tab(PanelContext& ctx, const CompareReport& r) {
  const auto& s = ctx.str;
  if (!r.summary_error.empty()) {
    ImGui::TextWrapped("%s", r.summary_error.c_str());
    return;
  }
  const auto clear_copy = [&] {
    chosen_cell_ = 0;
    chosen_copy_.clear();
  };
  if (ui::tab("At a glance", !all_metrics_, true, ui::TabLevel::Nested) && all_metrics_) {
    all_metrics_ = false;
    clear_copy();
  }
  tip(s, K("compare.tip.overview.glance"));
  if (ui::tab("All metrics", all_metrics_, false, ui::TabLevel::Nested) && !all_metrics_) {
    all_metrics_ = true;
    clear_copy();
  }
  ImGui::SetItemTooltip("Compare every eligible metric and group in the two summaries.");
  if (all_metrics_) {
    ui::same_line_if_fits("Find metric or group                ");
    ui::label_control("Find metric or group");
    ImGui::SetNextItemWidth(12 * ImGui::GetFontSize());
    if (std::exchange(focus_search_, false)) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputTextWithHint("##filter", "e.g. revisit", metric_filter_.data(), metric_filter_.size()))
      clear_copy();
    tip(s, K("compare.tip.view.search"));
  }
  const auto note = std::string("One run per side. No confidence interval is shown.");
  const float copy_width = ImGui::CalcTextSize("Copy exact value").x + 2 * ImGui::GetStyle().FramePadding.x;
  ui::same_line_if_fits((note + "    Copy exact value   ").c_str());
  if (ImGui::BeginTable("##metric_actions", 2, ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_NoSavedSettings)) {
    ImGui::TableSetupColumn("Note", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, copy_width);
    ImGui::TableNextColumn();
    ui::status_slot(copy_feedback_.empty() ? note : copy_feedback_);
    ImGui::SetItemTooltip("At a glance shows four summary metrics. Open All metrics for revisit measurements and use Analyst view there for position errors. For percentages, B − A is in percentage points.");
    ImGui::TableNextColumn();
    copy_button(ctx);
    ImGui::EndTable();
  }
  struct Measurement {
    const SummaryLine& row;
    bool percent, unknown_point, comparable_point;
    std::string label, group, unit;
    std::array<std::string, 2> conditions;
  };
  std::vector<Measurement> measures;
  bool show_group = false;
  std::string first_group;
  const auto collect = [&](const SummaryLine& row) {
    const bool scored = row.metric == "FAIL_FRAC" || row.metric.starts_with("FAIL_F");
    if (!ctx.vm.truth_shown && !scored &&
        (row.e ? !operator_view_shows_metric(static_cast<int>(*row.e)) : operator_view_hides_count(row.metric)))
      return;
    std::string label = metric_meaning(s, row);
    if (row.metric == "RMSE_GRID_POS_M") label = "Grid position RMSE";
    if (row.metric == "JITTER_RMS_US") label = "Primary revisit jitter";
    if (row.metric == "INTERVAL_MEAN_US") label = "Mean primary revisit";
    std::string group = reporting_population(row.group);
    if (first_group.empty()) first_group = group;
    if (group != first_group) show_group = true;
    std::array<std::string, 2> conditions;
    const bool indexed_time = row.e && ((row.metric.starts_with("KM_") && *row.e >= 100 && *row.e <= 109) ||
                                       (row.metric.starts_with("AJ_") && *row.e >= 200 && *row.e <= 249));
    if (indexed_time) {
      const auto point = static_cast<std::size_t>(*row.e % 10);
      if (row.metric.starts_with("AJ_")) {
        constexpr std::array causes{"F0", "F1", "F2A", "F2B", "F3"};
        label += " · " + std::string(outcome_label(s, causes[(*row.e - 200) / 10]));
      }
      for (int i = 0; i < 2; ++i)
        conditions[i] = point < r.runs[i].evaluation_seconds.size() && !r.runs[i].evaluation_seconds[point].empty()
            ? r.runs[i].evaluation_seconds[point] + " s" : "Evaluation time unavailable";
    }
    const bool indexed_quantile = row.metric.size() == 14 && row.metric.starts_with("LATENESS_Q") &&
                                  row.metric[10] >= '0' && row.metric[10] <= '2';
    if (indexed_quantile) {
      for (int i = 0; i < 2; ++i) {
        const auto& raw = r.runs[i].quantiles[row.metric[10] - '0'];
        double q = 0;
        const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), q);
        if (parsed.ec == std::errc{} && parsed.ptr == raw.data() + raw.size() && q >= 0 && q <= 1)
          conditions[i] = "P" + display::shortest_text(q * 100.);
        else
          conditions[i] = "Configured percentile unavailable";
      }
    }
    const bool manoeuvre_threshold = row.metric.starts_with("RMSE_") && row.metric.find("MAN") != row.metric.npos;
    if (manoeuvre_threshold) {
      const auto index = row.metric.find("MAN1_") != row.metric.npos ? 1u : 0u;
      for (int i = 0; i < 2; ++i) {
        const auto& threshold = r.runs[i].manoeuvre_thresholds[index];
        conditions[i] = threshold.empty() ? "Acceleration threshold unavailable" : "Threshold " + threshold + " m/s²";
      }
    }
    if (!conditions[0].empty() && conditions[0] == conditions[1]) {
      if (row.metric.starts_with("LATENESS_Q")) label = "Tracking lateness " + conditions[0];
      else if (indexed_time && !conditions[0].ends_with("unavailable")) label += " at " + conditions[0];
      else label += " · " + conditions[0];
    }
    const auto* filter = metric_filter_.data();
    if (all_metrics_ && *filter && !ImStristr(label.c_str(), nullptr, filter, nullptr) &&
        !ImStristr(row.metric.c_str(), nullptr, filter, nullptr) && !ImStristr(group.c_str(), nullptr, filter, nullptr))
      return;
    const bool percent = row.metric.ends_with("_FRAC");
    const std::string unit = percent ? "%" : metric_unit(s, row);
    const bool unknown_point = (indexed_time || indexed_quantile || manoeuvre_threshold) &&
        (conditions[0].ends_with("unavailable") || conditions[1].ends_with("unavailable"));
    const bool comparable_point = !unknown_point && conditions[0] == conditions[1];
    measures.push_back({row, percent, unknown_point, comparable_point, std::move(label),
                        std::move(group), unit, std::move(conditions)});
  };
  std::array<SummaryLine, 4> missing{};
  if (all_metrics_) {
    for (const auto& row : r.summary) collect(row);
  } else {
    for (size_t i = 0; i < missing.size(); ++i) {
      const auto& metric = overview_metrics[i];
      const auto it = std::find_if(r.summary.begin(), r.summary.end(),
                                   [&](const auto& row) { return row.metric == metric.token && row.group == "ALL"; });
      if (it != r.summary.end()) {
        collect(*it);
      } else {
        missing[i].metric = metric.token;
        missing[i].group = "ALL";
        collect(missing[i]);
      }
    }
  }
  if (first_group.empty()) {
    ImGui::TextUnformatted("This run recorded no eligible metric values for this viewpoint.");
    return;
  }
  if (all_metrics_ && !show_group) ImGui::Text("Group: %s", first_group.c_str());
  const bool large_text = ImGui::GetFontSize() > 20.f;
  const float height = large_text ? 0.f : ui::table_height(std::max(1, static_cast<int>(measures.size())));
  if (!ImGui::BeginTable("##metrics", (show_group ? 7 : 6) + (all_metrics_ ? 1 : 0),
                         ImGuiTableFlags_RowBg | (large_text ? 0 : ImGuiTableFlags_ScrollY) | ImGuiTableFlags_BordersInnerV |
                             ImGuiTableFlags_SizingStretchProp,
                         {0, height}))
    return;
  const std::array names{"Metric", "Group", "Statistic", "Unit", "A", "B", (!r.verdict.crn && r.verdict.truth_a && r.verdict.truth_b) ? "B − A (different worlds)" : "B − A", "How to read it"};
  const std::array samples{"", "Group", "Other statistic", "weighted count", "Unavailable", "Unavailable",
                           "−0.00002 beamwidths", ""};
  for (int i = 0; i < 8; ++i) {
    if ((i == 1 && !show_group) || (i == 2 && !all_metrics_)) continue;
    if (i == 0 || i == 7) ImGui::TableSetupColumn(names[i], ImGuiTableColumnFlags_WidthStretch, i == 0 ? 2.f : 1.f);
    else ImGui::TableSetupColumn(names[i], ImGuiTableColumnFlags_WidthFixed,
        std::max(ImGui::CalcTextSize(samples[i]).x, ImGui::CalcTextSize(names[i]).x));
  }
  ImGui::TableSetupScrollFreeze(0, 1);
  constexpr std::array hints{K("compare.tip.summary.metric"), K("compare.tip.summary.group"),
                             K("compare.tip.summary.statistic"), K("compare.tip.summary.unit"),
                             K("compare.tip.side.a"), K("compare.tip.side.b"),
                             K("compare.tip.summary.delta"), K("compare.tip.overview.direction")};
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (int i = 0; i < static_cast<int>(hints.size()); ++i) {
    if ((i == 1 && !show_group) || (i == 2 && !all_metrics_)) continue;
    ImGui::TableNextColumn();
    ImGui::TableHeader(ImGui::TableGetColumnName());
    tip(s, hints[i]);
  }
  if (measures.empty()) {
    ImGui::TableNextColumn();
    ImGui::TextUnformatted("No matching metrics.");
  }

  for (auto& [row, percent, unknown_point, comparable_point, label, group, unit, conditions] : measures) {
    ImGui::PushID(&row);
    const auto output = [&](int i, const std::string& val, const std::string& exact) {
      ImGui::TableNextColumn();
      ImGui::PushID(i);
      cell(val, exact, i >= 3 && i <= 5);
      ImGui::PopID();
    };
    const auto& check = r.check_for(row.e.value_or(0));
    output(0, label, row.metric);
    auto definition = metric_tooltip(s, row);
    if (!check.reason.empty()) definition += " " + check.conclusion();
    field_help(definition.c_str());
    if (show_group) output(1, group, row.group);
    if (all_metrics_) {
      const auto percentile = conditions[0] != conditions[1] ? std::string_view("Per-run percentiles") :
          std::string_view(conditions[0]);
      const auto stat = display::summary_statistic(row.metric, row.form, label, percentile);
      output(7, stat, row.form);
      if (stat == "Share") field_help(row.form == "MEAN" ? "Share of the measured run duration spent in this antenna activity." :
                            "Pooled over the whole run: the total numerator divided by the total denominator.");
    }
    output(2, unit, unit);
    const auto values = display::summary_comparison(row.metric, row.form, row.a.value_or(""),
        row.b.value_or(""), row.delta, unit, percent);
    const auto missing_side = [&](int index) {
      const auto& value = index == 0 ? row.a : row.b;
      const auto& samples = index == 0 ? row.n_a : row.n_b;
      const std::string side = index == 0 ? "Baseline A" : "Candidate B";
      if (!value) return missing_readout(side + " has no row for this metric and group in summary.csv.");
      if (samples == 0) return missing_readout(side + " recorded no samples for this measurement.");
      return missing_readout(side + " recorded no numeric value for this measurement.");
    };
    for (int i = 0; i < 3; ++i) {
      if (!all_metrics_ && (!row.a || row.a->empty() || !row.b || row.b->empty() ||
                            (!r.verdict.crn && r.verdict.truth_a && r.verdict.truth_b))) {
        const auto worlds = missing_readout("Not shown: the two runs simulate different worlds. See All metrics for their individual values.");
        output(i + 3, worlds.value, "");
        field_help(!row.a || row.a->empty() ? missing_side(0).hint.c_str() :
                   !row.b || row.b->empty() ? missing_side(1).hint.c_str() : worlds.hint.c_str());
        continue;
      }
      const auto& v = i == 0 ? row.a : i == 1 ? row.b : std::optional{row.delta};
      MissingReadout readout;
      if (!v || v->empty()) {
        if (i < 2) readout = missing_side(i);
        else if (!row.a || row.a->empty()) readout = missing_side(0);
        else if (!row.b || row.b->empty()) readout = missing_side(1);
        else readout = missing_readout("A difference requires two finite numeric values.");
      }
      std::string shown = v && !v->empty() ? values[i] : readout.value;
      if (v && !v->empty()) {
        if (i < 2 && conditions[0] != conditions[1] && !conditions[i].empty()) shown += " (" + conditions[i] + ")";
        if (i == 2 && !comparable_point) shown = unknown_point ? "Evaluation point unavailable" : "Different evaluation points";
      }
      output(i + 3, shown, i == 2 && !comparable_point ? "" : v.value_or(""));
      if (i == 2 && !comparable_point) {
        ImGui::SetItemTooltip("A difference requires the same recorded time or percentile on both sides.");
      } else if (v && !v->empty()) {
        if (i == 2) ImGui::SetItemTooltip("Exact difference: %s", v->c_str());
        else field_help("Select this measurement to copy its exact recorded value.");
      } else
        field_help(readout.hint.c_str());
    }
    ImGui::TableNextColumn();
    const auto direction = metric_direction(row, check);
    ImGui::TextWrapped("%s", direction.data());
    field_help(!check.reason.empty() ? check.reason.c_str() : direction == "Descriptive" ? "Describes the load or the pacing; neither direction is better by itself." :
        direction == "—" ? "No direction is stated for this metric." : "Interpret the difference under comparable inputs.");
    ImGui::PopID();
  }
  ImGui::EndTable();
}

void ComparePanel::targets_tab(PanelContext& ctx, const CompareReport& r) {
  const auto& s = ctx.str;
  if (!r.target_error.empty()) {
    for (auto side : {Side::A, Side::B}) {
      const auto& run = r.runs[side_index(side)];
      if (run.outcomes_error.empty()) continue;
      ImGui::PushID(static_cast<int>(side));
      ImGui::TextWrapped("%s target outcomes could not be read.", side_name(side));
      if (run.outcomes_error == "targets.csv:1: the column headings do not match this recording format")
        ImGui::TextWrapped("%s's targets.csv has column headings (its first line) that this version of PHAROS does not read.",
                           side == Side::A ? "A" : "B");
      else ImGui::TextWrapped("%s", run.outcomes_error.c_str());
      ImGui::TextWrapped("Metric differences and Input differences are still available. Run %s again with this version to compare target pairs.", side == Side::A ? "A" : "B");
      if (ctx.vm.compare && ui::ordinary_action("Show targets.csv in Explorer")) {
        side_notice(ctx, side);
        ctx.vm.compare->request(side, CardAction::ShowOutcomesFile);
      }
      ImGui::SetItemTooltip("Select this side's recorded target outcomes file in its run folder.");
      ImGui::PopID();
    }
    return;
  }
  const auto& t = r.targets;
  const auto target_name = [&](const TargetLine& l) {
    for (const auto& run : r.runs) {
      const auto name = run.target_names.find(l.target_id);
      if (name != run.target_names.end()) return target_label(l.target_id, name->second);
    }
    return target_label(l.target_id);
  };
  const auto failed = [](const auto& x) { return x && x->state == "FAILED"; };
  const auto differs = [](const TargetLine& x) { return !x.a || !x.b || x.a->state != x.b->state; };
  constexpr std::array categories{"All", "Ended without scored failure in both", "Failed in A only", "Failed in B only",
      "Failed in both", "Not counted", "Outcome differs", "Failed in A or B"};
  const auto accepts = [&](int filter, const TargetLine& l) {
    const bool a = failed(l.a), b = failed(l.b);
    switch (filter) {
      case 1: return l.counted && !a && !b;
      case 2: return l.counted && a && !b;
      case 3: return l.counted && !a && b;
      case 4: return l.counted && a && b;
      case 5: return !l.counted;
      case 6: return differs(l);
      case 7: return a || b;
      default: return true;
    }
  };
  std::array<std::size_t, categories.size()> totals{};
  std::size_t failed_a = 0, failed_b = 0;
  for (const auto& l : t.lines) {
    failed_a += failed(l.a);
    failed_b += failed(l.b);
    for (int i = 0; i < categories.size(); ++i) totals[i] += accepts(i, l);
  }
  if (outcome_filter_ < 0) outcome_filter_ = totals[6] ? 6 : 7;
  const auto difference = totals[6] ? "Outcome differs in " + count_text(totals[6], "target", "targets") :
                                      "No target's outcome differs.";
  ImGui::Text("Failed: A %s, B %s · %s", grouped_integer(failed_a).c_str(), grouped_integer(failed_b).c_str(), difference.c_str());
  auto category = [&](int i) { return std::string(categories[i]) + " (" + grouped_integer(totals[i]) + ")"; };
  const auto reset = [&] { selected_pair_.reset(); chosen_copy_.clear(); };
  ui::label_control("Outcome");
  ImGui::SetNextItemWidth(ImGui::CalcTextSize("Ended without scored failure in both (9999)").x + ImGui::GetFrameHeight());
  if (ui::value_combo("##Outcome", category(outcome_filter_).c_str())) {
    for (int i : {7, 6, 2, 3, 4, 1, 5, 0}) {
      if (ImGui::Selectable(category(i).c_str(), outcome_filter_ == i)) {
        outcome_filter_ = i;
        reset();
      }
      if (i == 5) field_help("At least one run has no scored endpoint for this target.");
    }
    ImGui::EndCombo();
  }
  tip(s, K("compare.tip.targets.counts"));
  ui::same_line_if_fits("Find target  e.g. ac-8");
  ui::label_control("Find target");
  ImGui::SetNextItemWidth(12 * ImGui::GetFontSize());
  if (std::exchange(focus_search_, false)) ImGui::SetKeyboardFocusHere();
  if (ImGui::InputTextWithHint("##Target ID", "e.g. ac-8", id_filter_.data(), id_filter_.size())) reset();
  field_help("Find a target by its recorded name or numeric ID.");
  const auto matches = [&](const TargetLine& l) {
    return accepts(outcome_filter_, l) && (id_filter_[0] == '\0' || ImStristr(target_name(l).c_str(), nullptr, id_filter_.data(), nullptr));
  };
  const auto visible = std::count_if(t.lines.begin(), t.lines.end(), matches);
  const auto cause = [&](const auto& record) -> std::string {
    return record && record->state == "FAILED" ? std::string(outcome_label(s, record->cause)) : "—";
  };
  const float width = ImGui::GetContentRegionAvail().x;
  const float cause_width = ImGui::CalcTextSize("Never confirmed").x;
  const float table_width = std::max(width * .58f, std::min(width * .70f, 4.f * cause_width + ImGui::CalcTextSize("ac-100 (65636)").x));
  if (ImGui::BeginChild("##pair_list", {table_width, 0})) {
    if (!visible) ImGui::TextUnformatted("No matching targets.");
    else if (ImGui::BeginTable("##targets", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp, {0,-1.f})) {
      ui::table_column("Target", false, "ac-100 (65636)");
      for (auto side : {"A", "B"}) {
        ui::table_column((std::string(side) + " outcome").c_str(), true);
        ui::table_column((std::string(side) + " cause").c_str(), false, "Never confirmed");
      }
      ImGui::TableSetupScrollFreeze(0, 1);
      headers(s, {K("compare.tip.targets.target"), K("compare.tip.targets.state"), K("compare.tip.targets.cause"),
                  K("compare.tip.targets.state"), K("compare.tip.targets.cause")});
      for (const auto& l : t.lines) {
        if (!matches(l)) continue;
        ImGui::TableNextColumn();
        const auto label = target_name(l) + "###" + std::to_string(l.target_id);
        if (ui::selected_row(label.c_str(), selected_pair_ == l.target_id)) {
          if (ctx.navigation && selected_pair_ != l.target_id) ctx.navigation->remember_location();
          selected_pair_ = l.target_id;
          chosen_copy_ = std::to_string(l.target_id);
          ui::fill_selected_row();
        }
        for (const auto* record : {&l.a, &l.b}) {
          ImGui::TableNextColumn();
          ImGui::TextWrapped("%s", *record ? std::string(outcome_label(s, (*record)->state)).c_str() : "Absent");
          ImGui::TableNextColumn();
          ImGui::TextWrapped("%s", cause(*record).c_str());
        }
      }
      ImGui::EndTable();
    }
  }
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("##pair_outcomes")) {
    const auto it = std::find_if(t.lines.begin(), t.lines.end(), [&](const auto& l) { return selected_pair_ == l.target_id; });
    if (it == t.lines.end()) ImGui::TextDisabled("Select a target to compare its outcomes.");
    else {
      ui::detail_heading("Target", target_name(*it), "Recorded outcomes", "");
      if (begin_identity_table("##outcome")) {
        identity_row("", "Baseline A", "Candidate B");
        const auto show = [&](const char* label, auto value) {
          identity_row(label, it->a ? value(*it->a) : "Absent from A", it->b ? value(*it->b) : "Absent from B");
        };
        show("Outcome", [&](const auto& x) { return std::string(outcome_label(s, x.state)); });
        identity_row("Cause", cause(it->a), cause(it->b));
        show(ctx.str.tr("outcome.decided_at"), [](const auto& x) { return x.time ? time_readout(*x.time) : "Unavailable"; });
        show(ctx.str.tr("outcome.primary_track"), [](const auto& x) { return x.track ? std::to_string(*x.track) : "—"; });
        ImGui::EndTable();
      }
      ui::detail_actions();
      for (auto side : {Side::A, Side::B}) {
        const auto& record = side == Side::A ? it->a : it->b;
        if (!record || !record->time || !r.runs[side_index(side)].replay_available || !ctx.vm.compare) continue;
        if (side == Side::B) ui::same_line_if_fits("Replay B at 999.999 s");
        const auto label = std::string(side == Side::A ? "Replay A at " : "Replay B at ") + time_readout(*record->time);
        if (ui::link(label.c_str())) {
          side_notice(ctx, side);
          std::optional<TrackId> track;
          if (record->track && std::in_range<TrackId>(*record->track)) track = static_cast<TrackId>(*record->track);
          ctx.vm.compare->inspect(side, *record->time, track, it->target_id);
        }
        field_help("Open this recording at the time this target's outcome was decided.");
      }
      if (ui::exact_values() && begin_identity_table("##exact_outcomes")) {
        identity_row("Target ID", std::to_string(it->target_id), std::to_string(it->target_id));
        identity_row("Recorded reason", it->a ? it->a->reason : "—", it->b ? it->b->reason : "—");
        identity_row(ctx.str.tr("outcome.decided_exact"), it->a && it->a->time ? std::to_string(*it->a->time) : "—",
                     it->b && it->b->time ? std::to_string(*it->b->time) : "—");
        ImGui::EndTable();
      }
    }
  }
  ImGui::EndChild();
}
void ComparePanel::time_tab(PanelContext& ctx, CompareSession& s) {
  const Strings& str = ctx.str;
  const CompareReport& r = *s.report();
  const AxisPhase phase = s.axis_phase();
  if (phase != AxisPhase::READY) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(time_axis_text(str, r, phase, s.axis_error_side(), s.axis_error()).c_str());
    ImGui::PopTextWrapPos();
    if (phase == AxisPhase::INDEXING) ImGui::ProgressBar(static_cast<float>(s.axis_progress()), ImVec2(-1.0f, 0.0f));
    return;
  }
  clock_controls(ctx, s);
  linked_.controls(ctx, s);
  const float line = ImGui::GetTextLineHeightWithSpacing();
  const float room = ImGui::GetContentRegionAvail().y;
  const bool detail = linked_.details;
  const float gap = std::max(1.f, ctx.scale);
  const float width = ImGui::GetContentRegionAvail().x;
  auto& fraction = linked_.list_width_fraction[linked_.settings.view];
  const float usable = std::max(2.f, width - gap);
  float plot_width = detail ? std::floor(fraction * usable) : width;
  float detail_width = usable - plot_width;
  if (detail) {
    const auto origin = ImGui::GetCursorScreenPos();
    const ImRect handle({origin.x + plot_width, origin.y},
                        {origin.x + plot_width + gap, origin.y + std::max(line, room)});
    const float minimum_width = std::min(12.f * ImGui::GetFontSize(), usable * .4f);
    ImGui::SplitterBehavior(handle, ImGui::GetID("##linked_record_split"), ImGuiAxis_X, &plot_width,
                            &detail_width, minimum_width, minimum_width, ImGui::GetStyle().ItemSpacing.x * .5f);
    fraction = plot_width / usable;
  }
  const bool maps = linked_.settings.view == 1;
  if (ImGui::BeginChild("##playback_rows", {plot_width, std::max(line, room)})) {
    const auto space = ImGui::GetContentRegionAvail();
    const float row_w = maps ? std::floor((space.x - ImGui::GetStyle().ItemSpacing.x) / 2) : 0.f;
    const float half = std::floor((space.y - ImGui::GetStyle().ItemSpacing.y) / 2);
    for (auto side : {Side::A, Side::B}) {
      float row_h = maps ? space.y : half;
      if (linked_.settings.view == 0 && !linked_.rows[side_index(side)].queue) {
        const auto mode = linked_.settings.timeline.rows;
        const auto* selected = s.view(side).selection;
        const auto lanes = mode == GanttRows::KIND ? 7u : mode == GanttRows::TRACK && selected ?
            std::max<std::size_t>(1, selected->tracks.size()) : 1u;
        const float lane_height = gantt::lane_height(ImGui::GetTextLineHeight(), ctx.scale) +
            (mode == GanttRows::TRACK ? std::round(9.f * ctx.scale) : 0.f);
        if (mode == GanttRows::KIND) {
          // Heading, queue / bar readout, and the shared timeline's time axis.
          const float axis = line + 8.f * ctx.scale;
          const bool compact = ImGui::GetFontSize() > 20.f &&
              s.view(side).t_disp_us == s.t_disp(ctx.vm.wall_us);
          const float header = (compact ? line : 2.f * line) + axis;
          const auto visible = std::clamp(std::floor((half - header) / lane_height), 1.f, static_cast<float>(lanes));
          row_h = std::min(half, header + visible * lane_height);
          if (visible < lanes) ImGui::SetNextWindowContentSize({0.f, header + lanes * lane_height});
        } else
          row_h = std::min(half, 2 * ImGui::GetFrameHeightWithSpacing() + line + lanes * lane_height +
                                 ImGui::GetStyle().ItemSpacing.y);
      }
      if (maps && side == Side::B) ImGui::SameLine();
      ImGui::PushID(static_cast<int>(side));
      if (ImGui::BeginChild("##row", {row_w, std::max(line, row_h)})) {
        const auto& vm = s.view(side);
        const auto& run = r.runs[side_index(side)];
        if (linked_.settings.view != 1) {
          ImGui::Text("%s · %s", side_name(side), run.policy_name.c_str());
          tip(str, K("compare.tip.time.run_line"));
        }
        if (!maps && vm.t_disp_us < s.t_disp(ctx.vm.wall_us)) {
          ImGui::SameLine();
          ImGui::Text("Held at %s", time_readout(vm.t_disp_us).c_str());
          tip(str, K("compare.tip.view.held"));
        }
        PlaybackActions actions(s, side, ctx.actions);
        if (linked_.settings.view == 0 && ImGui::GetFontSize() > 20.f &&
            linked_.settings.timeline.rows == GanttRows::KIND && vm.t_disp_us == s.t_disp(ctx.vm.wall_us))
          ui::same_line_if_fits("Queued jobs (999)      Bars: beam time per 100 ms");
        PanelContext row{vm, str, actions, ScreenId::COMPARE, ctx.scale, false, ctx.theme};
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) linked_.active = side;
        linked_.draw(row, s, side, *this);
        // The map footer identifies the viewpoint beside its evidence.
        ++subs_drawn_;
      }
      ImGui::EndChild();
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  if (detail) {
    ImGui::SameLine(0.f, gap);
    if (ImGui::BeginChild("##pair_record", {detail_width, std::max(line, room)}, ImGuiChildFlags_AlwaysUseWindowPadding)) {
      PanelContext source{s.view(linked_.active), ctx.str, ctx.actions, ScreenId::COMPARE, ctx.scale, false, ctx.theme};
      linked_.draw_detail(source);
    }
    ImGui::EndChild();
  }
}

void ComparePanel::clock_controls(PanelContext& ctx, CompareSession& s) {
  replay::draw_linked_transport(s, ctx.str, ctx.vm.wall_us, time_error_,
                                s.index(Side::A)->t_end(), s.index(Side::B)->t_end());
}

// ------------------------------------------------------------------------------------------------- shortcuts

bool ComparePanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  if (((tab_ == CompareTab::SUMMARY && all_metrics_) || (tab_ == CompareTab::TARGETS && !outcome_side_)) &&
      k == PanelShortcut::FILTER && ctx.vm.compare && ctx.vm.compare->report()) {
    const auto& r = *ctx.vm.compare->report();
    if (tab_ == CompareTab::SUMMARY ? !r.summary_error.empty() : !r.target_error.empty()) return false;
    focus_search_ = true;
    return true;
  }
  if (tab_ == CompareTab::TIME && ctx.vm.compare) return linked_.shortcut(k, ctx, *ctx.vm.compare);
  if (k != PanelShortcut::COPY) return false;
  const std::string& text = chosen_copy_;
  if (text.empty()) return false;
  copy_selected(ctx, text);
  return true;
}

}  // namespace sim::gui::compare

namespace sim::gui::panels {

std::unique_ptr<Panel> make_compare_panel() { return std::make_unique<compare::ComparePanel>(); }

}  // namespace sim::gui::panels
