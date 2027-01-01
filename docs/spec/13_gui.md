<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 13 GUI

Describes PHAROS v1.1.0.

The graphical user interface (GUI) lets you prepare an experiment, watch the schedule and tracks during a run, inspect the results, compare two policies and replay a saved run. The [user guide](../user_guide.md#a-first-comparison-in-the-gui) walks through a first comparison in **Setup**, **Run**, **Results** and **Compare**.

**Watching a run preserves its result.** The [run observer](#1313-engine-connection-run-observer) can read the state, delay execution in wall time or stop the run. A completed GUI run and its [matched command-line run](#1316-gui-and-batch-equivalence) have the same [result hash](03_execution_semantics.md#inf-hash-v2).

A *track* is the radar's estimate of a target's position and motion. *Truth* is the simulated state of the target. The [plan view](#1325-plan-position-view-ppi) shows tracks and the beam in **Radar observations** and can add truth in **Analyst view**. Of the three maps, only the [C-scope](#1326-b-scope-and-c-scope-b-scope-c-scope) plots detections. The report gives target outcomes in [both viewpoints](#1332-showing-truth).

| What you want to know | Section |
|---|---|
| Which rules apply to the whole GUI? | [13.0 Principles, model and notation](#130-overview) |
| What can the GUI read or change during a run? | [13.1 Architecture](#131-technology-and-architecture), [observer calls](#alg-13-1) and [live records](#1314-gui-tap) |
| What does each view show, what data does it use and what can it leave out? | [13.2.0 Views](#1320-default-layout-and-panel-ids) |
| Which changes take effect, and when can a run start? | [13.3 Interaction rules](#133-interaction-rules) and [13.3a State machine](#133a-state-machine) |
| How does the display follow a run that outpaces it? | [13.3b Pacing and snapshots](#133b-pacing-and-snapshots) |
| How are positions, symbols, numbers and units displayed? | [13.4 Display rules](#134-display-rules) |
| What controls display detail, text and preferences? | [13.5 Performance](#135-performance-and-languages) and [13.6 Parameters](#136-parameters) |
| What does each check cover? | [13.7 Requirements](#137-requirements-and-traceability), [13.8 Test vectors](#138-test-vectors) and [13.9 Tests](#139-required-tests-definitions-in-ch14) |

## 13.0 Overview

### 13.0.1 Principles

| ID | Principle |
|---|---|
| G1 | The GUI and `--run` call [the same simulator](#req-gui-001). A policy chosen for one run counts as an input. |
| G2 | Changing the speed or view, pausing and stepping preserve the result of a [completed run](#1313-engine-connection-run-observer). A stop ends the run early. |
| G3 | Showing truth changes only the display. During a run the GUI sends the observer only [control commands](#1324-run-controls-run-control) and [acknowledgments](#133b6-acknowledgments-and-missing-records). Neither supplies the policy with truth. |
| G4 | [Display calculations](#1346-display-only-calculations), such as prediction to the time on screen, leave the recorded values intact. |
| G5 | The engine can wait for [pacing](#133b2-pacing) or a pause. It never waits for the display to consume a snapshot, a copy of the state at one point in the run. |
| G6 | The [symbols](#1342-symbols-and-states) pair each color cue with a shape, pattern or text. |
| G7 | A run starts from a [saved scenario](#1333-saving-scenarios) and the [run settings](#1324-run-controls-run-control) in effect at launch. |
| G8 | Live observation and [replay](#13215-replay-replay) use the same views. The available detail depends on the records each receives. |

<a id="inf-gui-v1"></a>
### 13.0.2 Model item

**INF-GUI-v1** covers run control, snapshots and display rules from [EQ-13-001](#eq-13-001) through [EQ-13-030](#eq-13-030). The [manifest](12_logs_manifest.md#1272-model-items-and-plugins) lists it among the models in use even for a run without a display. It has no simulation configuration keys. The [display constants and session file](#136-parameters) govern presentation.

**Record of INF-GUI-v1** ([registry](../../registry/gui.toml))

| Field | Specification |
|---|---|
| Variants | The sole and default variant `STANDARD` [A] separates display calculations from simulation so that observation preserves the result (ADR-0131–ADR-0138). |
| Domain and errors | A symbol that needs [range, bearing and elevation](04_coordinates_earth.md#eq-04-009) is omitted if that conversion fails. The display error does not stop the engine. |
| Numerical method | Coordinate transforms use binary64. [Position prediction and extrapolation](#1346-display-only-calculations) for drawing and [timeline aggregation](#1327-beam-timeline-gantt) affect only the display. Drawing uses no simulation random stream. |
| Code | [GUI](../../src/gui/), [observer interface](../../src/app/run_observer.hpp), [observer](../../src/app/gui_observer.cpp), [tap](../../src/app/gui_tap.cpp), [launcher](../../src/app/run_launcher.cpp) |
| Tests | [TV-GUI-001 through TV-GUI-013](#138-test-vectors), [TST-GUI-008](#tst-gui-008), [TST-GUI-014](#tst-gui-014), [TST-GUI-018](#tst-gui-018) |
| Sources | Color as a cue [P], [World Wide Web Consortium (2025)](C_references.md#w3c-wcag21), sec. 1.4.1. Libraries [B], [Cornut (2026)](C_references.md#imgui) and [Pezent and Queiroz (2026)](C_references.md#implot). |

### 13.0.3 Notation

Each [job](08_resource_management.md#811-task-kinds-and-jobs) requests one *look* on the shared antenna. A look consists of one or more transmit-and-receive intervals called *dwells*. Simulation time counts microseconds (µs) from the start of the run. Wall time measures elapsed time on the computer. An *instant* groups the [events at one simulation time](03_execution_semantics.md#333-processing-loop).

| Symbol | Meaning | Unit |
|---|---|---|
| $`M,r`$ | Master seed and run index | — |
| $`R`$ | Slant range | m |
| $`H_{cfg}`$ | [Cell hash](10_scenarios.md#eq-10-003) (`config.hash_cell`) | — |
| $`J,k,t_{d,J}`$ | Job, number of dwells in that look and duration of each dwell | —, —, µs |
| $`t_{\min}`$ | [Shortest dwell](08_resource_management.md#802-main-symbols) of the run | µs |
| $`r_J,d_J,s_J,f_J`$ | [Release, deadline, start and completion](08_resource_management.md#802-main-symbols) of job $`J`$ | µs |
| $`t,T_{end}`$ | Simulation time and scheduled end of the run | µs |
| $`t_{last},t_n,t_{disp}`$ | Last completed instant, next instant and [time on screen](#eq-13-012) | µs |
| $`w,S_{pm}`$ | Wall time and [requested speed](#eq-13-008) in thousandths of real time (0 selects maximum speed) | µs, — |
| $`t_a,w_a,H(w)`$ | Simulation and wall times at the [pacing anchor](#eq-13-008) and latest simulation time allowed at $`w`$ | µs |
| $`\Lambda_w,\Lambda_{drop}`$ | [Wall-clock lag](#eq-13-010) and [accumulated lag discarded](#eq-13-011) in simulation time | µs |
| $`\Delta_u,O_\omega[j]`$ | Width of an [occupancy bin](#eq-13-005) and time in bin $`j`$ attributed to activity $`\omega`$ | µs |

## 13.1 Technology and architecture

### 13.1.1 Components and threads

The *engine thread* executes a live run while the *render thread* handles input and draws the views. To show which job holds the antenna now and when earlier jobs finished, the GUI needs both **state** and **history**. The record bus receives each row of the run and forwards it to the GUI's [tap](#1314-gui-tap). A [snapshot](#133b4-snapshot-contents) carries the current state and new rows to the display.

```text
Engine thread                                            Render thread
  run observer  <------- commands, acknowledgments -------  GUI
    read-only state ----> snapshot ---- current state ---> views
    record bus --> tap ------^    +---- new records -----> history
  run outcome ------------ completion notice -----------> run status

Saved run folder ----------- replay --------------------> views
```

The render thread takes the newest snapshot from the [three-slot buffer](02_system_architecture.md#eq-02-004), adds its rows to the history and reports how far it has read. Because a snapshot can replace an unread one, later snapshots include [unacknowledged rows](#133b6-acknowledgments-and-missing-records) while the tap still holds them.

Live observation and replay supply the same [`ViewModel`](../../src/gui/model/view_model.hpp). The last snapshot and the run constants remain available after completion or abort until the next run starts or the session closes. Other [workers](02_system_architecture.md#261-thread-model) check inputs, compute statistics and index recordings.

### 13.1.2 Libraries and backends

Dear ImGui draws the window with docking enabled on Win32 and Direct3D 11. The plan position indicator (PPI) uses the window's draw list, while ImPlot supplies the axes of the bearing plots. The [build](02_system_architecture.md#210-build-dependencies-repository-layout-and-distribution) fixes the library versions.

### 13.1.3 Engine connection: run observer

The GUI follows a live run through a *run observer* ([`IRunObserver`](../../src/app/run_observer.hpp)). [`run_one`](../../src/app/run.hpp) and the engine call it at fixed points on the engine thread. [`--run`](../../src/app/cli.cpp) uses no observer. The [observer interface](02_system_architecture.md#262-guiengine-boundary-the-observer) allows three kinds of interaction.

| What the observer can do | Why [matched runs](#1316-gui-and-batch-equivalence) give the same result |
|---|---|
| Read state and copy rows | The [read-only `EngineReadView`](../../src/core/engine_read_view.hpp) offers no way to change jobs, tracks, events or simulation random streams. |
| Wait for a pause, a step or the requested speed | The queue fixes the next event time before the wait. Only the [shared wall clock](#133b1-commands-and-communication) advances, so a [deterministic policy](03_execution_semantics.md#373-plugin-determinism-contract-and-violation-detection) makes the same decisions. |
| Stop the run | A user stop [ends execution](02_system_architecture.md#24b3-error-propagation) with `ABORT_USER` and rule `STOP_USER`. The run does not qualify as completed. |

The engine waits for each callback to return. The GUI copies any state or rows it needs later because the borrowed data are valid only during the call. The [step callbacks](../../src/core/engine.hpp) must handle their own exceptions.

<a id="alg-13-1"></a>
**Algorithm 13.1 OBSERVER_CALLS**

1. **Assemble.** If `run_one` returns before the record bus opens during [run assembly](02_system_architecture.md#alg-2-3), it makes none of these calls. After that, every exit goes through step 5.
2. **Start.** After successful assembly, `run_one` attaches the observer's [tap](#1314-gui-tap) and calls `on_run_start` before the first row.
3. **Run.** For each instant, the engine calls `before_instant`, then `at_step` at each [step boundary](#133b1-commands-and-communication) and `after_instant` if the loop continues. Only the first two can return `STOP_USER` instead of `CONTINUE`.
4. **End.** After `SCENARIO_END` and a successful [floating-point check](03_execution_semantics.md#eq-03-022), `run_one` calls `on_run_ending` with `OK`. On a user stop the same call reports `ABORT_USER`. A loop error or failed check (`E-RES MXCSR_END`) skips it.
5. **Finalize.** `run_one` requests `perf()` even after a failed assembly, unless an earlier part of final data collection fails. After [log finalization](12_logs_manifest.md#alg-12-1), it calls `on_run_end`.

| Call | When | What the GUI does | Limit |
|---|---|---|---|
| `tap()` | Once at attachment | Lends the record bus its tap. | The observer owns it. If it is null, only the manifest's [own tap](02_system_architecture.md#alg-2-3) is attached. |
| `on_run_start` | Run constants, relative path and [exploratory reasons](12_logs_manifest.md#alg-12-3) are ready | Copies the constants into one immutable `RunStatic` for the session, fills empty target labels by ID from the [scenario preview](#alg-13-7) and publishes the [`START` snapshot](#133b3-snapshot-publication-points). | No event has run. The snapshot has no live tracks or jobs. |
| `before_instant` | After the engine selects the next time, before it advances | Processes commands and waits for [pacing or pause](#133b2-pacing) as needed. | A stop records the [last completed time](03_execution_semantics.md#391-gui-execution-control). |
| `at_step` | After a handled queue item (`QUEUE_ITEM`), a dispatch other than `BEAM_BUSY` (`DISPATCH`) or the idle hook (`IDLE_HOOK`) | Processes commands, recognizes a matching look end and can pause within the instant. | A stale item counts as a step but gives no call. Neither `SCENARIO_END` nor a failed step-limit check gives a call. A stop uses the [current step](03_execution_semantics.md#391-gui-execution-control). |
| `after_instant` | After an instant that leaves the loop running | Records the completed and next times (−1 for no next time) and attempts a [periodic publication](#133b3-snapshot-publication-points) when due. | No call for the terminating instant or a user stop. |
| `on_run_ending` | After a successful end check or user stop | Publishes `END` with `FINALIZING` and includes the stop point for a user stop. | Later rows cannot reach the live view. |
| `perf()` | During collection in step 5 | Supplies [pacing measurements](12_logs_manifest.md#1271-fields) for `env.perf`. | The GUI returns an empty list if measurement collection fails. |
| `on_run_end` | After finalization, which can revise the status and stop | Copies the final status, result hash in hexadecimal (empty for `REJECTED`) and the recorded stop, if any. | No engine view remains. An exception here cannot change the result. |

**Display failure.** If copying a row or filling a snapshot fails, the GUI stops both operations. **Run** reports where the display stopped. The engine continues to handle commands and pacing, and the [completion channel](02_system_architecture.md#261-thread-model) delivers the outcome even without an `END` snapshot.

The following requirements apply to [matched runs](#1316-gui-and-batch-equivalence).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-001"></a>REQ-GUI-001 | The GUI and `--run` shall use the same `run_one` with equivalent simulation inputs. | Same entry point and inputs, including policy assignments. Mode, output root, overwrite permission and observer may differ. | [test_launcher.cpp](../../tests/unit/gui_engine/test_launcher.cpp) `[gui_engine][launcher][REQ-GUI-001]` checks the GUI launch settings without an override. [policy_scene_check.cmake](../../tests/unit/gui_engine/policy_scene_check.cmake) `pu_gui_policy_rerun` compares resolved settings with overrides. |
| <a id="req-gui-002"></a>REQ-GUI-002 | Both paths shall give identical stream digests and result hashes. | All five digests and the full result hash match exactly. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-011]`, including `[.golden]` for the overload case |
| <a id="req-gui-003"></a>REQ-GUI-003 | Both paths shall write identical `config.resolved.toml` and `scenario.resolved.toml` for identical inputs. | Byte equality of both files. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-011]` compares bytes. [policy_scene_check.cmake](../../tests/unit/gui_engine/policy_scene_check.cmake) `pu_gui_policy_rerun` compares file hashes and checks that the source scenario is unchanged. |
| <a id="req-gui-004"></a>REQ-GUI-004 | The observer shall leave engine state and simulation random streams unchanged. | Exact match of `rng.draws`, the five stream digests and the result hash with an observer-free run. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-011]` and `[gui_engine][live][REQ-GUI-009]`, the latter with pause, stepping and resume. [test_wiring.cpp](../../tests/unit/services/test_wiring.cpp) `[services][wiring]` compares calls and counts of hash records with and without a reading observer using test doubles. |

### 13.1.4 GUI tap

The GUI receives complete [record rows](12_logs_manifest.md#1203-record-pipeline) through its *tap*, [`GuiTap`](../../src/app/gui_tap.hpp). The bus calls it synchronously on the engine thread **before the recording level filters files and events**. For example, a live timeline can show a job at `logging.level` = `L1` even though the [saved files](12_logs_manifest.md#1212-files-in-a-run-folder) omit `looks.csv` and cannot supply a replay.

The tap counts runtime warnings by class through `warn`, even when it does not keep the row.

**History.** A [ring](../../src/gui/model/ring.hpp) is a circular buffer that numbers rows from 1 and overwrites the oldest when full. The render thread keeps a separate history of [delivered rows](#133b6-acknowledgments-and-missing-records). Both limits are fixed and have no configuration keys. [Columns](../../src/gui/display/ring_columns.hpp) follow the corresponding comma-separated values (CSV) files, counting from 1, except for `OCC`.

| Ring | Cells | What enters the ring | Rows in the ring | Display history (rows) |
|---|---|---|---|---|
| `DWELL` | 22 | Columns 1–22 of each [dwell](12_logs_manifest.md#1241-dwellscsv) with `row` = 0, including a dwell without targets | 8,192 | 262,144 |
| `DWELL_TRUTH` | 45 | Every full `dwells.csv` row with `n_rows` ≥ 1, including row 0 | 16,384 | 131,072 |
| `DET` | 29 | Every [detection](12_logs_manifest.md#1242-detectionscsv) | 8,192 | 131,072 |
| `LOOK` | 126 | Every [job row](12_logs_manifest.md#1251-row-rules), including jobs that never started | 8,192 | 262,144 |
| `EVENT` | 17 | Each [event or warning](12_logs_manifest.md#1232-event-table) with minimum level `L1` or `L2`. The live [event list](#13210-event-console-events) uses the same fixed **Event detail** of `L2` regardless of `logging.level`. | 16,384 | 524,288 |
| `EVAL` | 17 | Every [evaluation event](12_logs_manifest.md#1265-eval_eventscsv) | 4,096 | 131,072 |
| `TRUTH` | 17 | A [truth sample](12_logs_manifest.md#1263-truthcsv) whose 20 Hz grid index from time zero is divisible by 20 | 8,192 | 131,072 |
| `OCC` | 9 | Each closed [occupancy bin](#eq-13-005) in bin order | 1,024 | All |

In **Radar observations** the [truth filter](#1332-showing-truth) hides columns 98–125 of a [`LOOK` row](12_logs_manifest.md#1252-columns). Column 126, `dwell_us`, stays visible and gives the duration in µs of **one dwell** in that job.

The nine `OCC` columns are `j`, `occ_track_us`, `occ_init_us`, `occ_confirm_us`, `occ_search_us`, `occ_sw_us`, `occ_stop_decision_us`, `occ_reserved_us` and `occ_idle_us`. All are signed integers. The first is the bin index and the rest are durations in µs.

**Cells.** Each eight-byte cell preserves the recorded value. Integers retain their bits, Booleans use 0 or 1 and text uses a one-based index. A binary64 column uses `0x7FF8000000000001` for an empty value or NaN. Other columns use $`-2^{63}`$. The [text decoder](../../src/gui/display/cell_text.cpp) checks the marker for the column, so a floating-point negative zero remains distinct from empty.

**State kept alongside the rings.** Four tables supply [snapshots](#133b4-snapshot-contents) with information that can outlast the rows.

1. **Latest truth.** Every grid sample replaces the target's last row, including samples skipped for the trail. `TRUTH_END` removes the target. A snapshot takes the remaining rows in target ID order.
2. **Occupancy.** Executed looks, [decision holds](08_resource_management.md#eq-08-031) and [reserved search blocks](08_resource_management.md#eq-08-005) supply intervals as their rows arrive. At publication, [closed bins](#1329-resources-resources) enter `OCC` and open bins travel in the snapshot.
3. **Ended tracks.** On `TRACK_DELETE` or `COVERAGE_EXIT` with a track ID, the tap saves the ID, time, event, reason and last estimated position, if available. The position comes from the latest `looks.csv` or [`updates.csv`](12_logs_manifest.md#1254-updatescsv) row for the track with all three components. The entry remains in snapshots through 5 s after the event, measured at the current instant for `STEP` and the last completed instant otherwise.
4. **Strings.** Each distinct text gets its index on first use. The table grows throughout the run and sends [increments](#133b6-acknowledgments-and-missing-records) with snapshots.

In item 1, a sample can update a target without extending its trail. For example, two grid samples for one target at 950,000 and 1,000,000 µs have indices 19 and 20 after division by 50,000 µs. Both update the latest row. Only the second enters `TRUTH` [D].

There is no live ring for individual filter updates, track or target summaries, metric rows, quantile samples, grid errors or set errors.

### 13.1.5 Fonts, DPI, and layout

For each character the GUI tries [Noto Sans, then Noto Sans KR](02_system_architecture.md#21010-gui-fonts), so labels and paths can include Hangul. **About PHAROS** lists the library and font versions and points to [THIRD_PARTY_NOTICES](../../THIRD_PARTY_NOTICES).

The GUI scales the display for each monitor's resolution in dots per inch (DPI). The scale for 16-pixel base text and plots is DPI divided by 96, multiplied by `font_scale` from the [session file](#1362-gui-session-file-not-simulation-configuration). For widget sizes the GUI caps `font_scale` at 1.5. Dimensions below are in pixels before scaling.

The package folder stores the docking layout in `gui/layout.ini` and session settings in `gui/session.toml`. Compatible split positions and the [**When done**](#1324-run-controls-run-control) choice survive a restart. The map reopens in **Plan view (PPI)**. **Reset workspace layout** restores the current workspace's arrangement and keeps the projection, the selection and the **When done** choice.

### 13.1.6 GUI and batch equivalence

**Matched runs give the same result hash.** Both runs must end with `OK` on the same platform and build, with the same saved scenario, presets, master seed, run index and overrides. A policy chosen with **This run only** needs the corresponding `--set` assignment on the command line.

The policy must follow the [determinism contract](03_execution_semantics.md#373-plugin-determinism-contract-and-violation-detection). A policy that reads the wall clock could change its decisions with the display speed.

The [public checks](../validation.md#repeatability-and-paper-results) compare [results](#req-gui-002) and [resolved files](#req-gui-003). At the same recording level, the list of paths in `log.files` and the bytes of each listed file also match [D]. Changing only `logging.level` preserves the [result hash](12_logs_manifest.md#req-log-005) but can change that list.

The [manifest](12_logs_manifest.md#1271-fields) records `run.mode` as `GUI` or `RUN` and carries GUI pacing measurements in `env.perf`. The mode enters the [manifest digest](12_logs_manifest.md#eq-12-004), so the field to compare in [`DONE`](12_logs_manifest.md#1213-completion-and-done) is `result_hash`. The [output root](#eq-13-006) passed to `run_one` can differ. The relative run path beneath it is the same.

## 13.2 Panels

A *workspace* is one of the four tabs. A *view* is the content under one screen ID. The [GUI state](#133a1-states) determines the default workspace. The selected scenario, run or pair of runs determines what a view can show.

| Workspace | Default states | Contents | Sections |
|---|---|---|---|
| **Setup** | `EMPTY`, `EDIT`, `READY` | Scenario, settings, policy and input checks | [13.2.1](#1321-scenario-editor-scenario)–[13.2.4](#1324-run-controls-run-control), [13.2.10](#13210-event-console-events) |
| [**Run**](../../assets/gui-run.png) | `STARTING`, `RUNNING`, `PAUSED`, `STEPPING`, `FINALIZING`, `REPLAY` | Controls and observations, live or recorded | [13.2.4](#1324-run-controls-run-control)–[13.2.11](#13211-target-detail-target-detail), [13.2.15](#13215-replay-replay) |
| [**Results**](../../assets/gui-results.png) | `FINISHED`, `ABORTED` | Report, retained timeline and files of one run | [13.2.7](#1327-beam-timeline-gantt), [13.2.11](#13211-target-detail-target-detail), [13.2.12](#13212-results-and-export-results), [13.2.14](#13214-manifest-and-model-card-views-manifest-model-card) |
| **Compare** | `COMPARE` | Two reports and, when available, linked playback | [13.2.13](#13213-comparing-runs-compare) |

### 13.2.0 Default layout and panel IDs

Each of the 16 views has a case-sensitive [screen ID](../../src/gui/model/screen_id.cpp). Its title key is `panel.<id>.title` with the ID in lowercase and underscores for hyphens. **Track map**, **Observations**, **Details**, **Scenario editor** and **Selection history** name regions or views internally. They do not appear as pane titles.

In a live run, rows come from the [tap](#1314-gui-tap) and current state comes from the snapshot. [Replay](#13215-replay-replay) has no separate screen ID. It reconstructs the state from saved files and reuses the observation views. The [viewpoint](#1332-showing-truth) determines which data the GUI can reveal.

| Screen ID | View and workspace | Shows | Data | Limit |
|---|---|---|---|---|
| [`SCENARIO`](#1321-scenario-editor-scenario) | **Scenario** in **Setup** | Targets, paths, coverage and estimated demand for beam time | Scenario and [validation preview](#alg-13-7) | The estimate cannot measure actual occupancy. |
| [`SETTINGS`](#1322-schema-generated-settings-settings) | **Experiment settings** in **Setup** | Settings, values and sources | Schema, scenario, presets and resolved inputs | Controls only for [keys allowed in scenarios](#1322-schema-generated-settings-settings). |
| [`POLICY`](#1323-policy-selection-policy) | **Scheduling policy** in **Setup** | Components by layer and their declarations | Registered plug-ins and registry | Does not show what a policy does after a missed detection or with a late job. |
| [`RUN-CONTROL`](#1324-run-controls-run-control) | **Run settings** in **Setup**, **Run information** in **Run** | Launch inputs, progress, speed and outcome | Scenario, session, snapshots and final outcome | No live controls during replay. |
| [`PPI`](#1325-plan-position-view-ppi) | **Plan view (PPI)** in **Run** | Beam, tracks and optional truth from above | Snapshot, dwell, look and truth rows | No elevation axis, detections or search looks. |
| [`B-SCOPE`](#1326-b-scope-and-c-scope-b-scope-c-scope) | **Range-bearing (B-scope)** in **Run** | Beam, tracks and optional truth by bearing and slant range | Same as PPI | No elevation axis, detections or search looks. |
| [`C-SCOPE`](#1326-b-scope-and-c-scope-b-scope-c-scope) | **Bearing-elevation (C-scope)** in **Run** | Beam, tracks, optional truth and recent detections by bearing and elevation | PPI sources plus detection rows | No range axis or search looks. Replay needs `logging.level` = `L3` for detections. |
| [`GANTT`](#1327-beam-timeline-gantt) | **Beam timeline** in **Run** and **Results** | Job timing, queue, decision holds and reserved search blocks | Look and event rows, running and waiting jobs | Replay at `logging.level` = `L2` omits jobs still waiting at a stop. |
| [`TRACKS`](#1328-track-table-tracks) | **Tracks** in **Run** | Estimates, deadlines and slack by track | Snapshot and latest job reports | Ended tracks leave after 5 s of simulation time. |
| [`RESOURCES`](#1329-resources-resources) | **Resources** in **Run** | Occupancy, requested utilization and scheduling metrics | Snapshot, occupancy bins, look and event rows, final summary | Live calculations lack the events needed for [metrics 79, 83, 84 and 86](#1329-resources-resources). |
| [`EVENTS`](#13210-event-console-events) | **Events** in **Run**, **Input checks** in **Setup** | Run events and warnings or input findings | Event rows or validation results | No `JOB_REQUEST` in the live list. |
| [`TARGET-DETAIL`](#13211-target-detail-target-detail) | **Track history** and **Target history** in **Run** and **Results** | Selected records, detection outcomes, estimates and timing | Look rows and, where available, dwell truth rows | No series of individual filter corrections. |
| [`RESULTS`](#13212-results-and-export-results) | **Results** | One run's outcome, metrics, targets and tracks | Session outcome, manifest and CSV files | A partial report can lack track rows. |
| [`COMPARE`](#13213-comparing-runs-compare) | **Compare** | Differences in settings, metrics and target outcomes | Both run folders | Pairing targets requires matching truth stream digests. |
| [`MANIFEST`](#13214-manifest-and-model-card-views-manifest-model-card) | **Run record** in **Results**, **Recorded inputs** in **Setup** | Inputs, models and files | `manifest.json`, with `config.resolved.toml` as a fallback for inputs | The fallback supplies no model records. |
| [`MODEL-CARD`](#13214-manifest-and-model-card-views-manifest-model-card) | **Model card** in **Results** | Models, settings and deviations | `model_card.md` or a preview from the manifest | A missing card needs a usable manifest for preview. |

**View availability.** `RUN-CONTROL` can open in every [GUI state](#133a1-states). `SCENARIO`, `SETTINGS` and `POLICY` can open from `EDIT` through `ABORTED`. The observation views (`PPI` through `TARGET-DETAIL`) can open in `RUNNING`, `PAUSED`, `STEPPING`, `FINALIZING`, `FINISHED`, `ABORTED`, `REPLAY` and `COMPARE`. `EVENTS` also opens in `EDIT` and `READY`. `RESULTS`, `MANIFEST` and `MODEL-CARD` open for a selected run folder in every state except `STARTING` through `FINALIZING`. The `COMPARE` view opens only in the `COMPARE` state.

**Workspaces.** A workspace can also offer a chooser or a saved report when its usual views are unavailable.

1. **Setup** opens at **Choose a scenario** without inputs. Only `EDIT` and `READY` allow [scenario edits](#1331-freezing-run-settings). For a saved report, replay or comparison side it shows [recorded inputs](#13214-manifest-and-model-card-views-manifest-model-card) when available.
2. **Run** is available from launch through completion and during replay. For a comparison side it can reuse the session's last snapshot and history if the outcome identifies the same folder and full result hash. Other saved runs must pass the [replay checks](12_logs_manifest.md#12114-replay).
3. **Results** and **Compare** are unavailable from `STARTING` through `FINALIZING`. With no run or pair open they offer a choice of saved folders. During replay **Compare** is available only for a suspended comparison. In an open comparison the selected side, initially **Baseline A**, supplies the run for the other workspaces. [Linked playback](#13213-comparing-runs-compare) shows **Plan view (PPI)**, **Beam timeline** or **Tracks** for both sides.

**Arrangement.** Each workspace keeps its layout when hidden. **Run** places controls on the left, the map in the center, observation tables on the right and the timeline below. A small window opens with **Map** and the controls. **Show** offers **All regions**, **Map**, **Tracks, Events, Resources** and **Beam timeline**. While a run starts or a recording is being indexed, the views show waiting text or an error.

**Selection and navigation.** A selection belongs to one source, which can be a document, a live run, a saved report or recording, or one side of a comparison. A map click selects the track or target under the pointer. A detection or beam sector selects its associated track, if any. In **Analyst view**, selecting a track on the map also selects its [bound target](11_evaluation_metrics.md#mdl-evl-assign-v1), and selecting a target selects its bound tracks.

A map click without an ID clears the selection. With Ctrl, a click toggles only the picked ID and leaves the selection intact if there is none. Ctrl also toggles a live track in **Tracks** or a job's track on **Beam timeline**. A target row in **Results** selects its [primary track](11_evaluation_metrics.md#mdl-evl-assign-v1) if present and, in **Analyst view**, the target itself.

**Pin record** keeps a copy for comparison with a later selection. Clearing the selection preserves the pin. **Unpin record** releases it. Returning to **Radar observations** clears selected targets and removes analyst fields and analyst-only records from the inspection.

**Back** and **Forward** restore the layout, viewpoint and selection, and the playback position for a matching recording. A new visit clears forward history. Changing the source clears the selection. Launching a run also clears the pin.

**Run identity.** The controls in **Run** show the scenario ID, policy, **Seed**, **Run number** (run index), duration in seconds and **Recording level** when available. Replay adds the save time. A [paired run](#13212-results-and-export-results) identifies **Baseline A** or **Candidate B**.

The live run carries the same [exploratory reasons](12_logs_manifest.md#alg-12-3) as its manifest. **Run record** lists them under **Limitations of this run**.

**Messages.** [Run status](#1324-run-controls-run-control) appears with the controls. Transient messages clear after a few seconds, while **Recent notices** lists up to 64 session notices, newest first.

### 13.2.1 Scenario editor (`SCENARIO`)

In **Setup** you can edit [targets and groups](10_scenarios.md#103-target-definition-schema) and preview their paths, coverage and demand for beam time. The editor changes only the [scenario layer](10_scenarios.md#eq-10-001). If two presets in `meta.presets` set the same key, the later one wins, and an assignment in the scenario overrides both.

| Source | Editor input | Save destination |
|---|---|---|
| Scenario TOML | Parsed document. A read or parse error preserves the open document. | Original or copy. |
| Supplied examples | **100 targets sharing one antenna** (`scenarios/scn_load_base.toml`) and **Follow one target** (`scenarios/scn_arc_single.toml`) open as saved inputs. | **Save scenario copy...** with a nonreserved [ID](10_scenarios.md#1022-meta) after edits. |
| **New from template...** | Unsaved copy of the selected template with a new nonreserved `meta.id` and recording level `logging.level` = `L3`. A failed read, parse or ID check preserves the open document and its validation result. | New scenario file. |
| [Run file](12_logs_manifest.md#1212-files-in-a-run-folder) `config.resolved.toml` or `scenario.resolved.toml` | `meta.resolution` = `CONFIG` or `FULL`. | **Save scenario copy...** as an ordinary scenario. |

**Reserved IDs.** A new scenario or a renamed copy cannot take one of these IDs: `SCN-BLAIR-T1` through `SCN-BLAIR-T6`, `SCN-BLAIR-ALL`, `SCN-ARC-SINGLE`, `SCN-LOAD-BASE`, `SCN-LOAD-W2-BASE` (**Two target groups with different weights**), `SCN-OVERLOAD-DEMO`, `SCN-DEMO-50AC` (**50 maneuvering targets**) and either `SCN-LOAD-` or `SCN-LOAD-W2-` followed by one or more ASCII digits.

**Read-only sources.** The editor labels a supplied example **supplied example, read-only** and a resolved file **file of a run, read-only**. It [refuses to overwrite either source](#1333-saving-scenarios).

Warnings in [**Input checks**](#1334-validation-workflow) do not block a run.

**Scenario preview** uses the trajectories and load estimate from [stage S3 of scenario resolution](10_scenarios.md#1015-resolution-stages) for the current seed and run index. No further random draws are needed. A failed check leaves no preview. Hiding [truth during a run](#1332-showing-truth) leaves the input paths visible in **Setup**.

<a id="alg-13-7"></a>
**Algorithm 13.7 BUILD_PREVIEW**

1. Pair the S3 load estimates in order with times from zero in 50,000 µs steps before $`T_{end}`$. Without an estimate the curve stays empty.
2. For each target in increasing ID order, keep its ID, name and track class. At each grid time from spawn up to but excluding stop, convert range, bearing and elevation to east, north and up at the site by [EQ-04-010](04_coordinates_earth.md#eq-04-010). Keep points at the [same grid indices as the truth trail](#1314-gui-tap).
3. For **Coverage and cues**, draw one bar per group of consecutive covered samples, from the first sample to one step past the last or target stop, whichever comes first. The right endpoint is excluded. A triangle marks the S3 [cue time](05_target_models.md#eq-05-060) if present.

**Flight paths** shows the [plan projection](#1325-plan-position-view-ppi) in km. **Preview time (s)** rounds to the nearest µs, ties up. The last path point at or before that time marks the position. The mark disappears one point interval after the last path point, or one grid step after it if the path has a single point. A short flight can have a coverage bar but no path point.

**Estimated utilization** plots the [demand for beam time](10_scenarios.md#eq-10-019) as a percentage of one antenna's capacity against time in seconds. The estimate starts with search demand. Each covered target adds the cost of one look divided by its period in the scenario's [static revisit tables](#1322-schema-generated-settings-settings), whichever policy is selected. The 100% line marks capacity. The curve gives neither measured occupancy nor a deadline guarantee. If any target class lacks a usable table, the plot reads **No load estimate**.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-048"></a>REQ-GUI-048 | The preview shall use the S3 series behind manifest `scenario.load`. | Exact agreement with independent S3 resolution on grid count, maximum, mean and first maximum time for three scenarios. | [test_world_preview.cpp](../../tests/unit/gui_editor/test_world_preview.cpp) `[gui_editor][preview][world][REQ-GUI-048]` |

### 13.2.2 Schema-generated settings (`SETTINGS`)

**Setup** builds a typed field for each element of the embedded [schema](../../schemas/config.schema.toml). The [page map](../../src/gui/editor/setup_pages.hpp) assigns controls to keys allowed in a scenario, so a new plug-in can add parameters through the schema without changing the GUI. Campaign-only keys and the reference values `vv.ref.t_hi_s` and `vv.ref.t_lo_s` have no scenario controls. Target kind determines which target fields appear, and class settings appear once per track class.

| Schema type | Control and input |
|---|---|
| `int64` | Decimal integer or, for a `_us` field, a [time with units](#1345-inputs-with-units). A time in µs also appears in seconds. In `run.end_us` a bare number means seconds. |
| `float64` | [Decimal number](#1345-inputs-with-units) that converts to finite binary64 without rounding a nonzero input to zero. |
| `bool`, `string` | Checkbox or text box. The editor marks a nonempty string that violates its pattern before validation. |
| `enum{...}` | Menu in schema order, except `logging.level` runs from `L0` to `L3`. An `ON`/`OFF` pair uses a checkbox and a sole choice displays as text. Model menus list implemented variants of active items, default first, then in registry order. |
| `array<T>` | Ordered controls of type `T` with insertion, deletion and reordering. New numbers start at zero, booleans at false and strings empty. Enum additions offer unused options. |
| `table`, `any` | Distinct nonempty bare names paired with TOML values, or one TOML value for `any`. |
| `breakpoints` | Two columns, time in µs and value. |
| `macro-list`, `turn-list` | One column per field. |

The [numeric input rules](#1345-inputs-with-units) apply to the entire entry, and the editor marks out-of-range values before [validation](#1334-validation-workflow). For `evaluation.survival.report_times_s` it sorts each new time into place, refuses a duplicate and keeps at least one time. A [scenario file can repeat a time](10_scenarios.md#1052-rule-list).

**Value and source.** A field shows the first available value from the document, resolved configuration and class or schema defaults. For an unedited setting in a validated file, [**Source**](#1334-validation-workflow) identifies the scenario, preset or default that supplied it. **Use default** removes the assignment. **Revert to saved** restores the last saved value and **Revert to template** the initial value in the new copy.

**Reference settings.** A page initially shows its main settings, the keys of the `EXPERIMENT` [layer](00_document_guide.md#07-parameter-tables), keys set by the document or a preset and keys named by validation. **Show {n} reference settings left at their defaults** reveals the others. A direct link reveals only the linked setting.

Visible fields of the `REFERENCE` layer remain locked until **Edit reference values** is enabled. Supplied examples disable the switch. `meta.resolution`, `meta.resolved_from`, `meta.generator`, `meta.campaign.*` and `logging.perf_probe` appear only if set in the document. The probe has no effect.

**Model information** lists a model's sources and explains what it simplifies and whether it affects results. **Exact values** adds its role, basis and deviations. The **Radar model** settings for [**Dwell length rule**](06_radar_sensor_model.md#eq-06-092) and [**Target echoes**](06_radar_sensor_model.md#mdl-rad-multitgt-v1) apply to every policy.

**Unused inputs.** A page hides settings that the selected variant does not use. For example, **One length for all dwells** (`BLAIR`) hides the step, maximum and margin. Explicit values stay in the file. [Resolution](10_scenarios.md#1016a-used-items-and-active-keys) omits them and reports `W-CFGINACTIVE CFG_INACTIVE_KEY`. A direct link reveals a locked row with **Remove input** if the editable document sets the value.

**Track classes** lists `aircraft` first, then the other declared or resolved classes by name. A new [class name](10_scenarios.md#1025-track_classclass) must be absent from the document's class tables. The editor writes `inherit` for a parent or `dwells = 1` to preserve a parentless table on save. Deletion removes the local table.

**Static revisit table** in **Scheduling policy** edits the [three arrays](09_scheduling_algorithms.md#923-parameters) of `alg.edf.<class>` as one row per range band. The columns give the lower edge in m, dwells per look and the period. The editor accepts the period in seconds and stores it in µs.

**Add band** and **Delete band** require equal array lengths and change all three arrays together, keeping 1 to 16 bands. An appended band copies the last count and period and starts 1 m above the last edge. An empty table starts with 0 m, one dwell and 1 s. Deleting the first band resets the next edge to 0 m.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-029"></a>REQ-GUI-029 | Every key allowed in a scenario shall have a typed control. | One field per schema element with the expected type and array element type. The visible rows and reference locks match the fixture for the initial filter. Eligible global defaults preserve validity after saving. | [test_widgets.cpp](../../tests/unit/gui_editor_panels/test_widgets.cpp) `[gui_editor_panels][widgets][REQ-GUI-029]`, [test_form.cpp](../../tests/unit/gui_editor/test_form.cpp) `[gui_editor][form][REQ-GUI-029]` |

### 13.2.3 Policy selection (`POLICY`)

**Scheduling policy** selects the plug-ins in `policy.plugins` for the three [policy layers](08_resource_management.md#861-layers). Each menu lists active registered [algorithms](../../registry/alg.toml) for that layer in ID order, including extensions. A plug-in that owns several layers appears in each corresponding menu, whether it implements separate interfaces or one `IPolicy`.

| Selector | Supplied plug-in IDs | Without a plug-in |
|---|---|---|
| **Observation requests (L1)** | `ALG-EDF-v1`, `ALG-MWMR-v1`, `ALG-VKB-v1`, `ALG-WB-v1` | One owner required. |
| **Job dispatch (L2)** | `ALG-DM-v1`, `ALG-EXT-CLASSFP-v1`, `ALG-HPEDF-v1`, `ALG-MWMR-v1`, `ALG-TB-v1`, `ALG-WEDD-v1`, `ALG-WMDD-v1` | **Non-preemptive EDF (built-in)** dispatches the eligible job with the earliest deadline. |
| **Admission and resources (L3)** | None | **No admission component** leaves PHAROS to admit every live confirmed track. |

**Ownership.** Each layer has at most one owner, and layer L1 needs one. The selectors follow the [precedence of scenario, presets and defaults](10_scenarios.md#eq-10-001), skipping unavailable or overlapping entries in `policy.plugins` without changing the file. [Validation](08_resource_management.md#865-determinism-registration-and-versions) rejects a missing L1 owner, an unregistered ID or two owners of one layer with `E-CFG CFG_PLUGIN`.

Selecting a plug-in assigns all its layers, but only the first selector it owns in L1, L2, L3 order stays editable. Replacing or clearing the owner frees all its layers. For example, choosing `ALG-MWMR-v1` for L2 fills both L1 and L2. Choosing `ALG-EDF-v1` for L1 next restores the built-in dispatch.

**Composed policy** shows the combination by its [on-screen name](09_scheduling_algorithms.md#912-layers-and-combinations), for example **Static+DM** for `ALG-EDF-v1` with `ALG-DM-v1`. A missing L1 reads `?`. The name does not use `policy.name`.

**Scenario file** writes each ID once in layer order to `policy.plugins`. For [delivery order](08_resource_management.md#86a2-hooks-and-timing), `policy.order` in the scenario takes precedence over the last preset setting it. A nonempty order keeps the surviving IDs once in their previous order and appends the others in layer order.

**This run only** leaves the file and parameters unchanged. Validation and launch receive one override as with `--set`. The assignment sets `policy.plugins` unless the scenario or a preset supplies a delivery order. In that case it sets a `policy` table with `plugins` and, for a nonempty order, `order`. Further changes use the current override order. **Use saved policy** clears the override. Supplied examples allow only run overrides.

In a [paired run](#13212-results-and-export-results) the same selectors choose the components of **Candidate B**. The choice applies to that run only, because A's inputs are protected. **Copy to B** restores A's components and order. Changing a parameter needs a scenario copy.

[Parameter forms](#1322-schema-generated-settings-settings) cover selected components and, outside a paired run, other `alg.*` tables in the file. **Scheduling options** includes [decision overhead](08_resource_management.md#mdl-rrm-decovh-v1). The policy decides whether and when to [look again after a missed detection](08_resource_management.md#mdl-rrm-relook-v1), how to handle late jobs and when to give up.

Under **Policy permissions**, `radar_control.policy_may_change` [grants](08_resource_management.md#863-prohibited-actions-and-policy_may_change) `K` (change dwell count), `SHED` (drop an admitted track) and `REJECT` (refuse admission), all three by default. In an editable file **Add required permissions** adds the permissions the component lacks.

Under **Component details ·** and the plug-in's name, the GUI combines registration and registry data with declarations from a temporary instance before initialization. The fields, including **Exact values**, cover ID, variant (document or registry default), short name, layers, required API version, dispatch rule for a supplied L2 component, required permissions, decision times in µs, counters, random number use, citations, admission release rule, basis and deviations. If inspection raises an exception, the registration, registry and variant data remain.

The permission check uses the [configuration resolved at stage S2](10_scenarios.md#1015-resolution-stages) and the classes in use, even if S3 fails. **None** means the component needs no grants. The field reads **Pending** while a check is running or out of date and **Unavailable** when it gives no usable result. Current findings can still identify missing grants.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-049"></a>REQ-GUI-049 | Each selector shall list exactly the active registered components owning its layer. | All three lists match the independent registry and registration check. `ALG-MWMR-v1` fills L1 and L2. The L1 and L3 fixture identifies L1 as the editable role. A saved L1 and L3 pair validates. | [test_policy.cpp](../../tests/unit/gui_editor/test_policy.cpp) `[gui_editor][policy]`, [test_policy_view.cpp](../../tests/unit/gui_editor_panels/test_policy_view.cpp) `[gui_editor_panels][policy][REQ-GUI-049]` and `[gui_editor_panels][policy]` |

### 13.2.4 Run controls (`RUN-CONTROL`)

**Setup** sets the inputs for the next run. The controls in **Run** let you pause, step, stop or pace the simulation and see how fast it advances.

**Seed** ($`M`$, 0 to 9,223,372,036,854,775,807) and **Run number** ($`r`$, 0 to 4,294,967,295) start from `run.master_seed` and `run.index`. A missing index gives zero. A missing seed leaves the box blank and gives [`E-CFG CFG_REQUIRED`](10_scenarios.md#1014-resolution-order-eq-10-001) without an override.

In `EDIT` and `READY`, **Scenario file** edits the document. **This run only** takes ungrouped decimal integers and [revalidates](#1334-validation-workflow) without editing the file. Each override survives file edits until cleared. Supplied examples allow only overrides. **Candidate B** uses A's values.

The [session](#1362-gui-session-file-not-simulation-configuration) retains **Output destination**, the [run folder](#1335-output-folders) root, and **Start paused**, which requests an initial pause. **Starting speed** applies to the next successful start.

**Start run** and **Start run B** commit the active input. The [start checks](#1334-validation-workflow) require a validated, saved scenario and a usable destination. In a [paired run](#13212-results-and-export-results), B must also differ from A in policy or settings.

**Resume** and the **Step** menu require `PAUSED` in both the GUI and the latest [snapshot header](#133b4-snapshot-contents). In `RUNNING`, **Pause** requires a header with a state other than `PAUSED`. A look step pauses after the whole instant containing the next matching `LOOK_END`. An event step can pause within an instant.

| Control | [Command](#133b1-commands-and-communication) | Effect when read |
|---|---|---|
| **Pause** | `PAUSE` | The engine finishes any instant in progress and holds before the next. In `STEPPING` the pause interrupts the step. |
| **Resume** | `RESUME` | Restart the pacing clock at the held time. |
| **Next observation** | `STEP_LOOK`, `ANY` | Match any job, including `SEARCH`. |
| **Next tracking observation** | `STEP_LOOK`, `TRACK` | Match only a `TRACK` job. |
| **Next observation for selected track** | `STEP_LOOK`, `TRACK_ID` and ID | Requires exactly one selected ID in the current track table. **Next observation for track {id}** matches that ID on `INIT`, `CONFIRM` or `TRACK`. |
| **Next engine event** | `STEP_EVENT` | Pause at the next [observer step boundary](#1313-engine-connection-run-observer). |
| **Requested speed** | `SET_SPEED` with $`S_{pm}`$ | Change [pacing](#133b2-pacing). A change during a pause or step takes effect on resumption. |
| **Stop run...** | `STOP` | After [confirmation](#1337-confirmation-dialogs) in `RUNNING`, `PAUSED` or `STEPPING`, return `STOP_USER` at the command check, including during a wait. |

**Starting run** marks launch. The status reads **Pausing** or **Resuming** until the snapshot reflects the change. On abort, **Stopped by user** means `ABORT_USER`, **Not saved** means `ABORT_IO` and **Run failed** covers other aborts.

**Requested speed** is measured in simulated seconds per wall second. The choices are **×0.1**, **×0.2**, **×0.5**, **×1**, **×2**, **×5**, **×10**, **×20**, **×50**, **×100**, **×1000** and **Maximum** (zero, unpaced).

**Simulation time** shows $`\max(0,t_{disp})`$ and, when known, $`T_{end}`$ in seconds. **Actual speed** gives simulated seconds per wall second, rounded to hundredths. The GUI measures the change in engine time between the newest running snapshot and the latest one at least one wall second earlier. The reading is **—** until a full window is available and **— (paused)** during a pause.

**When done** applies if **Run** is open at completion. **Stay in Run** keeps the observations open. The other choice is **Open results** or, for **Candidate B**, **Open comparison**. Automatic comparison requires B to finish successfully with a nonempty folder path different from A's.

**Run information** shows the folder, final status and the first 12 characters of each available hash. **Wall time elapsed** starts at the first snapshot the panel receives. **Configuration hash** is the [cell hash](10_scenarios.md#eq-10-003). **Result hash** requires a run ID and a nonempty hash other than all zeros. The copy buttons give the full values.

**Diagnostics** reports the [pace delay](#eq-13-010), [pace adjustment](#eq-13-011) and [missing records](#133b6-acknowledgments-and-missing-records). **Display settings** lists the [built-in values](#1361-internal-gui-constants-inf-gui-v1). Clicking a value copies it without its unit.

### 13.2.5 Plan-position view (`PPI`)

**Plan view (PPI)** shows beam aims and estimated track positions with north up and east right. The radius is **Slant range** (`SLANT`, default) or horizontal **Ground range** (`GROUND`). [EQ-13-014](#eq-13-014) and [EQ-13-015](#eq-13-015) give plot and pixel coordinates.

**Initial range.** Both live and in [replay](#13215-replay-replay), the maps use the same [receive limits](04_coordinates_earth.md#eq-04-037) and *covered maximum*, even with truth hidden. This maximum is the largest slant range of any target in coverage at its [check times](10_scenarios.md#1023-run-and-scenario), or zero if there is none. The [upper receive guide can lie beyond the fitted sector](#1341-coordinates-and-screen-transforms).

1. **Receive window** uses the shortest dwell's lower and upper limits. If the covered maximum exceeds that upper limit, the upper guide uses the larger of the upper limits for the shortest and longest dwells.
2. **Fit** encloses the sector out to the greater of [**Map range**](#1361-internal-gui-constants-inf-gui-v1) and the shortest dwell's upper limit. If the covered maximum exceeds **Map range**, the fit uses the upper guide in place of that limit.
3. Beam length and the [B-scope](#1326-b-scope-and-c-scope-b-scope-c-scope) range equal **Map range**. Both extend to the fitted radius if the covered maximum exceeds **Map range**.

Each projection starts with all applicable **Layers** enabled. The table lists the plan view layers in drawing order. Rows marked *analyst* require [**Analyst view**](#1332-showing-truth) and **Simulated positions**.

| Layer | Source and mark |
|---|---|
| **Field of view** | Rays at the radar face azimuth plus and minus the [bearing limit](04_coordinates_earth.md#451-angular-field-of-view). |
| **Receive window** | Dotted rings at the positive receive limits, labeled **Min range** and **Max range**. They keep their slant ranges when the radius is **Ground range**. |
| **Range rings** | Multiples of the ring spacing, labeled in km. Crowded rings are thinned uniformly. |
| **Beam looks**, **Latest look** | A *wedge* is the sector spanning the [two-way beamwidth](#eq-13-017) about one dwell's aim. The oldest appears first. Turning off **Latest look** hides only the newest wedge. |
| **Range gate** | The [gate](#eq-13-017) of the last started dwell of the running look. |
| **Trails** | Track position estimates recorded after processing each [look](12_logs_manifest.md#1252-columns). Both `t_term_us` and `t_post_us` must lie in the [trail interval](#1361-internal-gui-constants-inf-gui-v1) ending at $`t_{disp}`$, endpoints included. |
| **Error ellipses** | Displayed track covariance projected by [EQ-13-025](#eq-13-025) and [EQ-13-026](#eq-13-026). |
| **Trails** (*analyst*) | `TRUTH` positions of displayed targets over the same interval. |
| **Velocity leaders** | Line from a live track's [display position](#eq-13-024) to the point it would reach at its estimated velocity after the leader duration. |
| **Tracks**, **Track ended** | [State symbols](#1342-symbols-and-states) at current estimates or last positions within the [**Ended track visibility**](#1361-internal-gui-constants-inf-gui-v1) interval. Selection overrides both switches. Missing positions have no mark. |
| **Track–target link** (*analyst*) | Dotted lines joining live tracks to targets by evaluation binding. |
| **Simulated positions** (*analyst*) | [Truth positions](#eq-13-028) with a ring for a target lost by [position error (F1)](11_evaluation_metrics.md#mdl-evl-lost-v1). |

**Beam history.** The maps show up to the [16 most recent dwells](#1361-internal-gui-constants-inf-gui-v1) started by $`t_{disp}`$. The newest has the strongest fill. The live view combines retained `DWELL` rows with dwells of the running look that started after the last retained dwell. Dwells awaiting their rows have [heavier outlines](#1342-symbols-and-states). Without `dwells.csv`, [replay](#13215-replay-replay) shows one aim per started look that recorded one.

**Labels.** Hovered and selected tracks take priority, followed by boundaries, other tracks and targets. A target label requires selection or hover of the target or its linked track. If a boundary label overlaps an earlier label, the map tries one line higher, then one line lower. It omits any label that cannot fit.

The wheel zooms about the pointer. Dragging pans and cancels following. **Keep selection centered** follows the first selected track with a position, falling back to the first visible selected target.

### 13.2.6 B-scope and C-scope (`B-SCOPE`, `C-SCOPE`)

The other two maps plot **Bearing (°)** relative to the radar face against range or elevation. Both start at −60° to 60° and use [EQ-13-016](#eq-13-016). They adapt the [plan view layers](#1325-plan-position-view-ppi) to these axes.

| View | Vertical axis and field of view | Beam and uncertainty |
|---|---|---|
| **Range-bearing (B-scope)** | **Slant range (km)** from zero to beam range. Vertical bearing limits, horizontal range ticks and dotted receive limits. | A beam rectangle spans the full range and a gate rectangle only its range interval. Track ellipses use [EQ-13-030](#eq-13-030). |
| **Bearing-elevation (C-scope)** | **Elevation (°)** from the local horizontal. The frame extends 60° either side of the dashed tilt line. No range layers. | [Beam footprints](#eq-13-017) center on the aim with half the two-way beamwidths as semiaxes. Missing widths give a cross. Track ellipses use [EQ-13-027](#eq-13-027). |

**Fit** on the C-scope uses the elevation frame when no tracks are present. With tracks it encloses their elevations and the face tilt. After a fit with no tracks, the first tracks trigger another fit unless the user pans or zooms. The following display constants have no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Elevation margin | 2.5° | Extend both ends of the fitted elevation interval. |
| Elevation increment | 5° | Round the extended lower bound down and the upper bound up to these multiples. |
| Detection history | 5 s | Include dwell starts from this far before $`t_{disp}`$ through $`t_{disp}`$, both endpoints included. |

**Detections (last 5 s)** plots each [`DET` record](12_logs_manifest.md#1242-detectionscsv) in that interval with finite `b_rad` and `e_rad`. The [cross](#1342-symbols-and-states) extends one standard deviation each way in bearing and elevation (`sigma_b_rad` and `sigma_e_rad`, zero if missing). A search look [takes no measurement](12_logs_manifest.md#124-dwellscsv-and-detectionscsv) and adds no detection.

The `assoc` field determines the fill. A filled dot means assignment to the scheduled track (`OWN`) or an opportunistic assignment to another track (`OPPORTUNISTIC`). An open dot means no assignment (`NONE`) or an assignment to another track that leaves it unchanged (`CONSUMED`). The readout includes truth fields only with [truth shown](#req-gui-022).

### 13.2.7 Beam timeline (`GANTT`)

**Beam timeline** shows when a job could use the antenna and when it did. Each individual execution bar represents one look, including all its [dwells](08_resource_management.md#eq-08-001).

The **Rows** setting determines how the timeline groups [job reports](12_logs_manifest.md#1251-row-rules), [events](12_logs_manifest.md#1232-event-table) and current jobs.

| Rows | What appears, in order |
|---|---|
| **Job kind** (`KIND`, default) | **Search**, **Start tracks**, **Confirm tracks**, **Track**, **Decision holds**, **Reserved**, **Switching**. |
| **Shared antenna** (`BEAM`) | One lane for all activity. Idle time leaves it empty. |
| **Selected track** (`TRACK`) | One lane per distinct selected track by increasing ID, with release, deadline and recent track ends. Excludes search, holds, reservations and decision reports. Defaults to **Job kind** without a selection. |

The queue lists unstarted jobs (`PENDING`, `RELEASED`) with ID, kind, track ID, release and deadline (s). Sorting by effective release (default), deadline or ID breaks ties by increasing ID and leaves dispatch unchanged.

**Intervals and markers.** The table gives the interval or instant that each [timeline symbol](#1342-symbols-and-states) marks. Switching takes $`t_{sw}`$. The timeline has two scales, individual bars and [aggregated columns](#eq-13-004).

| Item | Interval or instant |
|---|---|
| Completed look | Each `DONE` interval $`[s_J,f_J)`$ splits at $`\min(f_J,s_J+t_{sw})`$ into switching and dwell time. Wait is $`s_J-r_J`$. |
| Running look | The same split up to `busy_until_us` or, if that is no later than the start, up to the start plus `exec_us`. An outline marks the look at both scales. |
| Dwell edges | For a running look other than search, the first dwell start plus $`0,\ldots,k`$ multiples of $`t_{d,J}`$, through $`t_{disp}`$. |
| [Decision hold](08_resource_management.md#eq-08-031) or [reserved search block](08_resource_management.md#eq-08-005) | From `STOP_START` to `STOP_END` of the same kind, or `BLOCK_START` to `BLOCK_END` of the same number. Until the end event arrives, the bar extends to the planned end (`i1` or `i2`, respectively) or, if absent, to the displayed time. |
| **Late job** | Positive `lateness_us` gives an outline around the dwell portion of an individual bar and a mark at the finish at either scale. In **Selected track** a late marker alone in its pixel also shows lateness in ms if space permits. |
| **Release delayed** | A dotted line joins the requested release to the effective release, with a marker at the latter. |
| **Canceled or discarded job**, **Policy decision** | `t_term_us` for cancellation or discard, event time for `DECISION_REPORT`. |

**Window.** [**Timeline history** and **Timeline look-ahead**](#1361-internal-gui-constants-inf-gui-v1) set past and future widths $`W_p,W_f`$. With **Timeline follows current time**, the window runs from $`t_L=\max(0,t_{disp}-W_p)`$ to $`t_R=t_L+W_p+W_f`$.

Outside [linked playback](#13213-comparing-runs-compare), **100 targets sharing one antenna** opens at a scale that shows individual jobs when both widths have their defaults. Zoom spans range from 10 ms to 1,200 s. Panning stops following. **Reset view** restores both widths and following, while **Fit full run** shows zero through $`T_{end}`$.

<a id="eq-13-001"></a>
**EQ-13-001 Time to pixel** [D]

```math
x(t)=X_0+\frac{(t-t_L)N_{px}}{t_R-t_L}.
```

$`X_0`$ is the lane origin and $`N_{px}`$ its width in whole pixels.

When the shortest dwell would be narrower than **Minimum dwell width**, the timeline *aggregates* jobs. Each column then shows the share of its time that each activity occupied.

<a id="eq-13-004"></a>
**EQ-13-004 When to aggregate** [D]

```math
\mathrm{aggregate}\iff(t_R-t_L)m_{px}>N_{px}\,t_{\min}.
```

Here $`t_{\min}`$ is the shortest dwell in µs and $`m_{px}`$ is **Minimum dwell width** (default 2 px). Equality preserves individual bars.

<a id="eq-13-002"></a>
**EQ-13-002 Column boundaries** [D]

```math
q_{px}=\left\lceil\frac{t_R-t_L}{N_{px}}\right\rceil,\qquad
a_\ell=q_{px}\left(\left\lfloor\frac{t_L}{q_{px}}\right\rfloor+\ell\right),
\quad \ell=0,\ldots,N_{px}+1.
```

Edges $`a_\ell`$ stay on a grid of width $`q_{px}`$ µs anchored at zero as the window pans.

<a id="eq-13-003"></a>
**EQ-13-003 Occupied fraction of one column** [D]

```math
f_{\omega,\ell}=
\frac{\sum_{g\in\mathcal G_\omega}
\lvert[s_g,e_g)\cap[a_\ell,a_{\ell+1})\rvert}{q_{px}},
\qquad \ell=0,\ldots,N_{px}.
```

$`\mathcal G_\omega`$ contains the lane intervals $`[s_g,e_g)`$ of kind $`\omega`$. Even a column cut by the edge of the window counts the entire interval between its grid lines.

<a id="alg-13-2"></a>
**Algorithm 13.2 GANTT_LANE**

1. For individual bars under [EQ-13-004](#eq-13-004), clip and apply [EQ-13-001](#eq-13-001). At a visible end subtract one scaled pixel (rounded, minimum 1 px), at most half the width. Draw at least two scaled pixels.
2. For aggregation, sum integer overlaps on the [grid](#eq-13-002) for [EQ-13-003](#eq-13-003). Clip $`[x(a_\ell),x(a_{\ell+1}))`$ to the lane. Skip empty columns. Merge adjacent columns with identical totals by kind for drawing only.
3. In **Shared antenna**, draw fixed bands in **Job kind** order from the top so position identifies the activity [A]. In **Selected track**, stack the shares from the bottom in the order `TRACK`, `INIT`, `CONFIRM`, switching. Each nonzero share gets at least one scaled pixel of height if space permits.
4. At either scale group markers by kind and lane pixel. Center the earliest in that pixel and label the count if it fits.

**Two columns drawn as one.** With **Shared antenna** selected, take a 2 s window starting at zero with a width of 1,000 px, $`m_{px}=2`$ and $`t_{\min}=1{,}000`$ µs. The shortest dwell spans 0.5 px, so the view aggregates with $`q_{px}=2{,}000`$ µs. Starting at zero, alternate search and tracking twice, 1,000 µs per job with zero switching time. Each of the first two columns has 50% search and 50% tracking. The view draws them together but reports each separately [D].

**Selection.** Pointing at a column gives each activity's time and share in that lane. Selecting it gives totals for the entire antenna. **Idle** is the interval length less the busy time. It requires an interval within $`[0,t_{disp}]`$, busy time no greater than its length and no [gaps in the records](#133b6-acknowledgments-and-missing-records) in `LOOK` or `EVENT`. If either history has dropped rows, the interval must start at or after its first retained time.

In **Interval totals**, the GUI sums activity times in **Job kind** order, then adds **Idle** if known. To limit rounding error on intervals of at least 1 s, it rounds the cumulative times before and after each row to ms, ties up, and displays the difference. Durations below 1 ms enter the sum but skip this rounding.

The bracket keys step by job ID through the lane entries and the part of the sorted queue within **Maximum queue rows**. A click in an aggregated column selects the interval and the nearest job within $`q_{px}`$ of the pointer time, the first on a tie. Neither action selects a job requested after the displayed time.

| Source | Limits on jobs and interval totals |
|---|---|
| Live | The timeline reaches back only through the [retained history](#133b6-acknowledgments-and-missing-records). |
| Ended in **Run** | Without an `END` snapshot the queue count is dated at the last update. |
| Stopped live | If the stop came after the last snapshot and no look was running, **Idle** is unavailable beyond the last recorded look. |
| [Replay](#13215-replay-replay) | Individual bars can extend into the future. A job requested later has no release or deadline marks yet. Before the end of playback, the details mark a waiting `TRACK` job's recorded dwell count **(final)** if a later revision may have set it. At `logging.level` = `L2` that is always the case, at `logging.level` = `L3` only if such a revision exists. |
| Stopped replay | At `logging.level` = `L2`, jobs still waiting at the stop are missing. The queue count ends in **recorded** until the end of playback, then reads **not recorded**. **Idle** is unavailable past the last recorded look, or throughout if none was recorded. At `logging.level` = `L3`, an unknown dwell count reads **Unavailable**. |

`Ctrl+C` copies the [exact values](#1344-displaying-and-copying-numbers) of the selected record or just `[a, b) µs` for a column. The job fields appear in this order.

```text
job_id  task_kind  track_id  release_req_us  release_us  deadline_us  start_us  end_us
lateness_us  k  dwell_us  wf0  clamped  job_state  end_cause
```

### 13.2.8 Track table (`TRACKS`)

The **Tracks** table lists each track's estimate and the time left to serve its next job. Initially it shows **Track ID**, **Slack**, **Status**, **Slant range** and **Next deadline**. Gray rows for ended tracks remain through the **Ended track visibility** limit unless a current row has the same ID.

The *last own look* is the latest retained `DONE` row for the track with `end_us` at or before $`t_{disp}`$. The 21 [columns](../../src/gui/panels/tables/track_table.cpp) use parentheses for units. Groups 15–18 require [**Analyst view**](#1332-showing-truth).

| Group | Column | Source or calculation |
|---|---|---|
| 1 | **Track ID** | Track number. |
| 2 | **Status** | **Acquiring** or **Confirming** by phase. After confirmation, **Predicting (no detection)** for a positive streak of missed detections, else **Confirmed**. **Ended** gives the reason on hover. |
| 3 | **Class** | Track class, last known class for an ended track. |
| 4 | **Slant range** | [EQ-04-009](04_coordinates_earth.md#eq-04-009) on estimated position, km to three decimals. **Pending** if missing on a current row. |
| 5 | **Bearing**, **Elevation** | Same transform, degrees to three decimals. |
| 6 | **Speed** | Euclidean norm of estimated velocity in m/s, one decimal. |
| 7 | **Existence probability** | Last own look's `p_exist`. |
| 8 | **Estimated detection probability** | Last own look's `pd_hat_used`. |
| 9 | **Consecutive looks without detection** | `consecutive_misses`. |
| 10 | **Looks with detection** | Grouped `n_hits` of `n_looks`. Copy as `n_looks/n_hits` without grouping. |
| 11 | **Last look** | `t_last_look_us`. |
| 12 | **Next deadline**, **Slack** | Pending deadline first, then running job. |
| 13 | **Relative deadline** | Last own look's `rel_deadline_us`. |
| 14 | **Last normalized innovation squared (NIS)** | Finite `nis_last` with positive `nis_dim` for a current track, two decimals. |
| 15 | **Target ID** | Label of the bound target. Copy the number. |
| 16 | **Position-error loss** | **OK** or **LOST** for failure F1, with loss time in seconds if known. |
| 17 | **Bearing aim error**, **Elevation aim error** | Last own look's `aim_err_b_bw`, `aim_err_e_bw` in beamwidths, three decimals. |
| 18 | **Maneuver accel.** | Last own look's `truth_a_mps2` in m/s², two decimals. |

**Slack** in µs is $`d_J-t_{disp}`$ less the remaining execution time. A waiting job needs $`C_J=t_{sw}+k\,t_{d,J}`$ ([EQ-08-001](08_resource_management.md#eq-08-001)), using the first queued job with the same track, release and deadline. If no deadline is pending, the track's running job needs $`\max(0,f_J-t_{disp})`$. A deadline without a known execution time gives **Unavailable**.

| Source | Track data and limits |
|---|---|
| Live | The snapshot gives the estimate, counts, phase, times, NIS and, in **Analyst view**, target binding and loss. **Last look** gives the first dwell start. Only unstarted `TRACK` jobs supply pending deadlines. |
| Ended or stopped in **Run** | Without an `END` snapshot, the footer dates counts at the last update. |
| Replay | [Replay reconstructs the tracks](#13215-replay-replay) from the files. If a stopped run has no rows in `tracks.csv`, only recently ended tracks appear and the footer omits the live count. |
| Ended tracks and replay | The last own look gives `start_us` for **Last look**, `nis` and, unless a [final binding](#13215-replay-replay) is available, `truth_target_id`. Ended rows also take position, velocity, `cons_miss` and, absent evaluator state, `f1_lost` from that look. |

**Filters and order.** Class, status and **Has a late job** combine. The last filter requires an unstarted or running job with $`d_J\lt t_{disp}`$. Ascending **Status** puts acquiring tracks first, then confirming, confirmed, predicting and ended tracks. In either direction empty cells come last and ties keep increasing ID order.

### 13.2.9 Resources (`RESOURCES`)

The **Resources** view compares the antenna time used with the time requested. *Occupancy* is the fraction of elapsed time spent on each activity. *Requested utilization* adds the demand of eligible tracks to the declared search share and can exceed 100%.

**Occupancy.** The [tap](#1314-gui-tap) and replay divide time into [bins](../../src/app/occupancy.hpp) for the seven activities of [EQ-08-038](08_resource_management.md#eq-08-038). A look splits at $`s_J+t_{sw}`$ into switching and dwell time. A decision hold or reservation counts from its start event to the planned end in `STOP_START` (`i1`) or `BLOCK_START` (`i2`), respectively.

<a id="eq-13-005"></a>
**EQ-13-005 Beam time by activity** [D]

```math
\begin{aligned}
B_j&=[j\Delta_u,(j+1)\Delta_u)\cap[0,\min(T_{end},t_c)),\\
O_\omega[j]&=\sum_{g\in\mathcal G_\omega}\lvert[s_g,e_g)\cap B_j\rvert,\\
O_{idle}[j]&=\lvert B_j\rvert-\sum_\omega O_\omega[j].
\end{aligned}
```

Bin indices $`j`$ start at zero. $`\Delta_u`$ is **Beam occupancy interval** and $`t_c`$ is the time covered. $`O_\omega[j]`$ sums whole µs over the antenna's [intervals](#eq-13-003) of kind $`\omega`$.

When a snapshot follows a completed instant, the tap closes full bins in order up to, but excluding, the first bin a running look still occupies. A closed bin never changes. A snapshot within an instant (`STEP`) updates open bins without closing any.

The chart stacks busy shares from the bottom in [**Job kind** order](#1327-beam-timeline-gantt), with idle time above. When bins are narrower than a pixel, the chart groups them from bin zero, rounding the number of bins per pixel up. Each share uses the available duration of the group. A dotted left edge marks an open bin. A crossed outline marks missing bins, which contribute neither time nor duration.

A short final bin uses its actual duration. For example, with 1 s bins and a run ending at 2.25 s, bin 2 spans 250 ms. If tracking is the only activity and uses 100 ms in that bin, its share is 40% and idle time is 150 ms [D].

The readout includes idle time. **Copy exact value** gives the [`OCC` fields](#1314-gui-tap) for each available bin in the group, the index followed by eight durations in µs.

**Metrics.** The cutoff $`t_{cut}`$ is the last time included in a calculation. For a positive cutoff, a worker applies the evaluator's [`rt_metrics`](../../src/eval/rt_metrics.hpp) to the records received so far. It recalculates when inputs change, at most as often as **Table refresh rate** allows. If a calculation fails, the view marks the last successful result and its cutoff.

| Run state | Occupancy bins | Metrics and counters |
|---|---|---|
| Live | Through $`t_c=t_{last}`$, including the elapsed part of a running look. | Through $`t_{cut}=\min(t_{disp},T_{end})`$ when submitted. Snapshots supply warnings, plug-in totals and track classes. |
| Ended live | All bins close through $`T_{end}`$. | A last calculation runs through $`T_{end}`$. In `FINISHED` a nonempty `DONE` gives readable [`summary.csv`](12_logs_manifest.md#1264-summarycsv) rows priority. A note identifies a final calculation without a summary. |
| Stopped live | Bins close through $`t_{last}`$, including elapsed time on a running look. | Through the last snapshot time. Without an `END` snapshot the view dates the last update. |
| Replay | A whole bin appears once its start precedes $`t_{disp}`$. | Through $`t_{disp}`$, with track classes from `tracks.csv`. A backward seek discards later results. At $`T_{end}`$ the summary takes priority. Warnings come from `WARNING` events until the end of playback, then from the `WARN_COUNT` totals if available. Plug-in totals appear at `PLUGIN_COUNT`. |
| Stopped replay | Bins close at the recorded stop time if nonnegative. At `logging.level` = `L2` a missing last look counts as idle. | A note identifies an incomplete queue. At `logging.level` = `L3` [replay](#13215-replay-replay) can recover a completed or running look. |

**Jobs through the cutoff.** The worker uses the [records for the real-time metrics](11_evaluation_metrics.md#mdl-evl-rt-v1) through $`t_{cut}`$. Jobs still waiting come from the [timeline queue](#1327-beam-timeline-gantt) with their current release, deadline, dwell count and dwell length. `JOB_REQUEST` supplies the original deadline and release mode. Without it, the current deadline stands for the original and the mode is the queued mode for a waiting job or `PERIODIC` for a report. A look still running at the end contributes elapsed time to occupancy (36–41) without counting as completed. Live values can change until the run ends.

**Requested utilization.** **From recorded jobs** follows [EQ-11-032](11_evaluation_metrics.md#eq-11-032) in steps. **Seen by the policy** samples [EQ-08-039](08_resource_management.md#eq-08-039) once per observed live snapshot. Only this curve undergoes [display reduction](#1352-display-reduction).

| Missing information | Limit on displayed values |
|---|---|
| No `L3` event detail | Metrics 79, 83, 84 and 86 and the explicit tracking request count need events that the live display omits at every recording level. A summary can supply the four overall metrics. Replay can calculate them at `logging.level` = `L3`. |
| Waiting `TRACK` job with unknown dwell count | The earliest request time among such jobs limits the demand curve. |
| Incomplete queue in a stopped replay at `logging.level` = `L2` | The GUI checks the whole recording for the earliest time a job request could be missing. For each confirmed or admitted track, all jobs requested before the start of its last completed tracking look, or before its confirmation or latest admission if that is later, are on record. The earliest of these times limits the curve. Deferred tracks and tracks that ended before the last recorded completion are left out. |

If the earliest limit precedes $`t_{cut}`$, the curve ends there and the view withholds mean and end utilization (42 and 43). A separate note identifies missing look or event records.

**Tables.** [Viewpoint restrictions](#1332-showing-truth) apply to counters and warnings. The view counts `DEADLINE_MISS` events separately from job-based ratios.

| Measurements | Source |
|---|---|
| Occupancy | [36–41](11_evaluation_metrics.md#eq-11-031) include switching in each look and combine initiation and confirmation. The declared share is comparable to search (38) plus reservations (39). |
| Deadlines | [27–31 and 87](11_evaluation_metrics.md#eq-11-029) give tracking and search deadline misses and completed tracking lateness. [83–86](11_evaluation_metrics.md#eq-11-057) cover requested deadlines, postponement, cancellation and departure from implicit deadlines. Only 27 splits its numerator into `DEADLINE_MISS_EXECUTED` and `DEADLINE_MISS_UNEXECUTED`. |
| Revisit | [76–79](11_evaluation_metrics.md#eq-11-030) use confirmed spans and `TRACK` jobs, overall and by class. The view shows the mean (76), quantiles and maximum from 77, and mean longest update gap (79). Unknown classes enter only **All classes**. |
| Jobs and delays | The table counts completed, discarded and canceled jobs by kind. `N_JOBS_UNSERVED` is **Pending** until the run or playback ends, then counts waiting jobs in total and by kind, or reads **Not recorded** for an incomplete queue. `N_CLAMP` counts delay events across kinds. [44](11_evaluation_metrics.md#eq-11-057) counts tracking delays per tracking job and can exceed 100%. |
| Counters | The compact table labels counts **Engine** or **GUI estimate** and uses a dash for the source of a missing value. Plug-in rows give the counter name, sum and component short name or, when the name is missing, the component index. |

The [final check](#req-gui-015) matches the last calculation to `summary.csv` by metric number or by count name and group. Values must be present on both sides or absent on both. Present values must match bit for bit, treating both zeros alike. For ratios and root mean squares it also compares `a` and `b`, for means `y`, for quantiles the sample count `n` (zero if undefined) and for counts `n`.

Without `L3` events the check excludes metrics 79, 83, 84 and 86. The split counts, `N_TRACK_JOBS_EXPLICIT`, `STOP_TIME_DECISION_US` and demand steps have no summary rows.

### 13.2.10 Event console (`EVENTS`)

The **Events** view lists retained events in record order with **Time (s)**, **Event**, **Track ID** and, in **Analyst view**, **Target**. The **Columns** menu adds **Job ID**, **Detection ID**, **Reason**, **Issue code** and **Event number**, the record sequence. Selecting a row opens its [recorded fields](12_logs_manifest.md#1233-columns) in the details.

| Source | Rows and effect of selection |
|---|---|
| **Setup** | The [**Input checks** pane](#1334-validation-workflow) lists the findings of the last completed check. |
| Live, ended or stopped in **Run** | Events through [level `L2`](12_logs_manifest.md#1232-event-table) appear regardless of recording level. Selection stops timeline following and sets the left edge to the event time minus $`W_p`$, floored at zero. |
| Replay | All recorded events, including `JOB_REQUEST` at `logging.level` = `L3` and archived names such as `RELOOK_ADVANCE` in older recordings. Future events are dimmed and the first displayed row at or after $`t_{disp}`$ is marked. Selection pauses replay and seeks to the row, preserving the timeline's follow setting. |

The GUI applies the [viewpoint restrictions](#1332-showing-truth) before filtering, selection and copy.

**Filters.** Event, source and **Issue code** match exactly, as do nonnegative integer track and job IDs. These filters combine with **Severity** (`W-` or `E-`) and **Find event**, a substring search ignoring ASCII case.

| Text searched | Condition |
|---|---|
| Recorded and displayed `event`, `source`, `reason`, `code`, `tag`, event names with underscores replaced by spaces, warning titles including target names in `W-MINSEP` | Even with the column hidden, subject to the viewpoint. |
| Target label | **Target** enabled. |
| Time in displayed seconds or integer µs, track, job, detection and event numbers | Respective column enabled and query contains only digits and periods. Argument values are outside the search. |

**Arguments.** The details name the [arguments](12_logs_manifest.md#1232-event-table) of the selected event or warning in [display units](#1344-displaying-and-copying-numbers). For example, `JOB_REQUEST` shows `i1` and `i2` as **Release** and **Deadline** in seconds. `PLUGIN` reads **Policy interface** as a source and **Canceled by the policy** as a reason.

**Go to time (s)** uses [unit input](#eq-13-023), assuming seconds if the trimmed text ends in a digit. It selects the first displayed event at or after that time. Invalid input or no match gives a message without changing selection. A row selects its visible positive track ID and nonnegative target ID, clearing either if absent. Cell copy gives the recorded value or event number.

### 13.2.11 Target detail (`TARGET-DETAIL`)

**Track history** and **Target history** show how detections and estimates relate to job timing, with selected histories side by side. **Radar observations** gives each distinct selected track its own pane.

**Analyst view** groups tracks by target, starting with selected targets. A selected track opens the pane of its bound target or, without a binding, the target in its last indexed `truth_target_id`. An unbound track with no such ID keeps its own pane. A target pane lists all matching tracks by increasing ID. For positive target IDs, truth curves use only rows naming that target. For target zero and track panes they use the track's look rows and its dwell rows with `truth_bound` = 1.

**Time and records.** Plots in a pane share a simulation time axis in seconds. Points through $`t_{disp}`$ use `t_term_us` from [`looks.csv`](12_logs_manifest.md#1252-columns) or `start_us` from [`dwells.csv`](12_logs_manifest.md#1241-dwellscsv). **Track history** lists jobs newest first with **Ended (s)**, **Job ID** and **Status**.

Jobs still waiting at scenario end show a dash under **Ended (s)**. Replay has dwell rows only at `logging.level` = `L3`.

**Plots.** Six plots appear in both viewpoints and five more in **Analyst view**. A plot without points through the cutoff reads **No records**. The table lists [source columns in copy order](../../src/gui/panels/detail/detail_plots.cpp), from `looks.csv` unless indicated.

| Plot | Source columns | Values and limits | View |
|---|---|---|---|
| **Detection statistic** | `y0_lin`–`y5_lin`, `snr_lin`, `threshold_lin`, `combine`, `detected` | `DONE` only, in dB. Plot `BLAIR-OR` dwell scores together at report time or the [`NCI` statistic](06_radar_sensor_model.md#eq-06-058) of the assigned detection. Mark a missed detection (`detected` = 0) on the stepped threshold. | Both |
| **Target-bin returns** | `dwells.csv` · `truth_obs_snr_lin`, `truth_bin_det` | Target-bin statistic in dB. Filled for a detected bin, open otherwise. | **Analyst view** |
| **Measurement consistency** | `nis`, `nis_dim` | NIS with bounds for dimensions 1–3. The [per-mode gate](07_tracker_track_management.md#eq-07-064) can accept a detection whose combined NIS exceeds the gate threshold. | Both |
| **Estimate consistency** | `nees3`, `nees6` | Normalized estimation error squared (NEES) for position and for position with velocity. | **Analyst view** |
| **Track probabilities** | `p_exist`, `pd_hat_used` | Existence and estimated detection probabilities with the run's deletion threshold `tau_del`. | Both |
| **Consecutive looks without detection** | `cons_miss` | Count as steps. | Both |
| **Revisit timing** | `interval_us`, `rel_deadline_us`, `lateness_us` | Interval and lateness as points, relative deadline as steps, in ms. | Both |
| **Dwells and look duration** | `k`, `start_us`, `end_us` | `DONE` only. Count as steps. Right axis in ms, subtracting start from end in integer µs first. | Both |
| **Pointing error** | `aim_err_b_bw`, `aim_err_e_bw`, `aim_err_r_m` | Bearing and elevation in beamwidths. Range in m on the right. | **Analyst view** |
| **Estimation error** | `est_err_pos_m`, `est_err_vel_mps` | Position in m and, on the right, velocity in m/s. | **Analyst view** |
| **Target maneuvers** | `truth_a_mps2`, `man0`–`man3` | Mark set flags on the acceleration curve in m/s². Draw up to four `evaluation.acc.maneuver_thr_mps2` thresholds. | **Analyst view** |

**Scales and references.** A linear value $`z>10^{-10}`$ gives $`10\log_{10}z`$ dB, with −100 dB at or below that limit. Consistency lines are the 0.025 and 0.975 chi-square quantiles for a **single sample** [D]. They use 1, 2 or 3 degrees of freedom for NIS and 3 or 6 for NEES. For example, the three-dimensional position NEES lines are at 0.216 and 9.348 [D].

**Readout.** The readout shows the row's visible fields, including `dwell_us` for jobs.

**Copy visible series** includes points in the time window through $`t_{disp}`$, even those omitted by [display reduction](#1352-display-reduction). The CSV has one row per contributing record in record order. It starts with `t_term_us`, `track_id`, `job_id` for looks or `start_us`, `track_id`, `job_id`, `idx` for dwells, then the shown series' source columns in table order. A row with a selected cell that cannot be copied is omitted.

### 13.2.12 Results and export (`RESULTS`)

The **Results** view shows the outcome of one run, target failures and estimated beam demand. A partial report can open even when [replay](#13215-replay-replay) cannot.

PHAROS [recognizes a saved run](../../src/gui/panels/results/report_workspace.hpp) if the first line of `DONE` starts with `status=`, if a header identifies `summary.csv`, `targets.csv` or `tracks.csv`, or if it can read a run manifest or a resolved scenario configuration.

**Run identity.** The [manifest](12_logs_manifest.md#1271-fields) gives scenario, policy, master seed, run index, duration, recording level, status and result hash. A valid `DONE` alone gives the status and result hash. Verification requires both files, a matching manifest byte hash and [agreement on status and result](12_logs_manifest.md#1213-completion-and-done). Otherwise **Unverified run record** appears and manifest values take precedence.

The report lists exploratory reasons, deviations, policy permissions and components that declare access to the target class. It flags any violations of the source model's limits on slant range, elevation or bearing. Without manifest flags it can use `model_card.md`. **Result hash**, **Configuration hash** (full configuration hash) and **Export configuration hash** (cell hash) show the first 12 characters. **Copy** gives the full hash. **Build revision** includes the first 12 characters of a nonzero commit. [Repeated runs](#133a2-transitions) show both result hashes.

The summary gives the recorded stop time when known and explains the stop unless the user requested it. **Stop details** shows the recorded code, rule and message when available.

**Run summary** combines the following values. The tables load independently, so damage to one leaves the others readable.

| Quantity | Source and calculation |
|---|---|
| Target counts | Count `FAILED`, `CENSORED` and `EXCLUDED` in [`targets.csv`](12_logs_manifest.md#1262-targetscsv) by `state`. The first two sum to the number evaluated. |
| **Tracking deadline-miss ratio** | [`summary.csv`](12_logs_manifest.md#1264-summarycsv), group `ALL`, `DEADLINE_MISS_FRAC`. Show `value` as a percentage to two decimal places and, for integer counts, `a` of `b` jobs. |
| **Mean requested utilization** | `U_NOM_MEAN_FRAC` for `ALL`, same percentage format. This [estimate from deadlines](11_evaluation_metrics.md#eq-11-032) represents requested beam time only for deadlines one revisit interval after release. |
| **Warnings at start** and **Warnings during the run** | Count `validation` entries with `code` starting in `W-`. For the run, sum nonnegative integer `WARN_COUNT` values across groups with a separate [hidden subtotal](#1332-showing-truth). |

The **Metrics** table lists visible values by metric, group and form, with `n` and, for `RATIO`, `a` and `b` in the details. Labels use recorded acceleration thresholds and percentiles. Search matches metric or group by token or name, ignoring ASCII case. Numeric sorting preserves file order for ties and puts invalid or missing values last.

The **Recorded tracks** table lists `track_id`, final status, creation, confirmation and end times and end reason from [`tracks.csv`](12_logs_manifest.md#1261-trackscsv). Details omit `run` and unknown fields, but the exact values retain them. Both displays respect the viewpoint. `n_opp` counts looks on other tracks that updated this track.

The **Target outcomes** table shows state, decision time `t_evt_us` and `primary_track_id` by `target_id` in both viewpoints. **Outcome** filters by population. `EXCLUDED` means unscored and `CENSORED` reads **Ended without scored failure**. For `FAILED`, `cause` gives the [first failure](11_evaluation_metrics.md#1151-failure-causes) and `sub` refines it. **Failure cause** lists nonempty categories in this order.

| Cause | Label |
|---|---|
| `F0` | **Never confirmed** |
| `F1` | **Position-error loss** |
| `F2A` | **Primary track deleted near target** |
| `F2B` | **Primary track deleted off target** |
| `F3` | **Policy rejection or drop**, with **Refused by the policy** for `REJECT` and **Dropped by the policy** for `SHED` |

**Evaluation record** says whether `eval_events.csv` holds the same decision. **Analyst view** also shows its fields. **Inspect this time** opens the decision time in retained data or replay when available.

The list under **Recorded events near this time** shows up to six events of the primary track within 1 s of the decision. **Analyst view** also includes the target's own events. Rows naming another target are excluded. The nearest events qualify, with ties and display order following file order.

In **Analyst view**, the **Target lifetimes** plot shows coverage from `t_in_us` to `t_out_g_us`. For a primary ID the upper lane uses `t_create_us` to `t_end_us` from `tracks.csv`, or `t_conf_us` to `t_del_us` from the target if the track row is absent. The lower lane shows other tracks matching `bind_target_id`.

The GUI clips intervals to the run, using run end for a missing end time and omitting empty spans. Loss and censoring are marked at `t_f1_us` and `t_evt_us`, respectively. A deletion mark at `t_del_us` requires a nonempty `del_reason` other than `SCENARIO_END`.

**Export displayed series...** saves two counts over time, derived from the plotted intervals. It needs a verified report in **Analyst view**, an output root and at least one matching target. `COVERED_TARGETS` counts the filtered coverage intervals and `TRACKED_TARGETS` the primary track intervals, including each start and excluding each end. The `t_us,value` rows give the count at zero and then each change, combining simultaneous starts and ends.

Each `<out_root>/gui_export/h<hash12>/<scenario_id>_s<M>-r<run>_RESULTS_<series>.csv` uses the [cell hash prefix and run index format](#eq-13-006). Its companion `.json` identifies the run by `result_hash` and `config_hash` (full configuration hash) and records `spec_version` and `view` = `ANALYST`.

The GUI asks before replacing files and asks again if one of the other files has appeared meanwhile. A failed export leaves the previous files in place or names the files to recover.

**Run again with another policy...** prepares a *paired run*. **Candidate B** starts from the scenario of **Baseline A** with the same master seed and run index. A must be a verified `OK` run with a layer L1 owner, readable summary and target tables and successful [comparison folder checks](#13213-comparing-runs-compare). If A is the run that just finished in this session, its folder must hold the result hash of that run.

For the run that just finished, PHAROS first checks the scenario open in the editor. If needed, it searches the scenario library and then recent scenarios for A's input file. The file must match a recorded input hash. With A's master seed, run index, policy and delivery order it must reproduce the full configuration hash and the same input hashes in any order, including repeats. A change in the resolved settings requires a fresh baseline.

B can start after validation if its policy components or delivery order differ from A's. A modified scenario copy also qualifies if its resolved settings differ outside `meta`. The copy needs a new, nonreserved ID and a location outside A's folder.

Before B starts, the GUI checks A's manifest byte hash again, then the scenario source, master seed and run index, destination and qualifying change. The two run folders must be distinct and neither may contain the other. **Run independently** keeps B's inputs and ends the pairing.

With [**When done**](#1324-run-controls-run-control) set to **Open comparison**, the GUI opens the pair when B ends `OK` in **Run**.

### 13.2.13 Comparing runs (`COMPARE`)

**Compare** measures the change from baseline A to candidate B. Opening the pair, matching targets and ranking policies each require different evidence.

**Choosing runs.** With A selected, the chooser lists other `OK` runs with verified completion records two or three folder levels below the output root. Matches on scenario, master seed and run index come first. A pair from the chooser requires equal scenario IDs.

**Opening a pair.** The GUI checks the folders before comparing the two runs.

1. A and then B must pass the [comparison folder checks](12_logs_manifest.md#12114-replay) at any recording level, including the entries for `summary.csv` and `targets.csv`. The GUI reports the first failure in each folder. If both pass, it reports every failed condition in steps 2 and 3.
2. Both runs must have status `OK`. One message names both statuses on failure.
3. The master seeds must match and the run indices must match. Each difference gives a separate reason.

An unreadable summary or target table disables only that table for the pair. If either run cannot open for [replay](#13215-replay-replay), the report stays open and **Linked playback** names the side and the reason.

[**Run folder**](../../src/gui/panels/compare/compare_report.cpp) gives both full paths. The GUI checks a replacement pair for the same scenario ID before closing the current pair. B of a [paired run](#13212-results-and-export-results) can have a new scenario ID.

**Simulated worlds** match for equal, nonempty `results.streams.truth.digest` values. This permits pairing by target ID. **Results identical** requires equal, present result hashes and an empty list of setting differences, even across builds.

The **Input differences** table compares the settings of `config.resolved` covered by the [hash of the result settings](12_logs_manifest.md#eq-12-013). It lists differences in order of dotted path, treating each array or empty object as one value. The exact values for a selected setting include the recorded path and both inputs.

A selector that only one run records is omitted if it names the rule that the other run followed without it. This applies to `DEFER-MINREV` for `models.MDL-RRM-OVERLOAD-v1` and `NOMINAL` for `models.MDL-RRM-RELOOK-v1`. For `BLAIR` of `models.MDL-RAD-DWELL-v1` and `SUPERPOSE-ALL` of `models.MDL-RAD-MULTITGT-v1`, the other manifest's `models` list must also confirm the variant.

Differences are classified to separate policy changes from changes in experimental conditions [A] (ADR-0138).

| Setting difference, in rule order | Classification |
|---|---|
| 1. `policy.*`, `alg.*`, `models.ALG-*`, `models.MDL-RRM-DECOVH-v1` or `track_class.<class>.dwells`, even on one side only | Policy |
| 2. Any other setting present on both sides, including class weights and `radar_control.policy_may_change` | Outside the policy |
| 3. Any other setting on one side only | Outside the policy unless the other manifest records `W-CFGINACTIVE` in `validation` for this key or a containing table. Then it is an *inactive path*, which belongs to neither class. |

The GUI counts settings outside the policy and inactive paths together as **Radar and scenario** and marks the latter **excluded from world check**. An inactive path still prevents **Results identical** because it remains listed. The check **Settings outside the policy** gives this count and, separately, the number of build differences. The **Builds** check flags unequal or one-sided `tool.code.commit`, `tool.spec_version`, any `build` member or `registry.hash` and warns against comparing measured overhead times.

With only policy changes and equal builds the collapsed checks say **Only policy settings differ**. If only `policy.plugins` differs, layers L1 and L3 match and dispatch names differ, they say **Differs: Job dispatch (L2)**. The **Requested periods** check flags any changed shared `alg.edf.<class>.<field>`. **Scheduling overhead** requires different `models.MDL-RRM-DECOVH-v1` and nonempty `decision_kinds` for some plug-in on each side.

**Layer identity.** Two runs have the same request rule if the owner of layer L1 has the same [identity](11_evaluation_metrics.md#evl-comparable) in both manifests. The GUI compares all three layers this way in **Input differences**. Only layer L1 includes class dwell counts. For the same algorithm ID, **Policy folder changed** marks different folder checksums or a checksum on only one side.

**Ranking.** The GUI applies the [comparability rules](11_evaluation_metrics.md#evl-comparable) to each metric. A known violation gives **Not comparable** even if other evidence is missing. In particular, falling short of the required share of [declared search time](08_resource_management.md#eq-08-025) in either run blocks every metric.

Otherwise, missing evidence gives **Unknown**. A change in the policy folder alone also gives **Unknown** for metrics requiring the same layer L1. The remaining cases are **Comparable**. When ranking is blocked, hovering shows the reason. For a known violation other than the search share, the message suggests `FAIL_FRAC` for deadline comparisons or `OCC_TRACK_FRAC` for requested utilization.

The **Requested deadlines** check appears alongside **Deadlines** and **Requested utilization** only if its verdict or reason differs from **Deadlines**.

The **Metric differences** table pairs rows of the two `summary.csv` files by `metric` and `group` in A's order, then appends unmatched B rows. **B − A** subtracts the recorded values in binary64, except that nonnegative integer counts in signed 64-bit range give an exact integer difference. No difference is available for missing inputs or a nonfinite result. Fractions appear as percentages and differences in percentage points. [Formatting](#1344-displaying-and-copying-numbers) adds digits to distinguish values. Copies remain unscaled.

**At a glance** selects `DEADLINE_MISS_FRAC`, `U_NOM_MEAN_FRAC`, `FAIL_FRAC` and `FAIL_F1_FRAC` for `ALL`. The GUI hides both values and their difference if a value is missing or if both truth digests are known and differ. **All metrics** retains available values and labels differences across unequal worlds **B − A (different worlds)**. A single pair gives no confidence interval.

A displayed or copied difference also requires matching percentiles for `LATENESS_Q0_US` through `LATENESS_Q2_US` and matching acceleration thresholds for the maneuver root mean square errors (RMSE). This check is independent of ranking.

**Example.** Two deadline metrics can give different verdicts for the same pair. Both runs declare `NONE` for search. Their layer L1 identities match, but the policy folder checksums differ. Neither run discards tracking jobs. Metric 84 (postponed deadlines) is zero in A and 0.01 in B. Metrics 6 (first target failures due to policy rejection or drop), 85 (policy cancellations by the deadline) and 86 ([explicit requests with a relative deadline other than one revisit interval](11_evaluation_metrics.md#eq-11-057)) are zero in both runs. Metric 27, the effective deadline-miss fraction, is **Not comparable** because 84 must be zero. Metric 83, the requested deadline-miss fraction, allows a nonzero 84, so the changed folder leaves its verdict **Unknown**. In **All metrics**, effective deadline-miss fractions of 0.25 in A and 0.50 in B still give +25 percentage points [D].

The **Target pairs** table joins readable `targets.csv` tables for matching worlds by increasing `target_id`. Each side gives state, cause, detail, decision time and primary track. The four joint counts include only targets marked `FAILED` or `CENSORED` on both sides. Excluded and one-sided rows appear under **Not counted**. **Outcome differs** selects unequal states and one-sided rows.

**Replay A at** and **Replay B at** open the selected side at the decision time if it can be replayed. They select the target and turn on **Analyst view**. **Back to comparison** returns to the pair.

**Linked playback** shares $`t_{disp}`$ through the later end and holds the shorter recording at its end. At **Maximum** the clock jumps to the next recorded time of either run. Of the linked views, **Plan view (PPI)** places A beside B, while **Beam timeline** and **Tracks** stack them. With both indexes ready, matched worlds and **Analyst view** on both sides, selecting tracks also selects active tracks with the same target IDs on the other side.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-020"></a>REQ-GUI-020 | Comparison shall require two `OK` runs with equal master seed and run index. | A matched repeat gives zero differences. A changed seed or `ABORT_USER` prevents opening. Simultaneous status, seed and index conflicts give three reasons. | [test_tst_gui_014.cpp](../../tests/unit/gui_compare/test_tst_gui_014.cpp) `[TST-GUI-014]` and [test_compare_logic.cpp](../../tests/unit/gui_compare/test_compare_logic.cpp) `[REQ-GUI-020]` |
| <a id="req-gui-031"></a>REQ-GUI-031 | Different truth digests shall disable target pairing. | One target in each of the four joint outcomes with matching digests. Unequal digests leave the summary available with zero matched targets. | [test_tst_gui_014.cpp](../../tests/unit/gui_compare/test_tst_gui_014.cpp) `[TST-GUI-014]` |
| <a id="req-gui-032"></a>REQ-GUI-032 | Comparison shall identify and list settings that differ outside the policy. | A changed overload selector counts outside the policy. One-sided policy keys stay in the policy class. | [test_tst_gui_014.cpp](../../tests/unit/gui_compare/test_tst_gui_014.cpp) `[TST-GUI-014]` and [test_compare_logic.cpp](../../tests/unit/gui_compare/test_compare_logic.cpp) `[13.2.13]` |
| <a id="req-gui-050"></a>REQ-GUI-050 | Comparison shall flag different builds and withhold the policy-only label. | Changing `build.config` and `build.exe_sha256` in the manifests gives both differences and clears the policy-only verdict. | [test_tst_gui_014.cpp](../../tests/unit/gui_compare/test_tst_gui_014.cpp) `[TST-GUI-014]` |

### 13.2.14 Manifest and model-card views (`MANIFEST`, `MODEL-CARD`)

The **Run files** pane in **Results** identifies the inputs and models behind a result, following the selected side in **Compare**. **Folder contents** lists regular files in name order, previews `README.txt` and describes columns for a selected CSV. **Show run folder in Explorer** opens that directory. **Exports** lists [series attributed to the run](#13212-results-and-export-results).

**Run record** reads [`manifest.json`](12_logs_manifest.md#1271-fields). Selecting **Recorded inputs** restricts the tree to `config.resolved`. **All recorded information** includes the rest. If the manifest is unreadable or lacks that object, settings recovered from `config.resolved.toml` are marked unverified.

Recorded paths join member names with dots and give zero-based array positions in brackets. A name containing a dot or a hyphen takes brackets and JSON quotes, as in `models[3].params["radar.dwell_max_us"]`. Search matches path, value or caption, ignoring ASCII case, and shows the first 500 matches.

**Copy exact value** gives strings without quotes, numbers in [exact copy format](#1344-displaying-and-copying-numbers) and arrays of plain values as JSON. Objects and arrays containing groups have no value to copy. Copied setting paths include `config.resolved`.

The name supplies the unit. Integer times in µs appear in seconds. Settings and model parameters keep fractional milliseconds. Other recorded times round to milliseconds, except durations shorter than 1 ms.

**Input checks at start ({n})** summarizes `validation` entries by affected input and reason. Filters use severity and text. Exact details add `code`, `rule`, `key`, `source`, `value` and `message` where available. **Copy finding** returns the recorded message.

**Model card** shows model limitations and file availability. It reads `model_card.md` or previews a card from a usable manifest if the Markdown file is unavailable. Search covers model, role, variant and recorded cells. Exact details give the selected row's fields.

**Copy model card (Markdown)** copies the original [model card](12_logs_manifest.md#1291-generation-rules) when readable.

**Create model_card.md** and **Create model_card.tex** write a missing file from a usable manifest under the [generation rules](12_logs_manifest.md#1291-generation-rules). They never replace a file, even an unreadable one. A notice identifies a difference between the recorded model list and that of the current build.

### 13.2.15 Replay (`REPLAY`)

**Run** reconstructs the observation views at a chosen time without running the engine. The time axis runs from zero to *closing*, which is `run.stop.t_us` if nonnegative and $`T_{end}`$ otherwise. A stopped run can open too.

Replay accepts two effective recording levels. They determine which [files](12_logs_manifest.md#1212-files-in-a-run-folder) and events are available.

| Recording level (`logging.level`) | Available evidence and limits |
|---|---|
| `L2` | Looks and truth samples. Waiting jobs have final release, deadline, dwell length and count. Updates from another track's look are unavailable. At a stop, waiting jobs and possibly the last look are missing. Past the last recorded look the [timeline](#1327-beam-timeline-gantt) withholds **Idle**, while the [occupancy chart](#1329-resources-resources) counts a missing look as idle. |
| `L3` | Also job revisions, individual dwells, detections, update positions and resets of the missed detection count. A job report still gives only the final dwell count. Events can supply missing jobs and the last look at a stop. |

**Opening and indexing.** The GUI applies the [folder checks](12_logs_manifest.md#12114-replay) before replacing a recording. The first failure leaves the previous recording in place. After the checks pass, the GUI closes the previous recording and a worker builds the new index. Progress is measured in CSV bytes. The user can cancel indexing, but the new views need a complete index. A retry repeats the folder checks.

**Run constants.** Replay uses the [live calculation](../../src/app/run_static.hpp) of [run constants](#133b4-snapshot-contents) so both displays use the same model settings [A] (ADR-0137). The two resolved files must describe the same scenario.

1. PHAROS computes the [cell hash](10_scenarios.md#eq-10-003) of the saved `config.resolved.toml` before removing any archived selectors. For an archived `MDL-RRM-OVERLOAD-v1` or `MDL-RRM-RELOOK-v1` variant absent from the current registry entry, both resolved files and the manifest must agree. Replay omits these choices (`SKIP`, `CATCHUP` or `FAST`) from resolution and keeps them only as labels.
2. The saved configuration must pass [stages S0–S2](10_scenarios.md#1015-resolution-stages) with the run folder in place of the package folder. S3 derives the scenario again with the recorded master seed $`M`$ and run index $`r`$.
3. The result must match `scenario.resolved.toml` by type and value, tables by name and arrays by length and order. The saved scenario may add a selector for the sole variant of an active model. It may lack a setting that S2 supplies only if the saved configuration also lacks it. Values derived only at S3 must be present. In addition to the S3 value, `meta.resolved_from` accepts the hash in step 1 or a nonempty value retained by the resolved configuration.
4. After the module settings pass their checks, the manifest supplies the run ID, policy name, effective recording level, exploratory reasons and plug-in short names and counter names in plug-in order.

A refused setting stops indexing. The message gives the first error with its path and value when available. The saved run remains available for inspection in **Results**.

**Reading records.** The CSV files need the expected columns and readable numbers under the [replay rules](12_logs_manifest.md#12114-replay). Only when both version entries for [`looks.csv`](12_logs_manifest.md#1225-schema-files-and-versions) read `1.0` does replay use `radar.dwell_time_us` for a missing dwell column and missing event lengths.

**Display time.** Playback starts paused at ×1 on the [run controls](#1324-run-controls-run-control) scale, at zero unless a seek is pending. At positive speed $`S_{pm}`$, $`t_{disp}`$ follows $`H(w)`$ in [EQ-13-008](#eq-13-008), bounded by zero and closing. **Maximum** ($`S_{pm}=0`$) advances each frame to the next distinct event, job request or termination, look or dwell boundary or truth sample, capped at closing. A speed change anchors the displayed time to the current wall time. Playback pauses at closing. **Play from start** restarts it at zero.

Seeking stays within the time axis. Typed seconds must be in range and expressible in whole microseconds. **Previous** and **Next** pause playback and follow visible, filtered events in time then file order, including successive events at one instant. Without a selected event, **Next** includes the displayed instant and **Previous** starts strictly before it. Track jumps use creation and target jumps use spawn, the latter only in **Analyst view**.

**State at the displayed time.** Replay includes records through $`t_{disp}`$. Intervals include their start and exclude their end unless stated otherwise. A *posterior* is the track estimate after processing an observation.

| Display | Reconstruction |
|---|---|
| Tracks | `tracks.csv` supplies tracks in ID order from `t_create_us` to `t_end_us`. The phase is `ACQUIRE` before the first posterior sample and `CONFIRMING` thereafter. At `t_confirm_us` the status changes from `INIT` to `CONFIRMED` and the phase becomes `NONE`. |
| Position and uncertainty | The latest [own look](#1328-track-table-tracks) with posterior columns supplies state, covariance and model probabilities at `t_post_us`, which can precede `end_us`. The map applies [EQ-13-024](#eq-13-024). |
| Track history | The last own look gives `p_exist`, `cons_miss`, `pd_hat_used`, `nis` and `look_no` (or the number completed if absent). Hits count `detected` = 1 through that look. A later update from another track's look (`TRACK_UPDATE` with `i1` = 1) through display time resets consecutive missed detections to zero. |
| Track evaluation | The last own look gives `truth_target_id`. The primary track's first `EVAL_FAIL` for `F1` in `eval_events.csv` sets loss at `t_us` with failure time `t_evt_us`. [Misassociation](11_evaluation_metrics.md#eq-11-004) starts at `t_mis_us`. Evaluation freezes at track end. |
| Ended tracks | `TRACK_DELETE` and `COVERAGE_EXIT` remain through the visibility interval. Final counts and `bind_target_id` from `tracks.csv` take precedence when available. The last position through track end comes from the posterior look or a strictly later `updates.csv` sample, even without final counts. |
| Targets | From `t_spawn_us` to `t_end_us`, include the latest `truth.csv` grid sample if one exists. Include the endpoint for `SCENARIO_END`. State is `PRE` before or without coverage entry, then `OPEN` until `t_evt_us`, then the final state and cause from `targets.csv`. |
| Counters | Replay counts `DEADLINE_MISS` events and uses the [warning and plug-in totals](#1329-resources-resources) at their recorded times. Each `PLUGIN_COUNT` gives `f1` for plug-in `i1` and counter `tag`. |

**Waiting jobs.** A job in `looks.csv` waits from `t_req_us` to `start_us`, or to `t_term_us` if unstarted. Only `SCENARIO_END` includes the termination instant. It is `PENDING` until release, then `RELEASED`. The queue is in job ID order. The track table uses the first waiting job for that track.

The row gives final values, including dwell count $`k`$. With a request history, the latest `JOB_REQUEST` or `JOB_UPDATE` supplies release $`r_J`$, deadline $`d_J`$ and dwell length $`t_{d,J}`$ from `i1`, `i2` and `f1`. Requested release equals `i1` unless a preceding `CLAMP_MIN_REVISIT` at the same instant for that job supplies its own `i1`. The request gives the release mode. Execution time is $`k\,t_{d,J}`$ plus switching time.

At a stop, a job without a look row waits from its `JOB_REQUEST` until `LOOK_START`, `JOB_CANCEL` or `JOB_DISCARD`, otherwise through closing. `JOB_RELEASE` (`i2`) or `LOOK_START` (`i1`) gives the dwell count since the last request or update. A search job has one dwell. Without a count the execution time is unknown.

**Beam.** The beam shows a running look, decision hold or reserved search block in that priority order, otherwise free. A completed look runs from `start_us` to `end_us` with the detection threshold for its dwell count. A hold runs from `STOP_START` to `i1` or the matching `STOP_END` if `i1` is absent. A block runs from `BLOCK_START` to `i2`.

**Last look at a stop.** A look still running at closing has no [job row](12_logs_manifest.md#1251-row-rules). A look that ended at the stop instant can lack one too. At `logging.level` = `L3` the last `LOOK_START` for such a look supplies the job ID, kind (`tag`), track, dwell count (`i1`, default one), first dwell start (`i2`, default start plus switching time) and dwell length (`f1`). Job events supply release and deadline.

The look runs up to `LOOK_END` or, without one, through closing. With `LOOK_END` and a request history, the timeline and **Resources** count one completed look with its job times at start, lateness from `i2` of `LOOK_END` and `wf0` from the first dwell if available.

Beam wedges use the most recent started dwells, one per `dwells.csv` row with `row` = 0. Without that file, use one recorded aim per started look that has one, timed at `aim_t_us` or start plus switching time.

**Agreement with the live view.** A [view dump](../../src/gui/replay/view_dump.hpp) lists the state on display, from a live run or a replay. The comparison of the two covers only fields that the recording can establish at the displayed time.

| Field | Condition for agreement |
|---|---|
| Posterior state | A posterior sample exists. With `tracker.assoc.opportunistic` = `OFF` or `models.MDL-RAD-MULTITGT-v1` = `OWN-ECHO`, that suffices. Otherwise `logging.level` = `L3` must rule out an update from another track's look after the last own look. |
| Waiting job | For a job report, `logging.level` = `L3` and no later `JOB_UPDATE`. For a job known only from events, a known count for the current revision. |
| Running look | A row in `looks.csv` or a `LOOK_START` event. |
| Beam wedges and truth | `dwells.csv` for wedges and `truth.csv` for truth. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-019"></a>REQ-GUI-019 | Replay shall match the live view for the track, job, beam, wedge and truth fields in the view dump under the conditions above. | Zero differences at 50 sampled instants and at closing in each synthetic case at `logging.level` = `L3` (one or three dwell lengths). Equal bars, release delays, queue, known dwell counts and running look at every sampled instant of the completed and stopped engine runs at `logging.level` = `L3`. | [test_replay_equals_live.cpp](../../tests/unit/gui_replay/test_replay_equals_live.cpp) `[REQ-GUI-019]`, [test_view_rules.cpp](../../tests/unit/gui_replay/test_view_rules.cpp) `[REQ-GUI-019]` and [test_dwell_lengths.cpp](../../tests/unit/gui_engine/test_dwell_lengths.cpp) `[gui_engine][replay][dwell_lengths]` |

## 13.3 Interaction rules

The [state machine](#133a-state-machine) determines when inputs may change. The workspace and focus determine which commands are available.

### 13.3.1 Freezing run settings

The scenario, presets, configuration, policy, recording level, master seed $`M`$ and run index $`r`$ are editable only in `EDIT` and `READY`. Editing in `READY` restarts [validation](#1334-validation-workflow). The output root is also editable in `EMPTY`, `FINISHED` and `ABORTED`.

During a run the user can change the display layers, zoom, selection, viewpoint, theme and requested speed. Under the [repeatability conditions](03_execution_semantics.md#req-exe-029), these changes preserve the result of a completed run.

The first successful check after creating or opening a scenario applies the [built-in display values](#1361-internal-gui-constants-inf-gui-v1) once. It selects **Radar observations**. Speed defaults to ×1 unless **Starting speed** overrides it. Opening a recording or a pair applies the defaults once indexing finishes. Replacing a recording or opening it at a selected time preserves the viewpoint unless a target selection requires **Analyst view**. Closing restores the previous display.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-006"></a>REQ-GUI-006 | The GUI shall freeze run inputs from `STARTING` through `FINALIZING`. | Five states reject edit, save and open scenario. In `RUNNING` the file path and unsaved flag stay unchanged. | [test_fsm.cpp](../../tests/unit/gui/test_fsm.cpp) `[gui_shell][fsm]` and `[gui_shell][TV-GUI-005]`, [test_shell_core.cpp](../../tests/unit/gui/test_shell_core.cpp) `[gui_shell][shell_core]` |

### 13.3.2 Showing truth

**Viewpoint** defaults to **Radar observations** to keep the radar's estimates distinct from simulated positions [A] (ADR-0136). **Analyst view** adds truth and evaluation data. The choice affects readouts and copies but leaves the [policy inputs](08_resource_management.md#87-truth-barrier-and-the-oracle-exception) unchanged.

The matrix applies to available records. Column numbers start at 1.

| Information | **Radar observations** | **Analyst view** |
|---|---|---|
| Scenario preview, **Target outcomes**, cause counts and manifest | Visible | Visible |
| Run and replay plots | Tracks and beam on the map, detections on the C-scope | Also simulated positions, trails, F1 marks and links between tracks and targets |
| [Track table](#1328-track-table-tracks) and [detail](#13211-target-detail-target-detail) | Track data only. A hidden sort column resets sorting to track ID. | Also target IDs, F1 status, pointing errors, true acceleration and target detail |
| [`looks.csv`](12_logs_manifest.md#1252-columns) | Columns 1–97 and 126 (`dwell_us`) | Also 98–125 (`truth_target_id` through `man3`) |
| Dwells and detections | Dwell columns 1–22 of row 0 and detection columns 1–25 | Also whole dwell truth rows and detection columns 26–29 |
| `truth.csv` and evaluator events | Hidden | Visible |
| [Event console](#13210-event-console-events) | No `EVALUATOR` rows. From `TARGET_SIM` only `CUE`, with sequence `i1` and measurements `f1`–`f3` but no target, track, job or detection IDs, `reason`, `code`, `i2` or `tag`. No `SENSOR` warning `W-SAMEBIN`. Other sensor rows, including `W-MONODOMAIN`, omit `target_id`. `SCENARIO_END` omits the live target count `i1`. | Full rows |
| Recorded tracks and target outcomes | Omit columns 21–31 of `tracks.csv` | Also 21–31 (`bind_target_id` through `n_err`), evaluator evidence and target lifetimes |
| Engine counters and unnumbered `summary.csv` counts | All except `N_TARGETS`, `N_EVALUATED`, `N_EXCLUDED` and `N_MAN_UNDETECTED` | All counts |
| Warning counts by class in **Resources** and **Results** | Omit `W-SAMEBIN`, `W-UNCUED`, `W-CUEOUTCOV`, `W-EVLBWCLAMP` and `W-NEESPD`. **Results** can show their combined count. | All classes |
| Numbered metrics in `summary.csv` | Metric numbers `e` = 27–31, 36–44, 69–70, 76–79 and 83–87 | All numbers |
| **Compare** measurements | The same metric numbers plus `FAIL_FRAC` and names beginning with `FAIL_F`. Unnumbered rows omit only the four named counters. | All measurements, including `RMSE_GRID_POS_M`, `INTERVAL_MEAN_US` and `JITTER_RMS_US` |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-022"></a>REQ-GUI-022 | **Radar observations** shall apply the exclusions above. | 28 of 126 look columns and 11 of 32 track columns hidden. Event and summary samples follow the matrix. | [test_plots.cpp](../../tests/unit/gui_detail/test_plots.cpp) `[gui_detail]`, [test_strings_session.cpp](../../tests/unit/gui/test_strings_session.cpp) `[gui_shell][truth_filter][REQ-GUI-022]`, [test_results_model.cpp](../../tests/unit/gui_results/test_results_model.cpp) `[gui_results][model][truth]` |
| <a id="req-gui-033"></a>REQ-GUI-033 | The GUI shall mark analyst data locally, for example **Simulated positions** in the plot legend. | At least one view reports analyst data while enabled. | [self_test.cpp](../../src/gui/app/self_test.cpp) `--gui-self-test` |

### 13.3.3 Saving scenarios

**Save scenario** writes the [scenario layer](10_scenarios.md#eq-10-001), excluding inherited defaults, preset-only values and run overrides. Reverting to an inherited value removes the assignment. The editor lists unknown keys for repair and preserves them on save despite `E-CFG CFG_UNKNOWN_KEY`.

**Save scenario copy...** asks for an ID and destination. A supplied example or a resolved run file can only be saved as a copy. An edited example needs a new ID outside the [reserved set](#1321-scenario-editor-scenario). The copy uses the supplied description and adds `(copy)` to the supplied title when available.

Opening a resolved file (`meta.resolution` = `CONFIG` or `FULL`) makes its values explicit assignments. The editor removes `meta.presets` and each target's `origin` and `derived` records and supplies `models.MDL-RAD-DWELL-v1` = `BLAIR` if absent. The copy can keep a nonreserved ID.

**Edit parameters in a scenario copy** requires a nonreserved ID different from the source ID or, for a [paired run](#13212-results-and-export-results), from A's ID. Both kinds of parameter copy require valid input and a new file. They include any policy override and must validate at the destination with the same preset hashes in the same order.

**File contents.** The editor uses the [table and value formats](10_scenarios.md#1018-writing-resolved-files-in-canonical-form), omits `meta.resolution` and replaces comments with `# saved by PHAROS <version>`. The version is the code tag if available, otherwise the commit or, for an all-zero commit, the program version.

The editor writes unknown sections in name byte order after the known sections and before groups and targets. Within direct values, subtables and element paths, unknown names likewise follow known names. Groups keep file order. Targets follow [ID order](10_scenarios.md#eq-10-006) if all have integer IDs and file order otherwise.

**Safe replacement.** The editor protects the opened example or run file and refuses to overwrite a destination that parses as a resolved scenario. An unreadable destination permits creation only.

The editor fills a new file `~<process ID>.<sequence>.tmp` beside the destination, flushes it and moves it into place with write-through. A sharing violation, lock violation or access denial counts as busy. The retry limits have no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Additional attempts | 10 | Retry a busy flush or move. Retry deletion on any error after a failed flush or move. |
| Delay | 20 ms | Wait before each retry. |

Errors name the operation, destination and available system error number. A failed flush or move also identifies any remaining temporary file. A failed ordinary save keeps the edits and triggers a new check at the next poll. Success updates the path and saved hash and clears the unsaved mark.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-024"></a>REQ-GUI-024 | An ordinary save shall preserve the resolved configuration for unchanged presets and run inputs. | Equal cell and full configuration hashes for 50 edited cases and the unedited inputs. | [test_save_roundtrip.cpp](../../tests/unit/gui_editor/test_save_roundtrip.cpp) `[gui_editor][TST-GUI-018]` |
| <a id="req-gui-034"></a>REQ-GUI-034 | An ordinary save shall preserve the scenario-layer keys. | Identical leaf paths in those 50 cases. A copy of a `CONFIG` input omits the preset list and resolution marker. | [test_save_roundtrip.cpp](../../tests/unit/gui_editor/test_save_roundtrip.cpp) `[gui_editor][TST-GUI-018][REQ-GUI-024][REQ-GUI-034]` and `[gui_editor][save]` |

### 13.3.4 Validation workflow

**Setup** can preview unsaved input. **Start run** requires saved input that passes the [common checks](10_scenarios.md#105-validation-rules-and-minimum-separation-mdl-scn-minsep-v1). Warnings alone allow launch.

<a id="alg-13-3"></a>
**Algorithm 13.3 VALIDATE_LOOP**

1. **Open or create.** Opening checks [stage S0](10_scenarios.md#1015-resolution-stages) on the selected file alone before discarding edits. Failure keeps the current document and shows the findings, including `E-CFG CFG_TOML_SYNTAX` for an unreadable file. Success records the file's SHA-256 hash $`H_{file}`$. A new document uses its template path for preset lookup until saved.
2. **Schedule validation.** Opening, creating or editing a scenario restarts the [wall-time delay](#1362-gui-session-file-not-simulation-configuration) set by `validate_debounce_us`. Changing a master seed, run index or policy override does the same without marking the document edited.
3. **Choose the bytes.** If the document is new or edited, or the disk hash differs from $`H_{file}`$, validate the [save representation](#1333-saving-scenarios) in memory. Otherwise validate the disk file and count it as saved only if the bytes read still match $`H_{file}`$.
4. **Resolve.** A worker runs [Algorithm 10.1](10_scenarios.md#alg-10-1) through S3 without writing run files. Every stage reuses the first read of each path, including an absent file. A new request cancels the previous one and the editor ignores superseded results.
5. **Handle exceptions.** The GUI reports a validation exception as an `E-CFG` finding and can check the next edit. An [S3 exception](02_system_architecture.md#24b3-error-propagation) preserves the earlier findings.
6. **Accept the result.** `VALIDATION_DONE` gives `READY` only for saved input with no `E-CFG`. The editor records the [cell hash](10_scenarios.md#eq-10-003) $`H_{cfg}`$ and the input record $`H_{in}`$. In first-read order, $`H_{in}`$ lists each file the check read or looked for, including [preset locations](10_scenarios.md#1012-metadata-table-meta-and-file-locations), with its SHA-256 hash or the fact that it was absent.
7. **Recheck at launch.** Start and repeat require a nonempty $`H_{in}`$. The GUI checks the hash or absence of each file again. The first mismatch sends the input back for validation.

**Saving after validation.** A save in `EDIT` keeps the [successful check](#133a2-transitions) if validation is idle, the saved bytes match and the file stays in the same folder, where preset lookup starts. The editor adds the saved path and hash to $`H_{in}`$ for input checked in memory. Other saves in `EDIT` and a new path in `READY` start a new check. Until it finishes, an inherited recording level reads **Pending**.

**Changes on disk.** The editor watches the scenario and checked paths, accounting for its own saves. It checks the hash on first inspection and when file status, size or modification time changes. A different hash, disappearance or a new file raises `FILES_CHANGED`. The watch interval has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Watch interval | 500,000 µs | Minimum wall time between inspections. |

The **Input checks** pane lists errors first and groups warnings by rule. It filters by severity and searches the [finding line](10_scenarios.md#1053-message-format) and its explanation without regard to case. **Copy finding** copies the selected line. For `W-HIGHLOAD SCN_HIGHLOAD` the explanation gives the [peak load](10_scenarios.md#eq-10-019) in percent and its time in seconds.

**Show setting** locates the affected field, preset, target or generating group. **Show target and time** opens the [preview](#1321-scenario-editor-scenario) at the finding when a target and time are available.

**Source** identifies the [layer that supplied a setting](10_scenarios.md#eq-10-001). For ordinary validated values it shows **Scenario**, the last assigning preset or **Default**. Each array has one source, and inherited class settings add **(inherited)** to the parent's source.

**Start run** first commits the active field. An invalid field, missing comparison inputs, pending validation or unsaved edits block launch. The output root must be nonempty. The root or, if absent, its nearest existing ancestor must be a directory. **Start run B** adds the [paired run checks](#13212-results-and-export-results).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-007"></a>REQ-GUI-007 | The GUI shall accept `START` only in `READY`. | `START` ignored in `EDIT` and accepted with matching inputs in `READY`. | [test_fsm.cpp](../../tests/unit/gui/test_fsm.cpp) `[gui_shell][TV-GUI-005]` |
| <a id="req-gui-035"></a>REQ-GUI-035 | Launch shall require agreement with $`H_{in}`$. | A modified preset or a new preset at a checked path fails the check. A mismatch on `START` gives `EDIT`. | [test_validate.cpp](../../tests/unit/gui_editor/test_validate.cpp) `[gui_editor][validate][REQ-GUI-035]` and `[gui_editor][validate][TV-GUI-005][REQ-GUI-035]` |
| <a id="req-gui-008"></a>REQ-GUI-008 | An `E-CFG` finding shall prevent a validation pass. | S0 errors reject opening. A later error returns a false validity flag. | [test_validate.cpp](../../tests/unit/gui_editor/test_validate.cpp) `[gui_editor][validate][TV-SCN-012]`, [test_world_preview.cpp](../../tests/unit/gui_editor/test_world_preview.cpp) `[gui_editor][validate][world][TV-SCN-012]` |
| <a id="req-gui-036"></a>REQ-GUI-036 | The GUI shall retain the resolver's finding fields. | Class, rule, path and value match for 19 resolver cases and the S3 cases 20–23. | [test_validate.cpp](../../tests/unit/gui_editor/test_validate.cpp) `[gui_editor][validate][TV-SCN-012]`, [test_world_preview.cpp](../../tests/unit/gui_editor/test_world_preview.cpp) `[gui_editor][validate][world][TV-SCN-012]` |
| <a id="req-gui-037"></a>REQ-GUI-037 | The GUI shall highlight a finding's input where it can locate one. | One field per locatable path in the tested editor cases, including S3 cases 20–22. | [test_highlight.cpp](../../tests/unit/gui_editor_panels/test_highlight.cpp) `[gui_editor_panels][highlight][TV-SCN-012][REQ-GUI-037]` |

### 13.3.5 Output folders

The [GUI run folder](../user_guide.md#find-the-run-and-check-its-status) adds a directory based on the cell hash above the [single-run path](12_logs_manifest.md#1211-paths).

<a id="eq-13-006"></a>
**EQ-13-006 GUI run folder** [A] to separate configurations under one output root (ADR-0135)

```math
\begin{aligned}
\mathrm{out} &= \mathrm{root}/\mathtt{h}\,\mathrm{hex}_{12}(H_{cfg}),\\
\mathrm{folder} &= \mathrm{out}/\mathrm{scenario\_id}/\mathtt{s}\,\mathrm{dec}(M)\mathtt{-r}\,\mathrm{dec}_{5}(r).
\end{aligned}
```

The root is `session.out_root`, relative to the package folder unless absolute. A trailing separator serves as the path separator. The prefix takes the first 12 of the cell hash's 64 lowercase hexadecimal digits. The scenario ID is `meta.id`. The master seed and run index are decimal, with only the index padded to at least five digits. **Setup** shows the path once the input checks pass.

For example, `--validate scenarios/scn_blair_t1.toml` prints the cell hash `bac3b195f6fa8c365e291579b6e9165c43fc77e98b8d9318cf26299e6b98371d` as `config_hash`. With root `D:/runs`, master seed 1 and run index 2, the folder is `D:/runs/hbac3b195f6fa/SCN-BLAIR-T1/s1-r00002` [D].

<a id="eq-13-007"></a>
**EQ-13-007 Estimated probability of a shared prefix** [D]

```math
p_{coll} = -\mathrm{expm1}\!\left(-\frac{N(N-1)}{2^{49}}\right)
\approx \frac{N^2}{2^{49}}.
```

For $`N`$ configurations with independent uniform 48-bit prefixes, $`p_{coll}`$ estimates the probability of at least one shared prefix. The approximation assumes large $`N`$ and small probability. For 10,000 configurations the estimate is $`1.7762\times10^{-7}`$. The folders coincide only if the remaining path components also match.

**Setup** flags an existing folder. The engine [locks and recovers](12_logs_manifest.md#1211-paths) the destination before testing whether it exists. If either step fails, the run ends with `ABORT_IO` before it has a run ID. The GUI records −1 µs as the failure time and includes the destination in the diagnosis if known.

Without overwrite, `E-CFG OUTPUT_EXISTS` returns the GUI to `READY` for a choice. Repeat asks before launch. The dialog compares both runs and offers **Open existing results** when report files exist. Cancel launches nothing.

- **Replace existing run** retries with [overwrite](12_logs_manifest.md#alg-12-1) after the GUI checks the path and access again, compares modification times for the folder and manifest, and compares the contents of `DONE`. A change brings back the question with the reason. If the folder disappeared, **Start run** or **Start run B** allows a retry without overwrite.
- **Choose another output destination...** updates the session root. A free destination dismisses the dialog without launching. Otherwise the question updates for that location. The GUI omits replacement for inaccessible destinations and protected baselines.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-023"></a>REQ-GUI-023 | GUI paths shall follow [EQ-13-006](#eq-13-006). | Exact paths in [TV-GUI-003](#tv-gui-003) and no truncation through index 4,294,967,295. | [test_run_folder.cpp](../../tests/unit/gui_runctl/test_run_folder.cpp) `[gui_runctl][TV-GUI-003][REQ-GUI-023]` and `[gui_runctl][REQ-GUI-023]` |
| <a id="req-gui-030"></a>REQ-GUI-030 | An occupied destination without overwrite shall prevent a new run there. | `RejectRule::OUTPUT_EXISTS`, no returned folder and zero snapshots. | [test_launcher.cpp](../../tests/unit/gui_engine/test_launcher.cpp) `[gui_engine][launcher][13.3b.10]` |
| <a id="req-gui-038"></a>REQ-GUI-038 | A collision shall offer replacement or a new root for an unprotected run. | Cancel retains `READY`, replacement enters `STARTING` and the model selects another root without overwrite. | [test_shell_core.cpp](../../tests/unit/gui/test_shell_core.cpp) `[gui_shell][shell_core][REQ-GUI-038]`, [test_run_folder.cpp](../../tests/unit/gui_runctl/test_run_folder.cpp) `[gui_runctl][REQ-GUI-038]` |

### 13.3.6 Keyboard controls

[Keyboard commands](../user_guide.md#controls-worth-knowing) yield to dialogs and popups. Current **Setup** means the current input in `EMPTY`, `EDIT` or `READY`. Live **Run** means `RUNNING`, `PAUSED` or `STEPPING`. *Outside text* excludes active text input.

| Shortcut | Action | Condition |
|---|---|---|
| `F10` | Focus the **File** menu | — |
| `F6` / `Shift+F6` | Cycle forward or back through visible panes, report regions, workspace controls and menu | At least one region |
| `Alt+Left` / `Alt+Right` | Back / forward | History entry available |
| `Ctrl+N` / `Ctrl+O` | New from template / open scenario | Current **Setup** outside a [paired run](#13212-results-and-export-results), or `COMPARE` |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / save as, subject to [copy rules](#1333-saving-scenarios) | Current **Setup** in `EDIT` or `READY` |
| `F5` / `Shift+F5` | Start / request stop | Current **Setup** with [start checks](#1334-validation-workflow) passed / live **Run** |
| `Pause` or `Space` | Pause, resume or interrupt a step | Live **Run** with matching requested and observed pause states, or stepping. `Space` requires both text input and visible keyboard focus to be inactive. |
| `Pause` or `Space` | Toggle playback | **Run** replay with a snapshot, or visible linked playback in **Compare** with its time axis ready. Same `Space` restrictions. |
| `.` / `Shift+.` / `Ctrl+.` / `Ctrl+Shift+.` | Next look / engine event / tracking look / look for the selected track | Live **Run** outside text with a pause acknowledged by the snapshot. The last command requires exactly one current track selected. |
| `=` with or without `Shift` / `-`, `0` / `1` | Next higher / lower speed, maximum / real time. Keypad add and subtract also work. | Live **Run** outside text |
| `T` | Switch viewpoint | Viewpoint control visible, outside text |
| `Ctrl+F` / `Ctrl+C` | Find / copy exact value | Focused view supports the action, outside text |
| `F` / `Home` | Toggle following / fit the map, timeline or **Resources** plots. `F` scrolls the track table to the selection. | Focused view outside text. Map following needs a position to follow. The final timeline cannot follow. |
| `[` / `]`, `Ctrl+Wheel` | Previous / next job, zoom | Focused beam timeline with job navigation outside text, pointer over the timeline for zoom |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-028"></a>REQ-GUI-028 | The GUI shall support the keyboard commands above in their stated contexts. | The timeline handles copy, follow and fit and declines filter. | [test_gantt_panel.cpp](../../tests/unit/gui_gantt/test_gantt_panel.cpp) `[gui_gantt]` checks panel actions only. |

### 13.3.7 Confirmation dialogs

A confirmation initially focuses its designated safe choice or, by default, the first enabled nondestructive action. `Esc` cancels.

- **Stop run...** and exit during execution ask before stopping. The question leaves a running engine active. The alternative is **Keep running**, **Stay paused** or **Continue stepping**. Confirmed exit sends stop immediately in a live run or on `START_OK` in `STARTING`. In `FINALIZING` it waits. The program closes only after the engine thread has ended.
- The GUI asks before losing edits on creation, opening, closing, leaving a paired run or exit. If the user saves first, the pending action continues only after a successful save. The first save over an opened file containing comments asks before removing them.
- [Replacing a run](#1335-output-folders), [exporting series](#13212-results-and-export-results) and moving a target or group in its list also require confirmation. A move can change generated [target IDs](10_scenarios.md#eq-10-006).

## 13.3a State machine

The [GUI state machine](../../src/gui/model/gui_fsm.hpp) belongs to the render thread. During pause, resume or step it reflects the request until the engine catches up. The snapshot supplies the observed state and [display time](#eq-13-012).

### 13.3a.1 States

The engine session spans `STARTING` through `FINALIZING`. The tables use the zero-based values of `GuiState` and `GuiEvent`.

| No. | State | What the user can do |
|---|---|---|
| 0 | `EMPTY` | Create or open a scenario, replay a run or compare a pair. |
| 1 | `EDIT` | Edit, inspect validation findings and save. |
| 2 | `READY` | Start the checked input or revise it. |
| 3 | `STARTING` | Wait for the first snapshot or a launch outcome. |
| 4 | `RUNNING` | Observe, pause or request stop. |
| 5 | `PAUSED` | Inspect, resume, step after acknowledgment or request stop. |
| 6 | `STEPPING` | Wait for the boundary, interrupt the step or request stop. |
| 7 | `FINALIZING` | Inspect the last available state while waiting for the result. |
| 8 | `FINISHED` | Inspect a successful result, repeat the run or prepare another. |
| 9 | `ABORTED` | Inspect the stop or failure and return to editing. |
| 10 | `REPLAY` | Inspect a recording and return to its parent. |
| 11 | `COMPARE` | Inspect a pair, open a recording or return to the previous state. |

`REPLAY` and `COMPARE` remember the state they were opened from, their *parent*. In both states the editor pauses [new validation requests and file checks](#1334-validation-workflow). It collects pending results on return. For example, opening a pair from `READY` and a recording from that pair preserves both parents. Closing once restores `COMPARE` with its selection. Closing again restores `READY` and resumes both.

| Origin | Events in numerical order |
|---|---|
| User, 0–4 | `NEW`, `OPEN_SCENARIO`, `OPEN_RUN`, `OPEN_PAIR`, `EDIT_VALUE` |
| User, 5–11 | `SAVE`, `START`, `PAUSE`, `RESUME`, `STEP_LOOK`, `STEP_EVENT`, `STOP` |
| User, 12–18 | `RERUN_SAME`, `NEXT_SEED`, `NEXT_RUN`, `BACK_TO_EDIT`, `REPLAY_THIS`, `COMPARE_WITH`, `CLOSE` |
| System, 19–23 | `VALIDATION_DONE`, `FILES_CHANGED`, `START_OK`, `START_REJECTED`, `START_FOLDER_EXISTS` |
| System, 24–27 | `STEP_REACHED`, `SCENARIO_END`, `ENGINE_ERROR`, `FINALIZED` |

### 13.3a.2 Transitions

The [checks](#1334-validation-workflow) and [confirmations](#1337-confirmation-dialogs) precede event delivery. The state machine ignores unlisted combinations of state and event, with a notice for a user event. Failed open checks in rows 2–4 and 33 leave the state unchanged and report the reason. *Home* denotes `EMPTY`, `EDIT`, `READY`, `FINISHED` or `ABORTED`.

| Row | From | Event | Condition | To | Action |
|---|---|---|---|---|---|
| 1 | Home | `NEW` | — | `EDIT` | Create from a template and validate. |
| 2 | Home | `OPEN_SCENARIO` | S0 passes | `EDIT` | Add to recent files and validate. |
| 3 | Home or `COMPARE` | `OPEN_RUN` | [Replay checks](#13215-replay-replay) pass | `REPLAY` | Remember the parent, suspending any open pair. |
| 4 | Home | `OPEN_PAIR` | [Pair checks](#13213-comparing-runs-compare) pass | `COMPARE` | Remember the parent and open the pair. |
| 5 | `EDIT` | `EDIT_VALUE` | — | `EDIT` | Apply the edit or run override and validate. |
| 6 | `EDIT` | `SAVE` | Idle, valid, same bytes and folder | `READY` | Save and record $`H_{in}`$ on success. |
| 7 | `EDIT` | `SAVE` | Otherwise | `EDIT` | Save and revalidate. |
| 8 | `EDIT` | `VALIDATION_DONE` | Valid and saved | `READY` | Record $`H_{in}`$ and $`H_{cfg}`$. |
| 9 | `EDIT` | `VALIDATION_DONE` | Otherwise | `EDIT` | Show the findings. |
| 10 | `READY` | `EDIT_VALUE` or `FILES_CHANGED` | — | `EDIT` | Apply any edit and revalidate. |
| 11 | `READY` | `START` | $`H_{in}`$ matches | `STARTING` | Launch by [Algorithm 13.4](#alg-13-4). |
| 12 | `READY` | `START` | Otherwise | `EDIT` | Revalidate. |
| 13 | `STARTING` | `START_OK` | First snapshot received is unpaused | `RUNNING` | Display the run. |
| 14 | `STARTING` | `START_OK` | First snapshot received is paused | `PAUSED` | Display the pause. |
| 15 | `STARTING` | `START_REJECTED` | `PATH` or `CFG` | `EDIT` | Revalidate in either case. |
| 16 | `STARTING` | `START_FOLDER_EXISTS` | `E-CFG OUTPUT_EXISTS` | `READY` | Offer the [folder choice](#1335-output-folders) unless the destination conflicts with A. |
| 17 | `RUNNING` | `PAUSE` | — | `PAUSED` | Send pause. |
| 18 | `PAUSED` | `RESUME` | — | `RUNNING` | Send resume. |
| 19 | `PAUSED` | `STEP_LOOK` or `STEP_EVENT` | — | `STEPPING` | Send the look filter or request one event. |
| 20 | `STEPPING` | `STEP_REACHED` | — | `PAUSED` | Report the boundary time. |
| 21 | `STEPPING` | `PAUSE` | — | `PAUSED` | Send pause to interrupt the step. |
| 22 | `RUNNING`, `PAUSED` or `STEPPING` | `STOP` | Confirmed | `FINALIZING` | Send stop. |
| 23 | Same as row 22 | `STOP` | Declined | Unchanged | Send nothing. |
| 24 | `RUNNING` or `STEPPING` | `SCENARIO_END` | — | `FINALIZING` | Await the result. |
| 25 | Same as row 24 | `ENGINE_ERROR` | — | `FINALIZING` | Await the result. |
| 26 | `FINALIZING` | `FINALIZED` | `OK` | `FINISHED` | Record success and follow [**When done**](#1324-run-controls-run-control). |
| 27 | `FINALIZING` | `FINALIZED` | Other status | `ABORTED` | Record the outcome and follow [**When done**](#1324-run-controls-run-control). |
| 28 | `FINISHED` | `RERUN_SAME` | $`H_{in}`$ matches | `STARTING` | Remember the result hash and launch with the same run inputs. |
| 29 | `FINISHED` | `RERUN_SAME` | Otherwise | `EDIT` | Revalidate. |
| 30 | `FINISHED` or `ABORTED` | `NEXT_SEED` | — | `EDIT` | Increment $`M`$, retain the policy override and validate. |
| 31 | Same as row 30 | `NEXT_RUN` | — | `EDIT` | Increment $`r`$, retain the policy override and validate. |
| 32 | Same as row 30 | `BACK_TO_EDIT` | — | `EDIT` | Keep the policy override only for B and revalidate. |
| 33 | Same as row 30 | `REPLAY_THIS` or `COMPARE_WITH` | Opening checks pass | `REPLAY` or `COMPARE`, respectively | Remember the parent and use the last run. |
| 34 | `EDIT`, `READY`, `FINISHED` or `ABORTED` | `CLOSE` | Unless canceled | `EMPTY` | Clear the document, run and selection. Canceling keeps the original state. |
| 35 | `REPLAY` or `COMPARE` | `CLOSE` | — | Remembered state | Close the recording or pair and restore its parent. |
| 36 | `PAUSED` | `SCENARIO_END` or `ENGINE_ERROR` | — | `FINALIZING` | Await the result even if pause was pending. |
| 37 | `STARTING` | `ENGINE_ERROR` | — | `FINALIZING` | Await the result without a first snapshot. |
| 38 | `EDIT` | `FILES_CHANGED` | — | `EDIT` | Revalidate. |
| 39 | `READY` | `SAVE` | Same path | `READY` | Write nothing. |
| 40 | `READY` | `SAVE` | Different path | `EDIT` | Save and revalidate. |

The GUI handles `OPEN_RUN` in `REPLAY` before the event reaches the state machine. A successful check replaces the recording and keeps the remembered parent. A failed check leaves both in place. To create or open a scenario from `COMPARE`, the GUI checks any selected file before closing the pair. For a [paired run](#13212-results-and-export-results) or after **Run independently**, `CLOSE` from a state in row 34 instead restores the scenario, run and display that were open before. After row 21 an interrupted step reports its time without applying row 20.

**Repeat run** requires a successful, saved current run outside a [paired run](#13212-results-and-export-results). Row 28 retains the previous result hash until the next `FINALIZED`, even if row 16 intervenes. For the current run, **Repeat verification** in [**Results**](#13212-results-and-export-results) reads **Matching results** or **Different results** once both hashes are available.

Rows 30 and 31 require a known master seed below $`2^{63}-1`$ or a run index below $`2^{32}-1`$, respectively.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-009"></a>REQ-GUI-009 | The [run observer](#1313-engine-connection-run-observer) shall honor a confirmed stop at the next command check it reaches. | Between instants, the last processed time and step −1. Within an instant, its time and current step. | [test_observer.cpp](../../tests/unit/gui/test_observer.cpp) `[gui_shell][observer][REQ-GUI-009]` |
| <a id="req-gui-039"></a>REQ-GUI-039 | After a user stop, the manifest and `DONE` shall record `ABORT_USER` if [finalization](12_logs_manifest.md#alg-12-1) succeeds. | At ×10 both statuses agree, with `STOP_USER` and a null code in the manifest. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-GUI-009]` |
| <a id="req-gui-010"></a>REQ-GUI-010 | `RERUN_SAME` shall reuse the effective policy, scenario, master seed and run index. | Matching result hashes on overwrite and in a different root with the dispatch override retained. | [test_shell_engine.cpp](../../tests/unit/gui_engine/test_shell_engine.cpp) `[gui_engine][shell][TV-GUI-005]` and `[gui_engine][trial]` |
| <a id="req-gui-040"></a>REQ-GUI-040 | The GUI shall provide both full result hashes and an equality verdict for the repeated result. | The run control text test checks both verdicts and both hashes. After overwrite the panel test checks the exact verdict `same` and the new hash. | [test_run_control_model.cpp](../../tests/unit/gui_runctl/test_run_control_model.cpp) `[gui_runctl][text][REQ-GUI-040]`, [test_run_control_panel.cpp](../../tests/unit/gui_runctl/test_run_control_panel.cpp) `[gui_runctl][panel][REQ-GUI-040]` |

### 13.3a.3 STARTING actions

**Start run** launches a fresh engine session with the saved inputs. The engine resolves the file again, so launch can fail even after **Setup** accepted it.

<a id="alg-13-4"></a>
**Algorithm 13.4 START_RUN**

1. **Render thread.** The GUI prepares `RunSpec` in GUI mode with the saved path, $`M`$, $`r`$, any policy assignment, the output parent from [EQ-13-006](#eq-13-006) and the overwrite choice. It uses the same package folder for preset lookup as validation and clears selection and seek position.
2. **Engine thread.** The session uses the chosen pause setting. The engine thread creates the [run observer](#alg-13-1) at the requested speed and calls `run_one` to [assemble and execute the run](02_system_architecture.md#alg-2-3).
3. **Render thread.** The GUI converts snapshots and the outcome into [engine events](#133b10-delivering-engine-events). The first snapshot received gives `START_OK` regardless of its boundary.

### 13.3a.4 Test vector TV-GUI-005

The [state machine test](../../tests/unit/gui/test_fsm.cpp) checks the state after every event in cases Q1–Q8 of [TV-GUI-005](#tv-gui-005) [D]. Of 336 combinations (12 states × 28 events), 66 are defined. Each counts once across its conditions.

## 13.3b Pacing and snapshots

The engine thread can advance through many instants while the GUI draws one frame. The [run observer](#1313-engine-connection-run-observer) publishes snapshots for the render thread, which can skip a snapshot and still receive the intervening rows if they remain in the [tap](#1314-gui-tap).

### 13.3b.1 Commands and communication

The [run controls](#1324-run-controls-run-control) send commands to the engine thread. If the [command queue](02_system_architecture.md#264-command-queue) is full, the render thread waits for space. The run observer reads commands in order before each instant, at each **step boundary** (a call to [`at_step`](#1313-engine-connection-run-observer)) and on waking from a pause or pacing wait.

The observer accepts a step only while paused and runs it without pacing. A look step can match only a look that ends after the command takes effect. The observer pauses before the next instant after a match, if there is one. A speed change during a step or pause applies on resumption. [CH03 3.9.1](03_execution_semantics.md#391-gui-execution-control) defines the stop point.

Both threads use the same [monotonic clock](../../src/gui/wall_clock.hpp) for pacing, display time and wall timestamps. The clock counts integer microseconds from its creation. The engine waits only during a pause or for pacing, and a command can wake it from either wait. The session requests a 1 ms timer period and records `gui_timer_res_us` as 1,000 µs on success and 15,625 µs otherwise.

### 13.3b.2 Pacing

Pacing determines when the engine may start an instant it has [already chosen](#1313-engine-connection-run-observer). It leaves the order of instants unchanged.

**Requested speed** sets simulated seconds per wall-clock second. The speed $`S_{pm}`$ is in thousandths of real time, so 1,000 means **×1**. Zero selects **Maximum**.

**When may the next instant start?** The anchor $`(t_a,w_a)`$ links simulation time to wall time. At $`S_{pm}>0`$, the horizon is the latest simulation time allowed at wall time $`w`$. For the next instant $`t_n`$ the earliest start is $`w_{ok}(t_n)`$.

<a id="eq-13-008"></a><a id="eq-13-009"></a>
**EQ-13-008 Pacing horizon** and **EQ-13-009 Earliest wall time for an instant** [D]

```math
\begin{aligned}
H(w) &= t_a+\left\lfloor\frac{(w-w_a)S_{pm}}{1{,}000}\right\rfloor,\\
w_{ok}(t_n) &= w_a+\left\lceil\frac{(t_n-t_a)1{,}000}{S_{pm}}\right\rceil .
\end{aligned}
```

Instant $`t_n`$ is due when $`H(w)\ge t_n`$, equivalently $`w\ge w_{ok}(t_n)`$.

**How far behind is the run?** The observer samples the lag once at each paced instant start, before any lag reset. A step or **Maximum** skips the wait and the sample.

<a id="eq-13-010"></a>
**EQ-13-010 Simulation lag and wall-clock lag** [D]

```math
\Lambda_s=\max(0,H(w)-t_n),\qquad
\Lambda_w=\left\lfloor\frac{1{,}000\Lambda_s}{S_{pm}}\right\rfloor .
```

Here $`\Lambda_s`$ measures the delay in simulation time and $`\Lambda_w`$ in wall time. The cleared simulation lag accumulates in $`\Lambda_{drop}`$, initially zero.

<a id="eq-13-011"></a>
**EQ-13-011 Reset after excessive lag** [A] to limit the burst of execution after a delay (ADR-0132)

```math
\Lambda_w>L_{max}\ \Longrightarrow
\begin{cases}
\Lambda_{drop}\gets\Lambda_{drop}+\Lambda_s,\\
(t_a,w_a)\gets(t_n,w).
\end{cases}
```

The limit $`L_{max}`$ is 250,000 wall-clock µs. Equality leaves the anchor unchanged. After a reset the engine still processes the same instant.

**What time does the display show?** Each frame uses the latest snapshot header's `run_state` and clock parameters. Let $`t_{last}`$ be the last time reported through `after_instant`, initially −1, and $`t_{hold}`$ the time held at a pause. The next time $`t_n`$ is `t_next_us` or, for −1, $`T_{end}`$.

<a id="eq-13-012"></a>
**EQ-13-012 Display time of a live run** [D]

```math
t_{disp}(w)=
\begin{cases}
\min(\max(H(w),t_{last}),t_n-1) & \text{RUNNING},\ S_{pm}>0,\\
t_{last} & \text{RUNNING},\ S_{pm}=0,\\
\max(t_{hold},t_{last}) & \text{STEPPING},\\
t_{hold} & \text{PAUSED}.
\end{cases}
```

For running and stepping, $`t_{last}`$ is the header's `t_us`. Between instants, [prediction and truth extrapolation](#1346-display-only-calculations) can advance while the records stay fixed. The time readout clamps negative times to zero.

**At run end**, `END` captures the state at `on_run_ending`. The terminal or interrupted instant skips `after_instant`, so `t_us` still holds $`t_{last}`$. The display shows $`T_{end}`$ at the scheduled end and $`t_{last}`$ on a user stop, even if the stop record gives a later time.

In `FINISHED` or `ABORTED` **without** `END`, the live view stays at the last snapshot's `t_us`, outside [EQ-13-012](#eq-13-012). The recording can extend to a later stop. Without any snapshot there is no live view.

**Example [D].** The display stops one microsecond short of the next instant. Take $`(t_a,w_a)=(0,0)`$, **×2** ($`S_{pm}=2{,}000`$), $`t_{last}=0`$ and $`t_n=5{,}001`$ µs. At $`w=2{,}500`$ µs the horizon and display read 5,000 µs. The earliest start is $`\lceil 5{,}001/2\rceil=2{,}501`$ wall-clock µs. The horizon then reads 5,002 µs, giving 1 simulated µs of lag and 0 wall-clock µs. The display stays at 5,000 µs until the next snapshot.

<a id="alg-13-5"></a>
**Algorithm 13.5 GUI_OBSERVER**

1. **Start.** Use the requested speed and **Start paused** setting. Set the hold to zero and publish `START` with anchor $`(0,w)`$. At the first `before_instant` reset the wall anchor so initialization incurs no lag.
2. **Before an instant.** Apply commands first. If a look step remains active after a match, complete it and hold at $`t_{last}`$. While paused, raise the hold to at least $`t_{last}`$ before waiting. An instant may have finished after the pause request.
3. **Pace.** For a paced instant, wait until [EQ-13-009](#eq-13-009) if early. On waking, apply commands and check the mode and horizon again. Once due, apply [EQ-13-010](#eq-13-010) and [EQ-13-011](#eq-13-011) and let the instant start.
4. **At each step boundary.** During a look step, remember a match only for a queue item where `last_queue_item_kind()` gives `LOOK_END` and `last_finished_look()` passes the filter. Then apply commands. If an event step remains active, complete it and hold at the current instant. Completing either step enters pause and increments `step_done_seq` once.
5. **After an instant.** Record its time and the next queued time. Check for a [periodic publication](#133b3-snapshot-publication-points), then return to step 2. Both pause waits use the periodic threshold $`P_{snap}`$ as their timeout. At every command check a pending stop takes precedence.

**Clock changes.** On a pause or speed change while running, evaluate [EQ-13-012](#eq-13-012) at the old speed with the observer's current times. Within an instant, use its time for $`t_n`$. A pause saves $`t_{disp}(w)`$ as $`t_{hold}`$. A speed change sets the anchor to $`(t_{disp}(w),w)`$ and resumption to $`(t_{hold},w)`$.

A pause during a step holds the later of the previous hold and the observed time ($`t_{last}`$ before an instant, the current instant within it). Of the two step counters only `step_interrupt_seq` increases.

**Reading the delay.** In **Run information**, **Diagnostics** shows **Pace delay** (wall lag) and **Pace adjustment** (accumulated simulation lag cleared) in seconds. Without samples, the [manifest](12_logs_manifest.md#1271-fields) records zero for both wall lag statistics in `env.perf`.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-011"></a>REQ-GUI-011 | Each paced instant shall start only once its time is within the horizon. | Zero early starts and the same result hash as the unobserved run at four speeds. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-GUI-011][TV-GUI-004][TST-GUI-008]` |
| <a id="req-gui-012"></a>REQ-GUI-012 | The observer shall reset the anchor for lag exactly when $`\Lambda_w>L_{max}`$. | At least three resets in the delayed run, each above 250,000 µs and at the exact instant and wall time. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-GUI-012][TST-GUI-008]` |
| <a id="req-gui-041"></a>REQ-GUI-041 | The GUI shall show the accumulated adjustment and supply it for the manifest. | Exact sum in simulated µs in the observer output. The readout shows zero as `0.000 s`. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-GUI-012][TST-GUI-008]` and [test_run_control_model.cpp](../../tests/unit/gui_runctl/test_run_control_model.cpp) `[gui_runctl][text]` |

### 13.3b.3 Snapshot publication points

A completed instant, an applied command other than `STOP` or a rise in the hold time in [Algorithm 13.5](#alg-13-5) leaves a change pending until publication. Commands can thus update the display at the same simulation time.

The periodic threshold $`P_{snap}`$ is 4,000 wall-clock µs. Elapsed time starts at the last publication's `wall_us`. Only periodic updates skip publication when the last snapshot is unread, leaving the change pending.

| When | Boundary | Condition |
|---|---|---|
| Run starts | `START` | Once, with the header and run constants. State tables are empty because the first engine view arrives later. |
| After an instant | `INSTANT` | Periodic check when elapsed time is at least $`P_{snap}`$. |
| Before a pacing wait | `INSTANT` | A change is pending and either the remaining wait or the elapsed time is at least $`P_{snap}`$. |
| Before a pause wait between instants | `INSTANT` | Always on completion of a look step. Otherwise publish for a pending change. |
| At a pause within an instant | `STEP` | Always on completion of an event step. Publish again before waiting if a change is pending. |
| Run ends | `END` | At `on_run_ending`, after a successful floating-point check at scenario end or on a user stop, before plug-in finalization. |

A failed end check or an earlier error can bypass `on_run_ending`. [Display failure](#1313-engine-connection-run-observer) can suppress publication. The [outcome](#133b10-delivering-engine-events) determines the final result even with `END`.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-013"></a>REQ-GUI-013 | The observer shall publish at the listed boundaries while display collection is active. | No tracks, unstarted jobs or running look at `START`. First periodic update at 4,000 µs in the timed case, no periodic replacement while unread, `STEP` after an event step and `END` at normal completion. | [test_observer.cpp](../../tests/unit/gui_engine/test_observer.cpp) `[gui_engine][observer][13.3b.4]`, [test_observer.cpp](../../tests/unit/gui/test_observer.cpp) `[gui_shell][observer][REQ-GUI-013]` and [test_session_run.cpp](../../tests/unit/gui/test_session_run.cpp) `[gui_shell][session][REQ-GUI-013]` |

### 13.3b.4 Snapshot contents

A [`Snapshot`](../../src/gui/model/snapshot.hpp) combines the current state with [records and text awaiting acknowledgment](#133b6-acknowledgments-and-missing-records). The observer copies data from the [tap](#1314-gui-tap) and the engine's [read-only view](../../src/core/engine_read_view.hpp). Borrowed data is valid only during the callback, up to the next call of the same accessor.

**The policy never receives a snapshot.** The GUI receives available truth data even when the [viewpoint](#1332-showing-truth) hides it.

| Part | What the snapshot carries |
|---|---|
| Header | Sequence number from 1, [publication point](#133b3-snapshot-publication-points), run state, counts of instants and steps, separate counts of completed and interrupted step commands, and the stop record at `END` for a user stop. |
| Simulation time | At `STEP`, `t_us` is the instant in progress and `step_in_instant` its [step number](#1313-engine-connection-run-observer). Otherwise they are $`t_{last}`$ and 0. `t_next_us` is 0 at `START`, the current instant at `STEP` and the next queued time after an instant (−1 if none). |
| [Pacing](#eq-13-008) | Requested speed, anchor, hold time, wall time at publication, latest wall lag (zero before sampling, while paused or stepping and at **Maximum**) and accumulated simulation lag cleared. |
| Antenna | Beam state, busy end, pending decision time, next reserved block start, [occupancy totals](08_resource_management.md#eq-08-038) and [nominal utilization](08_resource_management.md#eq-08-039). |
| Running and waiting jobs | [Job fields](08_resource_management.md#821-fields) for the running job and, in ID order, all `PENDING` and `RELEASED` jobs. All carry the actual track ID, including `INIT` and `CONFIRM`, or 0 for `SEARCH`. |
| Running look | Start time of the first dwell, then the start time and aim (range, bearing and elevation) of each started dwell in order. The linear threshold `radar.threshold_lin(k)` uses the job's dwell count, even for `SEARCH`. |
| Tracks | Live [`TrackView`](07_tracker_track_management.md#7131-trackview) data in track ID order, including the current `pending` job's release, deadline and dwell count if present. The estimate includes the upper triangle of the covariance by rows. The GUI also receives the initiation phase and retains [ended tracks](#1314-gui-tap) through 5 s after their end. |
| Evaluation and truth | For each live track, bound target (−1 for none, 0 valid), [F1 loss](11_evaluation_metrics.md#mdl-evl-lost-v1) flag and time, and misassociation flag. For each target in the tap's latest [truth rows](12_logs_manifest.md#1263-truthcsv), its row, evaluation state, cause and coverage entry time. |
| Counters | Run totals, a separate deadline miss count for `DONE` jobs with `end_us` greater than `deadline_us`, warning counts by class and plug-in sums in plug-in index then counter declaration order. |
| History | Latest sequence number and available unacknowledged rows of each ring, new text entries and open [occupancy bins](#1329-resources-resources) in bin order. |

**Dwell length of a job.** A positive `dwell_us` gives $`t_{d,J}`$ even if replay lacks a dwell count ($`k=0`$) or execution time (`exec_us` = 0). Without it, the GUI divides `exec_us` minus `t_sw_us` by $`k`$ using integer division ([EQ-08-001](08_resource_management.md#eq-08-001)) if both the difference and $`k`$ are positive, or returns 0 for unknown length.

**Run constants.** All snapshots of a live run refer to one immutable [`RunStatic`](../../src/gui/model/run_static.hpp) that the session keeps with the run data. [Replay](#13215-replay-replay) reconstructs the constants from the recording.

| Part | Values shared by the snapshots |
|---|---|
| Run identity | Scenario ID, master seed $`M`$, run index $`r`$, relative run path, policy name, recording level, exploratory reasons and $`T_{end}`$ |
| Radar | Shortest dwell $`t_{\min}`$, maximum dwell count, switching time, pulse duration, receive limits, gate half-length, threshold table, field of view, tilt, face azimuth, beamwidth tables and site coordinates |
| Search and tracking | Search variant and nominal share, minimum revisit interval, class names, weights and declared dwell counts, deletion threshold |
| Targets | ID, class, label, spawn and end times in target ID order, plus the [covered maximum](#1325-plan-position-view-ppi) for the run |
| Plug-ins and models | Plug-in IDs, variants, short names, layers and counter names, and the ID and variant of each model used |
| Evaluation and display | Real-time quantile probabilities, maneuver thresholds and [display settings](#1361-internal-gui-constants-inf-gui-v1) |

**Content check.** The [64-bit checksum](../../src/gui/model/snapshot.cpp) covers header values, state tables, ring and text increments and open bins, excluding the shared constants, the checksum itself and the job fields `dwell_us` and `k_final`, which only replay sets. Only transfer tests enable it, so `checksum` is zero in an ordinary run.

### 13.3b.5 Triple buffer

The render thread holds a stable snapshot for a frame [A] so the engine can publish without waiting for it to finish drawing (ADR-0133).

<a id="alg-13-6"></a>
**Algorithm 13.6 TRIPLE_BUFFER**

The [exchange in Algorithm 2.5b](02_system_architecture.md#alg-2-5b) keeps the three slots distinct (I1). Sequence numbers seen by the render thread never decrease (I2), and a read begun after the final publication returns the last snapshot (I3) [D].

A failure to fill a snapshot [stops further snapshots](#1313-engine-connection-run-observer) while the run continues.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-014"></a>REQ-GUI-014 | The engine shall transfer live snapshots through the triple buffer. | Exact fixed sequence, zero violations of I1–I3 in five enumerations, zero slot collisions or torn reads under stress, zero sequence decreases or checksum errors in the live check. | [triple_buffer_tests.cpp](../../tests/pilot_gui/triple_buffer_tests.cpp) `[pilot][gui_skeleton][TV-GUI-006]`, `[pilot][gui_skeleton][stress]` and [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-011]` |
| <a id="req-gui-005"></a>REQ-GUI-005 | The engine shall publish without waiting for drawing, input handling or snapshot consumption. | Zero clock waits at **Maximum** with the reader absent. The live run reaches `DONE` before the first read and delivers `END` as the one snapshot. | [test_observer.cpp](../../tests/unit/gui/test_observer.cpp) `[gui_shell][observer][REQ-GUI-013]` and [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-020]` |

### 13.3b.6 Acknowledgments and missing records

The GUI counts a row lost before delivery as `missed` and the oldest row evicted from a full history after delivery as `dropped`. [Ring and history capacities](#1314-gui-tap) apply independently. The `OCC` history has no cap, but a gap in its ring leaves the missing bins out of the totals.

**Delivery.** For each ring $`q`$, the latest row number $`\mathrm{head}_q`$ and the render thread's acknowledgment $`a_q`$ start at 0.

1. At publication the engine reads $`a_q`$ and copies rows in ascending order from $`\max(a_q,\mathrm{head}_q-N_{ring,q})+1`$ through $`\mathrm{head}_q`$, where $`N_{ring,q}`$ is the ring capacity. An empty increment has `first_seq` = `n_rows` = 0.
2. The render thread ignores rows up to the last received number $`s_{last}`$, initially 0. For each new number $`s`$ it adds $`s-s_{last}-1`$ to `missed`, appends the row and sets $`s_{last}=s`$. This counts each gap once, even if several snapshots carried it.
3. After merging, the render thread acknowledges $`s_{last}`$. The total received, including rows since evicted, plus `missed` equals the snapshot's `ring_head` for this ring [D].

In [**Run information**](#1324-run-controls-run-control), **Diagnostics** shows **Records missed**, the sum over all eight rings. **Records kept for display** shows counts of retained, missed and dropped rows for each ring, without `TRUTH`, `DWELL_TRUTH` and `EVAL` while truth is hidden. **Retained from** gives the first retained row's time in seconds when available, except for `OCC`. It uses `start_us` for dwells and detections, `t_term_us` for jobs and `t_us` for other records.

**Tracks** and **Events** show the missed count and retention start after gaps or evictions in `LOOK` and `EVENT` respectively. **Track history** and **Target history** report gaps and evictions for `LOOK` and, with truth shown, `DWELL_TRUTH`. **Resources** combines the missed and dropped counts of `LOOK` and `EVENT`.

**Late text.** Rows can arrive before the text they reference. The tap numbers distinct texts from 1. Starting after the last consecutively acknowledged index (initially 0), each snapshot carries as many consecutive entries as fit, deferring the rest. Each entry costs 12 bytes plus its UTF-8 length against a 262,144-byte allowance, so a single larger entry causes [display failure](#1313-engine-connection-run-observer).

A cell waiting for text shows `?` and cannot be copied as exact text. The final snapshot can still leave texts missing.

- **Events** waits at a row missing the event name, source, reason, code or tag. Once delivery ends, it applies the filters even to incomplete rows. **Radar observations** hides an event if its name, source or code is still unresolved.
- **Tracks** waits for the job state, then skips any row still missing that state at completion.
- **Beam timeline** and the real-time metrics in **Resources** stop at a row missing required text. Later rows in that ring remain unavailable until the text arrives, even if delivery has ended.

**Dwell capacity.** The default past window $`W_p`$ of the beam timeline and the shortest dwell $`t_{\min}`$ give a design value for the fixed `DWELL` ring size. Round the required number of rows up to a power of two.

<a id="eq-13-013"></a>
**EQ-13-013 Dwell ring capacity** [D]

```math
N_{ring,\mathrm{DWELL}}=2^{\left\lceil\log_2\left\lceil W_p/t_{\min}\right\rceil\right\rceil}.
```

For $`W_p=5{,}000{,}000`$ µs and $`t_{\min}=1{,}000`$ µs, 5,000 rows round up to 8,192. The capacity stays fixed if the window or dwell duration changes. The `LOOK` ring also holds jobs that never ran.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-027"></a>REQ-GUI-027 | The GUI shall separate missed and dropped counts and show each available retention start except for `OCC`. | Exact per-ring accounting and summed count in the slow-reader case. Exact eviction count and first retained time in µs in the store check. | [test_session_run.cpp](../../tests/unit/gui/test_session_run.cpp) `[gui_shell][session][REQ-GUI-027]` and [test_record_store.cpp](../../tests/unit/gui/test_record_store.cpp) `[gui_shell][store]` |

### 13.3b.7 Refresh rates

The visible window uses vertical synchronization. The [display clock](#eq-13-012) and moving symbols can advance each frame without a [new snapshot](#133b3-snapshot-publication-points). **Tracks** updates on each new snapshot or change of display time.

To keep changing text readable, the GUI normally refreshes it at 4 Hz [A] (ADR-0136), once every 250,000 wall-clock µs. This interval applies to new rows in **Events**, header text in **Beam timeline**, headers, notices and hover readouts in **Track history** and **Target history**, and text in **Resources**. A new run or a change of viewpoint, filter or display mode can trigger an immediate update.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-017"></a>REQ-GUI-017 | Timed text shall persist until the interval elapses unless an immediate update or reset applies. | At 4 Hz the table and detail timers reject 249,999 µs and accept 250,000 µs. The track check keeps sequence and display time fixed. | [test_table_common.cpp](../../tests/unit/gui_tables/test_table_common.cpp) `[gui_tables]`, [test_track_table.cpp](../../tests/unit/gui_tables/test_track_table.cpp) `[gui_tables][tracks]` and [test_text.cpp](../../tests/unit/gui_detail/test_text.cpp) `[gui_detail]` |

### 13.3b.8 Capacity

The [capacity calculation](../../src/gui/model/snapshot.cpp) estimates the payload of three snapshot slots and the capped histories in bytes. Each cell takes 8 bytes. For ring $`q`$ let $`c_q`$ be the cells per row and $`h_q`$ the history cap in rows (0 to exclude uncapped `OCC`). Let $`B_s`$ cover one header and its track, truth and unstarted job rows.

```math
B_{slot}=B_s+8\sum_q N_{ring,q}c_q+262{,}144,\qquad
B_{total}=3B_{slot}+8\sum_q h_qc_q .
```

**TV-GUI-007 Ring and snapshot capacity** [D]. The [capacity test](../../tests/unit/gui/test_budget.cpp) uses the [tap table](#1314-gui-tap) for cell counts and capacities. It assumes 300 tracks, 300 truth rows and 910 waiting jobs for `SCN-OVERLOAD-DEMO`.

The test estimates 256 bytes for the header, 400 per track, 160 per truth row and 128 per job. This gives $`B_s=256+300(400+160)+910(128)=284{,}736`$ bytes. The rings add 21,471,232 bytes per slot. Including the string allowance gives 22,018,112 bytes per slot and 66,054,336 bytes (62.99 MiB) for three. Adding 472 MiB of histories gives **534.99 MiB** ($`1`$ MiB = $`2^{20}`$ bytes).

This estimate excludes the tap, history sequence numbers, string indexes, open bins and other dynamic storage. Actual row sizes also affect process memory.

### 13.3b.9 GUI scripts: test interface

<a id="req-gui-025"></a>REQ-GUI-025 covers GUI scripts, which PHAROS v1.1.0 does not support, so [`--gui-script`](../../src/app/cli.cpp) returns `E-CFG CLI_NOT_BUILT` with exit code 2 ([test_commands.cpp](../../tests/unit/cli/test_commands.cpp) `[cli][notbuilt]`).

### 13.3b.10 Delivering engine events

The GUI derives [state transitions](#133a2-transitions) from snapshots published by the [run observer](#alg-13-1) and a separate [run outcome](../../src/gui/model/engine_channels.hpp) containing the result, performance entries, diagnosis and run folder path if available. It polls at frame start, skipping the first frame after launch and any `STARTING` frame still waiting for layout.

1. Read `engine_done` once for this poll.
2. Take the latest snapshot. For a new snapshot, [merge and acknowledge](#133b6-acknowledgments-and-missing-records) its rows and texts. If step 1 saw completion, mark text delivery complete even without a new snapshot. Deliver the events of a new snapshot in the order below.
3. Only if step 1 saw completion, [take the outcome](02_system_architecture.md#261-thread-model) and apply the completion rules to the state **after** those events.

| Snapshot condition, in order | Event |
|---|---|
| First snapshot received, even if already `END` | `START_OK` with `start_paused` true exactly for `PAUSED` |
| `step_done_seq` increased | One `STEP_REACHED` with `t_hold_us` |
| `step_interrupt_seq` increased | One `STEP_REACHED` with `t_hold_us` marked interrupted. The GUI treats this as a notification because the pause already changed state. |
| First `FINALIZING` header | `SCENARIO_END` only if `stop` is absent |

**Completion.** A `REJECTED` outcome before any snapshot gives `START_FOLDER_EXISTS` for `OUTPUT_EXISTS` and `START_REJECTED` otherwise. Processing ends there. In all other cases, the GUI receives `ENGINE_ERROR` only if still in `STARTING`, `RUNNING`, `PAUSED` or `STEPPING`. It then receives `FINALIZED` with the outcome status.

## 13.4 Display rules

### 13.4.1 Coordinates and screen transforms

**Plan view (PPI)** places north at the top and east on the right. Its range axis determines how far a symbol lies from the radar. Both scopes place bearing relative to the radar face on the horizontal axis.

<a id="eq-13-014"></a>
**EQ-13-014 Plan coordinates** [D]

```math
(X,Y)=
\begin{cases}
(R\sin\alpha,R\cos\alpha)&\text{SLANT},\\
(x,y)&\text{GROUND},
\end{cases}
\qquad \alpha=B+\alpha_f .
```

Here $`(x,y,z)`$ are east, north and up in meters, $`R`$ is slant range in meters, $`B`$ is bearing, $`E`$ is elevation and $`\alpha_f`$ is the face azimuth. Angles are in radians. The GUI uses [EQ-04-009](04_coordinates_earth.md#eq-04-009) for range and angles. It skips a nonfinite position and omits a mark if the required conversion fails. A finite ground projection needs no range check.

<a id="eq-13-015"></a>
**EQ-13-015 Plan coordinates to pixels and back** [D]

```math
\begin{aligned}
x_s&=c_x+\kappa_{px}(X-X_c),& y_s&=c_y-\kappa_{px}(Y-Y_c),\\
X&=X_c+(x_s-c_x)/\kappa_{px},& Y&=Y_c-(y_s-c_y)/\kappa_{px}.
\end{aligned}
```

The plot center $`(c_x,c_y)`$ in pixels represents $`(X_c,Y_c)`$ in meters. Both axes use $`\kappa_{px}`$ pixels per meter, with screen $`y`$ increasing downward. Zoom holds the point under the pointer fixed.

<a id="eq-13-016"></a>
**EQ-13-016 Scope axes** [D]

```math
\begin{aligned}
\text{B-scope:}\quad (u,v)&=(B/K_{d2r},R/1000),&
(B,R)&=(uK_{d2r},1000v),\\
\text{C-scope:}\quad (u,v)&=(B/K_{d2r},E/K_{d2r}),&
(B,E)&=(uK_{d2r},vK_{d2r}).
\end{aligned}
```

Both axes are linear. Here $`K_{d2r}`$ is [radians per degree](04_coordinates_earth.md#eq-04-012). The scopes show angles in degrees and range in kilometers.

**Initial extent.** The receive guide can reach beyond both the [PPI fit](#1325-plan-position-view-ppi) and the [B-scope range](#1326-b-scope-and-c-scope-b-scope-c-scope). Suppose the upper receive limits are 136 km for the shortest dwell and 286 km for the longest, with **Map range** at its default of 150 km. For a covered maximum of 140 km, the guide reaches 286 km while the PPI fit, B-scope range and beam length stay at 150 km. At a covered maximum of 151 km, all four reach 286 km [D].

The PPI centers the bounding box of the sector from the radar to the fit range and scales it to fill 92% of the plot in the tighter dimension.

<a id="eq-13-017"></a>
**EQ-13-017 Beam edges, gate and footprint** [D]

```math
\begin{aligned}
h_B&=\tfrac12\theta^b_{2w}(\hat b),& h_E&=\tfrac12\theta^e_{2w}(\hat e-e_b),\\
\alpha_\pm&=\hat b+\alpha_f\pm h_B,& R_\pm&=\hat R\pm G_h .
\end{aligned}
```

For a dwell aimed at range $`\hat R`$, bearing $`\hat b`$ and elevation $`\hat e`$, the GUI takes the [two-way widths](06_radar_sensor_model.md#eq-06-027) from the run's tables. Here $`e_b`$ is the face tilt. The gate uses the latest dwell aim of the running look and the radar's gate half-length $`G_h`$ in meters.

| View | Beam and gate |
|---|---|
| PPI | Draw the sector between $`\alpha_-`$ and $`\alpha_+`$ from zero to the beam length. The gate occupies the same angles between $`R_-`$ and $`R_+`$. In `GROUND` multiply only the two gate radii by $`\cos\hat e`$. |
| B-scope | Draw a strip over $`\hat b\pm h_B`$ from zero to the beam length and a gate rectangle over the same bearings from $`R_-`$ to $`R_+`$. |
| C-scope | Draw an axis-aligned ellipse centered at $`(\hat b,\hat e)`$ with semiaxes $`(h_B,h_E)`$, converted to degrees. |

Without the width tables, the PPI and B-scope draw the aim as a line and the gate as a segment. The C-scope marks the aim with a cross.

### 13.4.2 Symbols and states

Shape and fill distinguish the five track states. Each track label starts with the track ID. The table lists [base colors](#1343-colors-and-contrast) before theme adjustments, with `DARK` first and `LIGHT` second. In the [aggregated timeline](#1327-beam-timeline-gantt), **Selected track** rows stack `TRACK`, `INIT`, `CONFIRM` and switching from bottom to top in table order. **Shared antenna** uses fixed bands in **Job kind** order.

| Object or state | Mark | Color |
|---|---|---|
| Initiating track in acquisition or with no phase recorded | Open square | `ORANGE` |
| Track awaiting confirmation | Open square with center dot | `YELLOW` |
| Confirmed track, no consecutive missed detections | Filled circle | `SKY_BLUE` |
| Confirmed track predicting after missed detections | Open circle. The label adds a space, `m` and the consecutive count. | `SKY_BLUE` |
| Ended track within the **Ended track visibility** interval | × at the last estimate. The map shows the ID and the readout adds the end reason. | `GREY_60` |
| Selected track | Additional 2 px ring | `WHITE` / `BLACK` |
| Simulated target in **Analyst view** | + with an extra ring for an [F1 loss](11_evaluation_metrics.md#mdl-evl-lost-v1) | `WHITE` / `GREY_40`, ring `VERMILLION` |
| Selected simulated target | Outer ring | `WHITE` / `BLACK` |
| Track linked to a simulated target | Dotted line between the two positions | `GREY_60` |
| Track and truth trails | Solid paths at opacity 0.7 and 0.5, respectively | Track color and `WHITE` / `BLACK` |
| [Position uncertainty](#eq-13-025) and velocity | Closed contour and line to the projected endpoint | Track color |
| C-scope detection | Dot with a cross extending one standard deviation each way in bearing and elevation. Fill only for `OWN` or `OPPORTUNISTIC`. | `REDDISH_PURPLE` |
| Beam | [Wedge, strip or footprint](#eq-13-017), with a 2.5 px outline for a running dwell and 1 px otherwise, before scaling | Job kind, or `GREY_60` if unknown |
| PPI guides | Solid field edges and range rings, dotted receive limits | `MUTED_DARK` / `GREY_40` |
| Timeline bars for `TRACK`, `INIT`, `CONFIRM` and `SEARCH` | Solid, with no letter for `TRACK` and `I`, `C` and `S` for the others when space permits | `SKY_BLUE`, `ORANGE`, `YELLOW`, `BLUISH_GREEN` |
| Decision hold and reserved search block | Forward and backward hatching, with `DEC` and `RSV` when space permits | `GREY_60` and `BLUISH_GREEN` |
| Beam switching interval | Dots | `GREY_60` |
| Selected track and running look on the timeline | Underline on the track's recorded look bars and outline around the running look | `WHITE` / `BLACK` |
| Late finish | Outline on an individual look bar and boxed `!` at completion | `VERMILLION` outline |
| Release delayed by the minimum revisit interval | Downward triangle at the effective release, with a dotted line from the requested release when known and different | `REDDISH_PURPLE` |
| Policy decision report | Diamond | `WHITE` |
| Canceled or discarded job | Slashed circle at termination. A recorded cause other than `TRACK_END` can label it. | `VERMILLION` |
| Release to deadline in a track row | Thin bar with ticks at visible endpoints | `MUTED_DARK` / `GREY_40` |
| Missing occupancy data | Dotted box, full height for no data or across the top for a partly missing column. Add a cross at widths of at least 6 scaled pixels. | `MUTED_DARK` / `GREY_40` |
| Open occupancy bin | Dotted left edge | `WHITE` / `BLACK` |

Beam fills fade with age. The most recent dwell has index zero, and $`N_w`$ is [**Recent beam wedges**](#1361-internal-gui-constants-inf-gui-v1). For index $`0\le i\lt N_w`$ the fill opacity is $`0.25(1-i/N_w)`$. In `DARK` an unselected, completed dwell has outline opacity $`1-i/N_w`$. Running and selected outlines and `LIGHT` outlines are opaque. A gate drawn with beamwidth data has half-opacity fill.

### 13.4.3 Colors and contrast

The [palette](../../src/gui/display/colors.hpp) specifies red, green and blue as eight-bit sRGB channels. Contrast compares the luminances of two colors. For a translucent fill, first mix each channel with the background in proportion to opacity, without rounding.

<a id="eq-13-018"></a>
**EQ-13-018 Relative luminance** [D]

```math
\begin{aligned}
C_\chi&=\begin{cases}
C_{8,\chi}/(255\cdot12.92)&C_{8,\chi}/255\le0.04045,\\
((C_{8,\chi}/255+0.055)/1.055)^{2.4}&\text{otherwise},
\end{cases}\\
L_Y&=0.2126C_R+0.7152C_G+0.0722C_B .
\end{aligned}
```

For each red, green or blue channel $`\chi`$, $`C_{8,\chi}`$ is the value on the 0–255 scale and $`C_\chi`$ its linear value.

<a id="eq-13-019"></a>
**EQ-13-019 Contrast ratio** [D]

```math
C_r=\frac{L_{Y,1}+0.05}{L_{Y,2}+0.05},\qquad L_{Y,1}\ge L_{Y,2}.
```

The lighter color supplies $`L_{Y,1}`$. PHAROS adopts minimum contrast ratios of 4.5 to 1 for text and 3 to 1 for lines and symbols [A] to keep both legible against plot and panel backgrounds (ADR-0136), using [W3C (2025)](C_references.md#w3c-wcag21), secs. 1.4.1, 1.4.3 and 1.4.11 [P].

1. The default `DARK` plot and panel backgrounds are `#121212` and `#1E1E1E`. The palette allows all seven chromatic colors for symbols. Of those seven, only `BLUE` and `VERMILLION` are excluded from text. Body and muted text use `TEXT_DARK` and `MUTED_DARK`.
2. The `LIGHT` backgrounds are `#FFFFFF` and `#F2F2F2`. The palette assigns `TEXT_LIGHT` and `MUTED_LIGHT` to text. Its approved line colors are `BLACK`, `BLUE`, `BLUISH_GREEN`, `VERMILLION` and `GREY_40`. For timeline series and beam outlines, repeatedly multiply each channel by 0.95 and truncate to an integer until contrast against the light panel reaches 3.1.
3. In `LIGHT` a filled timeline bar at least 4 px wide has a `TEXT_LIGHT` outline.
4. Tracks and detections get a 1 px `TEXT_LIGHT` border in `LIGHT`. In `DARK` they get a `DARK_BG` border when wedges are present. Without a border, a `SKY_BLUE` track on the opaque `SKY_BLUE` edge of a tracking beam would have a contrast of 1 to 1 [D].
5. Individual timeline bars use `TEXT_LIGHT` lettering in both themes.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-016"></a>REQ-GUI-016 | Track states and timeline kinds shall have cues independent of color. | Five distinct combinations of shape and fill. Timeline styles sharing a base color differ in pattern or lettering. | [test_symbols.cpp](../../tests/unit/gui_display/test_symbols.cpp) `[gui_display]` |
| <a id="req-gui-044"></a>REQ-GUI-044 | The palette shall meet the contrast thresholds for the tested uses on plot and panel backgrounds. | At least 4.5 to 1 for approved text and 3 to 1 for approved lines and dark-theme symbols. Workspace borders and separators reach 3 to 1 in both themes. | [test_colors.cpp](../../tests/unit/gui_display/test_colors.cpp) `[TV-GUI-009]` and [test_workspace_layout.cpp](../../tests/unit/gui/test_workspace_layout.cpp) `[gui_shell][style]` |

### 13.4.4 Displaying and copying numbers

A compact readout rounds for readability. An exact copy gives the recorded value in its original unit.

<a id="eq-13-020"></a>
**EQ-13-020 Exact time and duration strings** [D]

```math
\begin{aligned}
q_n&=\lfloor |t|/10^n\rfloor,& f_n&=|t|-10^nq_n,\\
\mathrm{txt}_n(t)&=\mathrm{sign}(t)\Vert\mathrm{digits}(q_n)\Vert\text{.}\Vert\mathrm{pad}_n(f_n),&
\mathrm{txt}_s&=\mathrm{txt}_6,\quad\mathrm{txt}_{ms}=\mathrm{txt}_3 .
\end{aligned}
```

For integer microseconds $`t`$, concatenate a minus sign (`-`) for negative input, then the integer part, a decimal point and exactly $`n`$ digits, padding the remainder on the left with zeros. For example, −1,500 µs gives `-1.500` in milliseconds.

| Compact readout | Rule | Example |
|---|---|---|
| Point in time | Round magnitude to milliseconds, half up, then print seconds with three decimals followed by a space and `s`. Prefix `−` for a negative, nonzero result. | 400 µs → `0.000 s`, copied as `400` |
| Duration | The time rule applies except to nonzero magnitudes below 1 ms, which retain full precision in seconds without trailing zeros. | 400 µs → `0.0004 s` |
| Setting | Preserve every fractional millisecond in the same way. Whole milliseconds follow the time rule. | 1,500 µs → `0.0015 s` |
| Selected interval | For a span below 1 s, show both endpoints in exact seconds and durations in exact milliseconds. For longer spans, use compact times and the [interval rounding rule](#1327-beam-timeline-gantt). The endpoints share one unit. | A 100 µs contribution reads `0.100 ms` in a 999,999 µs span and `0.0001 s` in a 1 s span. |

**Tables and readouts.** A measured quantity carries its unit beside the number or in the heading, for example **Time (s)**. The [record columns](../../src/gui/display/ring_columns.hpp) in **Events**, **Tracks** and the recorded tables in **Results** use the formats below. A nonfinite number gives an empty cell. The table formatter removes the minus sign when the result rounds to zero.

| Quantity | Display |
|---|---|
| Duration, range, angles, offsets in beamwidths | Milliseconds, kilometers, degrees, beamwidths, each with three decimals |
| Position, position error, speed | Meters or m/s with one decimal |
| Acceleration, level already in decibels | m/s² or dB with two decimals |
| Other real number | Four significant digits |
| Integer, flag | Ungrouped decimal, `0` or `1`. Compact counts use commas between groups of three digits. |

In **Tracks**, slack and relative deadlines use three decimal places in seconds, except that nonzero magnitudes below 1 ms retain microsecond precision. A known F1 loss time appears in exact seconds after **LOST**.

The detail pane and the map and timeline hover readouts convert meters to kilometers and radians to degrees, both with three decimals. They round other real quantities to three decimal places without padding. Dwell length uses milliseconds with three decimals.

**Probabilities.** The GUI shows four decimals through 0.9999 and `> 0.9999` above it through 1. Values outside $`[0,1]`$ read **Unavailable**. [TV-GUI-010](#tv-gui-010) checks the following separate string format.

<a id="eq-13-021"></a>
**EQ-13-021 Probability string** [D]

```math
\mathrm{txt}_p(p)=
\begin{cases}
\text{0 or 1}&p=0\text{ or }p=1,\\
\mathrm{sci}_2(p)&0\lt p\lt 10^{-4},\\
\text{1-}\Vert\mathrm{sci}_2(1-p)&1-10^{-4}\lt p\lt 1,\\
\mathrm{fixed}_4(p)&\text{otherwise}.
\end{cases}
```

Here $`p`$ is a probability, $`\mathrm{sci}_2`$ uses scientific notation with two decimals and $`\mathrm{fixed}_4`$ uses four decimal places. For example, 0.99996 gives `1-4.00e-05` in the test and `> 0.9999` on screen.

**Detection statistics.** The plots in **Track history** and **Target history** use $`10\log_{10}y`$ for a linear power ratio $`y`$, with a floor of −100 dB. Hovering over a point shows its plotted value to at most six significant digits and its visible record fields in the original units, including integer µs for times. The [formatter test](../../tests/unit/gui_display/test_number_text.cpp) checks the strings below.

<a id="eq-13-022"></a>
**EQ-13-022 Detection statistic in decibels** [D]

```math
\mathrm{txt}_{dB}(y)=
\begin{cases}
\mathrm{fixed}_2(10\log_{10}y)&y>10^{-10},\\
\text{floor label}&y\le 10^{-10}.
\end{cases}
```

Here $`\mathrm{fixed}_2`$ uses two decimal places. For $`y=0.5`$ the string is `-3.01`. The floor label is `<=-100.00`.

**Abbreviated text.** A short hash shows the first 12 characters, or eight in the build differences of **Compare**. If two different hashes share that prefix, **Compare** extends both through the first differing character. A cell that shortens its text ends in `…` and shows the full text on hover.

**Summary and comparison.** In **Results** and **Resources**, counts are integers and fractions are percentages with two decimals. **Beam timeline** uses the same percentage format. The [final check in **Resources**](#1329-resources-resources) shows the recorded `_FRAC` value with four decimals.

| Metric suffix | Summary display |
|---|---|
| `_US` | Milliseconds with three decimals. **Results** rounds to whole microseconds first, ties to even (1,500.5 µs gives `1.500 ms`). **Resources** divides by 1,000 before rounding its live values. |
| `_M`, `_MPS`, `_MPS2`, `_DB` | Two decimals in m, m/s, m/s² or dB |
| `_S` | Three decimals in seconds |
| Other real metrics | Four significant digits |

[**Compare**](#13213-comparing-runs-compare) uses the same decimal places for both values and their difference. Counts stay whole. For other values the initial precision follows the table. For four significant digits, the GUI uses the decimal places needed by the smaller nonzero magnitude, limited to 0 through 15 (0 for two zeros). The GUI adds one place at a time until distinct values look different and a nonzero difference is visible. For percentages and milliseconds the decimal point shifts after rounding in the original unit. Positive differences carry `+` and differences of percentages use percentage points (`pp`).

**Exact copy.** A record field gives integer microseconds, a decimal integer, `0` or `1`, the stored token or the [shortest real in the original unit](12_logs_manifest.md#eq-12-001). An absent field gives an empty string. [Pending text](#133b6-acknowledgments-and-missing-records) prevents exact copy. Saved result cells retain their original text.

**GUI estimate** marks a value calculated for display. A calculated value copied with its equation ID has a tab before the ID.

| Selection | Clipboard contents |
|---|---|
| [**Tracks**](#1328-track-table-tracks) | Range in m and angles in rad append a tab and [`EQ-04-009`](04_coordinates_earth.md#eq-04-009). Speed in m/s and slack in integer µs append a tab and [`13.2.8`](#1328-track-table-tracks). A known loss time follows `LOST` after a space in integer µs. |
| Map or scope | One field name, tab, exact value and line feed per copyable field, skipping hidden truth. An available record takes precedence over the plotted position. A calculated position gives `p_e_m`, `p_n_m` and `p_u_m` with a second tab and [EQ-13-024](#eq-13-024) or [EQ-13-028](#eq-13-028) on each line. |
| [**Beam timeline**](#1327-beam-timeline-gantt) | Tab-separated field names, one line feed and tab-separated exact values. Masked event fields are empty. A field that cannot be copied prevents copying the row. |
| **Resources** | Summary metrics and grouped counts use the recorded field when available. A metric, count or auxiliary value calculated from the records uses the shortest binary64 text, a tab and the equation ID. The live policy demand copies as a ratio alone. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-015"></a>REQ-GUI-015 | Displayed run values shall come from records or the calculations defined for the view. | The [final check](#1329-resources-resources) accepts matching binary64 bits, either sign of zero or two absent values for each compared real. Counts must agree exactly. | [test_summary.cpp](../../tests/unit/gui_resources/test_summary.cpp) `[summary][REQ-GUI-015]` and [test_rt_feed.cpp](../../tests/unit/gui_resources/test_rt_feed.cpp) `[rt_feed][REQ-GUI-015]` |
| <a id="req-gui-045"></a>REQ-GUI-045 | Exact copy of a record cell shall preserve its CSV field text. | Byte equality for the field in its recorded unit, including an empty field. | [test_cell_text.cpp](../../tests/unit/gui_display/test_cell_text.cpp) `[gui_display]` and [test_results_model.cpp](../../tests/unit/gui_results/test_results_model.cpp) `[req_gui_045]` |

### 13.4.5 Inputs with units

Time fields convert decimal input to integer microseconds. A bare integer denotes microseconds unless the field supplies seconds. The scenario end time (`run.end_us`) adds `s` to a bare number. A [band period](#1322-schema-generated-settings-settings) takes only a bare number, in seconds. **Go to time (s)** in **Events** trims trailing spaces and tabs and supplies `s` after a final digit.

Numeric settings accept commas in the integer part. The first group has one to three digits and each later group has three. The GUI removes valid separators before parsing. Band periods and **Go to time (s)** do not accept commas.

The parser accepts `-?[0-9]+` for an integer and `-?[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?` for a decimal. Only ASCII spaces, zero or more, may separate the number and a suffix. No surrounding whitespace is allowed. Both U+00B5 and U+03BC stand for micro.

<a id="eq-13-023"></a>
**EQ-13-023 Conversion to integer microseconds** [D]

```math
t_{us}=
\begin{cases}
x&\text{integer, no suffix or microseconds},\\
\mathrm{rnd}(10^3x)&\text{decimal, ms},\\
\mathrm{rnd}(10^6x)&\text{decimal, s}.
\end{cases}
```

An integer form rejects a fraction or exponent, even in `1.0 us`. The suffixes are `us`, `µs`, `μs`, `ms` and `s`. For decimal input $`x`$, $`\mathrm{rnd}`$ rounds the exact scaled decimal to the nearest integer, halves away from zero. Thus `0.0001245 s` gives 124.5 µs before rounding and 125 µs after it, while `-0.0005 ms` gives −1 µs.

The parser distinguishes empty input (`EMPTY`), bad syntax such as `.5 s` (`SYNTAX`), a fraction or exponent in microseconds (`INTEGER_ONLY`) and a rounded result outside $`[-2^{63},2^{63}-1]`$ (`OUT_OF_RANGE`). The [setting's range](10_scenarios.md#105-validation-rules-and-minimum-separation-mdl-scn-minsep-v1) applies separately.

### 13.4.6 Display-only calculations

Between updates a track symbol follows the last estimate, however old it is. The beam still shows the [actual aim](#eq-13-017). The GUI assumes constant velocity [A] to move the symbol to display time without running the tracker again (ADR-0137). A track with no position estimate has no symbol.

<a id="eq-13-024"></a>
**EQ-13-024 Track position and covariance at display time** [D]

```math
\begin{aligned}
\Delta&=\max(0,\mathrm{sec}(t_{disp})-\mathrm{sec}(t_{post})),\\
\mathbf p_d&=\mathbf p+\Delta\mathbf v,\\
\mathbf P_d&=\mathbf P_{pp}+\Delta(\mathbf P_{pv}+\mathbf P_{pv}^{\top})+\Delta^2\mathbf P_{vv}.
\end{aligned}
```

The [track estimate](07_tracker_track_management.md#7131-trackview) supplies position $`\mathbf p`$ in meters, velocity $`\mathbf v`$ in m/s and the position, cross and velocity blocks of its covariance, each 3 by 3. The live estimate time $`t_{post}`$ is `t_last_update_us`. Replay uses `t_post_us` when present. Convert each time to [seconds](03_execution_semantics.md#eq-03-003) before subtracting. The velocity line ends at the projection of $`\mathbf p_d+T\mathbf v`$ for the [leader duration](#1361-internal-gui-constants-inf-gui-v1) $`T`$.

The ellipse describes the propagated estimate. It omits process noise, so its nominal probability does not establish coverage of the target at display time. The center and the covariance projection both use $`\mathbf p_d`$.

<a id="eq-13-025"></a>
**EQ-13-025 Ellipse in plot coordinates** [D]

```math
\begin{aligned}
\lambda_{1,2}&=\frac{\Sigma_{XX}+\Sigma_{YY}}{2}
\pm\sqrt{\left(\frac{\Sigma_{XX}-\Sigma_{YY}}{2}\right)^2+\Sigma_{XY}^2},\\
\phi&=\tfrac12\mathrm{atan2}(2\Sigma_{XY},\Sigma_{XX}-\Sigma_{YY}),\\
\gamma_P&=\sqrt{-2\ln(1-P)},\qquad
(a_1,a_2)=\gamma_P(\sqrt{\lambda_1},\sqrt{\max(0,\lambda_2)}).
\end{aligned}
```

Here $`\Sigma`$ is the two-axis covariance in plot units, $`\lambda_1,\lambda_2`$ are its eigenvalues in descending order, $`a_1,a_2`$ are semiaxis lengths and $`\phi`$ is the major-axis angle from the positive first axis toward the second. At the nominal contour probability $`P=0.95`$, $`\gamma_P`$ is about 2.447747. The **Error ellipses** legend gives the scale to three decimals as **Uncertainty ellipse · scale 2.448**. Omit the ellipse for nonfinite center, covariance or scale, or for $`\lambda_1\le0`$.

Take $`\mathbf e_1=(\cos\phi,\sin\phi)`$ with the first nonzero component positive, choosing the positive first axis for equal eigenvalues. With $`\mathbf e_2=(-e_{1,2},e_{1,1})`$ and center $`\mathbf c`$, form vertices $`\mathbf c+a_1\cos(s_j)\mathbf e_1+a_2\sin(s_j)\mathbf e_2`$ at $`s_j=2\pi j/64`$ for $`j=0,\ldots,63`$. Map each vertex to pixels and close the polygon so that unequal axis scales are respected.

**Plan view.** In `GROUND`, $`\Sigma`$ is the east–north block of $`\mathbf P_d`$. In `SLANT`, use the derivative of [EQ-13-014](#eq-13-014) at $`\mathbf p_d=(x,y,z)`$.

<a id="eq-13-026"></a>
**EQ-13-026 Slant projection** [D]

```math
\begin{aligned}
\rho&=\sqrt{x^2+y^2},\qquad R=\sqrt{\rho^2+z^2},\qquad s=R/\rho,\\
\mathbf J_f&=\begin{bmatrix}
s-x^2z^2/(R\rho^3)&-xyz^2/(R\rho^3)&xz/(R\rho)\\
-xyz^2/(R\rho^3)&s-y^2z^2/(R\rho^3)&yz/(R\rho)
\end{bmatrix},\\
\Sigma&=\mathbf J_f\mathbf P_d\mathbf J_f^\top .
\end{aligned}
```

Here $`\rho`$ is horizontal distance in meters. Omit the slant ellipse for $`\rho\lt1`$ m.

**Scopes.** Select rows of the [measurement Jacobian](04_coordinates_earth.md#eq-04-031) in plot order at the displayed position. The C-scope uses bearing and elevation (rows 2 and 3), the B-scope bearing and range (rows 2 and 1). Omit the ellipse if the [Jacobian is undefined](04_coordinates_earth.md#445-domains-and-singularities).

<a id="eq-13-027"></a>
<a id="eq-13-030"></a>
**EQ-13-027 Bearing and elevation** and **EQ-13-030 Bearing and range** [D]

```math
\begin{aligned}
\mathbf P_{BE}&=\mathbf H_{BE}\mathbf P_d\mathbf H_{BE}^\top,&
\Sigma_C&=\mathbf P_{BE}/K_{d2r}^2,\\
\mathbf P_{Br}&=\mathbf S\mathbf H_{Br}\mathbf P_d\mathbf H_{Br}^\top\mathbf S,&
\Sigma_B&=\mathbf P_{Br},\qquad\mathbf S=\mathrm{diag}(1/K_{d2r},10^{-3}).
\end{aligned}
```

Each $`\mathbf H`$ contains the selected rows. The scale factors convert radians to degrees and meters to kilometers on both sides of the covariance.

<a id="eq-13-028"></a>
**EQ-13-028 Truth position and extrapolation error** [D]

```math
\begin{aligned}
\Delta_m&=\mathrm{sec}(t_{disp})-\mathrm{sec}(t_m),\\
\mathbf p_d^{tr}&=\mathbf p_m^{tr}+\mathbf v_m^{tr}\Delta_m,\\
\lVert\mathbf p_d^{tr}-\mathbf p^{tr}(t_{disp})\rVert&\le\tfrac12 a_{max}\Delta_m^2 .
\end{aligned}
```

The truth mark uses the latest available sample at or before display time. It requires time $`t_m`$, position $`\mathbf p_m^{tr}`$ and velocity $`\mathbf v_m^{tr}`$. Here $`a_{max}`$ bounds the acceleration magnitude over the entire interval. At 20 Hz, a sample is 0.05 s old after one interval. For an acceleration limit of 7 g (68.64655 m/s²), the bound at that age is 0.085808 m. Doubling the age quadruples the bound.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-026"></a>REQ-GUI-026 | The GUI shall use the [shared geometry interface](../../include/pharos/geo.hpp) for measurement coordinates and their Jacobian. | Positions use `enu_to_rbe` and the scope contours use `jac_rbe_wrt_enu`. | [test_coords.cpp](../../tests/unit/gui_display/test_coords.cpp) `[TV-GUI-008]` and [test_predict.cpp](../../tests/unit/gui_display/test_predict.cpp) `[TV-GUI-012]` check the results. |
| <a id="req-gui-047"></a>REQ-GUI-047 | The GUI shall project positions, predict track contours and extrapolate truth according to the display equations. | Within the tolerances of [TV-GUI-008](#tv-gui-008), [TV-GUI-012](#tv-gui-012) and [TV-GUI-013](#tv-gui-013). | [test_coords.cpp](../../tests/unit/gui_display/test_coords.cpp) `[TV-GUI-008]` and [test_predict.cpp](../../tests/unit/gui_display/test_predict.cpp) `[TV-GUI-012]`, `[TV-GUI-013]` |

## 13.5 Performance and languages

### 13.5.1 Performance targets and measurement

<a id="eq-13-029"></a>
<a id="req-gui-018"></a>
<a id="req-gui-042"></a>
<a id="req-gui-043"></a>
The measurement protocol for frame timing (EQ-13-029, REQ-GUI-018), pacing at ×1 (REQ-GUI-042) and memory use (REQ-GUI-043) has no public text or public [TST-GUI-012](#tst-gui-012) test.

### 13.5.2 Display reduction

The GUI limits clutter by [placing map labels in priority order](#1325-plan-position-view-ppi) and [grouping timeline markers](#alg-13-2). When markers in a group tie for earliest time, the first item added to the frame supplies the readout.

In **Track history** and **Target history**, the GUI reduces the number of points it draws. Readout, copy and CSV export still use all recorded points in the selected interval, subject to [history retention](#133b6-acknowledgments-and-missing-records).

| View | Drawing rule |
|---|---|
| Map and [scopes](#1326-b-scope-and-c-scope-b-scope-c-scope) | A trail starts at its first point. Each further point must be at least 2 px from the last one drawn. |
| Time series | The GUI rounds each horizontal pixel offset down to get its column. In each column it keeps the first, minimum, maximum and last samples in their original order, taking the earliest tied extreme and each sample only once. |
| **Track history**, **Target history** | The interval includes both endpoints. Its right endpoint falls in the last column. The curve also includes the nearest sample outside each end when available. |
| **Resources** | The GUI draws **From recorded jobs** in full and groups only **Seen by the policy** by pixel column, over the entire series. |

### 13.5.3 String tables and language

The GUI uses English. The [build](../../cmake/units/gui_shell.cmake) embeds the [string tables](../../src/gui/strings/) and fails if a literal key that the [generator](../../src/gui/strings/gen_strings.cpp) finds in the GUI source has no entry.

A model variant without a display name appears under its recorded code. An empty code reads **Unavailable**. For an unrecognized job end reason, **Beam timeline** replaces underscores with spaces and lowercases capital letters after the first character, so `MY_CODE` reads `My code`. **Resources** does the same for unfamiliar engine counters but shows plug-in counter names as recorded.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-gui-021"></a>REQ-GUI-021 | The embedded English table shall contain unique keys in the [parameter key format](00_document_guide.md#061a-format-checks). | Strictly increasing keys, each with an English string. | [test_strings_session.cpp](../../tests/unit/gui/test_strings_session.cpp) `[REQ-GUI-021]` |
| <a id="req-gui-046"></a>REQ-GUI-046 | The GUI shall use English by default. | `menu.file.label` gives **File** and the tested status substitutions match exactly. | [test_strings_session.cpp](../../tests/unit/gui/test_strings_session.cpp) `[REQ-GUI-046]` |

### 13.5.4 Accessibility scope

The GUI provides [keyboard controls](#1336-keyboard-controls), [shape and color cues](#1342-symbols-and-states) and [contrast rules](#1343-colors-and-contrast). Text size combines monitor scaling with the [session scale](#1362-gui-session-file-not-simulation-configuration). The size menu offers 75%, 100%, 125%, 150% and 200%.

## 13.6 Parameters

### 13.6.1 Internal `gui.*` constants: INF-GUI-v1

The [GUI constants](../../src/gui/model/gui_params.hpp) have no configuration keys. The names in bold appear under **Display settings** in **Run information**. Initial values apply before a session preference or a view choice takes effect.

| Quantity | Value | Purpose |
|---|---|---|
| Speed $`S_{pm}`$ and initial pause | 1,000 (×1), off | Start [pacing](#133b2-pacing) |
| **Maximum pace delay** $`L_{max}`$ | 250,000 µs | Re-anchor the pacing clock |
| **Snapshot period** $`P_{snap}`$ | 4,000 µs | Space [periodic publications](#133b3-snapshot-publication-points) in wall time |
| Buffer and history capacities | [Ring table](#1314-gui-tap) | Limit records waiting for display and records retained |
| **Target trail sampling interval** | 20 samples | Retain truth samples with a grid index divisible by 20 |
| **Event detail** | `L2` | Fixed level of the live event list, independent of `logging.level`. The code lists the levels with the default first: `L2`, `L1`, `L3`. |
| **Timeline history**, **Timeline look-ahead** | 5 s each | Base window before [view adjustments](#1327-beam-timeline-gantt) |
| **Timeline rows at start** | **Job kind** | Initial grouping of jobs |
| **Maximum queue rows** | 16 | Limit the waiting jobs that the bracket keys step through |
| **Minimum dwell width** $`m_{px}`$ | 2 px | Threshold for individual bars |
| **Range axis at start**, **Map range** | **Slant range**, 150,000 m | [Initial plan view](#1325-plan-position-view-ppi) |
| **Range ring spacing** | 25,000 m | Space range rings on the plan view |
| **Recent beam wedges** $`N_w`$ | 16 | Show recent beam positions |
| **Trail duration**, **Velocity leader duration** | 30 s each | Past path and forward projection |
| **Analyst view at start**, **Extrapolate target positions** | **Off**, **On** | Hide truth initially and extrapolate target positions when shown |
| **Track prediction**, **Uncertainty ellipse probability** $`P`$ | **Constant velocity**, 0.95 | [Prediction and ellipse scale](#1346-display-only-calculations) |
| **Ended track visibility** | 5 s | Retain a mark after termination |
| **Table refresh rate** | 4 Hz | [Scheduled refresh](#133b7-refresh-rates) |
| **Beam occupancy interval** $`\Delta_u`$ | 1 s | Width of one occupancy bin |
| **Series sampling limit** | 2 | Mode that keeps [up to four samples per pixel column](#1352-display-reduction) |

### 13.6.2 GUI session file: not simulation configuration

The GUI remembers preferences and recent paths in `<package folder>/gui/session.toml`. The engine does not read this file. The [session file](../../src/gui/model/session.cpp) contains the following seven entries under `[session]`.

| Setting | Type | Default | Meaning |
|---|---|---|---|
| `theme` | String | `"DARK"` | `DARK` or `LIGHT` palette |
| `font_scale` | Float | `1.0` | Finite scale of at least 0.75. Clamp values above 2.0 to 2.0. |
| `start_paused` | Boolean | `false` | Pause at the start of a run |
| `out_root` | String | `"out"` | Nonempty output root, relative paths resolved from the package folder |
| `validate_debounce_us` | Integer | 500,000 | Wall time without another validation request, from 0 to 10,000,000 µs inclusive |
| `recent_files` | Array of strings | `[]` | Up to 16 recent scenario paths |
| `recent_results` | Array of strings | `[]` | Up to 16 recent result folders |

Adding a path moves it to the front, removes identical entries and drops the oldest beyond the limit. Result folders also match by file system equivalence. An invalid list is cleared as a whole.

The GUI starts with defaults if it cannot open the file. Invalid TOML or a missing `[session]` table also gives all defaults, with a diagnostic. In a valid table, each absent or invalid setting keeps its own default. The GUI reports invalid settings and can also flag unrecognized names.

The GUI saves preferences and recent paths as they change and shows a notice if the save fails.

## 13.7 Requirements and traceability

### 13.7.1 Requirement index

Each section gives its own requirements, with acceptance criteria and public tests where available. The [test index](#139-required-tests-definitions-in-ch14) describes what the tests check.

### 13.7.2 Scope map

The scope map, which assigns each part of the GUI to its sections, has no public text.

### 13.7.3 Links to other chapters' requirements

| Related requirement | GUI responsibility |
|---|---|
| [REQ-EXE-001](03_execution_semantics.md#req-exe-001) and [REQ-EXE-029](03_execution_semantics.md#req-exe-029) | Preserve the result hash under [repetition](#req-gui-010) and [pacing](#req-gui-011) for the same inputs, platform and build. |
| [REQ-EXE-010](03_execution_semantics.md#req-exe-010) | [Truth visibility](#req-gui-022) changes what the reader can see. It gives radar control and plug-ins no access to truth events. |
| [REQ-GEO-006](04_coordinates_earth.md#req-geo-006) | The [GUI](#req-gui-026) uses the same measurement coordinates as the radar. |
| [Validation rules](10_scenarios.md#105-validation-rules-and-minimum-separation-mdl-scn-minsep-v1) | Present the [diagnostic fields](#req-gui-036) and [locate the input](#req-gui-037). |
| [REQ-LOG-001](12_logs_manifest.md#req-log-001) and [REQ-LOG-027](12_logs_manifest.md#req-log-027) | Choose the [output root](#req-gui-023) above the standard run path and apply the folder checks before [replay](#req-gui-019). |

## 13.8 Test vectors

The [GUI registry entry](../../registry/gui.toml) lists all 13 vectors. A printed reference with $`n`$ decimal places uses $`b(n)=0.5\cdot10^{-n}+10^{-12}`$ in the indicated unit. Tolerances are absolute unless marked relative.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-gui-001"></a>TV-GUI-001 | Timeline aggregation, absolute grid across a pan and a negative left edge, clipping and lane totals | Exact µs and decisions. Printed pixels $`b(4)`$, formula error below $`10^{-12}`$ px. | [test_gantt_math.cpp](../../tests/unit/gui_gantt/test_gantt_math.cpp) `[TV-GUI-001]` |
| <a id="tv-gui-002"></a>TV-GUI-002 | Open and closed occupancy bins, including the running look, idle time and a truncated final bin | Exact µs | [test_occupancy.cpp](../../tests/unit/gui_resources/test_occupancy.cpp) `[TV-GUI-002]`, [test_tap.cpp](../../tests/unit/gui_engine/test_tap.cpp) `[TV-GUI-002]` |
| <a id="tv-gui-003"></a>TV-GUI-003 | Output paths and collision probability of the 48-bit cell hash prefix | Exact paths and zero cases. Relative $`10^{-3}`$ for tabulated probabilities, 2% for the separate approximation. | [test_run_folder.cpp](../../tests/unit/gui_runctl/test_run_folder.cpp) `[TV-GUI-003]` |
| <a id="tv-gui-004"></a>TV-GUI-004 | Thirteen pacing cases and display time from the snapshot state | Exact µs and decisions | [test_tv_gui_004.cpp](../../tests/unit/gui_engine/test_tv_gui_004.cpp) `[TV-GUI-004]`, [test_pacing.cpp](../../tests/unit/gui/test_pacing.cpp) `[TV-GUI-004]` |
| <a id="tv-gui-005"></a>TV-GUI-005 | State after each event of eight sequences, the 66 defined combinations of state and event, and return to the remembered state | Exact states and counts | [test_fsm.cpp](../../tests/unit/gui/test_fsm.cpp) `[TV-GUI-005]`, `[gui_shell][fsm]`, [test_validate.cpp](../../tests/unit/gui_editor/test_validate.cpp) `[TV-GUI-005]` |
| <a id="tv-gui-006"></a>TV-GUI-006 | Triple-buffer slots, freshness and reads in one fixed order and the enumerated interleavings | Exact states and order counts, zero invariant violations | [triple_buffer_tests.cpp](../../tests/pilot_gui/triple_buffer_tests.cpp) `[TV-GUI-006]` |
| <a id="tv-gui-007"></a>TV-GUI-007 | Ring element sizes, storage estimates, frames covered and bytes per snapshot. Track, truth and job rows fit within 400, 160 and 160 bytes, respectively. | Exact sizes, relative $`10^{-6}`$ for rates and history, relative $`10^{-3}`$ for bandwidth, otherwise half a unit in the last printed place | [test_budget.cpp](../../tests/unit/gui/test_budget.cpp) `[TV-GUI-007]` |
| <a id="tv-gui-008"></a>TV-GUI-008 | Plan, pixel and scope coordinates, gates, wedges and footprint | Exact ground coordinates, $`10^{-6}`$ m or px, $`10^{-9}`$ degrees or km, printed values $`b(n)`$, wedge edges $`b(4)/2+b(5)`$ degrees | [test_coords.cpp](../../tests/unit/gui_display/test_coords.cpp) `[TV-GUI-008]`, [test_layers_view.cpp](../../tests/unit/gui_geo/test_layers_view.cpp) `[TV-GUI-008]` |
| <a id="tv-gui-009"></a>TV-GUI-009 | Palette values, allowed uses, luminance, contrast and blended fills | Exact tokens and eligibility, $`b(6)`$ luminance, $`10^{-4}`$ contrast and $`5\times10^{-5}`$ for `VERMILLION` on a 25% `YELLOW` fill over `DARK_BG` | [test_colors.cpp](../../tests/unit/gui_display/test_colors.cpp) `[TV-GUI-009]` |
| <a id="tv-gui-010"></a>TV-GUI-010 | Exact time, angle, range, probability and general formats, negative zero and floating-point input | Exact strings, accepted binary64 bits and rejections | [test_number_text.cpp](../../tests/unit/gui_display/test_number_text.cpp) `[TV-GUI-010]`, [test_input_parse.cpp](../../tests/unit/gui_display/test_input_parse.cpp) `[TV-GUI-010]` |
| <a id="tv-gui-011"></a>TV-GUI-011 | Time suffixes, rounding at half a microsecond, syntax and range errors | Exact integer µs or rejection | [test_input_parse.cpp](../../tests/unit/gui_display/test_input_parse.cpp) `[TV-GUI-011]` |
| <a id="tv-gui-012"></a>TV-GUI-012 | Track propagation, plan and scope ellipses, the slant Jacobian and contour vertices | Exact propagation, relative $`10^{-9}`$ for full references, printed values $`b(n)`$, central differences $`10^{-10}`$ | [test_predict.cpp](../../tests/unit/gui_display/test_predict.cpp) `[TV-GUI-012]`, [test_scene.cpp](../../tests/unit/gui_geo/test_scene.cpp) `[TV-GUI-012]` |
| <a id="tv-gui-013"></a>TV-GUI-013 | Truth extrapolation from a sample, missing velocity and the displacement bound at two ages | Exact formula and availability, $`10^{-9}`$ m for the east coordinate, $`b(5)`$ m/s² for acceleration, $`10^{-6}`$ m and $`5\times10^{-8}`$ px for bounds | [test_predict.cpp](../../tests/unit/gui_display/test_predict.cpp) `[TV-GUI-013]` |

## 13.9 Required tests: definitions in CH14

The [test record](../../results/VALIDATION/unit_tests.txt) shows identical GUI and batch results for the three scenarios in [TST-GUI-001](#tst-gui-001).

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-gui-001"></a>TST-GUI-001 | Run specification and batch comparison for `SCN-BLAIR-T1` and `SCN-ARC-SINGLE`. The separate `[.golden]` case runs `SCN-OVERLOAD-DEMO` at scripted ×1 and maximum speed. | Expected launch inputs, identical run ID, result hash, five stream digests, manifest log paths and bytes of every listed log | [test_launcher.cpp](../../tests/unit/gui_engine/test_launcher.cpp) `[REQ-GUI-001]`, [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[REQ-ARC-011]` |
| <a id="tst-gui-002"></a>TST-GUI-002 | Four scenarios created from templates, edited and saved resolve as the editor validated them. A separate comparison checks both resolved files against the batch run. | Exact resolved text and cell hash in the editor, byte equality for both files | [test_save_roundtrip.cpp](../../tests/unit/gui_editor/test_save_roundtrip.cpp) `[REQ-GUI-003]`, [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[REQ-ARC-011]` |
| <a id="tst-gui-003"></a>TST-GUI-003 | Random draw counts with the GUI observer and in the corresponding batch run | Exact recorded counts and digests | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[REQ-ARC-011]` |
| <a id="tst-gui-004"></a>TST-GUI-004 | Completion with the reader held until `DONE` and skipped periodic publications while a snapshot is unread | One snapshot consumed in the first case. Zero waits in the observer case. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[REQ-ARC-020]`, [test_observer.cpp](../../tests/unit/gui/test_observer.cpp) `[REQ-GUI-013]` |
| <a id="tst-gui-005"></a>TST-GUI-005 | [Transitions](#tv-gui-005), edit lock, validation messages and highlighted field count, input changes before start and preview load | Exact states, message keys, counts and decisions. Equal load maximum, mean and peak time. | [test_shell_core.cpp](../../tests/unit/gui/test_shell_core.cpp) `[shell_core]`, [test_validate.cpp](../../tests/unit/gui_editor/test_validate.cpp) `[TV-SCN-012]`, `[REQ-GUI-035]`, [test_highlight.cpp](../../tests/unit/gui_editor_panels/test_highlight.cpp) `[REQ-GUI-037]`, [test_world_preview.cpp](../../tests/unit/gui_editor/test_world_preview.cpp) `[REQ-GUI-048]` |
| <a id="tst-gui-006"></a>TST-GUI-006 | Stop before an instant or at a step, `ABORT_USER` in `DONE` and the manifest, and separate existing-folder and overwrite cases | Exact stop fields, outcomes and dialog states | [test_observer.cpp](../../tests/unit/gui/test_observer.cpp) `[REQ-GUI-009]`, [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[REQ-GUI-009]`, [test_launcher.cpp](../../tests/unit/gui_engine/test_launcher.cpp) `[13.3b.10]`, [test_shell_core.cpp](../../tests/unit/gui/test_shell_core.cpp) `[REQ-GUI-038]` |
| <a id="tst-gui-007"></a>TST-GUI-007 | Rerun through the GUI and engine, plus display cases with supplied matching and differing hashes | Equal result hash on rerun, exact verdict and hash strings in the display cases | [test_shell_engine.cpp](../../tests/unit/gui_engine/test_shell_engine.cpp) `[TV-GUI-005]`, [test_run_control_model.cpp](../../tests/unit/gui_runctl/test_run_control_model.cpp) `[REQ-GUI-040]` |
| <a id="tst-gui-008"></a>TST-GUI-008 | [Pacing vector](#tv-gui-004) and engine instants under injected clocks, including re-anchoring and the accumulated adjustment | No early starts, exact anchors and adjustment in µs | [test_tv_gui_004.cpp](../../tests/unit/gui_engine/test_tv_gui_004.cpp) `[TST-GUI-008]`, [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[TST-GUI-008]`, [test_observer.cpp](../../tests/unit/gui/test_observer.cpp) `[TST-GUI-008]` |
| <a id="tst-gui-009"></a>TST-GUI-009 | Periodic and step publications, [buffer orders](#tv-gui-006) and two-thread transfer | Exact timing and states. No shared ownership, torn reads or decreases. Last publication observed. | [test_observer.cpp](../../tests/unit/gui/test_observer.cpp) `[REQ-GUI-013]`, [triple_buffer_tests.cpp](../../tests/pilot_gui/triple_buffer_tests.cpp) `[stress]` |
| <a id="tst-gui-010"></a>TST-GUI-010 | Cell, event and detail point copies. Separate fixtures compare live metrics with evaluator records and detect a changed value and a missing row in `summary.csv`. | Exact text, metric values under [REQ-GUI-015](#req-gui-015) and comparison outcomes | [test_cell_text.cpp](../../tests/unit/gui_display/test_cell_text.cpp) `[gui_display]`, [test_event_table.cpp](../../tests/unit/gui_tables/test_event_table.cpp) `[events]`, [test_text.cpp](../../tests/unit/gui_detail/test_text.cpp) `[gui_detail]`, [test_rt_feed.cpp](../../tests/unit/gui_resources/test_rt_feed.cpp) `[REQ-GUI-015]`, [test_summary.cpp](../../tests/unit/gui_resources/test_summary.cpp) `[REQ-GUI-015]` |
| <a id="tst-gui-011"></a>TST-GUI-011 | Track glyphs, timeline styles, [palette](#tv-gui-009) and table refresh clock | Exact style choices, [contrast tolerances](#tv-gui-009) and exact refresh decisions in µs | [test_symbols.cpp](../../tests/unit/gui_display/test_symbols.cpp) `[gui_display]`, [test_colors.cpp](../../tests/unit/gui_display/test_colors.cpp) `[TV-GUI-009]`, [test_table_common.cpp](../../tests/unit/gui_tables/test_table_common.cpp) `[gui_tables]` |
| <a id="tst-gui-013"></a>TST-GUI-013 | Live and replay fields for one fixed dwell length and for three dwell lengths by range at `logging.level` = `L3`. Each synthetic run checks 50 sampled times, all collected `INSTANT` snapshots and the end. Separate cases check when updated track estimates, jobs, wedges and truth can agree. | Zero differences in compared fields. Binary64 bits agree, allowing either zero sign and NaNs on both sides. | [test_replay_equals_live.cpp](../../tests/unit/gui_replay/test_replay_equals_live.cpp) `[REQ-GUI-019]`, [test_view_rules.cpp](../../tests/unit/gui_replay/test_view_rules.cpp) `[REQ-GUI-019]` |
| <a id="tst-gui-014"></a>TST-GUI-014 | Eight comparison cases cover opening and refusal, target matching, exact agreement, policy and other differences, keys present on one side only and different builds. | Exact decisions, classifications, target counts and tested messages | [test_tst_gui_014.cpp](../../tests/unit/gui_compare/test_tst_gui_014.cpp) `[TST-GUI-014]` |
| <a id="tst-gui-015"></a>TST-GUI-015 | Embedded English keys, labels, substitutions, fallback and session file round trip | Strict key order and exact text and session values | [test_strings_session.cpp](../../tests/unit/gui/test_strings_session.cpp) `[strings]`, `[session_file]` |
| <a id="tst-gui-016"></a>TST-GUI-016 | **Radar observations** filters events, blanks fields and hides specific counts, warnings and metrics. The window test checks a local truth marker in **Analyst view**. | Exact visibility and field contents, at least one marker with truth shown | [test_event_table.cpp](../../tests/unit/gui_tables/test_event_table.cpp) `[events]`, [test_strings_session.cpp](../../tests/unit/gui/test_strings_session.cpp) `[REQ-GUI-022]`, [self_test.cpp](../../src/gui/app/self_test.cpp) `pharos_gui_selftest` |
| <a id="tst-gui-017"></a>TST-GUI-017 | [Folder vector](#tv-gui-003), run index padding and rejection of invalid components | Exact paths and refusals, probabilities as in [TV-GUI-003](#tv-gui-003) | [test_run_folder.cpp](../../tests/unit/gui_runctl/test_run_folder.cpp) `[TV-GUI-003]`, `[gui_runctl]` |
| <a id="tst-gui-018"></a>TST-GUI-018 | 50 cases that each change one setting, save and reopen, plus saves of unchanged scenarios | Exact cell hash, full configuration hash and resolved text. Equal scenario leaf paths in the edit cases. | [test_save_roundtrip.cpp](../../tests/unit/gui_editor/test_save_roundtrip.cpp) `[TST-GUI-018]` |
| <a id="tst-gui-020"></a>TST-GUI-020 | [Coordinate transforms](#tv-gui-008), [prediction](#tv-gui-012) and [truth error](#tv-gui-013) | Per linked vector | [test_coords.cpp](../../tests/unit/gui_display/test_coords.cpp) `[TV-GUI-008]`, [test_predict.cpp](../../tests/unit/gui_display/test_predict.cpp) `[TV-GUI-012]`, `[TV-GUI-013]` |
| <a id="tst-gui-021"></a>TST-GUI-021 | Slow reader on a simulated producer, ring accounting and history eviction | Received plus missing equals head. Exact total missing, oldest retained sequence and time. | [test_session_run.cpp](../../tests/unit/gui/test_session_run.cpp) `[REQ-GUI-027]`, [test_record_store.cpp](../../tests/unit/gui/test_record_store.cpp) `[store]` |
| <a id="tst-gui-023"></a>TST-GUI-023 | Schema widget assignment, visibility, entry of eligible defaults, layer choices, shared slots and saved composition with a test plug-in | Exact widget kinds, sets of fields and registered choices, lock states and reopened composition | [test_form.cpp](../../tests/unit/gui_editor/test_form.cpp) `[REQ-GUI-029]`, [test_widgets.cpp](../../tests/unit/gui_editor_panels/test_widgets.cpp) `[REQ-GUI-029]`, [test_policy_view.cpp](../../tests/unit/gui_editor_panels/test_policy_view.cpp) `[policy]`, [test_shell_engine.cpp](../../tests/unit/gui_engine/test_shell_engine.cpp) `[policy]` |

<a id="tst-gui-012"></a>
<a id="tst-gui-022"></a>
TST-GUI-012 ([performance measurement](#1351-performance-targets-and-measurement)) and TST-GUI-022 (a complete [keyboard](#1336-keyboard-controls) demonstration) have no test in the public suite.
