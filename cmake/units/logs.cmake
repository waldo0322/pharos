# SPDX-License-Identifier: MIT
# Unit "logs": the sink side of sim_log (CH12 12.0 - 12.6, 12.8): the record bus LogSink (Algorithm 12.0), the row
# assembler, the CSV writer, the INF-LOGLEVEL-v1 tables, the summary.csv row set and the run finalisation
# (Algorithms 12.1, 12.1b), plus the sim_core pieces producers use: the generated column tables of the thirteen
# schemas/<file>.schema.toml (src/core/records/log_schema_table.cpp, log_columns.hpp; tools/schema/log_schema_tool.py),
# the log code tables (log_codes.hpp) and the typed row builders (row_builder.hpp).
# Allowed dependencies of sim_log (CH02 2.1.3): sim_core, sim_base, sim_api, sim_platform. In the product
# log_schema_table.cpp is part of sim_core; here it is compiled into pu_logs.
# Configure with -Units "base;kernel;services;serial;records;platform;logs".

set_property(SOURCE src/log/output_guide.cpp APPEND PROPERTY OBJECT_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/log/output_guide_data.inc")

pilot_unit(logs
  SOURCES
    src/core/records/log_schema_table.cpp
    src/log/level.cpp
    src/log/csv_writer.cpp
    src/log/row_assembler.cpp
    src/log/summary_rows.cpp
    src/log/run_folder.cpp
    src/log/output_guide.cpp
    src/log/log_sink.cpp
  TESTS
    tests/unit/logs/test_schema_table.cpp
    tests/unit/logs/test_row_builder.cpp
    tests/unit/logs/test_level.cpp
    tests/unit/logs/test_csv_writer.cpp
    tests/unit/logs/test_row_assembler.cpp
    tests/unit/logs/test_summary.cpp
    tests/unit/logs/test_log_sink.cpp
    tests/unit/logs/test_finalize.cpp
    tests/unit/logs/test_error_paths.cpp
    tests/unit/logs/test_status_matrix.cpp
    tests/unit/logs/test_vectors.cpp
    tests/unit/logs/file_lock.cpp
  DEPS services serial records platform)

if(Python3_Interpreter_FOUND)
  add_test(NAME pu_log_schema_and_guide_check COMMAND "${Python3_EXECUTABLE}" -I -B
    "${CMAKE_SOURCE_DIR}/tools/schema/log_schema_tool.py" check --tree "${CMAKE_SOURCE_DIR}")
endif()

# Test data (CH12 12.8.5, 12.12.2, 12.7.7 extracts) copied into the build tree; test runs write under logs_test_out.
# Both paths hold the tree's non-ASCII folder names, so they are passed as UTF-8 literals (CH02 2.10.4).
set(_logs_data_files tv_log_003_records.txt tv_log_004_cells.txt tv_log_006_manifest.json)
foreach(_n IN ITEMS events dwells detections looks updates tracks targets truth grid_err gospa summary eval_events quant)
  list(APPEND _logs_data_files "tv_log_004/${_n}.csv")
endforeach()
set(_logs_data_dir "${CMAKE_BINARY_DIR}/logs_test_data")
foreach(_f IN LISTS _logs_data_files)
  configure_file("${CMAKE_SOURCE_DIR}/tests/unit/logs/data/${_f}" "${_logs_data_dir}/${_f}" COPYONLY)
endforeach()
target_compile_definitions(pu_logs_tests PRIVATE
  "PILOT_LOGS_DATA_DIR_U8=u8\"${_logs_data_dir}\""
  "PILOT_LOGS_OUT_DIR_U8=u8\"${CMAKE_BINARY_DIR}/logs_test_out\""
  "PILOT_REPO_ROOT_U8=u8\"${CMAKE_SOURCE_DIR}\"")
