// SPDX-License-Identifier: MIT
// src/core/config/exploratory.hpp (sim_core). The exploratory mark of CH10 10.1.6: S2 judges after fill, with no
// opt-in key, whether the run selects an experimental variant, enumeration value or key (EXPERIMENTAL_VARIANT),
// gives a REFERENCE key a value other than its registry default or class value (REFERENCE_CHANGED), or selects a
// validation variant or value outside a scenario of meta.purpose VALIDATION or TEST (VALIDATION_VARIANT). It reads
// the class of every variant and enumeration value (CH00 0.6.3) and the layer of every key (CH00 0.7). The mark
// refuses nothing and changes neither C nor H_cfg. The manifest (CH12 Algorithm 12.3) takes
// flags.experimental_marks from it; S3 adds the combination token SCN_BLAIRGEO.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/context.hpp"
#include "core/config/layers.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::core::config {

// The reasons in the order of the CH10 10.1.6 table (and of CH12 Algorithm 12.3).
enum class ExploratoryReason : std::uint8_t { kExperimentalVariant, kReferenceChanged, kValidationVariant };

// EXPERIMENTAL_VARIANT, REFERENCE_CHANGED, VALIDATION_VARIANT.
std::string_view reason_token(ExploratoryReason r) noexcept;

// One cause of a reason. what is "<item_id>:<variant>" for a variant of an item in U, "<path>=<VALUE>" for an
// enumeration value, and "<path>" for a key whose value differs from its registry default or class value (an
// experimental key without default: present in C). Paths are configuration paths; an element field is written as
// in messages, target[<name>].<field> (CH10 10.5.3).
struct ExploratoryCause {
  ExploratoryReason reason = ExploratoryReason::kExperimentalVariant;
  std::string what;
};

struct ExploratoryMarks {
  std::vector<ExploratoryCause> causes;         // ascending by (reason, what), no duplicates
  // CH12 12.7.1 flags.experimental_marks: the EXPERIMENTAL_VARIANT causes that the manifest's models[].class and
  // models[].experimental_values do not show (experimental keys, element fields of experimental class or value,
  // SCN_BLAIRGEO). ASCII order, no duplicates.
  std::vector<std::string> experimental_marks;

  bool exploratory() const noexcept { return !causes.empty(); }
  bool has(ExploratoryReason r) const noexcept;
  // Each reason that has a cause once, in table order.
  std::vector<ExploratoryReason> reasons() const;
  // An experimental selection found after S2 (S3: SCN_BLAIRGEO, CH10 10.3.2): an EXPERIMENTAL_VARIANT cause and an
  // element of experimental_marks.
  void add_experimental_mark(std::string mark);
};

struct ExploratoryInput {
  const serial::TomlValue& c;              // C after fill and the S2 rules; [[target]] still in the order of d
  const Merged& d;                         // the merged tree before fill
  const Schema& schema;
  const registry::Registry& reg;
  const VariantMap& variants;              // run variant of every ACTIVE item
  std::span<const std::string> used;       // U
  std::span<const std::string> classes;    // track classes of the run
};

ExploratoryMarks exploratory_marks(const ExploratoryInput& in);

}  // namespace sim::core::config
