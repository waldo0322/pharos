# SPDX-License-Identifier: MIT
# Pilot unit "config": the configuration resolver of sim_core (src/core/config/; CH10 10.1 - 10.3 stages S0 - S2,
# CH02 2.8.5 and 2.8.6): TOML through sim_serial, the five layers of EQ-10-001, schema validation (S1) with the
# CH10 10.5.2 rule tokens, variants, used items, key activity and fill (S2), the S2 rule list (the rules whose
# conditions are other chapters' formulas are computed from C and the registry), the exploratory mark of 10.1.6 from
# the layer and class of every key and variant, the plug-in S2 calls of CH02 Algorithm 2.6 with the ParamSet and
# ResolvedConfigView of C, the canonical resolved file (10.1.8) and the configuration hashes (EQ-10-003, EQ-02-002).
# Stage S3 (templates, groups, truth checks) is sim_world's (CH02 2.1.1).
# Allowed dependencies of sim_core (CH02 2.1.3): sim_serial, sim_base, sim_api; the embedded registry and schema are
# pu_registry (sim_core in the product).
pilot_unit(config
  SOURCES
    src/core/config/messages.cpp
    src/core/config/schema.cpp
    src/core/config/values.cpp
    src/core/config/path.cpp
    src/core/config/merge.cpp
    src/core/config/s1.cpp
    src/core/config/context.cpp
    src/core/config/fill.cpp
    src/core/config/rules.cpp
    src/core/config/model_rules.cpp
    src/core/config/exploratory.cpp
    src/core/config/plugin_views.cpp
    src/core/config/hash.cpp
    src/core/config/writer.cpp
    src/core/config/resolve.cpp
  TESTS
    tests/unit/config/config_test_util.cpp
    tests/unit/config/test_hash.cpp
    tests/unit/config/test_schema.cpp
    tests/unit/config/test_layers.cpp
    tests/unit/config/test_validate.cpp
    tests/unit/config/test_model_rules.cpp
    tests/unit/config/test_cond.cpp
    tests/unit/config/test_ids.cpp
    tests/unit/config/test_plugins.cpp
    tests/unit/config/test_files.cpp
    tests/unit/config/test_rule_inputs.cpp
    tests/unit/config/test_resolve_rules.cpp
    tests/unit/config/test_exploratory.cpp
  DEPS
    base serial registry)
# The tests read scenarios/ and presets/ of the tree; the root is passed as UTF-8 so that std::filesystem::path
# does not convert it through the ANSI code page (the tree path is not ASCII, CH02 2.10.4).
target_compile_definitions(pu_config_tests PRIVATE "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")
target_include_directories(pu_config_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
