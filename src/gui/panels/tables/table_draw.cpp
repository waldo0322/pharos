// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/tables/table_draw.hpp"

#include "gui/display/draw/text_cell.hpp"

namespace sim::gui::tables {

namespace {

int resize_callback(ImGuiInputTextCallbackData* data) {
  if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
    auto* s = static_cast<std::string*>(data->UserData);
    s->resize(static_cast<std::size_t>(data->BufTextLen));
    data->Buf = s->data();
  }
  return 0;
}

}  // namespace

bool choice_combo(const char* id, std::string& value, std::span<const std::string> choices, const char* all_text,
                  float width_px) {
  bool changed = false;
  ImGui::SetNextItemWidth(width_px);
  if (ui::value_combo(id, value.empty() ? all_text : variant_cell(value).c_str())) {
    if (ImGui::Selectable(all_text, value.empty())) {
      changed = !value.empty();
      value.clear();
    }
    for (const std::string& c : choices) {
      if (ImGui::Selectable(variant_cell(c).c_str(), c == value)) {
        changed = changed || c != value;
        value = c;
      }
    }
    ImGui::EndCombo();
  }
  return changed;
}

bool index_combo(const char* id, int& index, std::span<const char* const> labels, float width_px) {
  bool changed = false;
  ImGui::SetNextItemWidth(width_px);
  const int n = static_cast<int>(labels.size());
  const char* shown = index >= 0 && index < n ? labels[static_cast<std::size_t>(index)] : "";
  if (ui::value_combo(id, shown)) {
    for (int i = 0; i < n; ++i) {
      if (ImGui::Selectable(labels[static_cast<std::size_t>(i)], i == index)) {
        changed = changed || i != index;
        index = i;
      }
    }
    ImGui::EndCombo();
  }
  return changed;
}

bool text_box(const char* id, std::string& text, const char* hint, float width_px, bool* entered) {
  ImGui::SetNextItemWidth(width_px);
  if (text.capacity() < 16) text.reserve(16);
  const std::string before = text;
  const bool enter = ImGui::InputTextWithHint(id, hint, text.data(), text.capacity() + 1,
                                              ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_EnterReturnsTrue,
                                              resize_callback, &text);
  if (entered != nullptr) *entered = enter;
  return text != before;
}

void cell_text(std::string_view text) {
  if (!text.empty()) display::fitted_text(text);
}

FlowRow::FlowRow(float reserve_px)
    : right_(ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - reserve_px) {}

void FlowRow::next(float group_width_px) {
  if (first_) {
    first_ = false;
    return;
  }
  const float x = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
  if (x + group_width_px <= right_) ImGui::SameLine();
}

float FlowRow::labelled(const char* label, float field_px) {
  return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().ItemSpacing.x + field_px;
}

float FlowRow::checkbox(const char* label) {
  return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
}

bool filter_fold(const char* id, std::optional<bool>& user_open, float wide_px) {
  const bool open = user_open.value_or(ImGui::GetContentRegionAvail().x >= wide_px);
  if (ImGui::ArrowButton(id, open ? ImGuiDir_Down : ImGuiDir_Right)) user_open = !open;
  ImGui::SetItemTooltip("%s", open ? "Hide table filters." : "Show table filters.");
  return open;
}

float truth_badge_width(float scale) {
  const float pad = 4.0f * scale;
  return ImGui::CalcTextSize("Analyst view").x + 4.0f * pad + ImGui::GetStyle().ScrollbarSize;
}

float column_width(std::string_view head, std::string_view sample) {
  const float h = ImGui::CalcTextSize(head.data(), head.data() + head.size()).x;
  const float s = ImGui::CalcTextSize(sample.data(), sample.data() + sample.size()).x;
  return (h > s ? h : s) + ImGui::GetFontSize();
}

}  // namespace sim::gui::tables
