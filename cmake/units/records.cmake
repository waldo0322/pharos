# SPDX-License-Identifier: MIT
# Pilot unit "records": the INF-HASH-v2 record hasher (src/core/hash/record_hasher.*, CH03 3.8) and the
# hash records of CH12 12.8 (src/core/records/: codes, canonical writer, the five stream record sets,
# StreamId). Target in the product: sim_core (CH02 2.1.3); the truth/meas and eval encoders are sim_world and
# sim_eval code (CH02 2.2.5) and their headers carry the CH02 2.3.1 firewall guard. Depends on the base unit
# (sim_base SHA-256, types).
pilot_unit(records
  SOURCES
    src/core/hash/record_hasher.cpp
    src/core/records/record_writer.cpp
    src/core/records/truth_records.cpp
    src/core/records/timeline_records.cpp
    src/core/records/meas_records.cpp
    src/core/records/track_records.cpp
    src/core/records/eval_records.cpp
  TESTS
    tests/unit/records/test_codes.cpp
    tests/unit/records/test_record_writer.cpp
    tests/unit/records/test_record_hasher.cpp
    tests/unit/records/test_tv_log_003.cpp
    tests/unit/records/test_record_layouts.cpp
  DEPS
    base)

# CH02 2.3.1. Control software writes the timeline and track streams, so those headers (and the hasher, codes and
# writer) must compile in a CONTROL translation unit; this object is part of every build of the unit.
add_library(pu_records_control_side OBJECT tests/unit/records/control_side_headers.cpp)
target_link_libraries(pu_records_control_side PRIVATE pu_records)
target_compile_definitions(pu_records_control_side PRIVATE SIM_CONTROL_TU)

# The truth, meas and eval record headers must not: each probe includes one of them in a CONTROL or plugin
# translation unit (not built by default), and the test pu_records_firewall builds every probe and passes only if
# each build stops at the guard.
set(_records_probes "")
set(_records_probe_index 1)
foreach(_records_header IN ITEMS truth meas eval)
  foreach(_records_tu IN ITEMS CONTROL PLUGIN)
    string(TOLOWER "${_records_tu}" _records_tu_name)
    set(_records_probe pu_records_firewall_${_records_header}_${_records_tu_name})
    add_library(${_records_probe} OBJECT EXCLUDE_FROM_ALL tests/unit/records/firewall_probe.cpp)
    target_link_libraries(${_records_probe} PRIVATE pu_records)
    target_compile_definitions(${_records_probe} PRIVATE SIM_${_records_tu}_TU
                               RECORDS_FIREWALL_PROBE=${_records_probe_index})
    list(APPEND _records_probes ${_records_probe})
  endforeach()
  math(EXPR _records_probe_index "${_records_probe_index} + 1")
endforeach()
list(JOIN _records_probes "," _records_probe_list)
add_test(NAME pu_records_firewall
         COMMAND "${CMAKE_COMMAND}" "-DBUILD_DIR=${CMAKE_BINARY_DIR}" "-DPROBES=${_records_probe_list}"
                 -P "${CMAKE_SOURCE_DIR}/tests/unit/records/firewall_check.cmake")
