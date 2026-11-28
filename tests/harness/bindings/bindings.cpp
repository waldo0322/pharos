// SPDX-License-Identifier: MIT
// tests/harness/bindings/bindings.cpp. Union of the per-family binding tables.
#include "bindings/bindings.hpp"

#include <vector>

namespace sim::test::tv {

std::span<const Binding> all_bindings() {
  static const std::vector<Binding> all = [] {
    std::vector<Binding> v;
    for (std::span<const Binding> t : {arc_bindings(), exe_bindings(), geo_bindings(), scn_bindings(),
                                       scn_world_bindings(), campaign_bindings(), log_bindings(), log_run_bindings(),
                                       vv_bindings()})
      v.insert(v.end(), t.begin(), t.end());
    return v;
  }();
  return all;
}

}  // namespace sim::test::tv
