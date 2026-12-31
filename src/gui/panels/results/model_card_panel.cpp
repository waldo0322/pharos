// SPDX-License-Identifier: MIT
#include "gui/panels/results/model_card_panel.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/app/widgets.hpp"

#include <algorithm>
#include <utility>

#include <imgui.h>
#include "core/registry/embedded.hpp"

#include "gui/model/screen_id.hpp"
#include "gui/panels/tables/table_common.hpp"
#include "gui/replay/open_checks.hpp"
#include "core/serial/schema.hpp"
#include "log/model_card.hpp"
#include "gui/panels/tables/table_draw.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::results {

namespace {
std::string role_name(const std::string& value) {
  if (value == "INF") return "Infrastructure";
  if (value == "PLAN") return "Experiment planning";
  if (value == "CONTROL") return "Radar control";
  if (value == "EVAL") return "Evaluation";
  if (value == "WORLD") return "Simulated world";
  return value;
}
std::string model_name(const std::vector<std::string>& row, const std::string& policy) {
  if (row[0] == "ALG-EDF-v1" && !policy.empty()) return policy;
  if (row[0] == "MDL-RAD-LINK-v1") return "Radar equation and post-compression SNR";
  if (row[0] == "MDL-RAD-DWELL-v1") return "Dwell length, dwells per look and look interval";
  if (row[0] == "MDL-EVL-LOST-v1") return "Truth-based track loss";
  if (row[0] == "MDL-EVL-SAMPLE-v1") return "Track-loss decision times";
  if (row[0] == "MDL-EVL-STAT-v1") return "Estimates, intervals and paired comparison across runs";
  if (row[0] == "MDL-TGT-AIRRAND-v1") return "Random target maneuvers";
  if (row[0] == "MDL-TGT-AIRSEG-v1") return "Target motion along flight segments";
  if (row[0] == "MDL-RRM-POINTING-v1") return "Beam pointing and gate center";
  if (row[0] == "MDL-RRM-HOSTJOB-v1") return "Release, deadline and dwell count for acquisition, initialization and confirmation jobs";
  return row[1];
}
}
ModelCardPanel::ModelCardPanel(RunFolderSource source) : source_(std::move(source)) {}

void ModelCardPanel::reload(const std::string& folder) {
  blocks_.clear();
  markdown_.clear();

  const std::optional<std::string> md = replay::read_whole_file(replay::path_from_utf8(folder) / "model_card.md");
  const auto dir = replay::path_from_utf8(folder);
  std::error_code ec;
  md_exists_ = std::filesystem::exists(dir / "model_card.md", ec);
  tex_present_ = std::filesystem::exists(dir / "model_card.tex", ec);
  tex_readable_ = tex_present_ && replay::read_whole_file(dir / "model_card.tex").has_value();
  const auto bytes = replay::read_whole_file(dir / "manifest.json");
  auto doc = serial::parse_json(bytes.value_or(""));
  manifest_ready_ = false;
  policy_.clear();
  policy_layers_.clear();
  qualifications_ = run_qualifications(doc.ok ? &doc.value : nullptr, dir);
  if (doc.ok) {
    policy_ = display::policy_identity(doc.value);
    if (!policy_.empty()) {
      RunStatic recorded;
      for (unsigned layer = 0; layer < 3; ++layer) {
        const auto owner = app::campaign::role_owner(doc.value, "L" + std::to_string(layer + 1));
        if (!owner) continue;
        const auto& id = owner->find("alg_id")->as_string();
        auto it = std::find_if(recorded.plugins.begin(), recorded.plugins.end(), [&](const auto& p) { return p.alg_id == id; });
        if (it == recorded.plugins.end()) {
          PluginStatic p;
          p.alg_id = id;
          for (const auto& pg : doc.value.find("plugins")->as_array()) {
            const auto* key = pg.find("alg_id");
            const auto* name = pg.find("short_name");
            if (key && key->is_string() && key->as_string() == id && name && name->is_string()) p.short_name = name->as_string();
          }
          recorded.plugins.push_back(std::move(p));
          it = std::prev(recorded.plugins.end());
        }
        it->layers |= static_cast<std::uint8_t>(1u << layer);
      }
      policy_layers_ = display::policy_layers(recorded);
    }
    static const auto schema = replay::embedded_manifest_schema();
    if (schema && schema->validate(doc.value).ok) {
      try {
        const auto card = log::make_run_card(*bytes, core::registry::embedded::registry_hash_hex(), &*schema);
        manifest_ready_ = true;
        if (!md) blocks_ = parse_model_card(card.md);
      } catch (const log::ModelCardError&) {
        manifest_ready_ = false;
      }
    }
  }
  present_ = md.has_value();
  if (md) { markdown_ = *md; blocks_ = parse_model_card(*md); }
}

