// SPDX-License-Identifier: MIT
#include "gui/panels/editor/ui_util.hpp"

#include <algorithm>
#include "imgui_internal.h"
#include "gui/app/widgets.hpp"

#include "gui/display/draw/symbols.hpp"
#include "gui/display/draw/theme_style.hpp"

namespace sim::gui::editor_panels {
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

WholeTableRows::WholeTableRows(const char* table, bool single_line_estimate)
    : storage_(ImGui::GetStateStorage()), id_(ImGui::GetID(table)), top_(ImGui::GetCursorScreenPos().y) {
  auto clip = ImGui::GetCurrentWindow()->ClipRect;
  const float end = top_ + storage_->GetFloat(id_ + 1, 0.f);
  if (single_line_estimate && end == top_ && top_ >= clip.Min.y && top_ < clip.Max.y) {
    const float height = ui::row_height();
    const int rows = static_cast<int>((clip.Max.y - top_) / height);
    clip.Max.y = top_ + (rows > 1 ? rows * height : 0.f);
  } else if (end > clip.Max.y && top_ < clip.Max.y) {
    float bottom = top_;
    const int count = storage_->GetInt(id_, 0);
    for (int i = 0; i < count; ++i) {
      const float start = top_ + storage_->GetFloat(id_ + 2 + i);
      if (start > clip.Max.y) break;
      if (i > 0) bottom = start;
    }
    if (bottom > clip.Min.y) clip.Max.y = bottom;
  }
  ImGui::PushClipRect(clip.Min,clip.Max,true);
}

void WholeTableRows::row() {
  storage_->SetFloat(id_ + 2 + rows_++, GImGui->CurrentTable->RowPosY1 - top_);
}

WholeTableRows::~WholeTableRows() {
  storage_->SetInt(id_, rows_);
  // EndTable advances the cursor past the table by ItemSpacing.y. The gap can
  // lie below the viewport while the last row itself still fits exactly.
  const float height = ImGui::GetCursorScreenPos().y - top_ - ImGui::GetStyle().ItemSpacing.y;
  storage_->SetFloat(id_ + 1, std::max(0.f, height));
  ImGui::PopClipRect();
}

bool table_group_heading(const std::string& text, bool disclosure) {
  auto* window = ImGui::GetCurrentWindow();
  const auto* table = GImGui->CurrentTable;
  const float previous_right = window->WorkRect.Max.x;
  window->WorkRect.Max.x = table->WorkRect.Max.x;
  ImGui::PushClipRect(table->InnerClipRect.Min,table->InnerClipRect.Max,false);
  bool open = true;
  if (disclosure) {
    const auto origin = ImGui::GetCursorScreenPos();
    open = ui::disclosure(("###"+text).c_str());
    ImGui::SetCursorScreenPos({origin.x+ImGui::GetTreeNodeToLabelSpacing(),origin.y});
    ImGui::TextWrapped("%s",text.c_str());
  } else {
    ui::subheading(text.c_str());
  }
  ImGui::PopClipRect();
  window->WorkRect.Max.x = previous_right;
  return open;
}

ImVec4 muted_color(Theme t) noexcept { return display::im_color4(display::muted_text(t)); }

ImVec4 attention_color(Theme t) noexcept {
  return display::im_color4(display::text_allowed(display::Color::ORANGE, t) ? display::Color::ORANGE
                                                                              : display::body_text(t));
}

ImU32 range_border_color() noexcept { return display::im_color(display::Color::VERMILLION); }

ImU32 highlight_border_color(Theme t) noexcept {
  return display::im_color(t == Theme::DARK ? display::Color::YELLOW : display::Color::BLUE);
}

bool input_text(const char* id, const char* hint, std::string& text, ImGuiInputTextFlags flags) {
  flags |= ImGuiInputTextFlags_CallbackResize;
  if (text.capacity() == 0) text.reserve(16);
  text.resize(text.size());  // keep data() terminated for Dear ImGui
  const bool changed = hint != nullptr && *hint != '\0'
                           ? ImGui::InputTextWithHint(id, hint, text.data(), text.capacity() + 1, flags,
                                                      resize_callback, &text)
                           : ImGui::InputText(id, text.data(), text.capacity() + 1, flags, resize_callback, &text);
  return changed;
}

bool input_wrapped(const char* id, std::string& text, float width) {
  const auto inner = std::max(1.f,width - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ScrollbarSize);
  const auto height = std::clamp(ImGui::CalcTextSize(text.c_str(),nullptr,false,inner).y,ImGui::GetTextLineHeight(),
                                 6.f * ImGui::GetTextLineHeight()) + ImGui::GetStyle().FramePadding.y * 2;
  return ImGui::InputTextMultiline(id,text.data(),text.capacity()+1,{width,height},
      ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_WordWrap,resize_callback,&text);
}

void frame_last_item(ImU32 color, float thickness) {
  const ImVec2 a = ImGui::GetItemRectMin();
  const ImVec2 b = ImGui::GetItemRectMax();
  ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), color, 0.0f, 0,
                                      thickness);
}

