// SPDX-License-Identifier: MIT
// The code binding table of CH02 2.8.3 (src/app/bindings/model_bindings.cpp): order, the startup self-check against
// the registry, and the unit configurations that the run assembler makes from a resolved configuration.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "app/bindings/model_bindings.hpp"
#include "app/unit_config.hpp"
#include "unit/app/app_test_util.hpp"

TEST_CASE("binding table: strictly increasing in (id, variant) byte order, no empty function", "[app][bindings]") {
  const std::span<const sim::app::ModelBinding> t = sim::app::model_bindings();
  REQUIRE(t.size() > 100);
  for (std::size_t i = 0; i < t.size(); ++i) {
    CHECK(t[i].apply != nullptr);
    if (i == 0) continue;
    const bool less = t[i - 1].id != t[i].id ? t[i - 1].id < t[i].id : t[i - 1].variant < t[i].variant;
    INFO(t[i - 1].id << ":" << t[i - 1].variant << " before " << t[i].id << ":" << t[i].variant);
    CHECK(less);
  }
  CHECK(sim::app::find_model_binding("MDL-RAD-LOOKCOMB-v1", "NCI") != nullptr);
  CHECK(sim::app::find_model_binding("MDL-RAD-LOOKCOMB-v1", "nci") == nullptr);
  CHECK(sim::app::find_model_binding("MDL-RAD-SEARCH-v1", "BLAIR-10KM") == nullptr);   // no code: not bound
}

TEST_CASE("binding table: CH02 2.8.3 self-check against the embedded registry", "[app][bindings]") {
  // One binding for every implemented variant of every MDL item and multi-variant INF item, and nothing else.
  const std::vector<std::string> unexpected = sim::app::check_model_bindings(apptest::embedded_registry());
  for (const std::string& line : unexpected) UNSCOPED_INFO(line);
  CHECK(unexpected.empty());
}