void ModelCardPanel::draw(PanelContext& ctx) {
  std::optional<RunFolderRef> ref;
  if ((ctx.read_only_report || shows_run_files(ctx.vm.state)) && source_) ref = source_(ctx);
  if (draw_no_folder(ctx, ref.has_value())) {
    folder_.reset();
    return;
  }
  const bool new_folder = !folder_ || *folder_ != ref->folder;
  if (new_folder) {
    model_id_.clear();
    selected_field_.clear();
    selected_value_.clear();
    feedback_.clear();
  }
  if (watch_.due(ref->folder, ctx.vm.wall_us) || new_folder) reload(ref->folder);
  folder_ = ref->folder;
  ImGui::SeparatorText("Model limitations");
  draw_qualifications(qualifications_);
  if (last_frame_ != ImGui::GetFrameCount() - 1 || ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Enter))
    feedback_.clear();
  last_frame_ = ImGui::GetFrameCount();
  ImGui::SeparatorText("Files");
  auto file = [&](const char* name, bool exists, bool readable) {
    ImGui::Text("%s   %s", name, exists ? (readable ? "Available" : "Unreadable") : "Not created yet");
    if (exists) return;
    ImGui::SameLine();
    ImGui::BeginDisabled(!manifest_ready_);
    const bool create = ImGui::Button((std::string("Create ") + name).c_str());
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::GetIO().NavVisible && ImGui::IsItemFocused()))
      ImGui::SetTooltip("%s", manifest_ready_ ? "Validate the recorded manifest and create this missing output." :
                                                "A readable run manifest with model records is required.");
    if (create) {
      const auto dir = replay::path_from_utf8(*folder_);
      const auto bytes = replay::read_whole_file(dir / "manifest.json");
      if (bytes) {
        const auto result = make_missing_model_card(dir, *bytes, core::registry::embedded::registry_hash_hex(), name);
        feedback_ = result.error;
        if (result.error.empty()) {
          feedback_ = result.written.empty() ? "File already exists." : std::string("Created ") + name + ".";
          if (result.w_registry && !result.written.empty()) {
            feedback_ += " The model list in this PHAROS build differs from the one recorded with this run.";
            feedback_ += std::string_view(name) == "model_card.tex" && present_ ?
                " The TeX card can describe different model versions from model_card.md." :
                " The new card can describe different model versions from the original recording.";
          }
        }
      } else feedback_ = "Cannot read manifest.json.";
      watch_.forget();
    }
  };
  file("model_card.md", md_exists_, present_);
  file("model_card.tex", tex_present_, tex_readable_);

  if (present_) {
    if (ui::ordinary_action("Copy model card (Markdown)")) {
      ctx.actions.copy_text(markdown_);
      feedback_ = "Model card copied.";
    }
    ImGui::SetItemTooltip("Copy the complete recorded Markdown model card.");
  }
  if (blocks_.empty()) { ui::status_slot(feedback_); return; }
  for (const auto& block : blocks_) {   // the card's note on its model table, without the Markdown code marks
    if (block.kind != CardBlock::Kind::TEXT) continue;
    std::string note = block.text;
    std::erase(note, '`');
    ImGui::TextWrapped("%s", note.c_str());
  }
  ui::label_control("Find model");
  if (focus_filter_) { ImGui::SetKeyboardFocusHere(); focus_filter_ = false; }
  tables::text_box("##model_filter", filter_, "model, role or variant", std::min(18 * ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x));
  for (const auto& block : blocks_)
    if (block.kind == CardBlock::Kind::TABLE && block.header.size() >= 4 && block.header[0] == "ID")
      draw_models(block, ctx);
}

