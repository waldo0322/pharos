// SPDX-License-Identifier: MIT
#include <map>
#include "gui/replay/replay_index.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <system_error>

#include "app/occupancy.hpp"
#include "core/records/log_columns.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/replay/run_static_build.hpp"

namespace sim::gui::replay {

namespace cols = core::records::cols;
namespace fid = core::file_id;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr Time kTruthGridUs = 50'000;  // 20 Hz truth grid (CH12 12.6.3, CH11 MDL-EVL-SAMPLE-v1)

std::optional<std::int64_t> recorded_partner(std::string_view finding, std::int64_t subject) {
  // The recorded source is target[name]#id@time. Check the subject before reading the other ID.
  const auto subject_at = finding.find("]#");
  constexpr std::string_view marker = "with target id ";
  const auto partner_at = finding.rfind(marker);
  if (subject_at == finding.npos || partner_at == finding.npos || partner_at <= subject_at) return {};
  const char* end = finding.data() + finding.size();
  std::int64_t first = -1, second = -1;
  const auto primary = std::from_chars(finding.data() + subject_at + 2, end, first);
  const auto partner = std::from_chars(finding.data() + partner_at + marker.size(), end, second);
  if (primary.ec != std::errc{} || primary.ptr == end || *primary.ptr != '@' || first != subject ||
      partner.ec != std::errc{} || partner.ptr != end || second < 0 || second == first) return {};
  return second;
}

template <class C>
constexpr std::size_t ix(C c) noexcept {
  return static_cast<std::size_t>(c.no) - 1;
}

Time time_or_none(Cell c) noexcept { return cell_empty(c) ? kNoTimeUs : cell_as_int(c); }
double real_or_nan(Cell c) noexcept { return cell_empty(c) ? kNaN : cell_as_float(c); }
// The dwell length in f1 of an events.csv row; only rows written with looks.csv 1.0 leave it empty (index_events).
Time dwell_or(Cell f1, Time none) noexcept {
  return cell_empty(f1) ? none : static_cast<Time>(std::llround(cell_as_float(f1)));
}
JobKindCode kind_of_token(std::string_view token) noexcept {
  return token == "TRACK"     ? JobKindCode::TRACK
         : token == "INIT"    ? JobKindCode::INIT
         : token == "CONFIRM" ? JobKindCode::CONFIRM
                              : JobKindCode::SEARCH;
}

// Cells of the posterior columns x_e_m .. v_u_mps and cov_00 .. cov_55 of looks.csv (contiguous in the schema).
constexpr std::size_t kXFirst = ix(cols::looks::x_e_m);
constexpr std::size_t kCovFirst = ix(cols::looks::cov_00);
static_assert(ix(cols::looks::v_u_mps) == kXFirst + 5);
static_assert(ix(cols::looks::cov_55) == kCovFirst + 20);

}  // namespace

// ------------------------------------------------------------------------------------------------- buckets

void ReplayIndex::Buckets::build(const std::vector<Interval>& iv, Time t_end) {
  width_ = std::max<Time>(1000, (t_end + 1023) / 1024);
  const auto n = static_cast<std::size_t>(std::max<Time>(t_end, 0) / width_ + 2);
  b_.assign(n, {});
  for (std::size_t i = 0; i < iv.size(); ++i) {
    if (iv[i].b <= iv[i].a || iv[i].b <= 0) continue;
    const auto first = static_cast<std::size_t>(std::max<Time>(iv[i].a, 0) / width_);
    const auto last = static_cast<std::size_t>((iv[i].b - 1) / width_);
    for (std::size_t k = std::min(first, n - 1); k <= std::min(last, n - 1); ++k) {
      b_[k].push_back(static_cast<std::uint32_t>(i));
    }
  }
}

template <class F>
void ReplayIndex::Buckets::stab(Time t, const std::vector<Interval>& iv, F&& f) const {
  if (t < 0 || b_.empty()) return;
  const std::size_t k = std::min(static_cast<std::size_t>(t / width_), b_.size() - 1);
  for (const std::uint32_t i : b_[k]) {
    if (iv[i].a <= t && t < iv[i].b) f(iv[i].item);
  }
}

// ------------------------------------------------------------------------------------------------- build

bool ReplayIndex::fail(std::string what) {
  error_ = std::move(what);
  return false;
}

bool ReplayIndex::build(RunFolder folder, const std::atomic<bool>* cancel, std::atomic<std::uint64_t>* bytes_done,
                        const RunStaticBuilder& run_static) {
  folder_ = std::move(folder);
  const serial::TomlParseResult config = serial::parse_toml(folder_.config_toml);
  if (!config.ok()) return fail("The saved settings in config.resolved.toml could not be read.");
  const serial::TomlParseResult scenario = serial::parse_toml(folder_.scenario_toml);
  if (!scenario.ok()) return fail("The saved scenario in scenario.resolved.toml could not be read.");
  if (run_static) {  // 13.2.15: sim_app's build_run_static, the function of the live run's on_run_start
    std::string err;
    std::optional<RunStatic> rs = run_static(folder_, &err);
    if (!rs) {
      constexpr std::string_view settings = "config.resolved.toml: ";   // the refused setting and the reason follow
      if (err.starts_with(settings)) {
        setting_refused_ = true;
        err.erase(0, settings.size());
        if (!err.ends_with('.')) err += '.';
        return fail("The saved settings in config.resolved.toml do not pass the input checks of this version because " + err);
      }
      if (err.starts_with("scenario.resolved.toml "))
        return fail("The saved scenario in scenario.resolved.toml differs from the one that this version makes from "
                    "config.resolved.toml.");
      return fail("The saved settings and scenario in this run folder could not be loaded together.");
    }
    rs_ = std::move(*rs);
    std::map<std::int64_t, std::string> names;
    if (const auto* targets = scenario.root.find("target"); targets && targets->is_array()) {
      for (const auto& target : targets->as_array()) {
        const auto* id = target.find("id");
        const auto* name = target.find("name");
        if (id && id->is_int() && name && name->is_string()) names.emplace(id->as_int(), name->as_string());
      }
    }
    for (auto& target : rs_.targets) {
      const auto name = names.find(target.target_id);
      if (target.label.empty() && name != names.end()) target.label = name->second;
    }
  } else {
    rs_ = run_static_without_models(run_identity(folder_.manifest), config.root, scenario.root);
  }
  const auto* opportunistic = config.root.find_path("tracker.assoc.opportunistic");
  const auto* echoes = config.root.find_path("models.MDL-RAD-MULTITGT-v1");
  opportunistic_off_ = (opportunistic && opportunistic->is_string() && opportunistic->as_string() == "OFF") ||
                       (echoes && echoes->is_string() && echoes->as_string() == "OWN-ECHO");
  if (const serial::Value* run = folder_.manifest.find("run"); run != nullptr) {
    if (const serial::Value* s = run->find("stop"); s != nullptr && s->is_object()) {
      StopInfo st;
      if (const serial::Value* t = s->find("t_us"); t != nullptr && t->is_string()) {
        const std::string& txt = t->as_string();
        if (std::from_chars(txt.data(), txt.data() + txt.size(), st.t_us).ec != std::errc{}) st.t_us = -1;
      }
      if (const serial::Value* c = s->find("code"); c != nullptr && c->is_string()) st.code = c->as_string();
      if (const serial::Value* r = s->find("rule"); r != nullptr && r->is_string()) st.rule = r->as_string();
      if (const serial::Value* mg = s->find("message"); mg != nullptr && mg->is_string()) st.message = mg->as_string();
      stop_ = std::move(st);
    }
  }
  final_time_ = stop_ && stop_->t_us >= 0 ? stop_->t_us : rs_.t_end_us;
  if (!load_files(cancel, bytes_done)) return false;
  for (std::optional<std::string>& c : folder_.csv) {  // the cells are in the stores now; keep only which files exist
    if (c) std::string().swap(*c);
  }
  index_looks();
  index_tracks_targets();
  index_updates();
  index_summary();
  if (!index_events()) return false;
  ordered_events_.reserve(event_times_.size());
  for (std::size_t row = 0; row < event_times_.size(); ++row) {
    const auto t = event_times_[row];
    if (t >= 0 && t <= t_end()) ordered_events_.emplace_back(t, row);
  }
  std::sort(ordered_events_.begin(), ordered_events_.end());
  index_eval_events();
  index_dwells();
  index_running_at_end();
  index_occupancy();
  index_times();
  pending_b_.build(pending_iv_, rs_.t_end_us);
  running_b_.build(running_iv_, rs_.t_end_us);
  return true;
}

