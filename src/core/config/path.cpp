// SPDX-License-Identifier: MIT
// src/core/config/path.cpp (sim_core). See path.hpp.
#include "core/config/path.hpp"

namespace sim::core::config {
namespace {

bool name_char(char c) noexcept {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

bool letter(char c) noexcept { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

}  // namespace

std::string ConfigPath::plain() const {
  std::string s;
  for (const PathSegment& seg : segments) {
    if (!s.empty()) s.push_back('.');
    s.append(seg.name);
  }
  return s;
}

std::optional<ConfigPath> parse_path(std::string_view text, std::string* why) {
  auto fail = [why](std::string msg) -> std::optional<ConfigPath> {
    if (why != nullptr) *why = std::move(msg);
    return std::nullopt;
  };
  ConfigPath p;
  std::size_t i = 0;
  while (true) {
    PathSegment seg;
    const std::size_t start = i;
    while (i < text.size() && name_char(text[i])) ++i;
    if (i == start) return fail("empty path segment at byte " + std::to_string(start));
    seg.name = std::string(text.substr(start, i - start));
    if (i < text.size() && text[i] == '[') {
      const std::size_t s0 = ++i;
      while (i < text.size() && text[i] != ']') ++i;
      if (i == text.size()) return fail("selector without ']'");
      const std::string_view sel = text.substr(s0, i - s0);
      if (sel.empty() || sel.size() > 32 || !letter(sel[0])) return fail("selector does not follow the grammar");
      for (char c : sel) {
        if (!name_char(c)) return fail("selector does not follow the grammar");
      }
      seg.selector = std::string(sel);
      ++i;
    }
    p.segments.push_back(std::move(seg));
    if (i == text.size()) return p;
    if (text[i] != '.') return fail("unexpected byte at " + std::to_string(i));
    ++i;
  }
}

ParsedSet parse_set(std::string_view argument) {
  ParsedSet r;
  const auto eq = argument.find('=');
  if (eq == std::string_view::npos) {
    r.assignment.path = std::string(argument);
    return r;
  }
  r.has_equals = true;
  r.assignment.path = std::string(argument.substr(0, eq));
  std::string line = "x = ";
  line.append(argument.substr(eq + 1));
  line.push_back('\n');
  auto parsed = serial::parse_toml(line);
  r.issues = std::move(parsed.issues);
  if (r.issues.empty()) {
    if (const serial::TomlValue* x = parsed.root.find("x")) {
      r.assignment.value = *x;
      r.assignment.value.set_pos({});
    }
  }
  return r;
}

}  // namespace sim::core::config
