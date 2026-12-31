# SPDX-License-Identifier: MIT
# Shared part of the geographic screens PPI, B-SCOPE and C-SCOPE (CH13 13.2.5, 13.2.6). Included by
# cmake/units/gui_panel_ppi.cmake, gui_panel_b_scope.cmake and gui_panel_c_scope.cmake; the first one defines it.
#
#   pu_gui_geo_common   headless rules (layers, scene from the view model, PPI camera and scope limits, declutter,
#                       trail thinning, picking, selection, read-out and copy text) and the shared Dear ImGui / ImPlot
#                       drawing of the three screens, including the scope screen class
#   pu_gui_geo_tests    Catch2: the rules above, with TV-GUI-008 and TV-GUI-012 bound through the screens' scene, and
#                       the PPI and B-SCOPE drawn without a window
#   gui_geo_visual      hidden-window frames of the three screens on the fake run source, written as PNG under out/
#                       (ctest gui_geo_visual; defined once all three screen units are configured)
#
# Dependencies: gui_display (and through it gui_shell, geo, serial, base, gui_skeleton). The tests take the BLAIR-PI
# two-way beamwidth table from the radar unit when it is configured.
include_guard(GLOBAL)

set(_geo_src "${CMAKE_SOURCE_DIR}/src/gui/panels/geo")
set(_geo_tst "${CMAKE_SOURCE_DIR}/tests/unit/gui_geo")

add_library(pu_gui_geo_common STATIC
  "${_geo_src}/scene.cpp"
  "${_geo_src}/view.cpp"
  "${_geo_src}/interact.cpp"
  "${_geo_src}/readout.cpp"
  "${_geo_src}/draw.cpp"
  "${_geo_src}/scope_panel.cpp")
target_link_libraries(pu_gui_geo_common PUBLIC sim_api pu_gui_display_draw)
target_include_directories(pu_gui_geo_common PUBLIC "${CMAKE_SOURCE_DIR}/src")

add_executable(pu_gui_geo_tests
  "${_geo_tst}/world.cpp"
  "${_geo_tst}/test_layers_view.cpp"
  "${_geo_tst}/test_scene.cpp"
  "${_geo_tst}/test_interact.cpp"
  "${_geo_tst}/test_readout.cpp"
  "${_geo_tst}/test_panels.cpp")
target_link_libraries(pu_gui_geo_tests PRIVATE $<$<TARGET_EXISTS:pu_gui_panel_ppi>:pu_gui_panel_ppi>
                      pu_gui_geo_common pilot_test_main $<$<TARGET_EXISTS:pu_radar>:pu_radar>)
target_compile_definitions(pu_gui_geo_tests PRIVATE $<$<TARGET_EXISTS:pu_radar>:GUI_GEO_HAVE_RADAR=1>
                           $<$<TARGET_EXISTS:pu_gui_panel_ppi>:GUI_GEO_HAVE_PPI=1>)
target_include_directories(pu_gui_geo_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
add_test(NAME pu_gui_geo_tests COMMAND pu_gui_geo_tests)

function(_gui_geo_visual)
  if(NOT (TARGET pu_gui_panel_ppi AND TARGET pu_gui_panel_b_scope AND TARGET pu_gui_panel_c_scope))
    return()
  endif()
  set(_t "${CMAKE_SOURCE_DIR}/tests/unit/gui_geo")
  add_executable(gui_geo_visual "${_t}/visual_main.cpp" "${_t}/world.cpp")
  target_link_libraries(gui_geo_visual PRIVATE pu_gui_shell_app pu_gui_geo_common pu_gui_panel_ppi pu_gui_panel_b_scope
                        pu_gui_panel_c_scope $<$<TARGET_EXISTS:pu_radar>:pu_radar>)
  target_compile_definitions(gui_geo_visual PRIVATE $<$<TARGET_EXISTS:pu_radar>:GUI_GEO_HAVE_RADAR=1>)
  target_include_directories(gui_geo_visual PRIVATE "${CMAKE_SOURCE_DIR}/tests")
  gui_skeleton_add_fonts(gui_geo_visual)
  get_filename_component(_cfg "${CMAKE_BINARY_DIR}" NAME)
  get_filename_component(_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
  add_test(NAME gui_geo_visual COMMAND gui_geo_visual --out "${_out}/gui_geo_visual_${_cfg}")
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _gui_geo_visual)
