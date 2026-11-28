// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/event_queue.hpp (sim_core). INF-EVENTQ-v1 queue part: queue events of CH03 3.2.2 with their class, rank and
// kind code (CH02 2.3.2a), the queue key EQ-03-008 and its order EQ-03-009, and the priority queue.
// The kernel (engine.hpp) adds the processing loop. Header-only.
#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

namespace sim::core {

// SPEC-GAP: CH02 2.4.1 prints QueueKey and QueueItem inside the src/core/engine.hpp block, while CH03 3.3 names
// src/core/event_queue.hpp as an implementation file of INF-EVENTQ-v1. They are declared here and engine.hpp includes
// this header, so code that includes "core/engine.hpp" sees them as 2.4.1 shows.

struct QueueKey {                // CH03 EQ-03-008: (t, class, 2^48 rank + target, seq)
  Time t_us;
  std::uint8_t cls;
  std::uint64_t rank_target;
  std::uint64_t seq;             // assigned by Engine::enqueue
  // EQ-03-009: lexicographic order of the four components in this order (padding is not compared).
  friend constexpr auto operator<=>(const QueueKey&, const QueueKey&) = default;
};

struct QueueItem {               // 64 bytes on x64 MSVC (CH02 2.11.5, EQ-02-007)
  QueueKey key;                  // seq is assigned by Engine::enqueue
  std::uint16_t kind;            // kind code of the table in CH02 2.3.2a; never written to results or records
  std::uint32_t version;         // lazy cancellation (CH03 3.3.1)
  std::uint64_t a, b, c;         // payload words; meaning per kind (CH02 2.3.2a), decoded by the handler
};
static_assert(sizeof(QueueKey) == 32);
static_assert(sizeof(QueueItem) == 64, "CH02 2.11.5 and the N_Q memory figure of CH03 3.3 assume 64-byte items");

// Queue event kinds: the "code" column of CH03 3.2.2 = the kind codes of CH02 2.3.2a.
enum class EventKind : std::uint16_t {
  TRUTH_SPAWN = 1, TRUTH_END = 3, LOOK_END = 4, EVAL_TICK = 5,
  HOOK_LOOK_COMPLETE = 6, HOOK_TRACK_DELETED = 7, HOOK_TRACK_CONFIRMED = 8, HOOK_JOB_DISCARDED = 9,
  CUE = 10, TRACK_INIT = 11, TRACK_CONFIRM = 12,
  RESERVED_BLOCK_END = 13, OVERHEAD_END = 14, RESERVED_BLOCK_START = 15, FRAME_BOUNDARY = 16, TM_TICK = 17,
  PLUGIN_TIMER = 18, JOB_RELEASE = 19, JOB_EXPIRE = 20, DWELL_START = 21, SCENARIO_END = 22,
  ADMISSION_TIMEOUT = 23,   // host: a deferred admission reached policy.admission_defer_max_us; made only after
                            // PolicyContext::defer_admission, so a run that never defers holds no such item
};

struct EventKindInfo {
  std::string_view name;  // name of CH03 3.2.2 (the events.csv token where CH12 12.3.2 writes one)
  std::uint8_t cls;       // processing class c (1..9)
  std::uint8_t rank;      // rank rho inside the class
};

inline constexpr std::uint16_t kMaxKindCode = 23;

// Index = kind code; entries 0 and 2 are unused (no kind has the code).
inline constexpr std::array<EventKindInfo, kMaxKindCode + 1> kEventKinds = {{
    {"", 0, 0},
    {"TRUTH_SPAWN", 1, 0},
    {"", 0, 0},
    {"TRUTH_END", 1, 2},
    {"LOOK_END", 2, 0},
    {"EVAL_TICK", 3, 0},
    {"HOOK_LOOK_COMPLETE", 4, 0},
    {"HOOK_TRACK_DELETED", 4, 1},
    {"HOOK_TRACK_CONFIRMED", 4, 2},
    {"HOOK_JOB_DISCARDED", 4, 3},
    {"CUE", 5, 0},
    {"TRACK_INIT", 5, 1},
    {"TRACK_CONFIRM", 5, 2},
    {"RESERVED_BLOCK_END", 6, 0},
    {"OVERHEAD_END", 6, 1},
    {"RESERVED_BLOCK_START", 6, 2},
    {"FRAME_BOUNDARY", 6, 3},
    {"TM_TICK", 6, 4},
    {"PLUGIN_TIMER", 6, 5},
    {"JOB_RELEASE", 7, 0},
    {"JOB_EXPIRE", 7, 1},
    {"DWELL_START", 8, 0},
    {"SCENARIO_END", 9, 0},
    {"ADMISSION_TIMEOUT", 7, 2},   // after the timers (class 6) and the job items of its microsecond, before the dispatch
}};

inline constexpr std::uint64_t kTargetLimit = std::uint64_t{1} << 48;  // target ID < 2^48 (CH03 3.3.1)
inline constexpr std::uint8_t kClassScenarioEnd = 9;                    // the only class-9 kind is SCENARIO_END

constexpr bool is_known_kind(std::uint16_t code) noexcept {
  return code <= kMaxKindCode && kEventKinds[code].cls != 0;
}

constexpr const EventKindInfo& kind_info(EventKind k) noexcept { return kEventKinds[static_cast<std::uint16_t>(k)]; }

// Name of a kind code; "" for an unknown code.
constexpr std::string_view kind_name(std::uint16_t code) noexcept {
  return is_known_kind(code) ? kEventKinds[code].name : std::string_view();
}

// Classes that the control software can see (CH03 3.3.3 'ctrl'): 2, 4, 5, 6, 7.
constexpr bool wakes_control_class(std::uint8_t cls) noexcept {
  return cls == 2 || cls == 4 || cls == 5 || cls == 6 || cls == 7;
}

// Third key component 2^48 rank + target (EQ-03-008). The caller keeps target < 2^48; Engine::enqueue rejects a key
// whose rank bits do not match the kind, which also catches a target of 2^48 or more.
constexpr std::uint64_t rank_target(std::uint8_t rank, std::uint64_t target) noexcept {
  return (std::uint64_t{rank} << 48) + target;
}
constexpr std::uint8_t rank_of(const QueueKey& k) noexcept { return static_cast<std::uint8_t>(k.rank_target >> 48); }
constexpr std::uint64_t target_of(const QueueKey& k) noexcept { return k.rank_target & (kTargetLimit - 1); }

// A queue item of kind `kind` at time t for target ID `target` (the iota column of CH03 3.2.2); seq is left 0 for
// Engine::enqueue. Payload words and the version follow CH02 2.3.2a.
constexpr QueueItem make_item(EventKind kind, Time t_us, std::uint64_t target, std::uint32_t version = 0,
                              std::uint64_t a = 0, std::uint64_t b = 0, std::uint64_t c = 0) noexcept {
  const EventKindInfo& info = kind_info(kind);
  return QueueItem{QueueKey{t_us, info.cls, rank_target(info.rank, target), 0}, static_cast<std::uint16_t>(kind),
                   version, a, b, c};
}

// True when the key of `item` is the one its kind gives: known kind, class and rank of CH03 3.2.2, target < 2^48.
constexpr bool key_matches_kind(const QueueItem& item) noexcept {
  if (!is_known_kind(item.kind)) return false;
  const EventKindInfo& info = kEventKinds[item.kind];
  return item.key.cls == info.cls && rank_of(item.key) == info.rank;
}

// Priority queue of CH03 3.3.1: pop_min() always returns the item with the smallest key. The key is a total order
// (seq is unique), so the order does not depend on the heap layout [D]. Cancelled items are not removed (lazy
// cancellation); they count toward size().
class EventQueue {
 public:
  void push(const QueueItem& item) {
    heap_.push_back(item);
    std::push_heap(heap_.begin(), heap_.end(), Later{});
  }
  // Precondition: !empty().
  const QueueItem& top() const noexcept { return heap_.front(); }
  QueueItem pop_min() {
    std::pop_heap(heap_.begin(), heap_.end(), Later{});
    const QueueItem item = heap_.back();
    heap_.pop_back();
    return item;
  }
  std::size_t size() const noexcept { return heap_.size(); }
  bool empty() const noexcept { return heap_.empty(); }
  void reserve(std::size_t n) { heap_.reserve(n); }

 private:
  struct Later {  // max-heap comparator that puts the smallest key on top
    bool operator()(const QueueItem& x, const QueueItem& y) const noexcept { return y.key < x.key; }
  };
  std::vector<QueueItem> heap_;
};

}  // namespace sim::core
