// SPDX-License-Identifier: MIT
// src/eval/stats/stat_types.cpp (sim_eval). Record tokens of CH11 11.10 and CH12 12.1.3 / 12.10.3.
#include "eval/stats/stat_types.hpp"

namespace sim::eval::stats {

std::string_view token(Form f) noexcept {
  switch (f) {
    case Form::kRatio: return "RATIO";
    case Form::kRms: return "RMS";
    case Form::kMean: return "MEAN";
    case Form::kQuant: return "QUANT";
    case Form::kKm: return "KM";
    case Form::kAj: return "AJ";
  }
  return "";
}

std::string_view token(CiMethod m) noexcept {
  switch (m) {
    case CiMethod::kCp: return "CP";
    case CiMethod::kBootPct: return "BOOT_PCT";
    case CiMethod::kT: return "T";
    case CiMethod::kDecMax: return "DEC_MAX";
    case CiMethod::kMcNemar: return "MCNEMAR";
    case CiMethod::kNone: return "NONE";
  }
  return "";
}

std::string_view token(Decision d) noexcept {
  switch (d) {
    case Decision::kPass: return "PASS";
    case Decision::kFail: return "FAIL";
    case Decision::kUndecided: return "UNDECIDED";
    case Decision::kInvalid: return "INVALID";
  }
  return "";
}

std::string_view token(RunStatus s) noexcept {
  switch (s) {
    case RunStatus::kOk: return "OK";
    case RunStatus::kRejected: return "REJECTED";
    case RunStatus::kAbortPlugin: return "ABORT_PLUGIN";
    case RunStatus::kAbortNumeric: return "ABORT_NUMERIC";
    case RunStatus::kAbortResource: return "ABORT_RESOURCE";
    case RunStatus::kAbortIo: return "ABORT_IO";
    case RunStatus::kAbortUser: return "ABORT_USER";
  }
  return "";
}

}  // namespace sim::eval::stats
