// SPDX-License-Identifier: MIT
// Render -> engine command channel: CH13 13.3b.1, CH02 2.6.4. A lock-free single-producer single-consumer ring of
// capacity 256 plus the condition variable that wakes a waiting engine thread. The engine drains the ring at step
// boundaries and never waits on it; when it is full the render thread waits.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>

#include "gui/wall_clock.hpp"

namespace sim::gui {

enum class CommandKind : std::uint8_t { PAUSE, RESUME, STEP_LOOK, STEP_EVENT, SET_SPEED, STOP };
enum class StepFilter : std::uint8_t { ANY, TRACK, TRACK_ID };  // STEP_LOOK filter (13.3b.1)

struct Command {
  CommandKind kind = CommandKind::STOP;
  std::int64_t arg = 0;                 // SET_SPEED: S_pm (permille, 0 = maximum); STEP_LOOK with TRACK_ID: TrackId
  StepFilter filter = StepFilter::ANY;  // STEP_LOOK only
};

template <class T, std::size_t N>
class SpscQueue {
  static_assert(N >= 2 && (N & (N - 1)) == 0, "capacity must be a power of two");

 public:
  static constexpr std::size_t capacity = N;

  bool try_push(const T& v) noexcept {  // producer only
    const std::size_t tail = tail_.load(std::memory_order_relaxed);
    if (tail - head_.load(std::memory_order_acquire) == N) return false;
    buf_[tail & (N - 1)] = v;
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }
  void push_wait(const T& v) {  // producer only; waits while the queue is full (13.3b.1)
    while (!try_push(v)) std::this_thread::yield();
  }
  bool try_pop(T* out) noexcept {  // consumer only
    const std::size_t head = head_.load(std::memory_order_relaxed);
    if (tail_.load(std::memory_order_acquire) == head) return false;
    *out = buf_[head & (N - 1)];
    head_.store(head + 1, std::memory_order_release);
    return true;
  }
  bool empty() const noexcept {
    return tail_.load(std::memory_order_acquire) == head_.load(std::memory_order_acquire);
  }

 private:
  std::atomic<std::size_t> head_{0};  // next slot to pop (consumer)
  std::atomic<std::size_t> tail_{0};  // next slot to push (producer)
  std::array<T, N> buf_{};
};

using CommandQueue = SpscQueue<Command, 256>;

// The queue with its wake-up. The render thread pushes, then takes and releases the mutex and notifies; the engine
// takes the mutex only when it is about to wait and checks the queue again under it, so no wake-up is lost and the
// engine never waits for the render thread outside the two waits of 13.3b.1.
class CommandChannel {
 public:
  void send(const Command& c) {  // render thread
    queue_.push_wait(c);
    { std::lock_guard<std::mutex> lk(m_); }
    cv_.notify_one();
  }
  bool try_pop(Command* c) noexcept { return queue_.try_pop(c); }  // engine thread
  bool empty() const noexcept { return queue_.empty(); }

  // Engine thread: the PAUSED / in-step wait (IWallClock::wait_real_for_us). Returns at once if a command is queued.
  void wait_real(IWallClock& clock, std::int64_t d_us) {
    std::unique_lock<std::mutex> lk(m_);
    if (!queue_.empty()) return;
    clock.wait_real_for_us(cv_, lk, d_us);
    real_waits_.fetch_add(1, std::memory_order_relaxed);
  }
  // Engine thread: the pacing wait up to w_ok (IWallClock::wait_pacing_until_us).
  void wait_pacing(IWallClock& clock, std::int64_t w_us) {
    std::unique_lock<std::mutex> lk(m_);
    if (!queue_.empty()) return;
    clock.wait_pacing_until_us(cv_, lk, w_us);
    pacing_waits_.fetch_add(1, std::memory_order_relaxed);
  }
  // Wait counts (REQ-GUI-005 counts condition-variable waits on the engine thread).
  std::uint64_t real_waits() const noexcept { return real_waits_.load(std::memory_order_relaxed); }
  std::uint64_t pacing_waits() const noexcept { return pacing_waits_.load(std::memory_order_relaxed); }

 private:
  CommandQueue queue_;
  std::mutex m_;
  std::condition_variable cv_;
  std::atomic<std::uint64_t> real_waits_{0};
  std::atomic<std::uint64_t> pacing_waits_{0};
};

}  // namespace sim::gui
