# SPDX-License-Identifier: MIT
# Unit "rrm": the sim_control resource management of CH08 (src/control/rrm/), the plugin host of CH08 8.6 - 8.6b
# and CH02 2.7 (src/control/plugin_host/), the public header include/pharos/plugin_api.hpp (sim_api, INF-PLUGINAPI-v1)
# and the plain EDF plug-in ALG-EDF-v1 of CH09 9.2 (src/plugins/edf/, target sim_plugin_edf of CH02 2.7a.1).
# The resource manager implements control::IResourceManager and the host control::IPluginHost (CH02 2.4.3,
# src/control/control_api.hpp of the unit services). Their events.csv rows, looks.csv parts and timeline/1 records
# (CH12 12.3, 12.5, 12.8) go to core::IRecordSink through src/control/rrm/api_adapters.cpp, with the row builders of
# src/core/records/row_builder.hpp (header-only).
#
#   pu_rrm               sim_control part (SIM_CONTROL_TU): rrm/ and plugin_host/
#   sim_plugin_edf       sim_add_plugin of cmake/SimPlugins.cmake (CH02 2.7a.1): OBJECT library, SIM_PLUGIN_TU,
#                        SIM_PLUGIN_REG_SYMBOL=sim_reg_edf and SIM_PLUGIN_ALG_ID, linked to sim_api and sim_base only,
#                        with the plug-in include root (CH02 2.1.3)
#   pu_rrm_tests         Catch2: the CH08 8.16.2 and CH09 9.12.1 vectors of this unit, the rule cases and a run through
#                        the CH02 interfaces only
#   pu_plugin_route_tests  Catch2: the plug-in template src/plugins/_template/ compiled as a plug-in translation unit
#                        (CH02 2.7a.5) and checked against the registration rules of CH02 2.7a.1, 2.7a.2 and CH08 8.6.4
#   pu_plugin_table_*    the generated registration table (cmake/gen_plugin_table.cmake) and the registration macro:
#                        TV-ARC-006 rows 4, 5 and 7, the table form of CH02 2.7a.1 (TST-ARC-012) and the registered
#                        ID against the ALG_ID of sim_add_plugin
#   pu_plugin_include_*  the headers a plug-in translation unit reaches (CH02 2.1.3, 2.3.1)
#
# Allowed dependencies of sim_control (CH02 2.1.3): sim_core (kernel, records, config, the services headers), sim_base
# (base, num, geo) and sim_api. records gives the timeline/1 encoders; config the one ParamSet implementation
# (core::config::ConfigParamSet) and the S2 plug-in checks the tests run. Configure with
#   -Units "base;num;geo;kernel;records;services;serial;registry;config;rrm"
pilot_unit(rrm
  SOURCES
    src/control/rrm/job.cpp
    src/control/rrm/job_table.cpp
    src/control/rrm/release_rule.cpp
    src/control/rrm/threshold.cpp
    src/control/rrm/pointing.cpp
    src/control/rrm/plan.cpp
    src/control/rrm/accounting.cpp
    src/control/rrm/api_adapters.cpp
    src/control/rrm/timeline.cpp
    src/control/rrm/dispatcher.cpp
    src/control/rrm/search_manager.cpp
    src/control/rrm/host_jobs.cpp
    src/control/rrm/decision_overhead.cpp
    src/control/rrm/look_rows.cpp
    src/control/plugin_host/radar_view.cpp
    src/control/plugin_host/host.cpp
    src/control/plugin_host/contexts.cpp
    src/control/plugin_host/actions.cpp
    src/control/plugin_host/errors.cpp
    src/control/plugin_host/accounting.cpp
    src/control/plugin_host/timeline_view.cpp
  TESTS
    tests/unit/rrm/harness.cpp
    tests/unit/rrm/test_job_rules.cpp
    tests/unit/rrm/test_dwell_length.cpp
    tests/unit/rrm/test_timeline.cpp
    tests/unit/rrm/test_overhead.cpp
    tests/unit/rrm/test_plugin_api.cpp
    tests/unit/rrm/test_policy_api.cpp
    tests/unit/rrm/test_policy_extension.cpp
    tests/unit/rrm/test_edf.cpp
    tests/unit/rrm/test_manager.cpp
    tests/unit/rrm/test_interfaces.cpp
    tests/unit/rrm/test_rows.cpp
    tests/plugin/examples/test_examples.cpp
  DEPS
    base num geo kernel records services config)
target_compile_definitions(pu_rrm PRIVATE SIM_CONTROL_TU)

