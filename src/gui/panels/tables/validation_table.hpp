// SPDX-License-Identifier: MIT
// The validation-message mode of EVENTS in EDIT and READY (CH13 13.2.10, 13.3.4), headless: the six columns of a
// CH10 10.5.3 message (class, rule, source, path, value, text), the class and text filters, the counts, the line
// form of a message for copying, and the target location of a target-check message (13.3.4: such a message moves
// the target editor and the preview to that time).
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/panels/tables/validation_message.hpp"

namespace sim::gui::tables {

enum class ValidationCol : std::uint8_t { CLASS, RULE, SOURCE, PATH, VALUE, TEXT };
inline constexpr int kValidationColCount = 6;

// Column head: the 10.5.3 field name (class, rule, source, path, value, text), not translated.
std::string_view validation_column_name(ValidationCol c) noexcept;
// Screen text and exact copy of a cell (the message strings as they are).
std::string_view validation_cell(const ValidationMessage& m, ValidationCol c) noexcept;

struct ValidationFilter {
  enum class Class : std::uint8_t { ALL, ERRORS, WARNINGS };
  Class cls = Class::ALL;
  std::string text;  // ASCII case-insensitive substring of any of the six cells
  bool operator==(const ValidationFilter&) const = default;
};
bool validation_passes(const ValidationMessage& m, const ValidationFilter& f) noexcept;
// Indices of the messages that pass f, in list order (the order of CH10 10.5.1).
std::vector<std::size_t> visible_messages(std::span<const ValidationMessage> messages, const ValidationFilter& f);

struct ValidationCounts {
  std::size_t errors = 0;    // class E-CFG
  std::size_t warnings = 0;  // class W-*
};
ValidationCounts count_messages(std::span<const ValidationMessage> messages) noexcept;

// The 10.5.3 line "<class> <rule> <source> <path> = <value>: <text>" (the copy of a whole message).
std::string validation_line(const ValidationMessage& m);

// "target[<name>]#<TargetId>@<t_us>" (10.5.3 target-check source) as its parts, or nullopt for any other source.
struct TargetLocation {
  std::string name;
  std::int64_t target_id = 0;
  Time t_us = 0;
};
std::optional<TargetLocation> target_location(std::string_view source);

}  // namespace sim::gui::tables
