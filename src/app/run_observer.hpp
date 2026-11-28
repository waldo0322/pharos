// SPDX-License-Identifier: MIT
// src/app/run_observer.hpp  (part of sim_app; no Win32, no GUI types; not part of the plugin API)
// The run observer of CH13 13.1.3, as printed there. Two includes differ from the printed block: RunStatus is
// declared in log/log_api.hpp (CH13 names log/exporter.hpp), and EngineReadView is the abstract interface of
// core/engine_read_view.hpp.
#pragma once
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "core/engine.hpp"            // core::IStepObserver, core::StepKind, core::Control (CH02 2.4.1)
#include "core/engine_read_view.hpp"  // core::EngineReadView (CH13 13.3b.4)
#include "log/log_api.hpp"            // sim::log::RunStatus (CH12 12.11.1); sim_app may depend on sim_log (CH02 2.1.3)
#include "pharos/types.hpp"           // Time (CH02 2.4a)

namespace sim::core { class IRecordSink; }   // CH02 2.4.4; GuiTap implements row() and warn(), ignores hash_record()

namespace sim::app {

using core::StepKind;         // QUEUE_ITEM = 0, DISPATCH = 1, IDLE_HOOK = 2
using core::Control;          // CONTINUE = 0, STOP_USER = 1
using core::EngineReadView;   // const accessors only (13.3b.4); valid only during the call that receives it;
                              // implemented in src/app/engine_read_view.hpp (CH02 2.4.1)
struct RunStatic;       // run constants published once (13.3b.4), built by build_run_static (13.2.15)
struct StopInfo { Time t_us; std::optional<std::string> code; std::string rule; std::string message; };
                        // manifest run.stop (CH02 2.4b.3); ABORT_USER: code = nullopt (JSON null), rule = "STOP_USER"
struct RunEnd { log::RunStatus status; std::string result_hash_hex; std::optional<StopInfo> stop; };

// Parameter names are comments so that the default bodies compile under /W4 /WX (C4100).
class IRunObserver : public core::IStepObserver {
 public:
  virtual void on_run_start(const RunStatic&) {}                          // after bus.attach(tap()), before the first instant
  virtual void on_run_ending(log::RunStatus, const EngineReadView&) {}    // loop ended (END after the end check, or STOP_USER)
  virtual void on_run_end(const RunEnd&) {}                               // after finalisation, also after RunAbort
  virtual core::IRecordSink* tap() { return nullptr; }                    // GuiTap (13.1.4); nullptr = no tap
  virtual std::vector<std::pair<std::string, double>> perf() { return {}; }   // env.perf entries (13.3b.2)
};

class IWallClock {      // 13.3b.1; the render thread and the engine thread share one instance
 public:
  virtual ~IWallClock() = default;
  virtual std::int64_t now_us() const = 0;                                 // monotonic, program start = 0
  virtual void wait_pacing_until_us(std::condition_variable&, std::unique_lock<std::mutex>&, std::int64_t /*w_us*/) = 0;
                                     // pacing wait up to w_ok (EQ-13-009); a scripted clock may jump to w_us (13.3b.9)
  virtual void wait_real_for_us(std::condition_variable&, std::unique_lock<std::mutex>&, std::int64_t /*d_us*/) = 0;
                                     // PAUSED and in-step waits: a real timed wait of d_us on the product clock
  virtual void on_instant_processed() {}                                   // SCRIPTED-PER-INSTANT advances here (13.3b.9)
};

}  // namespace sim::app
