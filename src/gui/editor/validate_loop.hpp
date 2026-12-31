// SPDX-License-Identifier: MIT
// The timing part of CH13 Algorithm 13.3 VALIDATE_LOOP: every edit, seed or run-index change, preset-order change or
// FILES_CHANGED cancels the running validation (cooperative flag) and restarts the debounce window; after
// session.validate_debounce_us of wall-clock time without a new request the render thread builds the input from the
// current document and hands it to the worker thread; a finished result of the latest input is handed back once.
// The file watch of 13.3.4 is FileWatch below. The state of the algorithm (dirty, H_file, H_in) is the editor
// service's (editor_service.hpp).
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "gui/editor/validation.hpp"

namespace sim::gui::editor {

class ValidationLoop {
 public:
  using Worker = std::function<ValidationResult(ValidationInput, const std::atomic<bool>& cancel)>;
  using InputFn = std::function<ValidationInput()>;  // render thread, when the debounce window has passed

  struct Options {
    std::int64_t debounce_us = 300000;  // session.validate_debounce_us (CH13 13.6.2)
    bool threaded = true;               // false: the worker runs inside poll() (tests, scripts without a thread)
  };

  ValidationLoop(Worker worker, InputFn make_input, Options opt);
  ~ValidationLoop();
  ValidationLoop(const ValidationLoop&) = delete;
  ValidationLoop& operator=(const ValidationLoop&) = delete;

  void set_debounce(std::int64_t us) noexcept { opt_.debounce_us = us; }
  // Something the validation depends on changed: cancel the running validation and restart the window.
  void request();
  // Drops the pending request and cancels the running validation (CLOSE).
  void cancel_all();
  // Starts the validation when the window has passed; returns the result of the latest input once it is finished.
  std::shared_ptr<const ValidationResult> poll(std::int64_t wall_us);
  // A request is waiting or a validation runs (13.3a.2 row 7: validation waiting or running).
  bool busy() const noexcept { return pending_ || running_ != 0; }
  std::uint64_t jobs_started() const noexcept { return started_; }

 private:
  std::shared_ptr<ValidationResult> run_worker(ValidationInput in, const std::atomic<bool>& cancel);
  void start(ValidationInput in);
  void worker_main();

  Worker worker_;
  InputFn make_input_;
  Options opt_;
  bool pending_ = false;
  bool mark_ = false;              // the first poll after a request starts the window
  std::int64_t since_us_ = 0;
  std::uint64_t started_ = 0;      // job number of the latest started validation
  std::uint64_t running_ = 0;      // job number not yet collected; 0 when none
  std::shared_ptr<std::atomic<bool>> cancel_;  // flag of the latest started job

  // worker thread hand-over
  std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
  std::optional<std::pair<ValidationInput, std::shared_ptr<std::atomic<bool>>>> next_;
  std::shared_ptr<const ValidationResult> done_;
  std::thread thread_;
};

// The file watch of 13.3.4: the scenario file and every file the last validation read or looked for. A file whose
// bytes no longer have the expected SHA-256 (or that appeared or vanished) is a change, reported once. After the
// editor's own save the expected hash of the scenario file is H_file, so the save raises nothing.
class FileWatch {
 public:
  void watch(std::vector<InputFileState> files);
  void expect(const std::filesystem::path& file, std::optional<std::string> sha256);
  void clear() { entries_.clear(); }
  std::filesystem::path changed_file() const;
  // At most every interval_us of wall time: true when a watched file changed since its expected state.
  bool check(std::int64_t wall_us, std::int64_t interval_us);

 private:
  struct Stat {
    bool exists = false;
    std::uintmax_t size = 0;
    std::int64_t mtime = 0;
    bool operator==(const Stat&) const = default;
  };
  struct Entry {
    std::filesystem::path path;
    std::optional<std::string> expected;  // bytes accepted by the editor
    std::optional<std::string> observed;  // bytes at the last check, including an external edit
    std::optional<Stat> seen;
  };
  std::vector<Entry> entries_;
  std::int64_t last_check_us_ = INT64_MIN;
};

// SHA-256 of a file's bytes, or nullopt when it cannot be read.
std::optional<std::string> file_sha256(const std::filesystem::path& p);

}  // namespace sim::gui::editor
