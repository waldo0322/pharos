# SPDX-License-Identifier: MIT
# PHAROS. Mirrors the repository layout of spec CH02 2.10.8.
# Differences of this build from CH02 2.10: units are configured selectively (PILOT_UNITS), each
# unit has its own static library and its own Catch2 test executable, Catch2 comes from a
# prebuilt install, and build trees are out/build/_units/<tag>/<preset>.
cmake_minimum_required(VERSION 3.26)
project(pharos VERSION 1.1.0 LANGUAGES C CXX)
if(MSVC AND CMAKE_GENERATOR STREQUAL "Ninja" AND PHAROS_INCLUDE_PREFIX)
  set(CMAKE_CL_SHOWINCLUDES_PREFIX "${PHAROS_INCLUDE_PREFIX} ")
endif()
include(cmake/SimCompileOptions.cmake)

set(PHAROS_THIRD_PARTY "${CMAKE_SOURCE_DIR}/third_party" CACHE PATH "pinned third-party sources")
set(PILOT_CATCH2_PREFIX "${CMAKE_SOURCE_DIR}/out/_deps/catch2" CACHE PATH "prebuilt Catch2 install")
find_package(Catch2 3 REQUIRED CONFIG PATHS "${PILOT_CATCH2_PREFIX}" NO_DEFAULT_PATH)

enable_testing()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# sim_api: public headers only (CH02 2.1.3).
add_library(sim_api INTERFACE)
target_include_directories(sim_api INTERFACE "${CMAKE_SOURCE_DIR}/include")

# Test entry point of every unit: Catch2 session started in the product's floating-point environment.
add_library(pilot_test_main STATIC tests/support/pilot_test_main.cpp)
target_link_libraries(pilot_test_main PUBLIC Catch2::Catch2)

include(cmake/PilotUnit.cmake)
# Each built-in policy is declared by its unit.
include(cmake/SimPlugins.cmake)
set(PILOT_UNITS "" CACHE STRING "pilot units to configure, dependencies first (semicolon-separated)")
foreach(u IN LISTS PILOT_UNITS)
  include("${CMAKE_SOURCE_DIR}/cmake/units/${u}.cmake")
endforeach()

if(TARGET pu_rrm)
  include(cmake/ExtensionPolicies.cmake)
  if(PHAROS_POLICY_FOLDERS)
    sim_policy_folders()
  endif()
  target_sources(pu_rrm_tests PRIVATE tests/plugin/test_dispatch.cpp)
  target_link_libraries(pu_rrm_tests PRIVATE sim_plugin_ext_classfp)
  add_test(NAME plugin_example_dispatch COMMAND pu_rrm_tests "[extension-order]")
elseif(PHAROS_POLICY_FOLDERS)
  message(FATAL_ERROR "-Policies requires the rrm unit and its dependencies.")
endif()
if(TARGET pharos AND Python3_Interpreter_FOUND)
  add_test(NAME plugin_example_equal_weights COMMAND "${Python3_EXECUTABLE}" -I -B
    "${CMAKE_SOURCE_DIR}/tests/plugin/test_workflow.py" equivalence "$<TARGET_FILE:pharos>")
  add_test(NAME plugin_policy_files COMMAND "${Python3_EXECUTABLE}" -I -B
    "${CMAKE_SOURCE_DIR}/tests/plugin/test_workflow.py" files "${CMAKE_COMMAND}" "${CMAKE_MAKE_PROGRAM}")
endif()
