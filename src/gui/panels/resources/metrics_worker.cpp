// SPDX-License-Identifier: MIT
#include "gui/panels/resources/metrics_worker.hpp"

#include <utility>

namespace sim::gui::resources {

namespace {

RtResult run_calculation(const RtRequest& req) noexcept {
  try {
    return compute(req);
  } catch (...) {   // allocation failure: the screen keeps its previous values
    RtResult r;
    r.run_key = req.run_key;
    r.t_cut = req.t_cut;
    r.final = req.final;
    r.failed = true;
    return r;
  }
}

}  // namespace

MetricsWorker::~MetricsWorker() {
  {
    const std::lock_guard<std::mutex> lock(m_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

bool MetricsWorker::idle() const {
  const std::lock_guard<std::mutex> lock(m_);
  return !job_ && !running_ && !done_;
}

bool MetricsWorker::submit(RtRequest req) {
  if (mode_ == Mode::INLINE) {
    const std::lock_guard<std::mutex> lock(m_);
    if (job_ || running_ || done_) return false;
    done_ = run_calculation(req);
    return true;
  }
  {
    const std::lock_guard<std::mutex> lock(m_);
    if (job_ || running_ || done_ || stop_) return false;
    job_ = std::move(req);
    if (!thread_.joinable()) thread_ = std::thread([this] { loop(); });
  }
  cv_.notify_all();
  return true;
}

std::optional<RtResult> MetricsWorker::take() {
  const std::lock_guard<std::mutex> lock(m_);
  std::optional<RtResult> r = std::move(done_);
  done_.reset();
  return r;
}

void MetricsWorker::wait() const {
  std::unique_lock<std::mutex> lock(m_);
  cv_.wait(lock, [this] { return !job_ && !running_; });
}

void MetricsWorker::loop() {
  std::unique_lock<std::mutex> lock(m_);
  for (;;) {
    cv_.wait(lock, [this] { return stop_ || job_.has_value(); });
    if (stop_) return;
    RtRequest req = std::move(*job_);
    job_.reset();
    running_ = true;
    lock.unlock();
    RtResult r = run_calculation(req);
    lock.lock();
    running_ = false;
    done_ = std::move(r);
    cv_.notify_all();
  }
}

}  // namespace sim::gui::resources
