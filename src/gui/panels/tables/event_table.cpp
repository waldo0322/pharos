// SPDX-License-Identifier: MIT
#include "gui/panels/tables/event_table.hpp"
#include "gui/model/display_text.hpp"
#include "gui/model/strings.hpp"

#include <algorithm>
#include <utility>

#include "core/records/log_codes.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/panels/tables/table_common.hpp"

namespace sim::gui::tables {

namespace {

using display::Quantity;

constexpr ArgKind kCount{Quantity::COUNT, ""};
constexpr ArgKind kPlain{Quantity::PLAIN, ""};
constexpr ArgKind kTime{Quantity::TIME, "µs"};
constexpr ArgKind kDuration{Quantity::DURATION, "µs"};
constexpr ArgKind kRange{Quantity::RANGE, "m"};
constexpr ArgKind kAngle{Quantity::ANGLE, "rad"};
constexpr ArgKind kProb{Quantity::PROBABILITY, ""};

// i1, i2, f1, f2, f3 of one event (CH12 12.3.2 filled columns).
struct ArgRow {
  std::string_view event;
  std::array<ArgKind, 5> args;
};

constexpr std::array<ArgRow, 20> kArgs{{
    {"BLOCK_START", {kCount, kTime, kPlain, kPlain, kPlain}},
    {"CLAMP_MIN_REVISIT", {kTime, kTime, kPlain, kPlain, kPlain}},
    {"COVERAGE_EXIT", {kCount, kCount, kRange, kAngle, kAngle}},
    {"CUE", {kCount, kCount, kRange, kAngle, kAngle}},
    {"DEADLINE_MISS", {kDuration, kTime, kPlain, kPlain, kPlain}},
    {"DECISION_REPORT", {kCount, kDuration, kPlain, kPlain, kPlain}},
    {"JOB_DISCARD", {kTime, kCount, kPlain, kPlain, kPlain}},
    {"JOB_RELEASE", {kTime, kCount, kPlain, kPlain, kPlain}},
    {"JOB_REQUEST", {kTime, kTime, kPlain, kPlain, kPlain}},
    {"JOB_UPDATE", {kTime, kTime, kPlain, kPlain, kPlain}},
    {"LOOK_END", {kTime, kDuration, kPlain, kPlain, kPlain}},
    {"LOOK_START", {kCount, kTime, kPlain, kPlain, kPlain}},
    {"PDEST_UPDATE", {kCount, kCount, ArgKind{Quantity::DECIBEL, "dB"}, ArgKind{Quantity::DECIBEL, "dB"}, kPlain}},
    {"RELOOK_ADVANCE", {kTime, kTime, kPlain, kPlain, kPlain}},
    {"STOP_START", {kTime, kCount, kPlain, kPlain, kPlain}},
    {"TRACK_CONFIRM", {kCount, kCount, kProb, kPlain, kPlain}},
    {"TRACK_DELETE", {kCount, kCount, kProb, ArgKind{Quantity::POSITION, "m"}, ArgKind{Quantity::BEAMWIDTHS, ""}}},
    {"TRACK_UPDATE", {kCount, kTime, kPlain, kPlain, kPlain}},
    {"TRUTH_SPAWN", {kCount, kCount, ArgKind{Quantity::PLAIN, "m\xC2\xB2"}, kPlain, kPlain}},
    {"WARNING", {kCount, kCount, kPlain, kPlain, kPlain}},
}};

constexpr bool args_sorted() noexcept {
  for (std::size_t i = 1; i < kArgs.size(); ++i) {
    if (!(kArgs[i - 1].event < kArgs[i].event)) return false;
  }
  return true;
}
static_assert(args_sorted(), "kArgs must be sorted by event name");

constexpr int arg_slot(int column) noexcept {
  switch (column) {
    case kEvI1: return 0;
    case kEvI2: return 1;
    case kEvF1: return 2;
    case kEvF2: return 3;
    case kEvF3: return 4;
    default: return -1;
  }
}

std::string_view string_cell(const Cell* row, int c, const StringTable& s) noexcept {
  const Cell v = row[c];
  return cell_empty(v) ? std::string_view() : s.text(v);
}

bool string_known(const Cell* row, int c, const StringTable& s) noexcept {
  const Cell v = row[c];
  return cell_empty(v) || s.has(v);
}

const display::ColumnInfo& event_column(int c) noexcept { return display::ring_columns(Ring::EVENT)[static_cast<std::size_t>(c)]; }

}  // namespace

int event_min_level(std::string_view event, std::string_view code) noexcept {
  namespace rec = sim::core::records;
  const std::optional<rec::Event> e = rec::find_event(event);
  if (!e) return 1;
  if (*e == rec::Event::WARNING) {
    if (const std::optional<std::size_t> w = rec::find_warn_class(code)) return rec::kWarnClasses[*w].min_level;
  }
  return rec::event_info(*e).min_level;
}

int console_level_number(ConsoleLevel l) noexcept {
  switch (l) {
    case ConsoleLevel::L1: return 1;
    case ConsoleLevel::L2: return 2;
    case ConsoleLevel::L3: return 3;
  }
  return 2;
}

ArgKind event_arg_kind(std::string_view event, std::string_view code, int column) noexcept {
  const int slot = arg_slot(column);
  if (slot < 0) return kPlain;
  const ArgKind fallback = slot < 2 ? kCount : kPlain;
  if (event == "WARNING") {
    // 12.3.2: W-SAMEBIN carries the dwell start (µs) and the bin number, W-POINTRMIN the prediction time t_p (µs),
    // W-POINTFOV the predicted bearing and elevation (rad, BE); the other classes leave the arguments empty.
    if (code == "W-SAMEBIN" && slot == 0) return kTime;
    if (code == "W-POINTRMIN" && slot == 0) return kTime;
    if (code == "W-POINTFOV" && (slot == 2 || slot == 3)) return kAngle;
    return fallback;
  }
  const auto it = std::lower_bound(kArgs.begin(), kArgs.end(), event,
                                   [](const ArgRow& r, std::string_view v) { return r.event < v; });
  if (it == kArgs.end() || it->event != event) return fallback;
  return it->args[static_cast<std::size_t>(slot)];
}

EventView event_view_of(const ViewModel& vm) noexcept {
  EventView v;
  v.truth_shown = vm.truth_shown;
  v.replay = vm.source == ViewSource::REPLAY;
  const GuiParams* g = vm.gui != nullptr ? vm.gui : (vm.rs != nullptr ? &vm.rs->gui : nullptr);
  v.console_level = g != nullptr ? console_level_number(g->console_level) : 2;
  return v;
}

EventRowView event_row_view(const Cell* row, const StringTable& strings, const EventView& view) noexcept {
  const std::string_view event = string_cell(row, kEvEvent, strings);
  const std::string_view code = string_cell(row, kEvCode, strings);
  if (!view.replay && event_min_level(event, code) > view.console_level) return EventRowView{false, 0};
  if (view.truth_shown) return EventRowView{};
  // Operator view: a row whose event, source or class string has not arrived yet cannot be judged, so it stays
  // hidden until it can (13.3b.6 strings arrive with the next snapshot).
  if (!string_known(row, kEvEvent, strings) || !string_known(row, kEvSource, strings) ||
      !string_known(row, kEvCode, strings)) {
    return EventRowView{false, 0};
  }
  return operator_view_event(event, string_cell(row, kEvSource, strings), code);
}

bool event_passes(const Cell* row, const EventRowView& rv, const StringTable& strings, const EventFilter& f) noexcept {
  if (!rv.visible) return false;
  const auto shown = [&](int c) { return !rv.blanked(c) && !cell_empty(row[c]); };
  if (!f.event.empty() && string_cell(row, kEvEvent, strings) != f.event) return false;
  if (!f.source.empty() && string_cell(row, kEvSource, strings) != f.source) return false;
  if (f.track && !(shown(kEvTrack) && cell_as_int(row[kEvTrack]) == *f.track)) return false;
  if (f.job && !(shown(kEvJob) && row[kEvJob] == *f.job)) return false;
  if (!f.code.empty() && (!shown(kEvCode) || string_cell(row,kEvCode,strings) != f.code)) return false;
  if (f.cls != EventFilter::Class::ALL) {
    const std::string_view code = shown(kEvCode) ? string_cell(row, kEvCode, strings) : std::string_view();
    switch (f.cls) {
      case EventFilter::Class::ANY_WARNING: if (!code.starts_with("W-")) return false; break;
      case EventFilter::Class::ANY_ERROR: if (!code.starts_with("E-")) return false; break;
      case EventFilter::Class::ONE: if (code.empty() || code != f.code) return false; break;
      case EventFilter::Class::ALL: break;
    }
  }
  if (!f.text.empty()) {
    const bool separation = shown(kEvCode) && string_cell(row, kEvCode, strings) == "W-MINSEP";
    bool hit = separation && contains_ascii_nocase(Strings{}.tr("finding.separation_event"), f.text);
    for (int c : {kEvEvent, kEvSource, kEvReason, kEvCode, kEvTag}) {
      if (shown(c) && contains_ascii_nocase(string_cell(row, c, strings), f.text)) {
        hit = true;
        break;
      }
    }
    if (!hit) {
      for (int c : {kEvEvent, kEvSource, kEvCode}) {
        if (shown(c) && contains_ascii_nocase(event_display_name(string_cell(row, c, strings)), f.text)) {
          hit = true;
          break;
        }
      }
    }
    if (!hit && shown(kEvEvent)) {
      const auto event = string_cell(row, kEvEvent, strings);
      // Match the displayed event words without allocating for each row.
      for (std::size_t pos = 0; pos + f.text.size() <= event.size() && !hit; ++pos) {
        hit = true;
        for (std::size_t i = 0; i < f.text.size(); ++i) {
          char a = event[pos+i], b = f.text[i];
          if (a == '_') a = ' ';
          if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + ('a'-'A'));
          if (b >= 'A' && b <= 'Z') b = static_cast<char>(b + ('a'-'A'));
          if (a != b) { hit = false; break; }
        }
      }
    }
    if (!hit) return false;
  }
  return true;
}

