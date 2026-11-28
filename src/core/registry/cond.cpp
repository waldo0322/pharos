// SPDX-License-Identifier: MIT
// src/core/registry/cond.cpp: parser and evaluator of the CH10 10.1.6a condition grammar.
#include "core/registry/cond.hpp"

#include "core/registry/ids.hpp"

namespace sim::core::registry {
namespace {

// Splits text at every occurrence of sep (the separators " or " and " and " never occur inside an atom, whose
// tokens hold no spaces).
std::vector<std::pair<std::size_t, std::string_view>> split(std::string_view text, std::size_t base,
                                                            std::string_view sep) {
  std::vector<std::pair<std::size_t, std::string_view>> out;
  std::size_t start = 0;
  while (true) {
    const auto p = text.find(sep, start);
    out.emplace_back(base + start, text.substr(start, p == std::string_view::npos ? std::string_view::npos : p - start));
    if (p == std::string_view::npos) return out;
    start = p + sep.size();
  }
}

bool token(std::string_view s) noexcept {
  if (s.empty()) return false;
  for (char c : s) {
    if (c == ' ' || static_cast<unsigned char>(c) < 0x21 || static_cast<unsigned char>(c) > 0x7E) return false;
  }
  return true;
}

bool consume(std::string_view& s, std::string_view prefix) noexcept {
  if (s.substr(0, prefix.size()) != prefix) return false;
  s.remove_prefix(prefix.size());
  return true;
}

std::optional<Atom> parse_atom(std::string_view s, std::string& why) {
  Atom a;
  if (s == "always") return a;
  if (s == "group") {
    a.kind = AtomKind::kGroup;
    return a;
  }
  std::string_view rest = s;
  if (consume(rest, "variant ")) {
    const auto ne = rest.find(" != ");
    const auto eq = rest.find(" = ");
    const bool is_ne = ne != std::string_view::npos;
    const auto at = is_ne ? ne : eq;
    if (at == std::string_view::npos) {
      why = "variant atom without = or !=";
      return std::nullopt;
    }
    a.kind = is_ne ? AtomKind::kVariantNe : AtomKind::kVariantEq;
    a.subject = std::string(rest.substr(0, at));
    a.value = std::string(rest.substr(at + (is_ne ? 4 : 3)));
    if (!is_item_id(a.subject)) {
      why = "variant atom names no item ID";
      return std::nullopt;
    }
    if (!is_variant_name(a.value)) {
      why = "variant atom value is no variant name";
      return std::nullopt;
    }
    return a;
  }
  if (consume(rest, "plugin ")) {
    a.kind = AtomKind::kPlugin;
    a.subject = std::string(rest);
    if (!is_alg_id(a.subject)) {
      why = "plugin atom names no ALG ID";
      return std::nullopt;
    }
    return a;
  }
  if (consume(rest, "class ")) {
    a.kind = AtomKind::kClass;
    if (rest != "AIRCRAFT") {
      why = "class atom is not AIRCRAFT";
      return std::nullopt;
    }
    return a;
  }
  if (consume(rest, "kind ")) {
    a.kind = AtomKind::kKind;
    a.subject = std::string(rest);
    if (!is_variant_name(a.subject)) {
      why = "kind atom value is no kind name";
      return std::nullopt;
    }
    return a;
  }
  if (consume(rest, "key ")) {
    const auto eq = rest.find(" = ");
    if (eq == std::string_view::npos) {
      why = "key atom without =";
      return std::nullopt;
    }
    a.kind = AtomKind::kKeyEq;
    a.subject = std::string(rest.substr(0, eq));
    a.value = std::string(rest.substr(eq + 3));
    if (!is_config_path(a.subject) || !token(a.value)) {
      why = "key atom path or value malformed";
      return std::nullopt;
    }
    return a;
  }
  const bool undeclared = consume(rest, "undeclared ");
  if (undeclared || consume(rest, "declared ")) {
    a.kind = undeclared ? AtomKind::kUndeclared : AtomKind::kDeclared;
    a.subject = std::string(rest);
    if (!is_config_path(a.subject)) {
      why = "declared atom path malformed";
      return std::nullopt;
    }
    return a;
  }
  if (consume(rest, "explicit >= ")) {
    a.kind = AtomKind::kExplicitAtLeast;
    if (rest.empty() || rest.size() > 18) {
      why = "explicit atom count malformed";
      return std::nullopt;
    }
    for (char c : rest) {
      if (c < '0' || c > '9') {
        why = "explicit atom count malformed";
        return std::nullopt;
      }
      a.count = a.count * 10 + (c - '0');
    }
    return a;
  }
  why = "unknown atom";
  return std::nullopt;
}

}  // namespace

std::optional<Cond> parse_cond(std::string_view text, CondError* error) {
  Cond c;
  for (const auto& [toff, term_text] : split(text, 0, " or ")) {
    std::vector<Atom> term;
    for (const auto& [aoff, atom_text] : split(term_text, toff, " and ")) {
      std::string why;
      auto a = parse_atom(atom_text, why);
      if (!a) {
        if (error) *error = CondError{aoff, why + ": '" + std::string(atom_text) + "'"};
        return std::nullopt;
      }
      term.push_back(std::move(*a));
    }
    c.terms.push_back(std::move(term));
  }
  return c;
}

bool evaluate(const Atom& a, const CondContext& ctx) {
  switch (a.kind) {
    case AtomKind::kAlways: return true;
    case AtomKind::kVariantEq: return ctx.variant_of(a.subject) == a.value;
    case AtomKind::kVariantNe: return ctx.variant_of(a.subject) != a.value;
    case AtomKind::kPlugin: return ctx.plugin_listed(a.subject);
    case AtomKind::kClass: return ctx.has_aircraft();
    case AtomKind::kKind: return ctx.has_kind(a.subject);
    case AtomKind::kGroup: return ctx.has_group();
    case AtomKind::kKeyEq: return ctx.key_equals(a.subject, a.value);
    case AtomKind::kDeclared: return ctx.declared(a.subject);
    case AtomKind::kUndeclared: return !ctx.declared(a.subject);
    case AtomKind::kExplicitAtLeast: return ctx.explicit_count() >= a.count;
  }
  return false;
}

bool evaluate(const Cond& c, const CondContext& ctx) {
  for (const auto& term : c.terms) {
    bool all = true;
    for (const Atom& a : term) {
      if (!evaluate(a, ctx)) {
        all = false;
        break;
      }
    }
    if (all) return true;
  }
  return false;
}

bool uses_atom(const Cond& c, AtomKind kind) {
  for (const auto& term : c.terms) {
    for (const Atom& a : term) {
      if (a.kind == kind) return true;
    }
  }
  return false;
}

}  // namespace sim::core::registry
