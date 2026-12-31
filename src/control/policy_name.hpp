// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <array>
#include <string>
#include <string_view>

namespace sim::control {

struct PolicyOwnerName {
  std::string alg_id;
  std::string short_name;
  bool policy_interface = false;
};

// CH08 8.6.2: visit L1, L2 and L3 in order. If any owner uses IPolicy, include each ALG ID once.
// Otherwise collapse adjacent equal names. The host supplies EDF for an unowned L2.
inline std::string compose_policy_name(const std::array<PolicyOwnerName, 3>& owners) {
  const bool legacy = !owners[0].policy_interface && !owners[1].policy_interface && !owners[2].policy_interface;
  std::string result;
  std::string_view last;
  for (std::size_t i = 0; i < owners.size(); ++i) {
    const auto& owner = owners[i];
    bool repeated = false;
    for (std::size_t j = 0; j < i; ++j)
      if (!owner.alg_id.empty() && owners[j].alg_id == owner.alg_id) repeated = true;
    if (repeated && !legacy) continue;
    const std::string_view name = i == 1 && owner.short_name.empty() ? std::string_view("EDF") : owner.short_name;
    if (name.empty() || ((legacy || owner.alg_id.empty()) && name == last)) continue;
    if (!result.empty()) result += '+';
    result += name;
    last = name;
  }
  return result;
}

}  // namespace sim::control
