// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>

#include "imgui_internal.h"
#include <cmath>

namespace sim::gui::ui {

inline void control_style(ImGuiStyle& st, bool light, float scale) {
  auto& c = st.Colors;
  c[ImGuiCol_Button] = light ? ImVec4(.96f,.97f,.98f,1) : ImVec4(.15f,.17f,.20f,1);
  c[ImGuiCol_ButtonHovered] = light ? ImVec4(0, 0, 0, .08f) : ImVec4(1, 1, 1, .08f);
  c[ImGuiCol_ButtonActive] = c[ImGuiCol_ButtonHovered];
  c[ImGuiCol_TextLink] = light ? ImVec4(.02f,.32f,.54f,1) : ImVec4(.42f,.78f,.99f,1);
  c[ImGuiCol_NavCursor] = c[ImGuiCol_TextLink];
  c[ImGuiCol_PlotHistogram] = c[ImGuiCol_TextLink];
  c[ImGuiCol_HeaderHovered] = c[ImGuiCol_ButtonHovered];
  c[ImGuiCol_Border] = light ? ImVec4(.42f,.44f,.46f,1) : ImVec4(.46f,.49f,.52f,1);
  c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBg];
  c[ImGuiCol_ModalWindowDimBg] = {0,0,0,.50f};
  c[ImGuiCol_Separator] = light ? ImVec4(.50f,.52f,.54f,1) : ImVec4(.44f,.46f,.48f,1);
  st.FramePadding = {8.f * scale, 4.f * scale};
  st.FrameBorderSize = scale;
  st.ChildBorderSize = st.WindowBorderSize = 0.f;
  st.DockingSeparatorSize = scale;
  st.DisabledAlpha = .45f;
  st.PopupBorderSize = 1.f;
  if (light) c[ImGuiCol_TableHeaderBg] = ImVec4(.85f,.85f,.85f,1);
  c[ImGuiCol_Header] = light ? ImVec4(.24f,.52f,.85f,.28f) : ImVec4(.19f,.48f,.75f,.45f);
}

inline bool disabled() { return (ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0; }

inline void hover_reason(const char* reason) {
  if (!reason || !*reason) return;
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_NoNavOverride)) {
    ImGui::SetTooltip("%s", reason);
  } else if (ImGui::IsItemFocused() && GImGui->NavCursorVisible && GImGui->NavInputSource == ImGuiInputSource_Keyboard) {
    const auto at = ImGui::GetItemRectMin();
    const auto bottom = ImGui::GetItemRectMax().y;
    ImGui::SetNextWindowPos({at.x, bottom + ImGui::GetStyle().ItemSpacing.y});
    ImGui::SetTooltip("%s", reason);
  }
}

// The preview is clipped inside the same clickable frame as its arrow.
inline bool value_combo(const char* id, const char* value, float width = 0.f) {
  if (width != 0.f) ImGui::SetNextItemWidth(width);
  const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - 2 * ImGui::GetStyle().FramePadding.x;
  const bool clipped = ImGui::CalcTextSize(value).x > room;
  std::string preview(value);
  if (clipped) {
    const char* cut = value;
    const float budget = std::max(0.f, room - ImGui::CalcTextSize("…").x);
    ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), budget, 0.f, value, nullptr, &cut);
    preview.assign(value, cut);
    preview += "…";
  }
  const bool open = ImGui::BeginCombo(id, preview.c_str());
  if (!open && clipped) hover_reason(value);
  return open;
}

inline bool ordinary_action(const char* label, ImVec2 size = {}) {
  if (!disabled()) return ImGui::Button(label, size);
  ImGui::PushStyleColor(ImGuiCol_Border, ImGui::GetStyleColorVec4(ImGuiCol_Separator));
  const bool pressed = ImGui::Button(label, size);
  const auto& style = ImGui::GetStyle();
  if (style.FrameBorderSize > 0.f) {
    const auto color = ImGui::GetColorU32(ImGuiCol_Separator, 1.f / std::max(.01f, style.DisabledAlpha));
    ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), color, style.FrameRounding);
  }
  ImGui::PopStyleColor();
  return pressed;
}

