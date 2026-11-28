# SPDX-License-Identifier: MIT
# Pilot unit "tv_pipeline": the test-vector pipeline of CH14 14.1.6 and the test hook interfaces of CH14 14.5.1.
#   tests/harness/tv/        loader of tests/vectors/<TV ID>.toml and [[data]] files, EQ-14-001/002 comparison,
#                            the binding type and evaluate_case (no Catch2: usable by a later --verify vectors)
#   tests/harness/bindings/  binding table TV ID -> evaluation function, per TV family and answering unit
#   tests/harness/arch/      the field name rule EQ-02-008 as a test-side checker (TV-ARC-005)
#   tests/harness/harness_api.hpp  ITruthOverride, IAmplitudeGate, ITrackInjector and the per-run Seams object
#   tests/unit/tv/           Catch2 front end (one test case per binding, coverage test) and harness self-tests
# The Python side (tools/vv/tvlib.py, tools/python/<chapter>/tv_emit.py) writes the TV files; see
# tests/vectors/README.md. Dependencies: the units whose code the bindings call (registry and pu_regtool for H_reg,
# config for the configuration hashes and the resolver), serial for TOML/JCS, base for SHA-256, services for the
# interface headers of harness_api.hpp, logs and manifest for the run folder, DONE file and model card vectors,
# targets, radar and scenario for stage S3 and the CH10 world vectors, campaign for the cells, run IDs and the
# aggregation of CH10 TV-SCN-005 and CH12 TV-LOG-009 and TV-LOG-011.
# tests/ is on the private include path for the empty EngineReadView of the kernel tests
# (tests/unit/kernel/null_read_view.hpp).
# Configure with
#   -Units "base;num;geo;kernel;serial;records;registry;config;platform;services;targets;radar;tracker;rrm;
#           policies_l2;policies_l1;logs;manifest;eval_core;eval_stats;scenario;runctx;campaign;tv_pipeline".
pilot_unit(tv_pipeline
  SOURCES
    tests/harness/tv/tv_file.cpp
    tests/harness/tv/compare.cpp
    tests/harness/tv/binding.cpp
    tests/harness/arch/field_names.cpp
    tests/harness/bindings/bindings.cpp
    tests/harness/bindings/bind_arc.cpp
    tests/harness/bindings/bind_exe.cpp
    tests/harness/bindings/bind_geo.cpp
    tests/harness/bindings/scn_common.cpp
    tests/harness/bindings/bind_scn.cpp
    tests/harness/bindings/bind_scn_world.cpp
    tests/harness/bindings/bind_campaign.cpp
    tests/harness/bindings/bind_log.cpp
    tests/harness/bindings/bind_log_run.cpp
    tests/harness/bindings/bind_vv.cpp
  TESTS
    tests/unit/tv/test_tv_vectors.cpp
    tests/unit/tv/test_tv_harness.cpp
    tests/unit/tv/test_harness_api.cpp
  DEPS
    base num geo serial records kernel services registry pu_regtool config logs manifest targets radar scenario campaign
  INCLUDES
    "${CMAKE_SOURCE_DIR}/tests/harness")
target_include_directories(pu_tv_pipeline PRIVATE "${CMAKE_SOURCE_DIR}/tests")
if(PILOT_REGISTRY_DOCS)
  target_compile_definitions(pu_tv_pipeline_tests PRIVATE PILOT_REGISTRY_DOCS)
endif()

# The vectors whose runner is the test-hooks build (Runner::kTestHooks; TV-SCN-009 reads the candidates that only
# pu_scenario_th reports, CH14 14.1.2 and 14.2.4 rule S6) run in pu_tv_pipeline_th_tests: the loader, the comparison and
# the bindings of the scenario and target units, compiled on pu_scenario_th. That copy is made at the end of the
# configure step (cmake/units/runctx.cmake), so this executable is made after it.
function(_tv_pipeline_th_targets)
  if(NOT TARGET pu_scenario_th)
    message(STATUS "pu_tv_pipeline_th_tests: not configured (needs pu_scenario_th)")
    return()
  endif()
  add_executable(pu_tv_pipeline_th_tests
    tests/harness/tv/tv_file.cpp
    tests/harness/tv/compare.cpp
    tests/harness/tv/binding.cpp
    tests/harness/bindings/scn_common.cpp
    tests/harness/bindings/bind_scn_world.cpp
    tests/unit/tv/test_tv_hooks.cpp)
  target_link_libraries(pu_tv_pipeline_th_tests PRIVATE pu_scenario_th pilot_test_main)
  target_include_directories(pu_tv_pipeline_th_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests/harness"
                                                             "${CMAKE_SOURCE_DIR}/tests")
  add_test(NAME pu_tv_pipeline_th_tests COMMAND pu_tv_pipeline_th_tests)
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _tv_pipeline_th_targets)

# The emitter checks of tools/vv/test_tvlib.py (tvlib.paired, the row width of SpecDoc.tables, one removed field per
# chapter emitter). They run the generators of the Python environment of CH14 14.1.6 (NumPy, SciPy, mpmath), so the
# entry is configured only with an interpreter that has them; name it with -DPython3_EXECUTABLE=<path>. The tree is
# given relative to the build folder when the build folder lies inside it, so the command line stays ASCII
# (CH02 2.10.4).
find_package(Python3 3.11 COMPONENTS Interpreter)
set(_tvp_py_ok FALSE)
if(PILOT_REGISTRY_DOCS AND Python3_FOUND AND Python3_Interpreter_FOUND AND NOT "${Python3_VERSION}" VERSION_LESS "3.11")
  execute_process(COMMAND "${Python3_EXECUTABLE}" -I -c "import numpy, scipy, mpmath"
                  RESULT_VARIABLE _tvp_py_rc OUTPUT_QUIET ERROR_QUIET)
  if(_tvp_py_rc EQUAL 0)
    set(_tvp_py_ok TRUE)
  endif()
endif()
if(_tvp_py_ok)
  file(RELATIVE_PATH _tvp_root "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
  if(NOT _tvp_root MATCHES "^[./]*$")
    set(_tvp_root "${CMAKE_SOURCE_DIR}")
  elseif(_tvp_root STREQUAL "")
    set(_tvp_root ".")
  endif()
  add_test(NAME pu_tv_emitter_field_counts
    COMMAND "${Python3_EXECUTABLE}" -I -B "${_tvp_root}/tools/vv/test_tvlib.py"
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
else()
  message(STATUS "pu_tv_emitter_field_counts: requires PILOT_REGISTRY_DOCS and Python 3.11 or later with NumPy, SciPy, mpmath")
endif()
