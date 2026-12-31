// SPDX-License-Identifier: MIT
#include "gui/editor/validate_loop.hpp"

#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "core/failure.hpp"
#include "core/hash/sha256.hpp"

namespace sim::gui::editor {

namespace fs = std::filesystem;

ValidationLoop::ValidationLoop(Worker worker, InputFn make_input, Options opt)
    : worker_(std::move(worker)), make_input_(std::move(make_input)), opt_(opt) {
  if (opt_.threaded) thread_ = std::thread([this] { worker_main(); });
}

ValidationLoop::~ValidationLoop() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    stop_ = true;
    if (cancel_) cancel_->store(true, std::memory_order_release);
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void ValidationLoop::request() {
  if (cancel_) cancel_->store(true, std::memory_order_release);  // Algorithm 13.3: cancel the running validation
  running_ = 0;
  pending_ = true;
  mark_ = true;
}

void ValidationLoop::cancel_all() {
  if (cancel_) cancel_->store(true, std::memory_order_release);
  running_ = 0;
  pending_ = false;
  mark_ = false;
  std::lock_guard<std::mutex> lock(mu_);
  next_.reset();
  done_.reset();
}

std::shared_ptr<ValidationResult> ValidationLoop::run_worker(ValidationInput in, const std::atomic<bool>& cancel) {
  ValidationInput checked;  // tells the panels which document the check was for if the worker fails
  checked.job = in.job;
  checked.revision = in.revision;
  checked.path = in.path;
  auto result = std::make_shared<ValidationResult>();
  try {
    *result = worker_(std::move(in), cancel);
  } catch (...) {
    const auto stop = core::stop_of_current_exception(-1);
    result->input = std::move(checked);
    cfg::Message m;
    m.severity = "E-CFG";
    m.rule = stop.rule;
    m.source.where = "<validation>";
    m.text = core::stop_finding_text("The input check stopped:", stop);
    result->messages.push_back(std::move(m));
  }
  return result;
}

void ValidationLoop::start(ValidationInput in) {
  in.job = ++started_;
  running_ = in.job;
  cancel_ = std::make_shared<std::atomic<bool>>(false);
  if (!opt_.threaded) {
    auto r = run_worker(std::move(in), *cancel_);
    std::lock_guard<std::mutex> lock(mu_);
    done_ = std::move(r);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(mu_);
    next_.emplace(std::move(in), cancel_);
  }
  cv_.notify_all();
}

void ValidationLoop::worker_main() {
  std::unique_lock<std::mutex> lock(mu_);
  while (true) {
    cv_.wait(lock, [this] { return stop_ || next_.has_value(); });
    if (stop_) return;
    auto job = std::move(*next_);
    next_.reset();
    lock.unlock();
    auto r = run_worker(std::move(job.first), *job.second);
    lock.lock();
    done_ = std::move(r);
  }
}

std::shared_ptr<const ValidationResult> ValidationLoop::poll(std::int64_t wall_us) {
  if (mark_) {
    since_us_ = wall_us;
    mark_ = false;
  }
  if (pending_ && wall_us - since_us_ >= opt_.debounce_us) {
    pending_ = false;
    start(make_input_());
  }
  std::shared_ptr<const ValidationResult> r;
  {
    std::lock_guard<std::mutex> lock(mu_);
    r = std::exchange(done_, nullptr);
  }
  if (r == nullptr || running_ == 0 || r->input.job != running_ || r->cancelled) return nullptr;
  running_ = 0;
  return r;
}

std::optional<std::string> file_sha256(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) return std::nullopt;
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (in.bad()) return std::nullopt;
  return hash::to_hex(hash::sha256(bytes));
}

void FileWatch::watch(std::vector<InputFileState> files) {
  std::vector<Entry> next;
  for (InputFileState& f : files) {
    Entry e{std::move(f.path), f.sha256, f.sha256, std::nullopt};
    for (const Entry& old : entries_) {
      if (old.path != e.path || old.expected != e.expected) continue;
      e.observed = old.observed;
      e.seen = old.seen;
      break;
    }
    next.push_back(std::move(e));
  }
  entries_ = std::move(next);
}

void FileWatch::expect(const fs::path& file, std::optional<std::string> sha256) {
  for (Entry& e : entries_) {
    if (e.path == file) {
      e.expected = e.observed = std::move(sha256);
      e.seen.reset();
      return;
    }
  }
  entries_.push_back({file, sha256, sha256, std::nullopt});
}

fs::path FileWatch::changed_file() const {
  for (const auto& entry : entries_) if (entry.expected != entry.observed) return entry.path;
  return {};
}

bool FileWatch::check(std::int64_t wall_us, std::int64_t interval_us) {
  if (last_check_us_ != INT64_MIN && wall_us - last_check_us_ < interval_us) return false;
  last_check_us_ = wall_us;
  bool changed = false;
  for (Entry& e : entries_) {
    std::error_code ec;
    Stat s;
    s.exists = fs::is_regular_file(e.path, ec);
    if (s.exists) {
      s.size = fs::file_size(e.path, ec);
      s.mtime = static_cast<std::int64_t>(fs::last_write_time(e.path, ec).time_since_epoch().count());
    }
    if (e.seen && *e.seen == s) continue;
    e.seen = s;
    std::optional<std::string> now = s.exists ? file_sha256(e.path) : std::nullopt;
    if (now != e.observed) {
      changed = true;
      e.observed = std::move(now);
    }
  }
  return changed;
}

}  // namespace sim::gui::editor
