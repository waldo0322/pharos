// SPDX-License-Identifier: MIT
#include "gui/panels/editor/field_input.hpp"
#include <cmath>
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <utility>

#include "core/config/path.hpp"
#include "core/config/values.hpp"
#include "gui/display/input_parse.hpp"

namespace sim::gui::editor_panels {

std::string_view to_token(Widget w) noexcept {
  switch (w) {
    case Widget::INT_BOX: return "INT_BOX";
    case Widget::UNIT_BOX: return "UNIT_BOX";
    case Widget::FLOAT_BOX: return "FLOAT_BOX";
    case Widget::CHECK_BOX: return "CHECK_BOX";
    case Widget::LIST: return "LIST";
    case Widget::VARIANT_LIST: return "VARIANT_LIST";
    case Widget::TEXT_BOX: return "TEXT_BOX";
    case Widget::LIST_EDITOR: return "LIST_EDITOR";
    case Widget::FIELD_EDITOR: return "FIELD_EDITOR";
    case Widget::TWO_COLUMN_TABLE: return "TWO_COLUMN_TABLE";
    case Widget::COLUMN_TABLE: return "COLUMN_TABLE";
    case Widget::TOML_BOX: return "TOML_BOX";
  }
  return "TOML_BOX";
}

Widget widget_of(const ed::FieldSpec& f, bool models_key) noexcept {
  switch (f.kind) {
    case ed::FieldKind::INT: return f.unit_input ? Widget::UNIT_BOX : Widget::INT_BOX;
    case ed::FieldKind::FLOAT: return Widget::FLOAT_BOX;
    case ed::FieldKind::BOOL: return Widget::CHECK_BOX;
    case ed::FieldKind::ENUM: return models_key ? Widget::VARIANT_LIST : Widget::LIST;
    case ed::FieldKind::STRING: return Widget::TEXT_BOX;
    case ed::FieldKind::ARRAY: return Widget::LIST_EDITOR;
    case ed::FieldKind::TABLE: return Widget::FIELD_EDITOR;
    case ed::FieldKind::BREAKPOINTS: return Widget::TWO_COLUMN_TABLE;
    case ed::FieldKind::MACRO_LIST:
    case ed::FieldKind::TURN_LIST:
    case ed::FieldKind::SET_LIST: return Widget::COLUMN_TABLE;
    case ed::FieldKind::ANY: return Widget::TOML_BOX;
  }
  return Widget::TOML_BOX;
}

Widget widget_of(const KeyRow& r) noexcept {
  return r.field != nullptr ? widget_of(*r.field, !models_item(r).empty()) : Widget::TOML_BOX;
}

ed::DocEditFn edit_of(const KeyRow& r, FieldEdit e) {
  const std::optional<ed::Section> s = r.section;
  const std::size_t i = r.element;
  std::string key = s ? r.rel : r.path;
  if (e.op == FieldEdit::Op::REVERT) {
    return [s, i, key](ed::ScenarioDoc& d) { return s ? d.revert_element_field(*s, i, key) : d.revert(key); };
  }
  return [s, i, key, v = std::move(e.value)](ed::ScenarioDoc& d) {
    return s ? d.set_element_field(*s, i, key, v) : d.set(key, v);
  };
}

bool submit(PanelContext& ctx, ed::EditorService& e, ed::DocEditFn fn) {
  if (!can_edit_scenario(ctx.vm.state) || e.doc() == nullptr) return false;
  if (!ctx.actions.commit_typed()) return false;
  e.queue_edit(std::move(fn));
  UserEventArgs args;
  ctx.actions.raise(GuiEvent::EDIT_VALUE, args);
  return true;
}

std::optional<std::string> ungroup_number(std::string_view text) {
  if (text.find(',') == text.npos) return std::string(text);
  const auto first = text.find_first_not_of("+-");
  const auto end = text.find_first_not_of("0123456789,", first);
  const auto digits = text.substr(first,end == text.npos ? end : end-first);
  const auto comma = digits.find(',');
  if (!comma || comma > 3 || (end != text.npos && text.substr(end).find(',') != text.npos)) return {};
  for (auto pos = comma; pos < digits.size(); pos += 4)
    if (digits[pos] != ',' || pos+4 > digits.size() ||
        digits.substr(pos+1,3).find_first_not_of("0123456789") != digits.npos) return {};
  std::string result(text);
  std::erase(result, ',');
  return result;
}

CellInput parse_cell(const ed::Column& c, std::string_view text) {
  std::optional<std::string> plain;
  if (text.find(',') != text.npos && (c.kind == ed::FieldKind::INT || c.kind == ed::FieldKind::FLOAT)) {
    plain = ungroup_number(text);
    if (!plain) return {};
    text = *plain;
  }
  CellInput in;
  switch (c.kind) {
    case ed::FieldKind::INT: {
      const display::IntInput r = c.unit_input ? display::parse_us_input(text) : display::parse_int_field(text);
      if (!r.ok) {
        in.error_key = display::input_error_key(r.error);
        return in;
      }
      in.value = TomlValue::integer(r.value);
      break;
    }
    case ed::FieldKind::FLOAT: {
      const display::FloatInput r = display::parse_float_field(text);
      if (!r.ok) {
        in.error_key = display::input_error_key(r.error);
        return in;
      }
      in.value = TomlValue::real(r.value);
      break;
    }
    case ed::FieldKind::BOOL:
      if (text != "true" && text != "false") {
        in.error_key = K("editor.input.bool");
        return in;
      }
      in.value = TomlValue::boolean(text == "true");
      break;
    case ed::FieldKind::ENUM:
      if (std::find(c.options.begin(), c.options.end(), text) == c.options.end()) {
        in.error_key = K("editor.input.enum");
        return in;
      }
      in.value = TomlValue::string(std::string(text));
      break;
    case ed::FieldKind::STRING: in.value = TomlValue::string(std::string(text)); break;
    default: {
      cfg::ParsedSet ps = cfg::parse_set("x=" + std::string(text));
      if (!ps.issues.empty() || !ps.has_equals) {
        in.error_key = K("editor.input.toml");
        return in;
      }
      in.value = std::move(ps.assignment.value);
      break;
    }
  }
  in.ok = true;
  return in;
}

ed::Column item_column(const ed::FieldSpec& item) {
  ed::Column c;
  c.name = item.path;
  c.kind = item.kind;
  c.options = item.options;
  c.unit_input = item.unit_input;
  return c;
}

std::string cell_text(const ed::Column& c, const TomlValue& v) {
  switch (c.kind) {
    case ed::FieldKind::INT:
      if (v.is_int()) return grouped_integer(v.as_int());
      break;
    case ed::FieldKind::FLOAT:
      if (v.is_float() && v.as_float() == std::trunc(v.as_float()) && std::abs(v.as_float()) < 9e18) return grouped_integer(static_cast<std::int64_t>(v.as_float()));
      if (v.is_float()) return plain_number(v.as_float());
      if (v.is_int()) return plain_number(static_cast<double>(v.as_int()));
      break;
    case ed::FieldKind::BOOL:
      if (v.is_bool()) return v.as_bool() ? "true" : "false";
      break;
    case ed::FieldKind::ENUM:
    case ed::FieldKind::STRING:
      if (v.is_string()) return v.as_string();
      break;
    default: break;
  }
  return cfg::value_text(v);
}

TomlValue new_element(const ed::Column& c, const TomlValue* last) {
  switch (c.kind) {
    case ed::FieldKind::INT: return TomlValue::integer(0);
    case ed::FieldKind::FLOAT: return TomlValue::real(0.0);
    case ed::FieldKind::BOOL: return TomlValue::boolean(false);
    case ed::FieldKind::ENUM: return TomlValue::string(c.options.empty() ? std::string() : c.options.front());
    case ed::FieldKind::STRING: return TomlValue::string({});
    default: return last != nullptr ? *last : TomlValue::table();
  }
}

TomlValue new_breakpoint(const TomlValue* last) {
  std::int64_t t = 0;
  double y = 0.0;
  if (last != nullptr && last->is_array() && last->as_array().size() == 2) {
    const TomlValue& a = last->as_array()[0];
    const TomlValue& b = last->as_array()[1];
    if (a.is_int() && a.as_int() <= INT64_MAX - 1'000'000) t = a.as_int() + 1'000'000;
    if (b.is_float()) y = b.as_float();
    else if (b.is_int()) y = static_cast<double>(b.as_int());
  }
  return TomlValue::array({TomlValue::integer(t), TomlValue::real(y)});
}

TomlValue with_element(const TomlValue& array, std::size_t i, TomlValue v) {
  TomlValue out = array.is_array() ? array : TomlValue::array();
  if (i < out.as_array().size()) out.as_array()[i] = std::move(v);
  return out;
}

TomlValue without_element(const TomlValue& array, std::size_t i) {
  TomlValue out = array.is_array() ? array : TomlValue::array();
  if (i < out.as_array().size()) out.as_array().erase(out.as_array().begin() + static_cast<std::ptrdiff_t>(i));
  return out;
}

TomlValue swapped(const TomlValue& array, std::size_t i, std::size_t j) {
  TomlValue out = array.is_array() ? array : TomlValue::array();
  if (i < out.as_array().size() && j < out.as_array().size()) std::swap(out.as_array()[i], out.as_array()[j]);
  return out;
}

TomlValue appended(const TomlValue& array, TomlValue v) {
  TomlValue out = array.is_array() ? array : TomlValue::array();
  out.as_array().push_back(std::move(v));
  return out;
}

}  // namespace sim::gui::editor_panels
