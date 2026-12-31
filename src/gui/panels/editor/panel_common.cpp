// SPDX-License-Identifier: MIT
#include "gui/panels/editor/panel_common.hpp"

#include <imgui.h>

#include "gui/app/navigation_ui.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"

#include "gui/panels/editor/ui_util.hpp"

namespace sim::gui::editor_panels {

ScreenFrame begin_screen(PanelContext& ctx) {
  ScreenFrame f;
  f.screens = editor_screens(ctx);
  const Theme theme = ctx.theme;
  if (f.screens.editor == nullptr) {
    text_muted(theme, ctx.str.tr("editor_panels.status.no_editor"));
    return f;
  }
  ed::EditorService& e = *f.screens.editor;
  if (e.doc() == nullptr) {
    text_muted(theme, ctx.str.tr("editor_panels.status.no_document"));
    return f;
  }
  f.view = make_view(e, ctx.vm.state);
  if (f.screens.protected_inputs && !(ctx.id == ScreenId::POLICY && f.screens.run_policy))
    f.view.editable = false;
  f.env.actions = &ctx.actions;
  f.env.editor = &e;
  f.env.screen = ctx.id;
  auto& nav = ctx.actions.navigation;
  f.env.navigation = nav && nav->to.screen == ctx.id ? &*nav : nullptr;
  f.env.str = &ctx.str;
  f.env.theme = theme;
  f.env.scale = ctx.scale;
  f.env.editable = f.view.editable;
  f.env.registry = f.screens.registry;
  f.ready = true;

  if (e.last_edit_error() != ed::EditError::NONE) text_colored(attention_color(theme),ctx.str.tr(ed::edit_error_key(e.last_edit_error())));
  return f;
}

void ReferenceRows::count(bool hidden_by_default) {
  if (hidden_by_default) ++hidden;
  else ++visible;
}

void ReferenceRows::controls(const ScreenFrame& frame, bool editable, bool& show, bool& unlock) const {
  if (hidden) {
    auto label = hidden == 1 ? std::string(frame.env.str->tr("editor_panels.settings.reference_one")) :
        frame.env.str->fmt("editor_panels.settings.reference_many", {{"n", grouped_integer(hidden)}});
    if (ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x >
        ImGui::GetContentRegionAvail().x) {
      const auto qualifier = label.find(" left at");
      if (qualifier != label.npos) label[qualifier] = '\n';
    }
    ui::checkbox((label + "###show-reference").c_str(), &show);
    tooltip_last_item(frame.env.str->tr("editor_panels.settings.reference_tip"));
  }
  const bool supplied = frame.view.doc->standard_origin();
  if (!editable || supplied) unlock = false;
  if ((!visible && !(hidden && show)) || (!editable && !supplied)) return;
  ImGui::BeginDisabled(supplied);
  ui::checkbox("Edit reference values", &unlock);
  ImGui::EndDisabled();
  tooltip_last_item(supplied ? supplied_read_only :
      "Reference values describe the radar and the model assumptions. Unlock them only if you mean to change the simulated world.");
}

bool requested_group(const ScreenFrame& f, const RowGroup& group) {
  const auto* nav = f.env.navigation;
  if (!nav) return false;
  if (nav->to.kind == DestinationKind::SECTION) return nav->to.path == group.section;
  if (nav->to.kind != DestinationKind::FIELD) return false;
  for (const auto& row : build_rows(f.view, group)) {
    if (row.path == nav->to.path) return true;
  }
  return false;
}

void reveal_header(const ScreenFrame& f, const RowGroup& group) {
  auto* nav = f.env.navigation;
  if (nav && nav->pending && !nav->seen && nav->to.kind == DestinationKind::SECTION && nav->to.path == group.section)
    reveal_last_item(*nav);
}

void submit_edits(PanelContext& ctx, ed::EditorService& e, std::span<const KeyRow> rows, const RowTableOut& out) {
  for (const auto& [i, edit] : out.edits) {
    if (i < rows.size() && (!rows[i].locked || rows[i].inactive))   // 13.2.2 REFERENCE lock
      submit(ctx, e, edit_of(rows[i], edit));
  }
}

bool AutoOpen::opens(const std::string& id, bool marked) {
  bool& was = marked_[id];
  const bool now = marked && !was;
  was = marked;
  return now;
}

bool copy_selected_cell(PanelContext& ctx) {
  if (auto* input = ImGui::GetInputTextState(ImGui::GetActiveID()); input && input->HasSelection()) return false;
  const auto* editor = editor_screens(ctx).editor;
  if (!editor || !editor->selected_cell || editor->selected_cell->field != editor->inspected_path) return false;
  ctx.actions.copy_text(editor->selected_cell->exact);
  return true;
}

}  // namespace sim::gui::editor_panels
