// SPDX-License-Identifier: MIT
// tests/unit/scenario/test_minsep.cpp: MDL-SCN-MINSEP-v1 (CH10 10.5, EQ-10-017), TV-SCN-010, the explicit-pair
// W-MINSEP warning, the generator's first-conflict query and bundle M of Algorithm 10.2 with the three modes.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <pharos/geo.hpp>
#include <pharos/rng.hpp>

#include "core/num/bw_table.hpp"
#include "core/rng/key.hpp"
#include "unit/scenario/scenario_test_util.hpp"
#include "world/scenario/minsep.hpp"

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
namespace scn = sim::world::scenario;

namespace {

// TV-SCN-010 input: FLAT, LOS NONE, site height 0 (blair96_geometry), BLAIR-PI tables, waveform 8, n_r = 2; two level
// straight targets crossing at 60 km.
std::string tv010_scenario(std::string_view variant_line) {
  std::string s = R"(# SPDX-License-Identifier: MIT
[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-VV-TV010"
presets = ["blair96_geometry"]
purpose = "TEST"

[run]
master_seed = 1
end_us = 60_000_000

[models]
MDL-RRM-SEARCH-v1 = "NONE"
)";
  s += variant_line;
  s += R"(
[track_class.aircraft]
dwells = 1

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [1_000_000]
k = [1]

[[target]]
name = "a"
kind = "AIRCRAFT-SEGMENTS"
spawn_us = 0
rcs_mean_m2 = 1.0
cue_range_rule = "DECLARED"
cue_range_m = 200_000.0
segments.x0_m = -5000.0
segments.y0_m = 60000.0
segments.alt_m = 3000.0
segments.speed_mps = 250.0
segments.course_deg = 90.0

[[target]]
name = "b"
kind = "AIRCRAFT-SEGMENTS"
spawn_us = 0
rcs_mean_m2 = 1.0
cue_range_rule = "DECLARED"
cue_range_m = 200_000.0
segments.x0_m = 5000.0
segments.y0_m = 60050.0
segments.alt_m = 3000.0
segments.speed_mps = 250.0
segments.course_deg = 270.0
)";
  return s;
}

scntest::Result tv010(std::string_view variant_line) {
  scntest::Case c;
  c.scenario = "scn_vv_tv010";
  c.bytes = tv010_scenario(variant_line);
  c.keep_grids = true;
  return scntest::resolve(c);
}

}  // namespace

TEST_CASE("TV-SCN-010: first and last violation of two crossing straight targets", "[scenario][tv][TST-SCN-016]") {
  struct Row {
    const char* models;
    std::int64_t first, last;
  };
  const Row rows[] = {{"", 15350000, 24650000}, {"MDL-SCN-MINSEP-v1 = \"TWO-WAY\"\n", 16700000, 23300000}};
  for (const Row& row : rows) {
    const scntest::Result r = tv010(row.models);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    REQUIRE(r.s->grids.size() == 2);
    const scn::PairViolation pv = scn::pair_violation(scn::minsep_params(*r.s->env), r.s->grids[0], r.s->grids[1]);
    CHECK(pv.first_us == row.first);
    CHECK(pv.last_us == row.last);
    // Explicit pairs only warn (10.4.1 item 1): one W-MINSEP at the first violation, source = the larger TargetId.
    REQUIRE(r.count("SCN_MINSEP") == 1);
    const sim::core::config::Message* m = r.first("SCN_MINSEP");
    CHECK(m->severity == "W-MINSEP");
    CHECK(m->target_id == 1);
    CHECK(m->t_us == row.first);
    CHECK(m->line() == std::string("W-MINSEP SCN_MINSEP target[b]#1@") + std::to_string(row.first) +
                           " target[b] = -: minimum separation (" + (row.models[0] == '\0' ? "ONE-WAY" : "TWO-WAY") +
                           ") violated with target id 0");
  }
}

