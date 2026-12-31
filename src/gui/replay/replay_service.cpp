// SPDX-License-Identifier: MIT
#include "gui/replay/replay_service.hpp"

#include <algorithm>
#include <charconv>
#include <exception>
#include <utility>

#include "gui/model/display_text.hpp"
#include "gui/model/truth_filter.hpp"
#include "gui/replay/playback_time.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::replay {

namespace {

std::string_view recovery_key(OpenFailure reason) {
  switch (reason) {
    case OpenFailure::NOT_A_FOLDER:
    case OpenFailure::NO_DONE: return "replay.recovery.folder";
    case OpenFailure::REJECTED: return "replay.recovery.rejected";
    case OpenFailure::DONE_MANIFEST: return "replay.recovery.pair";
    case OpenFailure::LEVEL: return "replay.recovery.level";
    case OpenFailure::FILE_SET: return "replay.recovery.file_set";
    case OpenFailure::SCHEMA_MAJOR:
    case OpenFailure::MANIFEST_SCHEMA: return "replay.recovery.version";
    default: return "replay.recovery.file";
  }
}

}  // namespace

ReplayService::ReplayService(const Strings& strings, RunStaticBuilder run_static)
    : strings_(&strings), run_static_(std::move(run_static)) {
  schema_ = embedded_manifest_schema(&schema_error_);
}

ReplayService::~ReplayService() { close(); }

bool ReplayService::open_run(const std::string& folder) {
  failed_folder_ = folder;
  pair_refused_ = false;
  if (!schema_) {
    open_error_ = OpenError{OpenFailure::MANIFEST_SCHEMA, "manifest.json", schema_error_};
    return false;
  }
  RunFolder rf;
  open_error_ = check_run_folder(path_from_utf8(folder), *schema_, rf);
  if (!open_error_.ok()) return false;
  auto next = std::make_unique<Worker>();
  next->bytes_total = rf.csv_bytes();
  const auto source = path_to_utf8(rf.dir);
  Worker* w = next.get();
  w->thread = std::thread([w, rf = std::move(rf), rs = run_static_]() mutable {
    try {
      w->ok = w->index->build(std::move(rf), &w->cancel, &w->bytes_done, rs);
      if (!w->ok) {
        w->error = w->index->error();
        w->setting_refused = w->index->setting_refused();
      }
    } catch (const std::exception& e) {
      w->error = e.what();
    }
    w->finished.store(true, std::memory_order_release);
  });
  close();
  folder_ = source;
  worker_ = std::move(next);
  return true;
}

bool ReplayService::retry() {
  const auto source = failed_folder_;
  return !source.empty() && open_run(source);
}

bool ReplayService::open_pair(const std::string&, const std::string&) {
  open_error_ = OpenError{};
  pair_refused_ = true;
  return false;
}

std::string ReplayService::last_error() const {
  if (pair_refused_) return strings_->tr("replay.error.compare_not_built");
  if (open_error_.reason == OpenFailure::DONE_FORMAT)
    return failed_folder_ + "\n" + open_error_.detail + " " + strings_->tr("replay.controls.malformed_done");
  if (!open_error_.ok())
    return failed_folder_ + "\n" + strings_->fmt(message_key(open_error_.reason),
        {{"file", open_error_.file}, {"detail", open_error_.detail}}) + " " + strings_->tr(recovery_key(open_error_.reason));
  if (failed_) return folder_ + "\n" + index_failure();
  return {};
}

std::string ReplayService::index_failure() const {
  if (!failed_) return {};
  if (!open_error_.ok() && failed_folder_ == folder_) return last_error();
  auto detail = index_error_;
  if (detail.starts_with("The ")) detail.front() = 't';
  return strings_->fmt(setting_refused_ ? "replay.error.setting" : "replay.error.index", {{"detail", detail}});
}

void ReplayService::close() {
  if (worker_) {
    worker_->cancel.store(true, std::memory_order_relaxed);
    if (worker_->thread.joinable()) worker_->thread.join();
    worker_.reset();
  }
  index_.reset();
  ready_ = false;
  failed_ = false;
  pair_refused_ = false;
  index_error_.clear();
  setting_refused_ = false;
  clear_time_feedback();
  open_error_ = {};
  failed_folder_.clear();
  folder_.clear();
  event_cursor_.reset();
  analyst_ = false;
  tables_valid_ = false;
  tables_ = ReplayTables{};
  clock_.reset(0);
}

void ReplayService::take_result() {
  if (worker_->ok) {
    index_ = std::move(worker_->index);
    ready_ = true;
    clock_.reset(index_->t_end());
    if (worker_->initial_time) clock_.seek(*worker_->initial_time, 0);
  } else {
    failed_ = true;
    index_error_ = worker_->error;
    setting_refused_ = worker_->setting_refused;
    if (open_error_.ok()) failed_folder_ = folder_;
  }
  worker_.reset();
}

