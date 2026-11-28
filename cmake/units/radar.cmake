# SPDX-License-Identifier: MIT
# Pilot unit "radar": the sim_world radar sensor of CH06 (CH02 2.1.3 target sim_world, files under src/world/radar/ as
# CH06 names them): link and STC (6.2), waveforms, dwell timing and energy (6.3, 6.12), antenna pattern and beamwidth
# tables (6.4), scan loss and Doppler (6.4a, 6.6b), I/Q channel samples (6.5), range gate and SNR-GAUSS range (6.6),
# several targets in a dwell (6.6a), detection and false alarms (6.7), monopulse (6.8), look combining (6.9) and the
# sensor procedure of 6.13.3. The analytic Pd oracle of 6.10 is test code (tests/unit/radar/pdcalc_oracle.*, CH06
# says tests/oracle/pdcalc.cpp).
# Allowed dependencies of sim_world: sim_core (unit kernel), sim_base (units base, num, geo), sim_api, and the target
# models of the same library (unit targets: ITargetSim, RcsSampler). core/services.hpp (IRecordSink) and
# core/failure.hpp are header-only.
#
#   pu_radar                 the product copy of the library (no test hooks)
#   pu_radar_th              the same sources with PHAROS_TEST_HOOKS defined: the test-build copy of CH02 2.10.2 /
#                            CH14 14.1.2 (sensor hooks: zero noise, the amplitude cut of CH14 14.5.1)
#   pu_radar_tests           Catch2 tests of CH06 against pu_radar_th; the Monte Carlo vectors run as the
#                            separate ctest entry pu_radar_tests_mc
#   pu_radar_alloc_tests     steady-state allocation check of the sensor (CH02 2.2.2) against pu_radar: an own
#                            executable because it replaces the global operator new
set(_radar_sources
  src/world/radar/waveform.cpp
  src/world/radar/energy.cpp
  src/world/radar/link.cpp
  src/world/radar/dwell.cpp
  src/world/radar/timing.cpp
  src/world/radar/pattern.cpp
  src/world/radar/scanloss.cpp
  src/world/radar/doppler.cpp
  src/world/radar/range_gate.cpp
  src/world/radar/multitarget.cpp
  src/world/radar/detect.cpp
  src/world/radar/false_alarm.cpp
  src/world/radar/monopulse.cpp
  src/world/radar/look_combine.cpp
  src/world/radar/radar_sensor.cpp
  src/world/radar/config_check.cpp)
set(_radar_deps base num geo kernel targets)

pilot_unit(radar SOURCES ${_radar_sources} DEPS ${_radar_deps})

# Test-build copy (same sources, PHAROS_TEST_HOOKS). The macro is PUBLIC so that every translation unit that sees
# RadarSensorSetup through this copy sees the same layout.
# SPEC-GAP: CH14 14.1.2 links one PHAROS_TEST_HOOKS copy of the engine library into pharos_tests.exe; this tree builds
# per-unit test executables, so the radar unit makes its own copy. No target links both pu_radar and pu_radar_th.
set(_radar_dep_targets "")
foreach(d IN LISTS _radar_deps)
  if(TARGET pu_${d})
    list(APPEND _radar_dep_targets pu_${d})
  else()
    list(APPEND _radar_dep_targets ${d})
  endif()
endforeach()
add_library(pu_radar_th STATIC ${_radar_sources})
target_link_libraries(pu_radar_th PUBLIC sim_api ${_radar_dep_targets})
target_include_directories(pu_radar_th PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(pu_radar_th PUBLIC PHAROS_TEST_HOOKS)

add_executable(pu_radar_tests
  tests/unit/radar/pdcalc_oracle.cpp
  tests/unit/radar/test_link_waveform.cpp
  tests/unit/radar/test_pattern.cpp
  tests/unit/radar/test_range_doppler.cpp
  tests/unit/radar/test_detect_pd.cpp
  tests/unit/radar/test_monopulse.cpp
  tests/unit/radar/test_monopulse_cal.cpp
  tests/unit/radar/test_sensor.cpp
  tests/unit/radar/test_sensor_cases.cpp
  tests/unit/radar/test_matlab_oracle.cpp
  tests/unit/radar/test_mc.cpp)
target_link_libraries(pu_radar_tests PRIVATE pu_radar_th pilot_test_main)
target_include_directories(pu_radar_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
add_test(NAME pu_radar_tests COMMAND pu_radar_tests)
# Monte Carlo test vectors (TV-RAD-023, 025 - 028, 035) at the CH14 sample sizes are hidden Catch2 tests ("[.mc]") so
# that the default run stays short; they get their own ctest entry.
add_test(NAME pu_radar_tests_mc COMMAND pu_radar_tests "[mc]")

add_executable(pu_radar_alloc_tests tests/unit/radar/test_alloc.cpp)
target_link_libraries(pu_radar_alloc_tests PRIVATE pu_radar pilot_test_main)
target_include_directories(pu_radar_alloc_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
add_test(NAME pu_radar_alloc_tests COMMAND pu_radar_alloc_tests)