inline bool primary_action(const char* label, ImVec2 size = {}) {
  if (disabled()) return ordinary_action(label, size);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.025f, .37f, .61f, 1));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(.05f, .43f, .65f, 1));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(.02f, .30f, .50f, 1));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
  const bool pressed = ImGui::Button(label, size);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(4);
  return pressed;
}

inline void same_line_if_fits(float width) {
  const auto right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right) ImGui::SameLine();
}

inline void same_line_if_fits(const char* label) {
  same_line_if_fits(ImGui::CalcTextSize(label, nullptr, true).x + 2 * ImGui::GetStyle().FramePadding.x);
}

inline void begin_radio_options(std::initializer_list<const char*> options) {
  float width = 0.f;
  for (auto name : options)
    width += ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
             ImGui::CalcTextSize(name).x + ImGui::GetStyle().ItemSpacing.x;
  same_line_if_fits(width - ImGui::GetStyle().ItemSpacing.x);
}

inline bool wrapping_radio(const char* label, bool selected) {
  same_line_if_fits(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label).x);
  return ImGui::RadioButton(label, selected);
}

enum class TabLevel { Workspace, Page, Nested };

// Pass first=true at the start of a row. Remaining tabs wrap in their original order.
inline bool tab(const char* label, bool selected, bool first, TabLevel level = TabLevel::Page) {
  const auto& style = ImGui::GetStyle();
  const float factor = level == TabLevel::Workspace ? 1.10f : level == TabLevel::Nested ? .90f : 1.f;
  ImGui::PushFont(nullptr, style.FontSizeBase * factor);
  const float width = ImGui::CalcTextSize(label, nullptr, true).x + 2 * style.FramePadding.x;
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const bool alongside = !first && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right;
  if (alongside) ImGui::SameLine();
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0,0,0,0));
  ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[selected && !disabled() ? ImGuiCol_TextLink : ImGuiCol_Text]);
  const bool pressed = ordinary_action(label);
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar();
  const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  auto* list = ImGui::GetWindowDrawList();
  if (!alongside) list->AddLine({a.x, b.y}, {level == TabLevel::Workspace ? ImGui::GetWindowPos().x + ImGui::GetWindowWidth() : right, b.y}, ImGui::GetColorU32(ImGuiCol_Separator));
  if (selected && !disabled()) list->AddLine({a.x, b.y - 1}, {b.x, b.y - 1}, ImGui::GetColorU32(ImGuiCol_TextLink),
                              3.f * ImGui::GetFontSize() / 16.f);
  ImGui::PopFont();
  return pressed;
}

inline bool link(const char* label) {
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, ImGui::GetStyle().FramePadding.y});
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0,0,0,0));
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(disabled() ? ImGuiCol_Text : ImGuiCol_TextLink));
  const bool pressed = ordinary_action(label);
  if (ImGui::IsItemHovered()) {
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const float y = b.y - ImGui::GetStyle().FramePadding.y;
    ImGui::GetWindowDrawList()->AddLine({a.x,y},{b.x,y},ImGui::GetColorU32(ImGuiCol_TextLink));
  }
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(2);
  return pressed;
}

inline bool blocked_reason(const char* reason, const char* repair, bool inline_repair = true) {
  if (reason && *reason) {
    ImGui::TextWrapped("%s", reason);
    if (repair && inline_repair) same_line_if_fits(repair);
  }
  return repair && link(repair);
}

// Wrap at spaces so file basenames and the preceding word of a middle dot stay intact.
inline void words_wrapped(std::string_view message) {
  const float width = ImGui::GetContentRegionAvail().x;
  std::string line, result;
  for (std::size_t start = 0; start < message.size();) {
    auto end = message.find_first_of(" \n", start);
    if (end == message.npos) end = message.size();
    if (message.substr(end).starts_with(" · ")) end += std::string_view(" ·").size();
    const auto word = message.substr(start, end - start);
    const auto next = line.empty() ? std::string(word) : line + " " + std::string(word);
    if (!line.empty() && ImGui::CalcTextSize(next.c_str()).x > width) {
      result += line + "\n";
      line = word;
    } else line = next;
    if (end < message.size() && message[end] == '\n') {
      result += line + "\n";
      line.clear();
    }
    start = end + 1;
  }
  result += line;
  ImGui::PushTextWrapPos(-1.f);
  ImGui::TextUnformatted(result.c_str());
  ImGui::PopTextWrapPos();
}