void ReplayService::collect() {
  if (!worker_ || !worker_->finished.load(std::memory_order_acquire)) return;
  worker_->thread.join();
  take_result();
}

bool ReplayService::wait_ready() {
  if (worker_) {
    if (worker_->thread.joinable()) worker_->thread.join();
    take_result();
  }
  return ready_;
}

ReplayProgress ReplayService::progress() const noexcept {
  ReplayProgress p;
  if (ready_) {
    p.phase = ReplayPhase::READY;
  } else if (failed_) {
    p.phase = ReplayPhase::FAILED;
  } else if (worker_) {
    p.phase = ReplayPhase::INDEXING;
    p.bytes_done = worker_->bytes_done.load(std::memory_order_relaxed);
    p.bytes_total = worker_->bytes_total;
  }
  return p;
}

void ReplayService::play(std::int64_t w) noexcept {
  clear_time_feedback();
  if (!ready_ || clock_.t_end() == 0) return;
  event_cursor_.reset();
  clock_.play(w);
}
void ReplayService::speed_up(std::int64_t w) noexcept { set_speed(speed_step_up(clock_.speed_pm()), w); }
void ReplayService::speed_down(std::int64_t w) noexcept { set_speed(speed_step_down(clock_.speed_pm()), w); }

void ReplayService::seek(Time t, std::int64_t w) noexcept {
  clear_time_feedback();
  if (worker_) worker_->initial_time = t;
  else if (ready_) {
    if (event_cursor_ && index_->event_row_time(*event_cursor_) != t) event_cursor_.reset();
    clock_.seek(t, w);
  }
}

std::optional<Time> playback_time_input(std::string_view value, Time end, const Strings& strings,
                                        std::string& feedback) {
  const auto invalid = [&]() -> std::optional<Time> {
    feedback = strings.fmt("replay.controls.invalid_time", {{"value", value}});
    return {};
  };
  const auto outside = [&]() -> std::optional<Time> {
    feedback = strings.fmt("replay.controls.bounds", {{"value", value}, {"end", plain_number(end / 1e6)}});
    return {};
  };
  const bool negative = value.starts_with('-');
  const auto magnitude = value.substr(negative ? 1 : 0);
  const auto dot = magnitude.find('.');
  const auto whole = magnitude.substr(0, dot);
  auto fraction = dot == magnitude.npos ? std::string_view{} : magnitude.substr(dot + 1);
  if ((whole.empty() && fraction.empty()) || whole.find_first_not_of("0123456789") != whole.npos)
    return invalid();
  Time seconds = 0;
  if (!whole.empty()) {
    const auto last_digit = whole.data() + whole.size();
    const auto parsed = std::from_chars(whole.data(), last_digit, seconds);
    if (parsed.ec == std::errc::result_out_of_range) return outside();
    if (parsed.ec != std::errc{} || parsed.ptr != last_digit) return invalid();
  }
  while (fraction.size() > 6 && fraction.back() == '0') fraction.remove_suffix(1);
  if (fraction.size() > 6) return invalid();
  Time micros = 0;
  Time place = 100000;
  for (char c : fraction) {
    if (c < '0' || c > '9') return invalid();
    micros += (c - '0') * place;
    place /= 10;
  }
  if (negative || seconds > end / 1000000 || (seconds == end / 1000000 && micros > end % 1000000))
    return outside();
  feedback.clear();
  return seconds * 1000000 + micros;
}

bool ReplayService::seek_seconds(std::string_view value, std::int64_t w) {
  if (!ready_) return false;
  const auto time = playback_time_input(value, clock_.t_end(), *strings_, time_feedback_);
  if (!time) return false;
  seek(*time, w);
  return true;
}

std::optional<ReplayBookmark> ReplayService::bookmark(std::int64_t w) const {
  if (!ready_) return {};
  return ReplayBookmark{folder_, index_->folder().manifest_hash, t_disp(w), clock_.speed_pm(), event_cursor_};
}

bool ReplayService::restore(const ReplayBookmark& place, std::int64_t w) {
  if (!ready_ || place.folder != folder_ || place.manifest_hash != index_->folder().manifest_hash ||
      place.time < 0 || place.time > clock_.t_end() ||
      std::find(kSpeedSteps.begin(), kSpeedSteps.end(), place.speed_pm) == kSpeedSteps.end()) return false;
  pause(w);
  seek(place.time, w);
  set_speed(place.speed_pm, w);
  event_cursor_.reset();
  if (place.event_row && index_->event_row_time(*place.event_row) == place.time && event_visible(*place.event_row))
    event_cursor_ = place.event_row;
  return true;
}

bool ReplayService::jump(std::optional<Time> t, std::int64_t w) {
  if (!t || *t < 0 || *t > clock_.t_end()) return false;
  pause(w);
  event_cursor_.reset();
  seek(*t, w);
  return true;
}

