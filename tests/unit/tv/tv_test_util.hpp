// SPDX-License-Identifier: MIT
// Test helpers of the tv_pipeline unit: where tests/vectors is, and the Catch2 run of one binding over its TV file
// (shared by the front end of the release libraries and that of the test-hooks build).
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "tv/binding.hpp"
#include "tv/tv_file.hpp"

namespace tvt {

// Acceptance tests that use each vector's executable binding.
inline std::string acceptance_tags(std::string_view id) {
  struct Row { std::string_view vector_id; const char* tags; };
  static constexpr Row rows[] = {
      {"TV-EXE-004", "[TST-EXE-005]"},
      {"TV-EXE-005", "[TST-EXE-006]"},
      {"TV-GEO-001", "[TST-GEO-002]"},
      {"TV-GEO-002", "[TST-GEO-003]"},
      {"TV-GEO-003", "[TST-GEO-004]"},
      {"TV-GEO-004", "[TST-GEO-005]"},
      {"TV-GEO-011", "[TST-GEO-012]"},
      {"TV-GEO-012", "[TST-GEO-012]"},
      {"TV-GEO-013", "[TST-GEO-014]"},
      {"TV-GEO-014", "[TST-GEO-015]"},
      {"TV-GEO-017", "[TST-GEO-005]"},
      {"TV-GEO-018", "[TST-GEO-007]"},
      {"TV-LOG-001", "[TST-LOG-007]"},
      {"TV-SCN-001", "[TST-SCN-005]"},
      {"TV-SCN-002", "[TST-SCN-005][TST-SCN-006]"},
      {"TV-SCN-003", "[TST-SCN-002]"},
      {"TV-SCN-005", "[TST-SCN-021]"},
      {"TV-SCN-009", "[TST-SCN-011]"},
      {"TV-SCN-010", "[TST-SCN-016]"},
      {"TV-SCN-011", "[TST-SCN-014]"},
      {"TV-SCN-012", "[TST-SCN-008]"},
      {"TV-SCN-015", "[TST-SCN-011]"},
      {"TV-SCN-016", "[TST-SCN-002]"},
      {"TV-VV-001", "[TST-VV-005]"},
  };
  for (const Row& row : rows)
    if (row.vector_id == id) return row.tags;
  return {};
}

// tests/vectors of the source tree, from this header's own path (__FILE__ is UTF-8 under /utf-8, so the non-ASCII
// tree path survives through char8_t). No environment variable (CH01 REQ-SYS-077).
inline std::filesystem::path vectors_dir() {
  return std::filesystem::path(reinterpret_cast<const char8_t*>(__FILE__)).parent_path().parent_path().parent_path() /
         "vectors";
}

// One section per case of the binding's TV file, one check per expected key; STAT keys are reported as NOT-RUN.
inline void run_binding(const sim::test::tv::Binding& b) {
  const sim::test::tv::LoadResult r = sim::test::tv::load_tv(vectors_dir(), b.id);
  for (const std::string& e : r.errors) FAIL_CHECK("tests/vectors/" << b.id << ".toml: " << e);
  REQUIRE(r.tv.has_value());
  for (const sim::test::tv::Case& c : r.tv->cases) {
    DYNAMIC_SECTION(c.name) {
      const sim::test::tv::CaseResult cr = sim::test::tv::evaluate_case(*r.tv, c, b);
      if (!cr.error.empty()) FAIL_CHECK("binding error: " << cr.error);
      for (const std::string& k : cr.unread) FAIL_CHECK("input key not read by the binding: " << k);
      for (const sim::test::tv::KeyVerdict& k : cr.keys) {
        if (k.not_run) {
          WARN(k.key << ": NOT-RUN, " << k.detail);
          continue;
        }
        INFO(k.key << ": " << k.detail);
        CHECK(k.pass);
      }
    }
  }
}

}  // namespace tvt
