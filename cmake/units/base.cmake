# SPDX-License-Identifier: MIT
# Pilot unit "base": the sim_base pieces of CH02 2.1.3 for time (INF-TIME-v1), physical and numerical
# constants (INF-CONST-v1, CH03 3.7.2), random streams and keys (INF-RNG-v1) and SHA-256 (INF-HASH-v2),
# with the public headers include/pharos/types.hpp and include/pharos/rng.hpp (sim_api).
# time.hpp, constants.hpp and dwell_rule.hpp are header-only. Allowed dependency: sim_api only (linked by pilot_unit).
#
#   pu_base_tests         Catch2 tests of the unit. The SHA-256 vector of 2^29 bytes (bit length 2^32, 2 to 4 s) is a
#                         hidden test that ctest does not run, because every unit build runs the base tests; run it
#                         with: pu_base_tests "[slow]"
#   pu_base_alloc_tests   CH02 REQ-ARC-005 for the stream calls of the look path: an own executable because it
#                         replaces the global operator new
pilot_unit(base
  SOURCES
    src/core/rng/key.cpp
    src/core/rng/stream.cpp
    src/core/rng/plugin_key.cpp
    src/core/hash/sha256.cpp
  TESTS
    tests/unit/base/test_time.cpp
    tests/unit/base/test_dwell_rule.cpp
    tests/unit/base/test_constants.cpp
    tests/unit/base/test_rng_keys.cpp
    tests/unit/base/test_rng_dist.cpp
    tests/unit/base/test_rng_edges.cpp
    tests/unit/base/test_rng_choose.cpp
    tests/unit/base/test_rng_folds.cpp
    tests/unit/base/test_rng_moments.cpp
    tests/unit/base/test_sha256.cpp
    tests/unit/base/test_plugin_key.cpp)

add_executable(pu_base_alloc_tests tests/unit/base/test_alloc.cpp)
target_link_libraries(pu_base_alloc_tests PRIVATE pu_base pilot_test_main)
add_test(NAME pu_base_alloc_tests COMMAND pu_base_alloc_tests)
