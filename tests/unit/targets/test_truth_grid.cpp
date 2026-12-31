// SPDX-License-Identifier: MIT
// MDL-TGT-TRUTHGRID-v1 (CH05 5.1a): TV-TGT-001, the grid of EQ-05-002, the query rules of 5.1a.2/5.1a.7 and the
// recomputation rule of 5.1a.6.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "targets_test_util.hpp"
#include "world/target/truth_grid.hpp"

using sim::Time;
using sim::Vec;
using namespace sim::world::target;

namespace {

// p(t) = 1.3 - 0.7 t + 0.25 t^2 + 0.11 t^3 - 0.03 t^4 + 0.004 t^5 (TV-TGT-001) and its derivatives.
double poly(double t) { return 1.3 - 0.7 * t + 0.25 * t * t + 0.11 * t * t * t - 0.03 * t * t * t * t + 0.004 * t * t * t * t * t; }
double dpoly(double t) { return -0.7 + 0.5 * t + 0.33 * t * t - 0.12 * t * t * t + 0.02 * t * t * t * t; }
double ddpoly(double t) { return 0.5 + 0.66 * t - 0.36 * t * t + 0.08 * t * t * t; }

GridNode poly_node(Time t_us) {
  const double t = sim::to_seconds(t_us);
  return GridNode{t_us, Vec<6>{{poly(t), poly(t), poly(t), dpoly(t), dpoly(t), dpoly(t)}}, Vec<3>{{ddpoly(t), ddpoly(t), ddpoly(t)}}};
}

// A segment model with a different right-hand side per segment: a = -w_j^2 p + c_j (per axis).
class Oscillator final : public ISegmentModel {
 public:
  Vec<3> accel(std::size_t seg, double tau_s, const State6& y) const override {
    const double w = 0.4 + 0.1 * static_cast<double>(seg);
    Vec<3> a{};
    for (int i = 0; i < 3; ++i) a.v[i] = -w * w * y.v[i] + 0.01 * tau_s;
    return a;
  }
  Kin closed_state(std::size_t, Time) const override { return Kin{}; }
};

bool same(const GridNode& a, const GridNode& b) {
  if (a.t_us != b.t_us) return false;
  for (int i = 0; i < 6; ++i)
    if (tt::bits(a.y.v[i]) != tt::bits(b.y.v[i])) return false;
  for (int i = 0; i < 3; ++i)
    if (tt::bits(a.a.v[i]) != tt::bits(b.a.v[i])) return false;
  return true;
}

bool same(const Kin& a, const Kin& b) {
  for (int i = 0; i < 3; ++i)
    if (tt::bits(a.p.v[i]) != tt::bits(b.p.v[i]) || tt::bits(a.v.v[i]) != tt::bits(b.v.v[i]) ||
        tt::bits(a.a.v[i]) != tt::bits(b.a.v[i]))
      return false;
  return true;
}

}  // namespace

TEST_CASE("Hermite time differences survive a large shift of the time origin", "[targets][truthgrid][REQ-EXE-004]") {
  GridNode a = poly_node(0);
  GridNode b = poly_node(50000);
  const Kin expected = hermite5(12345, a, b);
  // At this origin a binary64 time in seconds cannot preserve the same fractional seconds.
  constexpr Time origin = (Time{1} << 51) - 50001;
  a.t_us += origin;
  b.t_us += origin;
  CHECK(same(hermite5(origin + 12345, a, b), expected));
}

TEST_CASE("TV-TGT-001 quintic Hermite reproduces a fifth-degree polynomial", "[targets][truthgrid][TV-TGT-001]") {
  const GridNode na = poly_node(100000);
  const GridNode nb = poly_node(900000);
  const Kin k = hermite5(370000, na, nb);
  for (int i = 0; i < 3; ++i) {
    CHECK(std::fabs(k.p.v[i] - poly(0.37)) <= 1e-12);
    CHECK(std::fabs(k.v.v[i] - dpoly(0.37)) <= 1e-12);
    CHECK(std::fabs(k.a.v[i] - ddpoly(0.37)) <= 1e-12);
  }
  // [INFO] of 5.1a.3: the interpolation error on a test polynomial is at the 2.2e-16 level.
  CHECK(std::fabs(k.p.v[0] - poly(0.37)) <= 4e-15);
}

TEST_CASE("5.1a.3 Hermite bits (operation order of ADR-0047)", "[targets][truthgrid]") {
  // The TV-TGT-001 nodes at 0.1 s and 0.9 s with axis i scaled by 1 + 0.25 i, so that the three axes differ. The
  // expected bits are an independent reference (value set A), computed from the chapter's order: xi = sec(t - t_a) /
  // sec(t_b - t_a), the six terms summed left to right. A tolerance test does not see a reordering; these bits do.
  GridNode a{}, b{};
  a.t_us = 100000;
  b.t_us = 900000;
  for (int i = 0; i < 3; ++i) {
    const double s = 1.0 + 0.25 * i;
    a.y.v[i] = s * poly(0.1);
    a.y.v[3 + i] = s * dpoly(0.1);
    a.a.v[i] = s * ddpoly(0.1);
    b.y.v[i] = s * poly(0.9);
    b.y.v[3 + i] = s * dpoly(0.9);
    b.a.v[i] = s * ddpoly(0.9);
  }
  struct Expect {
    Time t;
    double p[3], v[3], a[3];
  };
  const Expect cases[] = {
      {370000,
       {0x1.148c12446bb55p+0, 0x1.59af16d586a2ap+0, 0x1.9ed21b66a1901p+0},
       {-0x1.e6f06d1520301p-2, -0x1.3056442d341dbp-1, -0x1.6d3451cfd8241p-1},
       {0x1.65df2a477c408p-1, 0x1.bf56f4d95b524p-1, 0x1.0c675fb59d311p+0}},
      {899999,
       {0x1.dee8b013ea4dcp-1, 0x1.2b516e0c7270bp+0, 0x1.672e840eefba5p+0},
       {-0x1.d36d1a97a5a80p-5, -0x1.2424309ec7890p-4, -0x1.5e91d3f1bc3e0p-4},
       {0x1.b8b043c910020p-1, 0x1.136e2a5daa014p+0, 0x1.4a8432d6cc018p+0}}};
  for (const Expect& e : cases) {
    const Kin k = hermite5(e.t, a, b);
    for (int i = 0; i < 3; ++i) {
      CHECK(tt::bits(k.p.v[i]) == tt::bits(e.p[i]));
      CHECK(tt::bits(k.v.v[i]) == tt::bits(e.v[i]));
      CHECK(tt::bits(k.a.v[i]) == tt::bits(e.a[i]));
    }
  }
}

