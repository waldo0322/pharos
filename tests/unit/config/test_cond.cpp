// SPDX-License-Identifier: MIT
// tests/unit/config/test_cond.cpp: TV-ARC-011 (CH02 2.8.3) through the resolver's condition context over the
// merged tree D, with undeclared values taken from the embedded registry and schema.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "core/config/context.hpp"
#include "core/config/fill.hpp"
#include "core/config/layers.hpp"
#include "core/registry/cond.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;

cfg::Merged merged(std::string_view fragment) {
  auto parsed = sim::serial::parse_toml(fragment);
  REQUIRE(parsed.ok());
  cfg::Layer l;
  l.role = cfg::LayerRole::kScenario;
  l.file_bit = cfg::kFileScenario;
  l.tree = std::move(parsed.root);
  cfg::Merged d;
  cfg::merge_file(d, l);
  return d;
}

constexpr std::string_view kI1 = R"(policy.plugins = ["ALG-EDF-v1"]
[models]
MDL-RAD-LOOKCOMB-v1 = "BLAIR-OR"
[[target]]
kind = "BLAIR-PRESET"
)";
constexpr std::string_view kI2 = R"(policy.plugins = ["ALG-EDF-v1"]
[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"
[[target_group]]
kind = "AIRCRAFT"
count = 5
maneuver = "RANDOM"
)";
constexpr std::string_view kI3 = R"(policy.plugins = ["ALG-EDF-v1"]
[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"
[[target]]
kind = "AIRCRAFT-RANDOM"
)";
constexpr std::string_view kI4 = R"(policy.plugins = ["ALG-QRAM-v1"]
[[target_group]]
kind = "AIRCRAFT"
count = 0
maneuver = "NONE"
)";

}  // namespace

TEST_CASE("TV-ARC-011: 32 used_if verdicts on the merged tree", "[config][cond][TV-ARC-011]") {
  const std::string_view conds[] = {
      "always",
      "class AIRCRAFT",
      "kind AIRCRAFT-RANDOM or key target_group.maneuver = RANDOM",
      "kind BLAIR-PRESET",
      "group",
      "variant MDL-RAD-LOOKCOMB-v1 != NCI",
      "plugin ALG-EDF-v1 and variant MDL-RAD-LOOKCOMB-v1 = NCI",
      "group or kind BLAIR-PRESET and key target_group.maneuver = RANDOM",
  };
  const std::string_view names[] = {"c1", "c2", "c4", "c5", "c6", "c8", "c9", "c11"};
  const bool expect[8][4] = {
      {true, true, true, true},     {true, true, true, true},     {false, true, true, false},
      {true, false, false, false},  {false, true, false, true},   {true, false, false, false},
      {false, true, true, false},   {false, true, false, true},
  };
  const std::string_view inputs[] = {kI1, kI2, kI3, kI4};
  for (int j = 0; j < 4; ++j) {
    const cfg::Merged d = merged(inputs[j]);
    cfg::ValidationLog log;
    const cfg::VariantMap v = cfg::select_variants(d, registry(), log);
    CHECK(log.messages().empty());
    const cfg::TreeContext ctx(d.tree, schema(), v);
    for (int i = 0; i < 8; ++i) {
      INFO(names[i] << " I" << (j + 1));
      const auto c = reg::parse_cond(conds[i]);
      REQUIRE(c);
      CHECK(ctx.evaluate(*c) == expect[i][j]);
    }
  }
}

TEST_CASE("class AIRCRAFT: an explicit target of an aircraft kind or an AIRCRAFT group, count = 0 too (CH10 10.1.6a)",
          "[config][cond]") {
  // Expected verdicts from CH10 10.1.6a (class C) and 10.3.1 (all four kinds are of physical class AIRCRAFT).
  const auto c = reg::parse_cond("class AIRCRAFT");
  REQUIRE(c);
  const auto verdict = [&](std::string_view fragment) {
    const cfg::Merged d = merged(fragment);
    cfg::ValidationLog log;
    const cfg::VariantMap v = cfg::select_variants(d, registry(), log);
    return cfg::TreeContext(d.tree, schema(), v).evaluate(*c);
  };
  CHECK_FALSE(verdict("policy.plugins = [\"ALG-EDF-v1\"]\n"));  // no target and no group
  for (std::string_view kind : {"BLAIR-PRESET", "AIRCRAFT-SEGMENTS", "AIRCRAFT-RANDOM", "AIRCRAFT-ARC"}) {
    INFO(kind);
    CHECK(verdict("[[target]]\nkind = \"" + std::string(kind) + "\"\n"));
  }
  CHECK(verdict("[[target_group]]\nkind = \"AIRCRAFT\"\ncount = 0\n"));
}

TEST_CASE("element evaluation reads the element's own fields and their defaults", "[config][cond]") {
  const cfg::Merged d = merged(R"(
[[target]]
kind = "AIRCRAFT-SEGMENTS"
[[target]]
kind = "AIRCRAFT-ARC"
rcs.tau_c_s = 2.0
[[target_group]]
kind = "AIRCRAFT"
)");
  cfg::ValidationLog log;
  const cfg::VariantMap v = cfg::select_variants(d, registry(), log);
  const cfg::TreeContext ctx(d.tree, schema(), v);
  const auto& targets = d.tree.find("target")->as_array();
  const auto seg = ctx.for_element("target", targets[0]);
  const auto arc = ctx.for_element("target", targets[1]);
  // target.track_class: the default of an element that does not write it (CH10 10.3.1).
  CHECK(ctx.field_value("target", targets[1], "track_class")->as_string() == "aircraft");
  CHECK(seg.evaluate(*reg::parse_cond("key kind = AIRCRAFT-SEGMENTS")));
  CHECK_FALSE(arc.evaluate(*reg::parse_cond("key kind = AIRCRAFT-SEGMENTS")));
  CHECK(arc.evaluate(*reg::parse_cond("declared rcs.tau_c_s")));
  CHECK_FALSE(seg.evaluate(*reg::parse_cond("declared rcs.tau_c_s")));
  // Prefixed paths look at the whole tree.
  CHECK(seg.evaluate(*reg::parse_cond("declared target.rcs.tau_c_s")));
  CHECK(ctx.evaluate(*reg::parse_cond("key target_group.maneuver = NONE")));  // the AIRCRAFT group's default
  CHECK(ctx.evaluate(*reg::parse_cond("explicit >= 2")));
  CHECK_FALSE(ctx.evaluate(*reg::parse_cond("explicit >= 3")));
}
