# SPDX-License-Identifier: MIT
# gui_shell: the GUI application shell of CH13 on the gui_skeleton platform layer.
#
#   pu_gui_shell          headless core (no Win32 window, no Dear ImGui): state machine 13.3a, snapshot contract 13.3b.4,
#                         observer core (Algorithm 13.5), engine session (13.3b.10), record stores (13.3b.6), view model,
#                         string tables 13.5.3, session.toml 13.6.2, operator-view rules 13.3.2, shell core, demo
#                         services, fake run source
#   pu_gui_shell_tests    Catch2: TV-GUI-004, TV-GUI-005, TV-GUI-007 and the contract tests
#   pharos_gui_strgen     build tool: checks src/gui/strings/*.toml and the keys the sources use, writes the table
#   pu_gui_shell_app      window shell: Win32 window, D3D11, docking layout of 13.2.0, menus, status bar, dialogs,
#                         keyboard 13.3.6, screens (placeholders until a gui_panel_<id> unit provides one), self-test
#   pharos_gui            the program; ctest pharos_gui_selftest runs its hidden-window self-test
#
# Dependencies: base (time helpers, SHA-256), geo (the fake run source places targets with geo::rbe_to_enu), serial
# (TOML for session.toml and the string tables), gui_skeleton (triple buffer, command channel, fonts, Dear ImGui),
# platform (the deployment root of the executable: <install_root>/gui/, CH13 13.1.5).
set(_gsh_gen "${CMAKE_BINARY_DIR}/gui_shell_gen")

