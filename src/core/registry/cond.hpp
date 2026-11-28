// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/registry/cond.hpp. The condition grammar `cond` of CH10 10.1.6a, used by the registry fields used_if,
// required_if and default_if.when (CH02 2.8.1):
//   cond := term ( " or " term )*        term := atom ( " and " atom )*      ("and" binds tighter)
//   atom := "always" | "variant " ID " = " NAME | "variant " ID " != " NAME | "plugin " ID
//         | "class " "AIRCRAFT" | "kind " KIND | "group" | "key " PATH " = " VALUE
//         | "declared " PATH | "undeclared " PATH | "explicit >= " INT
// A parsed condition is a disjunction of conjunctions, the shape the precedence gives. Evaluation asks a
// CondContext for the facts of the merged tree; the configuration resolver implements the context (tree-wide or
// for one [[target]] / [[target_group]] element, CH10 10.1.6a element evaluation).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sim::core::registry {

enum class AtomKind : std::uint8_t {
  kAlways,
  kVariantEq,
  kVariantNe,
  kPlugin,
  kClass,
  kKind,
  kGroup,
  kKeyEq,
  kDeclared,
  kUndeclared,
  kExplicitAtLeast,
};

struct Atom {
  AtomKind kind = AtomKind::kAlways;
  std::string subject;     // item ID (variant, plugin), target kind (kind), path (key, declared, undeclared)
  std::string value;       // variant name (variant), value text (key)
  std::int64_t count = 0;  // explicit
};

struct Cond {
  std::vector<std::vector<Atom>> terms;  // true when every atom of at least one term is true
};

struct CondError {
  std::size_t offset = 0;  // byte offset of the atom that failed
  std::string message;     // English, fixed template
};

// Parses one condition. On failure returns nothing and fills *error when given.
std::optional<Cond> parse_cond(std::string_view text, CondError* error = nullptr);

// Facts of the merged tree that the atoms read (CH10 10.1.6a meanings).
class CondContext {
 public:
  virtual ~CondContext() = default;
  // The run variant of an item: the [models] declaration, else the registry default variant.
  virtual std::string_view variant_of(std::string_view item_id) const = 0;
  // ID in policy.plugins.
  virtual bool plugin_listed(std::string_view alg_id) const = 0;
  // The atom class AIRCRAFT: an explicit target of physical class AIRCRAFT, or a [[target_group]] element of kind
  // AIRCRAFT (count = 0 counts).
  virtual bool has_aircraft() const = 0;
  // An explicit target of that kind.
  virtual bool has_kind(std::string_view kind) const = 0;
  // At least one [[target_group]] element.
  virtual bool has_group() const = 0;
  // The value at path (declared, else the registry default) spelled as value; target.<f> and target_group.<f>
  // paths hold when one element satisfies it; an unprefixed path in element evaluation is the element's field.
  virtual bool key_equals(std::string_view path, std::string_view value) const = 0;
  // Path declared in the merged tree before fill (layers 2 - 5); registry defaults are not declarations.
  virtual bool declared(std::string_view path) const = 0;
  // Number of explicit [[target]] elements.
  virtual std::int64_t explicit_count() const = 0;
};

bool evaluate(const Cond& c, const CondContext& ctx);
bool evaluate(const Atom& a, const CondContext& ctx);

// True when the condition uses an atom of the kind (sim_regtool: declared and undeclared only in required_if and
// default_if; the key-atom cycle rule).
bool uses_atom(const Cond& c, AtomKind kind);

}  // namespace sim::core::registry