std::string event_cell_text(const Cell* row, int c, const EventRowView& rv, const StringTable& strings) {
  if (c < 0 || c >= kEventColumns || rv.blanked(c)) return {};
  const display::ColumnInfo& col = event_column(c);
  if (c == kEvTime && !cell_empty(row[c])) {
    const auto time = time_readout(cell_as_int(row[c]));
    return time.substr(0, time.size() - 2);
  }
  if (c == kEvQclass && !cell_empty(row[c])) {
    // Processing order from core/event_queue.hpp, kEventKinds.
    constexpr std::array names{"Unavailable", "Target lifetime", "Look completion", "Evaluation",
        "Policy notifications", "Track creation and confirmation", "Boundaries and timers", "Job release and expiry",
        "Dwell start", "Scenario end"};
    const auto order = cell_as_int(row[c]);
    return order >= 1 && order < static_cast<std::int64_t>(names.size()) ? names[order] : "Unavailable";
  }
  if (arg_slot(c) < 0) return display::cell_screen_text(row[c], col, strings);
  const ArgKind k = event_arg_kind(string_cell(row, kEvEvent, strings), string_cell(row, kEvCode, strings), c);
  if (k.quantity == Quantity::TIME && !cell_empty(row[c])) return time_readout(cell_as_int(row[c]));
  if (k.quantity == Quantity::PROBABILITY && !cell_empty(row[c]))
    return probability_text(cell_as_float(row[c]));
  std::string s = display::cell_screen_text(row[c], col, k.quantity, strings);
  const std::string_view unit = display::display_unit(k.quantity, k.record_unit);
  if (!s.empty() && !unit.empty()) {
    s += ' ';
    s += unit;
  }
  return s;
}

