# SPDX-License-Identifier: MIT
# cmake/SimStage.cmake: target sim_stage of spec CH02 2.10.2 (build-tree layout). It copies the data folders and files of
# the deployed layout (CH02 2.10.9) from the tree into the build folder, byte for byte, rewriting changed files only,
# and makes the empty gui/ folder. The build folder is then the deployment root of a source build: the parent of the
# bin/ folder of every executable (CH10 10.1.2, CH13 13.1.5; platform::deploy_root). Each unit that makes a product
# executable (pharos, pharos_gui, pharos_gui_engine) includes this file and adds the dependency:
#
#   include("${CMAKE_SOURCE_DIR}/cmake/SimStage.cmake")
#   add_dependencies(<executable> sim_stage)
#
# Folders and files the tree does not have are left out. The copy runs in the build folder with the tree given
# relative to it, so the command line stays ASCII (CH02 2.10.4).
if(TARGET sim_stage)
  return()
endif()

file(RELATIVE_PATH _stage_src "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
if(_stage_src STREQUAL "")
  set(_stage_src ".")
endif()
set(_stage_cmds "")
foreach(_d IN ITEMS registry presets scenarios campaigns schemas tests/vectors tests/oracle tests/golden
                    tests/scenarios)
  if(IS_DIRECTORY "${CMAKE_SOURCE_DIR}/${_d}")
    list(APPEND _stage_cmds COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different "${_stage_src}/${_d}" "${_d}")
  endif()
endforeach()
foreach(_f IN ITEMS tools/repro/rerun.ps1)
  if(EXISTS "${CMAKE_SOURCE_DIR}/${_f}")
    get_filename_component(_f_dir "${_f}" DIRECTORY)
    list(APPEND _stage_cmds COMMAND "${CMAKE_COMMAND}" -E make_directory "${_f_dir}"
                            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_stage_src}/${_f}" "${_f}")
  endif()
endforeach()
add_custom_target(sim_stage ALL
  ${_stage_cmds}
  COMMAND "${CMAKE_COMMAND}" -E make_directory gui
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
  COMMENT "sim_stage: deployment folders of the tree -> build folder (CH02 2.10.2)"
  VERBATIM)
