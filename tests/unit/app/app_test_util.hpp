// SPDX-License-Identifier: MIT
// tests/unit/app/app_test_util.hpp: fixtures of the run assembler tests. A run of a scenario file of the tree through
// run_one (CH02 Algorithm 2.3) with the embedded schema and registry, an observer whose tap copies the rows the run
// makes (before the log-level filters, CH13 13.1.4), and a probe that compares the dwell commands of every look with
// the tracker's prediction at dispatch time (CH14 TST-SYS-004 (a)).
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "app/run.hpp"
#include "app/run_observer.hpp"
#include "app/run_static.hpp"
#include "app/shared_data.hpp"
#include "core/config/schema.hpp"
#include "core/engine.hpp"
#include "core/engine_read_view.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/json.hpp"
#include "core/services.hpp"

namespace sim::app {
class RunContext;
}

namespace apptest {

namespace fs = std::filesystem;
using sim::Time;

const sim::core::config::Schema& schema();
const sim::core::registry::Registry& embedded_registry();

// SharedData of a test run: the embedded schema and registry, the build's plug-in table, the tree as the
// deployment root, and the executable hash the manifest records.
sim::app::SharedData shared_data();

fs::path repo_root();
fs::path out_root();
std::string read_text(const fs::path& p);
std::vector<std::string> read_lines(const fs::path& p);

// One cell of a copied row.
struct CellCopy {
  bool present = false;
  std::int64_t i = 0;       // int64, uint64 and bool cells
  double f = 0.0;           // float64 cells
  std::string s;            // string cells
};

// One events.csv row as the tap saw it (CH12 12.3.3 columns).
struct EventCopy {
  Time t_us = 0;
  std::string event, source, reason, code, tag;
  std::optional<std::int64_t> target, track, job, det, i1, i2;
  std::optional<double> f1, f2, f3;
};

// One dwells.csv row (a dwell and one of its truth rows), the columns the L2 checks read.
struct DwellCopy {
  Time start_us = 0, look_start_us = 0;
  std::int64_t idx = 0, k = 0, job = 0, n_rows = 0, row = 0;
  std::optional<std::int64_t> track, truth_target, truth_bin, truth_det;
  std::string task_kind, combine;
  double b_hat_rad = 0.0, e_hat_rad = 0.0, r_hat_m = 0.0, gate_half_m = 0.0, threshold_lin = 0.0;
  std::optional<bool> truth_bound, truth_in_gate, truth_bin_det;
  std::optional<double> truth_range_m, truth_b_rad, truth_e_rad, pointing_loss_db, scan_gain_db, obs_snr_lin;
};

struct TruthCopy {
  Time t_us = 0;
  std::int64_t target = 0;
  double p[3]{}, v[3]{}, a[3]{};
  double range_m = 0.0, b_rad = 0.0, e_rad = 0.0;
  bool in_cov = false;
};

// What the probe saw when a look started.
struct LookProbe {
  sim::JobId job = 0;
  sim::TrackId track = 0;
  std::string kind;
  Time t0_us = 0, ts_us = 0;
  int k = 0;
  bool pointing_recomputed = false;   // a track look: predict_state at t_s again through MDL-RRM-POINTING-v1
  bool pointing_bit_equal = false;
  // The range of the look's track after its LOOK_END: of the x_upd position of its TrackView, sqrt(e^2 + n^2 + u^2)
  // (CH04 EQ-04-009), the posterior range the request made after this look selects its band with (CH09 EQ-09-004).
  std::optional<double> range_after_m;
};

struct RunOut {
  sim::app::RunResult result{};
  fs::path run_dir;                                  // <out>/<run_id>
  std::string run_id;
  std::optional<sim::app::RunStatic> run_static;     // from on_run_start
  std::vector<EventCopy> events;                     // every events.csv row and warning row, in bus order
  std::vector<DwellCopy> dwells;
  std::vector<TruthCopy> truth;
  std::array<std::size_t, sim::core::file_id::kCount> rows{};   // complete rows per file seen by the tap
  std::map<std::string, std::size_t> warnings;       // warn() calls per class
  std::vector<LookProbe> looks;                      // one per started look
  std::int64_t control_calls_in_truth_items = -1;
  std::int64_t max_live_tracks = 0;
  std::int64_t steps = 0;
  std::int64_t truth_rows_checked = 0;               // truth.csv rows compared with query_enu at their EVAL_TICK
  std::int64_t truth_rows_equal = 0;                 // of them, equal bit for bit
  std::int64_t view_tracks_missing = 0;              // read view: a listed track without a view
  std::int64_t view_pending_checked = 0;             // read view: track() calls whose `pending` was compared with
  std::int64_t view_pending_with_job = 0;            //   the host job table; of them, with an unstarted TRACK job;
  std::int64_t view_pending_wrong = 0;               //   and with a `pending` that differs from that job
  sim::serial::Value manifest;                       // manifest.json, parsed (null without a folder)
  std::string done;                                  // DONE bytes
  double wall_s = 0.0;
  std::int64_t run_ending_calls = 0;                 // IRunObserver::on_run_ending calls and the status of the last
  std::optional<sim::log::RunStatus> run_ending_status;
  std::int64_t run_end_calls = 0;                    // IRunObserver::on_run_end calls and what the last one got
  std::optional<sim::app::RunEnd> run_end;
  std::uint32_t mxcsr_after = 0;                     // MXCSR of the test thread right after run_one returned