TEST_CASE("TV-SCN-010: predicate values at the first ONE-WAY violation", "[scenario][tv][TST-SCN-016]") {
  const scntest::Result r = tv010("");
  REQUIRE(r.s.has_value());
  const scn::TargetGrid& a = r.s->grids[0];
  const scn::TargetGrid& b = r.s->grids[1];
  const scn::MinsepParams p = scn::minsep_params(*r.s->env);
  CHECK(p.range_sep_m == 180.0);
  const auto i = static_cast<std::size_t>(15350000 / 50000);
  const double db = std::fabs(sim::geo::wrap_pi(a.b_rad[i] - b.b_rad[i]));
  const double theta_b = std::max(sim::num::bw_table_read(*p.table, a.b_rad[i]), sim::num::bw_table_read(*p.table, b.b_rad[i]));
  const double de = std::fabs(a.e_rad[i] - b.e_rad[i]);
  const double theta_e = std::max(sim::num::bw_table_read(*p.table, a.e_rad[i] - p.tilt_rad),
                                  sim::num::bw_table_read(*p.table, b.e_rad[i] - p.tilt_rad));
  CHECK_THAT(db, WithinRel(0.03872902595521261, 1e-9));
  CHECK_THAT(theta_b, WithinRel(0.03882583214373138, 1e-9));
  CHECK_THAT(de, WithinAbs(4.150e-5, 5e-8));
  CHECK_THAT(theta_e, WithinRel(0.03970676660624796, 1e-9));
  CHECK_THAT(std::fabs(a.r_m[i] - b.r_m[i]), WithinAbs(49.928, 1e-3));
  CHECK_THAT(std::fabs(sim::geo::wrap_pi(a.b_rad[0] - b.b_rad[0])), WithinAbs(0.16621, 1e-5));
  // The grid time before the first violation is separated in bearing (margin >= 8.5e-5 rad).
  const double db_prev = std::fabs(sim::geo::wrap_pi(a.b_rad[i - 1] - b.b_rad[i - 1]));
  CHECK(db_prev - theta_b >= 8.5e-5 - 1e-6);
}

namespace {

// The run's minimum-separation parameters of SCN-ARC-SINGLE on CURVED-SPHERE: the BLAIR-PI one-way beamwidth table,
// e_b = 15 deg, n_r Delta r = 2 x 90 m.
scn::MinsepParams arc_single_params(std::shared_ptr<const scn::ScenarioEnv>& keep) {
  const scntest::Result r =
      scntest::resolve_bytes(scntest::arc_base() + scntest::straight_target("t", 0.0, 60000.0, 90.0, "spawn_us = 0"));
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  keep = r.s->env;
  return scn::minsep_params(*keep);
}

scn::TargetGrid grid(sim::world::TargetId id, std::int64_t m0, std::vector<double> r, std::vector<std::uint8_t> cov) {
  scn::TargetGrid g;
  g.id = id;
  g.grid_us = 50000;
  g.m0 = m0;
  g.r_m = std::move(r);
  g.b_rad.assign(g.r_m.size(), 0.0);
  g.e_rad.assign(g.r_m.size(), 0.3);
  g.cov = std::move(cov);
  return g;
}

}  // namespace

TEST_CASE("EQ-10-017: the wider beamwidth decides, theta_e is read at E - e_b, all three terms are strict",
          "[scenario]") {
  std::shared_ptr<const scn::ScenarioEnv> env;
  const scn::MinsepParams p = arc_single_params(env);
  REQUIRE(p.range_sep_m == 180.0);
  const double eb = p.tilt_rad;
  CHECK_THAT(eb, WithinRel(0.26179938779914941, 1e-15));
  const auto bw = [&p](double x) { return sim::num::bw_table_read(*p.table, x); };
  CHECK_THAT(bw(0.98), WithinRel(0.069731252513716604, 1e-12));
  CHECK_THAT(bw(1.05), WithinRel(0.077715106144271406, 1e-12));
  CHECK_THAT(bw(0.0382), WithinRel(0.038846891039722005, 1e-12));
  CHECK_THAT(bw(0.0782), WithinRel(0.038937565752187209, 1e-12));
  CHECK_THAT(bw(0.30), WithinRel(0.040633739617185985, 1e-12));
  CHECK_THAT(bw(0.34), WithinRel(0.04117616003769712, 1e-12));
  // |dB| = 0.07 lies between theta(0.98) and theta(1.05): the wider one decides.
  CHECK(scn::too_close(p, 50000.0, 0.98, eb, 50000.0, 1.05, eb));
  // |dE| = 0.04 is above max(theta(0.30 - e_b), theta(0.34 - e_b)) and below max(theta(0.30), theta(0.34)).
  CHECK_FALSE(scn::too_close(p, 50000.0, 0.0, 0.30, 50000.0, 0.0, 0.34));
  // The wider elevation beamwidth decides as well.
  CHECK(scn::too_close(p, 50000.0, 0.0, eb + 0.98, 50000.0, 0.0, eb + 1.05));
  // |dR| < n_r Delta r is strict; bearings on both sides of +-pi are close.
  CHECK_FALSE(scn::too_close(p, 50000.0, 0.0, eb, 50180.0, 0.0, eb));
  CHECK(scn::too_close(p, 50000.0, 0.0, eb, 50179.999999999993, 0.0, eb));
  CHECK(scn::too_close(p, 50000.0, 0.0, eb, 50000.0, 0.0, eb));
  CHECK(scn::too_close(p, 50000.0, 3.14, eb, 50000.0, -3.14, eb));
}

