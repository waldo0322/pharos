// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/truth_grid.hpp (sim_world). MDL-TGT-TRUTHGRID-v1:RK4-HERMITE5 (CH05 5.1a): policy-independent
// truth on a fixed grid that restarts at every breakpoint (EQ-05-002), classical RK4 between nodes (EQ-05-003 =
// INF-NUM-v1 N9), quintic Hermite interpolation between neighbour nodes of one segment (EQ-05-004 - EQ-05-006),
// closed-form segments without nodes (CH05 5.2.5), and the storage rule of 5.1a.6 (checkpoints at the first node of
// every segment and every 4 096 nodes after it; discarded nodes are recomputed bit for bit from a checkpoint).
//
// The grid knows no motion model. The model supplies the right-hand side of each segment (ISegmentModel::accel) and
// the closed-form state of closed segments. Coordinates are the integration frame of the model (aircraft: site ENU).

#include <cstddef>
#include <cstdint>
#include <vector>

#include <pharos/types.hpp>

namespace sim::world::target {

using State6 = Vec<6>;  // y = (p, v)

struct Kin {      // position, velocity, kinematic acceleration in the integration frame
  Vec<3> p;
  Vec<3> v;
  Vec<3> a;
};

struct GridNode {  // one grid node: time, state y = (p, v), acceleration a stored at the node (5.1a.2)
  Time t_us;
  State6 y;
  Vec<3> a;
};

Kin kin_of(const GridNode& n);

// EQ-05-004 - EQ-05-006 in the order of 5.1a.3. The query also uses xi = 1 at the end of a shortened
// final step. Velocity and acceleration can then differ from the stored node in their last bits.
Kin hermite5(Time t_us, const GridNode& na, const GridNode& nb);

class ISegmentModel {
 public:
  virtual ~ISegmentModel() = default;
  // Acceleration a(tau, p, v) of segment seg's right-hand side at local time tau_s = sec(t - b_seg) (5.1a.2).
  virtual Vec<3> accel(std::size_t seg, double tau_s, const State6& y) const = 0;
  // State of a closed-form segment at t_rel_us = t - b_seg, 0 <= t_rel_us <= e_seg - b_seg (5.2.5).
  virtual Kin closed_state(std::size_t seg, Time t_rel_us) const = 0;
};

// Sees every node while a segment is first built (scenario checks of 5.1a.4, 5.2.3, 5.2.8).
class INodeSink {
 public:
  virtual ~INodeSink() = default;
  virtual void on_node(std::size_t seg, const GridNode& node) = 0;
};

// The 5.1a.7 BuildSegmentGrid pseudocode for one segment [b_us, e_us]: every node, start node first. The test
// harness uses it to integrate a segment without the closed-form decision (TV-TGT-005, TV-TGT-006). Its nodes are
// bit-identical to the ones TruthGrid stores and recomputes.
std::vector<GridNode> build_segment_grid(const ISegmentModel& model, std::size_t seg, Time b_us, Time e_us, Time h_us,
                                         const State6& y_start);

class TruthGrid {
 public:
  static constexpr std::int64_t kCheckpointStride = 4096;  // 5.1a.6 [A] (ADR-0047)
  static constexpr std::size_t kDefaultCacheBlocks = 4;

  // h_us: class step h (the internal constant h_ac of CH05 5.1a.8). cache_blocks: blocks of up to 4 097 nodes kept in
  // memory (least recently used are discarded and recomputed when needed).
  // SPEC-GAP: CH05 5.1a.6 sets no cache budget. The default is four blocks per target.
  // The working set design target is 1e9 bytes. Storing every node for 200 one-hour targets at 50 ms
  // per step would take about 1.15e9 bytes (80 bytes per node).
  explicit TruthGrid(Time h_us, std::size_t cache_blocks = kDefaultCacheBlocks);

  // Appends the next segment [b_us, e_us] (b_us equals the previous segment's end) and integrates it from y_start,
  // calling sink (may be null) for every node. Returns the segment's last node.
  GridNode append_rk4(const ISegmentModel& model, Time b_us, Time e_us, const State6& y_start, INodeSink* sink);
  // Appends a closed-form segment [b_us, e_us]; its values come from model.closed_state.
  void append_closed(Time b_us, Time e_us);

  std::size_t segment_count() const { return segs_.size(); }
  Time step_us() const { return h_us_; }
  Time start_us() const;
  Time end_us() const;
  Time segment_begin(std::size_t seg) const { return segs_[seg].b_us; }
  Time segment_end(std::size_t seg) const { return segs_[seg].e_us; }
  bool segment_closed(std::size_t seg) const { return segs_[seg].closed; }
  std::int64_t node_count(std::size_t seg) const { return segs_[seg].n_nodes; }  // 0 for a closed segment

  // Segment j with b_j <= t < e_j; at t = end_us() the last segment (5.1a.2, 5.1a.7). start_us() <= t <= end_us().
  std::size_t segment_at(Time t_us) const;

  // Query without a lifetime clamp (5.1a.7): start_us() <= t_us <= end_us(). At a shared boundary
  // use the next segment. At the end of a shortened final RK4 step use hermite5 at xi = 1.
  Kin query(const ISegmentModel& model, Time t_us) const;

  // Node i of RK4 segment seg (recomputed from a checkpoint if it was discarded).
  GridNode node(const ISegmentModel& model, std::size_t seg, std::int64_t i) const;

  std::size_t block_computations() const { return block_computations_; }  // statistics for tests

 private:
  struct Segment {
    Time b_us;
    Time e_us;
    std::int64_t n_nodes;  // nodes of an RK4 segment, 0 for a closed segment
    std::size_t cp_first;  // index of the segment's first checkpoint in cps_
    bool closed;
  };
  struct Block {
    bool used = false;
    std::size_t seg = 0;
    std::int64_t first = 0;   // index of the block's first node (a multiple of kCheckpointStride)
    std::uint64_t stamp = 0;  // last use, for least-recently-used replacement
    std::vector<GridNode> nodes;
  };

  Time node_time(const Segment& s, std::int64_t i) const;
  const Block& block(const ISegmentModel& model, std::size_t seg, std::int64_t m) const;

  Time h_us_;
  std::vector<Segment> segs_;
  std::vector<State6> cps_;  // checkpoints: state y at nodes 0, 4096, 8192, ... of each RK4 segment
  mutable std::vector<Block> cache_;
  mutable std::uint64_t clock_ = 0;
  mutable std::size_t block_computations_ = 0;
};

}  // namespace sim::world::target