  [[nodiscard]] std::size_t count(std::string_view event) const;
  [[nodiscard]] const EventCopy* first(std::string_view event) const;
  [[nodiscard]] std::string status() const;                           // manifest run.status
  [[nodiscard]] std::string stop_text() const;                        // manifest run.stop as "rule t_us message"; "" if null
  [[nodiscard]] std::int64_t stream_records(std::string_view stream) const;
  [[nodiscard]] std::string stream_digest(std::string_view stream) const;
  [[nodiscard]] std::string result_hash() const;                      // manifest results.result_hash
};

struct Case {
  std::string scenario = "scn_blair_t1";             // file name in scenarios/ without .toml
  std::vector<std::string> set_list;
  std::optional<std::int64_t> seed;
  std::uint32_t run_index = 0;
  std::string tag = "run";                           // sub-folder of the test output root; removed first
  bool observe = true;                               // false: no observer and no probe (headless run)
  bool keep_out = false;                             // do not remove the output folder first
  std::optional<Time> stop_at_us;                    // the observer answers STOP_USER at the first step at or after
  // ---- stop-path and folder tests ----
  std::optional<fs::path> scenario_file;             // a scenario file outside scenarios/ (replaces `scenario`)
  bool overwrite = false;                            // RunSpec::overwrite
  std::int32_t threads = 1;                          // RunSpec::threads (the campaign worker count)
  std::optional<std::uint32_t> mxcsr_on_entry;       // MXCSR of the test thread right before run_one
  // Observer hooks, called before the probe's own work; a hook may throw to stop the run the way a defect would.
  std::function<sim::core::Control(sim::core::StepKind, Time, std::int64_t, const sim::core::EngineReadView&)> at_step;
  std::function<sim::core::Control(Time)> before_instant;
  std::function<void()> on_run_start;
  std::function<void(const sim::app::RunContext&)> before_context_gone;   // last look at the run objects
  // Campaign-cell path of Algorithm 2.3: the cell's C and messages, and the run's position.
  const sim::app::SharedData::CellConfig* cell = nullptr;
  std::optional<sim::app::CampaignCellRef> cell_ref;
};

// A CSV log file of a run folder: header names and the cells of every data row, as text.
struct Csv {
  std::vector<std::string> header;
  std::vector<std::vector<std::string>> rows;
  [[nodiscard]] int col(std::string_view name) const;                 // -1 if the header has no such column
  [[nodiscard]] const std::string& at(std::size_t row, std::string_view name) const;
};
Csv read_csv(const fs::path& p);
// The binary64 value of a CSV real cell (CH12 12.2.2 shortest round-trip notation); nullopt for an empty cell.
std::optional<double> csv_real(const std::string& cell);
std::optional<std::int64_t> csv_int(const std::string& cell);
// summary.csv `value` of metric e (group ALL); nullopt when the cell is empty or the row is missing.
std::optional<double> summary_value(const fs::path& run_dir, int e);

RunOut run(const Case& c);

// SCN-BLAIR-T1 run 0 at the default log level, run once per test program.
const RunOut& blair_t1();

// A static period table of one class (CH09 9.2.1): lower band edges in m and the period of each band in us.
struct PeriodTable {
  std::vector<double> edges_m;
  std::vector<Time> period_us;
  [[nodiscard]] Time period(double range_m) const;   // T_{j(R)} of CH09 EQ-09-004
};
// Table blair6 of CH15 TV-EXP-015, the class aircraft table of SCN-BLAIR-T1 .. T6 (preset std_edf_cal_blair6), k = 1.
const PeriodTable& table_blair6();

// The TRACK look starts of the one track of a single-target ALG-EDF-v1 run whose beam is free at every release, so
// that each look starts at its release (CH09 9.2.2, CH08 EQ-08-015 under DEFER-MINREV). The confirmation requests the
// first job at r_1 = s_0 + T(R_0), s_0 the start of the last INIT look and R_0 the range after it (EQ-09-001). The
// request after TRACK look q takes T_{q+1} from the range after that look (EQ-09-004), and the host releases job q+1
// at d_q = r_q + T_q (f_q and s_q + T_min are earlier). Hence s_1 = s_0 + T(R(s_0)) and s_{q+1} = s_q + T(R(s_{q-1})).
// range_at(s) is the range for the look that starts at s; `starts` are the starts before t_end and `next_release` is
// the release of the first job at or after t_end.
struct EdfLooks {
  std::vector<Time> starts;
  Time next_release = 0;
};
EdfLooks edf_track_looks(const PeriodTable& table, Time s0, Time t_end, const std::function<double(Time)>& range_at);
// range_at of edf_track_looks: the posterior range after the look that starts at s (LookProbe::range_after_m), the R
// of CH09 EQ-09-004; a look without one throws.
std::function<double(Time)> posterior_range(const RunOut& r);
// The truth range of the dwell of the look that starts at s (k = 1, one target), from the dwells the tap saw; a look
// without such a dwell throws.
std::function<double(Time)> dwell_truth_range(const RunOut& r);

}  // namespace apptest