bool ReplayIndex::load_files(const std::atomic<bool>* cancel, std::atomic<std::uint64_t>* bytes_done) {
  stores_.reset(GuiParams{}, false);
  const std::int64_t trail = std::max<std::int64_t>(rs_.gui.truth_trail_every, 1);
  std::array<std::uint64_t, kRingCount> seq{};
  const auto append = [&](Ring r, const Cell* cells) { stores_[r].append(++seq[ring_index(r)], cells); };
  for (core::FileId id = 0; id < fid::kCount; ++id) {
    const std::optional<std::string>& content = folder_.csv[id];
    if (!content) continue;
    const core::records::FileSchema& s = *core::records::log_schema(id);
    RowFn row;
    switch (id) {
      case fid::kDwells:
        row = [&](std::span<const Cell> c) {
          if (cell_as_int(c[ix(cols::dwells::row)]) == 0) append(Ring::DWELL, c.data());
          if (cell_as_int(c[ix(cols::dwells::n_rows)]) >= 1) append(Ring::DWELL_TRUTH, c.data());
        };
        break;
      case fid::kDetections: row = [&](std::span<const Cell> c) { append(Ring::DET, c.data()); }; break;
      case fid::kLooks: row = [&](std::span<const Cell> c) { append(Ring::LOOK, c.data()); }; break;
      case fid::kEvents: row = [&](std::span<const Cell> c) { append(Ring::EVENT, c.data()); }; break;
      case fid::kEvalEvents: row = [&](std::span<const Cell> c) { append(Ring::EVAL, c.data()); }; break;
      case fid::kTruth:
        truth_ = CsvTable{&s, s.columns.size(), {}};
        row = [&](std::span<const Cell> c) {
          truth_.cells.insert(truth_.cells.end(), c.begin(), c.end());
          // The TRUTH ring keeps the grid samples whose index m is a multiple of GuiParams::truth_trail_every (13.1.4).
          const Time t = cell_as_int(c[ix(cols::truth::t_us)]);
          if ((t / kTruthGridUs) % trail == 0) append(Ring::TRUTH, c.data());
        };
        break;
      case fid::kTracks:
        tracks_tab_ = CsvTable{&s, s.columns.size(), {}};
        row = [&](std::span<const Cell> c) { tracks_tab_.cells.insert(tracks_tab_.cells.end(), c.begin(), c.end()); };
        break;
      case fid::kTargets:
        targets_tab_ = CsvTable{&s, s.columns.size(), {}};
        row = [&](std::span<const Cell> c) { targets_tab_.cells.insert(targets_tab_.cells.end(), c.begin(), c.end()); };
        break;
      case fid::kUpdates:   // only the track, the LOOK_END time and the posterior position are kept
        row = [&](std::span<const Cell> c) {
          update_rows_.emplace_back(static_cast<TrackId>(cell_as_int(c[ix(cols::updates::track_id)])),
                                    UpdatePosition{cell_as_int(c[ix(cols::updates::t_us)]),
                                                   {real_or_nan(c[ix(cols::updates::x_e_m)]),
                                                    real_or_nan(c[ix(cols::updates::x_e_m) + 1]),
                                                    real_or_nan(c[ix(cols::updates::x_e_m) + 2])}});
        };
        break;
      case fid::kSummary:
        summary_tab_ = CsvTable{&s, s.columns.size(), {}};
        row = [&](std::span<const Cell> c) { summary_tab_.cells.insert(summary_tab_.cells.end(), c.begin(), c.end()); };
        break;
      default:  // Validate the recorded columns even when no observation pane needs these rows.
        row = [](std::span<const Cell>) {};
        break;
    }
    // looks.csv 1.0 has no dwell_us column: every dwell of such a run is radar.dwell_time_us long.
    const AddedColumn dwell_us{"dwell_us", cell_int(rs_.t_d_us), folder_.looks_1_0};
    if (const std::optional<CsvError> e = parse_csv(*content, s, strings_, row, cancel, bytes_done,
                                                    id == fid::kLooks ? &dwell_us : nullptr)) {
      const auto where = e->line ? ", line " + grouped_integer(static_cast<std::int64_t>(e->line)) : std::string();
      return fail(std::string(s.file) + where + ": " + e->detail + ".");
    }
  }
  if (cancel != nullptr && cancel->load()) return fail("cancelled");
  strings_.export_to(stores_.strings);
  return true;
}

void ReplayIndex::index_running_at_end() {
  // 13.2.9, 13.2.15: a look running at the closing time (T_end, or t_last of a stopped run) never gets its looks.csv
  // row; its LOOK_START row (L3) gives the job, the task kind, k, the first dwell start and the dwell length. A look
  // that finished when the run stopped can lack the row too (CH12 12.5.1); its LOOK_END row gives the end.
  const StringTable& str = stores_.strings;
  const RecordStore& ev = stores_[Ring::EVENT];
  const Cell* look_end = nullptr;
  for (std::size_t i = 0; i < ev.size(); ++i) {
    const Cell* c = ev.row(i);
    const Time t = cell_as_int(c[ix(cols::events::t_us)]);
    const std::string_view event = str.text(c[ix(cols::events::event)]);
    const Cell job = c[ix(cols::events::job_id)];
    if (event == "LOOK_END" && running_at_end_ && job == running_at_end_->job) {
      running_at_end_->end = t;
      look_end = c;
    }
    if (event != "LOOK_START" || t > final_time_) continue;
    const Cell tag = c[ix(cols::events::tag)];
    if (cell_empty(job) || cell_empty(tag) || !app::occ_look_kind_of_token(str.text(tag))) continue;
    if (const auto lk = look_of_job_.find(job);
        lk != look_of_job_.end() && looks_[lk->second].start != kNoTimeUs && looks_[lk->second].end != kNoTimeUs) {
      continue;   // executed: its looks.csv row holds the look
    }
    RunningAtEnd r;
    r.job = job;
    r.tag = tag;
    r.kind = kind_of_token(str.text(tag));
    const Cell track = c[ix(cols::events::track_id)];
    r.track = cell_empty(track) ? 0 : static_cast<TrackId>(cell_as_int(track));
    r.start = t;
    const Cell k = c[ix(cols::events::i1)];
    r.k = cell_empty(k) ? 1 : static_cast<std::int32_t>(cell_as_int(k));
    const Cell first = c[ix(cols::events::i2)];
    r.first_dwell = cell_empty(first) ? t + rs_.t_sw_us : cell_as_int(first);
    r.dwell = dwell_or(c[ix(cols::events::f1)], rs_.t_d_us);
    running_at_end_ = r;
  }
  if (!running_at_end_ || running_at_end_->end == kNoTimeUs) return;
  const RunningAtEnd& r = *running_at_end_;
  const auto times = job_times_.find(r.job);
  if (times == job_times_.end()) return;
  JobRow job;
  job.id = r.job;
  apply_job_times(job, r.start);
  std::vector<Cell>& row = stores_.ended_look;
  for (const char type : kRingColumnTypes[ring_index(Ring::LOOK)]) row.push_back(empty_cell_for(type));
  row[ix(cols::looks::run)] = look_end[ix(cols::events::run)];
  row[ix(cols::looks::job_id)] = r.job;
  row[ix(cols::looks::task_kind)] = r.tag;
  if (r.track != 0) row[ix(cols::looks::track_id)] = cell_int(r.track);
  row[ix(cols::looks::job_state)] = cell_string(strings_.intern("DONE"));
  row[ix(cols::looks::t_req_us)] = cell_int(times->second.front().t);
  row[ix(cols::looks::release_req_us)] = cell_int(job.release_req_us);
  row[ix(cols::looks::release_us)] = cell_int(job.release_us);
  row[ix(cols::looks::deadline_us)] = cell_int(job.deadline_us);
  row[ix(cols::looks::start_us)] = cell_int(r.start);
  row[ix(cols::looks::end_us)] = cell_int(r.end);
  row[ix(cols::looks::t_term_us)] = cell_int(r.end);
  row[ix(cols::looks::lateness_us)] = look_end[ix(cols::events::i2)];
  row[ix(cols::looks::k)] = cell_int(r.k);
  row[ix(cols::looks::clamped)] = cell_bool(job.clamped);
  row[ix(cols::looks::dwell_us)] = cell_int(r.dwell);
  const RecordStore& dwells = stores_[Ring::DWELL];
  for (std::size_t i = dwell_start_.size(); i > 0 && dwell_start_[i - 1] >= r.start; --i) {
    const Cell* c = dwells.row(dwells_by_start_[i - 1]);
    if (c[ix(cols::dwells::job_id)] == r.job && c[ix(cols::dwells::idx)] == 0)
      row[ix(cols::looks::wf0)] = c[ix(cols::dwells::waveform)];
  }
  strings_.export_to(stores_.strings);
}

