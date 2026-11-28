# SPDX-License-Identifier: MIT
# Example unit: checks that the toolchain, flags and Catch2 work.
pilot_unit(smoke
  SOURCES  tests/pilot_smoke/smoke.cpp
  TESTS    tests/pilot_smoke/smoke_tests.cpp
  INCLUDES "${CMAKE_SOURCE_DIR}/tests")
