// SPDX-License-Identifier: MIT
// The metrics worker of CH13 13.1.1 and 13.2.9: one thread that runs the running RT-metric calculation (compute() of
// rt_feed.hpp, which calls rt_metrics of sim_eval) away from the render thread, so that a calculation whose length
// grows with the number of records never enters the frame work time (EQ-13-029, ADR-0136). One calculation is in
// flight at a time; the render thread hands over a new one only after it has taken the previous result. The worker
// shares no mutable object with the engine thread and reads only what the request owns or shares.
#pragma once

#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

#include "gui/panels/resources/rt_feed.hpp"

namespace sim::gui::resources {

class MetricsWorker {
 public:
  enum class Mode : std::uint8_t {
    THREAD,  // the product: a worker thread, started at the first submit
    INLINE   // tests: submit() computes at once on the calling thread
  };
  explicit MetricsWorker(Mode mode = Mode::THREAD) : mode_(mode) {}
  ~MetricsWorker();
  MetricsWorker(const MetricsWorker&) = delete;
  MetricsWorker& operator=(const MetricsWorker&) = delete;

  // True when no calculation is in flight and no result waits to be taken: a new request may be submitted.
  bool idle() const;
  // Hands over one calculation; false (and nothing done) when the worker is not idle.
  bool submit(RtRequest req);
  // The result of the finished calculation, once; nullopt while it runs or when there is none.
  std::optional<RtResult> take();
  // Blocks until the calculation in flight has finished (tests and shutdown).
  void wait() const;

 private:
  void loop();

  Mode mode_;
  mutable std::mutex m_;
  mutable std::condition_variable cv_;
  std::optional<RtRequest> job_;
  std::optional<RtResult> done_;
  bool running_ = false;
  bool stop_ = false;
  std::thread thread_;
};

}  // namespace sim::gui::resources
