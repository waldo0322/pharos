// SPDX-License-Identifier: MIT
// Validation-message mode of EVENTS in EDIT and READY (CH13 13.2.10, 13.3.4): the six 10.5.3 columns, the filters,
// the counts, the line form, the target location of a target-check message, and the view-model accessor.
#include <catch2/catch_test_macros.hpp>

#include <span>
#include <string>
#include <vector>

#include "gui/model/view_model.hpp"
#include "gui/panels/tables/validation_table.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;

namespace {

std::vector<ValidationMessage> messages() {
  return {
      {"E-CFG", "CFG_RANGE", "scn.toml:12:5", "radar.peak_power_w", "-1.0", "value outside [0, inf)"},
      {"W-HIGHLOAD", "CFG_HIGHLOAD", "registry", "-", "-", "nominal load above 1.0"},
      {"E-CFG", "CFG_TARGET_LATE_CUE", "target[ac 1]#7@1500000", "target[ac1].cue.t_us", "1500000", "cue after entry"},
      {"W-UNCUED", "CFG_UNCUED", "<unsaved>:3:1", "target[ac2]", "-", "target never cued"},
  };
}


}  // namespace

TEST_CASE("validation columns are the 10.5.3 fields", "[gui_tables][validation]") {
  const auto m = messages();
  CHECK(validation_column_name(ValidationCol::CLASS) == "class");
  CHECK(validation_column_name(ValidationCol::RULE) == "rule");
  CHECK(validation_column_name(ValidationCol::SOURCE) == "source");
  CHECK(validation_column_name(ValidationCol::PATH) == "path");
  CHECK(validation_column_name(ValidationCol::VALUE) == "value");
  CHECK(validation_column_name(ValidationCol::TEXT) == "text");
  CHECK(validation_cell(m[0], ValidationCol::CLASS) == "E-CFG");
  CHECK(validation_cell(m[0], ValidationCol::SOURCE) == "scn.toml:12:5");
  CHECK(validation_cell(m[0], ValidationCol::VALUE) == "-1.0");
  CHECK(validation_line(m[0]) == "E-CFG CFG_RANGE scn.toml:12:5 radar.peak_power_w = -1.0: value outside [0, inf)");
  CHECK(validation_line(m[1]) == "W-HIGHLOAD CFG_HIGHLOAD registry - = -: nominal load above 1.0");
}

TEST_CASE("validation filters and counts", "[gui_tables][validation]") {
  const auto m = messages();
  const ValidationCounts n = count_messages(m);
  CHECK(n.errors == 2);
  CHECK(n.warnings == 2);
  using V = std::vector<std::size_t>;
  CHECK(visible_messages(m, {}) == V{0, 1, 2, 3});
  CHECK(visible_messages(m, {.cls = ValidationFilter::Class::ERRORS}) == V{0, 2});
  CHECK(visible_messages(m, {.cls = ValidationFilter::Class::WARNINGS}) == V{1, 3});
  CHECK(visible_messages(m, {.text = "peak_power"}) == V{0});
  CHECK(visible_messages(m, {.text = "UNSAVED"}) == V{3});
  CHECK(visible_messages(m, {.cls = ValidationFilter::Class::WARNINGS, .text = "cfg_"}) == V{1, 3});
  CHECK(visible_messages(m, {.text = "nothing like this"}).empty());
}

TEST_CASE("target-check source: target[<name>]#<TargetId>@<t_us>", "[gui_tables][validation]") {
  const auto loc = target_location("target[ac 1]#7@1500000");
  REQUIRE(loc.has_value());
  CHECK(loc->name == "ac 1");
  CHECK(loc->target_id == 7);
  CHECK(loc->t_us == 1'500'000);
  const auto odd = target_location("target[a]#b]#12@0");  // the name may hold ']#'
  REQUIRE(odd.has_value());
  CHECK(odd->name == "a]#b");
  CHECK(odd->target_id == 12);
  CHECK_FALSE(target_location("scn.toml:12:5").has_value());
  CHECK_FALSE(target_location("target[ac1]#x@5").has_value());
  CHECK_FALSE(target_location("target[ac1]#5").has_value());
  CHECK_FALSE(target_location("target[ac1]#5@").has_value());
}

TEST_CASE("view-model accessor: the messages the shell put into the view model", "[gui_tables][validation]") {
  ViewModel vm;
  CHECK(validation_messages(vm).empty());
  const auto m = messages();
  vm.validation = m;
  CHECK(validation_messages(vm).size() == 4);
  CHECK(validation_messages(vm).data() == m.data());
}
