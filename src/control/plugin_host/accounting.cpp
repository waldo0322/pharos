// SPDX-License-Identifier: MIT
// src/control/plugin_host/accounting.cpp (sim_control). The count and report_decision actions (CH08 8.6a.1): run sums
// of the declared counters, and decision reports passed to MDL-RRM-DECOVH-v1 with the WCET of the metadata copy.
#include <cmath>

#include "control/plugin_host/host.hpp"
#include "core/errors.hpp"

namespace sim::control::plugin_host {

plugin::ApiStatus PluginHost::act_report_decision(plugin::DecisionKindId kind) {
  const std::size_t p = current_plugin();
  const MetaCopy& m = slots_[p].meta;
  if (kind >= m.decision_kinds.size()) return fail("report_decision", plugin::ApiStatus::ERR_OUT_OF_RANGE);
  const MetaCopy::Decision& d = m.decision_kinds[kind];
  rrm_.report_decision(static_cast<std::uint16_t>(p), kind, d.name, d.wcet_us, now_);
  return plugin::ApiStatus::OK;
}

plugin::ApiStatus PluginHost::act_count(plugin::CounterId counter, double value) {
  const std::size_t p = current_plugin();
  Slot& s = slots_[p];
  if (counter >= s.meta.counters.size()) return fail("count", plugin::ApiStatus::ERR_OUT_OF_RANGE);
  if (!std::isfinite(value)) {   // E-NUM in both modes (8.6b)
    core::abort_run_from(core::Source::PLUGIN, core::ErrorClass::NUM, now_, "NONFINITE",
                         "{} count({}) value is not finite", core::plugin_id(s.meta.alg_id).view(), counter);
  }
  if (s.meta.counters[counter].integer && (value != std::trunc(value) || std::fabs(value) > 9007199254740992.0))
    return fail("count", plugin::ApiStatus::ERR_OUT_OF_RANGE);   // integer counter: integer value, |v| <= 2^53
  s.counters[counter] += value;
  return plugin::ApiStatus::OK;
}

}  // namespace sim::control::plugin_host
