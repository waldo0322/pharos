// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/sensor_api.hpp (sim_world). The sensor interface of CH06 6.13.2 / CH02 2.4.2, declared here;
// src/world/world_api.hpp includes this header. The sensor writes its warnings (W-SAMEBIN, W-MONODOMAIN) to the record
// bus core::IRecordSink it is constructed with (6.13.3). Search dwells only occupy the timeline and never call the
// sensor (6.13.1, CH08).

#include <cstdint>

#include <pharos/types.hpp>

#include "core/messages.hpp"
#include "world/ids.hpp"
#include "world/radar/truth_sidecar.hpp"

namespace sim::world {

using core::DwellCommand;
using core::LookReturn;

class IRadarSensor {  // CH06 6.13.2 (look-level split of a dwell execution)
 public:
  virtual ~IRadarSensor() = default;
  // LOOK start (dispatch); resets the look buffer. dwell_us: length of each of the k dwells and of their receive window.
  // target: the target whose cue opened the track of the look, or kNoTarget. Only MDL-RAD-MULTITGT-v1:OWN-ECHO reads it.
  virtual void begin_look(Time look_start_us, std::uint8_t k, Time dwell_us, TargetId target) = 0;
  virtual void execute_dwell(const DwellCommand& cmd) = 0;           // DWELL_START (class 8)
  virtual void finish_look(LookReturn& ret, TruthSidecar& side) = 0; // LOOK_END (class 2); clear() then refill
};

}  // namespace sim::world
