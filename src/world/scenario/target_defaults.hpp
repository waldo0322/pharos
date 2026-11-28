// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/target_defaults.hpp (sim_world). The defaults that fill (CH10 EQ-10-001) gives an explicit
// [[target]] element of C, for a target element that stage S3 builds itself: a generated member (10.4.1). A member
// is an explicit [[target]] of the FULL file on re-reading (10.4.4 item 1), so it must already hold every active
// per-target key with its default for the re-read file to have the same bytes and H_scn (REQ-SCN-015). Also the value
// a member gets for a field its group passes but does not write (10.3.7).

#include <optional>
#include <string_view>

#include "core/config/context.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::world::scenario {

class TargetDefaults {
 public:
  // The run variants are ResolvedConfig::variants (every item of U at its run variant; C's [models] holds only the
  // items of two or more variants, CH10 10.1.4). Both arguments must outlive the object.
  TargetDefaults(const core::config::Schema& schema, const core::config::ResolvedConfig& c);

  // Adds to el every TARGET-scope key of the schema that is active in the run (10.1.6a), absent from el, and has a
  // default or a default_if that holds for el as it was before the call.
  void apply(serial::TomlValue& el) const;

  // A field the group element passes to its members (10.3.7: cue_*, rcs.*, aircraft.*, life_us; field without the
  // prefix target.): the group's value, else the registry default of target.<field> for a member of the group (a
  // default given only under a kind condition is evaluated with the kind AIRCRAFT-RANDOM; config::member_default).
  // Nothing when neither exists.
  std::optional<serial::TomlValue> passed(const serial::TomlValue& group, std::string_view field) const;

 private:
  const core::config::Schema& schema_;
  const core::config::ResolvedConfig& c_;
};

}  // namespace sim::world::scenario
