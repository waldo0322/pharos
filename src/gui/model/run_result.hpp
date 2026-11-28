// SPDX-License-Identifier: MIT
// Run status and run result as the GUI sees them: the declarations of sim_log (CH12 12.11.1 RunStatus, declared in
// log/log_api.hpp) and sim_app (CH02 2.4.5 RejectRule and RunResult, app/run.hpp), which the
// GUI depends on (CH13 13.1.2). Header-only parts of those libraries; nothing here needs their code.
#pragma once

#include <optional>
#include <pharos/types.hpp>
#include <string>
#include <string_view>

#include "app/run.hpp"
#include "log/log_api.hpp"

namespace sim::gui {

// Manifest run.stop of a stopped run (13.1.3 StopInfo). ABORT_USER: code = null, rule = STOP_USER.
// SPEC-GAP: the members of sim::app::StopInfo (app/run_observer.hpp, CH13 13.1.3 as printed), kept as a GUI copy
// because the printed struct has no member initialisers and the snapshot header and the replay index default-construct
// it (t_us must start at -1, "no instant").
struct StopInfo {
  Time t_us = -1;
  std::optional<std::string> code;
  std::string rule;
  std::string message;
};

struct RunDiagnosis {
  std::optional<StopInfo> stop;
  std::string operation;
  std::string scenario, policy, destination;
  std::int64_t seed = -1;
  std::uint32_t run_index = 0;
};

using RunStatus = log::RunStatus;
using RejectRule = app::RejectRule;
using RunResult = app::RunResult;   // no default member initialisers: value-initialise it (RunResult{})

std::string_view to_token(RunStatus s) noexcept;
// ABORT_PLUGIN, ABORT_NUMERIC, ABORT_RESOURCE, ABORT_IO: the stop errors of CH02 2.4b that raise ENGINE_ERROR (13.3b.10).
constexpr bool is_engine_error(RunStatus s) noexcept {
  return s == RunStatus::ABORT_PLUGIN || s == RunStatus::ABORT_NUMERIC || s == RunStatus::ABORT_RESOURCE ||
         s == RunStatus::ABORT_IO;
}
std::string result_hash_hex(const RunResult& r);  // 64 lower-case hex digits

}  // namespace sim::gui
