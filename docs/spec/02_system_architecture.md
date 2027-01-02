<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 02 System architecture

Describes PHAROS v1.1.0.

PHAROS simulates targets and a radar sensor. The radar's control software estimates where the targets are and schedules observations on one shared antenna. A separate evaluator compares those estimates with the simulated target states, or *truth*.

- **A policy cannot read true target positions through its interface.** The radar's control software gives it track estimates and job information. The sensor sends the true sources of detections to the evaluator on a [separate path](#23-truth-firewall).
- **Watching a run leaves its result unchanged.** The graphical user interface (GUI) receives [snapshots](#263-snapshot-triple-buffer) while the simulation clock advances by events. For the same inputs and [execution conditions](03_execution_semantics.md#eq-03-001), runs that finish with status `OK` give the same result whether or not the GUI watches them.
- **Each saved result identifies the program and models that produced it.** The [run manifest](12_logs_manifest.md#1271-fields) records the executable's hash, the hash of the embedded registry and the model IDs and variants used.

| What you want to know | Section |
|---|---|
| Where does the simulated sensor end and its control software begin? | [Components and responsibilities](#21-components-and-responsibilities) |
| Which libraries can I use in a plug-in? | [Build targets](#213-library-targets-and-dependencies) and [registration](#27a-registration-and-versioning-inf-pluginapi-v1-build-rules) |
| How does a request become an observation and a record? | [Information flow](#22-information-flow) and [units and frames](#22a-units-and-frames-at-interfaces) |
| Can a policy learn which target produced a detection? | [Truth firewall](#23-truth-firewall) and [oracle exception](#233-oracle-exception) |
| How do I assemble and execute a run? | [Module interfaces](#24-module-interfaces) and [basic types](#24a-basic-types-and-identifiers) |
| Which command starts a run, and what does a failure return? | [Command line](#25-execution-modes-and-command-line) and [error handling](#24b-error-handling) |
| Why does watching a run leave the result unchanged? | [Threading](#26-threading) and [GUI](13_gui.md) |
| Who creates and calls the policy? | [Plug-in host](#27-plug-in-host) |
| How can I trace a model in the manifest to its code? | [Registry and configuration](#28-model-registry-and-configuration-resolution) |
| What does the build include, and where is MATLAB used? | [Build and distribution](#210-build-dependencies-repository-layout-and-distribution) and [module choices](#29-matlab-integration-and-module-choices) |
| Which performance measurements and checks are available? | [Performance instrumentation](#211-performance-budgets-and-instrumentation) and [test index](#212-test-vectors-and-test-index) |

## 2.0 Overview

### 2.0.1 What this chapter defines

A *run* executes one scenario with one scheduling policy, master seed and run index. The command line and GUI call the same [`run_one`](../../src/app/run.hpp). *Run assembly* builds and connects the objects of that run before the first event.

A *track* is the radar's estimate of a target's state. To observe a track, the radar schedules one *job* for one *look*. A look contains one or more *dwells*, each a transmit-and-receive interval. The radar schedules the job as a whole. Once started, it occupies the antenna without interruption.

A scheduling *policy* consists of one or more plug-ins. Their *host* is the part of the control software that maintains tracks, jobs and the antenna timeline. It consists of the [track manager, the resource manager and the plug-in host](#243-radar-control-interfaces). The plug-in host calls plug-in functions, or *hooks*, at specified events. The *registry* identifies the models, algorithms and shared services available to the program.

### 2.0.2 Model items

The [architecture registry](../../registry/arc.toml) lists two infrastructure items.

| Item | Scope |
|---|---|
| [INF-REGISTRY-v1](#inf-registry-v1) | Registry format, embedding, hashing and the binding of models to code |
| [INF-PERF-v1](#inf-perf-v1) | Performance instrumentation is registered as `DEFERRED` and has no implementation. |

### 2.0.3 Symbols

Times on the [simulation clock](00_document_guide.md#09-time-and-coordinate-conventions) are integer microseconds (µs) from run start. Job notation follows [CH08](08_resource_management.md#802-main-symbols).

| Symbol | Meaning | Unit |
|---|---|---|
| $`\mathcal C,M,r`$ | Resolved configuration, master seed and run index | — |
| $`t,T_{end}`$ | Current simulation time and run end | µs |
| $`J,k`$ | Job and number of dwells in its look | — |
| $`r_J,s_J`$ | Effective release and start of the job | µs |
| $`t_{sw},t_s,t_{d,J}`$ | Beam switching time, first dwell start and duration of each dwell in the job | µs |
| $`H_{reg},h_{cfg}`$ | [Registry hash](#eq-02-001) and [full configuration hash](#eq-02-002) | — |

### 2.0.4 Requirement and test numbering

`REQ-ARC` marks a requirement, `TV-ARC` a test vector and `TST-ARC` a test in the [test index](#212-test-vectors-and-test-index).

## 2.1 Components and responsibilities

### 2.1.1 Component map

The application connects two paths. Commands and measurements close the loop between the radar and the simulated world. A second path carries truth and the radar's decisions to evaluation and recording.

```text
                     Application assembles the run
                      Kernel orders the events

    +-----------------+                +------------------------+
    | Simulated world |<--- commands --| Radar control software |
    |                 |                |                        |
    | Targets, sensor |---- reports -->| Tracks, jobs,          |
    |                 |                | scheduling policy      |
    +-----------------+                +------------------------+
        |         |                          |             |
        |         +----> Evaluation <--------+             |
        |                    |                             |
        +---------------> Recording <----------------------+
                             |
                      Completed rows            Run state
                             |                      |
                             v                      |
                          Run observer <------------+
                             | Snapshots
                             v
                            GUI
```

The folders below locate the main implementations. The [build](#213-library-targets-and-dependencies) divides them into smaller libraries.

| Component | What it does | What it may know | Source folder |
|---|---|---|---|
| Simulated world | Generates and validates the scenario, moves targets, issues initial reports and simulates radar returns | Target states and echoes, sensor settings and commands | [`src/world`](../../src/world) |
| Radar control software | Estimates tracks, schedules looks and points the beam | Reports, estimates, radar settings and jobs. The policy sees a [subset](#23-truth-firewall). | [`src/control`](../../src/control), [`src/plugins`](../../src/plugins) |
| Evaluation | Scores tracking and scheduling | Truth, measurement origins, track predictions and decisions | [`src/eval`](../../src/eval) |
| Recording | Hashes records and writes run files | Records from both paths, including truth | [`src/log`](../../src/log), [record formats](../../src/core/records) |
| Kernel | Advances simulation time and orders events | Queue keys and payloads, including numeric entity IDs | [`src/core`](../../src/core) |
| Application | Directs configuration and scenario resolution, assembles the run and routes messages | Both paths, including the correspondence between tracks and targets | [`src/app`](../../src/app) |
| GUI | Controls pacing and displays the run | Snapshots from the run observer, including truth for display | [`src/gui`](../../src/gui), [run observer](../../src/app/gui_observer.cpp) |
| Platform layer | Provides operating system services | Paths, bytes to write and system information | [`src/app/platform`](../../src/app/platform) |

### 2.1.2 Radar control-software boundary

A radar controller knows its radar settings, commands the beam and receives measurements. In the benchmark of [Blair and Watson (1996)](C_references.md#blair1996tr), p. 5-1 and fig. 5.1 (p. 5-2), the controller requests observations and the radar returns range, signal-to-noise ratio and monopulse ratios (for estimating angles) at each threshold crossing [P]. In PHAROS the sensor models transmission, reception and detection. For a sensor observation, control sends a [`DwellCommand`](../../src/core/messages.hpp) for each dwell and gets one `LookReturn` for the look.

**Where a track starts.** A target's first position report, or [cue](05_target_models.md#mdl-tgt-cue-v1), stands in for a search detection. The cue carries the track class declared in the scenario because PHAROS models no classifier. The [manifest](12_logs_manifest.md#1271-fields) records this as `SCENARIO_PROVIDED_NO_CLASSIFIER`.

Cues are independent of the schedule [A] so every policy has the same opportunities to start tracks (ADR-0033). Delaying scheduled search can therefore free beam time for tracking without delaying a cue. When comparing two campaign settings (cells), PHAROS [marks every metric incomparable](11_evaluation_metrics.md#evl-comparable) if measured search service in either cell falls below 99% of its nominal share.

**Who supplies each look?** Confirmation is the track manager's decision that the initial observations suffice for tracking. Admission puts a confirmed track into service.

| Work | Who creates it | What can change |
|---|---|---|
| [Search](08_resource_management.md#mdl-rrm-search-v1) | The host creates `SEARCH` jobs for scheduled search. Reserved search occupies fixed intervals without jobs. | Scheduled jobs compete at dispatch. Neither form produces sensor measurements. |
| [Initiation and confirmation](08_resource_management.md#mdl-rrm-hostjob-v1) | The host requests `INIT` and `CONFIRM` looks as the track manager processes the cue and subsequent observations. | Dispatch can affect when the radar looks and hence which measurements the tracker gets. |
| Tracking after admission | The policy requests a `TRACK` job, with [explicit timing or a period](08_resource_management.md#851-release-rules). | The policy chooses timing and dwell count within its [permissions](08_resource_management.md#863-prohibited-actions-and-policy_may_change). Even a periodic request creates just one job. Only one can wait per track. |

The policy assigns these decisions to [three layers](08_resource_management.md#861-layers). Layer L1 requests tracking looks and decides whether and when to try again after a [missed detection](08_resource_management.md#mdl-rrm-relook-v1). Layer L2 chooses among eligible jobs. Layer L3 can admit, defer or reject a confirmed track and can end service. The host supplies defaults for unassigned dispatch and admission roles. A plug-in can implement separate layer interfaces or subscribe to events through one `IPolicy` object for all its roles (API 1.1).

For every policy in a comparison, PHAROS fixes the waveform, the dwell length by range, search, the looks that start a track, the sensor, the tracker and the [minimum interval between starts on one track](08_resource_management.md#eq-08-002).

### 2.1.3 Library targets and dependencies

**The build keeps the radar's control software apart from the truth.** Neither control nor a policy plug-in links the simulated world, the evaluator or the [record bus](#225-recording-path). The evaluator can still ask the tracker for predictions through [`IPredictService`](../../src/core/services.hpp) because the application connects them at run assembly.

Source comments name libraries such as `sim_core` in [`oracle_access.hpp`](../../src/core/oracle_access.hpp). The table shows what each one contains, which [build units](#2102-cmake-configuration) hold its sources and which other libraries it may link directly. Every library may also use the public headers in [`include/pharos`](../../include/pharos) (`sim_api`). The [unit files](../../cmake/units) give the links of individual targets.

| Library | Contents | Units | May also link |
|---|---|---|---|
| `sim_base` | Time, random streams, numerical routines, coordinates and SHA-256 | `base`, `num`, `geo` | — |
| `sim_serial` | CSV, JSON and TOML, conditions and identifiers of the registry | `serial`, registry language support in `registry` | `sim_base` |
| `sim_core` | Event kernel, messages, records, registry and configuration | `kernel`, `services`, `records`, `registry`, `config` | `sim_serial`, `sim_base` |
| `sim_platform` | Operating system services | `platform` | System libraries |
| `sim_world` | Targets, sensor and scenario | `targets`, `radar`, `scenario` | `sim_core`, `sim_serial`, `sim_base` |
| `sim_control` | Tracker, resource manager and plug-in host | `tracker`, `rrm` | `sim_core`, `sim_base` |
| `sim_plugin_<name>` | One policy plug-in | Declared in `rrm`, `policies_l1`, `policies_l2` or by an [extension](#27a1-static-registration) | `sim_base` |
| `sim_eval` | Evaluator and statistics | `eval_core`, `eval_stats` | `sim_world`, `sim_core`, `sim_base` |
| `sim_log` | Record bus, manifest and model card | `logs`, `manifest` | `sim_core`, `sim_serial`, `sim_base`, `sim_platform` |
| `sim_gui` | Panels, editor and replay | `gui_` units except `gui_engine` | `sim_log`, `sim_eval`, `sim_core`, `sim_serial`, `sim_base`, `sim_platform`, the occupancy bins of `sim_app` plus system and rendering libraries |
| `sim_app` | Run assembly, campaigns, command line, test vectors and the connection of the GUI to a run | `runctx`, `campaign`, `tv_pipeline`, `gui_engine`, `cli` | All libraries above plus `pu_regtool`, the library of the [registry build tool](../../tools/regtool/) |

Each [plug-in object](../../cmake/SimPlugins.cmake) links the three `sim_base` units without inheriting their include paths. The [header rules](#231-code-boundaries) specify which files a plug-in can include.

### 2.1.4 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-001"></a>REQ-ARC-001 | The default [package](../../tools/build/bundle.ps1) shall provide the GUI and the command line in one executable. | Only `pharos.exe` in `bin`. With no arguments the program starts the GUI. `--version` exits with code 0. `-GuiSelfTest` adds `pharos_gui_engine.exe`. | [bundle_check.ps1](../../tools/build/bundle_check.ps1) exercises commands and, with `-OpenWindow`, window startup. [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` checks the version exit code and fields. |
| <a id="req-arc-002"></a>REQ-ARC-002 | Each library shall link only the libraries that [2.1.3](#213-library-targets-and-dependencies) allows. | Zero direct links outside the table. | Not tested in the public suite. |
| <a id="req-arc-003"></a>REQ-ARC-003 | Direct use of Win32 APIs in the application and engine shall stay in the [platform layer](../../src/app/platform) and [GUI](../../src/gui). | Zero direct includes of `windows.h` elsewhere in `src`. | Not tested in the public suite. |

## 2.2 Information flow

### 2.2.1 Closed-loop data flow

Each scheduling decision can affect the next one. The time of a look affects what the radar measures. The tracker uses those measurements to update its estimate, which the policy can use for its next request. Outside this [feedback loop](../model_guide.md#the-loop-in-one-page), the evaluator compares the estimate with the true target state at the same time.

### 2.2.2 Data flow for one look

The [run context](../../src/app/run_context.cpp) connects the modules of one run. When a job starts, the run context receives the job's execution data and, except for a search look, up to five dwell commands from the resource manager. A look with commands is a *computed look*. The run context's [world recorder](../../src/app/world_records.cpp) turns commands, measurements and truth into records for the *record bus* (`LogSink`), which writes the [run files](#224-components-and-output-files). [CH03 3.4](03_execution_semantics.md#34-one-closed-loop-cycle) defines the event order within a look.

<a id="alg-2-1"></a>
**Algorithm 2.1 LOOK_DATAFLOW**

1. **Request.** Layer L1 passes a `LookRequest` to the host. If the host [accepts it](08_resource_management.md#86a1-actions), the resource manager creates job $`J`$ and the policy gets its ID. The host creates scheduled search, initiation and confirmation jobs itself.
2. **Set the cost.** The resource manager sets the [dwell length](08_resource_management.md#811-task-kinds-and-jobs) $`t_{d,J}`$ when it creates the job. When length depends on range, a failed prediction or a nonfinite range gives the longest dwell. Only a revision that changes the effective release $`r_J`$ repeats the selection.
3. **Dispatch.** The layer L2 plug-in chooses an [eligible job](08_resource_management.md#alg-8-4) by priority key or direct selection. The host chooses if no plug-in owns layer L2. The resource manager fills `LookExec` for every look. For a look on a track, it gives each dwell a `DwellCommand` with the [same aim](08_resource_management.md#83a1-pointing-prediction) and reports the aim and the prediction for $`t_s`$ to the evaluator through `before_pointing`.
4. **Start.** A `SEARCH` job has no commands or sensor calls and continues at step 6. For a computed look, the run context calls [`begin_look`](06_radar_sensor_model.md#6132-interface) with $`t_s`$, $`k`$, $`t_{d,J}`$ and the [target ID kept outside control](#232-runtime-routing).
5. **Observe.** At each dwell start the world recorder and then the sensor receive the command. The sensor samples the world at that time.
6. **Finish the job.** At `LOOK_END` the antenna becomes free. The evaluator and then the track manager receive the job's final data (`JobRecordView`). A `SEARCH` job goes on to step 9.
7. **Separate the outputs.** The sensor returns the measurements (`LookReturn`) and their true sources (`TruthSidecar`). The world recorder gets both. The evaluator gets the sidecar before any track changes.
8. **Update the tracks.** The track manager receives `LookExec`, `LookReturn` and the end time, [assigns measurements to tracks](07_tracker_track_management.md#713-event-processing-order) and reports changes to the evaluator. Once the world recorder has completed its rows, the run context clears both sensor outputs and [keeps their buffer capacity](#req-arc-005) for the next look.
9. **Notify the policy.** If the host queued a [completion hook](08_resource_management.md#86a2-hooks-and-timing), it delivers the job and any tracking outcome later in the same microsecond. The job's [row in `looks.csv`](12_logs_manifest.md#1251-row-rules) stays open for that call so it can include a request made there.

**Which duration travels with a look?** `DwellCommand`, `LookExec`, the evaluator's `DwellAim` and the final `JobRecordView` carry the length of one dwell as `dwell_us`. `JobView.exec_us` is the cost of the whole look. A successful [preview](08_resource_management.md#look-preview) gives both before a request.

**A delay shifts the look without changing its cost.** Take a job with two 1,500 µs dwells. With a 100 µs switch and dispatch at 20,000 µs, its cost is 3,100 µs. The commands start at 20,100 and 21,600 µs, and the job ends at 23,100 µs [D] by the [look interval](08_resource_management.md#eq-08-003). All three times move by the dispatch delay.

### 2.2.3 Boundary messages

The table identifies the messages on each path in the [component map](#211-component-map).

| Message | From | To | Content |
|---|---|---|---|
| [`TruthState`, `TruthStateEnu`](../../src/world/target/target_api.hpp) | Target simulation | World, evaluation and application | Target ID, class, lifetime status, position, velocity, acceleration and mean radar cross section at one time |
| [`CueEvent`](#232-runtime-routing) | Target simulation through the run context | World recorder, evaluator | `Cue` with the target ID |
| [`Cue`](../../src/core/messages.hpp) | Run context | Track manager | Cue ID, time, range, bearing, elevation, waveform and class |
| [`LookRequest`, `PendingUpdate`](../../include/pharos/plugin_api.hpp) | Layer L1 | Host | Track, timing (explicit or periodic) and dwell count of a new job, or changes to the timing or dwell count of a waiting one |
| `RadarView`, `TimelineView`, `JobView` | Host | Policy | [Radar settings](08_resource_management.md#864-types-and-c-declarations), [antenna state and job history](08_resource_management.md#8154-timelineview), [job fields](08_resource_management.md#821-fields) |
| [`StartedLook`](../../src/control/control_api.hpp) | Resource manager | Run context | `LookExec` and the commands |
| `DwellCommand` | Resource manager through the run context | World recorder, sensor | Timing, waveform, aim, range gate and threshold of one dwell |
| `LookExec` | Resource manager through the run context | World recorder, track manager | Job, track, times, dwell count and length, aim and detection settings |
| [`LookReturn`, `DwellReturn`, `Detection`](06_radar_sensor_model.md#6131-boundary-types) | Sensor | World recorder, track manager | Measurements of the look |
| [`TruthSidecar`](../../src/world/radar/truth_sidecar.hpp) | Sensor | World recorder, evaluator | Contribution of each target to each dwell and origin of each detection |
| [`TrackView`, `LookOutcome`](../../include/pharos/track_view.hpp) | Track manager through the host | Policy | Track estimate and history, result of a tracking look |
| [`IEvalTap` notifications](../../src/core/services.hpp) | Control through the run context | Evaluator | Changes of tracks and jobs, aims, policy actions and antenna use |

The host lends its [contexts and views](08_resource_management.md#864-types-and-c-declarations) to a plug-in for one call.

### 2.2.4 Components and output files

The table names the writer of each [file of a run](12_logs_manifest.md#1212-files-in-a-run-folder) and the source of its contents. The [effective recording level](12_logs_manifest.md#121a2-effective-level) decides which rows reach disk.

| Writer | Files | Where the contents come from |
|---|---|---|
| Application | `config.resolved.toml`, `scenario.resolved.toml` | Configuration and scenario resolution |
| Record bus | `events.csv`, `truth.csv` | Component events, warnings and final diagnostics. The world recorder supplies target samples at evaluation ticks. |
| Record bus | `dwells.csv`, `detections.csv` | World recorder for commands, returns and truth, track manager for detection assignments |
| Record bus | `looks.csv`, `updates.csv`, `tracks.csv` | Resource manager for job fields, track manager for outcomes, corrections and track history, evaluator for scoring and truth fields |
| Record bus | `eval_events.csv`, `targets.csv`, `quant.csv`, `grid_err.csv`, `gospa.csv` | Evaluator |
| Record bus | `summary.csv` | Evaluator's metrics and the record bus's [summary rows](12_logs_manifest.md#1264-summarycsv) |
| Record bus | `manifest.json`, `model_card.md`, `README.txt`, `DONE` | [Manifest writer](#287-manifest-writer), [model card generator](#288-model-card-generator), folder guide and [completion data](12_logs_manifest.md#1213-completion-and-done) |

### 2.2.5 Recording path

The [record bus](../../src/core/services.hpp) receives records synchronously. The application encodes truth and measurements through [guarded headers](#231-code-boundaries), so the record bus can record target IDs as integers without linking the world library. A binary record enters its [result stream](03_execution_semantics.md#381-streams) on receipt. A CSV row can wait for more columns. For example, the world recorder supplies a detection and its origin before the track manager supplies the assignment.

The record bus joins [parts of a row](#244-evaluation-logging-and-shared-services) by file and `RowKey` until the designated producer closes it.

### 2.2.6 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-004"></a>REQ-ARC-004 | For every computed look, the run context shall send the sensor outputs to the world recorder and the sidecar to the evaluator before the track manager receives the return. | One sidecar notification before each call to `ITrackManager::on_look_end` for a computed look, none for search. | [test_wiring.cpp](../../tests/unit/services/test_wiring.cpp) `[services][wiring]` checks the order for `INIT` and call counts over three computed looks and one search look. |
| <a id="req-arc-005"></a>REQ-ARC-005 | The run shall reuse the return and sidecar buffers between looks. | Clearing empties the lists without reducing capacity. | [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[kernel][messages]` checks two capacities in `LookReturn`. The [sensor](../../tests/unit/radar/test_alloc.cpp) `[radar][alloc]` and [tracker](../../tests/unit/tracker/test_alloc.cpp) `[tracker][alloc]` tests count allocations after warm-up ([TST-ARC-025](#tst-arc-025)). |

## 2.2a Units and frames at interfaces

### 2.2a.1 Field names

A unit suffix distinguishes quantities such as `range_m` and `t_meas_us` in [sensor and cue messages](../../src/core/messages.hpp). The [field checker](../../tests/harness/arch/field_names.cpp) recognizes `Time`, real values (`double`, `Vec` and `Mat`) and other fields such as IDs and counts. A vector with mixed units has no single unit suffix. For example, [`TrackView.x_upd`](07_tracker_track_management.md#7131-trackview) contains position in m followed by velocity in m/s.

The checker recognizes the suffixes below and `_lin` for a dimensionless linear value.

| Suffixes | Units in the same order |
|---|---|
| `_us`, `_s` | µs, s |
| `_m`, `_mps`, `_mps2`, `_m2`, `_m3ps2`, `_kgpm2` | m, m/s, m/s², m², m³/s², kg/m² |
| `_rad`, `_radps`, `_hz` | rad, rad/s, Hz |
| `_db`, `_dbsm`, `_j`, `_w` | dB, dB relative to 1 m², J, W |

<a id="eq-02-008"></a>
**EQ-02-008 Boundary field name** [D]

```math
\begin{aligned}
\mathrm{ok}(n,\tau,u)={}&\mathrm{re}(n)\land u\notin\{\mathrm{deg},\mathrm{km}\}\\
&{}\land
\begin{cases}
s=\texttt{\_us}\land u=\mathrm{us} & \tau=\texttt{Time},\\
s=\mathrm{sfx}(u)\ne\varnothing & \tau\text{ real},\ u\ne\texttt{-},\\
s\in\{\varnothing,\texttt{\_lin}\} & \tau\text{ real},\ u=\texttt{-},\\
s=\varnothing\land u=\texttt{-} & \text{otherwise}.
\end{cases}
\end{aligned}
```

Here $`n`$ is the field name, $`\tau`$ its category and $`u`$ the unit code. The code is the suffix in the table without its leading underscore, or `-` for a dimensionless value or mixed units. The name passes $`\mathrm{re}(n)`$ if it matches `^[a-z][a-z0-9]*(_[a-z0-9]+)*$`. Of the suffixes in the table and `_lin`, $`s`$ is the longest that matches the end of the name and leaves at least one preceding character. The table gives $`\mathrm{sfx}(u)`$ for each unit. Either lookup gives $`\varnothing`$ if there is no match.

For example, a `double` in meters passes as `range_m` and fails as `range` because it lacks the suffix. A `double` named `range_km` with unit `km` fails because the rule excludes kilometers.

### 2.2a.2 Coordinate frames

The [coordinate frame](00_document_guide.md#09-time-and-coordinate-conventions) depends on the message. Cartesian truth names the frame in the field (`p_ecef_m` or `p_enu_m`), while [track estimates](07_tracker_track_management.md#7131-trackview) use site coordinates. Commands and measurements use slant range, bearing and elevation.

### 2.2a.3 Angles and measurement times

A look has distinct job, dwell and measurement times. In the [two-dwell example](#222-data-flow-for-one-look), switching takes 100 µs between the job start and the first dwell start.

| Time | Fields | Example (µs) |
|---|---|---|
| Job start $`s_J`$ | `JobView.start_us`, `LookExec.t0_us`, `LookOutcome.t_start_us`, `LOOK_START.t_us` | 20,000 |
| First dwell start $`t_s=s_J+t_{sw}`$ | `LookExec.ts_us`, `DwellCommand.look_start_us`, `LookOutcome.t_first_dwell_us`, `LOOK_START.i2` | 20,100 |
| Individual dwell start | `DwellKey.start_us` | 20,100 and 21,600 |
| [Measurement time](06_radar_sensor_model.md#eq-06-014) | `Detection.t_meas_us`, the start of the detecting dwell if the [look rule](06_radar_sensor_model.md#mdl-rad-lookcomb-v1) tests each dwell separately (`BLAIR-OR`), or the mean of all dwell starts, rounded down, if it sums their power (`NCI`) | 20,100 or 21,600 for `BLAIR-OR`, 20,850 for `NCI` |

### 2.2a.4 Conversions

PHAROS converts the site's angles from degrees to radians when it builds the [site geometry](04_coordinates_earth.md#eq-04-012). The simulation clock counts integer microseconds, while physical durations such as `WaveformInfo.tau_e_s` are in seconds.

### 2.2a.5 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-006"></a>REQ-ARC-006 | Fields of the sensor commands, returns and cues shall follow [EQ-02-008](#eq-02-008). | Zero violations in the message inventory and 21 exact decisions for [TV-ARC-005](../../tests/vectors/TV-ARC-005.toml). | [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[kernel][messages]` and `[kernel][messages][TV-ARC-005]`, [test_tv_harness.cpp](../../tests/unit/tv/test_tv_harness.cpp) `[TV][harness]` for additional cases |
| <a id="req-arc-007"></a>REQ-ARC-007 | Simulation timestamps in these messages shall use [`Time`](../../include/pharos/types.hpp). | Signed 64-bit integer µs, zero floating-point timestamps. | [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[kernel][messages]` checks the declared types and listed units. |

## 2.3 Truth firewall

The *truth firewall* keeps true positions, target IDs and the sources of detections out of the radar control interface. This lets researchers compare how policies respond to uncertain observations. Three safeguards enforce the boundary.

1. **Message types.** The [control messages](#231-code-boundaries) identify cues, tracks, jobs and detections without naming a target.
2. **Compilation.** [Header guards](#231-code-boundaries) stop the build if a tracker, resource manager or plug-in includes a world or evaluation header.
3. **Routing.** The [run context](#232-runtime-routing) keeps the link from a cue to its target and routes truth separately from measurements.

A policy can read the scenario's class for a visible track. Its only direct truth query returns [acceleration](#233-oracle-exception) and is off by default. The table shows who receives each kind of information. The [public checks](#234-checks) cover the build and the message routes.

| Information | Simulated world | Control software and policy | Evaluation | Recording | GUI |
|---|---|---|---|---|---|
| True position and motion | Generates and samples them | Estimates only, subject to the oracle exception | Queries target state | Records samples | Displays sampled truth |
| Target identity and binding to a track | Identifies targets. The sensor receives the intended ID. | Uses cue, track, detection and job IDs | Binds tracks to targets | Can join both IDs | Can display the binding |
| Initial report and class | Generates cue with declared class | The track manager gets the cue. Policy can read class metadata in a visible track. | Receives cue and origin | Records the cue with target ID | Receives the cue event and class metadata. The [viewpoint](13_gui.md#1332-showing-truth) controls whether the target ID is visible. |
| Measurements and their sources | Computes detections and their true origins | Tracker gets measurements. Policy gets assigned observations and outcomes. | Receives source labels and assignments | Joins both in detection rows | Receives detection rows |
| Track estimates and jobs | Sensor gets commands | Host maintains both. Policy sees permitted views. | Reads predictions and receives notifications | Records updates and job rows | Can display tracks and the timeline |
| Scores and failure decisions | No feedback | No feedback | Computes them | Writes them | Can display evaluation events and results |

### 2.3.1 Code boundaries

The build separates **types that describe the world** from **messages that describe an observation**. [`TargetId`](../../src/world/ids.hpp), [`TruthState` and `CueEvent`](../../src/world/target/target_api.hpp) belong to the world. [`messages.hpp`](../../src/core/messages.hpp) carries `Cue`, commands and returns without target identities. Control can use those types and the [service interfaces](../../src/core/services.hpp). A plug-in uses the [public API](../../include/pharos/plugin_api.hpp).

**Compilation.** The [tracker](../../cmake/units/tracker.cmake) and [resource manager](../../cmake/units/rrm.cmake), including the plug-in host, compile with `SIM_CONTROL_TU`. [Plug-in objects](../../cmake/SimPlugins.cmake) compile with `SIM_PLUGIN_TU`. Either definition triggers a compile error in world and evaluation headers and in the [truth](../../src/core/records/truth_records.hpp), [measurement](../../src/core/records/meas_records.hpp) and [evaluation](../../src/core/records/eval_records.hpp) record headers. Control can encode timeline and track records.

**What a plug-in can include.** In addition to public headers and headers under `src/plugins`, the build exposes `core/time.hpp`, `core/constants.hpp`, `core/hash/sha256.hpp` and the headers under `core/rng`, `core/linalg`, `core/num` and `core/geo`. It omits every other header under `src` (a *host header*), such as `core/services.hpp`. Both `core/messages.hpp` and the [oracle interface](../../src/core/oracle_access.hpp) reject `SIM_PLUGIN_TU` even when included by a relative path. Only the plug-in host and application use the oracle interface in production.

The [checks](#234-checks) enforce include rules for code that follows the [plug-in contract](03_execution_semantics.md#373-plugin-determinism-contract-and-violation-detection). A plug-in runs in the same process as the rest of PHAROS, so these checks provide no memory isolation.

### 2.3.2 Runtime routing

The run context separates the identity of a target from the report that reaches the radar.

**From cue to echo.** At delivery the run context retrieves `CueEvent` from the target simulation, numbers the cue from zero in delivery order and remembers its target. Simultaneous cues follow target ID order. The world recorder and evaluator receive the event with the target ID. The track manager receives only `Cue` and the time.

On `TRACK_INIT`, the run context uses the cue ID to record which target opened that track. At the start of each [computed look](#alg-2-1) it passes this target ID separately to `begin_look`. [`SUPERPOSE-ALL`](06_radar_sensor_model.md#mdl-rad-multitgt-v1), the default, ignores the ID and considers every target. With `OWN-ECHO` the sensor tests only the indicated target. In that mode the tracker restricts association to the scheduled track without receiving the target ID.

**The application keeps the identity from the original cue.** Suppose target 17 produces the first cue and track 1 starts from it. The application records cue 0 → target 17 and then track 1 → target 17. Even if a look under `SUPERPOSE-ALL` picks up a neighbor's echo, the next look for track 1 still supplies 17 to the sensor. The policy still refers to track 1.

**What the policy can observe.** A track ID names an estimate, not a target. The policy can read [visible tracks](08_resource_management.md#track-visibility), jobs and radar settings. No query returns the number of targets or the run end, although a job that cannot finish by then never becomes [eligible](08_resource_management.md#eq-08-004).

For plug-in validation, configuration resolution at [stage S2](10_scenarios.md#1015-resolution-stages) builds a [filtered view](08_resource_management.md#87-truth-barrier-and-the-oracle-exception) without target definitions, master seed, run index or evaluation settings. During a run, `IPluginRngFactory` supplies [separate streams](#274-plug-in-randomness) without exposing the seed or the sensor's streams.

**One-way notifications.** Control reports [beam pointing](#alg-2-1), track changes and job outcomes through `IEvalTap`. These calls return no values. The evaluator can request a prediction through `IPredictService` without modifying the track. It learns of a confirmation as soon as the track manager decides it ([CH03 3.2.2](03_execution_semantics.md#322-queued-events)).

**Track removal.** Except at `SCENARIO_END`, the evaluator checks the track before removal and the resource manager cancels its unstarted jobs in increasing job ID order. Each cancellation at step 4 of the [termination procedure in CH07 7.10.3](07_tracker_track_management.md#7103-decision-order-and-effects) goes to the evaluator and then to the track manager. This precedes any deletion notification at step 5 and the closing of the track's totals.

### 2.3.2a Queue-event dispatch

The [kernel](../../src/core/engine.cpp) takes events from the queue and the [run context](../../src/app/run_context.cpp) routes them to their handlers, including [cue delivery](#232-runtime-routing). [CH03 3.2.2](03_execution_semantics.md#322-queued-events) lists the codes, payloads, versions and handlers. The [queue rules](03_execution_semantics.md#331-queue-key) determine which events are stale and can be discarded.

- **Target lifetime events and evaluation ticks never call control.** After the first instant these events alone trigger [neither dispatch nor an idle hook](03_execution_semantics.md#req-exe-035).
- **A queued notification carries its own arguments.** For the four `HOOK_` kinds, the host copies the arguments when it queues the event and keeps them until the call returns. Payload word `a` indexes this copy. The policy can already see newer state through its plug-in context.

### 2.3.3 Oracle exception

The experimental *oracle* returns the true acceleration of the target bound to a visible track. [`oracle.enabled`](../../registry/rrm.toml) defaults to `false` [A] so ordinary scheduling decisions rely on estimates. The run context builds the [adapter](../../src/app/oracle_access_impl.cpp) only when the oracle is enabled. Otherwise every call returns `ERR_NOT_PERMITTED`.

[CH08 8.7](08_resource_management.md#87-truth-barrier-and-the-oracle-exception) gives the checks in order and the result of each. Enabling the oracle makes the run [exploratory](12_logs_manifest.md#1274-exploratory-classification) even if the policy never uses it.

### 2.3.4 Checks

Five CTest entries in a [source build](../../tools/build/README.md#tests) check the firewall by trial compilation or by inspecting the source. [Runtime tests](#req-arc-010) exercise message routing and the [oracle test](08_resource_management.md#req-rrm-023) checks access to acceleration.

<a id="alg-2-2"></a>
**Algorithm 2.2 CHECK_ARCHITECTURE**

1. **Names.** In `pu_kernel_tests`, [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) scans `messages.hpp`. In `pu_services_tests`, [test_headers.cpp](../../tests/unit/services/test_headers.cpp) scans `services.hpp`, `engine_read_view.hpp`, `oracle_access.hpp`, `failure.hpp`, `control_api.hpp` and `plugin_api.hpp`. Outside comments and literals the scans reject the identifiers `TargetId`, `TruthState`, `TruthSidecar`, `rcs_m2`, `provenance`, `master_seed` and any identifier starting with `truth_`.
2. **Guards.** [test_headers.cpp](../../tests/unit/services/test_headers.cpp) checks the control and plug-in guard in `evaluator_api.hpp` and `rt_metrics.hpp` and the plug-in guard in `oracle_access.hpp`. It checks that `IOracleAccess` appears there and is absent from `services.hpp`.
3. **Plug-in includes.** [test_headers.cpp](../../tests/unit/services/test_headers.cpp) follows includes from each folder under [`src/plugins`](../../src/plugins). No source or header may reach a [host header](#231-code-boundaries), directly or indirectly.
4. **Relative paths.** [test_headers.cpp](../../tests/unit/services/test_headers.cpp) follows the includes of each host header as if a plug-in had included it by relative path. For each one it must find a plug-in guard or an include that the plug-in build cannot resolve.
5. **Trial compilation.** [`pu_records_firewall`](../../cmake/units/records.cmake) requires six failures of [firewall_probe.cpp](../../tests/unit/records/firewall_probe.cpp), one per guarded record header and compilation definition. Two [plug-in probes](../../cmake/units/rrm.cmake) check the diagnostics. `pu_plugin_include_host` expects a missing `core/services.hpp` in [bad_host_include.cpp](../../tests/unit/plugin_route/bad_host_include.cpp). `pu_plugin_include_oracle` expects the oracle guard in [bad_oracle_include.cpp](../../tests/unit/plugin_route/bad_oracle_include.cpp).

The checks cannot recognize truth under a different name. They do not test every guard or inspect plug-ins outside the checkout.

### 2.3.5 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-008"></a>REQ-ARC-008 | World, evaluation and truth-bearing record headers shall reject control and plug-in translation units. | Compilation fails with the truth firewall diagnostic for both definitions. | [firewall_probe.cpp](../../tests/unit/records/firewall_probe.cpp) `pu_records_firewall` checks six record-header failures. [test_headers.cpp](../../tests/unit/services/test_headers.cpp) `[services][headers]` checks the text of two evaluation guards. |
| <a id="req-arc-009"></a>REQ-ARC-009 | Public policy headers, `messages.hpp` and `services.hpp` shall exclude the truth identifiers in [Algorithm 2.2](#alg-2-2). | Zero forbidden identifiers. `services.hpp` also excludes `IOracleAccess`. | [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[kernel][messages][REQ-RAD-014]` and [test_headers.cpp](../../tests/unit/services/test_headers.cpp) `[services][headers]` scan the listed files, including `plugin_api.hpp`. |
| <a id="req-arc-010"></a>REQ-ARC-010 | The run context shall pass only `Cue` and time to the track manager at `CUE` and keep target lifetime events and `EVAL_TICK` out of control. | No target identity field in `Cue` and zero control callbacks during target lifetime events and evaluation ticks. The separate [sensor path](#232-runtime-routing) preserves that boundary for `OWN-ECHO`. | [test_cue_sim.cpp](../../tests/unit/targets/test_cue_sim.cpp) `[targets][cue]` checks the types. [test_wiring.cpp](../../tests/unit/services/test_wiring.cpp) `[services][wiring]` checks cue order and the three traces. [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` checks the run context's control-call counter. |

## 2.4 Module interfaces

One [run procedure](#alg-2-3) assembles the modules, executes the event loop and reports whether the result reached its final folder.

A single [object](#246-ownership-and-lifetime) can implement several interfaces.

| Interface | Header | Implemented by | Called by | Purpose |
|---|---|---|---|---|
| `run_one` | [run.hpp](../../src/app/run.hpp) | Application | Command line, campaign worker, GUI engine thread | Execute a `RunSpec` with shared inputs and an optional run observer. |
| `RunContext` | [run_context.hpp](../../src/app/run_context.hpp) | Application | `run_one` | Connect the modules, prepare the first instant and finish the run. |
| `Engine`, `QueueItem` | [engine.hpp](../../src/core/engine.hpp), [event_queue.hpp](../../src/core/event_queue.hpp) | Kernel | `run_one`, run context | Queue work and advance simulated time. |
| `IEngineHandlers`, `IEventSink` | [engine.hpp](../../src/core/engine.hpp), [services.hpp](../../src/core/services.hpp) | `RunContext` | Kernel for handlers, control modules and host for the sink | Route an event to its handler or submit another event. |
| `IStepObserver`, `IRunObserver` | [engine.hpp](../../src/core/engine.hpp), [run_observer.hpp](../../src/app/run_observer.hpp) | `GuiObserver` or another run observer | Kernel, `run_one` | Observe steps and run boundaries and request a user stop. |
| `EngineReadView` | [engine_read_view.hpp](../../src/core/engine_read_view.hpp) | `EngineReadViewImpl` | Run observer | Inspect current state during a callback. |
| `IScenarioResolver` | [scenario_api.hpp](../../src/world/scenario/scenario_api.hpp) | `ScenarioResolver` | Run assembly, validation, replay | Expand and check a scenario. |
| `ITargetSim` | [target_api.hpp](../../src/world/target/target_api.hpp) | `TargetSim` | Run context, sensor, evaluator, world recorder, oracle | Query target state, lifetime and cue. |
| `IRadarSensor` | [sensor_api.hpp](../../src/world/radar/sensor_api.hpp) | `RadarSensor` | Run context | Compute measurements and their separate truth records. |
| `ITrackManager`, `ITracker` | [control_api.hpp](../../src/control/control_api.hpp) | `TrackManagement` | Run context, resource manager, plug-in host | Maintain tracks and provide estimates for control. |
| `IResourceManager`, `IHostJobSink` | [control_api.hpp](../../src/control/control_api.hpp) | `ResourceManager` | Run context, track manager, plug-in host | Manage jobs and allocate beam time. |
| `IPluginHost`, `IDispatchHook`, `IHookSink` | [control_api.hpp](../../src/control/control_api.hpp) | `PluginHost` | Run context, resource manager, track manager | Route policy calls, including dispatch choices. |
| `IPlugin` with layer interfaces or `IPolicy` | [plugin_api.hpp](../../include/pharos/plugin_api.hpp) | Selected plug-ins | Plug-in host | Make [policy decisions](08_resource_management.md#861-layers). |
| `IEvalTap` | [services.hpp](../../src/core/services.hpp) | `RunContext` | Control modules | Report control decisions and outcomes to evaluation. |
| `IPredictService` | [services.hpp](../../src/core/services.hpp) | `TrackManagement` | Evaluator | Query an estimate without changing a track. |
| `IPluginRngFactory` | [services.hpp](../../src/core/services.hpp) | `RngService` | Plug-in host | Create a plug-in random stream. |
| `IOracleAccess` | [oracle_access.hpp](../../src/core/oracle_access.hpp) | `OracleAccessImpl` | Plug-in host | Supply acceleration under the [oracle exception](#233-oracle-exception). |
| `IEvaluator`, `IEvalReadView` | [evaluator_api.hpp](../../src/eval/evaluator_api.hpp) | `Evaluator` | Run context for scoring, run observer, world recorder and oracle for reads | Judge the run and expose the judgments. |
| `IRecordSink` | [services.hpp](../../src/core/services.hpp) | `LogSink`, `EnvelopeTap`, `GuiTap` | Record producers and the record bus | Submit records or receive complete rows. |
| `ILogSink`, `RunStatus`, `LogLevel` | [log_api.hpp](../../src/log/log_api.hpp) | `LogSink` | `run_one`, run context | Open writers, accept metrics and publish results. |
| Platform services | [platform.hpp](../../src/app/platform/platform.hpp) | Windows platform layer | Application, logging and GUI code | Locate the package, lock output and move files. |

### 2.4.1 Engine kernel

The kernel owns the event queue and the simulation clock. An *instant* covers all work at one simulated time, including events added for that time by a handler. The [processing loop](03_execution_semantics.md#333-processing-loop) checks the step limit before each `at_step` callback and before calling the idle hook.

| Interface | Direction | Contract |
|---|---|---|
| `IEventSink::enqueue` | Control through the run context to the kernel | `make_item` takes an [event kind](03_execution_semantics.md#322-queued-events), time in µs and entity number below $`2^{48}`$. The version and three payload words default to zero. The earliest allowed time is the current instant, or zero before the first instant. The kernel [checks the item](03_execution_semantics.md#331-queue-key) and assigns its sequence number. |
| `IEngineHandlers` | Kernel to run context | Decide whether an item is stale or wakes control, deliver events, try dispatch and call the idle hook when due. |
| `IStepObserver` | Kernel to run observer | Report [instant and step boundaries](13_gui.md#1313-engine-connection-run-observer). Only `before_instant` and `at_step` can return `STOP_USER`. |

The clock `now()` reads −1 before the first instant. The queue size `queue_size()` includes stale items, and `next_time()` gives −1 for an empty queue. After a user stop, `run()` returns `STOPPED_BY_OBSERVER` and `stop_point()` gives the [stop time and step](03_execution_semantics.md#391-gui-execution-control).

The run observer borrows the read view for one callback. A [reference, pointer or span](13_gui.md#133b4-snapshot-contents) from an accessor expires on the next call to that accessor or when the callback returns, whichever comes first.

### 2.4.2 WORLD interfaces

The simulated world supplies the radar with measurements and the evaluator with truth. [`world_api.hpp`](../../src/world/world_api.hpp) brings the scenario, target and sensor interfaces together.

**Scenario resolution.** `IScenarioResolver::resolve` takes the resolved configuration $`\mathcal C`$, master seed $`M`$, run index $`r`$ and a validation log. It adds the [stage S3](10_scenarios.md#1015-resolution-stages) findings and sorts the log. On success, the returned [`ResolvedScenario`](../../src/world/scenario/scenario.hpp) holds the expanded targets, scenario tree and shared environment. An S3 error leaves `ok` false.

A caller can supply a cancellation flag. If the resolver observes it between targets or phases, `cancelled` is true and the result is incomplete. `run_one` supplies no flag.

**Target queries.** The [query API](05_target_models.md#513-query-api) supplies target IDs, lifetimes and states. A query for an unknown ID stops the run with `E-RES INTERNAL`. The run context schedules each available cue at target spawn and [routes it at delivery](#232-runtime-routing).

**Sensor calls.** For each [computed look](#alg-2-1), the run context calls `begin_look` after dispatch, `execute_dwell` at each dwell start and `finish_look` at look end. [CH06 6.13.2](06_radar_sensor_model.md#6132-interface) defines the arguments and [6.13.3](06_radar_sensor_model.md#6133-execution-procedure) the checks and errors. [Extra target queries](06_radar_sensor_model.md#req-rad-029) leave the sensor results unchanged.

### 2.4.3 Radar control interfaces

Three parts share radar control. The *track manager* maintains tracks and decides when to confirm them. The *resource manager* allocates beam time to jobs. The *plug-in host* calls the policy and checks its requests. They communicate through [`control_api.hpp`](../../src/control/control_api.hpp).

| Call | From and to | Effect |
|---|---|---|
| `on_cue` | Run context to track manager | Create a track and queue `TRACK_INIT`. |
| `on_track_init` | Run context to track manager, then resource manager | Report the new track, then request its first `INIT` job. |
| `request_host_look` | Track manager to resource manager | Request a subsequent `INIT` or `CONFIRM` look and return its job ID. |
| `dispatch` | Run context to resource manager | If the antenna is free, start a pending [decision hold](08_resource_management.md#mdl-rrm-decovh-v1) (antenna time charged for the policy's decisions) or, if there is none, an eligible job. Return `NOT_STARTED` if neither is available. |
| `key`, `select_next` | Resource manager to plug-in host | Get the layer L2 priority keys or job choice. Without a layer L2 owner the resource manager uses [NP-EDF](08_resource_management.md#eq-08-012). |
| `on_look_end` | Run context to track manager | Update tracks from measurements. |
| `IHookSink` calls | Track manager, resource manager or run context to plug-in host | Save the arguments of a confirmation, look completion, job expiry or track deletion for [later delivery](08_resource_management.md#86a3-hook-delivery-and-atomicity). |
| `deliver` | Run context to plug-in host | Process a queued notification, timer, frame boundary or admission timeout. |
| `terminate_by_policy` | Plug-in host to track manager | End a rejected or dropped track. |
| `predict_state` and related queries | Resource manager and plug-in host to track manager | Predict a track without changing it. The evaluator requests predictions through `IPredictService`. |

**Pending jobs.** The track manager's stored `TrackView` always has an empty `pending` field. The plug-in host fills it from the job table for every copy it gives a plug-in, including a `track(id)` read or a saved notification. The [read view](../../src/app/engine_read_view.cpp) does the same for the run observer. The field stays empty if the track has no unstarted `TRACK` job.

**Predictions.** `ITracker` offers the [planning functions](07_tracker_track_management.md#7133-planning-functions) for any live track, including a tentative one. A missing track gives `NO_TRACK` where the result has a status and NaNs in place of estimates. The plug-in host adds [visibility and argument checks](08_resource_management.md#864-types-and-c-declarations) for plug-in calls.

**Dispatch result.** [`STARTED`](08_resource_management.md#alg-8-4) can mean a decision hold or a look. Only a look gives a non-null `started_look()`. The resource manager owns the look and its commands through `LOOK_END`, until the next dispatch on a free antenna. A `BEAM_BUSY` result preserves the previous pointer. `LookExec.combine` holds the record code of the look rule, 1 for `BLAIR-OR` and 2 for `NCI`, one above the code in `LookReturn`.

### 2.4.4 Evaluation, logging, and shared services

The run context sends [queued events](#241-engine-kernel) to the kernel and forwards control decisions from [`IEvalTap`](#232-runtime-routing) to the evaluator. The evaluator also receives world events, cues and sensor truth. None of these [inputs](11_evaluation_metrics.md#1103-inputs-and-call-sites) carries judgments back to control. The world recorder, run observer and oracle use `IEvalReadView` to read results without writing records.

**Control notifications.** The detection IDs in `track_record` are valid only during the call. A least-squares acquisition fix is reported as `TRACK_UPDATE` with `ls_fix` set and produces neither a track stream `UPDATE` nor an `updates.csv` row. [`TerminationReason`](../../src/core/services.hpp) codes 1 through 9 match `EndReason` in the [public API](../../include/pharos/plugin_api.hpp).

**Bindings.** The oracle's `bound_target` query requires a live track. The evaluator's `track_eval` keeps the binding after track termination so the world recorder can add a missing [dwell row for the bound target](12_logs_manifest.md#1241-dwellscsv) even on the last look.

**Shared services.** The evaluator and GUI use [`rt_metrics`](../../src/eval/rt_metrics.hpp) for [scheduling metrics](11_evaluation_metrics.md#mdl-evl-rt-v1) and `quantile_nearest_rank` for the [nearest-rank quantile](11_evaluation_metrics.md#eq-11-041), which is NaN for no samples. The plug-in host calls `IPluginRngFactory::make` on the run's `RngService` to obtain a [random stream](#274-plug-in-randomness).

**Record delivery.** On the [recording path](#225-recording-path), `hash_record` identifies encoded bytes by [`StreamId`](../../src/core/records/stream_id.hpp), 0 through 4 in [stream order](03_execution_semantics.md#381-streams). [`FileId`](../../src/core/services.hpp) numbers the 13 CSV files from 0 through 13 in filename byte order, skipping 4.

The record bus opens the selected writers once at `begin_run` and supplies column 1 (`run`), which producers leave empty. Before the first record, `attach` installs one borrowed tap that receives [complete rows and warnings](12_logs_manifest.md#12111-run-results-and-record-rows) before filtering, without hash bytes or row fragments. A second attachment or attachment after row delivery gives `E-RES INTERNAL`.

**Rows with several producers.** Each `row_part` supplies a nonempty contiguous range starting at column 2 or later. Producers use the same [row key](../../src/core/records/row_builder.hpp) for every part and for `row_close`. Each unused field of `RowKey` (`job`, `track`, `dwell`, `seq`) is zero. An invalid range, a duplicate column or a column left unset at close gives `E-RES INTERNAL`.

| File and row key | Who supplies the parts and who closes the row |
|---|---|
| `looks.csv`, `looks_key(job, track)` | The resource manager supplies 2–37 and 126 for every job. The track manager supplies 38–97 for completed looks on tracks. Otherwise the resource manager leaves those cells explicitly empty. The evaluator supplies 98–125, all empty for search. The run context closes the row. |
| `dwells.csv`, `dwell_key(job, track, dwell)` and `dwell_truth_key(job, track, dwell, target)` | The world recorder supplies 2–20 at `seq` = 0 and 24–45 per truth target at `seq` = 1 + target ID. The record bus fills 21–23. After tracking, the world recorder closes the dwell and all its truth rows together with `seq` = 0. |
| `detections.csv`, `detection_key(det)` with detection ID in `seq` | The world recorder supplies 2–23 and 26–29. The track manager adds the assignments in 24–25. The world recorder closes detections in ID order after the dwells. |
| `updates.csv`, `update_key(track, first_det)` with first detection ID in `seq` (zero if none) | The track manager supplies 2–50 before `track_record` and evaluation adds 51–61 during it. The run context closes the row immediately. |
| `tracks.csv`, `tracks_key(track)` | The track manager supplies 2–20 and 32 at termination. After the evaluator adds 21–31 in `finish`, the run context closes the rows in increasing track ID order. |

The run context calls `fill_look_row` on the resource manager and then on the evaluator at [row close](12_logs_manifest.md#1251-row-rules), after any completion hook.

**Summary and manifest.** In a quantile row (`QUANT`) from `finish`, `y` holds the quantile if it is defined. The record bus writes it to the [CSV `value` column](12_logs_manifest.md#1264-summarycsv) and leaves it out of the `y` column and the hashed record. A manifest group that `run_one` never fills takes the [value for a rejected run](12_logs_manifest.md#1275-write-timing-and-contents-by-status).

**Finalization.** The record bus requires a [stop record](#24b3-error-propagation) exactly for an [`ABORT_*` status](#24b1-error-classes). A mismatch, `REJECTED` after `begin_run` or `OK` without metrics gives `ABORT_RESOURCE` with `E-RES INTERNAL`.

### 2.4.5 Run assembler and execution entry point

A single call to `run_one` executes a run. The caller supplies a [`RunSpec`](../../src/app/run.hpp), read-only [`SharedData`](../../src/app/shared_data.hpp) and an optional run observer. The GUI supplies one, while the command line and campaign workers pass null.

`RunSpec` specifies the mode, scenario path, ordered overrides, optional master seed $`M`$ (0 through $`2^{63}-1`$), run index $`r`$, output root, overwrite and unknown-key choices and thread count (1 outside campaigns).

The shared inputs include the schema, registry, plug-in registrations, *package folder* (the folder that contains `bin`), specification version, executable hash and the [result of disabling fused multiply-add](#alg-2-4) at startup.

For a campaign, `CampaignCellRef` identifies the run's position and indicates whether the cell supplies [campaign assignments](10_scenarios.md#1081-schema). `SharedData::CellConfig` holds the cell's resolved configuration and validation log and the base scenario's `alg.edf` tables. The [campaign coordinator](10_scenarios.md#1086-execution-and-resumption) holds the output lock.

<a id="alg-2-3"></a>
**Algorithm 2.3 RUN_ONE**

Steps 1–3 establish where to write the result. An early return here publishes no new run. Once the record bus opens, even a rejection or an [exception](#24b3-error-propagation) in steps 4–9 leads to step 10 so the record bus can finalize the run. Observer calls apply only when the caller supplies a run observer.

1. **Resolve the configuration.** Run [stages S0–S2](10_scenarios.md#1015-resolution-stages), or copy the prepared campaign cell and set $`r`$ and any override of $`M`$ in the copy. Until step 5 has read the base scenario's tables, `SnapshotFileSource` reads each normalized path only once and repeats the first result, even a failure, on later reads. The recorded hashes and input values therefore refer to the same bytes.
2. **Name the run.** A valid scenario ID and nonnegative master seed are required even for a campaign, which also needs a valid campaign ID. If any is missing or invalid, return `REJECTED` with rejection reason `PATH`. Otherwise form the [run folder name](12_logs_manifest.md#1211-paths).
3. **Open the output.** For a single run, take the [output lock and recover any interrupted overwrite](12_logs_manifest.md#1211-paths). Failure of either returns `ABORT_IO`. An existing destination gives `REJECTED` with `E-CFG OUTPUT_EXISTS` unless a single run allows overwrite. Set the manifest identity and [effective recording level](12_logs_manifest.md#121a2-effective-level). Failure to prepare the `.tmp` folder or construct the record bus returns `ABORT_IO` with `E-IO OUTPUT_CREATE`. In the latter case, try to remove the working folder.
4. **Check the processor state and configuration.** Save the validation findings and any accepted configuration for the manifest. A wrong [floating-point setting](03_execution_semantics.md#eq-03-022) stops the run with `E-RES MXCSR_START`. With the correct setting, reject a failed resolution. On success, save the policy name and detection thresholds and write `config.resolved.toml`. Failure to write this file or `scenario.resolved.toml` in step 6 gives `E-IO FILE_WRITE`.
5. **Resolve the scenario.** Run [S3](10_scenarios.md#1015-resolution-stages) with $`M`$, $`r`$ and the base scenario's `alg.edf` tables for the [load estimate](10_scenarios.md#1054-load-estimate-eq-10-018-eq-10-019). If the input is itself a `scenario.resolved.toml` (`meta.resolution` = `FULL`), S3 [keeps its source hash](10_scenarios.md#1018-writing-resolved-files-in-canonical-form) unless `--set` or the campaign cell assigns a value.
6. **Build the modules.** Merge the scenario's exploratory marks into the manifest flags. Only after S3 succeeds, [translate and check the module settings](../../src/app/unit_config.hpp). Update the validation findings. Failure at either stage rejects the run before `scenario.resolved.toml` is written. On success, record the scenario, write that file, construct the [run context](#246-ownership-and-lifetime) and call `wire`.
7. **Start the run.** The record bus receives the scenario and run IDs, policy name, master seed, run index and effective recording level through `begin_run`. It then attaches the manifest's `EnvelopeTap`, which derives [range, bearing and elevation limits](#alg-2-8) from the truth rows and forwards records to the run observer's tap if present. After `on_run_start` receives the run constants, the run context emits `RUN_START` and the `CFG_WARNING` rows at time zero. Queue the [initial events](03_execution_semantics.md#332-initial-enqueue-order), initialize the plug-ins at time zero and call `Engine::run`.
8. **Leave the loop.** At `SCENARIO_END` the run context closes evaluation, tracks and jobs in [run-end order](12_logs_manifest.md#alg-12-1b). A failed floating-point check at $`T_{end}`$ gives `ABORT_RESOURCE` with `E-RES MXCSR_END` and goes to step 10. Passing the check gives `OK`. A stop by the run observer skips the check and gives `ABORT_USER`.
9. **Finish the simulation records.** For `OK` or `ABORT_USER`, call `on_run_ending` with the read view. A user stop goes directly to step 10. For `OK`, the plug-in host runs `finalize_all` and the evaluator returns summary rows from `finish`. The run context closes the track rows, passes the summary rows to `emit_run_metrics` and calls `emit_quant`.
10. **Collect the last manifest values.** If the run context exists, collect metadata for successfully initialized plug-ins and count random streams and draws by purpose. Then request `perf` from the run observer even if no run context exists. A collection failure stops an otherwise successful run and preserves a prior rejection or stop.
11. **Finalize and publish.** Call [`finalize`](#244-evaluation-logging-and-shared-services) once with the status, any stop record and the performance values. The record bus carries out [Algorithm 12.1](12_logs_manifest.md#alg-12-1) through publication and can still change the status and stop record.
12. **Release and return.** Destroy the run context, restore the thread's floating-point register to `0x1F80` and call `on_run_end` with the final status, hexadecimal result hash (empty for rejection) and any recorded stop. Ignore exceptions from this last callback and return the [`RunResult`](12_logs_manifest.md#12111-run-results-and-record-rows).

**Reading the result.** On a path rejection in step 2, `run_one` prints the validation messages to standard error. It also prints the errors for lock refusal, an existing destination or failure to create the output in step 3. After `finalize`, the caller checks `renamed` to learn whether publication succeeded. Even a run with status `ABORT_IO` can have a published folder.

**Run constants.** [`build_run_static`](../../src/app/run_static.hpp) derives the [run constants](13_gui.md#133b4-snapshot-contents) for `on_run_start` from the configuration, scenario and module settings. [Replay](13_gui.md#13215-replay-replay) reconstructs them from the two resolved files and the manifest.

### 2.4.6 Ownership and lifetime

The application owns the record bus separately from the run context [A] so it can publish a result even if module construction fails. Once constructed, the run context stays alive through finalization so the plug-in host and random streams remain available for the manifest.

| Object | Created and owned by | Lifetime and borrowers |
|---|---|---|
| `SharedData` and optional run observer | Caller | The inputs must remain valid through the call, including the cell data for a worker. The run context borrows them. |
| Resolved configuration, single-run lock, `RunManifest`, resolved scenario, `UnitConfigs` and record bus | `run_one` | The record bus borrows the manifest inputs. On return the record bus is destroyed before the manifest, then the lock is released. |
| `RunContext` | `run_one` after writing the resolved files | Borrows the record bus, configuration and scenario. Owns a copy of the module settings and shares the immutable scenario environment. Destroyed before `on_run_end`. |
| Plug-in instances | Plug-in host, in plug-in index order | The plug-in host destroys the instances before their adapters. The run context owns the parameter sets until after host destruction. |
| Commands and results of one look | Resource manager for commands and `LookExec`, run context for return and sidecar | Borrowed during [look processing](#242-world-interfaces). |

**Construction order inside the run context.** The numbers match the [module declarations](../../src/app/run_context.hpp). Interface references do not transfer ownership. After the module settings and environment, construction follows the table from top to bottom and destruction runs in reverse.

| Member | Object owned by the run context | Inputs or interfaces |
|---|---|---|
| 1 | `RngService` | $`M`$, $`r`$ and a fresh draw ledger. |
| 2 | `RadarViewImpl` | Resource and radar settings, pattern and policy permissions. |
| 3 | `TargetSim` | Scenario targets, run randomness and storage for findings. The radar cross section sampler follows the simulator. |
| 4 | `RadarSensor` | Borrows the simulator, sampler and record bus. It takes beamwidth tables from the prebuilt pattern and requires strictly increasing target IDs (`E-RES INTERNAL` otherwise). |
| 5 and 8 | `TrackManagement` | Implements both tracking interfaces and the evaluator's prediction service. |
| 6 | `Evaluator` | Target simulator and prediction service. |
| 7 | `OracleAccessImpl` when enabled | Evaluation and target queries. |
| 9 | `ResourceManager` | Track manager and predictions, event and evaluation services and record bus. |
| 10 | `PluginHost` | Both managers, radar view, random service, optional oracle and the plug-in parameter sets built just before the host. |
| 11 | `Engine` | The run context as handler and the optional run observer. |
| 12 | `LookReturn` and `TruthSidecar` | The two sensor outputs. Live counters, read view, `WorldRecorder` and the run context's cue, track and row bookkeeping follow. |

Construction fails with `E-RES INTERNAL` if a selected plug-in lacks a registration, target simulation reports an error or either the evaluator's or sampler's target list differs in size or ID order from the simulator's. The run context sets the sampling parameters for each target. The `wire` call connects the track manager to the resource manager and plug-in host, then connects the resource manager to the plug-in host for dispatch and hooks. This happens once before any event.

**State outside one run.** The schema, registry and registration table can be shared read-only. Mutable simulation state, including the queue, track and job state, plug-in instances and random draw ledger, belongs to one run. The following mutable values can outlive a run.

1. **Metadata.** One process cache keeps the [first naming lookup](#27a2-metadataregistry-agreement) for each registration, including failure. A successful lookup gives the short name, layers and whether the object implements `IPolicy`. Another cache keeps compiled embedded JSON schemas by path. Mutexes protect both.
2. **Interrupts.** The application owns the counter and the platform layer holds its address for the [signal handler](#266-interrupt-signals).
3. **File and display identities.** Separate process counters assign temporary file numbers and GUI record store generations atomically. The latter let a view detect a reset.
4. **GUI comparison.** A thread-local cache retains the last policy change check by baseline manifest hash and candidate configuration hash.

None of these values supplies simulation events, policy state or random stream keys.

**Platform services.** The [platform layer](../../src/app/platform/platform.hpp) locates the package folder from the executable path and supplies the lock, write-through rename and device flush for [publication](12_logs_manifest.md#alg-12-1). A move stays on one volume. Only `replace_write_through` can replace a destination. The [manifest](12_logs_manifest.md#1271-fields) uses the CPU model and UTC timestamps from the same layer.

### 2.4.7 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-011"></a>REQ-ARC-011 | GUI mode, `--run` and campaign workers shall use the same [`run_one`](#alg-2-3). | For matching inputs, the GUI engine and single run agree on all five stream digests and the result hash. Campaign and single runs agree on the result hash and both resolved files. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-011]`, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app][folder]` |
| <a id="req-arc-012"></a>REQ-ARC-012 | `run_one` shall call `finalize` once per constructed record bus and attempt publication before destroying the run context. | One call in the wiring fixture on success, user stop and a numerical error. | [test_wiring.cpp](../../tests/unit/services/test_wiring.cpp) `[services][wiring]` |
| <a id="req-arc-013"></a>REQ-ARC-013 | Each run shall own its mutable simulation state as in [2.4.6](#246-ownership-and-lifetime). | The EDF factory creates two objects on first use including the naming lookup, one on the next run and zero on the subsequent S3 rejection. | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` ([TST-EXE-023](03_execution_semantics.md#tst-exe-023)) |

## 2.4a Basic types and identifiers

Track, job and detection numbers start afresh in each run. The [public types](../../include/pharos/types.hpp) identify tracks, jobs, dwells and detections. The world's [`TargetId`](../../src/world/ids.hpp) stays on the truth side of the boundary, so a cue reaches control under a number of its own.

| Type or field | Assignment and range | Zero or missing value |
|---|---|---|
| `Time` | Signed 64-bit [simulated time](03_execution_semantics.md#311-type-and-range) in integer µs from zero at run start to strictly below `kTimeEnd` ($`2^{62}`$). | `kNoTime` = −1. |
| `TargetId` | Scenario resolution assigns IDs from 0 through 4,294,967,294 by [EQ-10-006](10_scenarios.md#eq-10-006). | Zero is valid. `kNoTarget` = `0xFFFFFFFF`. |
| `cue_id` | The run context numbers `CUE` events in processing order from 0 through $`2^{32}-1`$. | Zero is the first cue. |
| `TrackId` | The track manager numbers new tracks from 1 through $`2^{32}-1`$ in creation order. | Zero (`kNoTrack` in records). |
| `JobId` | The resource manager numbers accepted jobs from 1 in creation order. The [queue key](03_execution_semantics.md#331-queue-key) requires an ID below $`2^{48}`$. | Zero (`kNoJob` in records), also returned by a refused `request_look`. |
| `DwellKey` | The resource manager pairs the [dwell start](#22a3-angles-and-measurement-times) in µs with the index in the look, 0 through $`k-1`$. | Index zero denotes the first dwell. |
| `DetectionId` | The sensor numbers detections from 1 through $`2^{64}-1`$ in emission order, by dwell then bin for `BLAIR-OR` and by bin for `NCI`. The return and its truth sidecar use the same ID. | Zero (`kNoDetection` in records) also denotes an empty detection list in an update row key. |

**Target numbers.** Either every explicit target declares an ID or none does. [CH10 10.3.6](10_scenarios.md#1036-assigning-targetids-eq-10-006) gives the rule for missing IDs and for generated targets.

**Class names.** `ClassId` carries the name of the [track class](10_scenarios.md#1025-track_classclass) from the target through the cue to the track. It holds at most 32 ASCII characters in 33 bytes, with a terminating NUL and zero padding.

**Vectors and matrices.** `Vec` and `Mat` hold `double` values with fixed dimensions from 1 through 10. Matrices use row-major storage, including the [bounded](../../src/core/linalg/linalg_var.hpp) and [dynamic](../../src/core/linalg/dynmat.hpp) types. [CH03](03_execution_semantics.md#3101-n1-linalg-basic-linear-algebra) defines the operation order.

**Random streams.** The public [`sim::plugin::RngStream`](../../include/pharos/rng.hpp) aliases `sim::rng::Stream`. The [run service](#274-plug-in-randomness) derives the stream keys outside the public header.

## 2.4b Error handling

A warning lets the run continue. An error prevents it from starting or stops it. For a run that has a manifest, look in `validation` for input errors and in `run.stop` for the cause of an abort.

### 2.4b.1 Error classes

The class identifies the kind of failure and the **rule** names the check that failed. The last column gives the `--run` exit code for that outcome. A [process failure or a mix of campaign outcomes](#eq-02-003) can give a different code.

| Class | Meaning | Typical cause | Run status | Exit code |
|---|---|---|---|---:|
| `E-CFG` | Invalid command, configuration or scenario | An option lacks a value or a selected plug-in is unavailable. | No run for a command error, otherwise `REJECTED` | 2 |
| `E-PLG` | Plug-in contract violation | A hook throws an exception that the host classifies as `E-PLG PLUGIN_EXCEPTION`. | `ABORT_PLUGIN` | 3 |
| `E-NUM` | Numerical failure | A record contains a nonfinite real value. | `ABORT_NUMERIC` | 3 |
| `E-RES` | Resource limit or execution failure | A time sum overflows or a floating-point control check fails in the engine. | `ABORT_RESOURCE` | 3 |
| `E-IO` | Input or output failure | A run cannot acquire its output lock or close a log file. | `ABORT_IO` | 3 |

A user stop has status `ABORT_USER` and no error class. A failure of the process itself goes to standard error and gives exit code 1. Examples include [startup failures](#alg-2-4), `E-IO OUTPUT_ROOT` when PHAROS cannot create or use the output root as a directory, and [failures of the campaign driver](#265-campaign-worker-pool).

### 2.4b.2 Warning classes

Where to look for a warning depends on what it concerns.

| What the warning concerns | Where it appears |
|---|---|
| An [input check](10_scenarios.md#1052-rule-list) | The [`--validate` report](10_scenarios.md#reading-validate) and `validation` in the run manifest. At `logging.level` = `L1` or higher, `CFG_WARNING` rows follow `RUN_START` at 0 µs in `events.csv`. |
| An event during a run | A count per class in `summary.csv` at every recording level and, at or above the minimum level for the class, a [`WARNING` row](12_logs_manifest.md#warning-fields) in `events.csv`. |
| A campaign | `warnings` in the [campaign manifest](12_logs_manifest.md#12102-campaign_manifestjson). |
| A registry hash mismatch during [`--model-card`](#251-commands) | `W-REGISTRY` on standard error and in the [Markdown model card](12_logs_manifest.md#1291-generation-rules). |

The 14 runtime classes follow the order of the `WARN_COUNT` rows in `summary.csv`. The [record bus](#244-evaluation-logging-and-shared-services) counts each runtime warning before it filters the event row. Input warnings do not enter these counts.

| Runtime class | What it reports | Minimum `logging.level` |
|---|---|---|
| `W-NUMBOUND` | The detection probability fit reports a numerical bound. | `L3` |
| `W-SAMEBIN` | With `SUPERPOSE-ALL`, at least two targets meet the [power threshold](06_radar_sensor_model.md#eq-06-077) in one dwell and range bin. | `L3` |
| `W-MONODOMAIN` | A detection carries an angle measurement domain warning. | `L3` |
| `W-BACKPRED` | The tracker predicts backward in time. | `L3` |
| `W-CUEDUP` | A cue falls inside the gate of a live track's combined prediction. | `L1` |
| `W-PDEST` | The detection probability fit reports a nonfinite value. | `L1` |
| `W-POINTFOV` | The dispatcher clips the predicted aim to the field of view. | `L1` |
| `W-POINTRMIN` | A predicted range below 1 m calls for the [near-site substitute](08_resource_management.md#83a1-pointing-prediction). | `L1` |
| `W-PLG` | The host refuses an action in `LENIENT` mode or automatically admits a live track when its deferral expires in either mode. | `L1` |
| `W-UNCUED` | A target's exposure ends without a cue. | `L1` |
| `W-CUEOUTCOV` | A cue arrives outside evaluation coverage. | `L1` |
| `W-EVLBWCLAMP` | The evaluator limits a beamwidth argument. | `L1` |
| `W-EVLRMIN` | The estimated range in evaluation is below 1 m. | `L1` |
| `W-NEESPD` | A covariance fails the positive definiteness check for normalized estimation error squared. | `L1` |

A producer calls [`IRecordSink::warn`](../../src/core/services.hpp) with the class, simulated time in µs and a 17-cell row containing `source` and the [applicable fields](12_logs_manifest.md#warning-fields). The record bus fills `run`, `t_us`, `event` and `code` and clears `qclass`.

### 2.4b.3 Error propagation

The [run status](#24b1-error-classes) determines how a failure affects the [exit code](#eq-02-003). The diagnostic depends on where the failure occurred.

**1. Before execution.** Command syntax errors go directly to standard error in the [argument format](#253-grammar-and-validation). Configuration and scenario checks collect [findings](10_scenarios.md#1053-message-format). An error prevents event processing. If PHAROS saves a rejected run, `run.stop` is null and `--run` prints only the errors on standard error. If the inputs cannot identify a run folder, `--run` prints all findings and returns `REJECTED` without a folder.

During [scenario resolution](10_scenarios.md#1015-resolution-stages) (stage S3), a [beamwidth failure](06_radar_sensor_model.md#mdl-rad-pattern-v1) reported by `SENSOR` as `E-NUM RAD_BW_BRACKET` becomes an input error, `E-CFG CFG_COMBINATION`. If an exception escapes S3, `--validate` and GUI validation keep the earlier findings and [add an `E-CFG` finding](10_scenarios.md#reading-validate) with the stop rule and original error class. In `--run` the same exception stops the run.

**2. During a run.** A module reports a failure by throwing `RunAbort` through [`abort_run` or `abort_run_from`](../../src/core/errors.hpp). Its `RunError` carries the class, time in µs, rule, message and source. The default source is `ENGINE`. For example, a failed angle calibration gives `E-NUM RAD_MONO_CAL` from `SENSOR` with the bin and both ratios.

At the run boundary, [`run_one`](#alg-2-3) converts the failure to a [stop record](../../src/core/failure.hpp). The table gives `run.stop.code`, `rule` and `message`. MXCSR is the [floating-point control and status register](03_execution_semantics.md#eq-03-022).

| Cause | Code and rule | Message |
|---|---|---|
| A module reports an error | The module's class and rule | `<rule>: <message>` |
| Geometry or random draw outside its domain | `E-NUM` with the geometry rule or `E-NUM RNG_DOMAIN` | `<rule>: <condition>`, for example `GEO_R_MIN: range must be at least 1 m and cannot be NaN` |
| A record encoder rejects NaN or infinity | `E-NUM NONFINITE` | `NONFINITE: <record> <index>` with a zero-based index among real fields |
| Allocation fails (`std::bad_alloc`) | `E-RES MEMORY` | `MEMORY` |
| Other C++ exception | `E-RES INTERNAL` | `INTERNAL` |
| MXCSR fails the start check | `E-RES MXCSR_START` | `MXCSR_START: start=0x<hex4>` |
| MXCSR fails the check after `SCENARIO_END` | `E-RES MXCSR_END` | `MXCSR_END: start=0x<hex4>, end=0x<hex4>` |
| User stop | Null code, rule `STOP_USER` | `STOP_USER: step=<step>` |

**Time and source.** `run.stop.t_us` gives the simulated time of the instant at which the run stopped. It is −1 before the first instant, including during plug-in initialization, and $`T_{end}`$ during normal run-end processing. A [user stop](03_execution_semantics.md#391-gui-execution-control) records how far the engine got within or between instants.

At `logging.level` = `L1` or higher, finalization attempts an `ERROR` row for a non-null code, then `RUN_END`. The `ERROR` row gives the source, class in `code` and rule in `reason`. Both rows use 0 µs for a stop time of −1.

**Message format.** The abort helpers fill `{}` from left to right with decimal integers, [real number text](12_logs_manifest.md#1222-real-number-formatting) or unchanged strings. `<hex4>` denotes four uppercase hexadecimal digits. The message holds at most 200 UTF-8 bytes and the stop text including the rule at most 256, both cut between characters. [Plug-in text](08_resource_management.md#86b-errors) has additional limits.

**3. A plug-in.** A plug-in can stop a run during construction, in a call or on return. A failed factory or a mismatch with the registration during run assembly gives `E-RES PLUGIN_META`. During `init`, hooks, dispatch functions and `finalize`, a [call guard](08_resource_management.md#86b-errors) determines which failure takes precedence.

| What happens in the call | Result |
|---|---|
| The host refuses an action under `plugins.error_mode` = `STRICT` (default). | On normal return, the run stops with `E-PLG PLUGIN_ERROR` unless the [limit on zero-delay timers](08_resource_management.md#timer-delivery) takes precedence. |
| The host refuses an action under `LENIENT`. | Each refusal gives [`W-PLG`](#24b2-warning-classes) and the call can continue. |
| An exception escapes the call in either mode. | The run stops. `RunAbort` retains its class, rule and source. Geometry and random draw domain errors and record encoding errors give `E-NUM` with the corresponding rule and source `PLUGIN`. Any other exception, including `std::bad_alloc`, gives `E-PLG PLUGIN_EXCEPTION`. |

The [checks after `init`](08_resource_management.md#865-determinism-registration-and-versions) can also stop the run with `E-PLG PARAM_ACCESS` for a forbidden parameter read or `E-PLG PLUGIN_META` for inconsistent metadata.

**Which stop survives?** The first stop stands unless [output finalization](12_logs_manifest.md#alg-12-1) fails. An error there replaces it. A failure to create, write or close a CSV file gives `E-IO FILE_WRITE` with the file name, except that a failed close preserves an earlier `ABORT_IO`. If publication fails, `--run` reports `ABORT_IO` and files already written keep their status. A failure while collecting statistics changes only an `OK` outcome. An exception from the run observer's last callback has no effect.

For a published stop, `--run` writes `<status> t_us=<time> <stop text> <folder>` to standard error. A publication failure identifies the working folder instead. If PHAROS also fails to restore the run that `--overwrite` was to replace, the diagnostic identifies both retained folders.

### 2.4b.4 Finiteness checks

PHAROS stops a run with `E-NUM NONFINITE` before a NaN or infinity can enter a result record or a real cell of a [run log](12_logs_manifest.md#1221-csv), even in a row that the recording level excludes. Some [track view and look outcome](../../include/pharos/track_view.hpp) fields use NaN for unavailable data. The log represents a missing value with an empty cell.

The checks also cover [sensor outputs](06_radar_sensor_model.md#6133-execution-procedure), tracker [gates](07_tracker_track_management.md#mdl-trk-gate-v1) and updated estimates, plug-in [dispatch keys](08_resource_management.md#mdl-rrm-dispatch-v1) and [counter increments](08_resource_management.md#86a1-actions). [`check_finite`](../../src/core/num/finite.hpp) returns the zero-based index of the first nonfinite value or −1 if all are finite. [`require_finite`](../../src/core/failure.hpp) turns a failed check into this stop with message `<where> <index>`.

When a caller passes a numerical status to `require_ok`, the [status table](03_execution_semantics.md#inf-num-v1) gives the corresponding error, including `E-RES TIME_OVERFLOW` for invalid time arithmetic. Geometry and random draws have separate [domain errors](#24b3-error-propagation). The [manifest writer](#287-manifest-writer) omits nonfinite performance samples. A [refused manifest scalar](12_logs_manifest.md#1276-json-schema) gives `E-IO MANIFEST_SCHEMA` with the first failing JSON Pointer.

### 2.4b.5 Stopped-run output and resume

A stopped run can still leave a [published folder](12_logs_manifest.md#1213-completion-and-done). When a campaign [resumes](12_logs_manifest.md#1214-resume), `DONE` and the manifest determine which runs it keeps and which it repeats.

### 2.4b.6 Exit codes

A campaign's exit code accounts for reused runs as well as new ones. Under `--verify`, a rejected or stopped run counts only through its `FAIL` verdict. The [GUI entry point](../../src/gui/app/gui_main.cpp) returns 1 if window, graphics or font initialization fails and 0 on normal closure, independently of the outcomes of displayed runs.

<a id="eq-02-003"></a>
**EQ-02-003 Process exit code** [D]

The first matching row determines $`x_{exit}`$ on the command line. [Interrupt handling](#266-interrupt-signals) also defines immediate exits.

| Condition in priority order | $`x_{exit}`$ |
|---|---:|
| Process failure, including failure to create the output root, lock the campaign folder, delete a required folder on resume (`E-IO RESUME_DELETE`) or read the runs for aggregation | 1 |
| Command error, including a failed `--validate` check, campaign input error or `E-CFG RESUME_MISMATCH` | 2 |
| A campaign interrupt leaves runs unstarted. | 5 |
| At least one run is `REJECTED`. | 2 |
| At least one run has an `ABORT_*` status. | 3 |
| At least one verification verdict is `FAIL`. | 4 |
| None of the above | 0 |

For example, suppose PHAROS reads two runs successfully, one `REJECTED` and one `ABORT_IO`. With no other errors or interrupts, the rejection takes precedence and the command returns 2.

### 2.4b.7 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-014"></a>REQ-ARC-014 | Published runs shall record the [outcome](#24b1-error-classes) in `DONE` and the manifest, with a [stop record](#24b3-error-propagation) for each abort. | A configuration refusal gives `REJECTED`. Each injected runtime class gives its mapped status and exact time, code, rule and message. | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` and `[app][stop]` |
| <a id="req-arc-015"></a>REQ-ARC-015 | Command exit codes shall follow [EQ-02-003](#eq-02-003). | Exact codes for the 13 cases of [TV-ARC-003](#tv-arc-003) and each single-run status. Three cases supply GUI inputs directly to the exit function. After the first two checks, a failed GUI script gives 4. Otherwise GUI mode gives 0. | [test_exit_codes.cpp](../../tests/unit/cli/test_exit_codes.cpp) `[cli][tv][TV-ARC-003]` |
| <a id="req-arc-016"></a>REQ-ARC-016 | PHAROS shall count each runtime warning at every recording level and select its `events.csv` row by the [minimum level](#24b2-warning-classes). | For injected runtime warnings, exact row selection and identical counts at all four recording levels. | [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix][TST-LOG-004]` and [test_level.cpp](../../tests/unit/logs/test_level.cpp) `[logs][level]` |

## 2.5 Execution modes and command line

With no arguments, `pharos.exe` opens the graphical user interface (GUI). Otherwise one command selects the work and options supply its inputs. The [user guide](../user_guide.md#the-command-line) gives complete invocations. All commands share the [startup checks](#alg-2-4).

### 2.5.1 Commands

PHAROS sends listings, validation reports and verification verdicts to standard output. It sends command errors and run failure reports to standard error.

| Command | Effect |
|---|---|
| No arguments | Open the GUI. A build without a GUI entry point returns `E-CFG CLI_NO_GUI` at `argv#0` (exit 2). |
| `--help` | Print usage, available commands, options and exit codes. |
| `--version` | Print the [build and registry identifiers](#256---version-output). |
| `--list models` | One line per registry entry in ID byte order, `<id> <status> <default_variant>`. Include deferred items and use `-` for an empty default. |
| `--list plugins` | One line per registration in table order, `<alg_id> api=<major>.<minor> validate_of=<answer>`. The version is the required API. The answer is `yes` if the plug-in supplies its own [`validate_of` check](08_resource_management.md#865-determinism-registration-and-versions), otherwise `no`. |
| `--validate <file>` | Check a scenario or campaign without writing run files. The [file checks](#253-grammar-and-validation) follow the argument checks. |
| `--run <scenario_file>` | Run one scenario under `--out` and write its [run folder](12_logs_manifest.md#1211-paths). Success is silent. |
| `--campaign <campaign_file>` | Execute or resume a [campaign](10_scenarios.md#1086-execution-and-resumption) under `--out`. The driver writes [aggregate files](12_logs_manifest.md#12101-directory-layout) after each successful aggregation pass. |
| `--model-card <run_dir>` | Regenerate [`model_card.md` and `model_card.tex`](12_logs_manifest.md#1291-generation-rules) in that order from `manifest.json`. Failure to load the embedded manifest schema gives `E-RES SCHEMA_EMBEDDED`. |
| `--verify [bundle]` | Run the selected [verification checks](#255-gui-start-and---verify-bundles), default `smoke`. |

The parser also recognizes `--replay <run_dir>` and `--gui-script <script_file>`. Each takes one path and no options. After successful parsing each returns `E-CFG CLI_NOT_BUILT` at the command without opening the GUI or reading the path.

**Single-run destination.** PHAROS refuses an existing [run folder](12_logs_manifest.md#1211-paths) with `E-CFG OUTPUT_EXISTS` unless `--overwrite` is set. If recovery restored the folder, the line ends with `(restored from <run_id>.trash after an interrupted overwrite)`.

**Campaign diagnostics.** A refused campaign prints its [findings](10_scenarios.md#1086-execution-and-resumption) and starts no run.

After PHAROS has read every run in the plan, it prints two lines on standard error if any run is not `OK`. The second identifies the first such run in plan order. Brackets mark optional fields.

```text
campaign OK=<n> REJECTED=<n> ABORT_PLUGIN=<n> ABORT_NUMERIC=<n> ABORT_RESOURCE=<n> ABORT_IO=<n> ABORT_USER=<n>
<status> [arm=<name>] run_index=<r> [<reason>] <folder>
```

For `REJECTED` the reason is the message of the first validation error if present. For a stop it is `<code> t_us=<time> <message>`, with `-` for a missing code and `<rule>: <message>` when the message does not already begin with the rule. The [`ENV_STOP` and `REPEATED` lines](12_logs_manifest.md#12104-aggregation-rules) precede the counts.

### 2.5.2 Options

Options can precede or follow the command. Only `--set` can repeat. Each operand occupies one argument. Numeric ranges include both ends.

| Syntax | Default | Commands | Effect |
|---|---|---|---|
| `--set <text>` | No assignments | `--run`, `--campaign`, `--validate` | Apply [`<path>=<value>`](10_scenarios.md#1013-configuration-paths-and-selectors) in argument order as the last [configuration layer](10_scenarios.md#eq-10-001). A later assignment can replace an earlier value. |
| `--allow-unknown-keys` | Off | `--run`, `--campaign`, `--validate` | Ignore [eligible unknown keys](10_scenarios.md#1052-rule-list) with `W-CFGUNKNOWN CFG_UNKNOWN_KEY`. The permission marks the run exploratory. The campaign file's own syntax stays strict. |
| `--seed <M>` | `run.master_seed` | `--run`, `--validate` for a scenario | Supply the master seed, 0 to 9,223,372,036,854,775,807. A campaign supplies its own seed. |
| `--run-index <r>` | Scenario `run.index` or 0 | `--run` | Supply the run index, 0 to 4,294,967,295. |
| `--out <dir>` | Required for runs and campaigns, optional for verification | `--run`, `--campaign`, `--verify` | Select the output root, creating it if absent. For verification, retain `verify.csv` and generated runs. |
| `--threads <N>` | Reported hardware thread count limited to 1–256, or 1 if unknown | `--campaign` | Limit the [worker pool](#265-campaign-worker-pool) to 1–256 workers. |
| `--rerun-aborted` | Off | `--campaign` | On [resume](12_logs_manifest.md#1214-resume), repeat deterministic stops as well as environment stops. |
| `--verify-done` | Off | `--campaign` | Apply the [additional file checks](12_logs_manifest.md#1214-resume) to completed folders and replace runs that fail. |
| `--overwrite` | Off | `--run` | Allow [replacement](12_logs_manifest.md#alg-12-1) of an existing run at publication. |

### 2.5.3 Grammar and validation

The [parser](../../src/app/cli.cpp) matches whole, case-sensitive arguments after the program name. In this grammar `text` is one argument as received, including a path or a string that looks like a command. Any quotes required by a TOML value must reach the parser as part of that argument.

```text
arguments = empty | option* command option*
command   = "--help" | "--version" | "--list" kind | "--validate" text
          | "--run" text | "--campaign" text | "--model-card" text | "--verify" [bundle]
kind      = "models" | "plugins"
bundle    = "smoke" | "vectors" | "golden" | "all"
option    = "--set" text | "--allow-unknown-keys" | "--seed" uint | "--run-index" uint
          | "--out" text | "--threads" uint | "--rerun-aborted" | "--verify-done" | "--overwrite"
uint      = [0-9]+
```

The [two unavailable forms](#251-commands) also count as commands during parsing. A required operand consumes the next argument, even `--help`. The optional operand of `--verify` consumes only a listed bundle name. Otherwise the parser selects `smoke` and reads the next argument separately. Leading zeros in decimal numbers are valid. Signs, decimal points, prefixes and digit separators are invalid.

**First error.** PHAROS prints one line, `E-CFG <rule> argv#<n> - = -: <text>`, without echoing path values. Arguments start at 1. Position 0 means there is no command to point to. A malformed UTF-16 argument on Windows gives `E-CFG CLI_VALUE` before token matching, at the first bad position.

| Check in order | Rule and position |
|---|---|
| 1. Scan from left to right. Stop at the first unknown token or operand error. | `E-CFG CLI_UNKNOWN_OPTION` at an unrecognized argument, including `--name=value` or a stray word. `E-CFG CLI_VALUE` at a command or option missing its operand, at `--list` for an invalid kind, or at the value for an invalid or out-of-range number. |
| 2. Count commands on a nonempty line. | `E-CFG CLI_COMMANDS` at 0 for options alone or at the second command, including a repeat. |
| 3. Check repetitions in argument order. | `E-CFG CLI_DUPLICATE` at the first disallowed repeat. |
| 4. Check the [option table](#252-options) in argument order. | `E-CFG CLI_NOT_APPLICABLE` at the first option unavailable for this command. |
| 5. Check required options in table order. | `E-CFG CLI_REQUIRED` at the command if `--out` is missing. |

For example, an invalid number takes precedence over a second command. In `pharos.exe --help --version --seed -1` the scan reaches `-1` at position 4 and reports `E-CFG CLI_VALUE argv#4`. With `1` instead, the scan succeeds and the command count gives `E-CFG CLI_COMMANDS argv#2`.

**File checks.** An option can fail after the argument checks. For example, the parser accepts `--set bad`, but configuration resolution reports `E-CFG CFG_PATH` at `--set#1`. When [`--validate` reads a campaign file](10_scenarios.md#reading-validate), `--seed` gives `E-CFG CLI_NOT_APPLICABLE` at the option.

### 2.5.4 What defines a run

The resolved configuration, master seed $`M`$ and run index $`r`$ fix the result of an `OK` run with deterministic plug-ins ([EQ-03-001](03_execution_semantics.md#eq-03-001)). This holds for the same executable, platform and [floating-point environment](03_execution_semantics.md#eq-03-022). Compatible plug-in API versions alone do not establish equal [result hashes](03_execution_semantics.md#inf-hash-v2).

### 2.5.5 GUI Start and `--verify` bundles

**GUI launch.** [**Start run**](13_gui.md#alg-13-4) passes the saved scenario, master seed and run index to the same [`run_one`](#alg-2-3) as `--run`. It runs on the engine thread in mode `GUI` with a [run observer](#262-guiengine-boundary-the-observer) that feeds the display. [EQ-13-006](13_gui.md#eq-13-006) gives the run folder and [CH13 13.1.6](13_gui.md#1316-gui-and-batch-equivalence) the conditions for equal results.

**Verification.** The [verification runner](../../src/app/verify.cpp) reads its reference files relative to the [package folder](#245-run-assembler-and-execution-entry-point). A *vector* supplies test cases and expected values. A *golden* supplies the identity and expected hashes of a reference run.

| Bundle | Checks |
|---|---|
| `smoke` | Run [TV-ARC-001](#tv-arc-001) (full configuration hash), [TV-ARC-002](#tv-arc-002) (registry hash) and [TV-EXE-006](03_execution_semantics.md#tv-exe-006) (record framing and hashing). Compare the deployed `registry/` copy with the embedded hash by [EQ-02-001](#eq-02-001) and check the executable's compiler options by [EQ-02-010](#eq-02-010). For the goldens, compare only the result hash of `SCN-ARC-SINGLE` and `SCN-BLAIR-T1`. |
| `vectors` | Visit regular `TV-*.toml` files directly in [`tests/vectors/`](../../tests/vectors/README.md). A missing directory gives a `FAIL` row for `tests/vectors`. |
| `golden` | Check both smoke scenarios, `SCN-VV-OVERLOAD`, `SCN-VV-VARIANTS` and every additional scenario folder directly under `tests/golden/`. Compare the major version and digest of all five streams and the result hash. |
| `all` | Run `smoke`, `vectors` and `golden` in that order. Each golden runs at most once. The report keeps one row per ID and kind with the last verdict. |

**Vector verdict.** A vector gives `NOT-RUN` if `pharos.exe` has no runner for it, it requires the test executable or its file is missing. A load failure or the first failing case gives `FAIL`. A `PASS` row reports how many statistical checks (`STAT`), if any, it did not judge.

**Golden verdict.** A named golden without a folder gives `SKIP`. [Section 14.7.1](14_verification_validation.md#1471-golden-set) lists the scenarios and what is compared. The [release package](../user_guide.md#the-command-line) and the public source tree contain no golden folders. To add a reference run, put two files in `tests/golden/<id>/`. Both are required even for `smoke`.

- `golden.toml` gives `scn_id` equal to the folder name, and integers `master_seed` and `run_index` in the [command-line ranges](#252-options). The four named scenarios require index 0.
- `hashes.csv` starts with `stream,major,sha256` and has one row each for `truth`, `timeline`, `meas`, `track`, `eval` and `result` in any order. Copy the decimal major versions and digests from `results.streams` in the [reference manifest](12_logs_manifest.md#1271-fields). For `result` leave `major` empty and use `results.result_hash`.

PHAROS lowercases the ID, replaces hyphens with underscores and appends `.toml`. It searches `scenarios/` first and then `tests/scenarios/`. It runs the first matching regular file with the recorded master seed and run index. Both `--allow-unknown-keys` and `--overwrite` are off. The run must give `OK` and the same scenario ID. PHAROS compares the selected rows as exact strings. Any difference or failure, including an inaccessible folder, gives `FAIL` with the reason.

**Output.** Without `--out`, PHAROS reserves `verify_tmp/` in the package folder only when at least one selected golden has a folder. An existing entry gives `E-CFG OUTPUT_EXISTS` and any other creation failure gives `E-IO OUTPUT_ROOT`. After the checks PHAROS attempts to remove the folder and its runs.

With `--out` the runs stay under the specified root. Before printing verdicts, PHAROS ensures the root exists and writes `verify.csv` with header `id,kind,status,detail`. A cell containing a comma, double quote or line feed goes in double quotes, with each internal double quote doubled. A directory or write failure gives `E-IO OUTPUT_ROOT` or `E-IO VERIFY_WRITE` and exit code 1.

Rows are sorted by ID bytes. The `kind` field is `vector`, `registry`, `options` or `golden`. Standard output gives `<status> <id> <kind>: <detail>` per row, then `summary rows=<n> pass=<n> fail=<n> not_run=<n> skip=<n>`. Only `FAIL` makes the report fail, so exit code 0 can include `SKIP` and `NOT-RUN`.

### 2.5.6 `--version` output

The 14 lines identify the program and build in the same terms as the [run manifest](12_logs_manifest.md#1271-fields). Each line is `key=value` followed by a line feed, including the last. Strings are unquoted. `plugin_api` is the host's `<major>.<minor>`. A missing tag gives an empty value, and `tool.code.dirty` uses `true` or `false`. The keys occur in this order.

```text
tool.name
tool.spec_version
tool.code.tag
tool.code.commit
tool.code.dirty
build.config
build.msc_full_ver
build.windows_sdk
build.crt_link
build.compile_options
plugin_api
registry.hash
registry.n_entries
env.fma3_enable_ret
```

### 2.5.7 Main procedure

Startup checks the embedded data and hashes the executable before reporting an argument error. A failed startup check prints its diagnostic on standard error and returns 1.

<a id="alg-2-4"></a>
**Algorithm 2.4 MAIN** ([entry point](../../src/app/main.cpp), [command processing](../../src/app/cli.cpp))

1. On Windows the first statement of `wmain` calls `_set_FMA3_enable(0)` to [disable fused multiply-add](#2106-startup-environment). A nonzero return gives `E-RES FMA3_DISABLE`.
2. Windows startup requests UTF-8 console output and plain line feeds, installs the [interrupt handler](#266-interrupt-signals) and converts the arguments from UTF-16 to UTF-8. Step 6 reports the first failed conversion.
3. Load and check the [embedded registry](#282-embedding-and-registry-hash), then load the configuration schema. Failures give `E-RES REGISTRY_EMBEDDED <path>: <detail>` or `E-RES SCHEMA_EMBEDDED <detail>`.
4. Compare the [model bindings](#283-code-bindings) and [registered plug-ins](#27a2-metadataregistry-agreement) with the registry. Each problem gives one line `E-RES SELF_CHECK <detail>`.
5. Compute the SHA-256 of the executable for `build.exe_sha256`. A failure gives `E-IO EXE_READ`.
6. Report any failed argument conversion and return 2. Otherwise apply the [argument checks](#253-grammar-and-validation) and execute the command. `--run` and `--campaign` prepare the output root before reading inputs.
7. With no arguments and a GUI entry point, detach from the console if this process is its only user. Supply the GUI services with the registry, schema, plug-in table, package folder, specification version, executable hash and floating-point startup result. The GUI reads its [session file](13_gui.md#1362-gui-session-file-not-simulation-configuration), opens the window, initializes graphics, loads the font and shows **Setup** in state [`EMPTY`](13_gui.md#133a1-states). Window, graphics and font failures give `E-RES WINDOW_CREATE`, `E-RES D3D11_DEVICE` and `E-RES GUI_FONTS`, respectively.

An exception that reaches `main_procedure` gives `E-RES UNHANDLED_EXCEPTION <type>` and exit code 1. The type is `unknown` for an exception outside `std::exception`.

### 2.5.8 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-017"></a>REQ-ARC-017 | The parser shall reject invalid [grammar](#253-grammar-and-validation) with `E-CFG` and the first applicable rule. | All 24 invalid cases of TV-ARC-010 give the expected rule and exit 2 without creating a folder. All four valid cases parse. | [test_grammar.cpp](../../tests/unit/cli/test_grammar.cpp) `[cli][tv][TV-ARC-010]` and [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` |
| <a id="req-arc-018"></a>REQ-ARC-018 | `--version` shall report the [ordered fields](#256---version-output) with values matching the executable's run manifest. | Exactly 14 lines in order and an exact match for each value. | [test_commands.cpp](../../tests/unit/cli/test_commands.cpp) `[cli][version]` and [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` |
| <a id="req-arc-019"></a>REQ-ARC-019 | The first statement of `wmain` on Windows shall call `_set_FMA3_enable(0)`. | Source inspection finds the call first and the nonzero branch reports `E-RES FMA3_DISABLE` and returns 1. | [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe][REQ-EXE-021]` |

## 2.6 Threading

### 2.6.1 Thread model

**One thread executes a whole run.** A campaign can run several simulations at once. In the GUI, a separate thread draws the views while the simulation runs.

| Thread | Work |
|---|---|
| Command-line main thread | Executes each run of `--run` and `--verify`. In a campaign it prepares the plan, waits for the workers and aggregates. |
| Campaign worker | Executes one run at a time, each in its own folder. |
| GUI main thread, the *render thread* | Handles input, draws the views and collects results from the other GUI threads. |
| Engine thread, one per live run | Executes [`run_one`](#alg-2-3) with the GUI run observer. |
| GUI workers | Check the edited scenario, compute metrics for display, check recordings for playback and find runs to compare. |
| Replay worker and comparison workers, one per side | Each builds the run constants and an index from its run folder. |
| Windows console handler thread | Handles [interrupts](#266-interrupt-signals). |

The engine thread sends copies of the run state to the render thread as [snapshots](#263-snapshot-triple-buffer). The render thread sends [commands](#264-command-queue) back. A separate channel carries the outcome even if the engine never published a snapshot. On [completion](13_gui.md#133b10-delivering-engine-events), the render thread polls once more for the latest snapshot before it joins the engine thread and reads the outcome.

### 2.6.2 GUI–engine boundary: the observer

**Watching a run can delay or stop it, but leaves the result of an `OK` run unchanged.** The engine takes the next simulated time from its event queue. The [run observer](13_gui.md#1313-engine-connection-run-observer) gets a read-only view valid only during the call. At a control point its only answers are `CONTINUE` and `STOP_USER`, so pacing and stepping leave the event order and inputs unchanged.

To check this, compare `result_hash` in `DONE` for two `OK` runs under the [same conditions](13_gui.md#1316-gui-and-batch-equivalence), one in the GUI and one with `--run`. The [public tests](../validation.md#repeatability-and-paper-results) compare three scenarios and also cover a [display that waits until `DONE`](#req-arc-020) before reading a snapshot. [REQ-GUI-004](13_gui.md#req-gui-004) checks the random draws and stream digests as well.

<a id="alg-2-5a"></a>
**Algorithm 2.5a OBSERVER_CALL_POINTS**

The engine calls the run observer at the points specified in [Algorithm 13.1](13_gui.md#alg-13-1), which also gives the GUI response to each call.

### 2.6.3 Snapshot triple buffer

The engine thread needs space to write while the render thread holds a complete snapshot for drawing. A third buffer, the **middle** buffer, lets the engine thread publish another snapshot without taking the one on display or waiting for the reader.

The engine thread fills buffer $`w`$, the render thread displays buffer $`g`$ and one shared byte $`\varsigma=m+4\phi`$ holds the middle buffer index $`m`$ and a flag $`\phi`$ that is 1 while the snapshot there is unread.

<a id="eq-02-004"></a>
**EQ-02-004 Snapshot exchange** [D]

```math
\begin{aligned}
\mathrm{publish}:&\quad (\varsigma,w)\gets(w+4,\ \varsigma\bmod 4)\\
\mathrm{take}\ (\phi=1):&\quad (\varsigma,g)\gets(g,\ \varsigma\bmod 4)
\end{aligned}
```

At each exchange boundary, the three indices are a permutation of 0, 1 and 2. Initially $`(w,m,\phi,g)=(0,1,0,2)`$. Each line of [EQ-02-004](#eq-02-004) swaps the shared byte in one indivisible operation, an atomic exchange with acquire and release ordering. The old byte supplies the new private index.

<a id="alg-2-5b"></a>
**Algorithm 2.5b Triple buffer** ([`TripleBuffer`](../../src/gui/snapshot_buffer.hpp))

1. **Publish.** The engine fills `back()` at $`w`$ and calls `publish()`. The exchange sets the flag and gives the engine the old middle buffer for its next write.
2. **Read.** The render thread calls `acquire_latest`. It polls the flag with an acquire load. If set, it exchanges its front buffer for the current middle buffer and clears the flag. If clear, the reader keeps its front buffer. The call returns the front pointer and sets `fresh` to indicate whether the exchange took place. With no publication yet, the initial front holds no run data.

The pointer remains valid for reading until the next successful exchange by the reader or destruction of the buffer. The writer releases a completed snapshot before the reader can acquire it and can reuse a displayed buffer only after the reader releases it. If the engine publishes between the poll and the exchange, the exchange returns the newer snapshot. **A read can skip publications, but it cannot return a partial snapshot or go backward.** [D]

For example, two publications before a read deliver only the second value. From the initial state, publishing 1 gives $`(1,0,1,2)`$ and publishing 2 gives $`(0,1,1,2)`$. The read takes buffer 1, returns 2 and leaves $`(0,2,0,1)`$. Another read without a publication returns 2 with `fresh` false. These are the opening steps of [TV-ARC-004](../../tests/pilot_gui/triple_buffer_tests.cpp).

### 2.6.4 Command queue

Commands travel from the render thread to the engine in first-in, first-out order. The [command channel](../../src/gui/command_queue.hpp) has one producer and one consumer. Its capacity has no configuration key.

| Quantity | Value | Purpose |
|---|---:|---|
| Command capacity | 256 commands | Buffer input until the engine drains the queue. |

The engine thread drains the [commands](13_gui.md#1324-run-controls-run-control) before each instant, at step callbacks and when it wakes. If the queue is full, the render thread waits for space and retries.

A command can arrive just as the engine thread starts to wait during a pause or for pacing. To avoid losing the wake-up, the sender takes and releases the wait mutex after adding the command, then signals. The engine thread checks the queue again under the same mutex before waiting.

### 2.6.5 Campaign worker pool

The [campaign driver](../../src/app/campaign.cpp) distributes whole runs among workers. A campaign can have a [second stage](10_scenarios.md#1084-two-stage-seed-expansion-eq-10-022) with more runs for undecided cells. Before the workers of each stage start, the main thread decides which runs to [reuse](12_logs_manifest.md#1214-resume).

The pool size is the smaller of the [thread limit](#252-options) and the number of pending runs, with a minimum of one worker. The campaign manifest and each new run manifest record the limit in `env.threads`. Each worker takes the next pending run in plan order and executes it with its own copy of the cell configuration and no observer.

After joining all workers, the main thread [checks for worker failures, missing folders and unstarted runs](10_scenarios.md#1086-execution-and-resumption). Any of these prevents aggregation. Otherwise the main thread reads all runs in [plan order](03_execution_semantics.md#392-campaign-threading-model), so the order in which workers finish cannot change the [aggregate tables](#req-arc-021). Errors in [aggregation](12_logs_manifest.md#12104-aggregation-rules) are [process failures](#eq-02-003).

### 2.6.6 Interrupt signals

On Windows, the effect of the first Ctrl+C or Ctrl+Break depends on the command. The [console handler](../../src/app/platform/platform_win32.cpp) counts both signals together for the process.

| Command | Effect of the first signal |
|---|---|
| `--run` | Finish the run and use its ordinary [exit code](#eq-02-003). |
| `--campaign` | Each worker finishes its current run and checks for the signal before it takes another. The same command later [resumes](12_logs_manifest.md#1214-resume) the campaign. |
| GUI | A live run continues. Use **Stop run...** to stop it. |
| Other available commands after successful parsing | A signal that arrives before the command starts gives exit code 5, and the command does not run. During the command it ends the process immediately with code 5. |

If an interrupt leaves runs unstarted after the [worker checks](10_scenarios.md#1086-execution-and-resumption), the campaign writes `<n> planned runs were not started (interrupt)` to standard error and returns 5 without aggregation. An interrupt observed between the stages leaves the first-stage files in place and gives `<n> planned stage-2 runs were not started (interrupt)` and exit code 5. Here `<n>` counts all runs of the second stage. If no runs remain to start, the usual [exit decision](#eq-02-003) applies.

**A second signal ends the process immediately with exit code 5.** It can leave a working folder for [recovery](12_logs_manifest.md#1211-paths) or [resume](12_logs_manifest.md#1214-resume). Neither signal produces `ABORT_USER`.

### 2.6.7 No mutable state shared between runs

Whether runs use the same worker or different workers, each owns its simulation state and each policy must satisfy the [determinism contract](03_execution_semantics.md#373-plugin-determinism-contract-and-violation-detection). [Section 2.4.6](#246-ownership-and-lifetime) lists the mutable values that outlive a run. None of them enters a result.

### 2.6.8 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-020"></a>REQ-ARC-020 | The engine shall publish snapshots by [EQ-02-004](#eq-02-004) without waiting for the render thread to read them. | All 13 steps of TV-ARC-004 match. In 10,000,000 publications there are zero collisions, torn reads or decreases and the reader gets the last value. With the first poll held until `DONE`, one snapshot arrives and the result hash and five stream digests match `--run`. | [triple_buffer_tests.cpp](../../tests/pilot_gui/triple_buffer_tests.cpp) `[pilot][gui_skeleton][TV-ARC-004]` and `[pilot][gui_skeleton][stress]`, [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-020]` |
| <a id="req-arc-021"></a>REQ-ARC-021 | The [worker pool](#265-campaign-worker-pool) shall execute each simulation on one thread and parallelize only whole runs. | With worker limits of 1 and 4 the five [aggregate tables](12_logs_manifest.md#12101-directory-layout), campaign hash and manifest digest match exactly. | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
| <a id="req-arc-022"></a>REQ-ARC-022 | A campaign worker shall finish its current run and take no more when it observes the [first interrupt](#266-interrupt-signals). | With 3 workers and an interrupt after 5 completions, exit 5 without aggregation or a campaign manifest. After resume with 2 workers, the five aggregate tables, campaign hash, manifest digest and 10 result hashes in each of 2 cells match the uninterrupted case. | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]`, [test_console.cpp](../../tests/unit/platform/test_console.cpp) `[platform][signal]` for signal handling |

## 2.7 Plug-in host

A scheduling policy runs inside the simulator as one or more plug-ins. The **plug-in host** is the part of the host that calls them. It limits what a plug-in can read and checks [actions](../../src/control/plugin_host/actions.cpp) before applying them. A refusal leaves the requested change unapplied. Other successful actions in the same call stand.

Each plug-in owns one or more of the [three layers](#212-radar-control-software-boundary) of scheduling decisions.

### 2.7.1 Organization

The plug-in host connects the [public interface](../../include/pharos/plugin_api.hpp) to the tracker, resource manager and event queue. A plug-in reads estimates and jobs through a [context](../../src/control/plugin_host/contexts.cpp) valid for one call. The [truth boundary](08_resource_management.md#87-truth-barrier-and-the-oracle-exception) excludes true target positions from both the context and configuration checks.

**Three orders serve different purposes.** The build sorts the registrations, a run numbers its plug-in objects and each event has its own order of calls.

| Order | How the plug-in host uses it |
|---|---|
| [Registration table](#27a1-static-registration) | The build sorts all registered IDs by byte value. Startup checks and `--list plugins` follow this order. |
| [Plug-in index](08_resource_management.md#862-policy-combinations-and-names) | The plug-in host numbers selected objects from zero by lowest owned layer, L1 before L2 before L3. Initialization, finalization and the manifest's `plugins` array use this order. |
| [Notification order](08_resource_management.md#86a2-hooks-and-timing) | Each event has a default layer order. An explicit `policy.order` specifies the object order, preserving the layer order within each object. The L3 admission call still comes first on confirmation. Indices stay fixed. |

**Interface selection.** The plug-in host calls `IPlugin::policy()` once per run object to select [one interface per layer or a single `IPolicy`](08_resource_management.md#861-layers) for all its layers. The same run can use both forms. [Notification rules](08_resource_management.md#86a2-hooks-and-timing) determine which hooks receive each event. Dispatch is independent of subscriptions.

Before requesting a look, a policy can [preview its cost](08_resource_management.md#look-preview) without reserving beam time.

### 2.7.2 Lifecycle

A registration lasts for the process. A run object holds the policy state for one run. Because startup and the [GUI editor](../../src/gui/editor/policy_model.cpp) can also create temporary objects for inspection, the factory and `meta()` must work before `init` and without side effects.

<a id="alg-2-6"></a>
**Algorithm 2.6 PLUGIN_LIFECYCLE**

1. **Check at startup.** PHAROS compares a temporary object of each registered plug-in with the [registry](#27a2-metadataregistry-agreement) and destroys it.
2. **Check the selection.** Configuration [stage S2](10_scenarios.md#1015-resolution-stages) checks IDs, [API versions](#27a3-version-rules), layer ownership and notification order. Layer L1 needs exactly one owner and layers L2 and L3 at most one each. If supplied, `policy.order` must list each selected ID exactly once. The [static checks](08_resource_management.md#865-determinism-registration-and-versions) (`S2_CALL`) use `requires_may_change_of` and `validate_of` before S2 sorts `policy.plugins` by lowest owned layer. If S2, S3 or the check of the module settings rejects the run, PHAROS creates no run objects.
3. **Construct.** During [run assembly](#alg-2-3), PHAROS calls `requires_may_change_of` again for the check after `init`. The plug-in host calls each selected factory once in [plug-in index order](#271-organization), copies the metadata and connects the interfaces. A failed factory or a mismatch with the registration gives `E-RES PLUGIN_META`.
4. **Initialize.** At 0 µs, before the first event, the plug-in host calls `init` in index order with the resolved parameters and checks the [metadata](08_resource_management.md#865-determinism-registration-and-versions) again. Only objects that pass enter the [manifest](12_logs_manifest.md#1272-model-items-and-plugins).
5. **Decide.** Hooks and [dispatch functions](08_resource_management.md#mdl-rrm-dispatch-v1) run one at a time on the thread executing the run. A nonfinite dispatch key gives `E-NUM NONFINITE`. An ineligible job ID from `select_next` gives `E-PLG PLUGIN_SELECT` on any timeline. Returning no job when jobs are eligible gives the same error under `WORK-CONSERVING`, the only timeline available.
6. **Finish.** At normal [run end](12_logs_manifest.md#alg-12-1b), after all tracks have ended, the plug-in host calls `finalize` in index order. It records the counter totals once all calls succeed. A stop skips the remaining work of this step.
7. **Release the objects.** Once the [run context](#246-ownership-and-lifetime) is complete, the plug-in host keeps the run objects until after output finalization, even if the run stops. A failure during construction destroys them at once.

The [call guard](08_resource_management.md#86b-errors) covers `init`, hooks, dispatch functions and `finalize`. Factories, metadata reads and interface accessors run outside it. Hook arguments describe the event, while [context reads](08_resource_management.md#864-types-and-c-declarations) reflect the state at the time of the read. A plug-in copies borrowed data it needs after the call.

**Parameter access.** The [read-only views](08_resource_management.md#864-types-and-c-declarations) last for one call. `ParamSet` takes relative keys and supplies the declared dwell count through `class_dwells`. Only `validate_of` also receives `ResolvedConfigView`, which takes full paths within the [readable sections](08_resource_management.md#87-truth-barrier-and-the-oracle-exception). In both views `class_names()` lists the [track classes of the run](10_scenarios.md#1025-track_classclass) in byte order.

### 2.7.3 Determinism contract and enforcement

A policy must repeat its decisions for the same inputs and calls. The plug-in host enforces part of the [determinism contract](03_execution_semantics.md#373-plugin-determinism-contract-and-violation-detection) by creating fresh objects, restricting reads, supplying separate [random streams](#274-plug-in-randomness) and checking floating-point controls at each guarded call. The [build](#231-code-boundaries) restricts which headers a plug-in can include. The author must keep clocks, files, the environment, worker threads and shared mutable state from influencing decisions.

### 2.7.4 Plug-in randomness

A plug-in can draw another random number without advancing any other stream. Each `ctx.rng(index)` returns a new [stream](../../include/pharos/rng.hpp) by value. Repeating the index on the same object restarts the sequence. To continue it across calls, the plug-in retains the returned stream.

The [run service](../../src/app/rng_service.hpp) derives the stream key $`K`$ by [EQ-03-012](03_execution_semantics.md#eq-03-012) from master seed $`M`$, run index $`r`$, purpose 6 (`PLUGIN`), the stream entity given by the object's lowest owned layer (L1 = 0, L2 = 1, L3 = 2) and the supplied unsigned 64-bit index. It transforms that key before giving the stream to the plug-in.

<a id="eq-02-011"></a>
**EQ-02-011 Initial state of a plug-in stream** [A] because a word drawn directly from a stream starting at $`K`$ could reveal other stream keys, including the receiver noise key ([TV-ARC-013](#tv-arc-013), ADR-0203)

```math
K_{plg}=\mathrm{LE64}^{-1}\!\left(
  \left[\mathrm{SHA256}\!\left(\texttt{PHAROS-PLUGIN-RNG}\,\Vert\,\mathrm{LE64}(K)\right)\right]_{0..7}
\right).
```

Here $`\mathrm{LE64}`$ writes eight little-endian bytes and its inverse reads them. The [hash input](../../src/core/rng/plugin_key.cpp) joins 17 ASCII bytes without a terminator to the eight bytes of $`K`$. The first eight digest bytes give $`K_{plg}`$. The stream advances from that state by [EQ-03-013](03_execution_semantics.md#eq-03-013).

**Pairing across policies.** The stream entity depends on the lowest owned layer. For example, a plug-in that owns only layer L3 has entity 2 whether or not a separate plug-in owns layer L2. With the same master seed, run index and stream index it gets the same words at the same draw positions [D].

**Accounting.** The run keeps a ledger per [purpose](03_execution_semantics.md#361-purpose-codes). Each new stream adds one to `streams` even for a repeated index. Each `next()` adds one to `draws`, including inside distributions. Moves and destruction add nothing. The [manifest](12_logs_manifest.md#1271-fields) combines all plug-ins under purpose 6 in `rng.draws` and omits unused purposes. Scenario generation is outside the ledger.

For each initialized object, [`plugins[].uses_rng`](12_logs_manifest.md#1272-model-items-and-plugins) is true if the plug-in declared random use or requested a stream, even if it drew no words. Thus a declaration alone can set the flag without creating a ledger entry.

### 2.7.5 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-023"></a>REQ-ARC-023 | The plug-in host shall create fresh objects through the selected factories for each run that reaches construction. | One run object per selected plug-in, none on S3 rejection. | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` counts one EDF object for an accepted run and none on S3 rejection once the first run has stored the policy name. [test_self_check.cpp](../../tests/unit/cli/test_self_check.cpp) `[cli][selfcheck]` distinguishes startup and run constructions. |
| <a id="req-arc-049"></a>REQ-ARC-049 | The plug-in host shall start plug-in streams at $`K_{plg}`$ of [EQ-02-011](#eq-02-011). | Bitwise agreement on $`K`$, $`K_{plg}`$ and the first two raw words in all three [TV-ARC-013](#tv-arc-013) cases. | [test_plugin_key.cpp](../../tests/unit/base/test_plugin_key.cpp) `[base][rng][TV-ARC-013]` checks the key and stream functions directly. |
| <a id="req-arc-024"></a>REQ-ARC-024 | Plug-in authors shall observe the [determinism contract](#273-determinism-contract-and-enforcement). | No prohibited dependencies in plug-in code. | [test_sources.cpp](../../tests/unit/plugins_l1/test_sources.cpp) `[sources]` and [test_meta.cpp](../../tests/unit/plugins_l2/test_meta.cpp) `[policies_l2][meta]` scan the sources of eight built-in policies for names such as `getenv` and `std::thread`. |

## 2.7a Registration and versioning: INF-PLUGINAPI-v1 build rules

A policy comes from the PHAROS checkout or from a **policy folder** outside it, supplied at build time. Both routes compile the policy into the executable under the same [`STATIC` interface](08_resource_management.md#inf-pluginapi-v1). Configuration selects among the registrations in that executable.

### 2.7a.1 Static registration

**One ID connects three inputs.** The author supplies a C++ factory that creates the plug-in, a CMake declaration that includes its sources and an algorithm registry entry that describes the policy. The same ALG ID must occur in all three.

| Input | Extension in the checkout | Extension in a policy folder |
|---|---|---|
| Source directory | `src/plugins/<name>/` | `<folder>/<name>/` |
| `sim_add_plugin` call | [ExtensionPolicies.cmake](../../cmake/ExtensionPolicies.cmake) | `<folder>/policies.cmake` |
| `[[entry]]` | [registry/alg.toml](../../registry/alg.toml) | `<folder>/registry.toml` |

The [build script](../../tools/build/build.ps1) takes a semicolon-separated list of policy folders in `-Policies`. Each build needs the complete list, even for an incremental build.

The default build registers ten plug-ins [D], the [nine built-in policies](09_scheduling_algorithms.md) and the example `ext_classfp`. Policies from policy folders come in addition.

**C++ registration.** One source file invokes [`SIM_REGISTER_PLUGIN`](../../include/pharos/plugin_api.hpp) once at global namespace scope with the literal ALG ID and the factory. The [registration rules](08_resource_management.md#865-determinism-registration-and-versions) define the factory and static functions. Without an accessible, unambiguous `validate_of` member the macro supplies a validator that reports nothing. `--list plugins` then shows `validate_of=no`.

**CMake declaration.** [`sim_add_plugin`](../../cmake/SimPlugins.cmake) takes `NAME`, `ALG_ID` and a nonempty list of `SOURCES`. Relative source paths start at `${SIM_PLUGIN_ROOT}/<name>/`, where the root is `src/plugins` or the policy folder. Absolute paths pass through unchanged.

| Input | Rule |
|---|---|
| `NAME` | Unique across the build. Match `^[a-z][a-z0-9_]*$`. This name supplies the directory name, object library `sim_plugin_<name>` and global symbol `sim_reg_<name>`. |
| `ALG_ID` | Unique across registrations. Match `^ALG-[A-Z0-9]+(-[A-Z0-9]+)*-v[1-9][0-9]{0,17}$`. CMake, the macro and the [registry](00_document_guide.md#061a-format-checks) require 1 to 18 version digits with no leading zero. |

The [object library](#213-library-targets-and-dependencies) compiles within the [plug-in code boundary](#231-code-boundaries) (`SIM_PLUGIN_TU`).

**Example.** The supplied `ALG-EXT-CLASSFP-v1` owns L2 and ranks jobs by weight. Its [class definition](../../src/plugins/ext_classfp/ext_classfp.cpp) supplies the metadata and dispatch function. The [policy guide](../policy_guide.md#a-complete-l2-policy) gives the complete source.

The factory is inside the plug-in's namespace. The macro follows at global scope.

```cpp
namespace ext_classfp {
std::unique_ptr<ClassFixedPriority> make() { return std::make_unique<ClassFixedPriority>(); }
}

SIM_REGISTER_PLUGIN("ALG-EXT-CLASSFP-v1", ext_classfp::make);
```

The declaration in `cmake/ExtensionPolicies.cmake` resolves the source to `src/plugins/ext_classfp/ext_classfp.cpp`.

```cmake
sim_add_plugin(NAME ext_classfp ALG_ID ALG-EXT-CLASSFP-v1 SOURCES ext_classfp.cpp)
```

The entry in [`registry/alg.toml`](../../registry/alg.toml) completes the registration. Its ID, layers, variant and any parameter declarations must agree with the [metadata](#27a2-metadataregistry-agreement). For an active algorithm, `used_if` must be `plugin <ALG ID>`. The excerpt shows the [fields](#281-registry-file-format) that connect the example to the code.

```toml
[[entry]]
id = "ALG-EXT-CLASSFP-v1"
area = "ALG"
status = "ACTIVE"
default_variant = "STANDARD"
used_if = "plugin ALG-EXT-CLASSFP-v1"
layers = ["L2"]
```

**What the build generates.** [CMake](../../cmake/gen_plugin_table.cmake) sorts registrations by ALG ID in byte order. The generated table references each registration symbol, so the linker keeps every registered plug-in. [`sim::app::registration_table()`](../../src/app/plugin_table.hpp) returns a read-only view of this table for the life of the process.

[Algorithm 2.7](#alg-2-7) combines the registry entries and checks that every registered ID has an algorithm entry. In a policy folder each entry also needs a registration. The [manifest](12_logs_manifest.md#1271-fields) identifies every compiled policy folder, even if the run uses none of its policies.

**Build failures.** The [policy guide](../policy_guide.md#when-something-fails) gives remedies for common failures. These additional messages or fragments identify errors in the folder list or registration.

| Message or fragment | Cause |
|---|---|
| `-Policies: supply a folder on each side of every semicolon.` | A nonempty folder list has an empty component. |
| `unknown arguments` or `no SOURCES.` | `sim_add_plugin` received an unknown argument or no source files. |
| `is not a lower-case folder name` | `NAME` violates the naming rule. |
| `must match ALG-` or `exceeds the 18-digit version limit` | The CMake ID is malformed or its version is too long. |
| `invalid ALG ID` | The C++ literal fails the ID syntax check. |
| `<id> is no ALG entry of the registry` | The registered ID lacks an algorithm entry. |
| `plugin API MAJOR differs from the host API MAJOR` | The policy requires a different [major version](#27a3-version-rules). |
| Unresolved reference to `sim_reg_<name>` | The global registration is missing, for example because the macro is inside a namespace. |

### 2.7a.2 Metadata–registry agreement

The [startup check](../../src/app/cli.cpp) verifies that the registry describes the policies in this executable. Before processing any command, PHAROS reports each failure on standard error with the prefix `E-RES SELF_CHECK ` and exits with code 1 if any check fails.

**Table check (condition 1).** The registered IDs must increase strictly in byte order. Each must have an `ACTIVE` algorithm entry in the registry.

**Object checks (conditions 2 through 7).** For each registration with an active algorithm entry, PHAROS calls the factory once in table order and reads `meta()` and `policy()` without calling `init`. After the common prefix, each diagnostic begins with `plug-in <id>: `. A null factory result (`the factory returned no object`) or an [exception](08_resource_management.md#865-determinism-registration-and-versions) ends the checks for that registration.

| Condition | Agreement required | Diagnostic after the prefixes |
|---|---|---|
| 2 | The ID and API version equal the registered values. | `meta().alg_id is <actual>` and `meta().api_required differs from the registration` can both occur. |
| 3 | The declared variant belongs to the entry. | `meta().variant <variant> is no variant of the entry` |
| 4 | The parameter list matches the [canonical declarations](08_resource_management.md#864-types-and-c-declarations) byte for byte in order. | `a registry parameter key is not under alg.<prefix>` if conversion fails. Otherwise the first unequal element or, if only the lengths differ, both lengths. |
| 5 | The layer mask is nonempty and equals the entry's mask. | `meta().layers differs from the registry layers` |
| 6 | `requires_may_change_of` reads only available parameters and returns the declared mask. Its `ParamSet` contains only `PLUGIN` parameters with registry defaults and no classes. | `requires_may_change_of read <key>, which is absent, undeclared or has another type` for the first violation and `requires_may_change_of(registry defaults) differs from meta().requires_may_change` for a different mask. |
| 7 | Every byte of `admission_release_rule` lies in `0x20` through `0x7E` and the length is at most 200 bytes. | `admission_release_rule is not printable ASCII of at most 200 bytes` |

**Naming before a run.** The check retains each plug-in's short name, layers and use of `IPolicy` to form [`run.policy_name`](08_resource_management.md#862-policy-combinations-and-names). A run rejected at stage S3 can therefore name its policy in the manifest even though it has no run objects.

### 2.7a.3 Version rules

The host API version is **1.1**, reported by `--version` and recorded as `plugin_api` in the [manifest](12_logs_manifest.md#1271-fields). It comes from `SIM_PLUGIN_API_MAJOR` and `SIM_PLUGIN_API_MINOR` in the [public header](../../include/pharos/plugin_api.hpp). The suffix of an ALG ID gives the algorithm version.

The registration macro requires an equal major version at compile time. S2 rejects a selected plug-in if its required minor version exceeds the host minor version. For example, requirements 1.0 and 1.1 pass on this host. A requirement of 1.2 permits registration but selecting that plug-in gives `E-CFG CFG_PLUGIN` with `<id>: requires plugin API 1.2, host is 1.1`.

API 1.1 provides defaults for the dwell queries `dwell_max_us` and `dwell_us_at` and the [look previews](08_resource_management.md#look-preview) `preview` and `preview_update` so a 1.0 implementation of a view or context can inherit them. A policy that uses any of these queries [declares](../policy_guide.md#construction-validation-and-lifetime) `kApiRequired{1, 1}`. Source compatibility does not guarantee equal [result hashes](03_execution_semantics.md#eq-03-001) across PHAROS versions.

### 2.7a.5 External contribution workflow

The [policy guide](../policy_guide.md#registering-and-configuring-a-policy) describes how to register and [test a policy](../policy_guide.md#testing-and-fair-evaluation). Extension IDs begin with `ALG-EXT-`. `new_policy.ps1` creates the three inputs from the [template](../../src/plugins/_template/) or an example, in the checkout or in a [policy folder](../policy_guide.md#keep-a-policy-in-a-folder-of-its-own). `try_policy.ps1` builds the policy and compares it with the baseline.

**[TV-ARC-006](#tv-arc-006) Registration validation.** With host 1.1, cases 1 and 2 accept API 1.0 and 1.1. In case 3 the extension registers but selecting it fails because it requires 1.2. Cases 4 through 7 fail at build time for a different major version, a duplicate ID, a missing registry entry and a malformed ID, respectively.

### 2.7a.6 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-025"></a>REQ-ARC-025 | The registration table shall be constant-initialized, sorted by ALG ID byte order and free of duplicates. | `constinit` on the table, strictly increasing IDs in `--list plugins` and rejection of a repeated ID. | [gen_table_check.cmake](../../tests/unit/plugin_route/gen_table_check.cmake) `pu_plugin_table_gen` and `pu_plugin_table_duplicate` check generation and duplication. [test_commands.cpp](../../tests/unit/cli/test_commands.cpp) `[cli][list]` checks listing order. |
| <a id="req-arc-026"></a>REQ-ARC-026 | At startup the program shall check the [table and metadata](#27a2-metadataregistry-agreement) and exit with code 1 on failure. | Expected diagnostic fragments for violations of conditions 1 through 7. Exit 1 if the executable reports startup check failures. | [test_self_check.cpp](../../tests/unit/cli/test_self_check.cpp) `[cli][selfcheck]` checks diagnostics with substitute registrations, including a refused default key, a tab in the admission rule, exceptions and MXCSR restoration. [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` checks the exit code if the build has a mismatch. |

## 2.8 Model registry and configuration resolution

<a id="inf-registry-v1"></a>
### INF-REGISTRY-v1 Model-registry format, embedding, hashing, and code binding

The **registry** lists every model, algorithm and infrastructure item in PHAROS under a versioned ID. The executable carries a copy so each result can name the items and settings that produced it.

1. An [area file](#281-registry-file-format) defines the item, its variants (choices of behavior) and its parameters.
2. The build [checks and embeds](#282-embedding-and-registry-hash) the registry with its hash, and embeds the schemas separately.
3. Startup [matches items to code](#283-code-bindings). The [resolver](#285-configuration-resolution) selects the items and settings for a run.
4. The [writer](#287-manifest-writer) records the registry hash and selections in `manifest.json`. The [model card](#288-model-card-generator) summarizes that file.

### 2.8.1 Registry file format

An area file groups related items under `registry/<area>.toml`, using the lowercase [area code](00_document_guide.md#061-common-rules). The only top-level fields are one `[meta]` table and an optional array of `[[entry]]` tables. Variants and parameters belong to the preceding entry.

In the Type column, `[]` marks an array. The [build](../../tools/regtool/fields.cpp) checks field names and types, [identifiers](00_document_guide.md#061a-format-checks) and [citations](00_document_guide.md#011-citations). The Required column includes the [Python registry checks](../../tools/registry/README.md#commands), which require at least one variant per entry and a `class` for each variant.

**File header `[meta]`**

| Field | Type | Required | Meaning |
|---|---|---|---|
| `kind` | string | Yes | `REGISTRY` for an area file. |
| `format_version` | string | Yes | Two decimal integers separated by a dot, without leading zeros, as in `"1.0"`. |
| `area` | string | Area files only | Uppercase code shared by all entries in the file. |

The supplied registry contains only area files. A `MODEL-DATA` file, as in [TV-ARC-002](#tv-arc-002), belongs under `registry/data/` and omits `area`.

**Item `[[entry]]`**

A model belongs to the area in its ID and an algorithm to `ALG`. For infrastructure, the defining chapter determines the area. The pairs are [CH00](00_document_guide.md)–`DOC`, [CH02](#20-overview)–`ARC`, [CH03](03_execution_semantics.md)–`EXE`, [CH08](08_resource_management.md)–`RRM`, [CH10](10_scenarios.md)–`SCN`, [CH12](12_logs_manifest.md)–`LOG`, [CH13](13_gui.md)–`GUI`, [CH14](14_verification_validation.md)–`VV` and [CH15](15_experiment_protocol.md)–`EXP`.

| Field | Type | Required | Meaning |
|---|---|---|---|
| `id` | string | Yes | Unique across the registry, with prefix `MDL-`, `ALG-` or `INF-`. |
| `version` | integer | Yes | Positive suffix after `-v` in `id`, at most 18 digits without leading zeros. |
| `title` | string | Yes | Item title. |
| `area` | string | Yes | Same as `meta.area`. |
| `chapter` | string | Yes | Defining document ID. An `ALG-EXT-` extension may use `EXT` for its own README. |
| `role` | string | Yes | Function in the simulator, one of `WORLD`, `CONTROL`, `PLAN`, `EVAL` and `INF`. |
| `result_impact` | string | Yes | `RESULT` can affect results, `ORACLE` supplies a test reference and `NONE` leaves results unchanged. |
| `status` | string | Yes | Only `ACTIVE` items are selectable. The other values are `DEFERRED` and `DEPRECATED`. |
| `default_variant` | string | Yes | Variant used in the absence of a selection, subject to the [resolved-file rule](10_scenarios.md#1016-variant-selection-exploratory-flags-and-purpose). A nonempty name must occur in this entry. |
| `used_if` | string | Exactly for `ACTIVE` | [Condition for use](10_scenarios.md#1016a-used-items-and-active-keys). For an active algorithm the exact form is `plugin <id>` with its own ID. |
| `layers` | string[] | Exactly for `ALG` | One or more [policy layers](08_resource_management.md#861-layers) from `L1`, `L2` and `L3`. |
| `basis` | string | Yes | [Evidence type](00_document_guide.md#010-evidence-tags-and-evidence-types) for the default, one of `SOURCE`, `DERIVED`, `CORRECTED` and `DESIGN`. |
| `deviation` | string[] | Yes | Deviation IDs for the item across its variants. |
| `adr` | string[] | Yes | Decision IDs. Only `ALG-EXT-` entries may also use `EXT:<label>`. |
| `citations` | string[] | Yes | Bibliography keys with optional locators. The [registry verifier](../../tools/registry/README.md#what-the-verifier-checks) requires a citation or decision for each active item. |
| `domain`, `approx` | string each | Yes | Domain of use and handling of limits, then approximations and omitted effects. |
| `numeric` | string[] | Yes | [Numerical methods](03_execution_semantics.md#inf-num-v1) or equation IDs specifying the calculation, or `["NONE"]`. |
| `rng` | table[] | Yes | Random draws, empty when unused. |
| `validation` | table | Yes | Test vector and test IDs. |
| `code`, `equations` | string[] each | Yes | Implementation paths and equation IDs, respectively. |
| `variant` | table[] | Yes | One or more variants. |
| `param` | table[] | No | Parameters declared by this item. |

**Random draws (`rng` elements)**

| Field | Type | Required | Meaning |
|---|---|---|---|
| `purpose` | integer | Yes | [Purpose code](03_execution_semantics.md#361-purpose-codes) of the random stream. |
| `entity`, `index`, `draws` | string each | Yes | Entity, sample index and description of the draws. |

**Checks (`validation`)**

| Field | Type | Required | Meaning |
|---|---|---|---|
| `tv`, `tst` | string[] each | Yes | IDs beginning with `TV-` and `TST-`, respectively. Either list can be empty. |

**Variant `[[entry.variant]]`**

| Field | Type | Required | Meaning |
|---|---|---|---|
| `name` | string | Yes | Variant name, unique within its item. |
| `implemented` | boolean | Yes | Whether this build provides the variant. |
| `class` | string | Yes | `STANDARD`, `VALIDATION` or `EXPERIMENTAL` for [run classification](10_scenarios.md#1016-variant-selection-exploratory-flags-and-purpose). |
| `source` | string | No | Citations or decisions. Only extensions may use `EXT:<label>`. |
| `tag` | string | Yes | [Evidence tag](00_document_guide.md#010-evidence-tags-and-evidence-types). |
| `tags` | string[] | No | Tags for mixed evidence. The weakest tag supplies `tag`. |

**Parameter `[[entry.param]]`**

Each key has one declaration, even when several items read it. The registry uses `key` where the [configuration schema](10_scenarios.md#1017-schema-definition-and-file) uses `path` and writes `<class>` in place of `*` for a track class name. The two formats share 20 fields.

The required fields are `key`, `item`, `variants`, `scope`, `files`, `type`, `unit`, `range`, `layer`, `since` and `doc`. The first ID in `item` names the containing entry, and an extension may use `EXT` for `doc`. The optional `hash` defaults to `true`.

Only `CLASS` scope allows `class_values`. Each row gives a `class` and `range` and replaces the [default and requirement rules](../../tools/registry/README.md#owner-fields) for that class. Without a `default` in the row, the class needs an explicit value.

Registry defaults must match the declared type, including the type of each array element. For `float64` the file must use a float such as `1.0`.

These six fields describe the parameter in the registry alone.

| Field | Type | Required | Meaning |
|---|---|---|---|
| `symbol`, `meaning_en` | string each | No | Symbol in equations and English description. |
| `source`, `tags` | string, string[] | No | Same forms as for a variant. |
| `tag` | string | With `default`, `default_if` or `tags` | Scalar evidence tag, the weakest listed when evidence is mixed. |
| `card` | boolean | No | Marks the key for the model card. Defaults to `false`. |

A plug-in's keys start with `alg.` and the [prefix derived from its ID](08_resource_management.md#864-types-and-c-declarations).

**Example [D].** The complete `MDL-RAD-DWELL-v1` entry in [rad.toml](../../registry/rad.toml) shows how variant selection changes the active keys. Both variants use `radar.dwell_time_us` (default 1,000 µs, declared range 1 to 1,000,000 µs, `hash = true`), `radar.max_dwells_per_look` and `radar.min_set_interval_us`.

The default `BY-RANGE` treats `radar.dwell_time_us` as the minimum. Only this variant uses `radar.dwell_step_us`, `radar.dwell_max_us` and `radar.dwell_margin_m`. With a 500 µs step and a 2,000 µs maximum, the defaults give [three lengths](06_radar_sensor_model.md#eq-06-092) of 1,000, 1,500 and 2,000 µs. `BLAIR` fixes every dwell at `radar.dwell_time_us`.

### 2.8.2 Embedding and registry hash

Simulation reads only the embedded registry. Changing a definition requires a rebuild.

<a id="alg-2-7"></a>
**Algorithm 2.7 REGISTRY_BUILD**

1. **Choose the input.** By default the build reads `registry/` and `schemas/` from the checkout. With [policy folders](#27a1-static-registration) it uses a private copy, appends their entries to `registry/alg.toml` in folder order and regenerates the configuration schema.
2. **Collect the files.** The registry file set $`\mathcal F`$ contains every `.toml` file under `registry/` except those under `registry/status/`. The schema inputs are the `.toml` and `.json` files directly under [`schemas/`](../../schemas/).
3. **Check the definitions.** The [build tool](../../tools/regtool/regtool.cpp) checks [fields](#281-registry-file-format), references and conditions. The registry and configuration schema must agree on which shared parameter fields are present and on their values in canonical JSON. The build requires `config.schema.toml` and compiles each JSON schema within the [supported subset](#287-manifest-writer). Any finding stops the build.
4. **Embed the data.** The build generates two source files for [`pu_registry`](../../cmake/units/registry.cmake). One holds the canonical bytes of [EQ-02-001](#eq-02-001), their hash and the entry count. The other holds the original schema bytes.
5. **Check registrations.** Every [registered policy](../../cmake/SimPlugins.cmake) must have an algorithm entry.

**Conditions.** The build checks [condition syntax](10_scenarios.md#1016a-used-items-and-active-keys), item IDs, variant names and the settings named in `key` comparisons. For an enumeration the comparison value must belong to that enumeration. The `used_if` of a setting named in a `key` comparison must itself be free of `key` comparisons. If it has no `used_if`, the restriction applies to every item that reads the setting.

The [registry tools](../../tools/registry/README.md#commands) derive the configuration schema from the registry and [structure declarations](../../schemas/structure.toml).

<a id="eq-02-001"></a>
**EQ-02-001 Registry hash** [D]

```math
H_{reg}=\mathrm{SHA256}\Bigl(\mathrm{UTF8}\Bigl(\mathrm{JCS}\bigl(
\{\,\mathrm{path}(f):J_{\mathrm{TOML}}(\mathcal T(f))\,\}_{f\in\mathcal F}
\bigr)\Bigr)\Bigr).
```

Here $`\mathcal F`$ is the registry file set in step 2. Each member name $`\mathrm{path}(f)`$ starts with `registry/` and uses `/` separators relative to the selected tree. Its value is the [JSON mapping](10_scenarios.md#eq-10-002) $`J_{\mathrm{TOML}}`$ of the parsed TOML tree $`\mathcal T(f)`$. The JSON Canonicalization Scheme (JCS) gives the text to encode as UTF-8.

The hash includes unused entries but excludes schemas and the contents of source files named in `code`. Array order matters, while comments and table key order have no effect. For example, the integer `1000` maps to the string `"1000"` while the real `1000.0` maps to a JSON number [D].

At startup PHAROS [checks the embedded bytes](../../src/core/registry/registry.cpp) against $`H_{reg}`$, reads the typed entries and checks their count. A failure stops the program at step 3 of [Algorithm 2.4](#alg-2-4).

[`--verify smoke`](#255-gui-start-and---verify-bundles) also recomputes $`H_{reg}`$ from `registry/` in the package folder. A missing or unreadable registry or a hash mismatch gives a failed `EQ-02-001` row and exit code 4.

### 2.8.3 Code bindings

A **binding** maps an item ID and variant name to a function that sets component options. The `code` field locates the source for readers.

| Item | How it reaches the code |
|---|---|
| `MDL`, or `INF` with more than one variant | The [binding table](../../src/app/bindings/model_bindings.cpp) contains exactly one row per implemented variant of each active item of these kinds, and no other rows. |
| `INF` with one variant | No binding is needed. |
| `ALG` | The [registration table](#27a1-static-registration) supplies the factory and has its own [startup checks](#27a2-metadataregistry-agreement). |

The [startup check](../../src/core/registry/bindings.cpp) requires strictly increasing byte order by ID, then variant. A missing, extra, duplicate or out-of-order binding gives `E-RES SELF_CHECK` with the ID and variant.

The [staging list](../../tools/registry/staging.toml) names the implemented variants of active built-in items except single-variant infrastructure. A [test](../../tests/unit/registry/test_embedded.cpp) compares the list with the registry, so update both together.

[Run assembly](../../src/app/unit_config.cpp) visits [used items](10_scenarios.md#1016a-used-items-and-active-keys) in ID order and calls `ModelBinding::apply` for each required binding on the run's `UnitConfigs`. A failed lookup gives `E-CFG CFG_MODEL_ID`.

For example, `MDL-RAD-MULTITGT-v1:OWN-ECHO` selects the sensor's echo rule and sets the tracker's `own_echo` option. The default `SUPERPOSE-ALL` clears it. Both `MDL-RAD-DWELL-v1` bindings leave the options unchanged because the [scenario environment](../../src/world/scenario/env.cpp) already holds the dwell rule.

### 2.8.5 Configuration resolution

PHAROS resolves the inputs into one set of values before generating targets. The [five configuration layers](10_scenarios.md#1014-resolution-order-eq-10-001) determine which declarations take precedence. For the master seed $`M`$ and run index $`r`$, `--seed` and `--run-index` override the scenario values.

The [resolver](../../src/core/config/resolve.hpp) returns the sorted validation findings for [stages S0 through S2](10_scenarios.md#1015-resolution-stages) and, in the absence of `E-CFG` errors, the resolved configuration. In S2 it selects the [used items](10_scenarios.md#1016a-used-items-and-active-keys) $`U`$ for the manifest's [model records](12_logs_manifest.md#1272-model-items-and-plugins). Only `ACTIVE` entries with `result_impact` other than `ORACLE` qualify. The resolver selects qualifying entries whose `used_if` holds. A [resolved input](10_scenarios.md#1018-writing-resolved-files-in-canonical-form) can also retain an earlier selection when target expansion removes the declarations that selected it.

### 2.8.6 Configuration hashes

The **full configuration hash** identifies `config.resolved`. Both the [canonical TOML writer](10_scenarios.md#1018-writing-resolved-files-in-canonical-form) and manifest use the `CONFIG` tree $`\mathcal C`$ with `meta.resolution = "CONFIG"` and `meta.generator` set to the resolved-file version.

<a id="eq-02-002"></a>
**EQ-02-002 Full configuration hash** [D]

```math
h_{cfg}=\mathrm{SHA256}\bigl(\mathrm{UTF8}(\mathrm{JCS}(J_{\mathrm{TOML}}(\mathcal C)))\bigr).
```

The encoding follows [EQ-02-001](#eq-02-001). In [TV-ARC-001](#tv-arc-001) the decimal strings distinguish seeds $`2^{53}`$ and $`2^{53}+1`$. [CH10 10.1.9](10_scenarios.md#1019-configuration-and-scenario-hashes-eq-10-002--eq-10-004) explains which hash to compare for each question and what it covers.

**Example [D].** The same result can have two different full configuration hashes. Run [`SCN-ARC-SINGLE`](../../scenarios/scn_arc_single.toml) with its seed of 1,101, run index 0 and two overrides, `run.end_us=2000000` and `target[t1].arc.turns=[]`. Rerun each resolved file on the same build and platform without overrides.

Both files reproduce the scenario and result hashes. Only `config.resolved.toml` reproduces the full configuration hash. The `FULL` input, `scenario.resolved.toml`, already contains individual targets and supplies `meta.resolved_from`.

### 2.8.7 Manifest writer

The manifest identifies the program, inputs and outcome of a run. [`RunManifest`](../../src/app/run_manifest.hpp) collects the [fields](12_logs_manifest.md#1271-fields) as they become available, and the [record bus](../../src/log/log_sink.cpp) calls the writer during [finalization](12_logs_manifest.md#alg-12-1).

<a id="alg-2-8"></a>
**Algorithm 2.8 MANIFEST_BUILD**

1. **Before opening the working folder**, `RunManifest` records the run identity, program revision, build settings, executable hash, registry identity and initial environment.
2. **Before the floating-point start check**, it takes the validation findings and, for an accepted configuration, the input file hashes, resolved settings and their hashes, models and flags. After a successful check on an accepted configuration, it adds the policy name and detection thresholds.
3. **After scenario resolution**, it updates the flags and findings. Once the scenario and module settings pass validation, it takes the scenario hash, load estimate and target groups from the resolved scenario. Each resolved file enters the manifest after a successful write.
4. **During execution**, [truth samples](../../src/log/envelope.cpp) set the range, bearing and elevation limits before the record bus filters rows by recording level.
5. **At completion or a stop**, the run context, if available, supplies records for [initialized plug-ins](12_logs_manifest.md#1272-model-items-and-plugins), admission counts and random draw counts. A run observer can supply GUI pacing measurements.
6. **After closing the CSV files**, the record bus passes the status, stop, result hashes, effective recording level and CSV file statistics to the writer. The writer samples the end time and elapsed seconds.
7. **Before writing**, PHAROS derives the [exploratory reasons](12_logs_manifest.md#alg-12-3), computes the [manifest digest](12_logs_manifest.md#eq-12-004) and [checks the manifest](12_logs_manifest.md#1276-json-schema).

After a rejection or stop, the [outcome and the last stage reached](12_logs_manifest.md#1275-write-timing-and-contents-by-status) determine which values remain and which take defaults.

**First failure.** Any scalar that cannot be [written as JSON](12_logs_manifest.md#1223-json) becomes null and counts as a failure, ahead of every schema error. Performance samples are the exception. For each `env.perf` name the writer keeps the first finite value, taking run samples before observer samples.

The [diagnostic manifest](12_logs_manifest.md#1276-json-schema) records the path of the first failure as a JSON Pointer. The returned stop and the `--run` diagnostic for a published run use `MANIFEST_SCHEMA: <path>` for the same pointer.

**Schema checks.** The [schema checker](../../src/core/serial/schema.hpp) accepts Boolean schemas and the keywords below. An unsupported keyword, a malformed value or an unresolved reference stops the build.

| Use | Keywords |
|---|---|
| Identification and definitions | `$schema`, `$id`, `title`, `description`, `$defs`, `$ref` (only `#/$defs/<name>` in the same document) |
| Values | `type` (one name or an array), `const`, `enum`, `oneOf`, `pattern`, `minLength`, `minimum`, `maximum` |
| Objects | `properties`, `required`, `additionalProperties`, `propertyNames` |
| Arrays | `items`, `minItems`, `maxItems`, `uniqueItems` |

To locate the first failure, the checker visits a referenced schema before the referring one. It tests each schema's keywords in the order below before visiting object members in written order or array elements by index. A `propertyNames` failure points to the member.

`type` → `const` → `enum` → `pattern` → `minLength` → `minimum` → `maximum` → `required` → `propertyNames` → `minItems` → `maxItems` → `uniqueItems` → `oneOf`

Patterns allow printable ASCII literals, anchors, positive character sets and ranges, groups, alternatives and the quantifiers `?`, `*`, `+`, `{m}` and `{m,n}`. A backslash escapes a literal dot (`\.`). Only `?` can quantify a group that matches the empty string. A string containing U+0000 through U+001F fails every pattern [A] so the C++ and Python checks agree on a final newline (ADR-0123). Otherwise an unanchored pattern can match a substring.

**Record of INF-REGISTRY-v1** ([registry](../../registry/arc.toml))

| Field | Specification |
|---|---|
| Variants | `EMBEDDED` (default, sole variant) |
| Domain and errors | TOML 1.0 excluding dates, times, infinities and NaNs. |
| Code | [Build tool](../../tools/regtool/), [registry](../../src/core/registry/), [serialization](../../src/core/serial/) |
| Tests | [TV-ARC-002](#tv-arc-002) and [TV-ARC-011](#tv-arc-011) |

### 2.8.8 Model-card generator

The [model card](../../src/log/model_card.cpp) summarizes the run manifest. For a non-rejected run with a valid manifest, the record bus writes `model_card.md`. [`--model-card <run_dir>`](#251-commands) regenerates it and `model_card.tex` under the [output lock](12_logs_manifest.md#1291-generation-rules).

### 2.8.9 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-028"></a>REQ-ARC-028 | Simulation shall use only the embedded registry hashed by [EQ-02-001](#eq-02-001). `--verify smoke` shall fail for a missing or mismatched copy. | Four exact hash matches. Exit 4 for a missing folder. | [test_registry_hash.cpp](../../tests/unit/registry/test_registry_hash.cpp) `[registry][TV-ARC-002]` and [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[cli][verify]` |
| <a id="req-arc-029"></a>REQ-ARC-029 | There shall be exactly one binding per [eligible variant](#283-code-bindings) and no others. | Zero findings for the required table. Reject missing, duplicate, unsorted, unknown, unimplemented and ineligible rows. | [test_embedded.cpp](../../tests/unit/registry/test_embedded.cpp) `[registry][bindings]` and [test_bindings.cpp](../../tests/unit/app/test_bindings.cpp) `[app][bindings]` |
| <a id="req-arc-047"></a>REQ-ARC-047 | S2 shall determine $`U`$ from [use conditions](10_scenarios.md#1016a-used-items-and-active-keys) before target generation. | All 32 condition verdicts agree in both evaluators. | [Registry test](../../tests/unit/registry/test_cond.cpp) `[registry][TV-ARC-011]` and [configuration test](../../tests/unit/config/test_cond.cpp) `[config][cond][TV-ARC-011]` |
| <a id="req-arc-030"></a>REQ-ARC-030 | Under [EQ-03-001](03_execution_semantics.md#eq-03-001), rerunning an `OK` run from `config.resolved.toml` with its original seed and run index and no overrides shall reproduce its result hash. | Rereading `config.resolved.toml` preserves the bytes and cell hash in four scenarios and in a case with validation warnings. The test also compares the full configuration hashes for the four scenarios. In two fixed-dwell cases, rerunning either resolved file without the `MDL-RAD-DWELL-v1` selection reproduces the reference result hash. | [test_files.cpp](../../tests/unit/config/test_files.cpp) `[config][files][TST-SCN-007]`, `[config][files]` and [test_dwell_runs.cpp](../../tests/unit/app/test_dwell_runs.cpp) `[app][dwell_runs]` |
| <a id="req-arc-031"></a>REQ-ARC-031 | PHAROS shall take configuration values only from the [five layers and run identity inputs](#285-configuration-resolution). | With the same inputs and files, changes to environment variables or working directory leave both configuration and result hashes unchanged under [EQ-03-001](03_execution_semantics.md#eq-03-001). | Not tested in the public suite. |
| <a id="req-arc-032"></a>REQ-ARC-032 | The manifest shall use [EQ-02-002](#eq-02-002) for `config.hash`. | Exact matches for the C++ inputs of [TV-ARC-001](#tv-arc-001) cases A, A2, B, C and the first [TV-LOG-002](12_logs_manifest.md#tv-log-002) row. In D, converting integers to reals makes the two seed representations identical. | [test_hash.cpp](../../tests/unit/config/test_hash.cpp) `[config][hash][TV-ARC-001]` and [test_toml.cpp](../../tests/unit/serial/test_toml.cpp) `[serial][TV-ARC-001]` |
| <a id="req-arc-033"></a>REQ-ARC-033 | The manifest schema checker shall agree on the reference cases with [`jsonschema` 4.23.0](../../tests/unit/serial/data/gen_schema_crosscheck.py) using the same pattern precheck. | All 240 variants of the run and campaign samples agree, with 35 accepted. | [test_schema_crosscheck.cpp](../../tests/unit/serial/test_schema_crosscheck.cpp) `[serial][schema]` |

## 2.9 MATLAB integration and module choices

PHAROS builds, runs and executes its test suite without MATLAB. MATLAB provides independent reference calculations for the [radar tests](../validation.md#reference-calculation-against-matlab) and a separate [tracking filter comparison](../validation.md#tracking-filter).

### 2.9.1 Module choices

All simulation modules use C++. The [radar tests](../../tests/unit/radar/test_matlab_oracle.cpp) include [compiled reference values](../../tests/unit/radar/tv_rad_matlab_data.hpp). The [tracker replay](../../tools/exp/tracker_replay.m) feeds recorded measurements to MATLAB's interacting multiple model filter, keeping the observation schedule fixed.

### 2.9.2 Recorded basis for the decision

The timing and distribution rationale for the module choices has no public text.

### 2.9.3 Oracle catalogue

The inventory of reference functions has no public text.

### 2.9.4 Convention differences

The replay converts between the conventions of PHAROS and MATLAB's filter when preparing measurements and scoring the estimates.

| Quantity | Conversion |
|---|---|
| Filter input | The filter uses seconds, degrees and meters. Its azimuth is 90° minus bearing in degrees, wrapped to $`[-180^\circ,180^\circ)`$, so the angular cross-covariance changes sign. A detection with `domain_warn = 1` supplies only range and its variance to an initialized filter and cannot start one. |
| Filter output | Scoring starts at confirmation and uses the recorded truth time. If that time follows the last update, the replay predicts a copy of the filter. The permutation `[1 3 5 2 4 6]` puts position before velocity in the state and on both covariance axes. |

### 2.9.5 Oracle workflow

<a id="alg-2-9"></a>
**Algorithm 2.9 ORACLE_CROSSCHECK** covers reference table generation and verification and has no public procedure.

### 2.9.6 Repository rules

The rules for storing reference tables and generation scripts have no public text.

### 2.9.7 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-035"></a>REQ-ARC-035 | Building, testing and running PHAROS shall require no MATLAB installation. | With [Catch2 installed](../../tools/build/README.md#catch2-once-per-clone), the [tagged build](../../tools/build/README.md#build) and `pharos.exe --verify all` both exit with code 0 without MATLAB. | Not tested in the public suite. |
| <a id="req-arc-036"></a>REQ-ARC-036 | The metadata check for [Algorithm 2.9](#alg-2-9) has no public procedure. | — | Not tested in the public suite. |
| <a id="req-arc-037"></a>REQ-ARC-037 | The repository and distribution shall exclude example and data files supplied by MathWorks and code generated by MATLAB Coder. | Zero such files in either tree. | Not tested in the public suite. |

## 2.10 Build, dependencies, repository layout, and distribution

The Windows build combines the selected C++ sources, policies and model definitions into `bin/pharos.exe`. In a source build the build folder serves as the [package folder](#245-run-assembler-and-execution-entry-point).

The [build instructions](../../README.md#build-and-test-from-source) cover a full build and the [build guide](../../tools/build/README.md#build) explains how to select part of the project.

### 2.10.1 Tools and reference toolset

The reference build for result hashes uses the Microsoft C++ compiler (MSVC) for Windows x64 in Release mode. A different compiler can produce a different result hash.

The [reference toolset](../../tools/build/README.md#toolchain) is Visual Studio 2022 with v143 14.44 (`cl` 19.44.35228), Windows Software Development Kit (SDK) 10.0.26100.0, CMake 3.31.6-msvc6 and Ninja 1.12.1.

[`build.ps1`](../../tools/build/build.ps1) prefers Visual Studio 2022, then the newest installation with x64 C++ tools. It opens the x64 developer shell and warns if the compiler version differs from 19.44.35228.

For the manifest field `build.windows_sdk`, CMake takes `CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION` if set, otherwise `WindowsSDKVersion` from the developer shell without trailing slashes, or `unknown` if that is empty.

The build needs [Catch2 3 for x64](../../tools/build/README.md#catch2-once-per-clone). The [registry checks](#21011-ci) and builds with [policy folders](#27a1-static-registration) require Python 3.11 or later.

### 2.10.2 CMake configuration

A **unit** groups sources, dependencies and tests. The build script selects the 48 units in [units.txt](../../tools/build/units.txt) unless `-Units` supplies another list. [CMake](../../CMakeLists.txt) processes the list in order, so dependencies come first.

Each [unit](../../cmake/PilotUnit.cmake) provides a library `pu_<name>`, subject to the [dependency rules](#213-library-targets-and-dependencies) for engine libraries. A `TESTS` declaration also creates an executable and a CTest entry named `pu_<name>_tests`.

The [radar](../../cmake/units/radar.cmake), [tracker](../../cmake/units/tracker.cmake), [`eval_core`, `scenario` and `runctx`](../../cmake/units/runctx.cmake) units also build separate libraries with `PHAROS_TEST_HOOKS` for tests ([hook builds](14_verification_validation.md#1412-test-levels)).

**Compiled data.** The executable includes the [registry and schemas](#alg-2-7), the [registration table](#27a1-static-registration) and the [build identity](#2104-non-ascii-path-workaround). The project version sets `kProgramVersion` (`1.1.0`). Independently, `PHAROS_SPEC_VERSION` sets `tool.spec_version` (default `1.0.0`).

The build takes the commit, tag and clean state from Git when both Git and `.git` are present. Otherwise it reads the commit and optional tag from `SOURCE_COMMIT`. A missing or invalid commit gives [`tool.code.commit`](12_logs_manifest.md#1271-fields) of 40 zeros.

**Programs and data.** A full build writes `pharos.exe` and two [development programs](../../tools/build/README.md#executables) to `bin/`. The [`cli` unit](../../cmake/units/cli.cmake) includes the GUI in `pharos.exe` only if `pu_gui_engine` and `pu_gui_shell_app` already exist when CMake reads the unit. Without GUI support, starting `pharos.exe` without arguments gives `E-CFG CLI_NO_GUI`.

All three programs depend on [`sim_stage`](../../cmake/SimStage.cmake). It creates `gui/` for settings and copies `registry/`, `schemas/`, `presets/`, `scenarios/`, `campaigns/`, `tests/vectors/`, `tests/scenarios/` and, if present, `tests/oracle/` and `tests/golden/` beside `bin/`. The registry and schemas come from the same input tree as in [Algorithm 2.7](#alg-2-7).

### 2.10.3 `CMakePresets.json`

The [Windows x64 presets](../../CMakePresets.json) use Ninja, `cl.exe` and the static C runtime (CRT). The build script defaults to `win-release`. The `win-debug` preset selects the debug runtime, while `win-ci` uses Release and treats compiler warnings as errors. [CH03 3.7.2](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64) lists the compiler options for each preset.

The script requires `-Tag` and builds and tests in `out/build/_units/<Tag>/<Preset>`.

### 2.10.4 Non-ASCII path workaround

The build supports non-ASCII names in the checkout path. The [build script](../../tools/build/build.ps1) calls CMake from the system drive root and passes the source and build paths as arguments. When the build folder lies inside the checkout, [`sim_regtool`](../../cmake/units/registry.cmake) receives relative paths. Tests can use [UTF-8 path literals](../../cmake/units/runctx.cmake) or [fixtures copied into the build folder](../../cmake/units/serial.cmake).

At run time [`path_from_utf8`](../../src/core/utf8_path.hpp) constructs file system paths from UTF-8 bytes for command arguments and campaign output.

The [build guide](../../tools/build/README.md#build) explains when to reuse a build folder and how to recreate it after moving the checkout.

**Build identity.** [BuildInfo.cmake](../../cmake/BuildInfo.cmake) also uses a relative source path for a build inside the checkout. It writes `generated/build_info.hpp` at configuration time and refreshes the source identity on each full build. The [`--version` output](#256---version-output) and the [run manifest](12_logs_manifest.md#1271-fields) report the revision and compiler settings. The manifest also records the executable hash in `build.exe_sha256`.

### 2.10.5 Compiler and linker options

The [build rules](../../cmake/SimCompileOptions.cmake) constrain how the compiler evaluates arithmetic. For example, [CH03 3.7.2](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64) requires two roundings for a product followed by an addition. Fusing the two operations would remove the first rounding.

| Choice | Reason [A] |
|---|---|
| Require `/fp:precise`. Exclude `/fp:fast`, `/fp:contract` and `/Qfast_transcendentals`. | Preserve the order of operations, separate roundings and the chosen math functions. |
| Exclude `/fp:strict` and `/fp:except`. | Use the [standard floating-point environment](#2106-startup-environment) with masked exceptions. |
| Exclude every token starting with `/arch:` or `/favor:`. | Keep the same processor target across x64 builds. |
| Exclude `/Qpar`, `/openmp`, `/openmp:llvm` and `/openmp:experimental`. | Keep the evaluation order of a sum independent of compiler parallelization. |
| Exclude `/GL`. | Limit inlining and constant folding across translation units, where compile-time and run-time results can differ. |
| Exclude `/MD` and `/MDd`. | Keep the CRT math code in the executable. |

**Recorded options.** [BuildInfo.cmake](../../cmake/BuildInfo.cmake) constructs the ordered list $`O`$ for `build.compile_options`. It maps every build type except `Debug` to `Release`.

1. Split `CMAKE_CXX_FLAGS` followed by `CMAKE_CXX_FLAGS_<CONFIG>` into tokens using Windows command-line rules, with `<CONFIG>` in uppercase. Append the CRT option for the configuration, `/MT` or `/MTd` for the supplied presets and `/MD` or `/MDd` for the dynamic runtime.
2. Ignore empty tokens and replace a leading `-` with `/`. Drop tokens beginning with `/D`, `/I`, `/external:I` or `/Qvec-report`. For an exact `/D`, `/I` or `/external:I`, also drop the next nonempty token, which holds the value.
3. Preserve order and repetitions. Join the retained tokens with single spaces for the recorded string.

<a id="eq-02-010"></a>
**EQ-02-010 Compiler option check** [D] ([TV-ARC-008](#tv-arc-008))

```math
\mathrm{valid}(O,\kappa)\iff
\mathcal O_{req}(\kappa)\subseteq O
\ \land\ O\cap\mathcal O_{forb}=\varnothing.
```

Here $`\kappa`$ is the build configuration. For membership tests, treat $`O`$ as a set of case-sensitive tokens. The forbidden set $`\mathcal O_{forb}`$ consists of the exclusions in the table. The required set $`\mathcal O_{req}(\kappa)`$ contains `/std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus` for both configurations, plus `/O2` and `/MT` for Release.

For example, take exactly the required Release tokens and replace `/MT` with `/MD`. The check reports both a missing `/MT` and a forbidden `/MD` [D].

A failed check stops configuration. [`--verify smoke`](../../src/app/verify.cpp) applies the same predicate to the stored option string.

### 2.10.6 Startup environment

The three [Windows programs](#2102-cmake-configuration) first call `_set_FMA3_enable(0)` to disable fused multiply-add in the CRT. Simulation threads must start with the [standard floating-point controls](03_execution_semantics.md#eq-03-022) and pass the [run-time checks](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64). [TST-ARC-021](#tst-arc-021) checks the controls on the main thread and a new thread [D].

### 2.10.7 Dependencies

The [version inventory](../../third_party/VERSIONS.md) identifies each library by commit and each font by file hash. [THIRD_PARTY_NOTICES](../../THIRD_PARTY_NOTICES) gives the versions and license texts.

| Component | Version | License | Use |
|---|---|---|---|
| Dear ImGui | 1.93.1 WIP, docking | MIT | GUI widgets, Win32 and Direct3D 11 backends |
| ImPlot | 1.2 WIP | MIT | GUI plots |
| toml++ | 3.4.0 | MIT | [TOML input](../../src/core/serial/toml_bridge.hpp) |
| Catch2 | 3.8.1 | BSL-1.0 | C++ tests |
| Noto Sans Regular | 2.015 | OFL-1.1 | Base screen font |
| Noto Sans KR Regular | 2.004-H2 | OFL-1.1 | Additional glyphs, including Hangul |

PHAROS supplies its own [JSON reader and writer](../../src/core/serial/json.hpp) and [SHA-256 implementation](../../src/core/hash/sha256.hpp).

### 2.10.8 Repository layout

The [source tree](../../README.md#source-tree) separates the simulation of targets from the policies that schedule jobs.

| Change | Where to look |
|---|---|
| Target generation or motion | [`src/world/scenario/`](../../cmake/units/scenario.cmake) resolves and generates scenarios. [`src/world/target/`](../../cmake/units/targets.cmake) implements target models, cues and `TargetSim`. |
| Scheduling policy | In `src/plugins/<name>/` the registered name must match the pattern `^[a-z][a-z0-9_]*$`. [`ext_classfp`](../../src/plugins/ext_classfp/README.md) is a registered example. [`_template`](../../src/plugins/_template/README.md) supplies starting files. |

File digests depend on the checked-out bytes, so the root [.gitattributes](../../.gitattributes) sets `* -text` to disable line-ending conversion.

### 2.10.9 Distribution

The [package](../../tools/build/README.md#run-bundle) contains `bin/pharos.exe`, the [staged data](#2102-cmake-configuration), `LICENSE`, `LICENSES/CC-BY-4.0.txt`, `THIRD_PARTY_NOTICES`, an empty `gui/` and `README.txt` generated from `--version`. The `-GuiSelfTest` option adds `bin/pharos_gui_engine.exe`. [Packaging](../../tools/build/bundle.ps1) fails if a staged data folder outside `tests/` is missing or the script finds the repository or user profile path in an executable.

The [package check](#tst-arc-023) runs `SCN-BLAIR-T1` in a temporary copy. With `-ExpectHash` it compares the result hash with the supplied prefix.

### 2.10.10 GUI fonts

The GUI needs no separate font files. The [resource script](../../cmake/units/gui_skeleton.cmake) embeds `pharos.ico` as icon 1, `NotoSans-Regular.ttf` as resource 101 and `NotoSansKR-Regular.ttf` as resource 102. [CH13 13.1.5](13_gui.md#1315-fonts-dpi-and-layout) gives the glyph selection order.

### 2.10.11 CI

For continuous integration (CI), CTest compares the embedded data with the build inputs and the published tables with their definitions in the checkout. The [registry unit](../../cmake/units/registry.cmake) registers the Python checks by default (`PILOT_REGISTRY_PY=ON`), including under [`win-ci`](#2103-cmakepresetsjson). They use the checkout even in a build with policy folders.

| CTest name | What it checks |
|---|---|
| [`pu_registry_tests`](../../tests/unit/registry/test_embedded.cpp) | Embedded schema paths and bytes match the build inputs. [Regeneration](../../tests/unit/registry/test_regtool_build.cpp) preserves the registry hash and leaves unchanged outputs untouched. |
| [`pu_registry_staging_tests`](../../tests/unit/registry/test_staging_runs.cpp) | Built-in registrations agree with the registry. All `.toml` files directly under `scenarios/` and all cells of the five supplied campaigns must [resolve](10_scenarios.md#1015-resolution-stages) without `E-CFG` errors. The test stops after S2 for cells at intermediate positions on an axis that varies a target group count. It runs through S3 for all others. |
| `pu_registry_gen_schema_check`, `pu_registry_verify_owners`, `pu_registry_check_spec`, `pu_registry_selftest` | [Python checks](../../tools/registry/README.md#commands) of the configuration schema, registry, published tables and tools themselves. |

### 2.10.12 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-arc-038"></a>REQ-ARC-038 | The build shall record the compiler and SDK versions and warn on a [reference compiler](#2101-tools-and-reference-toolset) mismatch. | `build.msc_full_ver` equals `_MSC_FULL_VER`, `build.windows_sdk` records the selected version or `unknown`, and the script warns on a version difference. | [test_build_info.cpp](../../tests/unit/manifest/test_build_info.cpp) `[manifest][build_info]` checks the compiler value. [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` compares both fields with `--version`. The warning is untested. |
| <a id="req-arc-039"></a>REQ-ARC-039 | Recorded compiler options shall satisfy [EQ-02-010](#eq-02-010). | All required tokens present and no forbidden token present. All six [TV-ARC-008](#tv-arc-008) cases give their expected decisions. | [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[cli][tv][TV-ARC-008]` and [BuildInfo.cmake](../../cmake/BuildInfo.cmake) `pu_manifest_build_info_options` |
| <a id="req-arc-040"></a>REQ-ARC-040 | The default Release build shall use local dependencies. | After [tool and Catch2 setup](#2101-tools-and-reference-toolset), `build.ps1` needs no downloads for the default unit list under a new `-Tag`. | Not tested in the public suite. |
| <a id="req-arc-041"></a>REQ-ARC-041 | The notices shall identify the [bundled dependencies](#2107-dependencies) and give their licenses. | All six listed components have a version and license text in [THIRD_PARTY_NOTICES](../../THIRD_PARTY_NOTICES). | Not tested in the public suite. |
| <a id="req-arc-042"></a>REQ-ARC-042 | The release package shall support a run from a separate folder. | `SCN-BLAIR-T1` validates and finishes with `status=OK` and the reference result hash when the full hash is supplied for comparison. Smoke verification passes the registry check. | [bundle_check.ps1](../../tools/build/bundle_check.ps1) [TST-ARC-023](#tst-arc-023) |
| <a id="req-arc-046"></a>REQ-ARC-046 | The repository shall disable line-ending conversion on checkout. | The [root rule](../../.gitattributes) unsets `text` for every path. | Not tested in the public suite. |

## 2.11 Performance budgets and instrumentation

<a id="inf-perf-v1"></a>
### INF-PERF-v1 Performance instrumentation

The [registry](../../registry/arc.toml) lists the performance probe as `DEFERRED` and unimplemented.

### 2.11.1 Look-processing cost model

<a id="eq-02-005"></a>
The per-look processing time estimate (EQ-02-005) has no public text.

### 2.11.2 Measured proxy kernels

The timing measurements for individual operations have no public text.

### 2.11.3 Component budgets

The processing time budgets by component have no public text.

### 2.11.4 Campaign wall time

<a id="eq-02-006"></a>
The campaign duration estimate (EQ-02-006) has no public text.

### 2.11.5 Run memory

<a id="eq-02-007"></a>
The per-run memory estimate (EQ-02-007) has no public text, but the [event queue](../../src/core/event_queue.hpp) checks its 64-byte item size at compile time.

### 2.11.6 Measurement method

<a id="eq-02-009"></a>
The probe quantile (EQ-02-009) has no public text, but [CH12 12.7.1](12_logs_manifest.md#1271-fields) defines elapsed seconds (`env.wall_s`) and four GUI pacing measurements (`env.perf`), and the [platform interface](../../src/app/platform/platform.hpp) reports the process peak working set in bytes.

### 2.11.7 Deferred requirements

<a id="req-arc-043"></a><a id="req-arc-044"></a><a id="req-arc-045"></a>
REQ-ARC-043 (result independence), REQ-ARC-044 (quantiles) and REQ-ARC-045 (per-run memory) belong to the deferred probe and have no public text.

## 2.12 Test vectors and test index

Four vector files test the architecture. In the package folder, `.\bin\pharos.exe --verify vectors` runs [TV-ARC-001](#tv-arc-001), [TV-ARC-002](#tv-arc-002) and [TV-ARC-003](#tv-arc-003). It reports `NOT-RUN` for [TV-ARC-005](#tv-arc-005). In a [source build](../../tools/build/README.md#tests), all four run from the checkout through [`pu_tv_pipeline_tests`](../../tests/unit/tv/test_tv_vectors.cpp) with the Catch2 tags `[TV][ARC]`.

The [validation report](../validation.md#summary-of-the-checks) covers the full suite, including checks outside the architecture.

### 2.12.1 Test vectors

The [vector generator](../../tools/python/ch02/tv_emit.py) writes the four TOML files. The other vectors are defined in the linked tests and scripts.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-arc-001"></a>TV-ARC-001 | Canonical JSON, byte count and full configuration hash for four inputs varying spelling, seed or numeric type. A fifth case shows how converting integers to binary64 makes adjacent seeds indistinguishable. The two C++ unit tests use a shorter input with different expected hashes. | Exact bytes, counts, equality and hashes | [TV-ARC-001.toml](../../tests/vectors/TV-ARC-001.toml) `[TV][ARC][engine]`, [test_hash.cpp](../../tests/unit/config/test_hash.cpp) `[config][hash][TV-ARC-001]`, [test_toml.cpp](../../tests/unit/serial/test_toml.cpp) `[serial][TV-ARC-001]` |
| <a id="tv-arc-002"></a>TV-ARC-002 | Canonical JSON, byte count and registry hash for two files, a change in spelling, a changed default and removal of one file. | Exact bytes, counts and hashes | [TV-ARC-002.toml](../../tests/vectors/TV-ARC-002.toml) `[TV][ARC][engine]`, [test_registry_hash.cpp](../../tests/unit/registry/test_registry_hash.cpp) `[registry][TV-ARC-002]`, [test_toml.cpp](../../tests/unit/serial/test_toml.cpp) `[serial][TV-ARC-002]` |
| <a id="tv-arc-003"></a>TV-ARC-003 | Exit code precedence for 13 combinations of command and run outcomes supplied to the exit code function. The CLI test also covers individual run statuses. | Exact integer | [TV-ARC-003.toml](../../tests/vectors/TV-ARC-003.toml) `[TV][ARC][engine]`, [test_exit_codes.cpp](../../tests/unit/cli/test_exit_codes.cpp) `[cli][tv][TV-ARC-003]`, [test_errors.cpp](../../tests/unit/kernel/test_errors.cpp) `[kernel][errors][TV-ARC-003]` |
| <a id="tv-arc-004"></a>TV-ARC-004 | Triple buffer indices, freshness and values read over 13 publish and acquire operations. | Exact states and values | [triple_buffer_tests.cpp](../../tests/pilot_gui/triple_buffer_tests.cpp) `[pilot][gui_skeleton][TV-ARC-004]` |
| <a id="tv-arc-005"></a>TV-ARC-005 | Acceptance of 21 boundary field names given the C++ type and unit. | Exact Boolean | [TV-ARC-005.toml](../../tests/vectors/TV-ARC-005.toml) `[TV][ARC][tests]`, [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[kernel][messages][TV-ARC-005]` |
| <a id="tv-arc-006"></a>TV-ARC-006 | The API 1.1 host accepts a 1.0 requirement and rejects 1.2. Other tests cover a missing registry entry, duplicate and malformed IDs and an incompatible major version. | Expected diagnostic text or pattern and configuration verdict | [test_regtool_fields.cpp](../../tests/unit/registry/test_regtool_fields.cpp) `[registry][regtool][TV-ARC-006]`, [gen_table_check.cmake](../../tests/unit/plugin_route/gen_table_check.cmake) `pu_plugin_table_duplicate`, [bad_alg_id.cpp](../../tests/unit/plugin_route/bad_alg_id.cpp) `pu_plugin_table_bad_alg_id`, [bad_api_major.cpp](../../tests/unit/plugin_route/bad_api_major.cpp) `pu_plugin_table_bad_api_major`, [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]` |
| <a id="tv-arc-007"></a>TV-ARC-007 | A model dependency graph, four added edges and a GUI include through an indirect dependency. The script computes violations and cycles on these six examples. | Printed lists, no automatic verdict | [tv_arc_set2.py](../../tools/python/ch02/tv_arc_set2.py) `TV-ARC-007` |
| <a id="tv-arc-008"></a>TV-ARC-008 | Six [option cases](#eq-02-010) covering Release, leading dashes, fast arithmetic, an architecture override, a dynamic runtime and Debug. CMake also checks a vectorizer report and separate option values. | Exact token sequences and lists of missing and forbidden options in CMake, selected strings and decisions in C++ | [BuildInfo.cmake](../../cmake/BuildInfo.cmake) `pu_manifest_build_info_options`, [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[cli][tv][TV-ARC-008]` |
| <a id="tv-arc-010"></a>TV-ARC-010 | Grammar verdicts for 24 invalid and four valid command lines. The invalid cases also exercise the command handler. | Exact rule, exit code 2, empty standard output and one diagnostic with the expected prefix on failure | [test_grammar.cpp](../../tests/unit/cli/test_grammar.cpp) `[cli][tv][TV-ARC-010]` |
| <a id="tv-arc-011"></a>TV-ARC-011 | Eight `used_if` conditions evaluated on four merged inputs in the registry and configuration tests. | 32 exact Booleans in each | [test_cond.cpp](../../tests/unit/registry/test_cond.cpp) `[registry][TV-ARC-011]`, [test_cond.cpp](../../tests/unit/config/test_cond.cpp) `[config][cond][TV-ARC-011]` |
| <a id="tv-arc-013"></a>TV-ARC-013 | Three plug-in stream keys and their first two outputs. A separate case checks the receiver noise key recovered from the first draw of an untransformed stream. | Bit for bit | [test_plugin_key.cpp](../../tests/unit/base/test_plugin_key.cpp) `[base][rng][TV-ARC-013]` |

<a id="tv-arc-009"></a>
TV-ARC-009 is a [scripted estimate](../../tools/python/ch02/tv_arc_set2.py) of the memory of one run. No public test checks the estimate.

### 2.12.2 Required tests

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-arc-001"></a>TST-ARC-001 | Direct and indirect includes of plug-in sources under `src/plugins/`, including the template. The scan skips if the source tree is inaccessible. [TV-ARC-007](#tv-arc-007) illustrates the dependency rule. | The registration source includes the API and no scanned dependency is a host header | [test_headers.cpp](../../tests/unit/services/test_headers.cpp) `[services][headers]` |
| <a id="tst-arc-002"></a>TST-ARC-002 | Inclusion of truth, measurement and evaluation record headers from control and plug-in translation units. Separate probes try a host header and relative access to the oracle header. | All six record probes fail with six firewall diagnostics in total. The other two match their compiler diagnostic patterns. | [firewall_check.cmake](../../tests/unit/records/firewall_check.cmake) `pu_records_firewall`, [rrm.cmake](../../cmake/units/rrm.cmake) `pu_plugin_include_host` and `pu_plugin_include_oracle` |
| <a id="tst-arc-003"></a>TST-ARC-003 | Forbidden truth identifiers in six named headers including `plugin_api.hpp` and `services.hpp`, and separately in `messages.hpp`. The source scans can skip if the files are inaccessible. | Zero matches | [test_headers.cpp](../../tests/unit/services/test_headers.cpp) `[services][headers]`, [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[kernel][messages][REQ-RAD-014]` |
| <a id="tst-arc-004"></a>TST-ARC-004 | [TV-ARC-005](#tv-arc-005), the listed message fields and additional type, suffix and unit cases in the vector harness. | Exact categories, suffixes and verdicts | [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[kernel][messages]`, [test_tv_harness.cpp](../../tests/unit/tv/test_tv_harness.cpp) `[TV][harness]` |
| <a id="tst-arc-005"></a>TST-ARC-005 | Call order with and without an observer. GUI and single-run results for `SCN-BLAIR-T1` (T1) and `SCN-ARC-SINGLE`. A separate test compares `SCN-ARC-SINGLE` as a campaign cell and a single run at the same run index. | Exact call traces and hash records in the interface test. Equal result hashes and resolved files for each pair. For GUI comparisons, equal stream digests, random draw counts and log bytes as well. | [test_wiring.cpp](../../tests/unit/services/test_wiring.cpp) `[services][wiring]`, [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-011]~[.]`, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app][folder]` |
| <a id="tst-arc-006"></a>TST-ARC-006 | [TV-ARC-003](#tv-arc-003), child processes receiving Ctrl+C or Ctrl+Break and a separate cooperative campaign interruption. | Exact exit codes, including 5 on the second signal or the first Ctrl+C with the counter preset to 1. The interrupted campaign exits with 5 before aggregation. | [test_exit_codes.cpp](../../tests/unit/cli/test_exit_codes.cpp) `[cli][tv][TV-ARC-003]`, [test_console.cpp](../../tests/unit/platform/test_console.cpp) `[platform][signal]`, [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
| <a id="tst-arc-007"></a>TST-ARC-007 | Injected stops and exceptions, finalization on an observer stop or numerical error, and warning filtering by recording level. | Exact status and stop fields, one finalization in the interface cases, expected warning rows and counts | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app][stop]`, [test_wiring.cpp](../../tests/unit/services/test_wiring.cpp) `[services][wiring]`, [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix]` |
| <a id="tst-arc-008"></a>TST-ARC-008 | [TV-ARC-010](#tv-arc-010) and the 24 invalid command lines passed to `pharos.exe`. | Same error checks as the vector, with the working folder left empty | [test_grammar.cpp](../../tests/unit/cli/test_grammar.cpp) `[cli][tv][TV-ARC-010]`, [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` |
| <a id="tst-arc-009"></a>TST-ARC-009 | `--version` key order and values against a T1 manifest. Source inspection checks the first call and failure branch in the [Windows entry points](#2106-startup-environment) of `pharos.exe` and `pharos_gui.exe`. | All 14 keys in order, exact text values and expected source lines or prefixes | [test_commands.cpp](../../tests/unit/cli/test_commands.cpp) `[cli][version]`, [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` |
| <a id="tst-arc-010"></a>TST-ARC-010 | [TV-ARC-004](#tv-arc-004) and two threads publishing and reading snapshots. | No slot collision, torn value or sequence decrease. Last publication received. | [triple_buffer_tests.cpp](../../tests/pilot_gui/triple_buffer_tests.cpp) `[pilot][gui_skeleton][stress]` |
| <a id="tst-arc-011"></a>TST-ARC-011 | GUI execution of T1 with the reader held until `DONE` exists. | One snapshot read, no lost look rows and the same comparisons with a single run as in [TST-ARC-005](#tst-arc-005) | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-ARC-020]` |
| <a id="tst-arc-012"></a>TST-ARC-012 | [TV-ARC-006](#tv-arc-006), generated registration order, rewriting the table only on change and startup checks of real and substitute plug-ins. | Exact generated text, unchanged timestamp for identical input, no errors for the built table and expected diagnostics for invalid metadata | [gen_table_check.cmake](../../tests/unit/plugin_route/gen_table_check.cmake) `pu_plugin_table_gen`, [test_self_check.cpp](../../tests/unit/cli/test_self_check.cpp) `[cli][selfcheck]` |
| <a id="tst-arc-014"></a>TST-ARC-014 | [TV-ARC-002](#tv-arc-002) and the registry in the build inputs, staged files and executable. | Equal registry hashes. A missing registry folder fails smoke verification with exit code 4. | [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[cli][verify]` |
| <a id="tst-arc-015"></a>TST-ARC-015 | Required bindings and tables with missing, duplicate, unsorted, unimplemented or unknown entries, plus [TV-ARC-011](#tv-arc-011). | Accept the required set and reject each invalid table | [test_embedded.cpp](../../tests/unit/registry/test_embedded.cpp) `[registry][bindings]` |
| <a id="tst-arc-016"></a>TST-ARC-016 | [TV-ARC-001](#tv-arc-001), rereading `config.resolved.toml` for four scenarios and rerunning two fixed-dwell examples from either resolved file with the dwell selector removed. | Identical configuration bytes, cell hash and full configuration hash on reread. Exact reference result hash on each fixed-dwell rerun. | [test_files.cpp](../../tests/unit/config/test_files.cpp) `[config][files][TST-SCN-007]`, [test_dwell_runs.cpp](../../tests/unit/app/test_dwell_runs.cpp) `[app][dwell_runs]` |
| <a id="tst-arc-018"></a>TST-ARC-018 | Run and campaign manifest validation against [precomputed judgments](../../tests/unit/serial/data/gen_schema_crosscheck.py) from `jsonschema` 4.23.0 with an added control-character check for strings subject to a pattern. | Same verdict on all 240 variants, 35 accepted | [test_schema_crosscheck.cpp](../../tests/unit/serial/test_schema_crosscheck.cpp) `[serial][schema]` |
| <a id="tst-arc-021"></a>TST-ARC-021 | [TV-ARC-008](#tv-arc-008), the stored compiler options, toolset and [startup environment](#2106-startup-environment). | [EQ-02-010](#eq-02-010) passes, C++20 or later, positive MSVC build number, FMA3 disabled, `0.1 * 10 - 1` exactly zero and standard controls on the main thread and a new thread | [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[cli][tv][TV-ARC-008]`, [smoke_tests.cpp](../../tests/pilot_smoke/smoke_tests.cpp) `[pilot][smoke]`, [test_env.cpp](../../tests/unit/platform/test_env.cpp) `[platform][fp]` |
| <a id="tst-arc-023"></a>TST-ARC-023 | The [package check](#2109-distribution) on a temporary copy. | The three notice files match the checkout. Validation, the T1 run and `--verify` exit with code 0. The registry check passes and `DONE` gives `status=OK` and a result hash matching any supplied prefix. | [bundle_check.ps1](../../tools/build/bundle_check.ps1), standalone PowerShell script |
| <a id="tst-arc-025"></a>TST-ARC-025 | Allocations after warm-up in selected tracker and radar operations, plus separate random sampling cases. | Zero in the tracker cases and six radar cases. In two cases with frequent false alarms, the allocation count cannot exceed the number of dwells (`BLAIR-OR`) or looks (`NCI`) with false alarms. Sampling requires zero allocations except in two `choose_sorted` cases that must allocate to show that the counter works. | [tracker test_alloc.cpp](../../tests/unit/tracker/test_alloc.cpp) `[tracker][alloc]`, [radar test_alloc.cpp](../../tests/unit/radar/test_alloc.cpp) `[radar][alloc]`, [base test_alloc.cpp](../../tests/unit/base/test_alloc.cpp) `[base][rng][alloc]` |
| <a id="tst-arc-031"></a>TST-ARC-031 | [TV-ARC-013](#tv-arc-013) | Bit for bit | [test_plugin_key.cpp](../../tests/unit/base/test_plugin_key.cpp) `[base][rng][TV-ARC-013]` |

No public test fully covers <a id="tst-arc-017"></a>TST-ARC-017 (absence of hidden inputs), <a id="tst-arc-019"></a>TST-ARC-019 (absence of MathWorks files or generated code), <a id="tst-arc-020"></a>TST-ARC-020 (oracle version and hash audit), <a id="tst-arc-022"></a>TST-ARC-022 (offline build from a clean checkout), <a id="tst-arc-024"></a>TST-ARC-024 (license and network library audit), <a id="tst-arc-026"></a>TST-ARC-026 (per-run memory) or <a id="tst-arc-029"></a>TST-ARC-029 (checkout bytes and vector results across line-ending settings).