void ReplayIndex::index_occupancy() {
  // 13.2.15, EQ-13-005: the OCC store from the run's rows with the same bin function as the live tap
  // (app/occupancy.hpp): every executed look, STOP_START and BLOCK_START row, then every bin closed at T_end, or at
  // t_last of a stopped run. The bin closer cuts the look running at that time (running_at_end_) at the closing time
  // as the live END publication does (13.2.9).
  app::OccupancyBins bins(std::max<Time>(rs_.gui.util_bin_us, 1), rs_.t_end_us, rs_.t_sw_us);
  const StringTable& str = stores_.strings;
  const RecordStore& looks = stores_[Ring::LOOK];
  for (std::size_t i = 0; i < looks.size(); ++i) {
    const Cell* c = looks.row(i);
    const Cell s = c[ix(cols::looks::start_us)];
    const Cell e = c[ix(cols::looks::end_us)];
    if (cell_empty(s) || cell_empty(e)) continue;
    if (const std::optional<app::OccKind> k = app::occ_look_kind_of_token(str.text(c[ix(cols::looks::task_kind)]))) {
      bins.insert_look(*k, cell_as_int(s), cell_as_int(e));
    }
  }
  const RecordStore& ev = stores_[Ring::EVENT];
  for (std::size_t i = 0; i < ev.size(); ++i) {
    const Cell* c = ev.row(i);
    const std::string_view name = str.text(c[ix(cols::events::event)]);
    const Time t = cell_as_int(c[ix(cols::events::t_us)]);
    if (name == "STOP_START") {
      const Cell end = c[ix(cols::events::i1)];
      if (app::occ_decision_stop_token(str.text(c[ix(cols::events::reason)])) && !cell_empty(end)) {
        bins.insert_stop(t, cell_as_int(end));
      }
    } else if (name == "BLOCK_START") {
      const Cell end = c[ix(cols::events::i2)];
      if (!cell_empty(end)) bins.insert_block(t, cell_as_int(end));
    }
  }
  std::optional<app::OccRunningLook> running;
  if (running_at_end_) {
    running = app::OccRunningLook{*app::occ_look_kind_of_token(str.text(running_at_end_->tag)), running_at_end_->start};
  }
  std::vector<app::OccBinValues> closed;
  bins.close_all(final_time_, running, closed);
  std::uint64_t seq = 0;
  for (const app::OccBinValues& b : closed) {
    std::array<Cell, app::kOccValueCount + 1> row{};
    row[0] = cell_int(b.j);
    for (std::size_t k = 0; k < app::kOccValueCount; ++k) row[1 + k] = cell_int(b.o[k]);
    stores_[Ring::OCC].append(++seq, row.data());
  }
}

void ReplayIndex::index_looks() {
  const auto tok = [this](std::string_view s) { return strings_.find(s).value_or(0); };
  const Cell k_track = tok("TRACK"), k_init = tok("INIT"), k_confirm = tok("CONFIRM");
  const Cell s_done = tok("DONE"), s_discarded = tok("DISCARDED"), s_cancelled = tok("CANCELLED"),
             s_pending = tok("PENDING");
  const Cell c_scenario_end = tok("SCENARIO_END");
  const RecordStore& st = stores_[Ring::LOOK];
  looks_.clear();
  looks_.reserve(st.size());
  for (std::size_t i = 0; i < st.size(); ++i) {
    const Cell* c = st.row(i);
    Look l;
    l.row = i;
    l.job = c[ix(cols::looks::job_id)];
    const Cell kind = c[ix(cols::looks::task_kind)];
    l.kind = kind == k_track     ? JobKindCode::TRACK
             : kind == k_init    ? JobKindCode::INIT
             : kind == k_confirm ? JobKindCode::CONFIRM
                                 : JobKindCode::SEARCH;
    const Cell tr = c[ix(cols::looks::track_id)];
    l.track = cell_empty(tr) ? 0 : static_cast<TrackId>(cell_as_int(tr));
    const Cell state = c[ix(cols::looks::job_state)];
    l.state = state == s_done        ? JobStateCode::DONE
              : state == s_discarded ? JobStateCode::DISCARDED
              : state == s_cancelled ? JobStateCode::CANCELLED
              : state == s_pending   ? JobStateCode::PENDING
                                     : JobStateCode::RELEASED;
    l.scenario_end = c[ix(cols::looks::end_cause)] == c_scenario_end;
    l.t_req = cell_as_int(c[ix(cols::looks::t_req_us)]);
    l.release_req = cell_as_int(c[ix(cols::looks::release_req_us)]);
    l.release = cell_as_int(c[ix(cols::looks::release_us)]);
    l.deadline = cell_as_int(c[ix(cols::looks::deadline_us)]);
    l.start = time_or_none(c[ix(cols::looks::start_us)]);
    l.end = time_or_none(c[ix(cols::looks::end_us)]);
    l.t_term = cell_as_int(c[ix(cols::looks::t_term_us)]);
    l.k = static_cast<std::int32_t>(cell_as_int(c[ix(cols::looks::k)]));
    l.dwell = cell_as_int(c[ix(cols::looks::dwell_us)]);
    l.posterior = !cell_empty(c[kXFirst]);
    look_of_job_[l.job] = looks_.size();
    if (pending_end(l) > l.t_req) pending_iv_.push_back(Interval{l.t_req, pending_end(l), looks_.size()});
    if (l.state == JobStateCode::DONE && l.start != kNoTimeUs && l.end != kNoTimeUs) {
      running_iv_.push_back(Interval{l.start, l.end, looks_.size()});
    }
    looks_.push_back(l);
  }
}

Time ReplayIndex::pending_end(const Look& l) const noexcept {
  if (l.start != kNoTimeUs) return l.start;
  // 13.2.15: a job left at the run end (end_cause SCENARIO_END, t_term_us = T_end) is still in the host job table of
  // the live END snapshot (CH12 12.5.1: its state does not change), so it counts as pending at T_end too.
  return l.scenario_end ? l.t_term + 1 : l.t_term;
}

void ReplayIndex::index_tracks_targets() {
  for (std::size_t i = 0; i < tracks_tab_.rows(); ++i) {
    const Cell* c = tracks_tab_.row(i);
    TrackInfo k;
    k.id = static_cast<TrackId>(cell_as_int(c[ix(cols::tracks::track_id)]));
    k.t_create = cell_as_int(c[ix(cols::tracks::t_create_us)]);
    k.t_confirm = time_or_none(c[ix(cols::tracks::t_confirm_us)]);
    k.t_end = cell_as_int(c[ix(cols::tracks::t_end_us)]);
    k.t_mis = time_or_none(c[ix(cols::tracks::t_mis_us)]);
    if (const Cell cls = c[ix(cols::tracks::class_id)]; !cell_empty(cls)) k.cls = std::string(strings_.at(cls));
    tracks_.push_back(std::move(k));
    TrackFinal f;
    f.id = tracks_.back().id;
    f.n_looks = static_cast<std::int32_t>(cell_as_int(c[ix(cols::tracks::n_looks)]));
    f.n_hits = static_cast<std::int32_t>(cell_as_int(c[ix(cols::tracks::n_hits)]));
    const Cell bound = c[ix(cols::tracks::bind_target_id)];
    f.bind_target_id = cell_empty(bound) ? kNoTargetId : cell_as_int(bound);
    f.cls = tracks_.back().cls;
    finals_.push_back(std::move(f));
  }
  std::stable_sort(finals_.begin(), finals_.end(),
                   [](const TrackFinal& a, const TrackFinal& b) { return a.id < b.id; });
  std::stable_sort(tracks_.begin(), tracks_.end(), [](const TrackInfo& a, const TrackInfo& b) { return a.id < b.id; });
  for (std::size_t i = 0; i < looks_.size(); ++i) {
    const Look& l = looks_[i];
    if (l.kind == JobKindCode::SEARCH || l.track == 0 || l.state != JobStateCode::DONE) continue;
    logs_[l.track].done.push_back(i);
  }
  for (auto& entry : logs_) {
    TrackLog& g = entry.second;
    std::stable_sort(g.done.begin(), g.done.end(),
                     [this](std::size_t a, std::size_t b) { return looks_[a].end < looks_[b].end; });
    for (const std::size_t i : g.done) {
      if (looks_[i].posterior) g.posterior.push_back(i);
    }
  }

  const Cell scenario_end = strings_.find("SCENARIO_END").value_or(0);
  const auto tok = [this](std::string_view s) { return strings_.find(s).value_or(0); };
  const Cell st_failed = tok("FAILED"), st_excluded = tok("EXCLUDED");
  for (std::size_t i = 0; i < targets_tab_.rows(); ++i) {
    const Cell* c = targets_tab_.row(i);
    TargetInfo g;
    g.id = cell_as_int(c[ix(cols::targets::target_id)]);
    g.t_spawn = cell_as_int(c[ix(cols::targets::t_spawn_us)]);
    g.t_end = cell_as_int(c[ix(cols::targets::t_end_us)]);
    g.to_scenario_end = c[ix(cols::targets::end_reason)] == scenario_end;
    g.t_in = time_or_none(c[ix(cols::targets::t_in_us)]);
    g.t_evt = time_or_none(c[ix(cols::targets::t_evt_us)]);
    const Cell st = c[ix(cols::targets::state)];
    g.final_state = st == st_failed     ? TargetEvalState::FAILED
                    : st == st_excluded ? TargetEvalState::EXCLUDED
                                        : TargetEvalState::CENSORED;
    g.cause = c[ix(cols::targets::cause)];
    targets_.push_back(std::move(g));
  }
  std::stable_sort(targets_.begin(), targets_.end(), [](const TargetInfo& a, const TargetInfo& b) { return a.id < b.id; });
  for (std::size_t r = 0; r < truth_.rows(); ++r) {
    const std::int64_t id = cell_as_int(truth_.row(r)[ix(cols::truth::target_id)]);
    const auto it = std::lower_bound(targets_.begin(), targets_.end(), id,
                                     [](const TargetInfo& g, std::int64_t v) { return g.id < v; });
    if (it != targets_.end() && it->id == id) it->truth_rows.push_back(r);
  }
  const auto t_of = [this](std::size_t r) { return cell_as_int(truth_.row(r)[ix(cols::truth::t_us)]); };
  for (TargetInfo& g : targets_) {
    std::stable_sort(g.truth_rows.begin(), g.truth_rows.end(),
                     [&t_of](std::size_t a, std::size_t b) { return t_of(a) < t_of(b); });
  }
}

