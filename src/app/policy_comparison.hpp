// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "core/registry/ids.hpp"
#include "core/serial/json.hpp"

namespace sim::app::campaign {

// The recorded owner of a role, in a form suitable for comparing runs from different builds.
// Role and event lists describe sets. Arrays inside the owner's parameters retain their order.
inline std::optional<serial::Value> role_owner(const serial::Value& manifest, std::string_view role) {
  using serial::Value;
  const Value* plugins = manifest.find("plugins");
  const Value* config = manifest.find("config");
  const Value* resolved = config ? config->find("resolved") : nullptr;
  if (!plugins || !plugins->is_array() || !resolved || !resolved->is_object()) return std::nullopt;

  const auto token_set = [](const Value* list) -> std::optional<serial::Array> {
    if (!list || !list->is_array()) return std::nullopt;
    auto tokens = list->as_array();
    if (!std::all_of(tokens.begin(), tokens.end(), [](const Value& v) { return v.is_string(); })) return std::nullopt;
    std::sort(tokens.begin(), tokens.end(), [](const Value& a, const Value& b) { return a.as_string() < b.as_string(); });
    return tokens;
  };
  std::optional<Value> owner;
  for (const Value& plugin : plugins->as_array()) {
    auto layers = token_set(plugin.find("layers"));
    if (!layers) return std::nullopt;
    if (std::none_of(layers->begin(), layers->end(), [&](const Value& v) { return v.as_string() == role; })) continue;
    const Value* id = plugin.find("alg_id");
    const Value* variant = plugin.find("variant");
    if (owner || !id || !id->is_string() || !variant || !variant->is_string() || variant->as_string().empty())
      return std::nullopt;
    const auto key = core::registry::config_prefix(id->as_string());
    if (key.empty()) return std::nullopt;
    const Value* alg = resolved->find("alg");
    if (alg && !alg->is_object()) return std::nullopt;
    const Value* params = alg ? alg->find(key) : nullptr;
    if (params && !params->is_object()) return std::nullopt;

    owner = Value::object();
    owner->set("alg_id", *id);
    owner->set("variant", *variant);
    owner->set("layers", Value::array(std::move(*layers)));
    owner->set("params", params ? *params : Value::object());
    if (role == "L1") {
      if (const auto* classes = resolved->find("track_class"); classes && classes->is_object()) {
        Value dwells = Value::object();
        for (const auto& [name, settings] : classes->as_object())
          if (const auto* count = settings.find("dwells")) dwells.set(name, *count);
        if (!dwells.as_object().empty()) owner->set("dwells", std::move(dwells));
      }
    }
    if (const Value* interface_name = plugin.find("interface")) {
      if (!interface_name->is_string()) return std::nullopt;
      owner->set("interface", *interface_name);
    }
    if (const Value* list = plugin.find("events")) {
      auto events = token_set(list);
      if (!events) return std::nullopt;
      owner->set("events", Value::array(std::move(*events)));
    }
  }
  return owner;
}

// CH11 11.10.12. Use a run's summary or a cell's all-stage DESC estimates.
struct ComparisonValues {
  std::string label;
  std::optional<double> nominal, search, reserved;
  std::optional<double> postponed, canceled, nonimplicit, f3, discarded;

  bool search_share_low() const {
    return nominal && *nominal > 0 && search && reserved && *search + *reserved < 0.99 * *nominal;
  }
};

enum class ComparisonRule { Search, Utilization, Success, Effective, Requested };

inline ComparisonRule comparison_rule(std::int64_t e) {
  if (e == 42 || e == 43) return ComparisonRule::Utilization;
  if (e == 7) return ComparisonRule::Success;
  if ((e >= 27 && e <= 31) || e == 69 || e == 70) return ComparisonRule::Effective;
  if (e == 83) return ComparisonRule::Requested;
  return ComparisonRule::Search;
}

struct ComparisonResult {
  bool unknown = false;
  std::string reason;  // empty when comparable
};

inline ComparisonResult check_comparison(const ComparisonValues& a, const ComparisonValues& b,
                                         std::string_view owner_a, std::string_view owner_b, ComparisonRule rule) {
  const auto number = [](double x) {
    char text[32];
    return std::string(text, std::to_chars(text, text + sizeof text, x, std::chars_format::general, 6).ptr);
  };
  ComparisonResult result;
  const auto explain = [&](std::string text) {
    if (!result.reason.empty()) result.reason += " ";
    result.reason += text;
  };
  for (const auto* v : {&a, &b}) {
    if (v->search_share_low())
      explain(v->label + " gave search " + number(*v->search + *v->reserved) + " of the declared " +
              number(*v->nominal) + " (less than 99%).");
  }
  if (!result.reason.empty()) return result;
  const bool load = rule == ComparisonRule::Utilization;
  const bool deadline = !load && rule != ComparisonRule::Search;
  const bool misses = deadline && rule != ComparisonRule::Success;
  if (deadline && !owner_a.empty() && !owner_b.empty() && owner_a != owner_b)
    explain("The observation request rules (L1) or their settings differ.");

  std::string missing;
  if (deadline && (owner_a.empty() || owner_b.empty()))
    missing = "A consistent observation request rule (L1) is unavailable.";
  for (const auto* v : {&a, &b}) {
    if (!v->nominal) missing = v->label + " did not record the declared search share.";
    const auto zero = [&](std::optional<double> x, const char* what) {
      if (!x) {
        if (missing.empty()) missing = v->label + " has no valid value for " + what + ".";
      } else if (*x != 0.) {
        explain(v->label + " recorded " + what + " = " + number(*x) + " (must be zero).");
      }
    };
    if (load || (deadline && rule != ComparisonRule::Requested))
      zero(v->postponed, "fraction of postponed deadlines");
    if (deadline) zero(v->canceled, "fraction of jobs canceled by the policy by deadline");
    if (load || deadline) zero(v->nonimplicit, "fraction of deadlines that differ from one revisit interval");
    // A dropped or rejected target already fails metric 7. Expiry can hide a miss even on a surviving track.
    if (misses) zero(v->f3, "fraction of targets dropped or rejected (F3)");
    if (deadline) zero(v->discarded, "discarded tracking looks per run");
  }
  if (result.reason.empty() && !missing.empty()) return {true, missing};
  if (!result.reason.empty()) {
    if (load) explain("Compare tracking occupancy (OCC_TRACK_FRAC).");
    if (deadline) explain("Compare all-cause failures (FAIL_FRAC).");
  }
  return result;
}

}  // namespace sim::app::campaign
