// SPDX-License-Identifier: MIT
#include "gui/panels/editor/scenario_model.hpp"

#include <algorithm>
#include <array>
#include <system_error>
#include <utility>

#include "gui/panels/editor/screen_rows.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor_panels {
namespace {

constexpr std::array<std::string_view, 11> kTemplates{
    "scn_blair_t1",
    "scn_blair_t2",
    "scn_blair_t3",
    "scn_blair_t4",
    "scn_blair_t5",
    "scn_blair_t6",
    "scn_arc_single",
    "scn_load_base",
    "scn_load_w2",
    "scn_overload_demo",
    "scn_demo_50ac"};

std::optional<std::int64_t> resolved_target_id(const EditorView& v, std::size_t i) {
  if (v.result == nullptr || !v.result->provenance) return std::nullopt;
  const std::optional<std::size_t> ci = v.result->provenance->resolved_index(ed::Section::TARGET, i);
  const TomlValue* c = v.resolved_tree();
  const TomlValue* list = c != nullptr ? c->find("target") : nullptr;
  if (!ci || list == nullptr || !list->is_array() || *ci >= list->as_array().size()) return std::nullopt;
  const TomlValue& el = list->as_array()[*ci];
  const TomlValue* id = el.is_table() ? el.find("id") : nullptr;
  return id != nullptr && id->is_int() ? std::optional<std::int64_t>(id->as_int()) : std::nullopt;
}

}  // namespace

std::vector<ElementRow> element_rows(const EditorView& v, ed::Section s) {
  std::vector<ElementRow> out;
  if (v.doc == nullptr) return out;
  for (std::size_t i = 0; i < v.doc->element_count(s); ++i) {
    ElementRow r;
    r.index = i;
    r.name = element_label(*v.doc, s, i);
    r.kind = element_kind(*v.doc, s, i);
    if (s == ed::Section::TARGET) r.target_id = resolved_target_id(v, i);
    for (const MessageMark& m : v.marks) {
      if (m.loc.section == s && m.loc.element == i) ++r.marks;
    }
    out.push_back(std::move(r));
  }
  return out;
}

std::vector<std::string> element_kinds(const ed::FormModel& form, ed::Section s) {
  const ed::FieldSpec* f = form.find(s == ed::Section::TARGET ? "target.kind" : "target_group.kind");
  return f != nullptr ? f->options : std::vector<std::string>{};
}

std::vector<std::string> moved(std::vector<std::string> list, std::size_t from, std::size_t to) {
  if (list.empty()) return list;
  from = std::min(from, list.size() - 1);
  to = std::min(to, list.size() - 1);
  std::string x = std::move(list[from]);
  list.erase(list.begin() + static_cast<std::ptrdiff_t>(from));
  list.insert(list.begin() + static_cast<std::ptrdiff_t>(to), std::move(x));
  return list;
}

std::vector<PresetMark> preset_marks(const EditorView& v) {
  std::vector<PresetMark> out;
  if (v.result == nullptr || v.doc == nullptr) return out;
  const std::vector<std::string> presets = v.doc->presets();
  for (const cfg::Message& m : v.result->messages) {
    if (m.path == "-") continue;
    const auto mark = std::find_if(v.marks.begin(), v.marks.end(), [&](const MessageMark& x) { return x.message == &m; });
    const bool no_input = mark == v.marks.end() || (mark->loc.section && !mark->loc.element);
    if (!no_input) continue;
    // The <source> of a preset file is its path below the scenario folder or the deploy root (CH10 10.5.3).
    std::string_view where = m.source.where;
    where = where.substr(where.find_last_of('/') == std::string_view::npos ? 0 : where.find_last_of('/') + 1);
    constexpr std::string_view kExt = ".toml";
    if (where.size() <= kExt.size() || where.substr(where.size() - kExt.size()) != kExt) continue;
    const std::string name(where.substr(0, where.size() - kExt.size()));
    if (std::find(presets.begin(), presets.end(), name) == presets.end()) continue;
    auto it = std::find_if(out.begin(), out.end(), [&](const PresetMark& p) { return p.preset == name; });
    if (it == out.end()) it = out.insert(out.end(), PresetMark{name, {}, false});
    it->rules.push_back(m.rule);
    it->error = it->error || m.error();
  }
  return out;
}

std::span<const std::string_view> standard_templates() noexcept {
  return kTemplates;
}

std::string_view template_name(const std::filesystem::path& file) {
  const auto stem = file.stem().u8string();
  const auto* title = supplied_template_text(std::string(stem.begin(), stem.end()));
  return title ? title : "";
}

std::string_view template_description(const std::filesystem::path& file) {
  const auto stem = file.stem().u8string();
  const auto* description = supplied_template_text(std::string(stem.begin(), stem.end()), true);
  return description ? description : "";
}

std::vector<std::filesystem::path> available_templates(const std::filesystem::path& folder) {
  std::vector<std::filesystem::path> out;
  if (folder.empty()) return out;
  for (std::string_view stem : standard_templates()) {
    const std::filesystem::path p = folder / std::filesystem::path(std::u8string(stem.begin(), stem.end()) + u8".toml");
    std::error_code ec;
    if (std::filesystem::is_regular_file(p, ec)) out.push_back(p);
  }
  return out;
}


std::vector<TargetMessage> target_messages(const EditorView& v) {
  std::vector<TargetMessage> out;
  if (v.result == nullptr || v.doc == nullptr) return out;
  for (const cfg::Message& m : v.result->messages) {
    if (m.target_id < 0) continue;
    TargetMessage t{&m, std::nullopt};
    for (std::size_t i = 0; i < v.doc->element_count(ed::Section::TARGET) && !t.element; ++i) {
      if (resolved_target_id(v, i) == m.target_id) t.element = i;
    }
    out.push_back(t);
  }
  return out;
}

std::optional<std::size_t> trail_index_at(const PreviewTarget& p, Time t_us, Time grid_us) {
  if (p.trail.empty() || t_us < p.trail.front().first) return std::nullopt;
  const Time step = p.trail.size() >= 2 ? p.trail[1].first - p.trail[0].first : grid_us;
  if (t_us >= p.trail.back().first + std::max<Time>(step, 1)) return std::nullopt;
  const auto it = std::upper_bound(p.trail.begin(), p.trail.end(), t_us,
                                   [](Time t, const auto& point) { return t < point.first; });
  return static_cast<std::size_t>(it - p.trail.begin()) - 1;
}

Time preview_end(const PreviewData& p, const TomlValue* c) {
  if (const TomlValue* e = c != nullptr ? c->find_path("run.end_us") : nullptr; e != nullptr && e->is_int()) {
    return e->as_int();
  }
  Time t = 0;
  if (!p.u_scn.empty()) t = std::max(t, p.u_scn.back().first);
  for (const PreviewTarget& x : p.targets) {
    if (!x.trail.empty()) t = std::max(t, x.trail.back().first);
    if (!x.coverage.empty()) t = std::max(t, x.coverage.back().second);
  }
  return t;
}

Time preview_grid() noexcept { return 50'000; }

float TimeAxis::x(Time t) const noexcept {
  if (t1 <= t0) return x0;
  const double f = static_cast<double>(t - t0) / static_cast<double>(t1 - t0);
  return x0 + static_cast<float>(f) * (x1 - x0);
}

}  // namespace sim::gui::editor_panels
