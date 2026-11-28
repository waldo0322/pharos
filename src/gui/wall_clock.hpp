// SPDX-License-Identifier: MIT
// Wall clock of CH13 13.1.3 and 13.3b.1. The render thread and the engine thread share one instance.
// Times are integer microseconds of a monotonic clock, program (clock) start = 0, never decreasing.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

#include "app/run_observer.hpp"

namespace sim::gui {

// The wall clock of 13.1.3 is declared once, in sim_app (src/app/run_observer.hpp): now_us, the pacing wait (a
// scripted clock may jump to w_us, 13.3b.9), the real timed wait of PAUSED and in-step waits, on_instant_processed.
using IWallClock = app::IWallClock;

// Product clock STEADY: std::chrono::steady_clock in microseconds.
class SteadyWallClock final : public IWallClock {
 public:
  SteadyWallClock() : origin_(std::chrono::steady_clock::now()) {}

  std::int64_t now_us() const override {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - origin_).count();
  }
  void wait_pacing_until_us(std::condition_variable& cv, std::unique_lock<std::mutex>& lock,
                            std::int64_t w_us) override {
    cv.wait_until(lock, origin_ + std::chrono::microseconds(w_us));
  }
  void wait_real_for_us(std::condition_variable& cv, std::unique_lock<std::mutex>& lock,
                        std::int64_t d_us) override {
    cv.wait_for(lock, std::chrono::microseconds(d_us));
  }

 private:
  std::chrono::steady_clock::time_point origin_;
};

}  // namespace sim::gui
