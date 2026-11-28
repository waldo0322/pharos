# SPDX-License-Identifier: MIT
# Unit "manifest": the manifest side of sim_log (CH12 12.7, 12.9.1, 12.10.2): the run manifest builder with the
# 12.7.5 status rules, Algorithm 12.3, EQ-12-004 and the schema check before writing (src/log/manifest.*), the
# models[] / plugins[] assembly from the registry, the resolved configuration and the plug-in metadata
# (src/log/manifest_models.*), the truth envelope and its bus tap (src/log/envelope.*), the run model card of
# Algorithm 12.4 (src/log/model_card.*), the campaign manifest and H_camp (src/log/manifest_campaign.*), and the
# generated build-info header of CH02 2.10.2 (cmake/BuildInfo.cmake -> generated/build_info.hpp).
# Allowed dependencies of sim_log (CH02 2.1.3): sim_core (config, registry, records, serial), sim_base, sim_api,
# sim_platform.
# Configure with -Units "base;kernel;services;serial;records;platform;logs;registry;geo;config;manifest".

include("${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake")

pilot_unit(manifest
  SOURCES
    src/log/envelope.cpp
    src/log/manifest.cpp
    src/log/manifest_models.cpp
    src/log/model_card.cpp
    src/log/manifest_campaign.cpp
  TESTS
    tests/unit/manifest/manifest_test_util.cpp
    tests/unit/manifest/test_tv_log_002.cpp
    tests/unit/manifest/test_tv_log_006.cpp
    tests/unit/manifest/test_status_rules.cpp
    tests/unit/manifest/test_envelope.cpp
    tests/unit/manifest/test_models.cpp
    tests/unit/manifest/test_model_card.cpp
    tests/unit/manifest/test_campaign.cpp
    tests/unit/manifest/test_build_info.cpp
    tests/unit/manifest/test_log_sink.cpp
  DEPS logs config registry serial records)

# generated/build_info.hpp is included only by sim_app translation units (CH02 2.10.2); here only by the tests.
add_dependencies(pu_manifest_tests pharos_build_info)
target_include_directories(pu_manifest_tests PRIVATE "${PHAROS_BUILD_INFO_INCLUDE_DIR}")

# Test data (CH12 12.7.7, 12.8.5, 12.9.3, 12.10.2, 12.12.2 extracts) copied into the build tree; test runs write
# under manifest_test_out. Both paths hold the tree's non-ASCII folder names, so they are passed as UTF-8 literals
# (CH02 2.10.4).
set(_manifest_data_files
  tv_log_003_records.txt tv_log_006_manifest.json tv_log_006_dk_measured.json tv_log_006_dk_published.json
  tv_log_008_model_card.md tv_log_008_model_card.tex tv_log_010_campaign_manifest.json)
foreach(_n IN ITEMS eval_events events quant summary targets tracks truth)
  list(APPEND _manifest_data_files "tv_log_004/${_n}.csv")
endforeach()
set(_manifest_data_dir "${CMAKE_BINARY_DIR}/manifest_test_data")
foreach(_f IN LISTS _manifest_data_files)
  configure_file("${CMAKE_SOURCE_DIR}/tests/unit/manifest/data/${_f}" "${_manifest_data_dir}/${_f}" COPYONLY)
endforeach()
# The identity checks use the same executable availability as the build-info script.
find_program(_manifest_git NAMES git PATHS ENV PATH NO_DEFAULT_PATH NO_CACHE)
target_compile_definitions(pu_manifest_tests PRIVATE
  "PILOT_GIT_AVAILABLE=$<BOOL:${_manifest_git}>"
  "PILOT_MANIFEST_DATA_DIR_U8=u8\"${_manifest_data_dir}\""
  "PILOT_MANIFEST_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/manifest_test_out\""
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")

# CH02 TV-ARC-008 cases of the option-string rule that cmake/BuildInfo.cmake applies at configure time.
add_test(NAME pu_manifest_build_info_options
  COMMAND "${CMAKE_COMMAND}" -DBI_SELFTEST=ON -P "${PHAROS_BUILD_INFO_SCRIPT}"
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
