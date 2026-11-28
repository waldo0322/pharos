// SPDX-License-Identifier: MIT
#include "gui/panels/tables/validation_table.hpp"

#include <array>
#include <charconv>

#include "gui/panels/tables/table_common.hpp"

namespace sim::gui::tables {

namespace {

constexpr std::array<ValidationCol, kValidationColCount> kAll{ValidationCol::CLASS, ValidationCol::RULE,
                                                              ValidationCol::SOURCE, ValidationCol::PATH,
                                                              ValidationCol::VALUE, ValidationCol::TEXT};

std::optional<std::int64_t> parse_int(std::string_view s) noexcept {
  std::int64_t v = 0;
  const std::from_chars_result r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc{} || r.ptr != s.data() + s.size()) return std::nullopt;
  return v;
}

}  // namespace

std::string_view validation_column_name(ValidationCol c) noexcept {
  switch (c) {
    case ValidationCol::CLASS: return "class";
    case ValidationCol::RULE: return "rule";
    case ValidationCol::SOURCE: return "source";
    case ValidationCol::PATH: return "path";
    case ValidationCol::VALUE: return "value";
    case ValidationCol::TEXT: return "text";
  }
  return {};
}

std::string_view validation_cell(const ValidationMessage& m, ValidationCol c) noexcept {
  switch (c) {
    case ValidationCol::CLASS: return m.cls;
    case ValidationCol::RULE: return m.rule;
    case ValidationCol::SOURCE: return m.source;
    case ValidationCol::PATH: return m.path;
    case ValidationCol::VALUE: return m.value;
    case ValidationCol::TEXT: return m.text;
  }
  return {};
}

bool validation_passes(const ValidationMessage& m, const ValidationFilter& f) noexcept {
  switch (f.cls) {
    case ValidationFilter::Class::ALL: break;
    case ValidationFilter::Class::ERRORS: if (!m.cls.starts_with("E-")) return false; break;
    case ValidationFilter::Class::WARNINGS: if (!m.cls.starts_with("W-")) return false; break;
  }
  if (f.text.empty()) return true;
  for (ValidationCol c : kAll) {
    if (contains_ascii_nocase(validation_cell(m, c), f.text)) return true;
  }
  return false;
}

std::vector<std::size_t> visible_messages(std::span<const ValidationMessage> messages, const ValidationFilter& f) {
  std::vector<std::size_t> out;
  for (std::size_t i = 0; i < messages.size(); ++i) {
    if (validation_passes(messages[i], f)) out.push_back(i);
  }
  return out;
}

ValidationCounts count_messages(std::span<const ValidationMessage> messages) noexcept {
  ValidationCounts n;
  for (const ValidationMessage& m : messages) {
    if (m.cls.starts_with("E-")) ++n.errors;
    if (m.cls.starts_with("W-")) ++n.warnings;
  }
  return n;
}

std::string validation_line(const ValidationMessage& m) {
  std::string s;
  s.reserve(16 + m.cls.size() + m.rule.size() + m.source.size() + m.path.size() + m.value.size() + m.text.size());
  s.append(m.cls).append(" ").append(m.rule).append(" ").append(m.source).append(" ");
  s.append(m.path).append(" = ").append(m.value).append(": ").append(m.text);
  return s;
}

std::optional<TargetLocation> target_location(std::string_view source) {
  constexpr std::string_view kHead = "target[";
  if (!source.starts_with(kHead)) return std::nullopt;
  // The name may itself hold ']' or '#': the TargetId and the time are the last "]#<int>@<int>".
  const std::size_t at = source.rfind('@');
  const std::size_t hash = source.rfind("]#", at);
  if (at == std::string_view::npos || hash == std::string_view::npos || hash < kHead.size()) return std::nullopt;
  const std::optional<std::int64_t> id = parse_int(source.substr(hash + 2, at - hash - 2));
  const std::optional<std::int64_t> t = parse_int(source.substr(at + 1));
  if (!id || !t) return std::nullopt;
  return TargetLocation{std::string(source.substr(kHead.size(), hash - kHead.size())), *id, *t};
}

}  // namespace sim::gui::tables
