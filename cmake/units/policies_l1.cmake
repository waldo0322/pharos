# SPDX-License-Identifier: MIT
# Unit "policies_l1": the adaptive-revisit L1 plug-ins of CH09 and the two L2 selection plug-ins that go with them:
# ALG-VKB-v1 (9.6, src/plugins/vkb/), ALG-WB-v1 (9.7, src/plugins/wb/), ALG-TB-v1 (9.8, src/plugins/tb/) and the
# experimental item ALG-MWMR-v1 (9.9, src/plugins/mwmr/), on the public plug-in API include/pharos/plugin_api.hpp.
#
#   sim_plugin_<name>             sim_add_plugin of cmake/SimPlugins.cmake (CH02 2.7a.1): OBJECT library, SIM_PLUGIN_TU,
#                                 SIM_PLUGIN_REG_SYMBOL=sim_reg_<name> and SIM_PLUGIN_ALG_ID, linked to sim_api and
#                                 sim_base only, with the plug-in include root (CH02 2.1.3)
#   pu_policies_l1                INTERFACE library (the unit has no library code of its own)
#   pu_policies_l1_tests          Catch2: the CH09 9.12.1 vectors TV-ALG-009, 010, 016 and the experimental TV-ALG-008,
#                                 017, 018, the metadata of each plug-in against its registry entry (CH02 2.7a.2,
#                                 CH08 8.6.4 citations, registry classes), closed runs on the rrm unit's test harness
#                                 (tests/unit/rrm/harness.cpp, compiled into this program), the stage-S2 plug-in
#                                 checks of the config unit (core::config::check_plugins) and the source scan of
#                                 REQ-ALG-001 and REQ-ALG-002
#
# The test program declares the registration symbols itself (as the rrm unit does for sim_reg_edf); the table of
# sim_app is generated from the sim_add_plugin calls (cmake/units/runctx.cmake). Configure with
#   -Units "base;num;geo;kernel;serial;records;registry;config;services;rrm;policies_l1"
include("${CMAKE_SOURCE_DIR}/cmake/SimPlugins.cmake")
sim_add_plugin(NAME vkb ALG_ID ALG-VKB-v1 SOURCES vkb.cpp vkb.hpp)
sim_add_plugin(NAME wb ALG_ID ALG-WB-v1 SOURCES wb.cpp wb.hpp)
sim_add_plugin(NAME tb ALG_ID ALG-TB-v1 SOURCES tb.cpp tb.hpp)
sim_add_plugin(NAME mwmr ALG_ID ALG-MWMR-v1 SOURCES mwmr.cpp mwmr.hpp)

pilot_unit(policies_l1
  TESTS
    tests/unit/plugins_l1/fakes.cpp
    tests/unit/plugins_l1/registry_check.cpp
    tests/unit/plugins_l1/test_vkb.cpp
    tests/unit/plugins_l1/test_wb.cpp
    tests/unit/plugins_l1/test_tb.cpp
    tests/unit/plugins_l1/test_mwmr.cpp
    tests/unit/plugins_l1/test_harness_runs.cpp
    tests/unit/rrm/test_l1_deferred.cpp
    tests/unit/plugins_l1/test_s2.cpp
    tests/unit/plugins_l1/test_sources.cpp
    tests/unit/rrm/harness.cpp
  DEPS
    base num geo kernel records services serial registry config rrm)
target_link_libraries(pu_policies_l1_tests PRIVATE
  sim_plugin_vkb sim_plugin_wb sim_plugin_tb sim_plugin_mwmr
  sim_plugin_edf)   # the rrm harness's registration table holds ALG-EDF-v1
target_include_directories(pu_policies_l1_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
# test_sources.cpp reads the plug-in sources of the tree; the root is passed as UTF-8 so that std::filesystem::path
# does not convert it through the ANSI code page (CH02 2.10.4).
target_compile_definitions(pu_policies_l1_tests PRIVATE "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")
