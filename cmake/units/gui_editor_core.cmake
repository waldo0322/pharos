# SPDX-License-Identifier: MIT
# gui_editor_core: the scenario editor without its screens (CH13 13.2.1 - 13.2.3, 13.3.3, 13.3.4, headless part).
#
#   pu_gui_editor_core        scenario document (scenario layer L3) with edits, the 13.3.3 serializer and the atomic
#                             save through sim_platform; Algorithm 13.3 (validation worker on the config resolver, the
#                             debounce / cancel loop, the file watch, H_file and H_in); the settings form model of
#                             13.2.2; the policy slot model of 13.2.3; IEditorService of the shell; Algorithm 13.7
#                             BUILD_PREVIEW and the stage-S3 port (src/app/preview.*, sim_app)
#   pu_gui_editor_core_tests  Catch2: TST-GUI-002, 005, 018 and 023 at model level
#
# Dependencies: gui_display (input fields; it brings gui_shell, geo, serial, base), config and registry (resolver,
# schema, embedded registry), platform (rename and flush of the save). Minimal unit list:
#   "base;geo;serial;registry;config;platform;gui_skeleton;gui_shell;gui_display;gui_editor_core"
# With "num;kernel;targets;eval_stats;radar;scenario" configured before it, the tests also build the stage-S3 adapter over
# world::scenario::ScenarioResolver (tests/unit/gui_editor/world_stage.*) and check REQ-GUI-048 on it.
pilot_unit(gui_editor_core
  SOURCES src/app/preview.cpp
          src/gui/editor/scenario_doc.cpp
          src/gui/editor/doc_writer.cpp
          src/gui/editor/atomic_save.cpp
          src/gui/editor/provenance.cpp
          src/gui/editor/gui_params_read.cpp
          src/gui/editor/validation.cpp
          src/gui/editor/validate_loop.cpp
          src/gui/editor/form_model.cpp
          src/gui/editor/policy_model.cpp
          src/gui/editor/editor_service.cpp
  TESTS   tests/unit/gui_editor/editor_test_util.cpp
          tests/unit/gui_editor/test_doc.cpp
          tests/unit/gui_editor/test_save_roundtrip.cpp
          tests/unit/gui_editor/test_form.cpp
          tests/unit/gui_editor/test_policy.cpp
          tests/unit/gui_editor/test_validate.cpp
          tests/unit/gui_editor/test_preview.cpp
  DEPS    gui_display config registry platform serial base)
# The tests read scenarios/ and presets/ of the tree and write into the build tree; both roots are passed as UTF-8 so
# that std::filesystem::path does not convert them through the ANSI code page (the tree path is not ASCII).
target_compile_definitions(pu_gui_editor_core_tests PRIVATE
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\""
  "GUI_EDITOR_SCRATCH_U8=u8\"${CMAKE_BINARY_DIR}/gui_editor_scratch\"")
target_include_directories(pu_gui_editor_core_tests PRIVATE "${CMAKE_SOURCE_DIR}/tests")
if(TARGET pu_scenario)
  target_sources(pu_gui_editor_core_tests PRIVATE tests/unit/gui_editor/world_stage.cpp
                                                  tests/unit/gui_editor/test_world_preview.cpp)
  target_link_libraries(pu_gui_editor_core_tests PRIVATE pu_scenario)
  target_compile_definitions(pu_gui_editor_core_tests PRIVATE GUI_EDITOR_HAVE_SCENARIO=1)
endif()
