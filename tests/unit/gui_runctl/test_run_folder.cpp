// SPDX-License-Identifier: MIT
// TV-GUI-003 (CH13 13.3.5): the run folder of EQ-13-006 and the prefix-collision probability of EQ-13-007, plus the
// domain of the path function and the start target of the existing-folder question (13.3a.2, REQ-GUI-038).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <string>

#include "gui/panels/runctl/run_folder.hpp"

using namespace sim::gui::runctl;
using Choice = sim::gui::UserEventArgs::StartChoice;
using Catch::Matchers::WithinRel;

namespace {

// CH10 TV-SCN-001 expected H (TV1 and TV1B give the same hash); TV-GUI-003 prints it as d7b8592f5c02e474…993e.
constexpr const char* kHcfg = "d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e";

}  // namespace

TEST_CASE("TV-GUI-003 rows 1-2: EQ-13-006 run folder strings", "[gui_runctl][TV-GUI-003][REQ-GUI-023]") {
  // The TV writes the folder with a trailing '/' (folder notation); the function returns the path without it.
  const auto a = run_folder("<out_root>", kHcfg, "SCN-TV-001", 9223372036854775807LL, 7);
  REQUIRE(a.has_value());
  CHECK(*a + "/" == "<out_root>/hd7b8592f5c02/SCN-TV-001/s9223372036854775807-r00007/");
  const auto b = run_folder("<out_root>", kHcfg, "SCN-OTHER", 1, 3);
  REQUIRE(b.has_value());
  CHECK(*b + "/" == "<out_root>/hd7b8592f5c02/SCN-OTHER/s1-r00003/");
  // <out> of Algorithm 13.4 step 1 and the CH12 12.1.1 run_id below it
  CHECK(out_folder("<out_root>", kHcfg) == std::optional<std::string>("<out_root>/hd7b8592f5c02"));
  CHECK(run_id("SCN-TV-001", 9223372036854775807LL, 7) == "SCN-TV-001/s9223372036854775807-r00007");
}

TEST_CASE("TV-GUI-003 row 3: EQ-13-007 collision probability of the 48-bit prefix", "[gui_runctl][TV-GUI-003]") {
  // Tolerance of the TV: relative 1e-3.
  CHECK_THAT(prefix_collision_probability(1e2), WithinRel(1.7586e-11, 1e-3));
  CHECK_THAT(prefix_collision_probability(1e4), WithinRel(1.7762e-7, 1e-3));
  CHECK_THAT(prefix_collision_probability(1e6), WithinRel(1.7748e-3, 1e-3));
  // 13.3.5 text: N = 10^4 gives 1.776e-7; the approximation N^2 / 2^49 of EQ-13-007 holds for small N.
  CHECK_THAT(prefix_collision_probability(1e4), WithinRel(1.776e-7, 1e-3));
  CHECK_THAT(prefix_collision_probability(1e2), WithinRel(1e4 / std::ldexp(1.0, 49), 2e-2));
  CHECK(prefix_collision_probability(1.0) == 0.0);
  CHECK(prefix_collision_probability(0.0) == 0.0);
}

TEST_CASE("EQ-13-006: run number padding, seed text and the hash prefix", "[gui_runctl][REQ-GUI-023]") {
  CHECK(*run_folder("out", kHcfg, "SCN-X", 0, 0) == "out/hd7b8592f5c02/SCN-X/s0-r00000");
  CHECK(*run_folder("out", kHcfg, "SCN-X", 20261023, 99999) == "out/hd7b8592f5c02/SCN-X/s20261023-r99999");
  CHECK(*run_folder("out", kHcfg, "SCN-X", 5, 100000) == "out/hd7b8592f5c02/SCN-X/s5-r100000");  // not cut
  CHECK(*run_folder("out", kHcfg, "SCN-X", 5, 4294967295u) == "out/hd7b8592f5c02/SCN-X/s5-r4294967295");
  // only IDs, the hash and numbers: no time, user or machine name can enter (REQ-GUI-023, CH12 REQ-LOG-001)
  const std::string p = *run_folder("D:/runs", kHcfg, "SCN-BLAIR-T1", 1, 2);
  CHECK(p == "D:/runs/hd7b8592f5c02/SCN-BLAIR-T1/s1-r00002");
  // a root that ends in a separator gets no second one (drive roots stay valid)
  CHECK(*out_folder("D:\\", kHcfg) == "D:\\hd7b8592f5c02");
  CHECK(*out_folder("out/", kHcfg) == "out/hd7b8592f5c02");
}

TEST_CASE("EQ-13-006 domain: no path from an empty root, a bad hash text, an empty ID or a negative seed",
          "[gui_runctl]") {
  CHECK(is_config_hash(kHcfg));
  CHECK_FALSE(is_config_hash(""));
  CHECK_FALSE(is_config_hash(std::string(kHcfg).substr(0, 63)));
  CHECK_FALSE(is_config_hash(std::string(kHcfg) + "0"));
  CHECK_FALSE(is_config_hash("D7B8592F5C02E474D98880BEB348A048C1BF896FACC082DD6F78368AB73E993E"));  // upper case
  CHECK_FALSE(is_config_hash(std::string(63, '0') + "g"));
  CHECK_FALSE(run_folder("", kHcfg, "SCN-X", 1, 1).has_value());
  CHECK_FALSE(run_folder("out", "", "SCN-X", 1, 1).has_value());
  CHECK_FALSE(run_folder("out", kHcfg, "", 1, 1).has_value());
  CHECK_FALSE(run_folder("out", kHcfg, "SCN-X", -1, 1).has_value());
}

TEST_CASE("13.3a.2 existing folder: where each answer writes and what session.out_root becomes",
          "[gui_runctl][REQ-GUI-038]") {
  const StartTarget plain = start_target(Choice::NONE, "out", "");
  CHECK(plain.out_root == "out");
  CHECK_FALSE(plain.overwrite);
  const StartTarget over = start_target(Choice::OVERWRITE, "out", "");
  CHECK(over.out_root == "out");
  CHECK(over.overwrite);  // START(overwrite = true)
  const StartTarget other = start_target(Choice::OTHER_ROOT, "out", "D:/other");
  CHECK(other.out_root == "D:/other");
  CHECK_FALSE(other.overwrite);  // the other root is chosen with overwrite = false
  CHECK(start_target(Choice::OTHER_ROOT, "out", "").out_root == "out");  // a cancelled root picker changes nothing
  // The other root becomes session.out_root: a second collision there is answered in that root.
  const std::string root = session_after_choice(Choice::OTHER_ROOT, "out", "D:/other");
  CHECK(root == "D:/other");
  CHECK(start_target(Choice::OVERWRITE, root, "").out_root == "D:/other");
  CHECK(session_after_choice(Choice::OVERWRITE, "out", "D:/other") == "out");
  CHECK(session_after_choice(Choice::NONE, "out", "") == "out");
}