TEST_CASE("EQ-05-002 grid restarts at every breakpoint; only the last step of a segment is short", "[targets][truthgrid]") {
  const Oscillator m;
  TruthGrid g(50000);
  const State6 y0{{1.0, 2.0, 3.0, 0.0, 0.0, 0.0}};
  const GridNode e0 = g.append_rk4(m, 0, 120000, y0, nullptr);
  const GridNode e1 = g.append_rk4(m, 120000, 300000, e0.y, nullptr);
  REQUIRE(g.segment_count() == 2);
  CHECK(g.node_count(0) == 4);
  CHECK(g.node_count(1) == 5);
  const Time t0[] = {0, 50000, 100000, 120000};
  const Time t1[] = {120000, 170000, 220000, 270000, 300000};
  for (int i = 0; i < 4; ++i) CHECK(g.node(m, 0, i).t_us == t0[i]);
  for (int i = 0; i < 5; ++i) CHECK(g.node(m, 1, i).t_us == t1[i]);
  CHECK(e1.t_us == 300000);

  // the end node of segment 0 and the start node of segment 1 share (p, v), but each stores its own segment's RHS
  const GridNode end0 = g.node(m, 0, 3);
  const GridNode start1 = g.node(m, 1, 0);
  for (int i = 0; i < 6; ++i) CHECK(tt::bits(end0.y.v[i]) == tt::bits(start1.y.v[i]));
  CHECK(end0.a.v[0] != start1.a.v[0]);

  // The shared boundary uses segment 1. Its shortened final step reaches xi = 1 at 300000 us,
  // where the interpolated state matches the stored node for this trajectory (5.1a.7).
  CHECK(same(g.query(m, 120000), kin_of(start1)));
  CHECK(same(g.query(m, 300000), kin_of(e1)));
  // A regular node returns the stored state. An interior query interpolates within its segment.
  CHECK(same(g.query(m, 50000), kin_of(g.node(m, 0, 1))));
  CHECK(same(g.query(m, 110000), hermite5(110000, g.node(m, 0, 2), g.node(m, 0, 3))));

  // build_segment_grid (5.1a.7 BuildSegmentGrid) gives the same nodes bit for bit
  const std::vector<GridNode> n0 = build_segment_grid(m, 0, 0, 120000, 50000, y0);
  REQUIRE(n0.size() == 4);
  for (int i = 0; i < 4; ++i) CHECK(same(n0[static_cast<std::size_t>(i)], g.node(m, 0, i)));
}

TEST_CASE("5.1a.6 discarded nodes are recomputed from checkpoints bit for bit", "[targets][truthgrid]") {
  const Oscillator m;
  const State6 y0{{1.0, -2.0, 0.5, 0.3, 0.0, -0.1}};
  // 15 s at h = 1 ms: 15 001 nodes, 4 blocks; one cache block forces recomputation on every block change
  TruthGrid g(1000, 1);
  g.append_rk4(m, 0, 15000000, y0, nullptr);
  const std::vector<GridNode> ref = build_segment_grid(m, 0, 0, 15000000, 1000, y0);
  REQUIRE(g.node_count(0) == 15001);
  REQUIRE(ref.size() == 15001);
  sim::rng::Stream s = tt::test_stream(2, 1);
  std::size_t mismatches = 0;
  for (int k = 0; k < 3000; ++k) {
    const std::int64_t i = s.uniform_int(0, 15000);
    if (!same(g.node(m, 0, i), ref[static_cast<std::size_t>(i)])) ++mismatches;
    const Time t = s.uniform_int(0, 15000000);
    const std::size_t a = static_cast<std::size_t>(t / 1000);
    const Kin q = g.query(m, t);
    const Kin r = (t % 1000 == 0) ? kin_of(ref[a]) : hermite5(t, ref[a], ref[a + 1]);
    if (!same(q, r)) ++mismatches;
  }
  CHECK(mismatches == 0);
  CHECK(g.block_computations() > 100);  // the blocks were really discarded and recomputed
  // checkpoint boundaries: node 4096 is the last node of block 0 and the first of block 1
  CHECK(same(g.node(m, 0, 4096), ref[4096]));
  CHECK(same(g.query(m, 4096500), hermite5(4096500, ref[4096], ref[4097])));
  CHECK(same(g.query(m, 4095500), hermite5(4095500, ref[4095], ref[4096])));
}