const ReplayIndex::TargetInfo* ReplayIndex::target_of(std::int64_t id) const noexcept {
  const auto it = std::lower_bound(targets_.begin(), targets_.end(), id,
                                   [](const TargetInfo& g, std::int64_t v) { return g.id < v; });
  return it != targets_.end() && it->id == id ? &*it : nullptr;
}

const ReplayIndex::TrackInfo* ReplayIndex::track_info(TrackId id) const noexcept {
  const auto it = std::lower_bound(tracks_.begin(), tracks_.end(), id,
                                   [](const TrackInfo& k, TrackId v) { return k.id < v; });
  return it != tracks_.end() && it->id == id ? &*it : nullptr;
}

const ReplayIndex::TrackLog& ReplayIndex::log_of(TrackId id) const noexcept {
  static const TrackLog kNone;
  const auto it = logs_.find(id);
  return it != logs_.end() ? it->second : kNone;
}

void ReplayIndex::index_updates() {
  // updates.csv (L3, CH12 12.5.4): one row per tracker update, own looks and opportunistic ones, in record order.
  for (auto& [id, u] : update_rows_) logs_[id].updates.push_back(u);
  std::vector<std::pair<TrackId, UpdatePosition>>().swap(update_rows_);
}

void ReplayIndex::index_eval_events() {
  // eval_events.csv (CH12 12.6.5) in evaluator emission order: the EVAL_FAIL row with cause F1 names the target's
  // primary track (CH11 11.12), the track whose live F1 state it sets (eval::TrackEval).
  const auto tok = [this](std::string_view s) { return strings_.find(s).value_or(0); };
  const Cell k_fail = tok("EVAL_FAIL"), c_f1 = tok("F1");
  if (k_fail == 0 || c_f1 == 0) return;
  const RecordStore& st = stores_[Ring::EVAL];
  for (std::size_t i = 0; i < st.size(); ++i) {
    const Cell* c = st.row(i);
    const Cell track = c[ix(cols::eval_events::track_id)];
    if (c[ix(cols::eval_events::kind)] != k_fail || c[ix(cols::eval_events::cause)] != c_f1) continue;
    if (cell_empty(track)) continue;
    TrackLog& g = logs_[static_cast<TrackId>(cell_as_int(track))];
    if (g.f1_t_us != kNoTimeUs) continue;   // the first row: a track is the primary of one target, which fails once
    g.f1_t_us = cell_as_int(c[ix(cols::eval_events::t_us)]);
    g.f1_t_evt_us = cell_as_int(c[ix(cols::eval_events::t_evt_us)]);
  }
}

void ReplayIndex::index_summary() {
  // The WARN_COUNT rows of summary.csv (CH12 12.6.4): every occurrence of every class at every log level, whereas the
  // WARNING rows of the high-frequency classes are written at L3 only (CH12 12.3.2).
  const auto tok = [this](std::string_view s) { return strings_.find(s); };
  const std::optional<std::uint64_t> warn = tok("WARN_COUNT");
  if (!warn) return;
  for (std::size_t i = 0; i < summary_tab_.rows(); ++i) {
    const Cell* c = summary_tab_.row(i);
    if (c[ix(cols::summary::metric)] != *warn) continue;
    const double n = real_or_nan(c[ix(cols::summary::value)]);
    if (!std::isfinite(n)) continue;   // a row without a value (no total to show)
    has_final_warnings_ = true;
    if (n > 0.0) final_warnings_.push_back(CounterRow{c[ix(cols::summary::group)], static_cast<std::int64_t>(n)});
  }
  summary_tab_ = CsvTable{};
}

std::array<double, 3> ReplayIndex::last_position(const TrackLog& g, Time t) const {
  std::array<double, 3> p{kNaN, kNaN, kNaN};
  Time at = kNoTimeUs;
  const std::size_t i = last_end_at_or_before(g.posterior, t);
  if (i < g.posterior.size()) {
    const Look& l = looks_[g.posterior[i]];
    const Cell* c = stores_[Ring::LOOK].row(l.row);
    p = {real_or_nan(c[kXFirst]), real_or_nan(c[kXFirst + 1]), real_or_nan(c[kXFirst + 2])};
    at = l.end;
  }
  const auto u = std::upper_bound(g.updates.begin(), g.updates.end(), t,
                                  [](Time v, const UpdatePosition& x) { return v < x.t; });
  if (u != g.updates.begin() && (u - 1)->t > at) p = (u - 1)->p;
  return p;
}

EvalTrackRow ReplayIndex::eval_row_at(TrackId id, Time t) const {
  EvalTrackRow e;
  e.id = id;
  const TrackLog& g = log_of(id);
  const std::size_t d = last_end_at_or_before(g.done, t);
  if (d < g.done.size()) {
    const Cell tg = stores_[Ring::LOOK].row(looks_[g.done[d]].row)[ix(cols::looks::truth_target_id)];
    e.target_id = cell_empty(tg) ? kNoTargetId : cell_as_int(tg);
  }
  // The live evaluator's F1 state (eval::TrackEval): set when it processes the EVAL_FAIL F1 row of the target the
  // track is primary of, between own looks too, with the row's event time, which may precede the processing time.
  e.f1_lost = g.f1_t_us != kNoTimeUs && g.f1_t_us <= t;
  if (e.f1_lost) e.t_f1_us = g.f1_t_evt_us;
  const TrackInfo* k = track_info(id);
  e.misassoc = k != nullptr && k->t_mis != kNoTimeUs && k->t_mis <= t;
  return e;
}

