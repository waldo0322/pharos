# SPDX-License-Identifier: MIT
# pilot_unit(<name> [SOURCES <files...>] [TESTS <files...>] [DEPS <units or targets...>] [INCLUDES <dirs...>])
#
# Creates the library pu_<name> (STATIC, or INTERFACE when SOURCES is empty) and, when TESTS
# is given, the Catch2 executable pu_<name>_tests, registered with ctest under the same name.
# File paths are relative to the pilot root. A DEPS entry <d> links pu_<d> when that unit is
# configured, otherwise it is passed to target_link_libraries unchanged.
# Code includes its headers relative to src/ (for example "core/time.hpp") and public API
# headers as <pharos/...>.
function(pilot_unit name)
  cmake_parse_arguments(PU "" "" "SOURCES;TESTS;DEPS;INCLUDES" ${ARGN})
  set(deps "")
  foreach(d IN LISTS PU_DEPS)
    if(TARGET pu_${d})
      list(APPEND deps pu_${d})
    else()
      list(APPEND deps ${d})
    endif()
  endforeach()
  if(PU_SOURCES)
    add_library(pu_${name} STATIC ${PU_SOURCES})
    target_link_libraries(pu_${name} PUBLIC sim_api ${deps})
    target_include_directories(pu_${name} PUBLIC "${CMAKE_SOURCE_DIR}/src" ${PU_INCLUDES})
  else()
    add_library(pu_${name} INTERFACE)
    target_link_libraries(pu_${name} INTERFACE sim_api ${deps})
    target_include_directories(pu_${name} INTERFACE "${CMAKE_SOURCE_DIR}/src" ${PU_INCLUDES})
  endif()
  if(PU_TESTS)
    add_executable(pu_${name}_tests ${PU_TESTS})
    target_link_libraries(pu_${name}_tests PRIVATE pu_${name} pilot_test_main)
    add_test(NAME pu_${name}_tests COMMAND pu_${name}_tests)
  endif()
endfunction()
