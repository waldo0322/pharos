// SPDX-License-Identifier: MIT
// src/core/config/s1.hpp (sim_core). Stage S1 of CH10 10.1.5: per file (and per value of layers L4 and L5) the
// file kind (10.1.2), the format version (10.1.10), the keys, types, enumerations, ranges, lengths and patterns of
// the schema (10.1.1, 10.1.7) and the section rules of the file kinds and layers (10.1.4, 10.1.8, 10.2.1).
#pragma once

#include "core/config/layers.hpp"
#include "core/config/schema.hpp"

namespace sim::core::config {

struct S1Options {
  bool allow_unknown_keys = false;  // --allow-unknown-keys: CFG_UNKNOWN_KEY becomes W-CFGUNKNOWN, the key is dropped
};

// meta.resolution of a parsed scenario tree; kNone when absent or not CONFIG / FULL (S1 reports bad values).
Resolution read_resolution(const serial::TomlValue& tree);

// S1 of a file layer. Converts integers of float64 places to reals (10.1.1), sets layer.format_minor and
// layer.resolution, and drops unknown keys when they are warnings.
void s1_check_file(const Schema& schema, Layer& layer, const S1Options& opt, ValidationLog& log);

// S1 of the values of a layer L4 or L5 (CH10 10.1.7: each value is a tree of its layer). A path that does not
// follow the grammar is left to S2 (CFG_PATH).
void s1_check_assignments(const Schema& schema, Layer& layer, const S1Options& opt, ValidationLog& log);

}  // namespace sim::core::config
