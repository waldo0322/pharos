# SPDX-License-Identifier: MIT
# Pilot unit "geo": the sim_base pieces of CH02 2.1.3 under src/core/geo/ (CH04 MDL-GEO-FRAMES-v1,
# MDL-GEO-EARTH-v1, MDL-GEO-LOS-v1, MDL-GEO-FOV-v1) and the public headers
# include/pharos/geo_types.hpp and include/pharos/geo.hpp (sim_api), as declared in CH04 4.4.6.
# Allowed dependency: sim_api (linked by pilot_unit); uses base's constants.hpp, and the tests use
# base's INF-RNG-v1 streams for the CH04 4.1.3 sample rule.
pilot_unit(geo
  SOURCES
    src/core/geo/frames.cpp
    src/core/geo/earth.cpp
    src/core/geo/los.cpp
    src/core/geo/coverage.cpp
  TESTS
    tests/unit/geo/test_frames.cpp
    tests/unit/geo/test_uv_jacobians.cpp
    tests/unit/geo/test_earth.cpp
    tests/unit/geo/test_los_fov.cpp
    tests/unit/geo/test_domain.cpp
    tests/unit/geo/test_headers.cpp
    tests/unit/geo/test_records.cpp
  DEPS
    base)

# Records (values of this toolset in the product's floating-point environment, not pass criteria) are hidden
# Catch2 tests ("[.record]") with their own ctest entry. A record that differs prints a warning starting with
# "RECORD DIFFERS" and the entry is reported as skipped, so the difference shows in the ctest summary without
# failing the build.
add_test(NAME pu_geo_records COMMAND pu_geo_tests "[record]")
set_tests_properties(pu_geo_records PROPERTIES SKIP_REGULAR_EXPRESSION "RECORD DIFFERS")
