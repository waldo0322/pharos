# SPDX-License-Identifier: MIT
# Unit "kernel": the sim_core engine kernel of CH02 2.1.3 / 2.4.1 and CH03 3.2 - 3.4: event kinds and the event
# queue (src/core/event_queue.hpp), the processing loop (src/core/engine.*), the read view handed to observers
# (src/core/engine_read_view.hpp), error transport (src/core/errors.hpp, CH02 2.4b), the failure channel of the
# libraries below the engine (src/core/failure.hpp) and the truth-free boundary messages (src/core/messages.hpp,
# CH06 6.13.1, CH05 5.9.2).
# Only engine.cpp has code to compile; the other headers are header-only.
# Allowed dependencies of sim_core used here: sim_base (unit base) and sim_api (linked by pilot_unit). failure.hpp
# also includes headers of the units num, geo and records for the failure types it converts (core/num/status.hpp,
# core/num/finite.hpp, core/geo/errors.hpp, core/records/record_writer.hpp); it uses their inline parts only, so
# those units are not link dependencies.
pilot_unit(kernel
  SOURCES
    src/core/engine.cpp
  TESTS
    tests/unit/kernel/test_event_queue.cpp
    tests/unit/kernel/test_engine_loop.cpp
    tests/unit/kernel/test_errors.cpp
    tests/unit/kernel/test_failure.cpp
    tests/unit/kernel/test_messages.cpp
  DEPS base)
