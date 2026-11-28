// SPDX-License-Identifier: MIT
// The save serializer of the editor (CH13 13.3.3): the scenario layer in the canonical form of CH10 10.1.8 rules 1 - 4
// (encoding, section order, key order, value text), with the first line "# saved by PHAROS <version>" and without
// rule 5 (only the keys of the layer are written) and without meta.resolution. Keys the schema does not know are
// kept: inside their table after the known keys in key byte order; unknown top-level sections after [gui] and before
// [[target_group]] in name order. Algorithm 13.3 validates exactly these bytes when the document is not saved.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/config/schema.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::gui::editor {

// SPEC-GAP: 13.3.3 gives the first line but not whether the two comment lines of 10.1.8 rule 1 stay;
// the saved file has the one line "# saved by PHAROS <version>" and no SPDX line.
std::string save_text(const serial::TomlValue& layer, const core::config::Schema& schema, std::string_view version);

// Configuration paths of the layer that the schema does not know (13.3.3 "unknown keys" list), in the order the
// serializer writes them. Element fields are given as target[<index>].<field>.
std::vector<std::string> unknown_keys(const serial::TomlValue& layer, const core::config::Schema& schema);

}  // namespace sim::gui::editor
