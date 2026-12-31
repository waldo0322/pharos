// SPDX-License-Identifier: MIT
#include "gui/panels/runctl/run_control_model.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "gui/display/display_labels.hpp"
#include "gui/display/input_parse.hpp"
#include "gui/display/number_text.hpp"
#include "gui/model/display_text.hpp"
#include "gui/panels/runctl/run_folder.hpp"

namespace sim::gui::runctl {

namespace {

using Choice = UserEventArgs::StartChoice;

std::string_view reject_token(RejectRule r) noexcept {
  switch (r) {
    case RejectRule::NONE: return "NONE";
    case RejectRule::OUTPUT_EXISTS: return "OUTPUT_EXISTS";
    case RejectRule::PATH: return "PATH";
    case RejectRule::CFG: return "CFG";
  }
  return "NONE";
}

std::string seconds(Time t_us) { return time_readout(t_us); }


Row value_row(Field field, std::string label, std::string text, std::string exact, bool wrap = false) {
  Row r;
  r.field = field;
  r.label = std::move(label);
  r.text = std::move(text);
  r.exact = std::move(exact);
  r.wrap = wrap;
  return r;
}

Row note_row(Field field, std::string label, std::string text, bool wrap = false) {
  Row r = value_row(field, std::move(label), std::move(text), {}, wrap);
  r.muted = true;
  return r;
}

bool live_run(const RunControlFacts& f) noexcept { return f.source == ViewSource::LIVE && f.head != nullptr; }

bool engine_working(GuiState s) noexcept {
  return s == GuiState::STARTING || s == GuiState::RUNNING || s == GuiState::PAUSED || s == GuiState::STEPPING;
}

std::pair<std::string, std::string> folder_text(std::string_view root, const RunControlFacts& f) {
  return sim::gui::runctl::folder_text(root, f.config_hash, f.scenario_id, f.master_seed, f.run_index);
}

}  // namespace

bool control_enabled(Control c, const RunControlFacts& f) noexcept {
  const GuiState s = f.state;
  switch (c) {
    case Control::SEED:
    case Control::RUN_INDEX: return can_edit_seed(s) && !f.scenario_id.empty();
    case Control::OUT_ROOT: return can_edit_out_root(s);
    case Control::START: return GuiFsm::defined(s, GuiEvent::START);
    case Control::PAUSE_RESUME:
      return GuiFsm::defined(s, s == GuiState::PAUSED ? GuiEvent::RESUME : GuiEvent::PAUSE);
    case Control::STEP_LOOK:
    case Control::STEP_TRACK_LOOK: return GuiFsm::defined(s, GuiEvent::STEP_LOOK);
    case Control::STEP_SELECTED_TRACK: return GuiFsm::defined(s, GuiEvent::STEP_LOOK) && f.n_selected == 1;
    case Control::STEP_EVENT: return GuiFsm::defined(s, GuiEvent::STEP_EVENT);
    case Control::STOP: return GuiFsm::defined(s, GuiEvent::STOP);
    case Control::SPEED: return can_change_speed(s);
  }
  return false;
}

std::optional<Intent> press(Control c, const RunControlFacts& f) {
  if (!control_enabled(c, f)) return std::nullopt;
  Intent in;
  in.kind = Intent::Kind::RAISE;
  switch (c) {
    case Control::START: in.event = GuiEvent::START; break;
    case Control::PAUSE_RESUME: in.event = f.state == GuiState::PAUSED ? GuiEvent::RESUME : GuiEvent::PAUSE; break;
    case Control::STEP_LOOK:
      in.event = GuiEvent::STEP_LOOK;
      in.args.filter = StepFilter::ANY;
      break;
    case Control::STEP_TRACK_LOOK:
      in.event = GuiEvent::STEP_LOOK;
      in.args.filter = StepFilter::TRACK;
      break;
    case Control::STEP_SELECTED_TRACK:
      in.event = GuiEvent::STEP_LOOK;
      in.args.filter = StepFilter::TRACK_ID;
      in.args.track = f.selected_track;
      break;
    case Control::STEP_EVENT: in.event = GuiEvent::STEP_EVENT; break;
    case Control::STOP:
      in.event = GuiEvent::STOP;
      in.args.confirm = UserEventArgs::Answer::ASK;  // 13.3.7: the shell asks; cancel is the default
      break;
    default: return std::nullopt;
  }
  return in;
}

std::optional<Intent> choose_speed(std::int64_t s_pm, const RunControlFacts& f) {
  if (!speed_index(s_pm) || s_pm == f.speed_pm || !control_enabled(Control::SPEED, f)) return std::nullopt;
  Intent in;
  in.kind = Intent::Kind::SET_SPEED;
  in.speed_pm = s_pm;
  return in;
}

std::optional<Intent> copy(std::string exact) {
  if (exact.empty()) return std::nullopt;
  Intent in;
  in.kind = Intent::Kind::COPY;
  in.text = std::move(exact);
  return in;
}

std::optional<Intent> edit_box(Control box, std::int64_t value, const RunControlFacts& f) {
  if (box != Control::SEED && box != Control::RUN_INDEX) return std::nullopt;
  if (!control_enabled(box, f)) return std::nullopt;
  const std::int64_t current = box == Control::SEED ? f.master_seed : static_cast<std::int64_t>(f.run_index);
  if (value == current) return std::nullopt;
  Intent in;
  in.kind = Intent::Kind::RAISE;
  in.event = GuiEvent::EDIT_VALUE;  // rows 5, 10; the run-control box sets no dirty flag (13.2.4, 13.3a.4)
  in.args.field = box == Control::SEED ? UserEventArgs::RunField::SEED : UserEventArgs::RunField::RUN_INDEX;
  in.args.value = value;
  return in;
}

void apply(const Intent& in, ShellActions& actions) {
  switch (in.kind) {
    case Intent::Kind::RAISE: actions.raise(in.event, in.args); break;
    case Intent::Kind::SET_SPEED: actions.set_speed(in.speed_pm); break;
    case Intent::Kind::COPY: actions.copy_text(in.text); break;
  }
}

BoxCommit commit_seed(std::string_view text) {
  BoxCommit c;
  const display::IntInput r = display::parse_int_field(text);
  if (!r.ok) {
    c.error_key = std::string(display::input_error_key(r.error));
  } else if (r.value < 0) {
    c.error_key = std::string(K("runctl.error.seed_range"));
  } else {
    c.ok = true;
    c.value = r.value;
  }
  return c;
}

BoxCommit commit_run_index(std::string_view text) {
  BoxCommit c;
  const display::IntInput r = display::parse_int_field(text);
  if (!r.ok && r.error != display::InputError::OUT_OF_RANGE) {
    c.error_key = std::string(display::input_error_key(r.error));
  } else if (!r.ok || r.value < 0 || r.value > kRunIndexMax) {
    c.error_key = std::string(K("runctl.error.run_index_range"));
  } else {
    c.ok = true;
    c.value = r.value;
  }
  return c;
}

BoxCommit commit_out_root(std::string_view text) {
  BoxCommit c;
  if (text.empty()) {
    c.error_key = std::string(K("runctl.error.out_root_empty"));
  } else {
    c.ok = true;
  }
  return c;
}

std::optional<std::size_t> speed_index(std::int64_t s_pm) noexcept {
  for (std::size_t i = 0; i < kSpeedSteps.size(); ++i) {
    if (kSpeedSteps[i] == s_pm) return i;
  }
  return std::nullopt;
}

std::string speed_label(std::int64_t s_pm, const Strings& str) {
  if (s_pm == 0) return str.tr("runctl.text.speed_max");
  return speed_factor_text(s_pm);
}

void RunClock::observe(const RunStatic* rs, const SnapshotHeader* head) {
  if (head == nullptr) return;
  if (rs != rs_ || head->seq < last_seq_ || (head->boundary == Boundary::START && head->seq != last_seq_)) {
    rs_ = rs;
    meter_.reset();
    start_wall_ = head->wall_us;
  }
  if (!start_wall_) start_wall_ = head->wall_us;
  meter_.add(head->seq, head->t_us, head->wall_us);
  last_seq_ = head->seq;
}

std::optional<std::int64_t> RunClock::elapsed_us(const RunControlFacts& f) const noexcept {
  if (!live_run(f) || !start_wall_) return std::nullopt;
  const std::int64_t end = engine_working(f.state) ? f.wall_us : f.head->wall_us;
  return std::max<std::int64_t>(0, end - *start_wall_);
}

std::optional<double> progress_fraction(Time t_disp_us, Time t_end_us) noexcept {
  if (t_end_us <= 0) return std::nullopt;
  const double t = static_cast<double>(std::max<Time>(0, t_disp_us));
  return std::min(1.0, t / static_cast<double>(t_end_us));
}

std::string control_label(Control c, const RunControlFacts& f, const Strings& str) {
  switch (c) {
    case Control::SEED: return str.tr("runctl.label.seed");
    case Control::RUN_INDEX: return str.tr("runctl.label.run_index");
    case Control::OUT_ROOT: return str.tr("runctl.label.out_root");
    case Control::START: return str.tr("runctl.button.start");
    case Control::PAUSE_RESUME:
      return str.tr(f.state == GuiState::PAUSED ? K("runctl.button.resume") : K("runctl.button.pause"));
    case Control::STEP_LOOK: return str.tr("runctl.button.step_look");
    case Control::STEP_TRACK_LOOK: return str.tr("runctl.button.step_track_look");
    case Control::STEP_SELECTED_TRACK:
      if (f.n_selected == 1) {
        return str.fmt("runctl.button.step_track_id", {{"id", std::to_string(f.selected_track)}});
      }
      return str.tr("runctl.button.step_selected_track");
    case Control::STEP_EVENT: return str.tr("runctl.button.step_event");
    case Control::STOP: return str.tr("runctl.button.stop");
    case Control::SPEED: return str.tr("runctl.label.speed");
  }
  return {};
}

std::string_view control_key(Control c) noexcept {
  switch (c) {  // 13.3.6 keyboard table
    case Control::START: return "F5";
    case Control::PAUSE_RESUME: return "Space, Pause";
    case Control::STEP_LOOK: return ".";
    case Control::STEP_TRACK_LOOK: return "Ctrl+.";
    case Control::STEP_SELECTED_TRACK: return "Ctrl+Shift+.";
    case Control::STEP_EVENT: return "Shift+.";
    case Control::STOP: return "Shift+F5";
    case Control::SPEED: return "+, -, 1, 0";
    default: return {};
  }
}

std::string control_tip(Control c, const RunControlFacts& f, const Strings& str) {
  std::string tip;
  const std::string_view key = control_key(c);
  if (!key.empty()) tip = str.fmt("runctl.text.key", {{"key", key}});
  const auto add = [&](const char* text) {
    if (!tip.empty()) tip += '\n';
    tip += text;
  };
  if (c == Control::STEP_SELECTED_TRACK && f.n_selected != 1) add(str.tr("runctl.text.select_one_track"));
  if (c == Control::SEED || c == Control::RUN_INDEX) {  // the 13.2.4 bullets, or why the box is locked
    add(str.tr(control_enabled(c, f) ? K("runctl.text.box_note") : K("runctl.text.box_locked")));
  }
  if (c == Control::OUT_ROOT && !control_enabled(c, f)) add(str.tr("runctl.text.root_locked"));
  if (c == Control::STOP) add(str.tr("runctl.text.stop_asks"));
  return tip;
}

ScreenText screen_text(const RunControlFacts& f, const RunClock& clock, const Strings& str) {
  ScreenText t;
  const bool has_scenario = !f.scenario_id.empty();

  // Run: state, the two boxes, the output root with the computed run folder (EQ-13-006), speed.
  t.run.title = str.tr("runctl.section.run");
  const std::string state(to_token(f.state));
  t.run.rows.push_back(value_row(Field::STATE, str.tr("runctl.label.state"), state_label(str, f.state), state));
  const std::string seed = has_scenario && f.master_seed >= 0 ? std::to_string(f.master_seed) : std::string();
  const std::string run = has_scenario ? std::to_string(f.run_index) : std::string();
  t.run.rows.push_back(value_row(Field::SEED, str.tr("runctl.label.seed"), seed, seed));
  t.run.rows.push_back(value_row(Field::RUN_INDEX, str.tr("runctl.label.run_index"), run, run));
  t.run.rows.push_back(value_row(Field::OUT_ROOT, str.tr("runctl.label.out_root"), f.out_root, f.out_root, true));
  if (has_scenario && !f.out_root.empty()) {
    const StartTarget next = start_target(Choice::NONE, f.out_root, {});
    auto [text, exact] = folder_text(next.out_root, f);
    if (exact.empty() && f.master_seed >= 0) t.folder_note = str.tr("runctl.text.hash_unknown");
    t.run.rows.push_back(value_row(Field::RUN_FOLDER, str.tr("runctl.label.run_folder"), std::move(text),
                                   std::move(exact), true));
  } else {
    t.run.rows.push_back(note_row(Field::RUN_FOLDER, str.tr("runctl.label.run_folder"),
                                  str.tr(has_scenario ? K("runctl.text.no_root") : K("runctl.text.no_scenario")), true));
  }
  t.run.rows.push_back(
      value_row(Field::SPEED, str.tr("runctl.label.speed"), speed_label(f.speed_pm, str), std::to_string(f.speed_pm)));
  if (f.folder_question && has_scenario) {
    const StartTarget hit = start_target(f.question_choice, f.out_root, f.question_root);
    t.question = str.fmt("runctl.text.folder_question", {{"path", folder_text(hit.out_root, f).first}});
  }

  // Progress (13.2.4 progress): t_disp / T_end bar, t_disp, T_end, wall time, engine speed.
  t.progress.title = str.tr("runctl.section.progress");
  t.empty_progress = str.tr("runctl.text.no_run");
  if (f.t_end_us >= 0) {
    t.fraction = progress_fraction(f.t_disp_us, f.t_end_us);
    const Time td = std::max<Time>(0, f.t_disp_us);  // screens show max(0, t_disp) (view_model.hpp)
    t.progress.rows.push_back(value_row(Field::T_DISP, str.tr("runctl.label.t_disp"), seconds(td), std::to_string(td)));
    t.progress.rows.push_back(
        value_row(Field::T_END, str.tr("runctl.label.t_end"), seconds(f.t_end_us), std::to_string(f.t_end_us)));
  }
  if (const std::optional<std::int64_t> w = clock.elapsed_us(f)) {
    t.progress.rows.push_back(value_row(Field::WALL, str.tr("runctl.label.wall"), duration_readout(*w), std::to_string(*w)));
  }
  if (live_run(f) && f.head->run_state != RunState::FINALIZING) {
    // A paused engine processes nothing; otherwise the realised rate of the last second. Display-only (13.4.4).
    std::optional<double> rate = clock.meter().rate();
    if (f.head->run_state == RunState::PAUSED) rate = 0.0;
    if (rate) {
      t.progress.rows.push_back(value_row(Field::ENGINE_SPEED, str.tr("runctl.label.engine_speed"),
                                          "×" + plain_number(std::round(*rate * 100) / 100), {}));
    }
  }

  // Lag (EQ-13-010, EQ-13-011) and snapshots (13.3b.6) of a live run.
  t.lag.title = str.tr("runctl.section.lag");
  t.snapshots.title = str.tr("runctl.section.snapshots");
  if (live_run(f)) {
    t.lag.rows.push_back(value_row(Field::LAG, str.tr("runctl.label.lag"), duration_readout(f.head->lag_w_us),
                                   std::to_string(f.head->lag_w_us)));
    t.lag.rows.push_back(value_row(Field::DROP, str.tr("runctl.label.drop"), duration_readout(f.head->drop_us),
                                   std::to_string(f.head->drop_us)));
    const std::string pub = std::to_string(f.head->seq);
    const std::string con = std::to_string(f.consumed);
    const std::string mis = std::to_string(f.missed);
    t.snapshots.rows.push_back(value_row(Field::PUBLISHED, str.tr("runctl.label.published"), pub, pub));
    t.snapshots.rows.push_back(value_row(Field::CONSUMED, str.tr("runctl.label.consumed"), con, con));
    t.snapshots.rows.push_back(value_row(Field::MISSED, str.tr("runctl.label.missed"), mis, mis));
    if (f.display_failed) t.display_note = str.tr("runctl.text.display_failed");
  }

  // Result: run status, the 64-digit hash (copy), the RERUN_SAME verdict with both hashes (13.3a.2, REQ-GUI-040),
  // and run.stop of a stopped run (13.3a.1 ABORTED).
  t.result.title = str.tr("runctl.section.result");
  t.empty_result = str.tr("runctl.text.no_result");
  if (f.result) {
    const ResultFacts& r = *f.result;
    if (r.run_id.empty()) {
      t.result.rows.push_back(note_row(Field::RESULT_RUN, str.tr("runctl.label.result_run"),
                                       str.tr("runctl.text.no_folder")));
    } else {
      t.result.rows.push_back(value_row(Field::RESULT_RUN, str.tr("runctl.label.result_run"), r.run_id, r.run_id, true));
    }
    std::string status(to_token(r.status));
    if (r.status == RunStatus::REJECTED && r.reject != RejectRule::NONE) {
      status += " (" + std::string(reject_token(r.reject)) + ")";
    }
    t.result.rows.push_back(value_row(Field::STATUS, str.tr("runctl.label.status"), status,
                                      std::string(to_token(r.status))));
    if (!r.run_id.empty()) {
      t.result.rows.push_back(value_row(Field::HASH, str.tr("runctl.label.hash"), r.hash_hex, r.hash_hex, true));
    }
  }
  if (f.rerun) {
    const RerunVerdict& v = *f.rerun;
    if (!v.finished) {
      t.result.rows.push_back(note_row(Field::RERUN_VERDICT, str.tr("runctl.label.rerun"),
                                       str.tr("runctl.text.rerun_running")));
      t.result.rows.push_back(value_row(Field::RERUN_OLD, str.tr("runctl.label.rerun_old"), v.old_hash, v.old_hash, true));
    } else if (f.result && f.result->hash_hex == v.new_hash) {  // the verdict belongs to the run on screen
      const std::string_view key = v.same() ? K("runctl.text.same") : K("runctl.text.different");
      const std::string verdict = v.same() ? "same" : "different";
      t.result.rows.push_back(value_row(Field::RERUN_VERDICT, str.tr("runctl.label.rerun"), str.tr(key), verdict));
      t.result.rows.push_back(value_row(Field::RERUN_OLD, str.tr("runctl.label.rerun_old"), v.old_hash, v.old_hash, true));
      t.result.rows.push_back(value_row(Field::RERUN_NEW, str.tr("runctl.label.rerun_new"), v.new_hash, v.new_hash, true));
    }
  }
  if (live_run(f) && f.head->stop) {
    const StopInfo& s = *f.head->stop;
    const std::string when = s.t_us < 0 ? std::string(str.tr("runctl.text.stop_before")) : seconds(s.t_us);
    // class, rule and message of run.stop; a message that starts with its rule (STOP_USER: step=<n>, 13.1.3) is not
    // prefixed with the rule again
    std::string what = s.code ? *s.code + " " : std::string();
    if (s.message.rfind(s.rule, 0) != 0) what += s.rule + ": ";
    what += s.message;
    t.result.rows.push_back(value_row(Field::STOP, str.tr("runctl.label.stop"),
                                      str.fmt("runctl.text.stop_line", {{"t", when}, {"what", what}}), s.message, true));
  }
  return t;
}

std::string exact_of(const ScreenText& t, Field field) {
  for (const Section* s : {&t.run, &t.progress, &t.lag, &t.snapshots, &t.result}) {
    for (const Row& r : s->rows) {
      if (r.field == field && !r.muted) return r.exact;
    }
  }
  return {};
}

}  // namespace sim::gui::runctl
