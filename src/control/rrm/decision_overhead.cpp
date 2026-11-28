// SPDX-License-Identifier: MIT
// src/control/rrm/decision_overhead.cpp (sim_control). MDL-RRM-DECOVH-v1 (CH08 8.13.1): the effect of report_decision
// in the three variants (EQ-08-031 stop pieces start in Algorithm 8.4; EQ-08-032 accounting here).
#include "control/rrm/timeline.hpp"
#include "core/errors.hpp"

namespace sim::control::rrm {

void ResourceManager::report_decision(std::uint16_t plugin_index, std::uint16_t kind, std::string_view kind_name,
                                      Time wcet_us, Time now) {
  ++n_reports_;
  note_decision(now);   // looks.csv n_decisions (CH12 12.5.2)
  switch (cfg_.decision_overhead) {
    case DecisionOverheadVariant::ZERO: break;   // count only
    case DecisionOverheadVariant::RESERVE_ONLY: o_decl_ = core::time_add_or_abort(o_decl_, wcet_us, now); break;
    case DecisionOverheadVariant::HOLD_DECLARED:
      o_decl_ = core::time_add_or_abort(o_decl_, wcet_us, now);
      w_pending_ = core::time_add_or_abort(w_pending_, wcet_us, now);   // reports of one us add up to one stop
      break;
  }
  rec({.token = "DECISION_REPORT", .t_us = now, .i1 = plugin_index, .i2 = wcet_us,
       .reason = decovh_token(cfg_.decision_overhead), .tag = kind_name});
  events_.decision_record(plugin_index, kind, now);   // all three variants (8.13.1)
}

}  // namespace sim::control::rrm
