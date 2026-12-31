// SPDX-License-Identifier: MIT
// src/core/registry/ids.cpp: hand-written matchers equivalent to the CH00 0.6.1a regular expressions.
#include "core/registry/ids.hpp"

#include <array>

namespace sim::core::registry {
namespace {

constexpr std::array<std::string_view, 18> kAreas = {"DOC", "SYS", "ARC", "EXE", "GEO", "TGT", "RAD", "TRK", "RRM",
                                                     "PLN", "ALG", "SCN", "EVL", "LOG", "GUI", "VV",  "EXP", "PUB"};

bool upper_or_digit(char c) noexcept { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
bool lower(char c) noexcept { return c >= 'a' && c <= 'z'; }
bool digit(char c) noexcept { return c >= '0' && c <= '9'; }
bool lower_digit_us(char c) noexcept { return lower(c) || digit(c) || c == '_'; }

// [A-Z0-9]+(-[A-Z0-9]+)*
bool dashed_upper(std::string_view s) noexcept {
  if (s.empty() || s.front() == '-' || s.back() == '-') return false;
  bool prev_dash = false;
  for (char c : s) {
    if (c == '-') {
      if (prev_dash) return false;
      prev_dash = true;
    } else if (upper_or_digit(c)) {
      prev_dash = false;
    } else {
      return false;
    }
  }
  return true;
}

// Splits "<head>-v<k>" and checks k = [1-9][0-9]* (CH00 0.6.1a; item versions start at 1, 0.6.3); returns the head or
// an empty view.
std::string_view versioned_head(std::string_view s, long long* version) noexcept {
  const auto v = s.rfind("-v");
  if (v == std::string_view::npos || v == 0 || v + 2 >= s.size()) return {};
  const std::string_view k = s.substr(v + 2);
  // [1-9][0-9]* of at most 18 digits, so that the version fits the int64 field version (CH02 2.8.1)
  if (k[0] == '0' || k.size() > 18) return {};
  long long n = 0;
  for (char c : k) {
    if (!digit(c)) return {};
    n = n * 10 + (c - '0');
  }
  if (version) *version = n;
  return s.substr(0, v);
}

bool numbered(std::string_view s, std::string_view prefix, std::size_t digits) noexcept {
  if (s.size() != prefix.size() + digits || s.substr(0, prefix.size()) != prefix) return false;
  for (char c : s.substr(prefix.size())) {
    if (!digit(c)) return false;
  }
  return true;
}

bool area_numbered(std::string_view s, std::string_view kind) noexcept {
  if (s.size() < kind.size() + 6 || s.substr(0, kind.size()) != kind || s[kind.size()] != '-') return false;
  const std::string_view rest = s.substr(kind.size() + 1);
  const auto dash = rest.find('-');
  if (dash == std::string_view::npos || !is_area_code(rest.substr(0, dash))) return false;
  return numbered(rest.substr(dash + 1), "", 3);
}

bool key_segment(std::string_view seg, bool placeholder_ok) noexcept {
  if (placeholder_ok && seg == "<class>") return true;
  if (seg.empty() || !lower(seg.front())) return false;
  for (char c : seg) {
    if (!lower_digit_us(c)) return false;
  }
  return true;
}

}  // namespace

bool is_area_code(std::string_view s) noexcept {
  for (std::string_view a : kAreas) {
    if (a == s) return true;
  }
  return false;
}

bool is_mdl_id(std::string_view s) noexcept {
  if (s.size() < 4 || s.substr(0, 4) != "MDL-") return false;
  const std::string_view head = versioned_head(s, nullptr);
  if (head.size() < 5) return false;
  const std::string_view rest = head.substr(4);
  const auto dash = rest.find('-');
  return dash != std::string_view::npos && is_area_code(rest.substr(0, dash)) && dashed_upper(rest.substr(dash + 1));
}

bool is_alg_id(std::string_view s) noexcept {
  if (s.size() < 4 || s.substr(0, 4) != "ALG-") return false;
  const std::string_view head = versioned_head(s, nullptr);
  return head.size() > 4 && dashed_upper(head.substr(4));
}

bool is_inf_id(std::string_view s) noexcept {
  if (s.size() < 4 || s.substr(0, 4) != "INF-") return false;
  const std::string_view head = versioned_head(s, nullptr);
  return head.size() > 4 && dashed_upper(head.substr(4));
}

bool is_item_id(std::string_view s) noexcept { return is_mdl_id(s) || is_alg_id(s) || is_inf_id(s); }

bool is_extension_id(std::string_view s) noexcept { return is_alg_id(s) && s.substr(0, 8) == "ALG-EXT-"; }

long long item_version(std::string_view id) noexcept {
  long long v = -1;
  if (!is_item_id(id) || versioned_head(id, &v).empty()) return -1;
  return v;
}

std::string_view mdl_area(std::string_view id) noexcept {
  if (!is_mdl_id(id)) return {};
  const std::string_view rest = id.substr(4);
  return rest.substr(0, rest.find('-'));
}

bool is_variant_name(std::string_view s) noexcept {
  return !s.empty() && s.front() >= 'A' && s.front() <= 'Z' && dashed_upper(s);
}

bool is_param_key(std::string_view s) noexcept {
  std::size_t segments = 0;
  std::size_t start = 0;
  while (true) {
    const auto dot = s.find('.', start);
    const std::string_view seg = s.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
    if (!key_segment(seg, segments > 0)) return false;
    ++segments;
    if (dot == std::string_view::npos) break;
    start = dot + 1;
  }
  return segments >= 2;
}

bool is_config_path(std::string_view s) noexcept {
  std::size_t start = 0;
  while (true) {
    const auto dot = s.find('.', start);
    const std::string_view seg = s.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
    if (!key_segment(seg, false)) return false;
    if (dot == std::string_view::npos) return true;
    start = dot + 1;
  }
}

bool is_prm_id(std::string_view s) noexcept { return numbered(s, "PRM-", 3); }
bool is_adr_id(std::string_view s) noexcept { return numbered(s, "ADR-", 4); }

bool is_eq_id(std::string_view s) noexcept {
  if (s.size() < 8 || s.substr(0, 3) != "EQ-") return false;
  const std::string_view rest = s.substr(3);   // "06-012" or "D-001"
  if (rest.size() == 6 && digit(rest[0]) && digit(rest[1]) && rest[2] == '-') return numbered(rest.substr(3), "", 3);
  if (rest.size() == 5 && rest[0] >= 'A' && rest[0] <= 'F' && rest[1] == '-') return numbered(rest.substr(2), "", 3);
  return false;
}

bool is_tv_id(std::string_view s) noexcept { return area_numbered(s, "TV"); }
bool is_tst_id(std::string_view s) noexcept { return area_numbered(s, "TST"); }

namespace {

// ^[a-z][a-z0-9]*([-.][a-z0-9]+)*$
bool bib_key(std::string_view key) noexcept {
  if (key.empty() || !lower(key.front()) || key.back() == '-' || key.back() == '.') return false;
  bool prev_sep = false;
  for (char c : key) {
    if (c == '-' || c == '.') {
      if (prev_sep) return false;
      prev_sep = true;
    } else if (lower(c) || digit(c)) {
      prev_sep = false;
    } else {
      return false;
    }
  }
  return true;
}

// "<key>" or "<key>, <locator>"
bool citation_element(std::string_view el) noexcept {
  const auto comma = el.find(", ");
  if (!bib_key(el.substr(0, comma))) return false;
  if (comma == std::string_view::npos) return true;
  const std::string_view loc = el.substr(comma + 2);
  return !loc.empty() && loc.find(';') == std::string_view::npos && loc.find(']') == std::string_view::npos;
}

template <class Pred>
bool all_elements(std::string_view s, Pred pred) noexcept {
  std::size_t start = 0;
  while (true) {
    const auto semi = s.find("; ", start);
    const std::string_view el = s.substr(start, semi == std::string_view::npos ? std::string_view::npos : semi - start);
    if (!pred(el)) return false;
    if (semi == std::string_view::npos) return true;
    start = semi + 2;
  }
}

}  // namespace

bool is_citation(std::string_view s) noexcept { return all_elements(s, citation_element); }

bool is_ext_label(std::string_view s) noexcept {
  if (s.substr(0, 4) != "EXT:") return false;
  const std::string_view label = s.substr(4);
  if (label.empty() || label.size() > 32) return false;
  for (char c : label) {
    if (!upper_or_digit(c) && !lower(c) && c != '_' && c != '-') return false;
  }
  return true;
}

bool is_source(std::string_view s, bool extension_entry) noexcept {
  return all_elements(s, [extension_entry](std::string_view el) {
    return is_adr_id(el) || citation_element(el) || (extension_entry && is_ext_label(el));
  });
}

bool is_format_version(std::string_view s) noexcept {
  const auto dot = s.find('.');
  if (dot == std::string_view::npos || dot == 0 || dot + 1 >= s.size()) return false;
  for (std::string_view part : {s.substr(0, dot), s.substr(dot + 1)}) {
    if (part.size() > 1 && part[0] == '0') return false;
    for (char c : part) {
      if (!digit(c)) return false;
    }
  }
  return true;
}

std::string config_prefix(std::string_view alg_id) {
  if (!is_alg_id(alg_id)) return {};
  const std::string_view head = versioned_head(alg_id, nullptr).substr(4);
  std::string out;
  out.reserve(head.size());
  for (char c : head) {
    if (c == '-') out.push_back('_');
    else if (c >= 'A' && c <= 'Z') out.push_back(static_cast<char>(c - 'A' + 'a'));
    else out.push_back(c);
  }
  return out;
}

}  // namespace sim::core::registry
