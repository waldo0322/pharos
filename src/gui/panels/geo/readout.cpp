// SPDX-License-Identifier: MIT
#include "gui/panels/geo/readout.hpp"

#include <algorithm>
#include <array>
#include <optional>

#include "gui/display/cell_text.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/tables/track_status.hpp"

namespace sim::gui::geoview {

namespace {

std::string position_text(const Vec<3>& p) {
  constexpr std::array names{"East ", "North ", "Up "};
  std::string s;
  for (int i = 0; i < 3; ++i) {
    if (i > 0) s += " · ";
    s += names[i];
    s += decimal_text(p.v[i] / 1000., 3) + " km";
  }
  return s;
}

// Display-only ENU position: the note with the mark and EQ ID, and the copy lines of 13.4.4 ("<value><TAB><EQ ID>").
void display_position(const Vec<3>& p, std::string_view eq, const Strings& str, Readout& out) {
  out.note = str.fmt("geo.readout.display_position",
                     {{"pos", position_text(p)}, {"mark", display::display_mark(str)}, {"eq", eq}});
  constexpr std::array<std::string_view, 3> kNames{"p_e_m", "p_n_m", "p_u_m"};
  for (int i = 0; i < 3; ++i) {
    out.copy += kNames[static_cast<std::size_t>(i)];
    out.copy += '\t';
    out.copy += display::display_copy_text(p.v[i], eq);
    out.copy += '\n';
  }
}

void track_readout(const TrackMark& m, const ViewModel& vm, const Strings& str, Readout& out) {
  const RecordStores* st = vm.stores;
  if (m.ended) {
    const EndedTrackRow& er = vm.ended[m.row];
    const std::string_view reason = st != nullptr && !cell_empty(er.reason) ? st->strings.text(er.reason) : "";
    out.title = str.fmt("geo.readout.ended", {{"id", std::to_string(m.id)},
        {"ending", "Track ended"}, {"reason", track_end_reason(reason)}});

  } else {
    out.title = str.fmt("geo.readout.track", {{"id", std::to_string(m.id)}, {"status", str.tr(track_status_key(m.glyph))}});
    display_position(m.pred.p_d, "EQ-13-024", str, out);
  }
  if (st == nullptr) return;
  const RecordStore& looks = (*st)[Ring::LOOK];
  std::optional<std::size_t> row;
  if (m.look_row != kNoRow && m.look_row < looks.size()) {
    row = m.look_row;
  } else {
    row = newest_look_row(looks, m.id, std::max<Time>(vm.t_disp_us, 0), false);
  }
  if (!row) return;
  out.copy.clear();  // a record row exists: copy its exact values instead of the display-only position
  out.record_row = std::pair{Ring::LOOK, looks.seq(*row)};
  append_record(Ring::LOOK, looks.row(*row), st->strings, vm.truth_shown, out);
}

void truth_readout(const TruthMark& m, const ViewModel& vm, const Strings& str, Readout& out) {
  out.truth = true;
  out.title = str.fmt("geo.readout.target", {{"id", target_label(vm.rs, m.target_id)}});
  const GuiParams& g = vm.gui != nullptr ? *vm.gui : vm.rs->gui;
  if (g.truth_extrapolate) display_position(m.p_enu, "EQ-13-028", str, out);
  if (vm.stores == nullptr || m.row >= vm.truth.size()) return;
  out.copy.clear();
  append_record(Ring::TRUTH, vm.truth[m.row].cells.data(), vm.stores->strings, vm.truth_shown, out);
}

// Adds the length of the dwell after its end, or last. The copied text stays that of the record.
void add_dwell_length(const WedgeItem& w, Readout& out) {
  if (w.dwell_us <= 0) return;
  auto at = std::find_if(out.lines.begin(), out.lines.end(), [](const ReadoutLine& l) { return l.name == "end_us"; });
  if (at != out.lines.end()) ++at;
  out.lines.insert(at, ReadoutLine{"dwell_us", std::to_string(w.dwell_us), true, "µs"});
}

void wedge_readout(const WedgeItem& w, const ViewModel& vm, const Strings& str, Readout& out) {
  const std::string kind = w.kind ? variant_cell(to_token(*w.kind)) : std::string("—");
  if (w.dwell_row != kNoRow && vm.stores != nullptr) {
    const auto* dwell = (*vm.stores)[Ring::DWELL].row(w.dwell_row);
    const auto& start = dwell[display::column_index(Ring::DWELL, "look_start_us")];
    out.title = cell_empty(start) ? str.fmt("geo.readout.dwell", {{"t", time_readout(w.t_us)}, {"kind", kind}}) :
        str.fmt("geo.readout.look", {{"t", time_readout(cell_as_int(start))}, {"kind", kind}});
    out.record_row = std::pair{Ring::DWELL, (*vm.stores)[Ring::DWELL].seq(w.dwell_row)};
    append_record(Ring::DWELL, (*vm.stores)[Ring::DWELL].row(w.dwell_row), vm.stores->strings, vm.truth_shown, out);
    add_dwell_length(w, out);
    return;
  }
  // No dwells.csv row: a started dwell of the running look, or a finished look of a recording below L3.
  out.title = str.fmt(w.running ? "geo.readout.running_dwell" : "geo.readout.dwell",
                      {{"t", time_readout(w.t_us)}, {"kind", kind}});
  if (w.running && vm.beam && vm.beam->has_running) {
    const auto& job = vm.beam->running.job;
    if (job.id) out.lines.push_back({"job_id", std::to_string(job.id), true, ""});
    out.lines.push_back({"k", std::to_string(job.k), true, ""});
    if (const Time dwell = job_dwell_us(job, vm.rs->t_sw_us); dwell > 0)
      out.lines.push_back({"dwell_us", std::to_string(dwell), true, "µs"});
    out.lines.push_back({"task_kind", std::string(to_token(job.kind)), true, ""});
    const auto& look = vm.beam->running;
    const Time start = look.first_dwell_us >= 0 ? look.first_dwell_us :
        look.dwells.empty() ? kNoTimeUs : look.dwells.front().start_us;
    if (start >= 0) {
      out.title = str.fmt("geo.readout.look", {{"t", time_readout(start)}, {"kind", kind}});
      out.lines.push_back({"look_start_us", std::to_string(start), true, "µs"});
    }
  }
  out.lines.push_back(ReadoutLine{"start_us", std::to_string(w.t_us), true, "µs"});
  out.lines.push_back(ReadoutLine{"b_hat_rad", display::shortest_text(w.b_hat_rad), true, "rad"});
  out.lines.push_back(ReadoutLine{"e_hat_rad", display::shortest_text(w.e_hat_rad), true, "rad"});
  out.lines.push_back(ReadoutLine{"r_hat_m", display::shortest_text(w.r_hat_m), true, "m"});
  finish_copy(out);
  if (!w.running) add_dwell_length(w, out);
}

}  // namespace

void append_record(Ring r, const Cell* row, const StringTable& strings, bool truth_shown, Readout& out) {
  const std::span<const display::ColumnInfo> cols = display::ring_columns(r);
  const std::string_view formats = kRingColumnTypes[ring_index(r)];
  for (std::size_t i = 0; i < cols.size(); ++i) {
    if (truth_column(r, static_cast<int>(i))) {
      if (!truth_shown) continue;
      out.truth = true;
    }
    const display::CellText t = display::cell_exact_text(row[i], formats[i], strings);
    out.lines.push_back(ReadoutLine{std::string(cols[i].name), t.text, t.copyable, cols[i].quantity == display::Quantity::PROBABILITY ? "prob." : cols[i].unit, truth_column(r, static_cast<int>(i))});
  }
  finish_copy(out);
}

void finish_copy(Readout& out) {
  if (out.lines.empty()) return;
  out.copy.clear();
  for (const ReadoutLine& l : out.lines) {
    if (!l.copyable) continue;  // a string index that has not arrived cannot be copied (13.3b.6)
    out.copy += l.name;
    out.copy += '\t';
    out.copy += l.value;
    out.copy += '\n';
  }
}

Readout make_readout(const PickTarget& hit, const ViewModel& vm, const GeoScene& scene, const Strings& str) {
  Readout out;
  switch (hit.kind) {
    case PickKind::TRACK:
      if (hit.index < scene.tracks.size()) track_readout(scene.tracks[hit.index], vm, str, out);
      break;
    case PickKind::TRUTH:
      if (hit.index < scene.truth.size() && vm.truth_shown) truth_readout(scene.truth[hit.index], vm, str, out);
      break;
    case PickKind::DETECTION:
      if (hit.index < scene.detections.size() && vm.stores != nullptr) {
        const Cell* r = (*vm.stores)[Ring::DET].row(scene.detections[hit.index].row);
        out.title = str.fmt("geo.readout.detection", {{"id", display::cell_exact_text(r[col::kDetId], 'U',
                                                                                         vm.stores->strings).text}});
        out.record_row = std::pair{Ring::DET, (*vm.stores)[Ring::DET].seq(scene.detections[hit.index].row)};
        append_record(Ring::DET, r, vm.stores->strings, vm.truth_shown, out);
      }
      break;
    case PickKind::WEDGE:
      if (hit.index < scene.wedges.size()) wedge_readout(scene.wedges[hit.index], vm, str, out);
      break;
  }
  return out;
}

}  // namespace sim::gui::geoview
