// SPDX-License-Identifier: MIT
// src/app/run_probe.hpp (sim_app, internal). A read-only window on the RunContext of a run for the test programs
// (CH14 14.5: checks that compare what the control software computed with what the run recorded). run_one builds the
// only RunContext (CH02 REQ-ARC-011); a probe is told when it exists and when it is about to be destroyed, and may
// call its const accessors from observer calls in between. A probe changes nothing of the run: the results of a
// probed run are those of the unprobed run.
#pragma once

#include "app/run.hpp"

namespace sim::app {

class RunContext;

namespace detail {

class IRunProbe {
 public:
  virtual ~IRunProbe() = default;
  virtual void context_ready(const RunContext& rc) = 0;   // after rc.wire(), before the first record of the run
  virtual void context_gone() = 0;                         // after finalisation, right before the context is destroyed
};

// run_one (CH02 Algorithm 2.3) with a probe; run_one is this function with no probe.
RunResult run_one_probed(const RunSpec& spec, const SharedData& shared, IRunObserver* observer_or_null,
                         IRunProbe* probe_or_null);

}  // namespace detail
}  // namespace sim::app