bool ReplayIndex::index_events() {
  const auto tok = [this](std::string_view s) { return strings_.find(s).value_or(0); };
  const Cell minsep = tok("W-MINSEP"), cfg_warning = tok("CFG_WARNING");
  // WorldRecorder emits configuration warnings in validation order. Keep separate ordinals
  // for repeated separation warnings at time zero, without changing the recorded event cells.
  std::vector<const serial::Value*> separation_findings;
  if (const auto* validation = folder_.manifest.find("validation"); validation && validation->is_array()) {
    for (const auto& finding : validation->as_array()) {
      const auto* code = finding.find("code");
      if (code && code->is_string() && code->as_string() == "W-MINSEP")
        separation_findings.push_back(finding.find("message"));
    }
  }
  std::size_t separation_ordinal = 0;
  const Cell e_stop = tok("STOP_START"), e_stop_end = tok("STOP_END"), e_block = tok("BLOCK_START"),
             e_delete = tok("TRACK_DELETE"), e_exit = tok("COVERAGE_EXIT"), e_job_update = tok("JOB_UPDATE"),
             e_track_update = tok("TRACK_UPDATE"), e_miss = tok("DEADLINE_MISS"), e_warning = tok("WARNING"),
             e_clamp = tok("CLAMP_MIN_REVISIT"), e_relook = tok("RELOOK_ADVANCE"),
             e_request = tok("JOB_REQUEST"), e_plugin_count = tok("PLUGIN_COUNT"),
             e_create = tok("TRACK_INIT"), e_spawn = tok("TRUTH_SPAWN"), e_release = tok("JOB_RELEASE"),
             e_start = tok("LOOK_START"), e_cancel = tok("JOB_CANCEL"), e_discard = tok("JOB_DISCARD");
  const Cell r_periodic = tok("PERIODIC");
  const RecordStore& st = stores_[Ring::EVENT];
  std::unordered_map<JobId, Time> clamped_requests;
  std::unordered_map<JobId, std::size_t> open;  // the jobs of open_jobs_
  Time clamp_time = kNoTimeUs;
  std::optional<Time> open_stop;  // a STOP_START without i1, closed by the next STOP_END
  for (std::size_t i = 0; i < st.size(); ++i) {
    const Cell* c = st.row(i);
    const Time t = cell_as_int(c[ix(cols::events::t_us)]);
    event_times_.push_back(t);
    const Cell ev = c[ix(cols::events::event)];
    if (ev == 0) continue;
    if (ev == cfg_warning && minsep && c[ix(cols::events::code)] == minsep) {
      const auto* message = separation_ordinal < separation_findings.size() ? separation_findings[separation_ordinal] : nullptr;
      ++separation_ordinal;
      const auto subject = c[ix(cols::events::target_id)];
      if (message && message->is_string() && !cell_empty(subject)) {
        if (const auto other = recorded_partner(message->as_string(), cell_as_int(subject)))
          separation_partners_.emplace(i, *other);
      }
    }
    const Cell i1 = c[ix(cols::events::i1)];
    const Cell i2 = c[ix(cols::events::i2)];
    const Cell track = c[ix(cols::events::track_id)];
    if (!folder_.looks_1_0 && (ev == e_request || ev == e_job_update || ev == e_start) &&
        cell_empty(c[ix(cols::events::f1)])) {
      return fail("events.csv, line " + grouped_integer(static_cast<std::int64_t>(i) + 2) + ": column f1 of the " +
                  std::string(strings_.at(ev)) + " row has no dwell length.");
    }
    if (ev == e_create && !cell_empty(track)) {
      creation_events_.try_emplace(static_cast<TrackId>(cell_as_int(track)), i);
    } else if (ev == e_spawn && !cell_empty(c[ix(cols::events::target_id)])) {
      appearance_events_.try_emplace(cell_as_int(c[ix(cols::events::target_id)]), i);
    } else if (ev == e_stop) {
      if (!cell_empty(i1)) stop_iv_.push_back(Interval{t, cell_as_int(i1), 0});
      else open_stop = t;
    } else if (ev == e_stop_end) {
      if (open_stop) stop_iv_.push_back(Interval{*open_stop, t, 0});
      open_stop.reset();
    } else if (ev == e_block) {
      if (!cell_empty(i2)) block_iv_.push_back(Interval{t, cell_as_int(i2), 0});
    } else if (ev == e_delete || ev == e_exit) {
      if (!cell_empty(track)) {
        ended_.push_back(EndedEvent{t, static_cast<TrackId>(cell_as_int(track)), ev, c[ix(cols::events::reason)]});
      }
    } else if (ev == e_clamp || ev == e_request || ev == e_job_update) {
      const Cell j = c[ix(cols::events::job_id)];
      if (cell_empty(j) || cell_empty(i1) || cell_empty(i2)) continue;
      if (clamp_time != t) {
        clamped_requests.clear();
        clamp_time = t;
      }
      const Time first = cell_as_int(i1), second = cell_as_int(i2);
      if (ev == e_clamp) {
        // A clamp precedes its request or update at the same instant.
        clamped_requests[j] = first;
      } else {
        if (ev == e_request) {
          request_mode_[j] = r_periodic != 0 && c[ix(cols::events::reason)] == r_periodic ? 1 : 0;
          const Cell tag = c[ix(cols::events::tag)];
          if (stop_ && !look_of_job_.contains(j) && !cell_empty(tag) &&
              app::occ_look_kind_of_token(strings_.at(tag)) && open.try_emplace(j, open_jobs_.size()).second) {
            open_jobs_.push_back(OpenJob{j, kind_of_token(strings_.at(tag)),
                                         cell_empty(track) ? 0 : static_cast<TrackId>(cell_as_int(track)), t,
                                         final_time_ + 1});
          }
        } else {
          job_updates_[j].push_back(t);
        }
        const auto clamp = clamped_requests.find(j);
        const Time requested = clamp == clamped_requests.end() ? first : clamp->second;
        job_times_[j].push_back(
            ReleaseFrom{t, requested, first, second, dwell_or(c[ix(cols::events::f1)], rs_.t_d_us)});
        if (clamp != clamped_requests.end()) clamped_requests.erase(clamp);
      }
    } else if (ev == e_relook) {
      // A recording of v1.0.x with the option FAST: after a miss the waiting job moves from i1 to i2, its deadline with it.
      const auto times = job_times_.find(c[ix(cols::events::job_id)]);
      if (times == job_times_.end() || cell_empty(i1) || cell_empty(i2)) continue;
      ReleaseFrom moved = times->second.back();
      moved.t = t;
      moved.requested = moved.release = cell_as_int(i2);
      moved.deadline += cell_as_int(i2) - cell_as_int(i1);
      times->second.push_back(moved);
    } else if (ev == e_release || ev == e_start || ev == e_cancel || ev == e_discard) {
      const auto o = open.find(c[ix(cols::events::job_id)]);
      if (o == open.end()) continue;
      OpenJob& job = open_jobs_[o->second];
      if (ev != e_release) job.end = std::min(job.end, t);
      // Only an update changes the dwell count, so this one holds since the last request or update row.
      const Cell k = ev == e_release ? i2 : ev == e_start ? i1 : kEmptyCell;
      if (!cell_empty(k)) job_times_[job.job].back().k = static_cast<std::int8_t>(cell_as_int(k));
    } else if (ev == e_plugin_count) {
      // CH12 12.3.2: i1 = plug-in index, f1 = run total, tag = counter name; one row per counter after finalize.
      if (!cell_empty(i1) && !cell_empty(c[ix(cols::events::tag)])) {
        plugin_counts_.push_back(PluginCount{
            t, PluginCounterRow{static_cast<std::int32_t>(cell_as_int(i1)), c[ix(cols::events::tag)],
                                real_or_nan(c[ix(cols::events::f1)])}});
      }
    } else if (ev == e_track_update) {
      if (!cell_empty(i1) && cell_as_int(i1) == 1 && !cell_empty(track)) {
        const TrackId id = static_cast<TrackId>(cell_as_int(track));
        const auto it = std::lower_bound(tracks_.begin(), tracks_.end(), id,
                                         [](const TrackInfo& k, TrackId v) { return k.id < v; });
        if (it != tracks_.end() && it->id == id) it->opportunistic.push_back(t);
      }
    } else if (ev == e_miss) {
      deadline_miss_times_.push_back(t);
    } else if (ev == e_warning) {
      warnings_.push_back(WarnEvent{t, c[ix(cols::events::code)]});
    }
  }
  if (separation_ordinal != separation_findings.size()) separation_partners_.clear();
  return true;
}

void ReplayIndex::index_dwells() {
  const RecordStore& st = stores_[Ring::DWELL];
  dwells_by_start_.resize(st.size());
  for (std::size_t i = 0; i < st.size(); ++i) dwells_by_start_[i] = i;
  const auto start_of = [&st](std::size_t i) { return cell_as_int(st.row(i)[ix(cols::dwells::start_us)]); };
  std::stable_sort(dwells_by_start_.begin(), dwells_by_start_.end(),
                   [&start_of](std::size_t a, std::size_t b) { return start_of(a) < start_of(b); });
  dwell_start_.resize(st.size());
  for (std::size_t i = 0; i < st.size(); ++i) dwell_start_[i] = start_of(dwells_by_start_[i]);
}