bool ReplayService::event_visible(std::size_t row) const {
  const auto& records = index_->stores();
  if (row >= records[Ring::EVENT].size()) return false;
  const auto* cells = records[Ring::EVENT].row(row);
  const auto& strings = records.strings;
  return analyst_ || operator_view_event(strings.text(cells[kEvEvent]), strings.text(cells[kEvSource]),
                                         strings.text(cells[kEvCode])).visible;
}

std::optional<std::size_t> ReplayService::adjacent_event(bool forward, std::int64_t w,
                                                         const ReplayIndex::EventFilter& filter) const {
  if (!ready_) return {};
  return index_->adjacent_event(t_disp(w), event_cursor_, forward, [&](std::size_t row) {
    return event_visible(row) && (!filter || filter(row));
  });
}
bool ReplayService::jump_next_event(std::int64_t w, const ReplayIndex::EventFilter& filter) {
  const auto row = adjacent_event(true, w, filter);
  return row && jump_event_row(*row, w);
}
bool ReplayService::jump_prev_event(std::int64_t w, const ReplayIndex::EventFilter& filter) {
  const auto row = adjacent_event(false, w, filter);
  return row && jump_event_row(*row, w);
}
bool ReplayService::jump_event_row(std::size_t row, std::int64_t w) {
  if (!ready_ || !event_visible(row) || !jump(index_->event_row_time(row), w)) return false;
  event_cursor_ = row;
  return true;
}
bool ReplayService::jump_track(TrackId id, std::int64_t w) {
  if (!ready_) return false;
  const auto t = index_->track_start(id);
  if (const auto row = index_->creation_event(id); row && index_->event_row_time(*row) == t)
    return jump_event_row(*row, w);
  return jump(t, w);
}
bool ReplayService::jump_target(std::int64_t id, std::int64_t w) {
  if (!ready_ || !analyst_) return false;
  const auto t = index_->target_spawn(id);
  if (const auto row = index_->appearance_event(id); row && index_->event_row_time(*row) == t)
    return jump_event_row(*row, w);
  return jump(t, w);
}

void ReplayService::fill(ViewModel& vm, std::int64_t wall_us) {
  collect();
  // Keep the host's display preferences. A caller may reuse the same view across a
  // close, an indexing frame, or a source change: none of its borrowed evidence survives.
  ViewModel clean;
  clean.state = vm.state;
  clean.selection = vm.selection;
  clean.truth_shown = vm.truth_shown;
  clean.gui = vm.gui;
  clean.gui_epoch = vm.gui_epoch;
  clean.seek_epoch = vm.seek_epoch;
  clean.seek_us = vm.seek_us;
  vm = clean;
  vm.source = ViewSource::REPLAY;
  vm.seq = 0;
  vm.wall_us = wall_us;
  vm.run_folder = folder_;
  vm.replay = this;  // the shell's replay controls (13.2.15)
  analyst_ = vm.truth_shown;
  if (!ready_) return;  // only the progress bar until the index is done (13.2.15)
  if (event_cursor_ && !event_visible(*event_cursor_)) event_cursor_.reset();
  const ReplayIndex& ix = *index_;
  const Time t = clock_.frame(wall_us, [&ix](Time now) { return ix.next_record_time(now); });
  const GuiParams& gui = vm.gui != nullptr ? *vm.gui : ix.run_static().gui;
  if (!tables_valid_ || tables_.t_us != t) {
    ix.tables_at(t, gui.ppi_wedge_count, gui.track_ended_fade_us, tables_);
    tables_valid_ = true;
  }
  head_ = SnapshotHeader{};
  head_.boundary = Boundary::INSTANT;
  head_.t_us = t;
  head_.t_next_us = t < ix.t_end() ? ix.next_record_time(t) : -1;
  head_.run_state = clock_.playing() ? RunState::RUNNING : RunState::PAUSED;
  head_.speed_pm = clock_.speed_pm();
  head_.t_hold_us = t;
  head_.wall_us = wall_us;
  head_.stop = ix.stop();
  head_.run_static = &ix.run_static();

  vm.rs = &ix.run_static();
  vm.head = &head_;
  vm.t_disp_us = t;
  vm.tracks = tables_.tracks;
  vm.ended = tables_.ended;
  vm.eval_tracks = tables_.eval_tracks;
  vm.ended_eval = tables_.ended_eval;
  vm.truth = tables_.truth;
  vm.unstarted = tables_.unstarted;
  vm.waiting_recorded = ix.waiting_recorded();
  vm.beam = &tables_.beam;
  vm.counters = &tables_.counters;
  vm.occ_open = {};
  vm.wedges = tables_.wedges;
  vm.track_finals = ix.track_finals();
  vm.stores = &ix.stores();
}

}  // namespace sim::gui::replay