bool CellArea::hovered() const {
  const float bottom = std::max(ImGui::GetItemRectMax().y, start_.y + ImGui::GetTextLineHeight());
  return ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
         ImGui::IsMouseHoveringRect(start_, ImVec2(start_.x + width_, bottom));
}

void tooltip_last_item(std::string_view text) {
  const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled |
                                            ImGuiHoveredFlags_NoNavOverride);
  const bool focused = ImGui::GetIO().NavVisible && ImGui::IsItemFocused() &&
                       !GImGui->HoveredId && !GImGui->HoveredIdPreviousFrame && !GImGui->HoveredIdIsDisabled;
  if (!text.empty() && (hovered || focused)) {
    if (focused && !hovered) {
      const auto* viewport = ImGui::GetMainViewport();
      const ImVec2 edge{viewport->WorkPos.x+viewport->WorkSize.x,viewport->WorkPos.y+viewport->WorkSize.y};
      const auto pad = ImGui::GetStyle().WindowPadding;
      const float wrap = std::min(ImGui::GetFontSize()*35.f,viewport->WorkSize.x-2*pad.x);
      const auto extent = ImGui::CalcTextSize(text.data(),text.data()+text.size(),false,wrap);
      const ImVec2 size{extent.x+2*pad.x,extent.y+2*pad.y};
      const auto item = ImGui::GetItemRectMin();
      const float below = ImGui::GetItemRectMax().y;
      ImGui::SetNextWindowPos({std::clamp(item.x,viewport->WorkPos.x,std::max(viewport->WorkPos.x,edge.x-size.x)),
          below+size.y <= edge.y ? below : std::max(viewport->WorkPos.y,item.y-size.y)});
    }
    if (!ImGui::BeginTooltipEx(ImGuiTooltipFlags_OverridePrevious,ImGuiWindowFlags_None)) return;
    ImGui::PushTextWrapPos(std::min(ImGui::GetFontSize() * 35.0f,ImGui::GetMainViewport()->WorkSize.x - 2 * ImGui::GetStyle().WindowPadding.x));
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}

void text_colored(const ImVec4& c, std::string_view s) {
  ImGui::PushStyleColor(ImGuiCol_Text, c);
  ImGui::TextUnformatted(s.data(), s.data() + s.size());
  ImGui::PopStyleColor();
}

void text_muted(Theme t, std::string_view s) { text_colored(muted_color(t), s); }

std::string fit_label(std::string_view text, float width) {
  if (text.empty() || ImGui::CalcTextSize(text.data(),text.data()+text.size()).x <= width)
    return std::string(text);
  const float available = width - ImGui::CalcTextSize("…").x;
  std::size_t last = 0;
  for (std::size_t next = 1; next <= text.size(); ++next) {
    if (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xc0) == 0x80) continue;
    if (ImGui::CalcTextSize(text.data(),text.data()+next).x > available) break;
    last = next;
  }
  return std::string(text.substr(0,last)) + "…";
}

bool selectable_wrapped(const char* id, std::string_view label, bool selected, ImGuiSelectableFlags flags, float width) {
  if (width <= 0) width = std::max(1.f,ImGui::GetContentRegionAvail().x);
  std::string fitted;
  if (ImGui::CalcTextSize(label.data(),label.data()+label.size()).x > width) {
    for (std::size_t start = 0; start < label.size();) {
      const auto space = label.find_first_of(" \n",start);
      const auto end = space == label.npos ? label.size() : space;
      fitted += fit_label(label.substr(start,end-start),width);
      if (space == label.npos) break;
      fitted += label[space];
      start = space+1;
    }
    label = fitted;
  }
  const auto pos = ImGui::GetCursorScreenPos();
  const auto end = label.data()+label.size();
  const auto height = ImGui::CalcTextSize(label.data(),end,false,width).y;
  const bool hit = ImGui::Selectable(id,selected,flags,{width,height});
  if (ImGui::IsItemVisible()) ImGui::RenderTextWrapped(pos,label.data(),end,width);
  return hit;
}

void text_wrapped(std::string_view s) {
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(s.data(), s.data() + s.size());
  ImGui::PopTextWrapPos();
}

}  // namespace sim::gui::editor_panels
