// SPDX-License-Identifier: MIT
// src/control/plugin_host/errors.cpp (sim_control). CH08 8.6b error modes and the MXCSR checks of CH03 3.7.2
// (EQ-03-022) around every plugin call. The call wrapper itself is PluginHost::guarded (host.cpp).
#include <xmmintrin.h>

#include <string>

#include "control/plugin_host/host.hpp"
#include "core/errors.hpp"

namespace sim::control::plugin_host {

namespace {

constexpr std::string_view status_token(plugin::ApiStatus s) noexcept {
  switch (s) {
    case plugin::ApiStatus::OK: return "OK";
    case plugin::ApiStatus::ERR_NO_TRACK: return "ERR_NO_TRACK";
    case plugin::ApiStatus::ERR_PENDING_EXISTS: return "ERR_PENDING_EXISTS";
    case plugin::ApiStatus::ERR_ALREADY_STARTED: return "ERR_ALREADY_STARTED";
    case plugin::ApiStatus::ERR_OUT_OF_RANGE: return "ERR_OUT_OF_RANGE";
    case plugin::ApiStatus::ERR_FORBIDDEN_FOR_LAYER: return "ERR_FORBIDDEN_FOR_LAYER";
    case plugin::ApiStatus::ERR_NOT_PERMITTED: return "ERR_NOT_PERMITTED";
    case plugin::ApiStatus::ERR_NO_PENDING: return "ERR_NO_PENDING";
    case plugin::ApiStatus::ERR_PLAN_CONFLICT: return "ERR_PLAN_CONFLICT";
    case plugin::ApiStatus::ERR_NOT_ADMITTED: return "ERR_NOT_ADMITTED";
    case plugin::ApiStatus::ERR_ADMISSION_STATE: return "ERR_ADMISSION_STATE";
    case plugin::ApiStatus::ERR_NOT_SUBSCRIBED: return "ERR_NOT_SUBSCRIBED";
  }
  return "";
}

constexpr unsigned kMxcsrMask = 0xFFC0u;     // control bits (EQ-03-022)
constexpr unsigned kMxcsrExpected = 0x1F80u;

}  // namespace

plugin::ApiStatus PluginHost::fail(std::string_view action, plugin::ApiStatus st) {
  const std::size_t p = current_plugin();
  tag_buf_.assign(call_->hook);   // "<hook>:<action>" (CH12 12.3.2 PLUGIN_ERROR tag)
  tag_buf_.push_back(':');
  tag_buf_.append(action);
  const std::string_view tag = tag_buf_;
  if (cfg_.error_mode == ErrorMode::STRICT) {
    // 8.6b: only the first non-OK return of a call writes PLUGIN_ERROR; the status goes back to the plugin, later
    // actions of the call apply as usual, and the run stops at this microsecond when the call returns.
    if (!call_->failed) {
      events_.record({.token = "PLUGIN_ERROR", .t_us = now_, .i1 = static_cast<std::int64_t>(p),
                      .reason = status_token(st), .tag = tag});
      call_->failed_action = action;
      call_->failed_status = status_token(st);
    }
    call_->failed = true;
  } else {
    events_.record({.token = "W-PLG", .t_us = now_, .i1 = static_cast<std::int64_t>(p),
                    .i2 = static_cast<std::int64_t>(st), .reason = status_token(st), .tag = tag});   // LENIENT: the
                                                                                                    // action is not applied
  }
  return st;
}

void PluginHost::check_mxcsr_before(Time t) const {
  if ((_mm_getcsr() & kMxcsrMask) != kMxcsrExpected) {
    core::abort_run_from(core::Source::ENGINE, core::ErrorClass::RES, t, "MXCSR_ENGINE",
                         "MXCSR control bits differ before a plugin call");
  }
}

void PluginHost::check_mxcsr_after(std::size_t plugin, std::string_view hook, Time t) const {
  if ((_mm_getcsr() & kMxcsrMask) != kMxcsrExpected) {
    core::abort_run_from(core::Source::PLUGIN, core::ErrorClass::PLG, t, "MXCSR_PLUGIN",
                         "{} {} returned with other MXCSR control bits",
                         core::plugin_id(slots_[plugin].meta.alg_id).view(), hook);
  }
}

}  // namespace sim::control::plugin_host