inline void status_slot(std::string_view message) {
  auto at = ImGui::GetCursorScreenPos();
  const float baseline = ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
  at.y += baseline;
  const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
  ImGui::Dummy({width, baseline + ImGui::GetTextLineHeight()});
  if (message.empty()) return;
  const auto end = message.data() + message.size();
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImGui::GetItemRectMax(), at.x + width,
                            message.data(), end, nullptr);
  if (ImGui::IsItemHovered() && ImGui::CalcTextSize(message.data(), end).x > width)
    ImGui::SetTooltip("%.*s", static_cast<int>(message.size()), message.data());
}

// Keep a sentence's filename intact, including spaces in the basename.
inline void filename_sentence(std::string_view before, std::string_view file, std::string_view after) {
  ImGui::TextWrapped("%.*s", static_cast<int>(before.size()), before.data());
  if (ImGui::GetItemRectMax().x + ImGui::CalcTextSize(file.data(), file.data()+file.size()).x +
      ImGui::GetStyle().ItemSpacing.x <= ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
    ImGui::SameLine();
  ImGui::PushTextWrapPos(-1);
  ImGui::TextUnformatted(file.data(), file.data()+file.size());
  ImGui::PopTextWrapPos();
  if (!after.empty()) {
    same_line_if_fits(std::string(after).c_str());
    ImGui::TextWrapped("%.*s", static_cast<int>(after.size()), after.data());
  }
}

inline void fill_selected_row() {
  ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(ImGuiCol_Header));
}

inline bool selected_row(const char* label, bool selected) {
  const bool chosen = ImGui::Selectable(label, selected, ImGuiSelectableFlags_SpanAllColumns);
  if (selected) fill_selected_row();
  return chosen;
}
inline void detail_heading(std::string_view kind, std::string_view label, std::string_view related = {},
                           std::string_view time = {}, std::string_view time_label = "inspected at") {
  std::string heading(kind);
  if (!label.empty()) heading += (heading.empty() ? "" : " ") + std::string(label);
  if (!related.empty()) heading += " · " + std::string(related);
  if (!time.empty()) heading += " · " + std::string(time_label) + " " + std::string(time);
  ImGui::TextWrapped("%s", heading.c_str());
}

inline bool disclosure(const char* label, ImGuiTreeNodeFlags flags = 0) {
  return ImGui::TreeNodeEx(label, flags | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
}
enum class Tone { Normal, Active, Success, Warning, Error };
inline ImVec4 text_color(Tone tone) {
  const bool light = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg).x > .5f;
  switch (tone) {
    case Tone::Error: return light ? ImVec4(.65f,.12f,.12f,1) : ImVec4(1,.54f,.51f,1);
    case Tone::Warning: return light ? ImVec4(.51f,.32f,.02f,1) : ImVec4(.99f,.77f,.36f,1);
    case Tone::Success: return light ? ImVec4(.10f,.43f,.24f,1) : ImVec4(.48f,.83f,.61f,1);
    case Tone::Active: return ImGui::GetStyleColorVec4(ImGuiCol_TextLink);
    default: return ImGui::GetStyleColorVec4(ImGuiCol_Text);
  }
}
inline void warning_text(const char* message) {
  ImGui::PushStyleColor(ImGuiCol_Text, text_color(Tone::Warning));
  ImGui::TextWrapped("%s", message);
  ImGui::PopStyleColor();
}
inline void subheading(const char* label, Tone tone = Tone::Normal) {
  ImGui::PushStyleColor(ImGuiCol_Text, text_color(tone));
  const float padding = ImGui::GetStyle().SeparatorTextPadding.x;
  if (ImGui::CalcTextSize(label).x + 2.f * padding > ImGui::GetContentRegionAvail().x) {
    ImGui::TextWrapped("%s", label);
    ImGui::Separator();
  } else ImGui::SeparatorText(label);
  ImGui::PopStyleColor();
}

