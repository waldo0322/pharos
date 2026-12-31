// SPDX-License-Identifier: MIT
// English screen strings of CH13 13.5.3, checked and embedded by src/gui/strings/gen_strings.cpp.
//
// Call forms the key check scans for (src/gui/**): tr("key"), fmt("key", ...) and K("key"). Keys follow the
// parameter-key regex of 00 0.6.1a. IDs, configuration keys, enumeration values, event names, rule tokens, unit
// symbols and numbers are never translated and never come from the table.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

namespace sim::gui {

struct VariantText {
  const char* name;
  const char* tooltip;
  bool recognized;
};

// Look up a recorded code for selectors, audit rows and reports. Keep the raw code in exact details.
VariantText variant_text(std::string_view code);
std::string variant_cell(std::string_view recorded, std::string_view owner = {});
VariantText variant_text(std::string_view code, std::string_view owner);

// The name and the tooltip of a recorded outcome: the reason of an event, the end of a look or of a track, and the
// details of a failed target. A setting with the same code keeps the text of variant_text(code).
VariantText outcome_text(std::string_view recorded);
std::string outcome_cell(std::string_view recorded);

// Marks a key literal kept in a table (for example a screen title key) for the key check. Identity at run time.
constexpr std::string_view K(std::string_view key) noexcept { return key; }

struct StringRow {
  const char* key;
  const char* en;
};
std::span<const StringRow> string_rows() noexcept;  // generated: sorted by key bytes, keys unique

struct FmtArg {
  std::string_view name;
  std::string_view value;
};

// Replaces each {name} by its value; an unknown {name} is left as it is.
std::string format_placeholders(std::string_view text, std::initializer_list<FmtArg> args);

// ^[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*)+$, the parameter-key regex of 00 0.6.1a.
constexpr bool is_string_key(std::string_view key) noexcept {
  std::size_t segments = 0;
  std::size_t i = 0;
  for (;;) {
    if (i >= key.size() || key[i] < 'a' || key[i] > 'z') return false;
    ++i;
    while (i < key.size() && ((key[i] >= 'a' && key[i] <= 'z') || (key[i] >= '0' && key[i] <= '9') || key[i] == '_')) ++i;
    ++segments;
    if (i == key.size()) return segments >= 2;
    if (key[i] != '.') return false;
    ++i;
  }
}

class Strings {
 public:
  // An unknown key gives the key itself (the build check prevents it).
  const char* tr(std::string_view key) const;
  std::string fmt(std::string_view key, std::initializer_list<FmtArg> args) const;

  const StringRow* find(std::string_view key) const noexcept;
 private:
  std::span<const StringRow> rows_ = string_rows();
};

const char* supplied_template_text(std::string_view id, bool description = false);
const char* supplied_example_title(const Strings& strings, std::string_view scenario_id);

}  // namespace sim::gui