# String tables (13.5.3): en*.toml in src/gui/strings, checked against the keys every src/gui source uses.
file(GLOB _gsh_en CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/gui/strings/en*.toml")
file(GLOB_RECURSE _gsh_scan CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/gui/*.cpp" "${CMAKE_SOURCE_DIR}/src/gui/*.hpp")
list(FILTER _gsh_scan EXCLUDE REGEX "/src/gui/strings/gen_strings\\.cpp$")
set(_gsh_list "")
foreach(_f IN LISTS _gsh_en)
  string(APPEND _gsh_list "en ${_f}\n")
endforeach()
foreach(_f IN LISTS _gsh_scan)
  string(APPEND _gsh_list "src ${_f}\n")
endforeach()
file(CONFIGURE OUTPUT "${_gsh_gen}/strings_inputs.txt" CONTENT "${_gsh_list}")
add_executable(pharos_gui_strgen src/gui/strings/gen_strings.cpp)
target_link_libraries(pharos_gui_strgen PRIVATE pu_serial)
target_include_directories(pharos_gui_strgen PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_custom_command(
  OUTPUT "${_gsh_gen}/strings_table.cpp"
  COMMAND pharos_gui_strgen --out "${_gsh_gen}/strings_table.cpp" --list "${_gsh_gen}/strings_inputs.txt"
  DEPENDS pharos_gui_strgen ${_gsh_en} ${_gsh_scan} "${_gsh_gen}/strings_inputs.txt"
  COMMENT "GUI string tables (CH13 13.5.3)"
  VERBATIM)

pilot_unit(gui_shell
  SOURCES src/gui/model/gui_fsm.cpp
          src/gui/model/engine_rate.cpp
          src/gui/panels/runctl/run_folder.cpp
          src/gui/model/snapshot.cpp
          src/gui/model/tap_ring.cpp
          src/gui/model/record_store.cpp
          src/gui/model/sample_histogram.cpp
          src/gui/model/observer_core.cpp
          src/gui/model/engine_session.cpp
          src/gui/model/view_model.cpp
          src/gui/model/screen_id.cpp
          src/gui/model/strings.cpp
          src/gui/model/session.cpp
          src/gui/model/display_text.cpp
          src/gui/model/paired_trial.cpp
          src/gui/model/shell_core.cpp
          src/gui/model/demo_services.cpp
          src/gui/model/fake_run.cpp
          src/gui/model/truth_filter.cpp
          "${_gsh_gen}/strings_table.cpp"
  TESTS   tests/unit/gui/test_fsm.cpp
          tests/unit/gui/test_pacing.cpp
          tests/unit/gui/test_budget.cpp
          tests/unit/gui/test_observer.cpp
          tests/unit/gui/test_session_run.cpp
          tests/unit/gui/test_record_store.cpp
          tests/unit/gui/test_strings_session.cpp
          tests/unit/gui/test_shell_core.cpp
          tests/unit/gui/test_shell_integrate.cpp
  DEPS    gui_skeleton serial geo base platform winmm)
target_compile_definitions(pu_gui_shell_tests PRIVATE PHAROS_GUI_CATALOG_ROOT="${CMAKE_SOURCE_DIR}")
target_include_directories(pu_gui_shell_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# Window shell. Screens are plugged in by units gui_panel_<id> (see src/gui/app/panel.hpp); the table is generated at
# the end of configuration, when every such unit has been read.
add_library(pu_gui_shell_app STATIC
  src/gui/app/d3d_host.cpp
  src/gui/app/png_writer.cpp
  src/gui/app/gui_fonts.cpp
  src/gui/app/window.cpp
  src/gui/app/file_dialogs.cpp
  src/gui/app/panels.cpp
  src/gui/app/shell_ui.cpp
  src/gui/app/workspaces/host.cpp
  src/gui/app/workspaces/navigation.cpp
  src/gui/app/workspaces/source.cpp
  src/gui/app/workspaces/setup.cpp
  src/gui/app/workspaces/run.cpp
  src/gui/app/workspaces/results.cpp
  src/gui/app/workspaces/compare.cpp
  src/gui/app/run_scenes.cpp
  src/gui/app/self_test.cpp
  src/gui/app/gui_main.cpp)
include("${CMAKE_SOURCE_DIR}/cmake/BuildInfo.cmake")
set_property(SOURCE src/gui/app/shell_ui.cpp APPEND PROPERTY COMPILE_DEFINITIONS "GUI_SPEC_VERSION=\"${PHAROS_SPEC_VERSION}\"")
add_dependencies(pu_gui_shell_app pharos_build_info)
target_include_directories(pu_gui_shell_app PRIVATE "${CMAKE_BINARY_DIR}")
target_link_libraries(pu_gui_shell_app PUBLIC pu_gui_shell pu_gui_skeleton_imgui windowscodecs ole32 shell32)
target_sources(pu_gui_shell_tests PRIVATE tests/unit/gui/test_workspace_layout.cpp)
target_link_libraries(pu_gui_shell_tests PRIVATE pu_gui_shell_app)

add_executable(pharos_gui src/gui/app/main.cpp)
target_link_libraries(pharos_gui PRIVATE pu_gui_shell_app)
gui_skeleton_add_fonts(pharos_gui)
include("${CMAKE_SOURCE_DIR}/cmake/SimStage.cmake")   # its root is the build folder (CH02 2.10.2)
add_dependencies(pharos_gui sim_stage)

function(_gui_shell_panel_table)
  set(_decl "")
  set(_case "")
  foreach(_id IN ITEMS scenario settings policy run_control ppi b_scope c_scope gantt tracks resources events
                       target_detail results compare manifest model_card campaign)
    if(TARGET pu_gui_panel_${_id})
      string(TOUPPER "${_id}" _enum)
      string(APPEND _decl "std::unique_ptr<Panel> make_${_id}_panel();\n")
      string(APPEND _case "  if (id == ScreenId::${_enum}) return panels::make_${_id}_panel();\n")
      target_link_libraries(pu_gui_shell_app PUBLIC pu_gui_panel_${_id})
    endif()
  endforeach()
  # The replay controls of unit gui_replay (13.2.15), drawn by the shell in REPLAY when that unit is configured.
  set(_replay_inc "")
  set(_replay_body "  (void)vm;\n  (void)str;\n  (void)scale;\n  return false;\n")
  if(TARGET pu_gui_replay_ui)
    target_compile_definitions(pu_gui_shell_app PRIVATE PHAROS_RECORDING_SERVICE)
    target_link_libraries(pu_gui_shell_app PUBLIC pu_gui_replay_ui)
    set(_replay_inc "#include \"gui/replay/replay_controls_ui.hpp\"\n")
    set(_replay_body "  if (vm.replay == nullptr) return false;\n  replay::draw_replay_controls(*vm.replay, str, vm.selection, vm.wall_us, scale);\n  return true;\n")
  endif()
  # The 13.4.3 window and plot colours of unit gui_display, applied by apply_style when that unit is configured.
  set(_theme_inc "#include \"gui/app/widgets.hpp\"\n")
  set(_theme_body "  ui::control_style(style, theme == Theme::LIGHT, style.FontScaleMain * style.FontScaleDpi);\n")
  if(TARGET pu_gui_display_draw)
    target_link_libraries(pu_gui_shell_app PUBLIC pu_gui_display_draw)
    set(_theme_inc "#include \"gui/display/draw/theme_style.hpp\"\n#include \"implot.h\"\n")
    set(_theme_body "  display::apply_theme_colors(style, theme);\n  display::apply_plot_colors(ImPlot::GetStyle(), theme);\n")
  endif()
  file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/gui_shell_gen/panel_table.cpp" CONTENT
"// Generated by cmake/units/gui_shell.cmake from the configured gui_panel_<id> units, gui_replay and gui_display.
// Do not edit.
#include \"gui/app/panel.hpp\"
#include \"gui/app/shell_parts.hpp\"
${_replay_inc}${_theme_inc}
namespace sim::gui {
namespace panels {
${_decl}}  // namespace panels

std::unique_ptr<Panel> make_screen_panel(ScreenId id) {
${_case}  return make_placeholder_panel(id);
}

bool draw_replay_controls_bar(const ViewModel& vm, const Strings& str, float scale) {
${_replay_body}}

void apply_display_colors(ImGuiStyle& style, Theme theme) {
${_theme_body}}

}  // namespace sim::gui
")
  target_sources(pu_gui_shell_app PRIVATE "${CMAKE_BINARY_DIR}/gui_shell_gen/panel_table.cpp")
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _gui_shell_panel_table)

# Self-test without a person: hidden window, scripted run on the fake source, frames written as PNG under out/.
get_filename_component(_gsh_cfg "${CMAKE_BINARY_DIR}" NAME)
get_filename_component(_gsh_out "${CMAKE_BINARY_DIR}/.." ABSOLUTE)
add_test(NAME pharos_gui_selftest
  COMMAND pharos_gui --gui-self-test "${_gsh_out}/gui_shell_selftest_${_gsh_cfg}.png")