// The caller draws its field, combo or search box with a hidden widget ID after this label.
inline void label_control(const char* label) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(label);
  ImGui::SameLine();
}

inline const char* viewpoint_tip(bool analyst) {
  return analyst ? "Analyst view: adds the simulated target positions and the evaluation against them; not known to the radar or the policy."
                 : "Radar observations: what the radar measured and tracked.";
}
inline bool analyst_link(bool& analyst, const char* label = "Switch to Analyst view") {
  if (analyst || !link(label)) return false;
  analyst = true;
  return true;
}
inline void tab_underline(float left, float right, float y) {
  ImGui::GetWindowDrawList()->AddLine({left,y}, {right,y}, ImGui::GetColorU32(ImGuiCol_Separator));
}
inline float tab_width(const char* label) {
  const auto& style = ImGui::GetStyle();
  return ImGui::CalcTextSize(label, nullptr, true).x + 2 * style.FramePadding.x + style.ItemSpacing.x;
}
inline float viewpoint_width() {
  const auto& style = ImGui::GetStyle();
  return ImGui::CalcTextSize("Viewpoint").x + style.ItemSpacing.x +
      ImGui::CalcTextSize("Radar observations").x + ImGui::GetFrameHeight() + 2 * style.FramePadding.x;
}
inline void align_viewpoint(float scale = 1.f) {
  const float width = viewpoint_width();
  const float x = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - width;
  if (ImGui::GetWindowPos().x + x >= ImGui::GetItemRectMax().x + 24 * scale) ImGui::SameLine(x);
  else ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), x));
}
inline bool viewpoint(bool& analyst, const char* reason = nullptr, const char* help = nullptr) {
  ImGui::BeginDisabled(reason != nullptr);
  label_control("Viewpoint");
  ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x,
      ImGui::CalcTextSize("Radar observations").x + ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().FramePadding.x));
  bool changed = false;
  if (ImGui::BeginCombo("##Viewpoint", analyst ? "Analyst view" : "Radar observations")) {
    for (bool mode : {false, true}) {
      if (ImGui::Selectable(mode ? "Analyst view" : "Radar observations", mode == analyst)) {
        changed = analyst != mode;
        analyst = mode;
      }
      ImGui::SetItemTooltip("%s", viewpoint_tip(mode));
      if (mode == analyst) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  hover_reason(reason ? reason : help ? help : viewpoint_tip(analyst));
  return changed;
}

inline bool begin_dialog(const char* title, bool shows_path = false, ImGuiCond center = ImGuiCond_Appearing) {
  const float max = ImGui::GetMainViewport()->WorkSize.x - 2 * ImGui::GetStyle().WindowPadding.x;
  const float min = shows_path ? std::min(max, 640.f * ImGui::GetFontSize() / 16.f) : 0.f;
  ImGui::SetNextWindowSizeConstraints({min, 0}, {max, ImGui::GetMainViewport()->WorkSize.y});
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), center, {.5f,.5f});
  ImGui::PushStyleColor(ImGuiCol_Border, ImGui::GetStyleColorVec4(ImGuiCol_Separator));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
  const bool open = ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  if (open) ImGui::GetCurrentContext()->DimBgRatio = 1.f;
  return open;
}

struct DialogAction {
  const char* label;
  bool enabled = true;
  const char* reason = nullptr;
  bool destructive = false;
};

constexpr int default_dialog_action(std::initializer_list<DialogAction> actions) {
  int index = 0;
  for (auto action : actions) {
    if (action.label && action.enabled && !action.destructive) return index;
    ++index;
  }
  return -1;
}

