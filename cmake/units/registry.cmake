# SPDX-License-Identifier: MIT
# Pilot unit "registry": the model registry of INF-REGISTRY-v1 (CH02 2.8).
#
#   pu_registry_lang   condition grammar (CH10 10.1.6a) and ID formats (CH00 0.6.1a); C++ standard library only, so
#                      both sim_regtool and sim_core link it (CH02 2.1.3 names no home for them)
#   pu_regtool         the sim_regtool logic of Algorithm 2.7 (tools/regtool/); links sim_serial, sim_base
#   sim_regtool        the build tool; run in every build, it writes generated/registry_blob.cpp and
#                      generated/schema_blob.cpp from registry/ and schemas/ (rewritten only when the bytes change)
#   pu_registry        the embedded registry of sim_core (src/core/registry/) with the generated blobs
#   pu_registry_tests  Catch2: TV-ARC-002, TV-ARC-011, the regtool field rules and build step, the embedded registry
#
# registry/<area>.toml, schemas/structure.toml and the two manifest schema files are owner
# files, edited by hand (CH00 0.6.5). One file is generated from them and committed: schemas/config.schema.toml,
# written by tools/registry/gen.py, which also writes the generated cells of the tables of docs.
# tools/registry/verify.py compares owners and derived files with code of its own.
add_library(pu_registry_lang STATIC src/core/registry/cond.cpp src/core/registry/ids.cpp)
target_include_directories(pu_registry_lang PUBLIC "${CMAKE_SOURCE_DIR}/src")

add_library(pu_regtool STATIC tools/regtool/regtool.cpp tools/regtool/fields.cpp)
target_include_directories(pu_regtool PUBLIC "${CMAKE_SOURCE_DIR}/tools/regtool")
target_link_libraries(pu_regtool PUBLIC pu_serial pu_base pu_registry_lang)

add_executable(sim_regtool tools/regtool/main.cpp)
target_link_libraries(sim_regtool PRIVATE pu_regtool)