void ModelCardPanel::draw_models(const CardBlock& b, PanelContext& ctx) {
  auto matches = [&](const auto& row) {
    if (row.size() < b.header.size() || row.size() < 4) return false;
    const auto variant = variant_text(row[3], row[0]);
    if (row[0] == "ALG-EDF-v1" && !policy_layers_.empty() &&
        (tables::contains_ascii_nocase("Scheduling policy", filter_) || tables::contains_ascii_nocase(policy_layers_, filter_))) return true;
    return tables::contains_ascii_nocase(model_name(row, policy_), filter_) || (variant.recognized && tables::contains_ascii_nocase(variant.name, filter_)) ||
        tables::contains_ascii_nocase(role_name(row[2]), filter_) ||
        std::any_of(row.begin(), row.end(), [&](const auto& cell) { return tables::contains_ascii_nocase(cell, filter_); });
  };
  const auto selected = std::find_if(b.rows.begin(), b.rows.end(), [&](const auto& row) { return matches(row) && row[0] == model_id_; });
  const auto infra = std::count_if(b.rows.begin(), b.rows.end(), [&](const auto& row) { return matches(row) && row[2] == "INF"; });
  ImGui::SameLine();
  ui::status_slot(selected_field_.empty() || !feedback_.starts_with(selected_field_ + " copied:") ? feedback_ : "");
  const int models = static_cast<int>(std::count_if(b.rows.begin(), b.rows.end(), matches) - infra);
  const auto group_id = ImGui::GetID("##infra_rows_visible");
  auto* page_state = ImGui::GetStateStorage();
  const bool expanded = page_state->GetBool(group_id);
  const auto reserve = selected == b.rows.end() ? 0.f :
      std::max(.36f * ImGui::GetContentRegionAvail().y, 3 * ImGui::GetTextLineHeightWithSpacing() + 5 * ui::row_height());
  if (ImGui::BeginTable("##model_list", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY,
      {0, ui::table_height(models + (infra ? 1 : 0) + (expanded ? static_cast<int>(infra) : 0), 1, reserve)})) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ui::table_column("Model", true, "", 0, 2.f);
    ui::table_column("Role", false, "Experiment planning");
    ui::table_column("Variant", true);
    ImGui::TableHeadersRow();
    const bool reveal = reveal_selection(selected == b.rows.end() ? -1 : static_cast<int>(selected - b.rows.begin()));
    for (bool infrastructure : {false, true}) {
      if (infrastructure) {
        if (!infra) break;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        const bool open = ui::disclosure(("Infrastructure (" + grouped_integer(infra) + ")").c_str());
        page_state->SetBool(group_id, open);
        if (!open) break;
      }
      for (const auto& row : b.rows) {
        if (!matches(row) || (row[2] == "INF") != infrastructure) continue;
        ImGui::PushID(row[0].c_str());
        ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
        if (ui::selected_row(model_name(row, policy_).c_str(), row[0] == model_id_)) {
          if (ctx.navigation && row[0] != model_id_) ctx.navigation->remember_location();
          model_id_ = row[0]; selected_field_ = b.header[1]; selected_value_ = row[1];
        }
        if (reveal && row[0] == model_id_) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
        const bool composed = row[0] == "ALG-EDF-v1" && !policy_layers_.empty();
        if (composed) ui::hover_reason(policy_layers_.c_str());
        ImGui::TableNextColumn(); ImGui::TextUnformatted(composed ? "Scheduling policy" : role_name(row[2]).c_str());
        ImGui::TableNextColumn();
        const auto variant = variant_text(row[3], row[0]);
        ImGui::TextWrapped("%s", composed ? policy_layers_.c_str() : variant.recognized ? variant.name : "Other recorded variant");
        if (variant.recognized) ui::hover_reason(variant.tooltip);
        ImGui::PopID();
      }
    }
    ImGui::EndTable();
  }
  const auto detail = std::find_if(b.rows.begin(), b.rows.end(), [&](const auto& row) { return matches(row) && row[0] == model_id_; });
  if (detail == b.rows.end()) { selected_field_.clear(); selected_value_.clear(); return; }
  ImGui::BeginChild("##model_detail");
  const bool composed = (*detail)[0] == "ALG-EDF-v1" && !policy_layers_.empty();
  ui::detail_heading("Model", model_name(*detail, policy_), composed ? "Scheduling policy" : role_name((*detail)[2]));
  ui::detail_actions();
  if (ui::ordinary_action("Copy exact value")) {
    ctx.actions.copy_text(selected_value_);
    feedback_ = selected_field_ + " copied: " + selected_value_;
  }
  const auto hint = "Copy the recorded " + selected_field_ + " of the selected model.";
  ui::hover_reason(hint.c_str());
  if (feedback_.starts_with(selected_field_ + " copied:")) {
    ImGui::SameLine();
    ui::status_slot(feedback_);
  }
  const auto variant = variant_text((*detail)[3], (*detail)[0]);
  if (composed) ImGui::TextWrapped("%s", policy_layers_.c_str());
  else if (variant.recognized) ImGui::TextWrapped("%s", variant.tooltip);
  if (ui::exact_values() && ImGui::BeginTable("##model_fields", 2)) {
    ui::table_column("Field", false, "Approximation bound");
    ui::table_column("Value", true);
    for (std::size_t i = 0; i < b.header.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextColumn();
      if (ui::selected_row(b.header[i].c_str(), selected_field_ == b.header[i])) {
        selected_field_ = b.header[i]; selected_value_ = (*detail)[i];
      }
      ImGui::TableNextColumn(); ImGui::TextWrapped("%s", (*detail)[i].c_str());
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::EndChild();
}

bool ModelCardPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  if (k == PanelShortcut::FILTER && !blocks_.empty()) { focus_filter_ = true; return true; }
  if (k != PanelShortcut::COPY || selected_field_.empty()) return false;
  ctx.actions.copy_text(selected_value_);
  return true;
}

std::unique_ptr<Panel> make_model_card_panel(RunFolderSource source) {
  return std::make_unique<ModelCardPanel>(std::move(source));
}

}  // namespace sim::gui::results

namespace sim::gui::panels {

std::unique_ptr<Panel> make_model_card_panel() {
  return results::make_model_card_panel(results::view_model_run_folder());
}

}  // namespace sim::gui::panels
