# SPDX-License-Identifier: MIT
# ctest driver of the records unit firewall test (CH02 2.3.1). Builds the probe targets of cmake/units/records.cmake
# in the build tree (one build, 4 jobs, keep going) and fails unless every probe fails to compile and the build log
# holds the message of the truth firewall guard once per probe. A guarded header stops its translation unit with a
# fatal #error, so each probe can contribute the message at most once.
#   cmake -DBUILD_DIR=<build tree> -DPROBES=<target>,<target>,... -P firewall_check.cmake
if(NOT BUILD_DIR OR NOT PROBES)
  message(FATAL_ERROR "firewall_check.cmake needs -DBUILD_DIR=... and -DPROBES=...")
endif()
string(REPLACE "," ";" probes "${PROBES}")
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --parallel 4 --target ${probes} -- -k 0
                OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
set(log "${out}${err}")
if(rc EQUAL 0)
  message(FATAL_ERROR "the firewall probes compiled; a truth-side record header has lost its guard:\n${log}")
endif()
foreach(t IN LISTS probes)
  if(NOT log MATCHES "FAILED: [^\r\n]*${t}\\.dir")
    message(FATAL_ERROR "${t}: compiled; its truth-side record header must not compile in this translation unit:\n${log}")
  endif()
endforeach()
string(REGEX MATCHALL "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin" hits "${log}")
list(LENGTH hits n_hits)
list(LENGTH probes n_probes)
if(NOT n_hits EQUAL n_probes)
  message(FATAL_ERROR "${n_hits} firewall messages for ${n_probes} probes; a probe failed for another reason:\n${log}")
endif()
message(STATUS "${n_probes} probes stopped by the firewall guard")