display::CellText event_cell_copy(const Cell* row, int c, const EventRowView& rv, const StringTable& strings) {
  if (c < 0 || c >= kEventColumns || rv.blanked(c)) return {};
  return display::cell_exact_text(row[c], event_column(c).format, strings);
}

std::string_view event_argument_unit(int col, std::string_view event) {
  if (col != kEvI1 && col != kEvI2) return {};
  if (event == "DEADLINE_MISS" || event == "JOB_REQUEST") return "µs";
  if (event == "JOB_RELEASE") return col == kEvI1 ? "µs" : "dwells";
  if (event == "LOOK_START") return col == kEvI1 ? "dwells" : "µs";
  if (event == "BLOCK_START" && col == kEvI2) return "µs";
  return {};
}

std::string event_display_name(std::string_view token) {
  if (token == "LOOK_START") return "Look started";
  if (token == "LOOK_END") return "Look finished";
  if (const auto value = variant_text(token); value.recognized) return value.name;
  std::string name(token);
  for (std::size_t i = 0; i < name.size(); ++i) {
    char& c = name[i];
    if (c == '_') c = ' ';
    else if (i && c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a'-'A'));
  }
  return name;
}

std::string event_column_head(int c, std::string_view event, std::string_view code) {
  static constexpr std::array<const char*, kEventColumns> headers{
    "Run", "Time (s)", "Event", "Category", "Reported by", "Target", "Track ID", "Job ID", "Detection ID",
    "Reason", "Issue code", "Integer 1", "Integer 2", "Value 1", "Value 2", "Value 3", "Tag"};
  if (c == kEventColumns) return "Event number";
  if (c == kEvTag) {
    if (event == "TRUTH_SPAWN") return "Class";
    if (event == "TRACK_CONFIRM") return "Confirmation";
    if (event == "RUN_START") return "Scenario ID";
    if (event == "JOB_REQUEST" || event == "JOB_RELEASE" || event == "LOOK_START") return "Job kind";
    if (event == "TRACK_UPDATE") return "Gating mode";
    if (event == "DECISION_REPORT") return "Decision";
    if (event == "PLUGIN_COUNT") return "Counter";
  }
  const int slot = arg_slot(c);
  if (slot >= 0) {
    struct Arguments { std::string_view event; std::array<const char*, 5> labels; };
    static constexpr Arguments arguments[]{
        {"BLOCK_START", {"Search block", "Reserved until"}},
        {"BLOCK_END", {"Search block"}},
        {"CLAMP_MIN_REVISIT", {"Requested release", "Adjusted release"}},
        {"COVERAGE_EXIT", {nullptr, nullptr, "Predicted range", "Predicted bearing", "Predicted elevation"}},
        {"CUE", {"Cue sequence", nullptr, "Measured range", "Measured bearing", "Measured elevation"}},
        {"TRACK_INIT", {"Cue sequence"}},
        {"TRACK_ADMISSION", {"Admission policy index", "Admission time limit"}},
        {"TRACK_CONFIRM", {nullptr, nullptr, "Existence probability"}},
        {"TRACK_DELETE", {"Consecutive looks without detection", nullptr, "Existence probability", "Range uncertainty", "Angular uncertainty"}},
        {"DEADLINE_MISS", {"Lateness", "Deadline"}},
        {"JOB_REQUEST", {"Release", "Deadline"}},
        {"JOB_UPDATE", {"Revised release", "Revised deadline"}},
        {"JOB_RELEASE", {"Deadline", "Dwells per look"}},
        {"JOB_DISCARD", {"Deadline"}},
        {"LOOK_START", {"Dwells per look", "First dwell start"}},
        {"LOOK_END", {"Look start", "Lateness"}},
        {"PLUGIN_ERROR", {"Policy index"}},
        {"PLUGIN_COUNT", {"Policy index", nullptr, "Counter total"}},
        {"TRACK_REJECT", {"Policy index"}},
        {"TRACK_SHED", {"Policy index"}},
        {"PLAN_REJECT", {"Policy index"}},
        {"PLAN_SUBMIT", {"Policy index", "Plan entries"}},
        {"PLUGIN_TIMER", {"Policy index", "Timer tag"}},
        {"SCENARIO_END", {"Live targets", "Live tracks"}},
        {"STOP_START", {"Suspension end"}},
        {"DECISION_REPORT", {"Policy index", "Worst-case decision time"}},
        {"RELOOK_ADVANCE", {"Previous release", "New release"}},
        {"FRAME_BOUNDARY", {"Search frame"}},
        {"TRACK_UPDATE", {"Other-job detection", "Estimate time", "Squared discrepancy", "Gate score"}},
        {"TRUTH_SPAWN", {nullptr, nullptr, "Mean radar cross section"}},
        {"PDEST_UPDATE", {"Window samples", "Fit iterations", "Reference SNR", "Lower SNR bound"}},
        {"W-SAMEBIN", {"Dwell start", "Range bin"}},
        {"W-POINTRMIN", {"Prediction time"}},
        {"W-POINTFOV", {nullptr, nullptr, "Predicted bearing", "Predicted elevation"}},
        {"W-PLG", {"Policy index", "API status"}},
    };
    const auto kind = event == "WARNING" ? code : event;
    for (const auto& row : arguments)
      if (row.event == kind && row.labels[slot]) return row.labels[slot];
  }
  return headers.at(static_cast<std::size_t>(c));
}

std::vector<std::pair<std::string_view, std::string>> event_dump_row(const Cell* row, const EventRowView& rv,
                                                                    const StringTable& strings) {
  std::vector<std::pair<std::string_view, std::string>> out;
  out.reserve(kEventColumns);
  for (int c = 0; c < kEventColumns; ++c) out.emplace_back(event_column(c).name, event_cell_copy(row, c, rv, strings).text);
  return out;
}

void EventIndex::clear() {
  entries_.clear();
  front_ = 0;
  names_.clear();
  codes_.clear();
  store_ = nullptr;
  last_seq_ = 0;
  received_ = 0;
  first_seq_ = 0;
  built_ = false;
}

void EventIndex::add_choice(std::vector<std::string>& set, std::string_view v) {
  if (v.empty()) return;
  const auto it = std::lower_bound(set.begin(), set.end(), v, [](const std::string& a, std::string_view b) { return a < b; });
  if (it == set.end() || *it != v) set.emplace(it, v);
}

void EventIndex::update(const RecordStore& events, const StringTable& strings, const EventView& view, const EventFilter& f) {
  const bool restarted = store_ != &events || events.received() < received_ || events.last_seq() < last_seq_ ||
                         (events.size() > 0 && events.seq(0) < first_seq_);
  if (restarted || !built_ || !(view == view_) || !(f == filter_)) {
    clear();
    store_ = &events;
    view_ = view;
    filter_ = f;
    built_ = true;
  }
  if (events.size() > 0) {  // rows the store dropped at its cap leave from the front
    const std::uint64_t s0 = events.seq(0);
    while (front_ < entries_.size() && entries_[front_].seq < s0) ++front_;
    if (front_ > 4096 && front_ * 2 > entries_.size()) {
      entries_.erase(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(front_));
      front_ = 0;
    }
  }
  for (std::size_t i = first_row_after(events, last_seq_); i < events.size(); ++i) {
    const Cell* row = events.row(i);
    const EventRowView rv = event_row_view(row, strings, view_);
    if (!rv.visible) continue;
    add_choice(names_, string_cell(row, kEvEvent, strings));
    if (!rv.blanked(kEvCode)) add_choice(codes_, string_cell(row, kEvCode, strings));
    if (event_passes(row, rv, strings, filter_)) entries_.push_back(Entry{events.seq(i), rv.blank});
  }
  last_seq_ = events.last_seq();
  received_ = events.received();
  if (events.size() > 0) first_seq_ = events.seq(0);
}

std::size_t EventIndex::first_at_or_after(const RecordStore& events, Time t) const noexcept {
  // events.csv rows are written in time order (CH12 12.3.1), so t_us does not decrease along the list.
  std::size_t lo = 0;
  std::size_t hi = size();
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    const std::optional<std::size_t> i = find_row(events, entry(mid).seq);
    const Time tm = i ? cell_as_int(events.row(*i)[kEvTime]) : t;
    if (tm < t) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

std::optional<std::size_t> EventIndex::position_of(std::uint64_t seq) const noexcept {
  const auto first = entries_.begin() + static_cast<std::ptrdiff_t>(front_);
  const auto it = std::lower_bound(first, entries_.end(), seq, [](const Entry& e, std::uint64_t v) { return e.seq < v; });
  if (it == entries_.end() || it->seq != seq) return std::nullopt;
  return static_cast<std::size_t>(it - first);
}

}  // namespace sim::gui::tables
