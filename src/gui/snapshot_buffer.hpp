// SPDX-License-Identifier: MIT
// Snapshot triple buffer: CH13 Algorithm 13.6, CH02 EQ-02-004 and Algorithm 2.5b.
//
// One shared byte Ms holds the middle slot index (bits 0-1) and FRESH (bit 2). The writer
// (engine thread) owns the back slot b, the reader (render thread) owns the front slot f.
// Initial state b = 0, Ms = 1 (middle 1, FRESH clear), f = 2. Both sides are wait-free.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace sim::gui {

// Index protocol of the triple buffer, split into the atomic steps of TV-GUI-006 so that the
// interleaving test drives exactly the code the buffer uses.
class TripleIndex {
 public:
  static constexpr std::uint8_t kFresh = 4u;
  static constexpr std::uint8_t kSlotMask = 3u;

  // Writer side (engine thread only).
  std::uint8_t back() const noexcept { return w_; }
  void publish() noexcept {
    const std::uint8_t old =
        state_.exchange(static_cast<std::uint8_t>(w_ | kFresh), std::memory_order_acq_rel);
    w_ = static_cast<std::uint8_t>(old & kSlotMask);
  }
  // FRESH still set: the reader has not taken the last publication. Algorithm 13.5 skips a
  // PERIODIC publish in that case.
  // PILOT-GAP: Algorithm 2.5b has no writer-side query of FRESH although Algorithm 13.5 needs one;
  // this accessor is the smallest addition (a load, no effect on the protocol).
  bool unread() const noexcept { return (state_.load(std::memory_order_acquire) & kFresh) != 0u; }

  // Reader side (render thread only). acquire() = poll() then, if it returned true, take().
  bool poll() const noexcept { return (state_.load(std::memory_order_acquire) & kFresh) != 0u; }
  void take() noexcept {
    const std::uint8_t old = state_.exchange(f_, std::memory_order_acq_rel);  // clears FRESH
    f_ = static_cast<std::uint8_t>(old & kSlotMask);
  }
  bool acquire() noexcept {
    if (!poll()) return false;
    take();
    return true;
  }
  std::uint8_t front() const noexcept { return f_; }

  // Shared word, for tests and diagnostics only.
  std::uint8_t word() const noexcept { return state_.load(std::memory_order_acquire); }

 private:
  // w_ and f_ are distinct memory locations, each written by one thread only.
  std::atomic<std::uint8_t> state_{1u};
  std::uint8_t w_ = 0u;
  std::uint8_t f_ = 2u;
};

// Algorithm 2.5b with the CH13 Algorithm 13.6 protocol. Snapshot slots are value members; a
// snapshot type with large or growing parts keeps them in its own heap storage (13.3b.5).
template <class Snapshot>
class TripleBuffer {
 public:
  Snapshot& back() noexcept { return buf_[idx_.back()]; }  // engine thread only
  void publish() noexcept { idx_.publish(); }              // engine thread only; never waits
  bool unread() const noexcept { return idx_.unread(); }   // engine thread: FRESH still set

  const Snapshot* acquire_latest(bool* fresh) noexcept {   // render thread only; never waits
    *fresh = idx_.acquire();
    return &buf_[idx_.front()];
  }
  const Snapshot& front() const noexcept { return buf_[idx_.front()]; }  // render thread only

  const TripleIndex& index() const noexcept { return idx_; }

 private:
  std::array<Snapshot, 3> buf_{};
  TripleIndex idx_;
};

}  // namespace sim::gui