// Pass actions in display order (default first, Cancel last). Null labels omit inapplicable actions.
// Return the index in the supplied list, including omitted entries, or -1 if no action was activated.
inline int dialog_actions(std::initializer_list<DialogAction> actions, int safe_index = -1, bool refocus = false,
                          int primary_index = -1) {
  const auto& style = ImGui::GetStyle();
  float width = 0;
  for (auto a : actions) if (a.label)
    width += ImGui::CalcTextSize(a.label).x + 2 * style.FramePadding.x + style.ItemSpacing.x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, ImGui::GetContentRegionAvail().x - width + style.ItemSpacing.x));
  const int default_index = safe_index >= 0 ? safe_index : default_dialog_action(actions);
  int choice = -1, i = 0;
  bool first = true;
  for (auto a : actions) {
    if (a.label) {
      if (!first) ImGui::SameLine();
      ImGui::BeginDisabled(!a.enabled);
      const bool preferred = i == default_index;
      const bool primary = primary_index >= 0 ? i == primary_index : preferred;
      if (primary ? primary_action(a.label) : ordinary_action(a.label)) choice = i;
      if (preferred) {
        ImGui::SetItemDefaultFocus();
        if (ImGui::IsWindowAppearing() || refocus) {
          ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
          ImGui::SetNavCursorVisible(true);
        }
      }
      ImGui::EndDisabled();
      hover_reason(a.reason);
      first = false;
    }
    ++i;
  }
  return choice;
}

// Keep each path component intact, including its following separator.
inline void path_text(std::string path) {
  std::replace(path.begin(), path.end(), '/', '\\');
  std::string line;
  const float width = ImGui::GetContentRegionAvail().x;
  ImGui::PushTextWrapPos(-1.f);
  for (std::size_t pos = 0; pos < path.size();) {
    auto end = path.find('\\', pos);
    end = end == path.npos ? path.size() : end + 1;
    const auto next = path.substr(pos, end - pos);
    if (!line.empty() && ImGui::CalcTextSize((line + next).c_str()).x > width) {
      ImGui::TextUnformatted(line.c_str());
      line.clear();
    }
    line += next;
    pos = end;
  }
  ImGui::TextUnformatted(line.c_str());
  ImGui::PopTextWrapPos();
}
// Identity fields stay intact. A separator only joins fields on the same line.
inline void identity_line(std::string_view text) {
  constexpr std::string_view sep = " · ";
  const float width = ImGui::GetContentRegionAvail().x;
  std::string line;
  for (std::size_t start = 0; start < text.size();) {
    const auto end = text.find(sep, start);
    const auto field = text.substr(start, end == text.npos ? end : end - start);
    std::string next = line.empty() ? std::string(field) : line + std::string(sep) + std::string(field);
    if (!line.empty() && ImGui::CalcTextSize(next.c_str()).x > width) {
      ImGui::TextUnformatted(line.c_str());
      next = field;
    }
    line = std::move(next);
    if (end == text.npos) break;
    start = end + sep.size();
  }
  if (!line.empty()) ImGui::TextUnformatted(line.c_str());
}
inline void saved_timestamp(const std::string& stamp) {
  const auto suffix = "· " + stamp;
  const auto space = ImGui::CalcTextSize(" ").x;
  const auto right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const bool fits = ImGui::GetItemRectMax().x + space + ImGui::CalcTextSize(suffix.c_str()).x <= right;
  if (fits) ImGui::SameLine(0.f, space);
  ImGui::TextDisabled("%s", fits ? suffix.c_str() : stamp.c_str());
}
inline void saved_identity(std::string_view identity, const std::string& stamp, const std::string& folder) {
  ImGui::BeginGroup();
  identity_line(identity);
  saved_timestamp(stamp);
  ImGui::EndGroup();
  hover_reason(folder.c_str());
}
inline void measured_progress(float width, float fraction) {
  const auto start = ImGui::GetCursorScreenPos();
  ImGui::Dummy({width, ImGui::GetTextLineHeight()});
  const auto end = ImGui::GetItemRectMax();
  auto* draw = ImGui::GetWindowDrawList();
  draw->AddRectFilled(start, end, ImGui::GetColorU32(ImGuiCol_FrameBg));
  if (fraction > 0.f)
    draw->AddRectFilled(start, {start.x + width * std::min(fraction, 1.f), end.y},
                        ImGui::GetColorU32(ImGuiCol_TabSelectedOverline));
}
inline float minimum_preview_height() { return 12.5f * ImGui::GetFontSize(); }
inline float minimum_form_height() { return 4 * ImGui::GetFrameHeightWithSpacing(); }
inline float timeline_height(float scale, bool scrubber, bool waiting = false) {
  const auto& st = ImGui::GetStyle();
  const float heading = scrubber && !waiting ? ImGui::GetFrameHeightWithSpacing() :
      ImGui::GetTextLineHeightWithSpacing() + 2 * st.SeparatorTextPadding.y;
  const float head = 2 * st.WindowPadding.y + heading;
  if (waiting) return head + ImGui::GetTextLineHeight();
  return head + ImGui::GetFrameHeightWithSpacing() +
      2 * ImGui::GetTextLineHeightWithSpacing() + 8 * scale + 7 * std::max(18 * scale, ImGui::GetTextLineHeight() + 2 * scale);
}
inline float evidence_list_minimum(int control_rows, float scale, bool tracks, bool end_footer, bool count_inline) {
  const float extra = (tracks ? ImGui::GetTextLineHeightWithSpacing() : 0.f) +
                      (count_inline ? 0.f : ImGui::GetTextLineHeightWithSpacing()) +
                      (end_footer ? ImGui::GetFrameHeightWithSpacing() : 0.f);
  return extra + control_rows * ImGui::GetFrameHeightWithSpacing() +
      (ImGui::GetMainViewport()->Size.x >= 1600 && ImGui::GetMainViewport()->Size.y >= 900 ? 11 : 9) * (ImGui::GetTextLineHeight() + 2 * std::max(0.f, ImGui::GetStyle().CellPadding.y - scale)) +
      2 * ImGui::GetStyle().WindowPadding.y;
}
inline float row_height() { return ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().CellPadding.y; }