void ReplayIndex::index_times() {
  std::vector<Time>& r = record_times_;
  r = event_times_;
  for (const Look& l : looks_) {
    r.push_back(l.t_req);
    r.push_back(l.t_term);
    if (l.start != kNoTimeUs) r.push_back(l.start);
    if (l.end != kNoTimeUs) r.push_back(l.end);
  }
  const RecordStore& dw = stores_[Ring::DWELL];
  for (std::size_t i = 0; i < dw.size(); ++i) {
    r.push_back(cell_as_int(dw.row(i)[ix(cols::dwells::start_us)]));
    r.push_back(cell_as_int(dw.row(i)[ix(cols::dwells::end_us)]));
  }
  for (std::size_t i = 0; i < truth_.rows(); ++i) r.push_back(cell_as_int(truth_.row(i)[ix(cols::truth::t_us)]));
  std::sort(r.begin(), r.end());
  r.erase(std::unique(r.begin(), r.end()), r.end());
}

// ------------------------------------------------------------------------------------------------- time index

Time ReplayIndex::next_record_time(Time t) const noexcept {
  const auto it = std::upper_bound(record_times_.begin(), record_times_.end(), t);
  return it == record_times_.end() ? t_end() : std::min(*it, t_end());
}

std::optional<Time> ReplayIndex::next_event_time(Time t) const noexcept {
  const auto it = std::upper_bound(ordered_events_.begin(), ordered_events_.end(),
                                   std::pair{t, std::numeric_limits<std::size_t>::max()});
  if (it == ordered_events_.end()) return {};
  return it->first;
}

std::optional<Time> ReplayIndex::prev_event_time(Time t) const noexcept {
  const auto row = adjacent_event(t, {}, false, {});
  return row ? event_row_time(*row) : std::nullopt;
}

std::optional<std::size_t> ReplayIndex::adjacent_event(Time t, std::optional<std::size_t> cursor, bool forward,
                                                       const EventFilter& eligible) const {
  const bool anchored = cursor && event_row_time(*cursor) == t;
  const auto key = std::pair{t, anchored ? *cursor : std::size_t{0}};
  auto it = std::lower_bound(ordered_events_.begin(), ordered_events_.end(), key);
  if (forward && anchored && it != ordered_events_.end() && *it == key) ++it;
  while (forward ? it != ordered_events_.end() : it != ordered_events_.begin()) {
    const auto row = forward ? (it++)->second : (--it)->second;
    if (!eligible || eligible(row)) return row;
  }
  return {};
}

std::optional<Time> ReplayIndex::event_row_time(std::size_t row) const noexcept {
  if (row >= event_times_.size()) return std::nullopt;
  return event_times_[row];
}

std::optional<Time> ReplayIndex::track_start(TrackId id) const noexcept {
  for (const TrackInfo& k : tracks_) {
    if (k.id == id && k.t_create >= 0 && k.t_create <= t_end()) return k.t_create;
  }
  if (const auto row = creation_event(id)) return event_row_time(*row);
  return std::nullopt;
}

std::optional<Time> ReplayIndex::target_spawn(std::int64_t target_id) const noexcept {
  for (const TargetInfo& g : targets_) {
    if (g.id == target_id && g.t_spawn >= 0 && g.t_spawn <= t_end()) return g.t_spawn;
  }
  if (const auto row = appearance_event(target_id)) return event_row_time(*row);
  return std::nullopt;
}

std::optional<std::int64_t> ReplayIndex::separation_partner(std::size_t event_row) const noexcept {
  const auto it = separation_partners_.find(event_row);
  if (it == separation_partners_.end()) return {};
  return it->second;
}

std::optional<std::size_t> ReplayIndex::creation_event(TrackId id) const noexcept {
  const auto it = creation_events_.find(id);
  if (it == creation_events_.end()) return {};
  return it->second;
}

std::optional<std::size_t> ReplayIndex::appearance_event(std::int64_t id) const noexcept {
  const auto it = appearance_events_.find(id);
  if (it == appearance_events_.end()) return {};
  return it->second;
}

// ------------------------------------------------------------------------------------------------- view at t

std::size_t ReplayIndex::last_end_at_or_before(const std::vector<std::size_t>& rows, Time t) const noexcept {
  const auto it = std::upper_bound(rows.begin(), rows.end(), t,
                                   [this](Time v, std::size_t i) { return v < looks_[i].end; });
  return it == rows.begin() ? rows.size() : static_cast<std::size_t>(it - rows.begin()) - 1;
}

bool ReplayIndex::alive_target(const TargetInfo& g, Time t) const noexcept {
  if (t < g.t_spawn) return false;
  if (t < g.t_end) return true;
  // 13.2.15: targets.csv writes t_end_us = T_end for a target alive at the run end; the live truth table keeps it in
  // the END snapshot (no TRUTH_END row), so such a target is alive at t = T_end too.
  return g.to_scenario_end && t == g.t_end;
}

TrackRow ReplayIndex::track_row_at(const TrackInfo& k, Time t) const {
  TrackRow r;
  r.id = k.id;
  const bool confirmed = k.t_confirm != kNoTimeUs && k.t_confirm <= t;
  r.status = confirmed ? TrackStatus::CONFIRMED : TrackStatus::INIT;
  r.t_created_us = k.t_create;
  r.t_confirmed_us = confirmed ? k.t_confirm : kNoTimeUs;
  const TrackLog& g = log_of(k.id);
  const std::size_t d = last_end_at_or_before(g.done, t);
  const std::size_t p = last_end_at_or_before(g.posterior, t);
  const bool has_done = d < g.done.size();
  const bool has_post = p < g.posterior.size();
  // init_phase (live-only in 13.2.15): ACQUIRE until the first row with posterior columns at or before t, then
  // CONFIRMING.
  r.init_phase = confirmed ? InitPhase::NONE : has_post ? InitPhase::CONFIRMING : InitPhase::ACQUIRE;
  r.x_upd.fill(kNaN);
  r.p_upd.fill(kNaN);
  r.mu.fill(kNaN);
  if (has_post) {
    const Cell* c = stores_[Ring::LOOK].row(looks_[g.posterior[p]].row);
    for (std::size_t i = 0; i < 6; ++i) r.x_upd[i] = real_or_nan(c[kXFirst + i]);
    for (std::size_t i = 0; i < 21; ++i) r.p_upd[i] = real_or_nan(c[kCovFirst + i]);
    r.mu = {real_or_nan(c[ix(cols::looks::mu_0)]), real_or_nan(c[ix(cols::looks::mu_1)]),
            real_or_nan(c[ix(cols::looks::mu_2)])};
    r.t_last_update_us = time_or_none(c[ix(cols::looks::t_post_us)]);
  }
  r.p_exist = kNaN;
  if (has_done) {
    const Look& l = looks_[g.done[d]];
    const Cell* c = stores_[Ring::LOOK].row(l.row);
    r.p_exist = real_or_nan(c[ix(cols::looks::p_exist)]);
    const Cell miss = c[ix(cols::looks::cons_miss)];
    r.consecutive_misses = cell_empty(miss) ? 0 : static_cast<std::int32_t>(cell_as_int(miss));
    // An opportunistic update after that look has restarted the count (CH07 7.6.6). Only L3 records these updates.
    if (std::any_of(k.opportunistic.begin(), k.opportunistic.end(), [&](Time u) { return u > l.end && u <= t; }))
      r.consecutive_misses = 0;
    const Cell no = c[ix(cols::looks::look_no)];
    r.n_looks = cell_empty(no) ? static_cast<std::int32_t>(d + 1) : static_cast<std::int32_t>(cell_as_int(no));
    r.t_last_look_us = l.start;
    r.nis_last = real_or_nan(c[ix(cols::looks::nis)]);
    const Cell nd = c[ix(cols::looks::nis_dim)];
    r.nis_dim = cell_empty(nd) ? 0 : static_cast<std::int32_t>(cell_as_int(nd));
    std::int32_t hits = 0;
    for (std::size_t j = 0; j <= d; ++j) {
      const Cell det = stores_[Ring::LOOK].row(looks_[g.done[j]].row)[ix(cols::looks::detected)];
      hits += !cell_empty(det) && det == 1 ? 1 : 0;
    }
    r.n_hits = hits;
  }
  for (const ClassStatic& c : rs_.classes) {
    if (c.name == k.cls) r.k_decl = static_cast<std::int8_t>(c.k_decl);
  }
  std::memset(r.cls.name, 0, sizeof(r.cls.name));
  std::memcpy(r.cls.name, k.cls.data(), std::min(k.cls.size(), sizeof(r.cls.name) - 1));
  return r;
}

Time ReplayIndex::look_time(std::int32_t k, Time dwell) const noexcept {
  return static_cast<Time>(k) * dwell + rs_.t_sw_us;
}

