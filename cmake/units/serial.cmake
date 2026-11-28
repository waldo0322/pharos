# SPDX-License-Identifier: MIT
# Pilot unit "serial": the sim_serial target of CH02 2.1.3 (src/core/serial/): JSON reading and writing
# (CH12 12.2.3), RFC 8785 canonical form, the toml++ -> own tree conversion and J (CH10 EQ-10-002), CSV value
# formatting (CH12 12.2) and the JSON Schema subset checker (CH02 2.8.7).
# Allowed dependencies (CH02 2.1.3): sim_base, sim_api, toml++. toml++ is header-only; its include directory is
# public because toml_bridge.hpp (the only header that includes toml++) is used by sim_core and sim_regtool too.
pilot_unit(serial
  SOURCES
    src/core/serial/number.cpp
    src/core/serial/json.cpp
    src/core/serial/jcs.cpp
    src/core/serial/csv.cpp
    src/core/serial/toml_tree.cpp
    src/core/serial/schema.cpp
  TESTS
    tests/unit/serial/test_number.cpp
    tests/unit/serial/test_json.cpp
    tests/unit/serial/test_jcs.cpp
    tests/unit/serial/test_csv.cpp
    tests/unit/serial/test_toml.cpp
    tests/unit/serial/test_schema.cpp
    tests/unit/serial/test_manifest.cpp
    tests/unit/serial/test_schema_crosscheck.cpp
  DEPS base
  INCLUDES "${PHAROS_THIRD_PARTY}/tomlplusplus/include")

# Test data extracted from the spec (CH12 12.7.6, 12.7.7, 12.10.2, 12.12.2), the typed TV-LOG-004 cells of the
# reference generator tv_log.py, and the jsonschema 4.23.0 verdicts of data/gen_schema_crosscheck.py. They are
# copied to the (ASCII) build tree so that the tests open them by a plain path; the source folder name is not
# ASCII (CH02 2.10.4).
set(_serial_data_files
  manifest.schema.json
  campaign_manifest.schema.json
  tv_log_006_manifest.json
  tv_log_006_dk_measured.json
  tv_log_006_dk_published.json
  tv_log_010_campaign_manifest.json
  tv_log_004_cells.txt
  schema_crosscheck.jsonl)
foreach(_n IN ITEMS events dwells detections looks updates tracks targets truth grid_err gospa summary eval_events quant)
  list(APPEND _serial_data_files "tv_log_004/${_n}.csv")
endforeach()
set(_serial_data_dir "${CMAKE_BINARY_DIR}/serial_test_data")
foreach(_f IN LISTS _serial_data_files)
  configure_file("${CMAKE_SOURCE_DIR}/tests/unit/serial/data/${_f}" "${_serial_data_dir}/${_f}" COPYONLY)
endforeach()
target_compile_definitions(pu_serial_tests PRIVATE "PILOT_SERIAL_DATA_DIR=\"${_serial_data_dir}\"")
