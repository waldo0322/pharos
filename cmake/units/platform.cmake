# SPDX-License-Identifier: MIT
# Pilot unit "platform": the sim_platform target of CH02 2.1.3 (src/app/platform/): file rename and flush,
# console, interrupt signal, CPU and OS strings, executable path, UTC wall-clock text, peak working set and the
# C run-time floating-point environment (CH02 2.4.6, 2.6.6, 2.10.6). Allowed dependencies: operating-system
# libraries only. (pilot_unit also links sim_api, which adds an include directory and nothing else.)
#
#   pu_platform          platform_win32.cpp (v1 has the Windows build only, CH02 2.1.3)
#   pu_platform_tests    Catch2: every function of platform.hpp
#   pu_platform_child    helper the tests start as a child process with its own console, for the console and
#                        interrupt functions, so that no signal or code-page change reaches the build console
pilot_unit(platform
  SOURCES src/app/platform/platform_win32.cpp
  TESTS   tests/unit/platform/test_text.cpp
          tests/unit/platform/test_files.cpp
          tests/unit/platform/test_env.cpp
          tests/unit/platform/test_console.cpp
          tests/unit/platform/child_process.cpp
  DEPS    advapi32)
# The tests hash the executable with sim_base SHA-256 as Algorithm 2.4 does (build.exe_sha256).
target_link_libraries(pu_platform_tests PRIVATE pu_base)
target_include_directories(pu_platform_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

add_executable(pu_platform_child tests/unit/platform/platform_child.cpp)
target_link_libraries(pu_platform_child PRIVATE pu_platform)
add_dependencies(pu_platform_tests pu_platform_child)