# The plug-in registration of CH02 2.7a.1. The test program declares the registration symbol and builds its own table
# (tests/unit/rrm/harness.cpp); the table of sim_app is generated (cmake/units/runctx.cmake).
include("${CMAKE_SOURCE_DIR}/cmake/SimPlugins.cmake")
sim_add_plugin(NAME edf ALG_ID ALG-EDF-v1 SOURCES edf.cpp edf.hpp)
target_link_libraries(pu_rrm_tests PRIVATE sim_plugin_edf)
target_include_directories(pu_rrm_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# The policy guide examples link only into the harness tests.
sim_plugin_object(pu_example_l1 ALG_ID ALG-EXT-DEMO-L1-v1 SYMBOL sim_reg_demo_l1
                  SOURCES tests/plugin/examples/two_rate.cpp)
sim_plugin_object(pu_example_l3 ALG_ID ALG-EXT-DEMO-L3-v1 SYMBOL sim_reg_demo_l3
                  SOURCES tests/plugin/examples/track_cap.cpp)
target_link_libraries(pu_rrm_tests PRIVATE pu_example_l1 pu_example_l3)

# The plug-in template, compiled like a plug-in of sim_add_plugin but under a test symbol and outside SIM_PLUGIN_LIST:
# it has no registry entry and never enters the registration table of sim_app.
sim_plugin_object(pu_plugin_template ALG_ID ALG-EXT-TEMPLATE-v1 SYMBOL sim_reg_template_check
                  SOURCES src/plugins/_template/template.cpp)
add_executable(pu_plugin_route_tests tests/unit/plugin_route/test_template.cpp)
target_link_libraries(pu_plugin_route_tests PRIVATE pu_plugin_template sim_api pilot_test_main)
add_test(NAME pu_plugin_route_tests COMMAND pu_plugin_route_tests)

# The table generator in script mode: the table text of a fixed list, and the duplicate ALG ID of TV-ARC-006 row 5.
add_test(NAME pu_plugin_table_gen
  COMMAND "${CMAKE_COMMAND}" "-DSRC=${CMAKE_SOURCE_DIR}" "-DOUT=${CMAKE_BINARY_DIR}/plugin_route" -DCASE=order
          -P "${CMAKE_SOURCE_DIR}/tests/unit/plugin_route/gen_table_check.cmake")
add_test(NAME pu_plugin_table_duplicate
  COMMAND "${CMAKE_COMMAND}" "-DSRC=${CMAKE_SOURCE_DIR}" "-DOUT=${CMAKE_BINARY_DIR}/plugin_route" -DCASE=duplicate
          -P "${CMAKE_SOURCE_DIR}/tests/unit/plugin_route/gen_table_check.cmake")
set_tests_properties(pu_plugin_table_duplicate PROPERTIES PASS_REGULAR_EXPRESSION "duplicate ALG ID ALG-WMDD-v1")

# Plug-in translation units that must not compile. Each target is compiled as sim_add_plugin compiles a plug-in
# (sim_plugin_object) under the ALG_ID given, outside the default build; its test builds it and expects the message.
# The resource lock keeps the builds of the same build folder from running at the same time under ctest -j.
#   pu_plugin_table_bad_alg_id         an ALG ID of the wrong form (CH02 2.7a.1 valid_alg_id; TV-ARC-006 row 7)
#   pu_plugin_table_bad_api_major      a required API MAJOR other than the host's (CH02 2.7a.3; TV-ARC-006 row 4)
#   pu_plugin_table_bad_same_literal   two declared IDs whose sources register the same literal: the source of
#                                      sim_plugin_edf (ALG-EDF-v1, above) declared a second time as ALG-WMDD-v1
#   pu_plugin_table_bad_undeclared_id  a registered ID that is not the declared one: the template, which registers
#                                      ALG-EXT-TEMPLATE-v1, declared as ALG-DM-v1
#   pu_plugin_include_host             a host header by its path from src/ (sim_core core/services.hpp): no include
#                                      root of a plug-in holds it (CH02 2.1.3; compiler error C1083)
#   pu_plugin_include_oracle           src/core/oracle_access.hpp reached by a relative path: its guard stops a plug-in
#                                      translation unit (CH02 2.3.1)
function(_pu_plugin_must_not_compile test target alg_id source message)
  sim_plugin_object(${target} EXCLUDE_FROM_ALL ALG_ID ${alg_id} SYMBOL sim_reg_bad SOURCES ${source})
  add_test(NAME ${test} COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --target ${target})
  set_tests_properties(${test} PROPERTIES RESOURCE_LOCK pu_plugin_build_folder PASS_REGULAR_EXPRESSION "${message}")
endfunction()
_pu_plugin_must_not_compile(pu_plugin_table_bad_alg_id pu_plugin_reg_bad_alg_id ALG-edf-v1
  tests/unit/plugin_route/bad_alg_id.cpp "invalid ALG ID")
_pu_plugin_must_not_compile(pu_plugin_table_bad_api_major pu_plugin_reg_bad_api_major ALG-WMDD-v1
  tests/unit/plugin_route/bad_api_major.cpp "plugin API MAJOR differs from the host API MAJOR")
_pu_plugin_must_not_compile(pu_plugin_table_bad_same_literal pu_plugin_reg_bad_same_literal ALG-WMDD-v1
  src/plugins/edf/edf.cpp "SIM_REGISTER_PLUGIN\\(ALG-EDF-v1\\) differs from sim_add_plugin\\(ALG_ID ALG-WMDD-v1\\)")
_pu_plugin_must_not_compile(pu_plugin_table_bad_undeclared_id pu_plugin_reg_bad_undeclared_id ALG-DM-v1
  src/plugins/_template/template.cpp
  "SIM_REGISTER_PLUGIN\\(ALG-EXT-TEMPLATE-v1\\) differs from sim_add_plugin\\(ALG_ID ALG-DM-v1\\)")
_pu_plugin_must_not_compile(pu_plugin_include_host pu_plugin_reg_bad_host_include ALG-EXT-INCLUDE-v1
  tests/unit/plugin_route/bad_host_include.cpp "C1083.*core/services\\.hpp")
_pu_plugin_must_not_compile(pu_plugin_include_oracle pu_plugin_reg_bad_oracle_include ALG-EXT-INCLUDE-v1
  tests/unit/plugin_route/bad_oracle_include.cpp "plug-in boundary: src/core/oracle_access\\.hpp")
