// SPDX-License-Identifier: MIT
// src/core/registry/bindings.cpp: binding bijection and registration-table checks of the startup self-check.
#include "core/registry/bindings.hpp"

#include <algorithm>

namespace sim::core::registry {
namespace {

bool binding_kind(const Entry& e) noexcept { return e.is_mdl() || (e.is_inf() && e.variants.size() > 1); }

std::string key_text(const BindingKey& k) { return std::string(k.id) + ":" + std::string(k.variant); }

}  // namespace

bool binding_less(const BindingKey& a, const BindingKey& b) noexcept {
  if (a.id != b.id) return a.id < b.id;
  return a.variant < b.variant;
}

std::vector<BindingKey> required_bindings(const Registry& reg) {
  std::vector<BindingKey> out;
  for (const Entry& e : reg.entries()) {
    if (e.status != Status::kActive || !binding_kind(e)) continue;
    for (const Variant& v : e.variants) {
      if (v.implemented) out.push_back(BindingKey{e.id, v.name});
    }
  }
  std::sort(out.begin(), out.end(), binding_less);
  return out;
}

std::vector<std::string> check_bindings(const Registry& reg, std::span<const BindingKey> table) {
  std::vector<std::string> problems;
  for (std::size_t i = 1; i < table.size(); ++i) {
    if (!binding_less(table[i - 1], table[i])) {
      problems.push_back("binding table not strictly increasing at " + key_text(table[i]));
    }
  }
  for (const BindingKey& k : table) {
    const Entry* e = reg.find(k.id);
    if (!e) {
      problems.push_back("binding " + key_text(k) + ": no registry entry");
      continue;
    }
    if (e->status != Status::kActive) {
      problems.push_back("binding " + key_text(k) + ": entry is not ACTIVE");
      continue;
    }
    if (!binding_kind(*e)) {
      problems.push_back("binding " + key_text(k) + ": the item takes no binding (ALG or single-variant INF)");
      continue;
    }
    const Variant* v = e->find_variant(k.variant);
    if (!v) problems.push_back("binding " + key_text(k) + ": no such variant");
    else if (!v->implemented) problems.push_back("binding " + key_text(k) + ": variant has implemented = false");
  }
  std::vector<BindingKey> sorted(table.begin(), table.end());
  std::sort(sorted.begin(), sorted.end(), binding_less);
  for (const BindingKey& need : required_bindings(reg)) {
    const auto [lo, hi] = std::equal_range(sorted.begin(), sorted.end(), need, binding_less);
    const auto n = hi - lo;
    if (n == 0) problems.push_back("variant " + key_text(need) + " has implemented = true but no binding");
    else if (n > 1) problems.push_back("variant " + key_text(need) + " has more than one binding");
  }
  return problems;
}

std::vector<std::string> check_registered_plugins(const Registry& reg, std::span<const std::string_view> alg_ids) {
  std::vector<std::string> problems;
  for (std::size_t i = 1; i < alg_ids.size(); ++i) {
    if (!(alg_ids[i - 1] < alg_ids[i])) {
      problems.push_back("registration table not strictly increasing at " + std::string(alg_ids[i]));
    }
  }
  for (std::string_view id : alg_ids) {
    const Entry* e = reg.find(id);
    if (!e || !e->is_alg()) problems.push_back("registered plug-in " + std::string(id) + ": no ALG registry entry");
    else if (e->status != Status::kActive) {
      problems.push_back("registered plug-in " + std::string(id) + ": entry is not ACTIVE");
    }
  }
  return problems;
}

}  // namespace sim::core::registry
