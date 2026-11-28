// SPDX-License-Identifier: MIT
// Test helpers of the tv_pipeline unit: where tests/vectors is, and the Catch2 run of one binding over its TV file
// (shared by the front end of the release libraries and that of the test-hooks build).
#pragma once

#include <filesystem>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "tv/binding.hpp"
#include "tv/tv_file.hpp"

namespace tvt {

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
