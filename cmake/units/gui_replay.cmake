# SPDX-License-Identifier: MIT
# gui_replay: replay of a finished run in the GUI (CH13 13.2.15, CH12 12.11.4).
#
#   pu_gui_replay        headless: the run-folder checks of CH12 12.11.4 (DONE, manifest hash and schema, log.files
#                        content hashes, CSV schema MAJOR, level >= L2), the CSV loader into the live record-store
#                        type, build_run_static, the replay index with the 13.2.15 view-model source table, the replay
#                        clock (EQ-13-008), the DUMP_VIEW state members, and ReplayService (IReplayService of the shell)
#   pu_gui_replay_ui     the replay controls drawn with Dear ImGui
#   pu_gui_replay_tests  Catch2: REQ-LOG-027 (TST-LOG-027 cases), the TV-LOG-004 files through the loader, the replay
#                        clock, the 13.2.15 rules on a hand-made run, REQ-GUI-019 (TST-GUI-013) on a twin run source,
#                        the service and the controls
#
# Dependencies: gui_shell (view model, record stores, strings), logs (schema table, level tokens, CSV writer for the
# tests), registry (embedded manifest schema), serial (JSON, schema checker, TOML), geo
# (deg_to_rad), base (SHA-256). gui_display only for the tests (exact copy text of a store row). Unit list:
#   "base;kernel;services;serial;records;platform;logs;registry;geo;gui_skeleton;gui_shell;gui_display;gui_replay"
if(NOT TARGET pu_app_occupancy)   # the EQ-13-005 bins of sim_app, shared with the live GUI tap (13.2.15 OCC store)
  add_library(pu_app_occupancy STATIC src/app/occupancy.cpp)
  target_link_libraries(pu_app_occupancy PUBLIC sim_api)
  target_include_directories(pu_app_occupancy PUBLIC "${CMAKE_SOURCE_DIR}/src")
endif()

pilot_unit(gui_replay
  SOURCES src/gui/replay/run_files.cpp
          src/gui/replay/csv_load.cpp
          src/gui/replay/open_checks.cpp
          src/gui/replay/run_static_build.cpp
          src/gui/replay/replay_index.cpp
          src/gui/replay/replay_clock.cpp
          src/gui/replay/view_dump.cpp
          src/gui/replay/replay_service.cpp
  TESTS   tests/unit/gui_replay/replay_test_util.cpp
          tests/unit/gui_replay/twin_run.cpp
          tests/unit/gui_replay/test_open_checks.cpp
          tests/unit/gui_replay/test_csv_load.cpp
          tests/unit/gui_replay/test_replay_clock.cpp
          tests/unit/gui_replay/test_view_rules.cpp
          tests/unit/gui_replay/test_replay_equals_live.cpp
          tests/unit/gui_replay/test_replay_service.cpp
  DEPS    gui_shell logs registry serial geo base)
target_link_libraries(pu_gui_replay PUBLIC pu_app_occupancy)

add_library(pu_gui_replay_ui STATIC src/gui/replay/replay_controls_ui.cpp)
target_link_libraries(pu_gui_replay_ui PUBLIC pu_gui_replay pu_gui_skeleton_imgui)

target_link_libraries(pu_gui_replay_tests PRIVATE pu_gui_replay_ui pu_gui_display)
target_include_directories(pu_gui_replay_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")

# Test data from the serial unit's spec extracts (CH12 12.12.2 TV-LOG-004 blocks, 12.7.7 TV-LOG-006 manifest), copied
# into the build tree; tests write run folders under gui_replay_test_out. Both paths hold the tree's non-ASCII folder
# names, so they are passed as UTF-8 literals (CH02 2.10.4).
set(_grp_data_dir "${CMAKE_BINARY_DIR}/gui_replay_test_data")
set(_grp_files tv_log_006_manifest.json)
foreach(_n IN ITEMS events dwells detections looks updates tracks targets truth grid_err gospa summary eval_events quant)
  list(APPEND _grp_files "tv_log_004/${_n}.csv")
endforeach()
foreach(_f IN LISTS _grp_files)
  configure_file("${CMAKE_SOURCE_DIR}/tests/unit/serial/data/${_f}" "${_grp_data_dir}/${_f}" COPYONLY)
endforeach()
target_compile_definitions(pu_gui_replay_tests PRIVATE
  "GUI_REPLAY_DATA_DIR_U8=u8\"${_grp_data_dir}\""
  "GUI_REPLAY_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/gui_replay_test_out\"")