inline float table_scrollbar_height(const char* id) {
  const auto* table = ImGui::TableFindByID(ImGui::GetID(id));
  return table && table->InnerWindow && table->InnerWindow->ScrollbarX ? ImGui::GetStyle().ScrollbarSize : 0.f;
}

inline float table_height(int rows, int header_rows = 1, float reserved = 0.f) {
  const float row = row_height();
  const auto capacity = static_cast<int>(std::floor((ImGui::GetContentRegionAvail().y - reserved - 2) / row));
  return std::clamp(capacity, 1, std::max(1, rows + header_rows)) * row + 2;
}
inline void table_column(const char* label, bool text, const char* widest = "", ImGuiID sort_id = 0,
                         float text_weight = 1.f) {
  if (text) ImGui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthStretch, text_weight, sort_id);
  else ImGui::TableSetupColumn(label, ImGuiTableColumnFlags_WidthFixed,
      std::max(ImGui::CalcTextSize(label).x, ImGui::CalcTextSize(widest).x) + ImGui::GetStyle().ItemInnerSpacing.x, sort_id);
}
// End with EndChild even when the value frame is clipped. Draw the heading and actions before this.
inline bool begin_detail_values(float height = 0.f) {
  return ImGui::BeginChild("##detail_values", {0, height}, ImGuiChildFlags_NavFlattened);
}
inline void detail_actions() { ImGui::Separator(); }
inline void detail_identity(const char* name, std::string_view value) {
  ImGui::TableNextColumn(); ImGui::TextUnformatted(name);
  ImGui::TableNextColumn(); ImGui::TextWrapped("%.*s", static_cast<int>(value.size()), value.data());
}
inline bool exact_values() { return disclosure("Exact values"); }
inline void severity_mark(bool error) {
  auto pos = ImGui::GetItemRectMin();
  ImGui::GetWindowDrawList()->AddRectFilled(pos, {pos.x + 3, ImGui::GetItemRectMax().y},
      ImGui::GetColorU32(text_color(error ? Tone::Error : Tone::Warning)));
}
inline bool checkbox(const char* label, bool* value) {
  const auto pos = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos({std::round(pos.x), std::round(pos.y)});
  const bool changed = ImGui::Checkbox(label, value);
  if (!*value) {
    const ImVec2 lo = ImGui::GetItemRectMin();
    const float size = std::round(ImGui::GetFrameHeight());
    ImGui::GetWindowDrawList()->AddRect(lo, {lo.x + size, lo.y + size}, ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[disabled() ? ImGuiCol_Separator : ImGuiCol_Border]), ImGui::GetStyle().FrameRounding);
  }
  return changed;
}

}  // namespace sim::gui::ui