JobRow ReplayIndex::job_row(const Look& l) const {
  const Cell* c = stores_[Ring::LOOK].row(l.row);
  JobRow j;
  j.id = l.job;
  j.kind = l.kind;
  j.track = l.track;
  j.request_us = l.t_req;
  j.release_req_us = l.release_req;
  j.release_us = l.release;
  j.deadline_us = l.deadline;
  j.k = static_cast<std::int8_t>(l.k);
  const Cell wf = c[ix(cols::looks::wf0)];
  j.waveform = cell_empty(wf) ? 0 : static_cast<std::int8_t>(cell_as_int(wf));
  j.clamped = c[ix(cols::looks::clamped)] == 1;
  j.exec_us = look_time(l.k, l.dwell);
  // The release mode of the job's JOB_REQUEST row (L3; written at request_us <= t for every job of the table).
  if (const auto m = request_mode_.find(l.job); m != request_mode_.end()) j.release_mode = m->second;
  return j;
}

JobRow ReplayIndex::job_row(const OpenJob& o) const {
  JobRow j;
  j.id = o.job;
  j.kind = o.kind;
  j.track = o.track;
  j.request_us = o.t_req;
  // A search job has one dwell. For another job apply_job_times sets the count when an event gives it.
  j.k = o.kind == JobKindCode::SEARCH ? 1 : 0;
  if (const auto m = request_mode_.find(o.job); m != request_mode_.end()) j.release_mode = m->second;
  return j;
}

void ReplayIndex::apply_job_times(JobRow& job, Time t) const {
  const auto history = job_times_.find(job.id);
  if (history == job_times_.end()) return;
  const auto& rows = history->second;
  auto it = std::upper_bound(rows.begin(), rows.end(), t, [](Time time, const ReleaseFrom& row) {
    return time < row.t;
  });
  if (it == rows.begin()) return;
  --it;
  job.release_req_us = it->requested;
  job.release_us = it->release;
  job.deadline_us = it->deadline;
  job.clamped = it->release > it->requested;
  if (job.k == 0) job.k = it->k;
  if (job.k > 0) job.exec_us = look_time(job.k, it->dwell);
  else job.dwell_us = it->dwell;   // without the count the execution time is unknown
}