TEST_CASE("EQ-10-017 needs C_i(t) and C_j(t); the first conflict is the smallest TargetId (Algorithm 10.2)",
          "[scenario]") {
  std::shared_ptr<const scn::ScenarioEnv> env;
  const scn::MinsepParams p = arc_single_params(env);
  const scn::TargetGrid x = grid(9, 0, {50000, 50000, 50000, 50000, 50000, 50000}, {1, 1, 1, 1, 1, 1});
  const scn::TargetGrid k5 = grid(5, 1, {50000, 50100, 50100, 50100}, {1, 1, 1, 1});
  const scn::TargetGrid k2 = grid(2, 0, {60000, 60000, 60000, 50050, 50050}, {1, 1, 1, 1, 1});
  const scn::TargetGrid kn = grid(1, 0, {50000, 50000, 50000, 50000, 50000, 50000}, {0, 0, 0, 0, 0, 0});
  const scn::PairViolation v5 = scn::pair_violation(p, x, k5);
  CHECK(v5.first_us == 50000);
  CHECK(v5.last_us == 200000);
  const scn::PairViolation v2 = scn::pair_violation(p, x, k2);
  CHECK(v2.first_us == 150000);
  CHECK(v2.last_us == 200000);
  CHECK(scn::pair_violation(p, x, kn).first_us == -1);  // never covered: no violation
  scn::MinsepIndex index(p, 50000, 300000);
  index.add(k5);
  index.add(kn);
  index.add(k2);
  const std::optional<scn::Conflict> c = index.first_conflict(x);
  REQUIRE(c.has_value());
  CHECK(c->id == 2);  // not 5 (earlier violation), not 1 (not covered)
  CHECK(c->t_us == 150000);
  // A candidate outside the coverage where the accepted targets are close has no conflict.
  const scn::TargetGrid xo = grid(9, 0, {50000, 50000, 50000, 50000, 50000, 50000}, {1, 0, 0, 0, 0, 1});
  CHECK_FALSE(index.first_conflict(xo).has_value());
}

TEST_CASE("MinsepIndex::first_conflict equals the pair-by-pair search in ascending TargetId (random grids)",
          "[scenario]") {
  std::shared_ptr<const scn::ScenarioEnv> env;
  const scn::MinsepParams p = arc_single_params(env);
  sim::rng::Stream rs(sim::rng::derive_key(99, 0, sim::rng::Purpose::Test, 1, 0));
  std::size_t conflicts = 0;
  std::size_t bad = 0;
  for (int round = 0; round < 40; ++round) {
    std::vector<std::unique_ptr<scn::TargetGrid>> grids;
    scn::MinsepIndex index(p, 50000, 2000000);  // 40 grid times
    // TargetIds added in a shuffled order: "smallest TargetId" must not depend on the insertion order.
    std::vector<sim::world::TargetId> ids;
    for (sim::world::TargetId i = 0; i < 30; ++i) ids.push_back(i * 3 + 1);
    for (std::size_t i = ids.size(); i > 1; --i)
      std::swap(ids[i - 1], ids[static_cast<std::size_t>(rs.uniform_int(0, static_cast<std::int64_t>(i) - 1))]);
    for (const sim::world::TargetId id : ids) {
      auto x = std::make_unique<scn::TargetGrid>();
      x->id = id;
      x->grid_us = 50000;
      x->m0 = rs.uniform_int(0, 20);
      const std::int64_t len = rs.uniform_int(0, 40 - x->m0);
      for (std::int64_t k = 0; k < len; ++k) {
        // ranges on a 60 m lattice (ties and differences of exactly 180 m), bearings and elevations a few beamwidths
        x->r_m.push_back(50000.0 + 60.0 * static_cast<double>(rs.uniform_int(0, 12)));
        x->b_rad.push_back(0.02 * static_cast<double>(rs.uniform_int(-3, 3)));
        x->e_rad.push_back(0.05 + 0.02 * static_cast<double>(rs.uniform_int(0, 3)));
        x->cov.push_back(rs.uniform_int(0, 9) < 8 ? 1 : 0);
      }
      std::optional<scn::Conflict> want;
      for (const auto& k : grids) {
        const scn::PairViolation pv = scn::pair_violation(p, *x, *k);
        if (pv.first_us >= 0 && (!want || k->id < want->id)) want = scn::Conflict{k->id, pv.first_us};
      }
      const std::optional<scn::Conflict> got = index.first_conflict(*x);
      if (want) ++conflicts;
      if (want.has_value() != got.has_value() || (want && (want->id != got->id || want->t_us != got->t_us))) ++bad;
      grids.push_back(std::move(x));
      index.add(*grids.back());
    }
  }
  CHECK(bad == 0);
  CHECK(conflicts > 100);
}

