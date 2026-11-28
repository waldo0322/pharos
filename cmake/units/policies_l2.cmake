# SPDX-License-Identifier: MIT
# Unit "policies_l2": the CH09 L2 dispatch-rule plug-ins ALG-WMDD-v1 (9.3), ALG-WEDD-v1 (9.3), ALG-DM-v1 (9.3a) and
# ALG-HPEDF-v1 (9.9a) on the public plug-in API include/pharos/plugin_api.hpp (INF-PLUGINAPI-v1).
#
#   sim_plugin_<name>              sim_add_plugin of cmake/SimPlugins.cmake (CH02 2.7a.1): OBJECT library,
#                                  SIM_PLUGIN_TU, SIM_PLUGIN_REG_SYMBOL=sim_reg_<name> and SIM_PLUGIN_ALG_ID, linked to
#                                  sim_api and sim_base only, with the plug-in include root (CH02 2.1.3). A program
#                                  that registers the plug-in links the OBJECT library directly (its objects do not
#                                  travel through INTERFACE links) and names sim_reg_<name> in its registration table.
#   pu_policies_l2                 INTERFACE: the usage requirements of the four plug-ins
#   pu_policies_l2_tests           Catch2: TV-ALG-002 (WMDD, WEDD rows), TV-ALG-019, TV-ALG-020 (DM row), TST-ALG-003
#                                  (policy-list matrix of the nine ACTIVE built-in items through the configuration
#                                  resolver, and every built L1 with every built L2 on the plug-in host), TST-ALG-004,
#                                  the start self-check against the registry (with the CH08 8.6.4 citations and the
#                                  registry classes), and one closed loop per plug-in on the rrm unit's test harness
#                                  (tests/unit/rrm/harness.cpp) and the config unit's resolver fixtures
#                                  (tests/unit/config/config_test_util.cpp), both compiled in unchanged.
#
# Configure with
#   -Units "base;num;geo;kernel;serial;records;registry;config;services;rrm;policies_l2"
# The test program writes its own tables; the table of sim_app is generated from the sim_add_plugin calls
# (cmake/units/runctx.cmake).
include("${CMAKE_SOURCE_DIR}/cmake/SimPlugins.cmake")
sim_add_plugin(NAME wmdd ALG_ID ALG-WMDD-v1 SOURCES wmdd.cpp wmdd.hpp)
sim_add_plugin(NAME wedd ALG_ID ALG-WEDD-v1 SOURCES wedd.cpp wedd.hpp)
sim_add_plugin(NAME dm ALG_ID ALG-DM-v1 SOURCES dm.cpp dm.hpp)
sim_add_plugin(NAME hpedf ALG_ID ALG-HPEDF-v1 SOURCES hpedf.cpp hpedf.hpp)
set(_pl2_plugins wmdd wedd dm hpedf)

pilot_unit(policies_l2
  TESTS
    tests/unit/plugins_l2/l2_test_util.cpp
    tests/unit/plugins_l2/test_keys.cpp
    tests/unit/plugins_l2/test_hpedf.cpp
    tests/unit/plugins_l2/test_meta.cpp
    tests/unit/plugins_l2/test_matrix.cpp
    tests/unit/plugins_l2/test_closed_loop.cpp
    tests/unit/rrm/harness.cpp
    tests/unit/config/config_test_util.cpp
  DEPS
    base geo)
foreach(p IN LISTS _pl2_plugins)
  target_link_libraries(pu_policies_l2 INTERFACE sim_plugin_${p})
  target_link_libraries(pu_policies_l2_tests PRIVATE sim_plugin_${p})
endforeach()
target_link_libraries(pu_policies_l2_tests PRIVATE pu_rrm sim_plugin_edf pu_config pu_registry pu_serial)
target_include_directories(pu_policies_l2_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
# The tests read registry-independent tree files (scenarios/, presets/, the plug-in sources); the root is passed as
# UTF-8 so that std::filesystem::path does not convert it through the ANSI code page (CH02 2.10.4).
target_compile_definitions(pu_policies_l2_tests PRIVATE "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")
