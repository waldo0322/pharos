// SPDX-License-Identifier: MIT
// tests/unit/config/test_ids.cpp: TV-SCN-004 (EQ-10-006 TargetId blocks) and the SCN_TARGET_ID rules of the S2
// step assign_explicit_target_ids (CH10 10.3.6), with the TargetId order of C.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iterator>
#include <set>
#include <vector>

#include "core/config/layers.hpp"
#include "core/config/rules.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::TomlValue;

TomlValue tree(std::size_t targets, std::vector<std::int64_t> group_counts, std::vector<std::int64_t> ids = {}) {
  TomlValue c;
  sim::serial::TomlArray ts;
  for (std::size_t i = 0; i < targets; ++i) {
    TomlValue t;
    t.set("name", TomlValue::string("t" + std::to_string(i)));
    if (i < ids.size() && ids[i] >= 0) t.set("id", TomlValue::integer(ids[i]));
    ts.push_back(std::move(t));
  }
  c.set("target", TomlValue::array(std::move(ts)));
  sim::serial::TomlArray gs;
  for (std::size_t g = 0; g < group_counts.size(); ++g) {
    TomlValue grp;
    grp.set("name", TomlValue::string("g" + std::to_string(g)));
    grp.set("count", TomlValue::integer(group_counts[g]));
    gs.push_back(std::move(grp));
  }
  if (!gs.empty()) c.set("target_group", TomlValue::array(std::move(gs)));
  return c;
}

// Explicit ids of C, then the member ids of EQ-10-006 that S3 assigns.
std::set<std::int64_t> target_ids(const TomlValue& c) {
  std::set<std::int64_t> ids;
  for (const TomlValue& t : c.find("target")->as_array()) ids.insert(t.find("id")->as_int());
  if (const TomlValue* gs = c.find("target_group")) {
    for (std::size_t g = 0; g < gs->as_array().size(); ++g) {
      const std::int64_t n = gs->as_array()[g].find("count")->as_int();
      for (std::int64_t m = 0; m < n; ++m) ids.insert(cfg::member_target_id(static_cast<std::int64_t>(g), m));
    }
  }
  return ids;
}

}  // namespace

TEST_CASE("TV-SCN-004: TargetIds of 3 explicit targets and groups of 50 and 10", "[config][ids][TV-SCN-004]") {
  TomlValue c = tree(3, {50, 10});
  cfg::Merged d;
  d.tree = c;
  cfg::ValidationLog log;
  cfg::assign_explicit_target_ids(c, d, log);
  CHECK(log.messages().empty());
  const auto ids = target_ids(c);
  std::set<std::int64_t> expect{0, 1, 2};
  for (std::int64_t i = 65536; i <= 65585; ++i) expect.insert(i);
  for (std::int64_t i = 131072; i <= 131081; ++i) expect.insert(i);
  CHECK(ids == expect);
  CHECK(ids.size() == 63);
}

TEST_CASE("TV-SCN-004: a count axis keeps the TargetIds of the first members", "[config][ids][TV-SCN-004]") {
  TomlValue c50 = tree(0, {50});
  TomlValue c100 = tree(0, {100});
  const auto a = target_ids(c50), b = target_ids(c100);
  std::vector<std::int64_t> both;
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(both));
  REQUIRE(both.size() == 50);
  CHECK(both.front() == 65536);
  CHECK(both.back() == 65585);
}

TEST_CASE("declared explicit ids: all or none, distinct, below B_ID with groups (SCN_TARGET_ID)", "[config][ids]") {
  cfg::Merged d;
  {
    TomlValue c = tree(3, {}, {5, -1, 2});
    d.tree = c;
    cfg::ValidationLog log;
    cfg::assign_explicit_target_ids(c, d, log);
    REQUIRE(log.messages().size() == 1);
    CHECK(log.messages()[0].rule == "SCN_TARGET_ID");
    CHECK(log.messages()[0].path == "target[t1].id");
  }
  {
    TomlValue c = tree(2, {}, {4, 4});
    d.tree = c;
    cfg::ValidationLog log;
    cfg::assign_explicit_target_ids(c, d, log);
    CHECK(log.count("SCN_TARGET_ID") == 1);
  }
  {
    TomlValue c = tree(1, {1}, {65536});
    d.tree = c;
    cfg::ValidationLog log;
    cfg::assign_explicit_target_ids(c, d, log);
    CHECK(log.count("SCN_TARGET_ID") == 1);
  }
  {
    // Without groups the declared ids may be large, and C lists the targets in TargetId order.
    TomlValue c = tree(3, {}, {70000, 2, 9});
    d.tree = c;
    cfg::ValidationLog log;
    cfg::assign_explicit_target_ids(c, d, log);
    CHECK(log.messages().empty());
    cfg::sort_targets_by_id(c);
    const auto& ts = c.find("target")->as_array();
    CHECK(ts[0].find("name")->as_string() == "t1");
    CHECK(ts[1].find("name")->as_string() == "t2");
    CHECK(ts[2].find("name")->as_string() == "t0");
  }
}