# The tool runs in the build folder with the repository given relative to it when the build folder lies inside
# the repository, so the command line stays ASCII (CH02 2.10.4).
set(_reg_gen "${CMAKE_BINARY_DIR}/generated")
file(RELATIVE_PATH _reg_root_rel "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
if(_reg_root_rel MATCHES "^[./]*$")
  set(_reg_root "${_reg_root_rel}")
else()
  set(_reg_root "${CMAKE_SOURCE_DIR}")
endif()
if(_reg_root STREQUAL "")
  set(_reg_root ".")
endif()
add_custom_target(sim_regtool_run ALL
  COMMAND sim_regtool --root "${_reg_root}" --out generated
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
  BYPRODUCTS "${_reg_gen}/registry_blob.cpp" "${_reg_gen}/schema_blob.cpp"
  COMMENT "sim_regtool: registry/ and schemas/ -> generated/registry_blob.cpp, schema_blob.cpp"
  VERBATIM)

pilot_unit(registry
  SOURCES
    src/core/registry/registry.cpp
    src/core/registry/bindings.cpp
    "${_reg_gen}/registry_blob.cpp"
    "${_reg_gen}/schema_blob.cpp"
  TESTS
    tests/unit/registry/test_cond.cpp
    tests/unit/registry/test_registry_hash.cpp
    tests/unit/registry/test_regtool_fields.cpp
    tests/unit/registry/test_regtool_build.cpp
    tests/unit/registry/test_embedded.cpp
  DEPS serial base pu_registry_lang)
add_dependencies(pu_registry sim_regtool_run)
target_link_libraries(pu_registry_tests PRIVATE pu_regtool)
# The tests re-read the committed registry/ and schemas/ to compare them with the embedded copy.
target_compile_definitions(pu_registry_tests PRIVATE "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")

# pu_registry_staging_tests: the staging list (tools/registry/staging.toml) against the code of the tree. Every
# plug-in of the tree is registered and matches its registry entry (CH02 2.7a.2), and every file of scenarios/ and
# every cell of campaigns/ resolves through stages S0 - S3 with the embedded registry. It needs the resolver, stage S3
# and the plug-ins, which come later in the unit list, so it is defined at the end of the configure step and only
# when those units are configured, for example with
#   -Units "base;num;geo;kernel;records;services;serial;registry;config;targets;radar;scenario;rrm;policies_l1;policies_l2"
function(_pilot_registry_staging_tests)
  set(_plugins sim_plugin_edf sim_plugin_vkb sim_plugin_wb sim_plugin_tb sim_plugin_mwmr sim_plugin_wmdd
               sim_plugin_wedd sim_plugin_dm sim_plugin_hpedf)
  foreach(t IN ITEMS pu_config pu_scenario ${_plugins})
    if(NOT TARGET ${t})
      message(STATUS "pu_registry_staging_tests: not configured (needs ${t})")
      return()
    endif()
  endforeach()
  add_executable(pu_registry_staging_tests tests/unit/registry/test_staging_runs.cpp)
  target_link_libraries(pu_registry_staging_tests PRIVATE pu_scenario pu_config pu_registry pilot_test_main ${_plugins})
  target_compile_definitions(pu_registry_staging_tests PRIVATE "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")
  add_test(NAME pu_registry_staging_tests COMMAND pu_registry_staging_tests)
endfunction()
cmake_language(DEFER CALL _pilot_registry_staging_tests)

# Python checks of the registry (standard library only). No build step writes into registry/, schemas/ or docs/.
#   PILOT_REGISTRY_PY   (default ON)   checks whose inputs are code-side files:
#     pu_registry_gen_schema_check   gen.py --check --only schema: config.schema.toml equals the generated text
#     pu_registry_verify_owners      verify.py --only owners: schema elements against the owners
#   PILOT_REGISTRY_DOCS (default OFF)  the document group, which reads docs:
#     pu_registry_gen_docs_check     gen.py --check --only docs: the generated cells equal the generated text
#     pu_registry_verify             verify.py: every check, including the manifest blocks of CH12
#     pu_registry_selftest           selftest.py: positive and negative cases in a copy under the temporary folder
option(PILOT_REGISTRY_PY "Register the Python checks of the registry (code-side inputs)" ON)
option(PILOT_REGISTRY_DOCS "Register checks that read the full maintainer specification" OFF)
if(PILOT_REGISTRY_DOCS AND (NOT EXISTS "${CMAKE_SOURCE_DIR}/docs/B_glossary.md" OR
                            IS_DIRECTORY "${CMAKE_SOURCE_DIR}/docs/B_glossary.md"))
  message(FATAL_ERROR "PILOT_REGISTRY_DOCS=ON requires the full maintainer specification (docs/B_glossary.md)")
endif()
if(PILOT_REGISTRY_DOCS AND NOT PILOT_REGISTRY_PY)
  message(FATAL_ERROR "PILOT_REGISTRY_DOCS=ON needs PILOT_REGISTRY_PY=ON")
endif()
if(PILOT_REGISTRY_PY)
  find_package(Python3 3.11 COMPONENTS Interpreter)
  # Python3_Interpreter_FOUND alone can be true for an interpreter named with -DPython3_EXECUTABLE whose version the
  # package as a whole rejects, so the package result and the version are both required here.
  if(NOT Python3_FOUND OR NOT Python3_Interpreter_FOUND OR "${Python3_VERSION}" VERSION_LESS "3.11")
    message(FATAL_ERROR "The registry checks need Python >= 3.11 (standard library only). Install it, or name the "
                        "interpreter with -DPython3_EXECUTABLE=<path>, or configure with -DPILOT_REGISTRY_PY=OFF "
                        "to leave the checks out.")
  endif()
  set(_reg_py "${Python3_EXECUTABLE}" -I -B)
  set(_reg_tools "${_reg_root}/tools/registry")
  add_test(NAME pu_registry_gen_schema_check
    COMMAND ${_reg_py} "${_reg_tools}/gen.py" --tree "${_reg_root}" --check --only schema
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_test(NAME pu_registry_verify_owners
    COMMAND ${_reg_py} "${_reg_tools}/verify.py" --tree "${_reg_root}" --only owners
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  if(PILOT_REGISTRY_DOCS)
    add_test(NAME pu_registry_gen_docs_check
      COMMAND ${_reg_py} "${_reg_tools}/gen.py" --tree "${_reg_root}" --check --only docs
      WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_test(NAME pu_registry_verify
      COMMAND ${_reg_py} "${_reg_tools}/verify.py" --tree "${_reg_root}"
      WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    add_test(NAME pu_registry_selftest
      COMMAND ${_reg_py} "${_reg_tools}/selftest.py" --tree "${_reg_root}"
      WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  endif()
else()
  message(STATUS "registry Python checks: not configured (PILOT_REGISTRY_PY=OFF)")
endif()
