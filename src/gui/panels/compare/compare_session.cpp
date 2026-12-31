// SPDX-License-Identifier: MIT
#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/tables/track_table.hpp"

#include <algorithm>
#include <utility>

namespace sim::gui::compare {

CompareSession::CompareSession(std::vector<std::string> k0, replay::RunStaticBuilder run_static)
    : k0_(std::move(k0)), run_static_(std::move(run_static)) {}

CompareSession::~CompareSession() { close(); }

bool CompareSession::open(const std::filesystem::path& a, const std::filesystem::path& b,
                          const serial::JsonSchema& manifest_schema) {
  refusals_.clear();
  std::array<CompareFolder, 2> f;
  const std::array<const std::filesystem::path*, 2> dirs{&a, &b};
  for (std::size_t i = 0; i < 2; ++i) {  // check 1, both folders, so that both reasons show
    const replay::OpenError e = check_compare_folder(*dirs[i], manifest_schema, f[i]);
    if (!e.ok()) refusals_.push_back(Refusal{RefusalKind::FOLDER, i == 0 ? Side::A : Side::B, e, {}, {}});
  }
  if (!refusals_.empty()) return false;
  refusals_ = pair_refusals(f[0].folder.done_status, f[0].folder.manifest, f[1].folder.done_status, f[1].folder.manifest);
  if (!refusals_.empty()) return false;

  auto report = std::make_unique<CompareReport>(make_report(f[0], f[1], k0_));
  close();
  report_ = std::move(report);
  ++generation_;
  if (!report_->time_axis) return true;
  indexing_ = true;
  for (std::size_t i = 0; i < 2; ++i) {
    auto w = std::make_unique<Worker>();
    w->bytes_total = f[i].folder.csv_bytes();
    Worker* p = w.get();
    p->thread = std::thread([p, rf = std::move(f[i].folder), rs = run_static_]() mutable {
      try {
        p->ok = p->index->build(std::move(rf), &p->cancel, &p->bytes_done, rs);
      } catch (...) {
        p->ok = false;
      }
      p->finished.store(true, std::memory_order_release);
    });
    sides_[i].worker = std::move(w);
  }
  return true;
}

void CompareSession::close() {
  for (SideView& s : sides_) {
    if (s.worker) {
      s.worker->cancel.store(true, std::memory_order_relaxed);
      if (s.worker->thread.joinable()) s.worker->thread.join();
    }
    s = SideView{};
  }
  refusals_.clear();
  report_.reset();
  card_request_.reset();
  showing_playback = false;
  indexing_ = false;
  axis_ready_ = false;
  axis_failed_ = false;
  axis_error_.clear();
  axis_error_side_ = Side::A;
  clock_.reset(0);
}

const GuiParams* CompareSession::run_gui() const noexcept {
  const replay::ReplayIndex* a = index(Side::A);
  return a != nullptr ? &a->run_static().gui : nullptr;
}

AxisPhase CompareSession::axis_phase() const noexcept {
  if (!report_ || !report_->time_axis) return AxisPhase::UNAVAILABLE;
  if (axis_failed_) return AxisPhase::FAILED;
  return axis_ready_ ? AxisPhase::READY : AxisPhase::INDEXING;
}

double CompareSession::axis_progress() const noexcept {
  if (axis_ready_) return 1.0;
  std::uint64_t done = 0, total = 0;
  for (const SideView& s : sides_) {
    if (s.worker) {
      done += s.worker->bytes_done.load(std::memory_order_relaxed);
      total += s.worker->bytes_total;
    } else if (s.index) {
      done += s.indexed_bytes;
      total += s.indexed_bytes;
    }
  }
  return total == 0 ? 0.0 : static_cast<double>(done) / static_cast<double>(total);
}

const replay::ReplayIndex* CompareSession::index(Side s) const noexcept {
  return axis_ready_ ? sides_[side_index(s)].index.get() : nullptr;
}

void CompareSession::collect(bool block) {
  if (!indexing_) return;
  for (std::size_t i = 0; i < 2; ++i) {
    SideView& s = sides_[i];
    if (!s.worker || !(block || s.worker->finished.load(std::memory_order_acquire))) continue;
    s.worker->thread.join();
    if (s.worker->ok) {
      s.indexed_bytes = s.worker->bytes_total;
      s.index = std::move(s.worker->index);
    } else if (!axis_failed_) {
      axis_failed_ = true;
      axis_error_ = s.worker->index->error();
      if (axis_error_.empty()) axis_error_ = "The recording could not be read for comparison.";
      axis_error_side_ = i == 0 ? Side::A : Side::B;
    }
    s.worker.reset();
  }
  if (sides_[0].worker || sides_[1].worker) return;
  indexing_ = false;
  if (axis_failed_) return;
  axis_ready_ = true;
  clock_.reset(std::max(sides_[0].index->t_end(), sides_[1].index->t_end()));
}

bool CompareSession::wait_ready() {
  collect(true);
  return axis_ready_;
}

void CompareSession::fill_side(SideView& s, const ViewModel& shell, Time t, std::int64_t w) {
  ViewModel& vm = s.vm;
  vm = ViewModel{};
  vm.source = ViewSource::REPLAY;
  vm.state = shell.state;
  vm.wall_us = w;
  if (!shell.truth_shown) s.selection.targets.clear();
  vm.selection = &s.selection;
  vm.truth_shown = shell.truth_shown;
  vm.gui_epoch = generation_;
  vm.seek_epoch = shell.seek_epoch;
  vm.seek_us = shell.seek_us;
  if (!axis_ready_) return;  // no run content until both indexes are done
  const replay::ReplayIndex& ix = *s.index;
  const GuiParams& gui = ix.run_static().gui;
  vm.gui = &gui;
  if (!s.tables_valid || s.tables.t_us != t) {
    ix.tables_at(t, gui.ppi_wedge_count, gui.track_ended_fade_us, s.tables);
    s.tables_valid = true;
  }
  s.head = SnapshotHeader{};
  s.head.boundary = Boundary::INSTANT;
  s.head.t_us = t;
  s.head.t_next_us = t < ix.t_end() ? ix.next_record_time(t) : -1;
  s.head.run_state = clock_.playing() && t < ix.t_end() ? RunState::RUNNING : RunState::PAUSED;
  s.head.speed_pm = clock_.speed_pm();
  s.head.t_hold_us = t;
  s.head.wall_us = w;
  s.head.stop = ix.stop();
  s.head.run_static = &ix.run_static();
  vm.rs = &ix.run_static();
  vm.head = &s.head;
  vm.t_disp_us = t;
  vm.tracks = s.tables.tracks;
  vm.ended = s.tables.ended;
  vm.eval_tracks = s.tables.eval_tracks;
  vm.ended_eval = s.tables.ended_eval;
  vm.truth = s.tables.truth;
  vm.unstarted = s.tables.unstarted;
  vm.beam = &s.tables.beam;
  vm.counters = &s.tables.counters;
  vm.occ_open = {};
  vm.wedges = s.tables.wedges;
  vm.track_finals = ix.track_finals();
  vm.stores = &ix.stores();
}

void CompareSession::select(Side side, std::vector<TrackId> tracks, std::vector<std::int64_t> targets) {
  auto& row = sides_[side_index(side)];
  if (!row.vm.truth_shown) targets.clear();
  row.selection = {std::move(tracks), std::move(targets)};
  if (!report_ || !report_->verdict.crn || !axis_ready_ || !row.vm.truth_shown) return;
  auto& peer = sides_[side_index(side == Side::A ? Side::B : Side::A)];
  if (!peer.vm.truth_shown || !row.vm.stores || !peer.vm.stores) return;
  peer.selection = {};
  if (row.selection.tracks.empty()) return;
  tables::TrackTableModel from, to;
  from.refresh(row.vm, true);
  to.refresh(peer.vm, true);
  for (const auto id : row.selection.tracks) {
    const auto selected = std::find_if(from.rows().begin(), from.rows().end(), [id](const auto& r) { return r.id == id; });
    if (selected == from.rows().end() || !selected->target_id) continue;
    for (const auto& candidate : to.rows()) {
      if (!candidate.ended && candidate.target_id == selected->target_id &&
          std::find(peer.selection.tracks.begin(), peer.selection.tracks.end(), candidate.id) == peer.selection.tracks.end())
        peer.selection.tracks.push_back(candidate.id);
    }
  }
}

void CompareSession::restore_selection(Side side, const Selection& selection) {
  auto& row = sides_[side_index(side)];
  row.selection = selection;
  if (!row.vm.truth_shown) row.selection.targets.clear();
}

void CompareSession::frame(const ViewModel& shell, std::int64_t w) {
  collect(false);
  Time t = 0;
  if (axis_ready_) {
    const replay::ReplayIndex& a = *sides_[0].index;
    const replay::ReplayIndex& b = *sides_[1].index;
    t = clock_.frame(w, [&](Time now) {
      Time next = clock_.t_end();
      for (const replay::ReplayIndex* ix : {&a, &b}) {
        const Time n = ix->next_record_time(now);
        if (n > now) next = std::min(next, n);
      }
      return next;
    });
  }
  for (std::size_t i = 0; i < sides_.size(); ++i) {
    auto& s = sides_[i];
    fill_side(s, shell, s.index ? std::min(t, s.index->t_end()) : t, w);
    if (report_) s.vm.run_folder = report_->runs[i].folder_path;
  }
}

}  // namespace sim::gui::compare