void ReplayIndex::tables_at(Time t, std::int64_t n_wedges, std::int64_t fade_us, ReplayTables& out) const {
  out.t_us = t;

  // Pending jobs, JobId ascending; RELEASED iff release_us <= t.
  out.unstarted.clear();
  pending_b_.stab(t, pending_iv_, [&](std::size_t i) {
    JobRow j = job_row(looks_[i]);
    apply_job_times(j, t);
    j.state = j.release_us <= t ? JobStateCode::RELEASED : JobStateCode::PENDING;
    // looks.csv holds the final dwell count. A policy can revise only a waiting tracking job (CH08 Algorithm 8.17), and
    // L3 has a JOB_UPDATE row for each revision.
    if (j.kind == JobKindCode::TRACK && t < final_time_) {
      const auto revised = job_updates_.find(j.id);
      j.k_final = folder_.level != log::LogLevel::L3 || (revised != job_updates_.end() && revised->second.back() > t);
    }
    out.unstarted.push_back(j);
  });
  for (const OpenJob& o : open_jobs_) {
    if (t < o.t_req || t >= o.end) continue;
    JobRow j = job_row(o);
    apply_job_times(j, t);
    j.state = j.release_us <= t ? JobStateCode::RELEASED : JobStateCode::PENDING;
    out.unstarted.push_back(j);
  }
  std::sort(out.unstarted.begin(), out.unstarted.end(), [](const JobRow& a, const JobRow& b) { return a.id < b.id; });

  // (track, index into unstarted), ascending: the first entry of a track is its first waiting job.
  std::vector<std::pair<TrackId, std::size_t>> track_jobs;
  for (std::size_t i = 0; i < out.unstarted.size(); ++i) {
    if (out.unstarted[i].track != 0) track_jobs.emplace_back(out.unstarted[i].track, i);
  }
  std::sort(track_jobs.begin(), track_jobs.end());

  out.tracks.clear();
  out.eval_tracks.clear();
  for (const TrackInfo& k : tracks_) {
    if (t < k.t_create || t >= k.t_end) continue;
    TrackRow r = track_row_at(k, t);
    const auto first = std::lower_bound(track_jobs.begin(), track_jobs.end(), std::pair{k.id, std::size_t{0}});
    if (first != track_jobs.end() && first->first == k.id) {
      const JobRow& j = out.unstarted[first->second];
      r.has_pending = true;
      r.pending = PendingRow{j.release_us, j.deadline_us, j.k};
    }
    out.tracks.push_back(r);
    out.eval_tracks.push_back(eval_row_at(k.id, t));
  }

  out.ended.clear();
  out.ended_eval.clear();
  for (const EndedEvent& e : ended_) {
    if (e.t > t) break;
    if (t - e.t > fade_us) continue;
    EndedTrackRow r{e.id, e.t, e.event, e.reason};
    // The last posterior position at the end (the live tap's p_last): the track's last looks.csv row with posterior
    // columns or its last updates.csv row, whichever came later.
    r.p_last = last_position(log_of(e.id), e.t);
    out.ended.push_back(r);
    out.ended_eval.push_back(eval_row_at(e.id, e.t));   // the state its live row last had
  }
  std::sort(out.ended_eval.begin(), out.ended_eval.end(),
            [](const EvalTrackRow& a, const EvalTrackRow& b) { return a.id < b.id; });

  // Beam: the running look first, then a stop (OVERHEAD) or a reserved search block.
  BeamSnapshot& b = out.beam;
  b = BeamSnapshot{};
  std::optional<std::size_t> run;
  running_b_.stab(t, running_iv_, [&](std::size_t i) {
    if (!run || looks_[i].start > looks_[*run].start) run = i;
  });
  // 13.2.15: the look left running at the closing time runs from its LOOK_START through that time, the interval its
  // OCC bins hold; the live END snapshot still shows it running. A look with a LOOK_END row runs up to that row.
  const RunningAtEnd* open = !run && running_at_end_ && running_at_end_->start <= t &&
                                     (running_at_end_->end == kNoTimeUs ? t <= final_time_ : t < running_at_end_->end)
                                 ? &*running_at_end_
                                 : nullptr;
  std::optional<std::pair<JobId, Time>> running_job;   // (job, start) of the look the beam runs
  const bool l3_dwells = folder_.csv[fid::kDwells].has_value();
  if (run || open != nullptr) {
    std::int32_t k_dwells = 1;
    b.state = BeamStateCode::LOOK;
    b.has_running = true;
    if (run) {
      const Look& l = looks_[*run];
      b.busy_until_us = l.end;
      b.running.job = job_row(l);
      b.running.job.start_us = l.start;
      b.running.job.end_us = l.end;
      b.running.first_dwell_us = l.start + rs_.t_sw_us;
      k_dwells = l.k;
      running_job.emplace(l.job, l.start);
    } else {
      JobRow& j = b.running.job;
      j.id = open->job;
      j.kind = open->kind;
      j.track = open->track;
      j.k = static_cast<std::int8_t>(open->k);
      j.start_us = open->start;
      if (const auto m = request_mode_.find(open->job); m != request_mode_.end()) j.release_mode = m->second;
      apply_job_times(j, t);
      j.exec_us = look_time(open->k, open->dwell);
      j.end_us = open->start + j.exec_us;
      b.busy_until_us = j.end_us;
      b.running.first_dwell_us = open->first_dwell;
      k_dwells = open->k;
      running_job.emplace(open->job, open->start);
    }
    b.running.job.state = JobStateCode::RUNNING;
    // 13.3b.4: radar.threshold_lin(k) from the eta table of RunStatic, as the live observer gives it (a SEARCH look
    // has an empty threshold_lin cell, CH12 12.5.2).
    const auto k = static_cast<std::size_t>(k_dwells);
    b.running.threshold_lin = k >= 1 && k <= rs_.radar.eta.size() ? rs_.radar.eta[k - 1] : kNaN;
  } else {
    b.state = BeamStateCode::FREE;
    b.busy_until_us = std::max<Time>(t, 0);
    for (const Interval& iv : stop_iv_) {
      if (iv.a <= t && t < iv.b) {
        b.state = BeamStateCode::OVERHEAD;
        b.busy_until_us = iv.b;
      }
    }
    if (b.state == BeamStateCode::FREE) {
      for (const Interval& iv : block_iv_) {
        if (iv.a <= t && t < iv.b) {
          b.state = BeamStateCode::RESERVED;
          b.busy_until_us = iv.b;
        }
      }
    }
  }
  b.next_block_start_us = kNoTimeUs;
  for (const Interval& iv : block_iv_) {
    if (iv.a > t) {
      b.next_block_start_us = iv.a;
      break;
    }
  }

  // Wedges: dwells started at or before t (L3), else the looks.csv aim of each started look.
  out.wedges.clear();
  const RecordStore& dw = stores_[Ring::DWELL];
  const auto n = static_cast<std::size_t>(std::max<std::int64_t>(n_wedges, 0));
  const auto wedge_kind = [&](const Look& look) -> std::optional<JobKindCode> {
    const auto tag = stores_[Ring::LOOK].row(look.row)[ix(cols::looks::task_kind)];
    if (cell_empty(tag) || !app::occ_look_kind_of_token(stores_.strings.text(tag))) return {};
    return look.kind;
  };
  if (l3_dwells) {
    const auto end = static_cast<std::size_t>(std::upper_bound(dwell_start_.begin(), dwell_start_.end(), t) -
                                              dwell_start_.begin());
    for (std::size_t i = end - std::min(end, n); i < end; ++i) {
      const Cell* c = dw.row(dwells_by_start_[i]);
      Wedge w;
      w.t_us = cell_as_int(c[ix(cols::dwells::start_us)]);
      w.b_hat_rad = cell_as_float(c[ix(cols::dwells::b_hat_rad)]);
      w.e_hat_rad = cell_as_float(c[ix(cols::dwells::e_hat_rad)]);
      w.r_hat_m = cell_as_float(c[ix(cols::dwells::r_hat_m)]);
      if (const Cell until = c[ix(cols::dwells::end_us)]; !cell_empty(until)) w.dwell_us = cell_as_int(until) - w.t_us;
      const Cell job = c[ix(cols::dwells::job_id)];
      if (const auto lk = look_of_job_.find(job); lk != look_of_job_.end()) {
        w.running = looks_[lk->second].end > t;
        w.kind = wedge_kind(looks_[lk->second]);
      } else if (running_at_end_ && running_at_end_->job == job) {
        w.running = open != nullptr;
        w.kind = running_at_end_->kind;
      }
      out.wedges.push_back(w);
    }
    if (running_job) {  // every started dwell of the running look (13.3b.4 running.dwells): they follow its start
      const auto [job, start] = *running_job;
      for (std::size_t i = end; i > 0 && dwell_start_[i - 1] >= start; --i) {
        const Cell* c = dw.row(dwells_by_start_[i - 1]);
        if (c[ix(cols::dwells::job_id)] != job) continue;
        b.running.dwells.push_back(DwellAim{dwell_start_[i - 1], cell_as_float(c[ix(cols::dwells::r_hat_m)]),
                                            cell_as_float(c[ix(cols::dwells::b_hat_rad)]),
                                            cell_as_float(c[ix(cols::dwells::e_hat_rad)])});
      }
      std::reverse(b.running.dwells.begin(), b.running.dwells.end());
    }
  } else {
    // Without dwells.csv, draw one wedge per started look that has an aim.
    std::vector<Wedge> all;
    for (const Look& l : looks_) {
      if (l.start == kNoTimeUs || l.start > t) continue;
      const Cell* c = stores_[Ring::LOOK].row(l.row);
      if (cell_empty(c[ix(cols::looks::aim_r_m)])) continue;
      const Cell at = c[ix(cols::looks::aim_t_us)];
      all.push_back(Wedge{cell_empty(at) ? l.start + rs_.t_sw_us : cell_as_int(at), cell_as_float(c[ix(cols::looks::aim_r_m)]),
                          cell_as_float(c[ix(cols::looks::aim_b_rad)]), cell_as_float(c[ix(cols::looks::aim_e_rad)]),
                          l.end > t, wedge_kind(l), l.dwell});
    }
    std::stable_sort(all.begin(), all.end(), [](const Wedge& a, const Wedge& w) { return a.t_us < w.t_us; });
    out.wedges.assign(all.end() - static_cast<std::ptrdiff_t>(std::min(all.size(), n)), all.end());
    if (run && !all.empty() && all.back().running) {
      const Wedge& w = all.back();
      b.running.dwells.push_back(DwellAim{w.t_us, w.r_hat_m, w.b_hat_rad, w.e_hat_rad});
    }
  }

  // Live targets with their last grid sample at or before t, TargetId ascending.
  out.truth.clear();
  for (const TargetInfo& g : targets_) {
    if (!alive_target(g, t) || g.truth_rows.empty()) continue;
    const auto it = std::upper_bound(g.truth_rows.begin(), g.truth_rows.end(), t, [this](Time v, std::size_t r) {
      return v < cell_as_int(truth_.row(r)[ix(cols::truth::t_us)]);
    });
    if (it == g.truth_rows.begin()) continue;
    TruthRow tr;
    std::copy_n(truth_.row(*(it - 1)), tr.cells.size(), tr.cells.begin());
    tr.t_in_us = g.t_in;
    // Use PRE before coverage entry, OPEN until t_evt_us, then the final state from targets.csv.
    if (g.t_in == kNoTimeUs || t < g.t_in) {
      tr.state = TargetEvalState::PRE;
    } else if (g.t_evt != kNoTimeUs && t >= g.t_evt) {
      tr.state = g.final_state;
      tr.cause = g.cause;
    } else {
      tr.state = TargetEvalState::OPEN;
    }
    out.truth.push_back(tr);
  }

  // Counters: deadline misses, WARN_COUNT per class and the plug-in counters so far.
  // Count WARNING events up to the replay time. At the run end, use the summary totals if available
  // to include warning classes omitted at lower log levels.
  Counters& cnt = out.counters;
  cnt.counts.clear();
  cnt.plugin_counters.clear();
  cnt.warnings.clear();
  cnt.deadline_misses = static_cast<std::int64_t>(
      std::upper_bound(deadline_miss_times_.begin(), deadline_miss_times_.end(), t) - deadline_miss_times_.begin());
  if (has_final_warnings_ && t >= final_time_) {
    cnt.warnings = final_warnings_;
  } else {
    for (const WarnEvent& w : warnings_) {
      if (w.t > t) break;
      auto it = std::find_if(cnt.warnings.begin(), cnt.warnings.end(),
                             [&w](const CounterRow& r) { return r.name == w.code; });
      if (it == cnt.warnings.end()) cnt.warnings.push_back(CounterRow{w.code, 1});
      else ++it->value;
    }
  }
  for (const PluginCount& p : plugin_counts_) {   // PLUGIN_COUNT rows: the run totals after finalize
    if (p.t <= t) cnt.plugin_counters.push_back(p.row);
  }
}

ReplayConditions ReplayIndex::conditions_at(Time t) const {
  ReplayConditions c;
  const bool l3 = folder_.level == log::LogLevel::L3;
  for (const TrackInfo& k : tracks_) {
    if (t < k.t_create || t >= k.t_end) continue;
    const TrackLog& g = log_of(k.id);
    const std::size_t p = last_end_at_or_before(g.posterior, t);
    bool equal = p < g.posterior.size();
    if (equal && !opportunistic_off_) {
      if (!l3) {
        equal = false;  // no TRACK_UPDATE events below L3: an opportunistic update cannot be ruled out
      } else {
        const std::size_t d = last_end_at_or_before(g.done, t);
        const Time last_own = looks_[g.done[d]].end;
        for (const Time u : k.opportunistic) equal = equal && !(u > last_own && u <= t);
      }
    }
    if (!equal) c.posterior_unequal.push_back(k.id);
  }
  pending_b_.stab(t, pending_iv_, [&](std::size_t i) {
    const JobId job = looks_[i].job;
    bool equal = l3;
    if (const auto it = job_updates_.find(job); equal && it != job_updates_.end()) {
      for (const Time u : it->second) equal = equal && u <= t;
    }
    if (!equal) c.job_unequal.push_back(job);
  });
  for (const OpenJob& o : open_jobs_) {   // equal where an event gives the dwell count
    if (t < o.t_req || t >= o.end) continue;
    JobRow j = job_row(o);
    apply_job_times(j, t);
    if (j.k == 0) c.job_unequal.push_back(o.job);
  }
  std::sort(c.job_unequal.begin(), c.job_unequal.end());
  c.wedges_equal = folder_.csv[fid::kDwells].has_value();
  c.truth_equal = folder_.csv[fid::kTruth].has_value();
  return c;
}

}  // namespace sim::gui::replay
