// SPDX-License-Identifier: MIT
// src/world/target/truth_grid.cpp (sim_world). MDL-TGT-TRUTHGRID-v1 (CH05 5.1a).
#include "world/target/truth_grid.hpp"

#include <algorithm>

#include "core/errors.hpp"
#include "core/failure.hpp"
#include "core/num/rk4.hpp"
#include "core/time.hpp"

namespace sim::world::target {

namespace {

using core::ErrorClass;

// Walks the nodes of one RK4 segment from node idx (time t_us, state y) on: makes each node with the acceleration of
// the segment's right-hand side at tau = sec(t - b) (5.1a.2), hands it to on_node, and steps EQ-05-003 to the next
// node with step_us = min(h, e - t) (EQ-05-002). Stops after node last_idx or at t = e.
// The build pass and the recomputation from a checkpoint both run this function, so their nodes are the same bits.
template <class OnNode>
void walk_nodes(const ISegmentModel& model, std::size_t seg, Time b_us, Time e_us, Time h_us, std::int64_t idx, Time t_us,
                State6 y, std::int64_t last_idx, OnNode&& on_node) {
  auto f = [&model, seg](double tau_s, const State6& yy) {
    const Vec<3> a = model.accel(seg, tau_s, yy);
    return State6{{yy.v[3], yy.v[4], yy.v[5], a.v[0], a.v[1], a.v[2]}};
  };
  for (;;) {
    const GridNode nd{t_us, y, model.accel(seg, sim::to_seconds(t_us - b_us), y)};
    on_node(idx, nd);
    if (t_us >= e_us || idx >= last_idx) return;
    const Time step_us = std::min(h_us, e_us - t_us);
    core::require_ok(num::rk4_step<6>(f, t_us - b_us, step_us, y), "truth grid RK4 step", t_us, core::Source::TARGET_SIM);
    t_us = core::time_add_or_abort(t_us, step_us, t_us);
    ++idx;
  }
}

}  // namespace

Kin kin_of(const GridNode& n) {
  return Kin{Vec<3>{{n.y.v[0], n.y.v[1], n.y.v[2]}}, Vec<3>{{n.y.v[3], n.y.v[4], n.y.v[5]}}, n.a};
}

// EQ-05-004 - EQ-05-006. Order (5.1a.3, ADR-0047): xi = sec(t - ta) / sec(tb - ta); powers by repeated
// multiplication; every basis function and derivative summed left to right in the written term order; the six terms
// in the order pa, va, aa, pb, vb, ab with the scalar factor made first, (H1 D) va and (H2 (D D)) aa; velocity and
// acceleration divide the same kind of sum once by D and by (D D).
Kin hermite5(Time t_us, const GridNode& na, const GridNode& nb) {
  const double d = sim::to_seconds(nb.t_us - na.t_us);
  const double dd = d * d;
  const double xi = sim::to_seconds(t_us - na.t_us) / d;
  const double xi2 = xi * xi;
  const double xi3 = xi2 * xi;
  const double xi4 = xi3 * xi;
  const double xi5 = xi4 * xi;

  const double h0 = ((1.0 - 10.0 * xi3) + 15.0 * xi4) - 6.0 * xi5;
  const double h1 = ((xi - 6.0 * xi3) + 8.0 * xi4) - 3.0 * xi5;
  const double h2 = ((0.5 * xi2 - 1.5 * xi3) + 1.5 * xi4) - 0.5 * xi5;
  const double h3 = (0.5 * xi3 - xi4) + 0.5 * xi5;
  const double h4 = (-4.0 * xi3 + 7.0 * xi4) - 3.0 * xi5;
  const double h5 = (10.0 * xi3 - 15.0 * xi4) + 6.0 * xi5;

  const double d0 = (-30.0 * xi2 + 60.0 * xi3) - 30.0 * xi4;
  const double d1 = ((1.0 - 18.0 * xi2) + 32.0 * xi3) - 15.0 * xi4;
  const double d2 = ((xi - 4.5 * xi2) + 6.0 * xi3) - 2.5 * xi4;
  const double d3 = (1.5 * xi2 - 4.0 * xi3) + 2.5 * xi4;
  const double d4 = (-12.0 * xi2 + 28.0 * xi3) - 15.0 * xi4;
  const double d5 = (30.0 * xi2 - 60.0 * xi3) + 30.0 * xi4;

  const double s0 = (-60.0 * xi + 180.0 * xi2) - 120.0 * xi3;
  const double s1 = (-36.0 * xi + 96.0 * xi2) - 60.0 * xi3;
  const double s2 = ((1.0 - 9.0 * xi) + 18.0 * xi2) - 10.0 * xi3;
  const double s3 = (3.0 * xi - 12.0 * xi2) + 10.0 * xi3;
  const double s4 = (-24.0 * xi + 84.0 * xi2) - 60.0 * xi3;
  const double s5 = (60.0 * xi - 180.0 * xi2) + 120.0 * xi3;

  // Scalar factors of the six terms, made before the vector products.
  const double cp[6] = {h0, h1 * d, h2 * dd, h5, h4 * d, h3 * dd};
  const double cv[6] = {d0, d1 * d, d2 * dd, d5, d4 * d, d3 * dd};
  const double ca[6] = {s0, s1 * d, s2 * dd, s5, s4 * d, s3 * dd};

  Kin k{};
  for (int i = 0; i < 3; ++i) {
    const double x[6] = {na.y.v[i], na.y.v[3 + i], na.a.v[i], nb.y.v[i], nb.y.v[3 + i], nb.a.v[i]};
    k.p.v[i] = ((((cp[0] * x[0] + cp[1] * x[1]) + cp[2] * x[2]) + cp[3] * x[3]) + cp[4] * x[4]) + cp[5] * x[5];
    k.v.v[i] = (((((cv[0] * x[0] + cv[1] * x[1]) + cv[2] * x[2]) + cv[3] * x[3]) + cv[4] * x[4]) + cv[5] * x[5]) / d;
    k.a.v[i] = (((((ca[0] * x[0] + ca[1] * x[1]) + ca[2] * x[2]) + ca[3] * x[3]) + ca[4] * x[4]) + ca[5] * x[5]) / dd;
  }
  return k;
}

std::vector<GridNode> build_segment_grid(const ISegmentModel& model, std::size_t seg, Time b_us, Time e_us, Time h_us,
                                         const State6& y_start) {
  if (!(b_us < e_us) || h_us < 1)
    core::abort_run_from(core::Source::TARGET_SIM, ErrorClass::RES, b_us, "INTERNAL",
                         "truth grid segment [{}, {}] with h = {}", b_us, e_us, h_us);
  std::vector<GridNode> nodes;
  walk_nodes(model, seg, b_us, e_us, h_us, 0, b_us, y_start, INT64_MAX,
             [&nodes](std::int64_t, const GridNode& nd) { nodes.push_back(nd); });
  return nodes;
}

TruthGrid::TruthGrid(Time h_us, std::size_t cache_blocks) : h_us_(h_us), cache_(std::max<std::size_t>(cache_blocks, 1)) {
  if (h_us < 1)
    core::abort_run_from(core::Source::TARGET_SIM, ErrorClass::RES, -1, "INTERNAL", "truth grid step {}", h_us);
}

Time TruthGrid::start_us() const { return segs_.empty() ? -1 : segs_.front().b_us; }
Time TruthGrid::end_us() const { return segs_.empty() ? -1 : segs_.back().e_us; }

GridNode TruthGrid::append_rk4(const ISegmentModel& model, Time b_us, Time e_us, const State6& y_start, INodeSink* sink) {
  if (!(b_us < e_us) || (!segs_.empty() && segs_.back().e_us != b_us))
    core::abort_run_from(core::Source::TARGET_SIM, ErrorClass::RES, b_us, "INTERNAL",
                         "truth grid segment [{}, {}] out of order", b_us, e_us);
  const std::size_t seg = segs_.size();
  Segment s{b_us, e_us, 0, cps_.size(), false};
  GridNode last{};
  walk_nodes(model, seg, b_us, e_us, h_us_, 0, b_us, y_start, INT64_MAX, [&](std::int64_t idx, const GridNode& nd) {
    if (idx % kCheckpointStride == 0) cps_.push_back(nd.y);
    last = nd;
    s.n_nodes = idx + 1;
    if (sink != nullptr) sink->on_node(seg, nd);
  });
  segs_.push_back(s);
  return last;
}

void TruthGrid::append_closed(Time b_us, Time e_us) {
  if (!(b_us < e_us) || (!segs_.empty() && segs_.back().e_us != b_us))
    core::abort_run_from(core::Source::TARGET_SIM, ErrorClass::RES, b_us, "INTERNAL",
                         "closed segment [{}, {}] out of order", b_us, e_us);
  segs_.push_back(Segment{b_us, e_us, 0, cps_.size(), true});
}

std::size_t TruthGrid::segment_at(Time t_us) const {
  // last segment with b <= t (a query at b_j uses the segment that starts at b_j, 5.1a.2)
  const auto it = std::upper_bound(segs_.begin(), segs_.end(), t_us, [](Time t, const Segment& s) { return t < s.b_us; });
  if (it == segs_.begin()) return 0;
  return static_cast<std::size_t>((it - segs_.begin()) - 1);
}

Time TruthGrid::node_time(const Segment& s, std::int64_t i) const {
  if (i >= s.n_nodes - 1) return s.e_us;
  return core::time_add_or_abort(s.b_us, core::time_mul_or_abort(i, h_us_, s.b_us), s.b_us);
}

const TruthGrid::Block& TruthGrid::block(const ISegmentModel& model, std::size_t seg, std::int64_t m) const {
  const Segment& s = segs_[seg];
  const std::int64_t first = m * kCheckpointStride;
  ++clock_;
  for (Block& b : cache_) {
    if (b.used && b.seg == seg && b.first == first) {
      b.stamp = clock_;
      return b;
    }
  }
  // Recompute the block from its checkpoint (5.1a.6): same operations as the build pass.
  Block* victim = &cache_[0];
  for (Block& b : cache_) {
    if (!b.used) {
      victim = &b;
      break;
    }
    if (b.stamp < victim->stamp) victim = &b;
  }
  victim->used = true;
  victim->seg = seg;
  victim->first = first;
  victim->stamp = clock_;
  victim->nodes.clear();
  const std::int64_t last = std::min(first + kCheckpointStride, s.n_nodes - 1);
  std::vector<GridNode>& out = victim->nodes;
  walk_nodes(model, seg, s.b_us, s.e_us, h_us_, first, node_time(s, first), cps_[s.cp_first + static_cast<std::size_t>(m)],
             last, [&out](std::int64_t, const GridNode& nd) { out.push_back(nd); });
  ++block_computations_;
  return *victim;
}

GridNode TruthGrid::node(const ISegmentModel& model, std::size_t seg, std::int64_t i) const {
  const Segment& s = segs_[seg];
  if (s.closed || i < 0 || i >= s.n_nodes)
    core::abort_run_from(core::Source::TARGET_SIM, ErrorClass::RES, s.b_us, "INTERNAL",
                         "truth grid node {} of segment {}", i, seg);
  const Block& b = block(model, seg, i / kCheckpointStride);
  return b.nodes[static_cast<std::size_t>(i - b.first)];
}

Kin TruthGrid::query(const ISegmentModel& model, Time t_us) const {
  if (segs_.empty() || t_us < start_us() || t_us > end_us())
    core::abort_run_from(core::Source::TARGET_SIM, ErrorClass::RES, t_us, "INTERNAL",
                         "truth grid query at {} outside [{}, {}]", t_us, start_us(), end_us());
  const std::size_t seg = segment_at(t_us);
  const Segment& s = segs_[seg];
  if (s.closed) return model.closed_state(seg, t_us - s.b_us);
  std::int64_t i = (t_us - s.b_us) / h_us_;
  if (i > s.n_nodes - 1) i = s.n_nodes - 1;
  const Time t_i = node_time(s, i);
  if (t_us == t_i) return kin_of(node(model, seg, i));  // at a node: the stored value (5.1a.3)
  // t_i < t < t_{i+1}: both nodes are in block i / stride (a block holds its first node to first + stride).
  const Block& b = block(model, seg, i / kCheckpointStride);
  const std::size_t k = static_cast<std::size_t>(i - b.first);
  return hermite5(t_us, b.nodes[k], b.nodes[k + 1]);
}

}  // namespace sim::world::target