TEST_CASE("10.4.2 SCN_REDRAW_LIMIT through bundle M; WARN and OFF (scenario.minsep.mode)", "[scenario]") {
  const std::string g = scntest::point_group(2).text();
  {
    const scntest::Result r = scntest::resolve_bytes(scntest::arc_base() + g);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    REQUIRE(r.count("SCN_REDRAW_LIMIT") == 1);
    CHECK(r.first("SCN_REDRAW_LIMIT")->line() ==
          "E-CFG SCN_REDRAW_LIMIT target[pt-1]#65537@0 target[pt-1] = -: member 1 of group pt was not accepted in "
          "100 attempts (CH10 10.4.2)");
    REQUIRE(r.s->members.size() == 2);
    CHECK(r.s->members[0].accepted);
    CHECK_FALSE(r.s->members[1].accepted);
    REQUIRE(r.s->members[1].attempts.size() == 100);
    for (const scn::Attempt& a : r.s->members[1].attempts) {
      CHECK(a.outcome == scn::AttemptOutcome::MINSEP);
      CHECK(a.conflict == 65536);
    }
    CHECK(r.s->groups.at(0).reject_minsep == 100);
    CHECK(r.s->groups.at(0).reject_spawn == 0);
    CHECK(r.s->targets.size() == 1);
  }
  {
    const scntest::Result w = scntest::resolve_bytes(scntest::arc_base(scntest::kCurved, "", "minsep.mode = \"WARN\"\n") + g);
    INFO(w.lines());
    REQUIRE(w.s.has_value());
    CHECK(w.s->ok);
    REQUIRE(w.count("SCN_MINSEP") == 1);
    CHECK(w.first("SCN_MINSEP")->line() ==
          "W-MINSEP SCN_MINSEP target[pt-1]#65537@0 target[pt-1] = -: minimum separation (ONE-WAY) violated with "
          "target id 65536");
    CHECK(w.s->groups.at(0).reject_minsep == 0);
    CHECK(w.s->members.at(1).attempts.size() == 1);
    CHECK(w.s->members.at(1).warned_conflict == 65536);
    CHECK(w.s->targets.size() == 2);
  }
  {
    const scntest::Result o = scntest::resolve_bytes(scntest::arc_base(scntest::kCurved, "", "minsep.mode = \"OFF\"\n") + g);
    INFO(o.lines());
    REQUIRE(o.s.has_value());
    CHECK(o.s->ok);
    CHECK(o.count("SCN_MINSEP") == 0);
    CHECK(o.s->targets.size() == 2);
  }
}

TEST_CASE("MDL-SCN-MINSEP-v1 = TWO-WAY with a group, and scenario.minsep.range_bins", "[scenario]") {
  const scntest::Result r = scntest::resolve_bytes(
      scntest::arc_base(scntest::kCurved, "MDL-SCN-MINSEP-v1 = \"TWO-WAY\"\n",
                        "minsep.mode = \"WARN\"\nminsep.range_bins = 10\n") +
      scntest::point_group(2).text());
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK(r.s->ok);
  const scn::MinsepParams p = scn::minsep_params(*r.s->env);
  CHECK(p.table == &r.s->env->pattern->two_way());
  CHECK(p.range_sep_m == 900.0);  // n_r Delta r = 10 x 90 m
  REQUIRE(r.count("SCN_MINSEP") == 1);
  CHECK(r.first("SCN_MINSEP")->text == "minimum separation (TWO-WAY) violated with target id 65536");
}

TEST_CASE("Minimum separation: OFF writes no warning", "[scenario]") {
  scntest::Case c;
  c.scenario = "scn_vv_tv010";
  c.bytes = tv010_scenario("");
  scntest::replace(*c.bytes, "[track_class.aircraft]", "[scenario.minsep]\nmode = \"OFF\"\n\n[track_class.aircraft]");
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK(r.count("SCN_MINSEP") == 0);
}
