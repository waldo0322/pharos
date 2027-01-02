<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 12 Logs, manifests, and model cards

Describes PHAROS v1.1.0.

The comma-separated values (CSV) files in a run folder show what happened. The **manifest** (`manifest.json`) identifies the inputs, models and executable. The **result hash** lets you compare two runs even when one saved more detail.

Start with `status` in [`DONE`](#1213-completion-and-done) in the [run folder](#1211-paths). For `OK`, the result hash covers the whole run. For a stopped run, it covers only the records produced before the stop.

| Question | Where to look | Section |
|---|---|---|
| Which tracking and search jobs missed their deadlines? | At `logging.level` = `L2` or higher, read the rows of `looks.csv` with `task_kind` = `TRACK` or `SEARCH`. A job with `job_state` = `DONE` missed its deadline if `lateness_us` is positive, any other job if `t_term_us` exceeds `deadline_us`. At the default `logging.level` = `L1`, `summary.csv` gives the counts (`a` out of `b`) in `DEADLINE_MISS_FRAC` for tracking and `DEADLINE_MISS_SEARCH_FRAC` for search. | [Job timing](#1252-columns) and [which jobs count](11_evaluation_metrics.md#mdl-evl-rt-v1) |
| Why did a target fail? | For `state` = `FAILED` in `targets.csv`, `cause` and `sub` give the first failure and `t_evt_us` gives its time. At `logging.level` = `L1` or higher, `target_id` leads to scoring decisions in `eval_events.csv`. If `primary_track_id` is present, match it to `track_id` in `tracks.csv` for `end_reason`. | [Outcome](#target-outcome) and [scoring decisions](#1265-eval_eventscsv) |
| Which settings did this run use? | `config.resolved.toml` gives the settings. In `manifest.json`, `config.files` identifies the inputs, `build.exe_sha256` the executable, `models` the selected models and `run.policy_name` the policy. | [Manifest fields](#1271-fields) and [comparing settings](10_scenarios.md#1019-configuration-and-scenario-hashes-eq-10-002--eq-10-004) |
| Did two runs give the same result? | For two `OK` runs, compare the full `result_hash` in `DONE`. If it differs, compare the five stream digests in `manifest.json` under `results.streams`. | [Completion](#1213-completion-and-done) and [result records](#128-result-hash-records-inf-hash-v2) |
| Which runs contribute to a campaign estimate? | In `batch_cells.csv`, each row belongs to one [cell](10_scenarios.md#inf-campaign-v1). It gives the number of runs (`n_runs`) and, if defined, the estimate and its limits (`ci_lo`, `ci_hi`). Rows of `batch_runs.csv` with the same `cell`, `metric` and `group`, if any, list the runs with their `status`. Descriptive rows (`DESC`) use only `OK` runs, and those with `form` = `MEAN` or `COUNT` require a defined run value. The limits of a `DECISION` row also count stopped runs. | [Cell estimates](#batch_cellscsv-22-columns) and [run rows](#batch_runscsv-15-columns) |
| Can I replay the run? | Replay needs a run saved at an effective `logging.level` of `L2` or higher (`log.level` in `manifest.json`), with `DONE`, `manifest.json`, both resolved TOML files and every file listed in `log.files` in its folder. | [Replay](#12114-replay) |

## 12.0 Overview

### 12.0.1 Principles

A job requests one observation, or *look*. A look can span several transmit-and-receive intervals called *dwells*. A *track* estimates the position and motion of a target. The target's simulated state is *truth*.

**The recording level controls what the run saves.** Changing only `logging.level` leaves the ordered [binary records](#128-result-hash-records-inf-hash-v2) of an `OK` run unchanged [D] ([REQ-LOG-005](#req-log-005)). The result hash covers [five streams](03_execution_semantics.md#381-streams) of these records. CSV formatting and stop diagnostics do not enter the hash.

**A job's deadline can change while it waits.** At `logging.level` = `L3`, `JOB_REQUEST` in `events.csv` records the initial deadline in `i2`. Join that row to `looks.csv` by `job_id` and compare `i2` with `deadline_us`, the final deadline.

### 12.0.2 Model items in this chapter

The [logging registry](../../registry/log.toml) defines four infrastructure items.

| Item | What it specifies |
|---|---|
| [INF-LOGLEVEL-v1](#inf-loglevel-v1) | Which files and events a run saves |
| [INF-SERIAL-v1](#inf-serial-v1) | How to write tables, numbers and manifests as text |
| [INF-MANIFEST-v1](#inf-manifest-v1) | How to describe a run and calculate its manifest digest |
| [INF-MODELCARD-v1](#inf-modelcard-v1) | How to turn the manifest into a model card, a summary of the models and settings |

[INF-HASH-v2](03_execution_semantics.md#inf-hash-v2) defines how to hash the [records in 12.8](#128-result-hash-records-inf-hash-v2). [INF-CAMPAIGN-v1](10_scenarios.md#inf-campaign-v1) defines the runs for [resume](#1214-resume) and [campaign output](#1210-campaign-outputs).

### 12.0.3 Record pipeline

A binary record enters the result hash as soon as the simulator produces it. A table row is ready to write only when all its columns are complete. For example, a [job row](#1251-row-rules) can wait for the policy to request the next look while other rows at the same simulated time are already complete.

<a id="alg-12-0"></a>
**Algorithm 12.0 RECORD_PIPELINE**

1. Append each binary record to its stream in [emission order](#1284-record-emission-and-ordering). A corresponding table row can come before or after the record.
2. Put the run index in the first column, `run`. Check [cells](#1221-csv) on arrival, even for an omitted file. An explicit empty cell counts as supplied.
3. Before filtering, extend `scenario.truth_envelope` (the range, bearing and elevation limits) with each truth sample at a range of at least 1 m and count each runtime warning in `WARN_COUNT` for its class.
4. Append the complete row if the recording level selects its [file](#1212-files-in-a-run-folder) and, in `events.csv`, its [event or warning class](#1232-event-table). Preserve the order of the rows that pass.

At [run end](#alg-12-1b), the last job rows close before PHAROS writes the target and track summaries.

### 12.0.4 Symbols

All times on the run clock are integer microseconds (µs). The [job notation](08_resource_management.md#802-main-symbols) uses $`J`$ for a job and $`r_J,d_J,s_J,f_J`$ for its release, deadline, start and completion.

| Symbol | Meaning | Unit |
|---|---|---|
| $`M,r`$ | Master seed and [run index](03_execution_semantics.md#362-run-indices-and-cells) | — |
| $`c,r_0,n_{dr}`$ | [Cell index](10_scenarios.md#eq-10-020), [first run index](10_scenarios.md#eq-10-021) and [initial detailed runs per cell](#121a2-effective-level) requested for stage one | — |
| $`T_{end},t_{d,J},k`$ | Run end (`run.end_us`), [duration per dwell](06_radar_sensor_model.md#mdl-rad-dwell-v1) in job $`J`$ and dwell count of a look | µs, µs, — |
| $`\pi(i,j)`$ | [Index of a covariance entry](#eq-12-005) in the upper triangle | — |
| $`\nu_r,\nu_b,\nu_e`$ | [Innovations](#eq-12-006), the differences between measured and predicted range, bearing and elevation | m, rad, rad |
| $`\epsilon_p,\epsilon_v`$ | [Position and velocity error magnitudes](#eq-12-010) | m, m/s |
| $`e,v_r`$ | [Metric number](11_evaluation_metrics.md#111010-metric-ordinals-and-aggregation-forms) and [value for run](#eq-12-015) $`r`$ | —, metric unit |
| $`a_r,b_r,y_r,\mathcal V_r`$ | Run numerator, denominator, observation for a mean and collection of quantile samples with repetitions in [EQ-11-040](11_evaluation_metrics.md#eq-11-040) | By metric |
| $`\mathrm{txt}(x)`$ | [Decimal text](#eq-12-001) for a real value $`x`$ | — |
| $`H_{cfg},H_{scn}`$ | [Cell hash](10_scenarios.md#eq-10-003) (`config.hash_cell`) and [scenario hash](10_scenarios.md#eq-10-004) (`config.hash_scenario`) | — |
| $`h^{res}_{cfg},h_{man}`$ | [Hash of the result settings](#eq-12-013) (`config.hash_result_keys`) and [manifest digest](#eq-12-004) | — |
| $`H_{cdef},H_{camp}`$ | Hash of the [campaign definition](10_scenarios.md#1086-execution-and-resumption) and hash of the [campaign's run results](#eq-12-012) | — |

### 12.0.5 Correspondence with public benchmark outputs

To compare a run with the tracking benchmark of [Blair and Watson (1996)](C_references.md#blair1996tr), match the nine performance criteria in `p_crit` (p. B-7 [P]) to the PHAROS values below, in benchmark order. Metric numbers refer to `e` in [`summary.csv`](#1264-summarycsv). For resource use the benchmark counts requested dwells per trajectory second (p. 6-1), while PHAROS charges completed looks starting during [exposure](11_evaluation_metrics.md#mdl-evl-cost-v1) (PRM-116).

| Element | Benchmark quantity [P] | PHAROS counterpart [D] |
|---|---|---|
| 1 | Mean sampling period | Metric 50, mean [exposure time per completed look](11_evaluation_metrics.md#eq-11-037) in seconds. |
| 2 | Mean dwell duration | For the completed looks counted in [EQ-11-034](11_evaluation_metrics.md#eq-11-034), divide the sum of `k * dwell_us` by the sum of `k` in [`looks.csv`](#1252-columns). The mean in µs is undefined with no dwells. |
| 3 | Mean energy per dwell | Transmit power times pulse duration by [EQ-06-076](06_radar_sensor_model.md#eq-06-076), 93.6 J at the defaults. |
| 4, 5 | Dwell time and energy per second of trajectory | Metrics 47 (seconds per second) and 46 (J/s), respectively, by [EQ-11-034](11_evaluation_metrics.md#eq-11-034). |
| 6, 7 | Mean total dwell time and energy per run | For one target, average `radar_time_s` and `energy_j` from [`targets.csv`](#1262-targetscsv) across runs. |
| 8, 9 | Mean position and velocity errors per dwell | Metrics 10 and 11 give [root mean square errors](11_evaluation_metrics.md#eq-11-019) (RMSE, in m and m/s) after the last update of each selected look. Both the statistic and the sampling unit differ. |

The following files connect the benchmark's trajectory input, loss reports and time series to individual runs.

| Benchmark record [P] | PHAROS record |
|---|---|
| Trajectory at 20 Hz, p. B-5, eq. (B.1) | [`truth.csv`](#1263-truthcsv) gives time, three components each of position, velocity and acceleration, and mean radar cross section. There is no onboard countermeasures indicator. |
| Replication, loss cause (1 for too few measurements, 2 for excessive error) and declaration time, p. B-6 | In `targets.csv` read `run`, `state`, `cause`, `sub` and `t_evt_us`. PHAROS distinguishes [first failure causes](11_evaluation_metrics.md#1151-failure-causes), including position-error loss (`F1`) and deletion (`F2A`, `F2B`). |
| RMSE, mean covariance diagonal and mean sampling period over time, p. B-6 | [`grid_err.csv`](#1267-grid_errcsv) gives squared errors. For [qualifying single-target cells](11_evaluation_metrics.md#time-series), [`batch_timeseries.csv`](#batch_timeseriescsv-6-columns) gives the RMSE over time since coverage entry, without covariance or sampling period. |

The benchmark withholds target type and identity (p. 6-1 [P]). A PHAROS policy can read the [track class](07_tracker_track_management.md#7131-trackview). The [manifest](#1272-model-items-and-plugins) records each plug-in's declaration in `plugins[].reads_class_meta`. The [model card](#1291-generation-rules) lists those that declare they read the class.

## 12.1 Run folder structure

### 12.1.1 Paths

The manifest's `run.run_id` is the run folder's path relative to the output directory. The command line selects that directory with `--out`. The graphical interface adds a directory named `h` followed by the first 12 hexadecimal digits of the [cell hash](10_scenarios.md#eq-10-003) (`config.hash_cell`) under the selected root ([CH13 EQ-13-006](13_gui.md#eq-13-006)).

Cell and run indices are decimal numbers padded on the left with zeros to at least five digits. The master seed has no padding.

| Run | Relative path | Inputs | Example [D] |
|---|---|---|---|
| Single | `<scenario_id>/s<M>-r<run>` | `meta.id` = `SCN-BLAIR-T1`, $`M=20{,}261{,}023`$, $`r=7`$ | `SCN-BLAIR-T1/s20261023-r00007` |
| Campaign | `<campaign_id>/c<cell>/r<run>` | `campaign.id` = `SAMPLE-CAMP-1`, $`c=12`$, $`r=7`$ | `SAMPLE-CAMP-1/c00012/r00007` |

A run needs a valid [scenario ID](10_scenarios.md#1022-meta) and a nonnegative integer seed. A campaign run also needs a valid [campaign ID](10_scenarios.md#1081-schema). If [configuration resolution](10_scenarios.md#1015-resolution-stages) returns no configuration for a single run, PHAROS tries the scenario file itself for `meta.id` and uses `--seed` if supplied, otherwise `run.master_seed` from that file.

Without a usable ID and seed PHAROS reports validation messages and returns `REJECTED` without creating a run folder.

**One writer per folder.** Before checking a single run or its `.tmp` and `.trash` folders, PHAROS opens an empty file beside the run folder for exclusive use. It appends `.lock` to the folder name, for example `s20261023-r00007.lock`. The file lies beside the folder itself, so a link or a short name that leads to the folder leads to the same lock. A campaign takes one [lock for all its runs](10_scenarios.md#1086-execution-and-resumption). Adding a [model card](#1291-generation-rules) to a finished run takes the lock of the run. For a run of a campaign it takes the lock of the campaign instead: if the manifest names a campaign and the folder lies at its recorded place `c<cell>/r<run>`, the campaign folder is the one two levels above. If PHAROS cannot create this lock file and no writer holds it, it takes the lock of the run. Reading a finished run, replaying it and comparing results require no lock.

Windows removes the lock file when the handle closes, even if the process ends unexpectedly. PHAROS can reuse an empty file left after a power failure. If another writer holds the lock or the file contains data, PHAROS starts no run, reports `E-IO OUTPUT_CREATE` and leaves the folders and file untouched. For a single run this gives `ABORT_IO` (exit code 3).

With the lock held, PHAROS checks for an existing run. If the single-run folder exists, PHAROS returns `REJECTED` (`E-CFG OUTPUT_EXISTS`, exit code 2) unless you select overwrite on the command line (`--overwrite`) or in the graphical interface. For campaigns, [resume](#1214-resume) decides which runs to keep.

An overwrite keeps the previous folder beside the destination, with `.trash` appended to its name, until the new one is in place ([Algorithm 12.1](#alg-12-1)). If the program ends in between, only `.trash` holds the previous run. The next single run of this folder then gives it its name back before it checks for an existing run. A `.trash` folder without `DONE` is the rest of a deletion and holds no run.

PHAROS writes beside the destination in a working folder with `.tmp` appended to the last component. When a run starts, it removes an old working folder before creating a new one. Failure to prepare the folder or initialize logging returns `ABORT_IO` (`E-IO OUTPUT_CREATE`) before a new `DONE` can be written.

A single run does not start and returns `ABORT_IO` if PHAROS cannot check these folders, if it cannot restore the previous run, or if the destination exists while `.trash` and `.tmp` both contain `DONE`. The message names the folders. PHAROS removes none of them, so move or delete the ones you do not need and run again.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-001"></a>REQ-LOG-001 | The relative run path shall depend only on scenario ID, seed and run index for a single run, or campaign ID, cell and run index for a campaign. | Exact path strings, including zero and indices longer than five digits. | [test_vectors.cpp](../../tests/unit/logs/test_vectors.cpp) `[logs][TV-LOG-007]`, [test_run_folder.cpp](../../tests/unit/gui_runctl/test_run_folder.cpp) `[gui_runctl][REQ-GUI-023]` |

### 12.1.2 Files in a run folder

The table lists each file of an `OK` run by the lowest [effective level](#121a2-effective-level) that writes it. [Completion](#1213-completion-and-done) describes what remains after a stop or rejection.

| File | Minimum `logging.level` | One row or file contents | Section |
|---|---|---|---|
| `DONE` | `L0` | Status, result hash and hash of the manifest file | [Completion](#1213-completion-and-done) |
| `manifest.json` | `L0` | Inputs, executable, models, log files and hashes | [Manifest](#1271-fields) |
| `model_card.md` | `L0` | Model choices, evidence and deviations | [Model card](#inf-modelcard-v1) |
| `README.txt` | `L0` | Guide to the files in this folder | [Finalization](#alg-12-1) |
| `config.resolved.toml` | `L0` | Settings after resolution | [Canonical form](10_scenarios.md#1018-writing-resolved-files-in-canonical-form) |
| `scenario.resolved.toml` | `L0` | Scenario with the generated targets | [Resolved scenario](10_scenarios.md#1044-resolved-scenario-output) |
| `summary.csv` | `L0` | One metric or count for the run | [Summary](#1264-summarycsv) |
| `quant.csv` | `L0` | One distinct sample value of a quantile metric and its frequency | [Quantiles](#1266-quantcsv) |
| `targets.csv` | `L0` | One target with its outcome, service, accuracy and cost | [Targets](#1262-targetscsv) |
| `events.csv` | `L1` | One event, warning or stop diagnostic | [Events](#123-eventscsv) |
| `tracks.csv` | `L1` | One track with its lifetime, service and errors | [Tracks](#1261-trackscsv) |
| `eval_events.csv` | `L1` | One scoring decision | [Evaluation events](#1265-eval_eventscsv) |
| `looks.csv` | `L2` | One job, including a job that never started | [Looks](#1251-row-rules) |
| `truth.csv` | `L2` | One live target at one tick of the 20 Hz grid | [Truth](#1263-truthcsv) |
| `grid_err.csv` | `L2` | One sample of a primary track's squared errors on that grid | [Grid errors](#1267-grid_errcsv) |
| `gospa.csv` | `L2` | Set error at one grid time, only with `evaluation.gospa.enable` = `ON` | [Set error](#1268-gospacsv) |
| `dwells.csv` | `L3` | One target considered in a dwell, or one row for a dwell without targets | [Dwells](#1241-dwellscsv) |
| `detections.csv` | `L3` | One measurement, including false alarms | [Detections](#1242-detectionscsv) |
| `updates.csv` | `L3` | One filter correction | [Updates](#1254-updatescsv) |

In the manifest, `log.files` lists the run CSV files with their sizes (`bytes`). `config.files` lists inputs and the resolved files written successfully.

### 12.1.3 Completion and DONE

A run is **published** when the working folder takes its final name. Read the final status from `DONE` in that folder. An event or summary row can show an earlier status if an error occurred after the row was written.

An *environment stop* is a stop that [resume](#1214-resume) retries automatically. The classification uses the status and, for `ABORT_RESOURCE`, the manifest's `run.stop.rule`.

| Status | Cause | Environment stop |
|---|---|---|
| `OK` | The run and its output completed successfully. | — |
| `REJECTED` | Configuration or scenario validation failed. See [Paths](#1211-paths) for rejections without output. | — |
| `ABORT_PLUGIN` | Plug-in error (`E-PLG`), including a failed floating-point check on return (`E-PLG MXCSR_PLUGIN`). | No |
| `ABORT_NUMERIC` | Numerical error (`E-NUM`), such as a nonfinite log value (`E-NUM NONFINITE`). | No |
| `ABORT_RESOURCE` | Resource limit or execution failure (`E-RES`). | Only for `run.stop.rule` equal to `MEMORY`, `INTERNAL`, `MXCSR_START`, `MXCSR_ENGINE` or `MXCSR_END` |
| `ABORT_IO` | Input or output error (`E-IO`), including a failed CSV write (`E-IO FILE_WRITE`). | Yes |
| `ABORT_USER` | The user stopped the run (`STOP_USER`, null error code). | Yes |

**Reading `DONE`.** The file has exactly three ASCII lines in the order below, with no spaces or quotes. Each ends with a single line feed (LF), including the last. Each nonempty hash has 64 lowercase hexadecimal digits.

| Line | Prefix | Value immediately after the prefix |
|---|---|---|
| 1 | `status=` | One status token from the table above. |
| 2 | `result_hash=` | Empty for `REJECTED` only. Otherwise the full [result hash](03_execution_semantics.md#eq-03-025), even if no records were produced. |
| 3 | `manifest_sha256=` | SHA-256 of the exact `manifest.json` bytes including the final LF. This differs in definition from the [manifest digest](#eq-12-004). |

To check the pair, compare the manifest's byte hash with line 3 and `run.status` with line 1. A rejection requires `results` to be null. Otherwise `results.result_hash` must equal line 2.

**Which files are present.** Every published folder contains `manifest.json`, `README.txt` and `DONE`. A failed [floating-point start check](03_execution_semantics.md#eq-03-022) (`E-RES MXCSR_START`) stops the run before it acts on a rejection or writes either resolved file. Otherwise PHAROS writes `config.resolved.toml` on accepting the configuration and `scenario.resolved.toml` after the scenario passes [stage S3 and run assembly](10_scenarios.md#1015-resolution-stages). It opens the selected logs before recording the run.

| Outcome | Other files |
|---|---|
| Finished (`OK`) | Both resolved files, `model_card.md` and all [selected CSV files](#1212-files-in-a-run-folder). |
| Stopped (`ABORT_*`) | Resolved files written so far, a model card unless manifest validation failed, and as much of the selected CSV set as could be written. Unfinished rows are dropped. |
| Rejected with a folder | A header-only `summary.csv` and, for rejection after writing the configuration, `config.resolved.toml`. |
| Unpublished | No new final folder. A `.tmp` folder may remain with any files written, even a complete `DONE`. |

A stop before the [run-end stage](#alg-12-1b) leaves only headers in `targets.csv`, `grid_err.csv`, `tracks.csv` and `quant.csv` if enabled and open. A stop during that stage preserves rows already written and records already hashed. If the stop is known when the [summary](#1264-summarycsv) is built, its fixed rows have empty `a`, `b`, `y` and `value` and zero `n`.

<a id="alg-12-1b"></a>
**Algorithm 12.1b RUN_END_ORDER**

The [processing loop](03_execution_semantics.md#333-processing-loop) handles `SCENARIO_END` at $`T_{end}`$ in steps 1–4. Steps 5–6 form the run-end stage. A stop cuts off the sequence at the failing operation.

1. Record `SCENARIO_END` with the counts of live targets and tracks on entry in `i1` and `i2`, respectively.
2. Complete the evaluator's last loss and censoring decisions in target ID order. For each, hash its `EVENT` record before submitting its `eval_events.csv` row.
3. End remaining tracks in track ID order. For each, report `TRACK_DELETE` with reason `SCENARIO_END` and then hash the track `END` record.
4. In job ID order, report `JOB_UNSERVED` and hash a timeline `JOB` for each remaining `PENDING` or `RELEASED` job. Close the [job rows](#1251-row-rules) after handling the whole event. Then check [floating-point controls](03_execution_semantics.md#eq-03-022). A mismatch (`E-RES MXCSR_END`) skips both remaining steps.
5. Finalize the plug-ins in index order. Only after all return, report `PLUGIN_COUNT` and hash a timeline `COUNT` for each counter, in plug-in order and then declaration order.
6. In target ID order, hash each `TARGET` before its `targets.csv` row. Then write the grid errors and close the [track rows](#1261-trackscsv) in track ID order. After the [summary checks](#1264-summarycsv), hash all 125 `METRIC` records in row order. For each of the ten quantile metrics in increasing metric number order, hash `QUANT` before writing its frequency rows.

<a id="alg-12-1"></a>
**Algorithm 12.1 FINALIZE_RUN**

Every run that initialized logging reaches finalization. A finalization error replaces the status and stop according to its class, subject to the close rule in step 4. In steps 1–4 its time is $`T_{end}`$ if the run was `OK` on entry, the recorded stop time if it had stopped and −1 (unknown) if it was rejected.

1. If logging stopped before the file set opened, try to open each missing file. For `REJECTED` open only `summary.csv`. Each opening pass tries all selected files in filename order before reporting the first failed creation (`E-IO FILE_WRITE`).
2. Compute the five stream digests and result hash from the records so far. For `REJECTED` skip step 3.
3. Build and check the full summary with the first 16 hexadecimal digits of the result hash. On failure, update the status and try once more. Two failed attempts leave no data rows, while a failure during writing can leave a partial summary. Even after a failure, try to write the [end events](#1232-event-table) if enabled, stopping on error. If `run.stop.code` is non-null, emit `ERROR` first. `RUN_END` gives the current status.
4. Drop unfinished rows and close every CSV file in filename order, collecting [file statistics](#1271-fields). A failed close changes the status to `ABORT_IO` with `E-IO FILE_WRITE` for that file unless the status is already `ABORT_IO`.
5. Build the [manifest](#1275-write-timing-and-contents-by-status) with its digest. If validation fails, set `ABORT_IO` with `E-IO MANIFEST_SCHEMA` and recompute the digest without a second check. Write `manifest.json`, then `model_card.md` unless the run was rejected or manifest validation failed, then `README.txt`. Force the manifest to storage.
6. Write `DONE.part` in the three-line format above, force it to storage and rename it to `DONE` once with write-through. Failure to generate, write, flush or rename a file in steps 5 or 6 ends publication and returns `ABORT_IO` without revising files already written.
7. Publication starts with an attempt to delete a `.trash` sibling left by a completed replacement. For overwrite, move the existing destination to `.trash` once and return `ABORT_IO` if that fails. Rename `.tmp` to the destination with write-through and without replacement. After a successful rename, try to delete `.trash`. If the rename fails, try once to restore any displaced folder and return `ABORT_IO`. If restoration fails, PHAROS reports both the previous results in `.trash` and the new results in `.tmp`.

The single-run lock stays in force through the final rename, any restoration and cleanup. PHAROS releases it on every return, including a rejection, a user stop or an error.

Only the move from `.tmp` to the final name and the two `.trash` deletions retry a busy operation. A sharing, lock or access failure counts as busy, as does a resource-busy error during deletion. A deletion removes `DONE` first, so the rest of a failed one is never taken for a run. A failed cleanup alone does not stop publication. The retry limits have no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Further attempts | 10 | Limit retries of each busy operation. |
| Delay | 100 ms | Wait between attempts. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-002"></a>REQ-LOG-002 | Every published run folder shall contain `DONE` and the `manifest.json` it identifies. | Three exact LF-terminated lines and a matching manifest byte hash. | [test_finalize.cpp](../../tests/unit/logs/test_finalize.cpp) `[logs][finalize]` checks publication for `OK`. [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix]` checks all three values for every status. [test_vectors.cpp](../../tests/unit/logs/test_vectors.cpp) `[logs][TV-LOG-007]` checks all 168 bytes of the `OK` example. |

### 12.1.4 Resume

A campaign decides which runs it can reuse **before the workers of each stage start**. The [second stage](10_scenarios.md#eq-10-022) has its own plan for additional runs, so an error there leaves the first stage's work in place.

<a id="alg-12-2"></a>
**Algorithm 12.2 RESUME_PLAN**

After the [main thread check](03_execution_semantics.md#eq-03-022), scan the plan twice, both times by increasing cell index and then run index. The first scan tests identity across the whole plan before the second scan can remove a folder.

**First scan, identity.** Consider only final folders with a syntactically valid [`DONE`](#1213-completion-and-done) and a readable `manifest.json` that parses as [JSON](#1223-json). For each, even a rejection, compare these fields in order before checking file hashes.

| Order | Field | Expected value |
|---|---|---|
| 1 | `config.hash_cell` | Current cell's $`H_{cfg}`$ |
| 2 | `run.master_seed` | Master seed $`M`$ as a decimal string |
| 3 | `run.run_index` | Run index $`r`$ as a JSON integer |
| 4 | `build.exe_sha256` | Hash of the current executable |
| 5 | `registry.hash` | Hash of the current registry |

At the first difference, PHAROS reports the cell, field, stored value, run and expected value with `E-CFG RESUME_MISMATCH` and exit code 2. No run in this plan has started and no folder has been deleted in this pass.

**Second scan, keep or repeat.** For each run first remove its `.tmp` folder if present, even if it contains `DONE`. Then apply the first matching row below to the final folder. Finish that run's checks and removals before moving to the next run.

| Case in check order | Action |
|---|---|
| No folder | Schedule the run. |
| Missing, unreadable or malformed `DONE` | Delete the folder and schedule the run. |
| Missing, unreadable or unparseable `manifest.json` on this scan | Delete the folder and schedule the run. |
| `--verify-done` requested and any check below fails | Delete the folder and schedule the run. |
| `DONE` says `OK` or `REJECTED` | Keep the run. |
| [Environment stop](#1213-completion-and-done) | Remember the stop, delete the folder and schedule the run. |
| Any other stop | Keep the run unless `--rerun-aborted` is set. With that option remember the stop, delete the folder and schedule the run. |

Failure of any required deletion ends the command with `E-IO RESUME_DELETE` and exit code 1 before workers start. Previous deletions stand.

**Optional file verification.** With `--verify-done`, the first failed check invalidates the folder.

1. Read the manifest again, verify its byte hash, parse it and check its status and result against [`DONE`](#1213-completion-and-done).
2. Visit `log.files` and then `config.files`. Each must be an array. Each entry, including an external input, needs a string `path` and a `sha256` of 64 lowercase hexadecimal digits. Verify every log against its hash. In `config.files` verify only the last entry for each of `config.resolved.toml` and `scenario.resolved.toml`, since an input with the same name appears first. Skip `scenario.resolved.toml` when `config.hash_scenario` is the hash of `{}`. In that case the run wrote no scenario file.
3. For `OK` require both resolved files in the list. The checks cover listed logs only and do not validate the entire manifest against its schema.

For each stop saved by cell and run, PHAROS keeps the status, `run.stop.rule` and `run.stop.t_us` so [aggregation](#alg-12-5) can identify a repeated environment stop.

**Comparing resumed results.** The [cell hash](10_scenarios.md#eq-10-003) excludes [`logging.level` and `logging.detail_runs_per_cell`](#121a2-effective-level). Reused runs keep their original files, so changing which runs save `grid_err.csv` can change a [time series](11_evaluation_metrics.md#time-series) even if the result hashes agree.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-003"></a>REQ-LOG-003 | Resume shall reuse an `OK` or `REJECTED` run with valid `DONE`, a parseable manifest, matching identity and all requested checks passed. | No rerun for a qualifying folder. Failed verification schedules a replacement. | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` checks that `--verify-done` retains valid `OK` and `REJECTED` manifests byte for byte and repeats runs with a missing or altered resolved file or an altered result hash in `DONE`. |

### 12.1.5 Output location

Prefer an output folder outside cloud-synchronized directories because a synchronization or indexing program can hold files open long enough to exhaust the [publication retries](#alg-12-1).

## 12.1a Log levels and volume (INF-LOGLEVEL-v1)

<a id="inf-loglevel-v1"></a>
### INF-LOGLEVEL-v1 Log levels and file sets

The two logging settings let a campaign save detailed observations for a few runs while retaining metrics for every completed run [A] (ADR-0121).

### 12.1a.1 Levels

The *recording level* (`logging.level`) determines how much detail a run saves. Each level includes the lower levels. The [file inventory](#1212-files-in-a-run-folder) gives the minimum for each file. The last column gives the total size of the CSV files for one run of [`SCN-LOAD-BASE`](../../scenarios/scn_load_base.toml) as shipped, with 100 targets over 180 s [D].

| `logging.level` | What it lets you check | Example size |
|---|---|---|
| `L0` | Run metrics, quantile samples and individual target outcomes. | 0.25 MB |
| `L1` (default) | Events, track histories and scoring decisions. | 0.34 MB |
| `L2` | Individual jobs, target positions and tracking errors over time. This is the minimum for [replay](#12114-replay). | 149 MB |
| `L3` | Individual dwells, detections and filter corrections. | 221 MB |

Within `events.csv` the [event table](#1232-event-table) sets a minimum for each event and warning class. For example, `logging.level` = `L1` includes `TRACK_ADMISSION`, `logging.level` = `L2` adds `DEADLINE_MISS` and `logging.level` = `L3` adds `JOB_REQUEST`.

### 12.1a.2 Effective level

The *effective level* is the recording level a run actually uses. The manifest records it in `log.level`. For a single run or a stage-two run it is the configured `logging.level`.

In stage one, let $`r_0`$ be `campaign.run_index_base` and $`n_{dr}`$ be `logging.detail_runs_per_cell`. A run gets the detailed level when $`0\le r-r_0\lt n_{dr}`$ and the configured level otherwise. The offset uses the planned index even on resume.

The detailed level is fixed and has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Effective `logging.level` of a detailed run | `L3` | Save the full set of observations. |

For example, take ten stage-one runs numbered 100 through 109 with `logging.level` = `L1` and `logging.detail_runs_per_cell` = 2. Only 100 and 101 have offsets below 2, so their effective `logging.level` is `L3`. Runs 102 through 109 keep `logging.level` = `L1` [D]. To save job rows in both stages, set `logging.level` to at least `L2`.

### 12.1a.3 Truth sampling interval

PHAROS samples truth on the fixed [20 Hz grid](05_target_models.md#514-truth-logging) at every `logging.level` because the samples enter the result hash. The level determines whether they also appear in [`truth.csv`](#1263-truthcsv).

**Parameters.**

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `logging.level` | — | Base recording level | — | `enum{L1, L0, L2, L3}` | L1 | — | Keep track histories by default (ADR-0121) | [A] | `USER-PREFERENCE` |
| `logging.detail_runs_per_cell` | $`n_{dr}`$ | Initial detailed runs per cell in stage one | — | `int64` | 2 | [0, 1000000] | Limit full recordings per cell (ADR-0121) | [A] | `USER-PREFERENCE` |

**Record of INF-LOGLEVEL-v1** ([registry](../../registry/log.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default and only variant) |
| Code | [level.cpp](../../src/log/level.cpp) |
| Tests | [TST-LOG-004](#tst-log-004), [TST-LOG-005](#tst-log-005) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), p. B-7 [P], on output volume. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-004"></a>REQ-LOG-004 | An `OK` run shall write the [file set](#1212-files-in-a-run-folder) for its effective `logging.level`. | Exact file sets at all four levels and the stated selection in each stage. | [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix][TST-LOG-004]` checks all four levels with and without `gospa.csv`. [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration][TST-LOG-004][TST-LOG-005]` checks three scenarios with `gospa.csv` disabled. [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run][TST-LOG-004]` checks two base indices. [test_level.cpp](../../tests/unit/logs/test_level.cpp) `[logs][level][TST-LOG-004]` checks stage-two selection. |
| <a id="req-log-005"></a>REQ-LOG-005 | Changing only `logging.level` or `logging.detail_runs_per_cell` shall preserve all five stream digests for `OK` runs. | Identical stream digests and result hash. | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration][TST-LOG-004][TST-LOG-005]` compares all four levels and also checks `config.hash_result_keys`. A separate `[TST-LOG-005]` case records the first run of a campaign cell once at `L1` and once in detail at `L3`. |

## 12.2 File-format rules (INF-SERIAL-v1)

<a id="inf-serial-v1"></a>
### INF-SERIAL-v1 Output syntax and numeric text

The following rules give the exact bytes for a file hash, including line endings. The [result hash](03_execution_semantics.md#381-streams) covers binary records.

### 12.2.1 CSV

A CSV file starts with the column names in [schema order](#1225-schema-files-and-versions), even if there are no data rows. The [campaign tables](#12103-batch_runscsv-batch_cellscsv-batch_pairscsv-batch_capacitycsv-batch_timeseriescsv) specify their own headers. Each data row has as many cells as the header. Every line ends with one LF, including the last. Use UTF-8 without a byte order mark (BOM), a comma between cells and no quoting, escaping or added spaces.

| Cell | Text |
|---|---|
| Missing | No characters. A missing last cell leaves the final comma immediately before LF. |
| String | Only ASCII letters, digits and the five characters `_` `.` `:` `+` `-`. An empty string is a missing value. |
| Enumeration | The exact token in the column's schema. |
| Integer | Decimal without leading zeros, with `-` only for negatives. Zero is `0`. |
| Boolean | `0` for false and `1` for true. |
| Real | [EQ-12-001](#eq-12-001) for a finite binary64 value. |

PHAROS checks each run-log row or part of a row from left to right on arrival, before [filtering](#alg-12-0). The first error stops the run and names the file and column. A nonfinite real gives `E-NUM NONFINITE`, so missing measurements need an empty cell. An invalid string gives `E-IO CSV_TOKEN`. A type mismatch, a missing value in a nonnullable column or an unknown enumeration token gives `E-RES INTERNAL`. [Campaign tables](#12103-batch_runscsv-batch_cellscsv-batch_pairscsv-batch_capacitycsv-batch_timeseriescsv) have separate rules for invalid values.

### 12.2.2 Real-number formatting

Run and campaign CSV files and both JSON manifests use the same decimal text for a real number. Choose the shorter of fixed and scientific notation, preferring fixed on a tie. The C++ implementation calls `std::to_chars` without a format argument for finite nonzero values.

<a id="eq-12-001"></a>
**EQ-12-001 Decimal text for a finite binary64 value** [D]

```math
\mathrm{txt}(x)=
\begin{cases}
\mathtt{0} & x=\pm 0,\\
\mathrm{fix}(x) & \ell=1,\quad -3\le q\le 4,\\
\mathrm{fix}(x) & \ell\ge 2,\quad -(\ell+3)\le q\le 5,\\
\mathrm{sci}(x) & \text{otherwise}.
\end{cases}
```

For nonzero $`x`$, let $`D\,10^q`$ be the shortest positive decimal that rounds to $`\lvert x\rvert`$ in binary64. Here $`D`$ is an integer of $`\ell`$ digits with no trailing zero and $`q`$ is an integer. Minimize $`\ell`$, choosing the closest value and breaking any remaining tie toward an even last digit. Both forms take a leading `-` only when $`x`$ is negative.

| Form | Construction |
|---|---|
| $`\mathrm{fix}(x)`$, $`q\lt 0`$ | Place the point $`-q`$ digits from the right of $`D`$, inserting leading zeros as needed to leave at least one digit before the point. |
| $`\mathrm{fix}(x)`$, $`q\ge 0`$ | Write the exact integer magnitude of $`x`$. The closest string of that length can differ from appending $`q`$ zeros to $`D`$. |
| $`\mathrm{sci}(x)`$ | Write the first digit of $`D`$, then a point and the remaining digits only if any remain. Append `e`, the sign `+` or `-` and the magnitude of $`q+\ell-1`$ in decimal, padded to at least two digits. |

The examples show where a tie changes to a shorter exponent form. In each pair $`D=1`$ and $`\ell=1`$. The inputs are the nearest binary64 values to the decimal numbers shown.

| Input | $`q`$ | Fixed | Scientific | Output |
|---|---|---|---|---|
| 10,000 | 4 | `10000` | `1e+04` | `10000` |
| 100,000 | 5 | `100000` | `1e+05` | `1e+05` |
| 0.001 | −3 | `0.001` | `1e-03` | `0.001` |
| 0.0001 | −4 | `0.0001` | `1e-04` | `1e-04` |

For a large integer, appending zeros can give the wrong digits. The binary64 bit pattern `0x441ac53a7e04bcda` has $`D=12{,}345{,}678{,}901{,}234{,}568`$ and $`q=4`$, so it takes fixed form. Its exact value gives `123456789012345683968` [D]. [TV-LOG-001](../../tests/vectors/TV-LOG-001.toml) gives the input bits and expected strings for this case and 30 others.

### 12.2.3 JSON

The run and campaign manifests use UTF-8 without a BOM ([Bray (2017)](C_references.md#ietf-rfc8259), sec. 8.1 [P]). Their file bytes include indentation. The [canonical text for the digest](#eq-12-004) has separate rules.

| Element | File representation |
|---|---|
| Layout | For a nonempty object or array, put each member or element on a new line, indenting two spaces per level. Separate the quoted name from its value with a colon and one space. Commas follow all but the last item. The closing bracket or brace starts a new line at the enclosing indentation. Empty containers are `{}` and `[]`. End the file with one LF. |
| Strings | Use double quotes and the escapes `\"`, `\\`, `\b`, `\t`, `\n`, `\f` and `\r`. Write other characters below U+0020 as `\u00hh` with lowercase hexadecimal digits and all remaining characters directly ([Rundgren et al. (2020)](C_references.md#ietf-rfc8785), sec. 3.2.2.2 [P]). |
| Numbers | An integer field written as a JSON number must satisfy $`\lvert v\rvert\lt 2^{53}`$. Real fields use [EQ-12-001](#eq-12-001), so an exponent can have a leading zero (Bray, sec. 6 [P]). |
| Decimal strings | Write the [integers listed below](#decimal-strings) in double quotes, using the [CSV integer spelling](#1221-csv). |
| Other values | `true`, `false` and `null` are lowercase and unquoted. |

<a id="decimal-strings"></a>
**Which integers are decimal strings?** The field and its type determine the spelling. For example, under `config.resolved.radar`, the default integer `dwell_time_us` is `"1000"` and the default real `gain_lin` is `4752`. The run index `run.run_index` is a JSON number, such as `0`.

| Manifest | Decimal strings |
|---|---|
| Both | `build.msc_full_ver` and the master seed (`run.master_seed` or `campaign.master_seed`). |
| [Run](#1271-fields) | `run.stop.t_us`, `scenario.load.t_max_us`, `plugins[].decision_kinds[].wcet_us` and every integer in `config.resolved` and `models[].params`, including nested values. |
| [Campaign](#12102-campaign_manifestjson) | Every integer in `campaign.axes[].values`, `campaign.arms[].set[].value` and `cells[].values`, including nested values. |

For schema-defined names, use the order in which the applicable `properties` object lists them in the [run schema](../../schemas/manifest.schema.json) or [campaign schema](../../schemas/campaign_manifest.schema.json). In particular, `results.streams` follows [stream order](03_execution_semantics.md#381-streams). Sort member names by UTF-16 code units in `schemas.csv`, `schemas.streams`, `config.resolved`, `models[].params`, `env.perf` and `cells[].values`, including nested maps. Array order is preserved.

### 12.2.4 Real numbers in TOML output

[CH10 10.1.8](10_scenarios.md#1018-writing-resolved-files-in-canonical-form) gives the type marker for a real in resolved TOML. It adds `.0` to [the decimal text](#eq-12-001) when it contains neither `.` nor `e`.

### 12.2.5 Schema files and versions

Each of the 13 run CSV files has a machine-readable [schema](../../schemas/) named `<name>.schema.toml`, with `<name>` taken from the filename without `.csv`. For example, [looks.schema.toml](../../schemas/looks.schema.toml) gives the row definition, row order and minimum `logging.level` in `[meta]`. The `[[column]]` entries give the header order and each column's name, type, unit, coordinate frame, nullability, version of introduction and description.

| Format | Version | Where to read it |
|---|---|---|
| Run CSV | `1.1` for `looks.csv`, `1.0` for the other 12 | `meta.version` in each schema. `meta.format_version` identifies the schema file format. The run manifest lists all versions by name in `schemas.csv`, including omitted files, and repeats each written log's version in `log.files[].schema`. |
| Binary records | Major 1 for all five streams | `schemas.streams` and [stream definitions](#1281-streams-and-versions) |
| Run manifest | `urn:x-pharos:manifest:1.0` | The `$schema` field in `manifest.json`, fixed by the [run schema](../../schemas/manifest.schema.json) |
| Campaign manifest | `urn:x-pharos:campaign-manifest:1.0` | The `$schema` field in `campaign_manifest.json`, fixed by the [campaign schema](../../schemas/campaign_manifest.schema.json). The five [campaign CSV tables](#12103-batch_runscsv-batch_cellscsv-batch_pairscsv-batch_capacitycsv-batch_timeseriescsv) have no separate schema files. |

**Reading another version.** [Replay](#12114-replay) and comparison check both version entries for each recognized CSV file. The major number must be `1`. Minor versions may differ. The reader requires a recognized header and matching row widths. If both version entries of `looks.csv` read `1.0` (125 columns, written by v1.0.1), it uses that run's `radar.dwell_time_us` for the missing final column and for missing dwell lengths in its events. Under the current `looks.csv` header, an empty or malformed `dwell_us` cell is an error. [Aggregation](#alg-12-5) ignores CSV versions, requires the exact `summary.csv` header and finds fields by name in the other tables it reads. [Resume](#1214-resume) checks neither CSV versions nor headers.

### 12.2.7 File writing and failures

Failure to create, write or close a run CSV gives `E-IO FILE_WRITE` with the file name. [Algorithm 12.1](#alg-12-1) determines the recorded status, and the [manifest file entries](#1271-fields) distinguish the bytes submitted from the bytes written. [Campaign files](#alg-12-5) are replaced one at a time by renaming `<file>.part`, without rollback.

**Record of INF-SERIAL-v1** ([registry](../../registry/log.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default and only variant) |
| Numerical method | [EQ-12-001](#eq-12-001) |
| Code | [Text formats](../../src/core/serial/), [csv_writer.cpp](../../src/log/csv_writer.cpp) |
| Tests | [TV-LOG-001](#tv-log-001), [TV-LOG-002](#tv-log-002), [TV-LOG-004](#tv-log-004), [TST-LOG-007](#tst-log-007) |
| Sources | CSV terminology [B], [Shafranovich (2005)](C_references.md#ietf-rfc4180). C++ conversion [B], [ISO/IEC (2020)](C_references.md#iso14882-2020) and [cppreference (n.d.)](C_references.md#cppref-to-chars). TOML syntax [B], [Preston-Werner et al. (2021)](C_references.md#toml-v1). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-006"></a>REQ-LOG-006 | Run CSV logs shall follow the [CSV rules](#1221-csv) in schema column order. | Exact headers and sample bytes, with one cell per column. | [test_schema_table.cpp](../../tests/unit/logs/test_schema_table.cpp) `[logs][schema]` checks all 13 sample headers. [test_csv.cpp](../../tests/unit/serial/test_csv.cpp) `[serial][TV-LOG-004]` checks sample widths and bytes. |
| <a id="req-log-007"></a>REQ-LOG-007 | CSV and manifest real values shall use [EQ-12-001](#eq-12-001), with the [type marker](#1224-real-numbers-in-toml-output) added as required in TOML. | Exact text for all 31 examples and agreement with the decimal bounds for finite values from 1,000,000 draws. | [test_number.cpp](../../tests/unit/serial/test_number.cpp) `[serial][TV-LOG-001][TST-LOG-007]`, `[serial][TST-LOG-007]` |
| <a id="req-log-008"></a>REQ-LOG-008 | Reading a real CSV cell as binary64 shall recover the recorded value bit for bit, with either zero read as positive zero. | Exact bits after zero normalization. | [test_number.cpp](../../tests/unit/serial/test_number.cpp) `[serial][TV-LOG-001]` checks the example strings and `[serial][TST-LOG-007]` checks a subset of the draws. |
| <a id="req-log-009"></a>REQ-LOG-009 | Each run CSV shall have a schema file whose version appears in the manifest's `schemas.csv`. | All 13 schema versions present and equal to the file versions. | [test_schema_table.cpp](../../tests/unit/logs/test_schema_table.cpp) `[logs][schema]` compares the compiled versions with the files. [test_status_rules.cpp](../../tests/unit/manifest/test_status_rules.cpp) `[manifest][status]` checks the entry count on rejection. [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[REQ-LOG-009]` compares each manifest version with its schema file. |

## 12.3 events.csv

`events.csv` shows **what happened, in what order and why**. Each row records one event in emission order, even within a single microsecond. The row position is the key within a run because an event can recur for the same job at the same time. Minimum `logging.level` is `L1` ([schema](../../schemas/events.schema.toml)).

### 12.3.1 Row rules

The [effective level](#121a2-effective-level) filters the sequence by event name and, for `WARNING`, by warning code. For example, `logging.level` = `L2` can show a discard without the original request.

A nonempty `qclass` identifies the class of a [queue item](03_execution_semantics.md#322-queued-events) recorded under its own name. Other rows record effects of processing. For `JOB_EXPIRE`, an actual discard produces `JOB_DISCARD` and a stale expiry produces no row. Evaluation decisions have their own file, [`eval_events.csv`](#1265-eval_eventscsv).

### 12.3.2 Event table

The tables give the minimum `logging.level`, the queue class (`qclass`) and the reporting component (`source`) for each event. The fields `reason`, `code` and `tag` hold text. `i1` and `i2` hold integers and `f1` through `f3` hold real numbers. A dash means an empty cell. In the last column, **target**, **track**, **job** and **detection** mean the corresponding ID columns. Unlisted optional fields are empty. Times are in µs. The [plug-in index](08_resource_management.md#862-policy-combinations-and-names) counts from zero by lowest owned layer. Setting `policy.order` leaves these indices unchanged.

Of the 45 event names, `PLAN_REJECT` (minimum `logging.level` = `L2`), `PLAN_SUBMIT` and `PLAN_UNFIX` (`logging.level` = `L3`) are reserved because [explicit plans](08_resource_management.md#835-planned-explicit-plans-not-offered-in-this-version) are unavailable.

**Run start and targets**

Follow a cue, the first position report for a target, by matching `i1` on `CUE` and `TRACK_INIT`. A target ID of 0 is valid.

| Event | `qclass` | `source` | `logging.level` | When written | Fields |
|---|---|---|---|---|---|
| `RUN_START` | — | `ENGINE` | `L1` | Run starts at 0. | `tag` = scenario ID. |
| `CFG_WARNING` | — | `ENGINE` | `L1` | At 0 after `RUN_START`, once per validation warning in validation order. | `code` = warning class, `reason` = rule. Target if the warning supplies a nonnegative target ID. `tag` = configuration path if it meets the [CSV character rule](#1221-csv) and differs from `-`. |
| `TRUTH_SPAWN` | 1 | `TARGET_SIM` | `L1` | Target enters its lifetime. | Target, `tag` = class (`AIRCRAFT`), `f1` = mean radar cross section in m². |
| `TRUTH_END` | 1 | `TARGET_SIM` | `L1` | Declared target lifetime ends strictly before $`T_{end}`$. | Target, `reason` = `DECLARED_END`. |
| `CUE` | 5 | `TARGET_SIM` | `L1` | A [cue](05_target_models.md#mdl-tgt-cue-v1) is processed, before delivery to the tracker. Only the final measurement appears. | Target, `i1` = cue number from zero in processing order, `f1` = rounded range in m, `f2`, `f3` = final bearing and elevation in rad. |

**Jobs and looks**

Each row below carries the job ID and, except for `SEARCH`, the track ID. The [job kind](08_resource_management.md#811-task-kinds-and-jobs) is `INIT` for initiation, `CONFIRM` for confirmation, `TRACK` for regular tracking or `SEARCH` for scheduled search. [Job transitions](08_resource_management.md#824-state-machine) determine which rows can follow a request.

For [dwell selection](08_resource_management.md#eq-08-001), the host predicts range at the later of event time and effective release. The range in `f2` can therefore differ from the range commanded at dispatch. Leave `f2` empty when no prediction is needed, including search, a fixed length and an update that retains the effective release. Also leave it empty when the predicted range is unavailable and the job takes the longest dwell. A new prediction can select the same length.

| Event | `qclass` | `source` | `logging.level` | When written | Fields |
|---|---|---|---|---|---|
| `CLAMP_MIN_REVISIT` | — | `DISPATCHER` | `L2` | A [minimum revisit clamp](08_resource_management.md#eq-08-002) raises the requested release, before the request or revision row. | `i1` = requested release, `i2` = adjusted release. |
| `JOB_REQUEST` | — | `DISPATCHER` | `L3` | Host creates a job. | `i1` = effective release, `i2` = original deadline, `f1` = dwell length, `f2` = range used for selection (m) if applicable, `reason` = `EXPLICIT` for supplied times or `PERIODIC` for times derived from a period, `tag` = job kind. |
| `JOB_UPDATE` | — | `DISPATCHER` | `L3` | Policy revises a waiting job. | `i1` = resulting release, `i2` = resulting deadline, `f1` = resulting dwell length, `f2` = range used for reselection (m) if applicable. |
| `JOB_RELEASE` | 7 | `DISPATCHER` | `L3` | Job enters the ready set, possibly after its release time. | `i1` = deadline, `i2` = dwell count, `tag` = job kind. |
| `LOOK_START` | — | `DISPATCHER` | `L3` | Job starts at dispatch. | `i1` = dwell count, `i2` = first dwell start, `f1` = dwell length, `tag` = job kind. |
| `LOOK_END` | 2 | `DISPATCHER` | `L3` | Job finishes, before its [job report](#1251-row-rules). | `i1` = job start, `i2` = signed lateness. |
| `DEADLINE_MISS` | — | `DISPATCHER` | `L2` | After the job report for a late completion of any job kind. | `i1` = lateness, `i2` = effective deadline. |
| `JOB_DISCARD` | — | `DISPATCHER` | `L2` | Waiting job expires. | `i1` = deadline, `reason` = `EXPIRY`. |
| `JOB_CANCEL` | — | `DISPATCHER` | `L2` | Host cancels a waiting job. | `reason` = `PLUGIN` for policy cancellation or `TRACK_END` for track termination. |
| `JOB_UNSERVED` | — | `DISPATCHER` | `L2` | Still waiting at $`T_{end}`$, in increasing job ID order. | `reason` = `PENDING` before release or `RELEASED` if ready. |

**Track initiation, updates and termination**

A track's *own look* is a look scheduled for that track. An update from another track's look is *opportunistic*. `TRACK_UPDATE` identifies each detection that contributed to an estimate. Its processing time is the look end, while `i2` distinguishes a filter correction from a position measurement accepted for a least-squares fit during acquisition (a *fix*).

| Event | `qclass` | `source` | `logging.level` | When written | Fields |
|---|---|---|---|---|---|
| `TRACK_INIT` | 5 | `TRACK_MGMT` | `L1` | A cue initiates a track. | Track, `reason` = `CUE`, `i1` = cue number. |
| `TRACK_CONFIRM` | 5 | `TRACK_MGMT` | `L1` | A live track reaches confirmation. | Track, `f1` = saved existence probability at confirmation, `tag` = [confirmation rule](07_tracker_track_management.md#mdl-trk-confirm-v1) (`IMMEDIATE`, `M-OF-N` or `EXISTENCE`). |
| `TRACK_UPDATE` | — | `TRACKER` | `L3` | Once per contributing detection in update order, including each member of an [`IPDA-PDA` gate](07_tracker_track_management.md#767-experimental-ipda-pda), or once for an accepted acquisition fix. | Track, detection, `i1` = 0 for own or 1 for opportunistic, `i2` = time of the corrected estimate, empty for a fix. `f1` = [combined squared distance](07_tracker_track_management.md#eq-07-032). When the gate uses multiple filter modes and its rule is not `COMBINED`, `f2` = [gate statistic](07_tracker_track_management.md#eq-07-064) and `tag` = the deciding mode (`CV`, `CT` or `CA`). |
| `UNASSOCIATED_DETECTION` | — | `TRACKER` | `L3` | Tracker leaves a detection unassigned. | Detection, job. |
| `PDEST_UPDATE` | — | `TRACK_MGMT` | `L3` | At look end after a [detection probability fit](07_tracker_track_management.md#mdl-trk-pdest-v1), including a fit that issued a warning. | Track, `i1` = window sample count, `i2` = iteration count, `f1`, `f2` = current fitted signal level and lower bound in dB, respectively. |
| `COVERAGE_EXIT` | — | `TRACK_MGMT` | `L1` | Track ends on a [predicted coverage exit](07_tracker_track_management.md#eq-07-059). | Track, `reason` = `FOV_ANGLE` (angle), `RANGE_WINDOW` (range) or `EARTH_BLOCK` (line of sight). For predicted range at least 1 m, `f1`, `f2`, `f3` = predicted range in m, bearing and elevation in rad. |
| `TRACK_DELETE` | — | `TRACK_MGMT` | `L1` | Any [other track end](07_tracker_track_management.md#7103-decision-order-and-effects), including scenario close. | Track, `reason` = end reason below, `i1` = consecutive missed detections, `f1` = existence probability if maintained. `f2`, `f3` = predicted range standard deviation in m and [normalized angular standard deviation](07_tracker_track_management.md#eq-07-058) if range is at least 1 m and horizontal distance at least $`10^{-6}`$ times range. `tag` = admission algorithm ID if set for `REJECT` or `SHED`. |

`TRACK_DELETE` distinguishes failed initiation (`INIT_FAIL`), a [deletion test](07_tracker_track_management.md#7101-primary-rules) on existence probability (`EXISTENCE`), consecutive missed detections (`COUNT_K`), score (`SCORE`), time without update (`NO_UPDATE`) or uncertainty (`COVARIANCE`), a policy decision (`REJECT` or `SHED`), and run end (`SCENARIO_END`).

**Admission and policy notifications**

PHAROS writes each `HOOK_*` row on delivery of its queue item, **before** any callback runs. The [routing rules](08_resource_management.md#86a2-hooks-and-timing) can give one item several recipients or none. For example, one confirmation can reach the admission owner and then the tracking policy. When a deferred track is admitted, the remaining callbacks run directly, without a second `HOOK_TRACK_CONFIRMED`.

| Event | `qclass` | `source` | `logging.level` | When written | Fields |
|---|---|---|---|---|---|
| `HOOK_TRACK_CONFIRMED` | 4 | `PLUGIN` | `L3` | Delivery of a confirmation. | Track. |
| `HOOK_LOOK_COMPLETE` | 4 | `PLUGIN` | `L3` | Completion delivery, including a [`LOOK_END` subscription](08_resource_management.md#86a2-hooks-and-timing) for a job without a tracking outcome. | Job, track except for `SEARCH`. |
| `HOOK_TRACK_DELETED` | 4 | `PLUGIN` | `L3` | Delivery of a confirmed track's deletion, excluding rejection and scenario end. For a track that ended while admission was deferred, this row requires the admission owner to subscribe to `TRACK_DELETED`. | Track, `reason` = `COVERAGE_EXIT` for predicted exit, otherwise the `TRACK_DELETE` reason. |
| `HOOK_JOB_DISCARDED` | 4 | `PLUGIN` | `L3` | Delivery of a discarded tracking job. | Track, job. |
| `TRACK_ADMISSION` | — | `PLUGIN` | `L1` | First [deferral](08_resource_management.md#admission-transitions) (`DEFER`), then explicit admission (`ADMIT`), timeout admission (`AUTO_ADMIT`) or rejection (`REJECT`) if resolved. | Track, `i1` = admission owner index, `reason` = transition. Only `DEFER` sets `i2`, the current time plus `policy.admission_defer_max_us`, or −1 if the sum reaches or exceeds the time-domain limit. |
| `TRACK_REJECT` | — | `PLUGIN` | `L1` | Policy refuses service, after `TRACK_DELETE`. | Track, `i1` = admission owner index if configured. |
| `TRACK_SHED` | — | `PLUGIN` | `L1` | Policy ends service on an admitted track, after `TRACK_DELETE`. | Track, `i1` = admission owner index if configured. |
| `PLUGIN_TIMER` | 6 | `PLUGIN` | `L3` | A [timer](08_resource_management.md#timer-delivery) fires, before the callback, even at zero delay. | `i1` = plug-in index, `i2` = tag interpreted as signed with the same 64 bits, hence negative from $`2^{63}`$. |
| `PLUGIN_COUNT` | — | `PLUGIN` | `L1` | At $`T_{end}`$ after all plug-ins finalize normally, once per declared counter in plug-in index order then declaration order. | `i1` = plug-in index, `f1` = total, `tag` = counter name. |

Decisions without a deferral, repeated deferrals and stale timeouts add no `TRACK_ADMISSION` row. Deferral and resolution in one callback still produce two rows. A timeout on a live deferred track produces `AUTO_ADMIT` followed by a [`W-PLG` warning](#warning-fields). There is no separate `ADMISSION_TIMEOUT` row.

**Search, decisions and beam time**

Scheduled search uses the job events above. Reserved search blocks and decision holds have no job ID. A start records the full end time even if the interval extends beyond the run.

| Event | `qclass` | `source` | `logging.level` | When written | Fields |
|---|---|---|---|---|---|
| `FRAME_BOUNDARY` | 6 | `SEARCH_MGR` | `L3` | Start of [scheduled search](08_resource_management.md#eq-08-024) frame processing. | `i1` = frame index from zero. |
| `BLOCK_START` | — | `SEARCH_MGR` | `L2` | Reserved search block starts. | `i1` = block index from zero, `i2` = end time. |
| `BLOCK_END` | — | `SEARCH_MGR` | `L2` | Reserved block ends. | `i1` = block index. |
| `DECISION_REPORT` | — | `PLUGIN` | `L2` | A plug-in reports a decision under any [overhead rule](08_resource_management.md#mdl-rrm-decovh-v1). | `i1` = plug-in index, `i2` = declared worst-case execution time, `tag` = decision kind. `reason` = `ZERO` (no charge), `RESERVE-ONLY` (account only) or `HOLD-DECLARED` (hold beam time). |
| `STOP_START` | — | `DISPATCHER` | `L2` | A decision hold segment starts. | `reason` = `DECISION`, `i1` = segment end time. |
| `STOP_END` | — | `DISPATCHER` | `L2` | Hold segment ends. | `reason` = `DECISION`. |

**Warnings, errors and run end**

For an unknown stop time (−1), `ERROR` and `RUN_END` use 0.

| Event | `qclass` | `source` | `logging.level` | When written | Fields |
|---|---|---|---|---|---|
| `PLUGIN_ERROR` | — | `PLUGIN` | `L1` | [Plug-in failure](08_resource_management.md#86b-errors). | `code` = `E-PLG`, `i1` = plug-in index. The first failed action per call in `STRICT` mode gives the [status token](08_resource_management.md#864-types-and-c-declarations) in `reason` and `hook:action` in `tag`. A zero-delay chain violation gives `ZERO_TIMER_LIMIT` and `hook:set_timer` once per call in either mode, then stops the run with `E-PLG PLUGIN_ZERO_TIMER_LIMIT`. An exception reported as `E-PLG PLUGIN_EXCEPTION` gives `EXCEPTION` and the hook name alone. |
| `WARNING` | — | Raising component | `L1` or `L3` by code | A runtime warning occurs. | `code` = [warning class](#warning-fields). Only `W-PLG` fills `reason`. |
| `SCENARIO_END` | 9 | `ENGINE` | `L1` | At $`T_{end}`$, before closing tracks and reporting unserved jobs. | `i1` = live target count, `i2` = live track count at entry. |
| `ERROR` | — | Raising component | `L1` | Just before `RUN_END` when the stop has an error code. | `code` = stop error class, `reason` = stop rule. No IDs or `tag`. |
| `RUN_END` | — | `ENGINE` | `L1` | At $`T_{end}`$ for success or the stop time for an abort. | `reason` = [status](#1213-completion-and-done) at emission (`OK`, `ABORT_PLUGIN`, `ABORT_NUMERIC`, `ABORT_RESOURCE`, `ABORT_IO` or `ABORT_USER`). |

<a id="warning-fields"></a>
**Warning fields.** Four warning classes require `logging.level` = `L3`.

| `code` | `logging.level` | `source` | When and additional fields |
|---|---|---|---|
| `W-SAMEBIN` | `L3` | `SENSOR` | With [`SUPERPOSE-ALL`](06_radar_sensor_model.md#mdl-rad-multitgt-v1) only, at look end for each dwell and bin with at least two contributors meeting the [power threshold](06_radar_sensor_model.md#eq-06-077). Job, `i1` = dwell start, `i2` = bin, `tag` = `MDL-RAD-MULTITGT-v1`. |
| `W-MONODOMAIN` | `L3` | `SENSOR` | At look end for a detection with an angle warning. Job, detection, `tag` = `MDL-RAD-MONOPULSE-v1`. |
| `W-BACKPRED` | `L3` | `TRACKER` | Track, at the operation using a backward prediction. |
| `W-NUMBOUND`, `W-PDEST` | `L3`, `L1` respectively | `TRACK_MGMT` | Track, when the detection probability fit reports a numerical bound or nonfinite result, respectively. |
| `W-CUEDUP` | `L1` | `TRACK_MGMT` | A cue passes a live track's gate. Track = the newly created track. |
| `W-POINTRMIN`, `W-POINTFOV` | `L1` | `DISPATCHER` | At [aim calculation](08_resource_management.md#eq-08-008). Job, track, `tag` = `MDL-RRM-POINTING-v1`. For the near-site substitute, `i1` = prediction time. For clipping, `f1`, `f2` = predicted bearing and elevation in rad before clipping. |
| `W-PLG` | `L1` | `PLUGIN` | `i1` = plug-in index, `reason` = [status token](08_resource_management.md#864-types-and-c-declarations), `i2` = its number. Each failed action in `LENIENT` mode gives its status and sets `tag` to `hook:action`. Admission timeout gives `ERR_NOT_ADMITTED` (9) and sets `tag` to `admission_timeout:<TrackId>`. |
| `W-CUEOUTCOV`, `W-UNCUED` | `L1` | `EVALUATOR` | Target, for a cue outside coverage or exposure ending without a cue, respectively. |
| `W-EVLRMIN`, `W-EVLBWCLAMP`, `W-NEESPD` | `L1` | `EVALUATOR` | Target and track. The first two warn once each per track, for an estimate below 1 m in range and a beamwidth argument clamp. The third follows the [covariance check](#eq-12-010). |

### 12.3.3 Columns

**Event identity.** `events.csv` always identifies the run, instant, event and source. Only queued events have a class.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `t_us` | µs | Processing or reporting time as specified in the [event table](#1232-event-table). |
| 3 | `event` | — | Recorded event name. |
| 4 | `qclass` | — | Queue processing class, empty for a derived record. |
| 5 | `source` | — | Emitting component. `ENGINE` handles the run, `TARGET_SIM` the targets, `SENSOR` the radar, `TRACKER` the estimates and `TRACK_MGMT` the track lifetime. `HOST_JOB`, `DISPATCHER` and `SEARCH_MGR` handle host requests, dispatch and search. `PLUGIN` denotes policy activity and `EVALUATOR` scoring. |

**Subjects and arguments.** Only the cells specified for the event or warning are populated. The [event table](#1232-event-table) defines the units and token values.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 6 | `target_id` | — | Target ID for target events, applicable evaluation warnings or a target-specific `CFG_WARNING`. |
| 7 | `track_id` | — | Track ID, including a tentative track. |
| 8 | `job_id` | — | Job ID across all kinds. |
| 9 | `det_id` | — | Detection ID in this run. |
| 10 | `reason` | — | Cause, state, transition, rule or status. |
| 11 | `code` | — | Warning or error class. |
| 12–13 | `i1`, `i2` | Event-specific | Integer arguments in order. |
| 14–16 | `f1`, `f2`, `f3` | Event-specific | Real arguments in order. |
| 17 | `tag` | — | Additional identifier, name or token. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-011"></a>REQ-LOG-011 | For the same sequence of events, changing `logging.level` shall preserve the contents and relative order of retained rows. Truth and cue rows shall contain no policy-dependent values. | Zero byte differences after filtering the event file at `logging.level` = `L3` by the event and warning thresholds for `logging.level` = `L1` and `L2`. For completed runs under [REQ-EXE-018](03_execution_semantics.md#req-exe-018), zero differences in truth and cue fields. | [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix][TST-LOG-004]` for filtering. [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-022]` compares `truth.csv` and all `CUE` fields across EDF, VKB and WB. |

## 12.4 dwells.csv and detections.csv

`dwells.csv` shows which targets contributed to a return and why the intended target might be absent from it. `detections.csv` shows which measurements reached the tracker and which tracks received them. Scheduled search occupies beam time without sending a command to the sensor, so neither file has search rows.

### 12.4.1 dwells.csv

A dwell produces one `dwells.csv` row per reported target, or a single row with empty target fields if there are none. The key within a run is (`job_id`, `idx`, `row`). Rows are in increasing order of `start_us`, then `row`. Minimum `logging.level` is `L3` ([schema](../../schemas/dwells.schema.toml)).

The sensor reports [contributors](06_radar_sensor_model.md#eq-06-039). Under `SUPERPOSE-ALL` these are all live targets in coverage and in the commanded range gate, even those far from the beam center. Under `OWN-ECHO` only the intended target can contribute. The evaluator's [binding](11_evaluation_metrics.md#eq-11-003) identifies the target a track is judged against. If the sensor omitted that target from a dwell, PHAROS adds a row for it, including in the look that ends the track. `truth_target_id` in [`looks.csv`](#1252-columns) names the same target. For a [pointing sample](11_evaluation_metrics.md#eq-11-020), absence from the first sensor dwell counts toward `n_norow` in [`targets.csv`](#1262-targetscsv) even if the extra row appears.

**Counting dwells and energy.** Columns 1–20 repeat for every target in the same dwell. Selecting `row` = 0 gives one row per dwell, including a dwell with no target. Count these rows and add `energy_j` over the same selection.

For example, suppose job 42 on a track bound to target 0 uses two dwells at 1,000,000 W with a pulse duration of 93.6 µs. Each dwell uses $`1{,}000{,}000\times93.6\times10^{-6}=93.6`$ J by [EQ-06-076](06_radar_sensor_model.md#eq-06-076). If targets 0 and 4 contribute in the first dwell and only target 0 in the second, three rows describe **two dwells and 187.2 J** [D].

| `job_id` | `idx` | `n_rows` | `row` | `truth_target_id` | `energy_j` | Count toward the total |
|---|---|---|---|---|---|---|
| 42 | 0 | 2 | 0 | 0 | 93.6 | Yes |
| 42 | 0 | 2 | 1 | 4 | 93.6 | No |
| 42 | 1 | 1 | 0 | 0 | 93.6 | Yes |

**Dwell and job.** Columns 2–16 describe the [dwell command](08_resource_management.md#83a3-remaining-dwell-command-fields) at dwell start. All are present.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `start_us` | µs | First dwell start plus $`\mathrm{idx}\,t_{d,J}`$, [EQ-08-003](08_resource_management.md#eq-08-003). |
| 3 | `end_us` | µs | Exclusive dwell end, `start_us` plus the selected duration $`t_{d,J}`$. |
| 4 | `idx` | — | Dwell index from zero within the look. |
| 5 | `k` | — | Number of dwells $`k`$ in the look. |
| 6 | `look_start_us` | µs | First dwell start $`t_s`$ of the look. |
| 7 | `task_kind` | — | [Job kind](08_resource_management.md#811-task-kinds-and-jobs) for initiation (`INIT`), confirmation (`CONFIRM`) or tracking (`TRACK`). |
| 8 | `track_id` | — | Track the look was scheduled for. |
| 9 | `job_id` | — | Job that issued this dwell. |

**Waveform and aim.** These settings are present and the same for every dwell in the look.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 10 | `waveform` | — | [Waveform ID](06_radar_sensor_model.md#mdl-rad-waveform-v1), 8. |
| 11 | `combine` | — | [Look rule](06_radar_sensor_model.md#mdl-rad-lookcomb-v1). `BLAIR-OR` tests each dwell separately. Noncoherent integration (`NCI`) sums powers over the look before testing. |
| 12–13 | `b_hat_rad`, `e_hat_rad` | rad | Commanded bearing and elevation after [clipping](08_resource_management.md#eq-08-011). |
| 14 | `r_hat_m` | m | Commanded center of the range gate. |
| 15 | `gate_half_m` | m | Distance from the center to either end of the gate. |
| 16 | `threshold_lin` | — | Linear [detection threshold](08_resource_management.md#eq-08-028) for the selected rule. |

**Energy, bins and counts.** Every dwell has these fields. A range bin is one interval of distance from the radar. Under `NCI`, a detection belongs to the first dwell for counting, even though its bin can appear in several dwells.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 17 | `energy_j` | J | Transmit energy for this dwell. |
| 18 | `n_bins_gate` | — | Number of [bins in the gate](06_radar_sensor_model.md#eq-06-038). |
| 19 | `n_bins_computed` | — | Number of bins evaluated explicitly in this dwell. This counts occupied bins for `BLAIR-OR` or their union over the look for `NCI`, excluding separately sampled false alarms. |
| 20 | `n_det` | — | Detections in the final look return with this `start_us` and `idx`, including false alarms. Later dwells under `NCI` have 0. |
| 21 | `n_rows` | — | Number of target rows in this dwell, including any added for the bound target. |
| 22 | `row` | — | Zero-based row number in increasing target ID order. With no target, `n_rows` and `row` are both 0. |

**Target and gate.** When `n_rows` is 0, all columns 23–45 are empty. Otherwise columns 23–25 and 27 always identify the target, its relation to the track and its [truth time](06_radar_sensor_model.md#eq-06-013). The test for exclusion stops at the first failure.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 23 | `truth_target_id` | — | Target ID for this row. |
| 24 | `truth_bound` | — | 1 for the target bound to the scheduled track, even if the look ends the track. 0 for every other target and in a look without a track. |
| 25 | `truth_in_gate` | — | 1 if the sensor included this target, 0 for an added row. |
| 26 | `truth_gate_reason` | — | Empty for a contributor. Otherwise `NOT_ALIVE` outside the lifetime, then the first [coverage failure](04_coordinates_earth.md#eq-04-038) for this look (`FOV_ANGLE`, `RANGE_WINDOW` or `EARTH_BLOCK`), then `RANGE_GATE` outside the gate. Range below 1 m gives `RANGE_WINDOW` before the angle test. |
| 27 | `truth_t_us` | µs | Time of the simulated state, this dwell's start. |
| 28 | `truth_range_m` | m | True [slant range](04_coordinates_earth.md#eq-04-009). Columns 28–31 require a live target with squared range at least 1 m². |
| 29–30 | `truth_b_rad`, `truth_e_rad` | rad | True bearing and elevation. |
| 31 | `truth_vr_mps` | m/s | True [range rate](04_coordinates_earth.md#eq-04-033), positive for increasing range. |

**Echo and observed power.** Columns 32–41 are present exactly when `truth_in_gate` = 1. The signal-to-noise ratios (SNRs) in columns 34 and 35 describe one target. Column 41 includes noise and every contributor in the bin.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 32 | `truth_bin` | — | Target's [bin index](06_radar_sensor_model.md#mdl-rad-range-v1) in this dwell. |
| 33 | `truth_rcs_m2` | m² | Sampled [radar cross section](05_target_models.md#mdl-tgt-rcsfluct-v1) in this dwell. |
| 34 | `truth_snr_mean_lin` | — | [Mean link SNR](06_radar_sensor_model.md#eq-06-007) at this range using the mean cross section at $`t_s`$, before pattern, projection and Doppler factors. |
| 35 | `truth_snr_inst_lin` | — | Individual noiseless SNR after these factors and fluctuation, half the squared magnitude of the target's [sum-channel voltage](06_radar_sensor_model.md#651-target-term). |
| 36 | `truth_sigma_lin` | — | Signed sum pattern voltage response at the target direction. |
| 37 | `truth_pointing_loss_db` | dB | Two-way [pointing loss](06_radar_sensor_model.md#eq-06-023) relative to the steered peak, with [EQ-06-087](06_radar_sensor_model.md#eq-06-087) for `GAUSS`. |
| 38 | `truth_scan_gain_db` | dB | Two-way steering gain relative to broadside, excluding the separate [projection factor](06_radar_sensor_model.md#eq-06-028). |
| 39 | `truth_doppler_loss_db` | dB | Loss from the [Doppler voltage factor](06_radar_sensor_model.md#eq-06-041), −20 times its base-10 logarithm. |
| 40 | `truth_illum` | — | Target's [illumination count](05_target_models.md#mdl-tgt-rcscorr-v1) before the increment at look end. |
| 41 | `truth_obs_snr_lin` | — | [Observed linear power](06_radar_sensor_model.md#eq-06-033) in this dwell alone, shared by all rows for this bin, even when the bin gives no detection. |

**Link to a detection.** Without a contributor all four fields are empty. With one, columns 43–45 also require a detection in its bin. The same detection ID can occur on several rows.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 42 | `truth_bin_det` | — | 1 if a detection has this bin in this dwell (`BLAIR-OR`) or in this look (`NCI`), 0 otherwise. |
| 43 | `truth_det_id` | — | Matching `det_id` in [`detections.csv`](#1242-detectionscsv). |
| 44–45 | `truth_n_contrib`, `truth_merged` | — | Contributor count and merged flag of that detection. |

### 12.4.2 detections.csv

Each `detections.csv` row is one sensor measurement, including a sampled false alarm. The key `det_id` increases from 1 throughout the run. Rows follow [ID order](#1284-record-emission-and-ordering). Within a look, `BLAIR-OR` orders detections by dwell then bin and `NCI` by bin. Minimum `logging.level` is `L3` ([schema](../../schemas/detections.schema.toml)).

**Three IDs answer different questions.** `track_id` identifies the track the look was scheduled for. `assoc_track_id` identifies the track that received the measurement. `truth_provenance` identifies the simulated target credited with the return. For example, a look on track 1 can give track 2 an opportunistic update while track 1 records a missed detection.

**Measurement identity.** All fields in this group are present. The dwell key for `NCI` points to the first dwell, even if the bin first gained a target later.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `det_id` | — | Detection ID. In [`dwells.csv`](#1241-dwellscsv), the rows of its contributing targets have it as `truth_det_id`. |
| 3–4 | `start_us`, `idx` | µs, — | Dwell start and zero-based index. `job_id` and `idx` identify the dwell in [`dwells.csv`](#1241-dwellscsv). |
| 5 | `look_start_us` | µs | First dwell start $`t_s`$. |
| 6 | `job_id` | — | Job that produced the measurement. |
| 7 | `task_kind` | — | Job kind (`INIT`, `CONFIRM` or `TRACK`), as in [`dwells.csv`](#1241-dwellscsv). |
| 8 | `track_id` | — | Scheduled track ID. |
| 9 | `k_int` | — | Dwells combined, 1 for `BLAIR-OR` or $`k`$ for `NCI`. |
| 10 | `bin` | — | Detected range bin, in the same numbering as `truth_bin`. |

**Measurement and uncertainty.** These columns remain populated for a false alarm, a domain warning or an unassigned detection. Angular fields occur in elevation, bearing order here.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 11 | `range_m` | m | Reported [range](06_radar_sensor_model.md#mdl-rad-range-v1), including any measurement error. |
| 12 | `snr_lin` | — | Linear detection statistic including noise, the observed dwell power or its sum across dwells for `NCI`. |
| 13–14 | `r_e_lin`, `r_b_lin` | — | Elevation and bearing [monopulse ratios](06_radar_sensor_model.md#eq-06-047) before correction, [combined](06_radar_sensor_model.md#eq-06-059) for `NCI`. When `GAUSS-249` samples angles, it derives equivalent ratios from them. |
| 15–16 | `e_rad`, `b_rad` | rad | Measured elevation and bearing. |
| 17–18 | `sigma_e_rad`, `sigma_b_rad` | rad | Reported standard deviations of elevation and bearing. |
| 19 | `rho_be` | — | Correlation of bearing and elevation measurement errors. |
| 20 | `sigma_r_m` | m | Reported range standard deviation. |
| 21 | `t_meas_us` | µs | [Measurement time](06_radar_sensor_model.md#eq-06-014), the dwell start or, for `NCI`, the mean of the dwell starts rounded down to whole µs. |
| 22 | `angle_src` | — | `MONOPULSE`, the sensor's angle source token for all variants. |
| 23 | `domain_warn` | — | 1 for an [angle domain warning](06_radar_sensor_model.md#eq-06-052), including rescaling in direction coordinates, otherwise 0. |

**Assignment.** The tracker always records a [use](07_tracker_track_management.md#765-dwell-groups-and-updates). Only an unassigned detection lacks a receiving track ID.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 24 | `assoc` | — | `OWN` for assignment to the scheduled track, `OPPORTUNISTIC` for another track with a filter and opportunistic updates enabled, `CONSUMED` for another recipient left unchanged, `NONE` for no assignment. |
| 25 | `assoc_track_id` | — | Track that received the detection. Empty for `NONE`, which also produces an [`UNASSOCIATED_DETECTION`](#1232-event-table) row. |

Under [`OWN-ECHO`](06_radar_sensor_model.md#mdl-rad-multitgt-v1) the only uses are `OWN` and `NONE`. Each detection has one contributor or, for a false alarm, zero. `truth_merged` is always 0.

Assignment alone does not establish a filter correction. During acquisition, only the first `OWN` detection in the look with `domain_warn` = 0 supplies a fix. A `CONSUMED` detection produces no `TRACK_UPDATE`. The [update join](#1254-updatescsv) identifies contributing measurements.

**Origin.** The sensor reports counts and flags for every detection. Only a false alarm lacks a target ID.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 26 | `truth_provenance` | — | [Origin target](06_radar_sensor_model.md#eq-06-040) with the greatest sum of contribution magnitudes for this bin over the dwell (`BLAIR-OR`) or look (`NCI`). The smallest target ID wins a tie. |
| 27 | `truth_merged` | — | 1 for two or more distinct contributing targets, otherwise 0. |
| 28 | `truth_false_alarm` | — | 1 for a [sampled false alarm](06_radar_sensor_model.md#mdl-rad-fa-v1) with zero contributors, otherwise 0. |
| 29 | `truth_n_contrib` | — | Distinct contributors in the detecting dwell or, for `NCI`, in the union over the look, capped at 255. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-012"></a>REQ-LOG-012 | At `logging.level` = `L3`, `dwells.csv` and `detections.csv` shall record the sensor's command, gate, threshold, geometry, losses and observed signal values in the columns defined above. | In-gate pointing loss and scan gain within $`10^{-9}`$ dB of recomputation in `SCN-ARC-SINGLE` and `SCN-BLAIR-T1`. For 174 `BLAIR-OR` rows, `truth_bin_det` equals the result of `truth_obs_snr_lin > threshold_lin`. With a 2,000 µs offset, `look_start_us` equals job start plus 2,000 µs in every checked row. Unassigned detections match the `UNASSOCIATED_DETECTION` count and have no recipient. | [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]` for dwells and [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration]` for assignment. |

## 12.5 looks.csv and updates.csv

Within a run, `job_id` links a job in `looks.csv` to its measurements in [`detections.csv`](#1242-detectionscsv) and its filter corrections in [`updates.csv`](#1254-updatescsv). One job can produce several corrections, including corrections on other tracks.

### 12.5.1 Row rules

`looks.csv` gives the request, timing and outcome of each job, including jobs that never started. In an `OK` run there is one row per `job_id`, in the order the rows close. Minimum `logging.level` is `L2` ([schema](../../schemas/looks.schema.toml)). Reserved search and decision holds appear as [interval events](#1232-event-table).

The row opens at the *job report* (`t_term_us`), when the job completes, expires, is canceled or is left waiting at run end. The row closes at the end of the queue item, dispatch or idle callback that reported the job. If `LOOK_END` queued `HOOK_LOOK_COMPLETE` for that job, the row waits until the end of that delivery. This can include initiation, confirmation and search under an [`IPolicy` subscription](08_resource_management.md#86a2-hooks-and-timing).

Two groups of columns capture what happened while the row was open.

- The `next_*` columns describe the first job created on the same track during that interval, with its settings at closure even if revised or canceled. A job already waiting at the report and a replacement requested from a later discard callback both fall outside the interval.
- `n_decisions` counts every decision reported in that interval, regardless of track. One decision can count in several rows.

Rows due together close in report order. At [scenario end](#alg-12-1b), unstarted jobs keep their waiting states. A stopped run can lack rows for jobs still in progress or awaiting closure. The [truth comparison](#truth-time) can refer to a different instant than `t_term_us`.
At `L3`, `LOOK_START` gives the count and dwell length even if a stop interrupts the look before its row closes.

### 12.5.2 Columns

**Job identity and state.** Every `looks.csv` row carries the job ID, kind and [state](08_resource_management.md#824-state-machine). Search has no track, and only a completed job on a track has a look number. An empty end cause means the job finished.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `job_id` | — | Creation number from 1, shared across job kinds. |
| 3 | `task_kind` | — | `INIT` for acquisition, `CONFIRM` for confirmation, `TRACK` for tracking or `SEARCH` for a scheduled search cell. |
| 4 | `track_id` | — | Scheduled track, including its actual ID during initiation and confirmation. |
| 5 | `look_no` | — | Number of this start on the track, from 1 across all three track job kinds. |
| 6 | `job_state` | — | `DONE` if completed, `DISCARDED` if expired, `CANCELLED` if withdrawn. At run end `PENDING` means still awaiting release and `RELEASED` means ready. `RUNNING` never appears. |
| 7 | `end_cause` | — | `EXPIRY` for discard, `PLUGIN` or `TRACK_END` for cancellation by the policy or on track termination, `SCENARIO_END` for either waiting state. |

**Request and timing.** A job that never ran keeps its request time, both releases, deadline, report time, dwell count and duration per dwell. It has no start, end, lateness, start delay or interval. A completed job reports the settings in force at execution.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 8 | `t_req_us` | µs | Job creation time. A revision preserves this time. |
| 9 | `release_req_us` | µs | Last requested release $`r^{req}_J`$ before the [minimum revisit clamp](08_resource_management.md#eq-08-002), including any revision. |
| 10 | `release_us` | µs | Effective release $`r_J`$. A release in the past stays here even if the release event occurs later. |
| 11 | `deadline_us` | µs | Effective absolute deadline $`d_J`$ for completion. The [original deadline](#1201-principles) can differ. |
| 12 | `start_us` | µs | Start $`s_J`$ at dispatch, when the job takes the antenna. |
| 13 | `end_us` | µs | Completion $`f_J`$, the exclusive end of the last dwell, [EQ-08-003](08_resource_management.md#eq-08-003). |
| 14 | `t_term_us` | µs | Report time. Equals `end_us` for `DONE`, expiry or cancellation time for a discarded or canceled job, and $`T_{end}`$ for a job still waiting. |
| 15 | `lateness_us` | µs | Signed lateness $`f_J-d_J`$. Positive means a deadline miss, zero exactly on time and negative early. |
| 16 | `start_delay_us` | µs | Start delay $`s_J-r_J`$, measured from effective release. |
| 17 | `interval_us` | µs | Time between this start and the previous start on the same track, including initiation and confirmation. Empty for the first start or search. |
| 18 | `rel_deadline_us` | µs | Effective relative deadline $`d_J-r_J`$. A clamp can make this negative. |
| 19 | `k` | — | Resolved dwell count $`k`$, including edits. Multiply by `dwell_us` (column 126) and add one switch to obtain [execution time](08_resource_management.md#eq-08-001). |
| 20 | `clamped` | — | 1 if $`r_J>r^{req}_J`$ at reporting, otherwise 0. Each clamp has a `CLAMP_MIN_REVISIT` row. |

The [deadline-miss ratios](11_evaluation_metrics.md#eq-11-029) also count unstarted `TRACK` and `SEARCH` jobs reported after their deadlines, even though `lateness_us` is empty. No column stores the requested period. For a [periodic request](08_resource_management.md#851-release-rules) that was neither clamped nor revised, `rel_deadline_us` equals that period.

**Successor and decisions.** Columns 21–24 describe the [first qualifying request](#1251-row-rules) at closure. All four are empty for search or if no such request occurred. The decision count is always present.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 21 | `next_release_us` | µs | Next effective release. |
| 22 | `next_deadline_us` | µs | Next effective deadline. |
| 23 | `next_k` | — | Next dwell count. |
| 24 | `next_waveform` | — | Next waveform ID. |
| 25 | `n_decisions` | — | Number of decision reports while this row was open. |

**Waveforms and aim.** Every row has a combining rule. Only `DONE` fills the executed waveform IDs, including for search. Columns 33–37 require a completed job on a track.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 26–30 | `wf0` to `wf4` | — | Waveform ID 8 for the first $`k`$ entries in dwell order. Unused entries are empty. |
| 31 | `wf5` | — | Always empty. The maximum is five dwells. |
| 32 | `combine` | — | `BLAIR-OR` for separate dwell tests or `NCI` for summed power, as in [`dwells.csv`](#1241-dwellscsv). |
| 33 | `aim_t_us` | µs | First dwell start $`t_s`$, even for a command stored under [`REQUEST-TIME`](08_resource_management.md#eq-08-010). |
| 34 | `aim_r_m` | m | Range gate center of the first command. |
| 35–36 | `aim_b_rad`, `aim_e_rad` | rad | Commanded bearing and elevation. |
| 37 | `threshold_lin` | — | Linear detection threshold for the look. |

**Assignment and signal.** Columns 38–97 are empty unless the job completed on a track. A *hit* means at least one assignment to that track. Without a hit, columns 40–60 are empty. With several assignments, the selected detection is the first in dwell order for global nearest neighbor (`GNN`). For an [`IPDA-PDA` update](07_tracker_track_management.md#767-experimental-ipda-pda) it is the representative with the smallest gate statistic, breaking ties by the first bin.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 38 | `detected` | — | 1 for a hit, 0 for a missed detection. A detection assigned to another track cannot make this a hit. |
| 39 | `n_det_assigned` | — | Number of detections assigned to the scheduled track, including any omitted from a correction. |
| 40 | `det_id` | — | ID of the selected detection in [`detections.csv`](#1242-detectionscsv). |
| 41–45 | `y0_lin` to `y4_lin` | — | For `BLAIR-OR`, first assigned linear power at each zero-based dwell index. For `NCI`, only `y0_lin` holds the assigned sum. A probabilistic update puts only the representative's statistic in `y0_lin`. Unused indices and dwells without assignment are empty. |
| 46 | `y5_lin` | — | Always empty, like `wf5`. |
| 47 | `snr_lin` | — | Selected detection's linear statistic, including noise. |
| 48 | `nis` | — | Normalized innovation squared (NIS), the [combined-prediction statistic](07_tracker_track_management.md#eq-07-032) of that detection. |
| 49 | `nis_dim` | — | NIS dimension, 3 even if the filter uses fewer measurement components. |

**Measurement and innovation.** All fields in this group refer to the selected detection. They are empty if there is none. The innovation is the difference between a measurement and its prediction.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 50 | `meas_t_us` | µs | Measurement time, `t_meas_us` in `detections.csv`. |
| 51 | `meas_r_m` | m | Measured range. |
| 52–53 | `meas_b_rad`, `meas_e_rad` | rad | Measured bearing and elevation, in that order. |
| 54 | `sigma_r_m` | m | Range standard deviation. |
| 55–56 | `sigma_b_rad`, `sigma_e_rad` | rad | Bearing and elevation standard deviations. |
| 57 | `rho_be` | — | Correlation of bearing and elevation errors. |
| 58 | `innov_r_m` | m | Range innovation, [EQ-12-006](#eq-12-006). |
| 59–60 | `innov_b_rad`, `innov_e_rad` | rad | Bearing and elevation innovations. |

**Track estimate after the look.** The *posterior* is the estimate after processing a measurement. Columns 61–91 hold the last [combined posterior](07_tracker_track_management.md#eq-07-031) if the look corrected the scheduled track's interacting multiple model (IMM) filter or [initialized it](07_tracker_track_management.md#eq-07-039). Otherwise they are empty, including after a least-squares fix alone. A correction can use a later detection than the one in column 40.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 61 | `t_post_us` | µs | Time of the last own correction in the look, or the reference time of the last fix at filter start. |
| 62–64 | `x_e_m`, `x_n_m`, `x_u_m` | m | Estimated position in site east, north and up (ENU) order. |
| 65–67 | `v_e_mps`, `v_n_mps`, `v_u_mps` | m/s | Estimated velocity in the same order. |
| 68–88 | `cov_00` to `cov_55` | m², m²/s, m²/s² | Upper triangle of the position and velocity covariance in [EQ-12-005](#eq-12-005) order. |
| 89–91 | `mu_0`, `mu_1`, `mu_2` | — | Motion model probabilities in `logmeta.tracker_modes` order from the manifest. Unused modes are empty. |

**Track management.** A completed look on a track always reports the counts and deletion decision. The probabilities depend on the stage of [track management](07_tracker_track_management.md#782-update-timing), and a reason appears only for deletion.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 92 | `p_exist` | — | Existence probability after the look, empty until the track maintains one. It can first appear on the look that starts existence-based confirmation or confirms the track. |
| 93 | `pd_hat_used` | — | Detection probability used for the existence calculation, empty unless the track was already confirmed or in existence-based confirmation when the look was processed. |
| 94 | `cons_miss` | — | Count of own missed detections since the last own hit or [opportunistic update](07_tracker_track_management.md#766-opportunistic-updates-and-unassociated-detections). Includes this look and is zero on a hit. |
| 95 | `n_opp_updates` | — | Distinct other tracks receiving [opportunistic updates](07_tracker_track_management.md#766-opportunistic-updates-and-unassociated-detections), counted once each across the look. |
| 96 | `deleted` | — | 1 if this look's own track management decision ends the track, 0 otherwise. A later policy action is separate. |
| 97 | `delete_reason` | — | `INIT_FAIL`, `COVERAGE_EXIT` or the [deletion test](#1232-event-table) that ended the track (`EXISTENCE`, `COUNT_K`, `SCORE`, `NO_UPDATE` or `COVARIANCE`). Policy and scenario ends (`REJECT`, `SHED`, `SCENARIO_END`) do not arise from this decision. |

**Bound target and pointing.** Column 98 can be present even for an unstarted job. Columns 99–107 require a completed look with a bound target alive at `aim_t_us` and at least 1 m from the radar then. Neither a detection nor a coverage check is required.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 98 | `truth_target_id` | — | ID of the target [bound to the track](11_evaluation_metrics.md#eq-11-003) even if the look ended the track. Empty for search. |
| 99 | `truth_aim_r_m` | m | True range at the first dwell start. |
| 100–101 | `truth_aim_b_rad`, `truth_aim_e_rad` | rad | True bearing and elevation then. |
| 102 | `aim_err_r_m` | m | Commanded range minus true range, [EQ-11-020](11_evaluation_metrics.md#eq-11-020). |
| 103–104 | `aim_err_b_rad`, `aim_err_e_rad` | rad | Command minus truth in bearing (wrapped) and elevation. |
| 105 | `aim_err_cross_m` | m | Cross-range pointing error, true range times the angular separation. |
| 106–107 | `aim_err_b_bw`, `aim_err_e_bw` | — | Signed bearing and elevation errors divided by the respective two-way beamwidths at the commanded direction. |

**State comparison.** A completed look with a bound target has a comparison time even if that time falls outside the target's lifetime. Columns 109–119 require live truth at that time. Normalized estimation error squared (NEES) tests the error against the estimate's covariance.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 108 | `truth_t_us` | µs | Time of the estimate to compare, selected by the [truth-time table](#truth-time). |
| 109–111 | `truth_p_e_m`, `truth_p_n_m`, `truth_p_u_m` | m | True ENU position then. |
| 112–114 | `truth_v_e_mps`, `truth_v_n_mps`, `truth_v_u_mps` | m/s | True ENU velocity then. |
| 115 | `truth_a_mps2` | m/s² | Magnitude of true acceleration, [EQ-11-022](11_evaluation_metrics.md#eq-11-022). |
| 116 | `est_err_pos_m` | m | Magnitude of position error, [EQ-12-010](#eq-12-010). |
| 117 | `est_err_vel_mps` | m/s | Magnitude of velocity error. |
| 118–119 | `nees3`, `nees6` | — | Raw position and full position–velocity NEES. Both require a correction or fix from this job and successful [covariance checks](#eq-12-010). |

**Loss and maneuver flags.** The evaluator records a [position-error loss](11_evaluation_metrics.md#mdl-evl-lost-v1) as `F1`.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 120 | `f1_pre_ok` | — | [First-dwell check](11_evaluation_metrics.md#first-dwell-checks) on a `TRACK` look for the target's primary track. 1 for a pass, 0 for loss. Empty if no check ran, for example outside coverage or after scoring ended for that target. |
| 121 | `f1_lost` | — | 1 if the evaluator has recorded `F1` for the bound target by row closure, otherwise 0. Empty for search. |
| 122–125 | `man0`, `man1`, `man2`, `man3` | — | [Maneuver flags](11_evaluation_metrics.md#eq-11-022) at `truth_t_us` in `evaluation.acc.maneuver_thr_mps2` order, including any configured hold. Empty for unused thresholds or without live truth at that time. |

**Dwell length.** The last column belongs to the job. It remains visible when the display hides target truth.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 126 | `dwell_us` | µs | Final integer duration per dwell, required for every job, including canceled, discarded and unserved jobs. Scheduled search uses the shortest duration. |

**Example.** A tracking request can arrive at the same time as the preceding job's completion and still leave that job's successor fields empty. Take [`SCN-ARC-SINGLE`](../../scenarios/scn_arc_single.toml) with master seed $`M=1`$, run index $`r=0`$, `logging.level` = `L3` and the other settings unchanged. The antenna is free at both releases. Track 1's eighth initiation job finishes acquisition and confirms the track. Times in the table are in µs [D].

| Job | Kind | `t_req_us` | `release_us` | `deadline_us` | `start_us` | `end_us` | `next_release_us` |
|---|---|---|---|---|---|---|---|
| 8 | `INIT` | 601,000 | 700,000 | 800,000 | 700,000 | 701,000 | Empty |
| 9 | `TRACK` | 701,000 | 1,700,000 | 2,700,000 | 1,700,000 | 1,702,000 | 2,700,000 |

Job 7 starts at 600,000 and finishes after one 1,000 µs dwell, so the request for job 8 arrives at 601,000. With a 100,000 µs [host interval and relative deadline](08_resource_management.md#eq-08-030), job 8 starts at 700,000 and finishes at 701,000. Its row closes before the tracking policy requests job 9 during `HOOK_TRACK_CONFIRMED` at 701,000. The [first tracking window](09_scheduling_algorithms.md#eq-09-001) adds the configured 1,000,000 µs period to 700,000 for release and another period for the deadline.

Job 9 starts on release, so its delay is zero. Two 1,000 µs dwells give a finish of 1,702,000 and lateness of $`1{,}702{,}000-2{,}700{,}000=-998{,}000`$ µs. Its completion callback requests job 10 while the row is open. [EQ-08-015](08_resource_management.md#eq-08-015) takes the largest of the current deadline (2,700,000), completion (1,702,000) and the start plus the minimum revisit interval (1,700,000 + 100,000). Thus `next_release_us` is 2,700,000 and adding one period gives `next_deadline_us` = 3,700,000.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-013"></a>REQ-LOG-013 | In an `OK` run at effective `logging.level` = `L2` or higher, `looks.csv` shall contain one row per `TRACK`, `INIT`, `CONFIRM` or `SEARCH` job. | In seven single-target runs at `logging.level` = `L3`, unique job IDs and as many rows as `LOOK_END`, `JOB_CANCEL`, `JOB_DISCARD` and `JOB_UNSERVED` events combined. The scheduled search case also checks empty track, hit and binding fields for search. | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration]` |

### 12.5.3 Equations for derived columns

`looks.csv` and `updates.csv` use the same conventions for covariance and innovations. To compare an estimate with truth, first identify which measurement, if any, changed the estimate.

<a id="eq-12-005"></a>
**EQ-12-005 Covariance index** [D]

```math
\pi(i,j)=6i-\frac{i(i-1)}{2}+(j-i),\qquad 0\le i\le j\le5
```

Index the combined posterior covariance by row $`i`$ and column $`j`$ from zero, using the three ENU positions followed by the three ENU velocities. The offset $`\pi(i,j)`$ in [`p_ut`](#track1) gives the position of `cov_ij` in upper triangle order. Add the offset to column 68 of `looks.csv` or 26 of `updates.csv`. For example, `cov_11` has offset 6 and occupies columns 74 and 32, respectively.

<a id="eq-12-006"></a>
**EQ-12-006 Measurement innovations** [D]

```math
\nu_r=r^{m}-\hat r^{-}(t_m),\qquad
\nu_b=\mathrm{wrap}\big(b^{m}-\hat b^{-}(t_m)\big),\qquad
\nu_e=e^{m}-\hat e^{-}(t_m)
```

Here $`r^m,b^m,e^m`$ are measured range, bearing and elevation. The hatted terms are the predicted measurements at measurement time $`t_m`$. Every gate variant uses the [combined prediction](07_tracker_track_management.md#eq-07-027) for these columns, or the [acquisition prediction](07_tracker_track_management.md#eq-07-038) before filter start. Only the bearing difference is [wrapped](04_coordinates_earth.md#eq-04-011).

<a id="truth-time"></a>
**Truth time.** Pointing errors compare the first command with truth at `aim_t_us`. For state errors in `looks.csv`, the comparison time depends on how the scheduled track used the measurements.

| Case | Posterior in `looks.csv` | Estimate and comparison time $`t_e`$ (`truth_t_us`) |
|---|---|---|
| Filter correction on the scheduled track | Last combined posterior | That posterior at its `t_post_us`. |
| Acquisition fix before filter start | Empty | Least-squares fit at the measurement time of the [accepted fix](07_tracker_track_management.md#774-acquisition-look-outcome). The fix has no `updates.csv` row. |
| Filter starts on the accepted fix | Initial IMM state | Least-squares fit at the fix time. |
| Completed look with no correction or fix for the scheduled track, including a missed detection | Empty | Combined prediction, or the [acquisition prediction](07_tracker_track_management.md#eq-07-038) before filter start, for the first dwell start `aim_t_us`. Both use the estimate available at dispatch, even with `REQUEST-TIME` pointing. |
| Search or unstarted job | Empty | No comparison time or state error. |

Each `updates.csv` row compares one correction's combined posterior at its own `t_post_us`. With live truth, the [track summary](#1261-trackscsv) counts one error sample in `n_err` per look that produced a correction or fix for the scheduled track.

<a id="eq-12-010"></a>
**EQ-12-010 Estimation errors** [D]

```math
\epsilon_p=\big\lVert\hat{\mathbf p}(t_e)-\mathbf p^{tr}(t_e)\big\rVert,\qquad
\epsilon_v=\big\lVert\hat{\mathbf v}(t_e)-\mathbf v^{tr}(t_e)\big\rVert
```

Hats denote estimated position and velocity. The superscript $`tr`$ identifies the bound target's true state. Each error is the square root of the sum of squared ENU component differences at $`t_e`$.

For a correction or fix, `nees3` and `nees6` use the [raw quadratic forms](11_evaluation_metrics.md#eq-11-021) for position and for all six components. If Cholesky factorization of either covariance fails, both cells stay empty and the error magnitudes remain. A failure in a look or metric sample also produces `W-NEESPD`, once per track and estimate time.

### 12.5.4 updates.csv

`updates.csv` gives one row per filter correction, own or opportunistic. The key within a run is (`track_id`, `det_id`), using the first contributing detection. Rows follow [`track/1` `UPDATE` order](#1284-record-emission-and-ordering). Minimum `logging.level` is `L3` ([schema](../../schemas/updates.schema.toml)). Acquisition fixes and filter initialization have no rows here.

Within each [measurement-time group](07_tracker_track_management.md#765-dwell-groups-and-updates), corrections follow increasing recipient track ID. `GNN` uses one detection per correction. Under `IPDA-PDA`, the entire nonempty gate set gives one correction. Its **first bin** supplies `det_id` and the innovation fields, even when another bin supplies the representative in `looks.csv`.

**Joining the files.** Within one run, `job_id` identifies the [look](#1251-row-rules), `track_id` the [recipient track](#1261-trackscsv) and `det_id` the [first detection](#1242-detectionscsv), whose `assoc_track_id` is this track. The `n_det` contributing detections appear in consecutive `TRACK_UPDATE` rows in [`events.csv`](#1232-event-table) starting with this track and detection. They share the track ID and `t_us`, and their `i2` equals `t_post_us`.

**Identity and times.** All eight fields are present. The processing time can be later than the estimate time.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `t_us` | µs | Processing time at `LOOK_END`. |
| 3 | `track_id` | — | Track corrected. |
| 4 | `job_id` | — | Job that produced the detections. |
| 5 | `det_id` | — | First contributing detection in bin order. |
| 6 | `n_det` | — | Number of detections used in this correction. |
| 7 | `opportunistic` | — | 0 for the scheduled track, 1 for another track. |
| 8 | `t_post_us` | µs | Posterior time, the group's measurement time. |

**Innovation and covariance.** Columns 9–19 always describe the first detection against the combined prediction. To reproduce [the gate calculation](07_tracker_track_management.md#eq-07-032), read `innov_cov_ij` as $`S_{ji}`$ of the innovation covariance $`\mathbf S_c`$ in range, bearing, elevation order, with indices from zero. The factorization takes the lower triangle directly, without averaging the two halves.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 9 | `nis` | — | Three-component NIS. |
| 10 | `nis_dim` | — | Always 3, including for a partial measurement correction. |
| 11 | `innov_r_m` | m | Range innovation, [EQ-12-006](#eq-12-006). |
| 12–13 | `innov_b_rad`, `innov_e_rad` | rad | Bearing and elevation innovations. |
| 14 | `innov_cov_00` | m² | Range variance. |
| 15–16 | `innov_cov_01`, `innov_cov_02` | m·rad | Bearing–range and elevation–range covariances. |
| 17 | `innov_cov_11` | rad² | Bearing variance. |
| 18 | `innov_cov_12` | rad² | Elevation–bearing covariance. |
| 19 | `innov_cov_22` | rad² | Elevation variance. |

**Posterior and track status.** The combined state and covariance follow this correction. Unused modes are empty, as is `p_exist` for a track that does not maintain an existence probability.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 20–22 | `x_e_m`, `x_n_m`, `x_u_m` | m | Estimated ENU position at `t_post_us`. |
| 23–25 | `v_e_mps`, `v_n_mps`, `v_u_mps` | m/s | Estimated ENU velocity then. |
| 26–46 | `cov_00` to `cov_55` | m², m²/s, m²/s² | Upper triangle of the state covariance in [EQ-12-005](#eq-12-005) order. |
| 47–49 | `mu_0`, `mu_1`, `mu_2` | — | Mode probabilities in `logmeta.tracker_modes` order. |
| 50 | `p_exist` | — | Existence probability at record time. For an [opportunistic hit](07_tracker_track_management.md#766-opportunistic-updates-and-unassociated-detections), the first group to assign a detection to this track updates the probability after writing this row. Later groups see the result. For the scheduled track, the existence update follows all groups. |

**Truth and errors.** Without live truth at `t_post_us`, only the target ID remains.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 51 | `truth_target_id` | — | Target bound to the recipient at row time. |
| 52–54 | `truth_p_e_m`, `truth_p_n_m`, `truth_p_u_m` | m | True ENU position at `t_post_us`. |
| 55–57 | `truth_v_e_mps`, `truth_v_n_mps`, `truth_v_u_mps` | m/s | True ENU velocity then. |
| 58–59 | `est_err_pos_m`, `est_err_vel_mps` | m, m/s | Position and velocity error magnitudes, [EQ-12-010](#eq-12-010). |
| 60–61 | `nees3`, `nees6` | — | Raw position and full state NEES, both empty on a [failed covariance check](#eq-12-010). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-028"></a>REQ-LOG-028 | In an `OK` run at `logging.level` = `L3`, `updates.csv` shall contain exactly one row per `track/1` `UPDATE` record in record order. | In seven single-target runs, the row count plus missed detections plus one each of `INIT`, `INIT_STATE`, `CONFIRM` and `END` equals the track stream count. Keys are unique and no `INIT` detection occurs here. The innovation covariance test checks all six entries and reproduces NIS bit for bit. | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration]` and [test_rows.cpp](../../tests/unit/tracker/test_rows.cpp) `[tracker][rows]`. The integration test checks row order against non-acquisition `TRACK_UPDATE` events. The tracker test compares encoded `UPDATE` keys with the row parts of an own-track update, an opportunistic update and two updates with multiple detections. |

## 12.6 tracks.csv, targets.csv, truth.csv, summary.csv, eval_events.csv, quant.csv, grid_err.csv, gospa.csv

The row descriptions assume a completed run. For a stopped run, see [which rows remain](#1213-completion-and-done).

To find a target's outcome, start with its `target_id` in [`targets.csv`](#1262-targetscsv). When present, `primary_track_id` matches `track_id` in [`tracks.csv`](#1261-trackscsv) for the confirmed track used to score it. In the other direction, `bind_target_id` identifies the target that supplied the cue, even for an unconfirmed track.

A track can continue after `F1` (loss by position error), so its `t_end_us` in [`tracks.csv`](#1261-trackscsv) can be later than the target's `t_evt_us`. [`eval_events.csv`](#1265-eval_eventscsv) keeps the `F1` judgment even if a later exclusion replaces the outcome.

### 12.6.1 tracks.csv

This file shows how much service each track received and why it ended. At run end PHAROS writes one row per created track, keyed and sorted by increasing `track_id`, including tracks that never reached confirmation. Minimum `logging.level` is `L1` ([schema](../../schemas/tracks.schema.toml)).

**Lifetime.** Only the confirmation time and final existence probability can be empty.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `track_id` | — | Track ID. |
| 3 | `init_cause` | — | `CUE` means the target's initial position report started the track. |
| 4 | `t_create_us` | µs | Track creation time. |
| 5 | `t_confirm_us` | µs | Confirmation time, empty if never confirmed. |
| 6 | `t_end_us` | µs | Time the track ended, including closure at run end. |
| 7 | `end_reason` | — | [End reason](07_tracker_track_management.md#7103-decision-order-and-effects). `EXISTENCE`, `COUNT_K`, `SCORE`, `NO_UPDATE` or `COVARIANCE` identifies the deletion test. `COVERAGE_EXIT` means predicted departure, `SHED` a policy drop, `REJECT` refusal of admission, `INIT_FAIL` failed initiation or confirmation and `SCENARIO_END` closure at run end. |
| 8 | `end_status` | — | `INIT` if still tentative at termination, `CONFIRMED` otherwise. |
| 20 | `p_exist_end` | — | Last [existence probability](07_tracker_track_management.md#mdl-trk-exist-v1). Present only after confirmation or during the confirmation phase under `EXISTENCE`. |
| 32 | `class_id` | — | Track class name. |

**Service.** An *own look* is a completed job directed at this track, including initiation and confirmation. Both interval columns are empty with fewer than two own looks. The other totals are present even when zero.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 9 | `n_looks` | — | Own looks. |
| 10 | `n_hits` | — | Own looks with at least one detection assigned to the track. |
| 11 | `n_misses` | — | Own looks with a missed detection, `n_looks` minus `n_hits`. |
| 12 | `n_opp` | — | Looks on other tracks with detections assigned here for opportunistic updating, counted once per look. |
| 13 | `n_cancelled` | — | Jobs canceled on this track, including cancellations at termination. |
| 14 | `n_discarded` | — | Jobs discarded at expiry. |
| 15 | `max_cons_miss` | — | Largest consecutive missed-detection count after an own look. An opportunistic update also resets the current count. |
| 16 | `max_interval_us` | µs | Longest gap between successive own job starts. |
| 17 | `mean_interval_us` | µs | Difference between last and first starts divided by the number of gaps (`n_looks` minus one). |
| 18 | `beam_us` | µs | Sum of [completion time minus start time](08_resource_management.md#eq-08-003) for own looks. |
| 19 | `energy_j` | J | Sum of [dwell energies](06_radar_sensor_model.md#eq-06-076) from 0.0 in look order, then dwell order. |

**Evaluation.** These columns link the track to its target and the target's score. Only a primary track can have a misassociation time.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 21 | `bind_target_id` | — | ID of the target that supplied the cue. Target ID 0 is valid. |
| 22 | `track_role` | — | [Role and counts, metrics 59–60](11_evaluation_metrics.md#eq-11-003). `UNCONFIRMED` if never confirmed. For confirmed tracks, `PRIMARY` means selected for scoring, `REDUNDANT` bound but not selected and `FALSE_TRACK` unbound. Cue binding rules out `FALSE_TRACK` in a run. |
| 23 | `t_mis_us` | µs | Time of the first [misassociation marker, metric 55](11_evaluation_metrics.md#eq-11-004), empty without a marker. |
| 24 | `n_swap` | — | [Assignment swaps](11_evaluation_metrics.md#eq-11-005) of this track. Metric 56 totals swaps across confirmed tracks. |
| 25–27 | `target_state`, `target_cause`, `target_sub` | — | Bound target's `state`, `cause` and `sub` from [the outcome table](#target-outcome). |
| 28 | `target_t_evt_us` | µs | Bound target's `t_evt_us`. |

**Track errors.** Each own look contributes at most one sample. The sample uses the last own update for that job if the bound target is alive at the update time. This includes a least-squares acquisition fix even though it has no [`updates.csv` row](#1254-updatescsv). A prediction, filter initialization alone or an opportunistic update contributes none. Without samples both root mean square errors are empty.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 29 | `rmse_pos_m` | m | Position error, root mean square over the `n_err` samples. |
| 30 | `rmse_vel_mps` | m/s | Velocity error over the same samples, also root mean square. |
| 31 | `n_err` | — | Number of contributing looks. |

For position and velocity separately, sum the squared vector norms used in [EQ-12-010](#eq-12-010) in look order, divide by `n_err` and take the square root. These track diagnostics include initiation and are independent of the [accuracy set](11_evaluation_metrics.md#mdl-evl-acc-v1) used for run metrics.

### 12.6.2 targets.csv

This file gives each target's final outcome and its contributions to the run metrics. PHAROS writes one row per scenario target at run end, including excluded targets, keyed and sorted by increasing `target_id`. Minimum `logging.level` is `L0` ([schema](../../schemas/targets.schema.toml)).

**Identity and lifetime.** All fields are present. The target class describes the simulated object, while the track class selects tracking settings and groups results.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `target_id` | — | Target ID. |
| 3 | `class` | — | Target class, `AIRCRAFT`. |
| 4 | `class_id` | — | Track class name. |
| 5 | `weight` | — | Weight of the track class for [weighted success, metric 8](11_evaluation_metrics.md#eq-11-024). |
| 6 | `decl_waveform` | — | Configured waveform ID for the coverage test. |
| 7 | `rcs_mean_m2` | m² | Mean radar cross section at spawn. |
| 8 | `t_spawn_us` | µs | Spawn time. |
| 9 | `t_end_us` | µs | [Lifetime end](05_target_models.md#eq-05-059), limited to $`T_{end}`$. |
| 10 | `end_reason` | — | `DECLARED_END` for a lifetime ending before run end, `SCENARIO_END` otherwise. |

**Exposure.** [Coverage entry and exit](11_evaluation_metrics.md#eq-11-001) delimit the first exposure. Each target supplies at most one [cue](05_target_models.md#mdl-tgt-cue-v1). Without one, both cue and reference times are empty. For a target that never enters coverage, `t_in_us` is empty and `t_out_g_us` is the end of its lifetime.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 11 | `t_cue_us` | µs | Cue time. |
| 12 | `t_in_us` | µs | First coverage entry time. |
| 13 | `t_out_g_us` | µs | End of exposure, even when scoring ended earlier. |
| 14 | `out_reason` | — | `FOV_ANGLE`, `RANGE_WINDOW` or `EARTH_BLOCK` for the first grid exit due to angle, range or Earth blockage. The range check uses the longest dwell. `TRUTH_END` for earlier lifetime end and `SCENARIO_END` for run end. |
| 67 | `t_ref_us` | µs | Reference time equal to `t_cue_us` for [acquisition delay, metrics 45 and 74](11_evaluation_metrics.md#eq-11-033). |
| 68 | `covexit_residual_us` | µs | Exposure remaining after censoring for [predicted exit, metric 73](11_evaluation_metrics.md#predicted-exit), `t_out_g_us` minus `t_evt_us`. Empty for other outcomes. |
| 70 | `n_grid_cov` | — | Exposure grid ticks, the denominator contribution to [metric 81](11_evaluation_metrics.md#eq-11-056). |
| 71 | `n_lowelev` | — | Low-elevation ticks among those in `n_grid_cov`. |

<a id="target-outcome"></a>
**Outcome.** [Metrics 1–6](11_evaluation_metrics.md#eq-11-024) use final states and first failure causes. The table indicates which fields can be empty.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 15 | `state` | — | `FAILED` for a scored failure, `CENSORED` for scoring that ended without failure or `EXCLUDED` for a target omitted from the evaluated population. |
| 16 | `cause` | — | [First cause](11_evaluation_metrics.md#1151-failure-causes). `F0` no confirmation, `F1` position-error loss, `F2A` deletion with visibility, `F2B` deletion without visibility, `F3` refusal or shedding, `NONE` for no scored failure. |
| 17 | `sub` | — | Reason within the outcome, listed below. |
| 18 | `sub_cov` | — | For `COVERAGE` only, the coverage test that failed, using the first three tokens of `out_reason`. |
| 19 | `t_evt_us` | µs | [Outcome time](11_evaluation_metrics.md#eq-11-015). For exclusion this is `t_out_g_us`. |
| 20 | `primary_track_id` | — | ID of the [primary track](11_evaluation_metrics.md#eq-11-003), empty if none was selected. |
| 21 | `t_conf_us` | µs | Confirmation time of that track, empty without a primary. |
| 22 | `t_mis_us` | µs | Primary track's [misassociation time, metric 55](11_evaluation_metrics.md#eq-11-004), empty without a marker. |
| 23 | `n_swap` | — | Primary track's [swap count](11_evaluation_metrics.md#eq-11-005), zero without a primary. |
| 24 | `t_f1_us` | µs | Time of the recorded F1, empty if none occurred. A later exclusion leaves this time in place. |

The `sub` tokens distinguish the following cases in the [scoring rules](11_evaluation_metrics.md#algorithm-11-5).

| Outcome | `sub` and meaning |
|---|---|
| `F0` | `INIT_FAIL` for failed initiation or confirmation, `NOT_CONFIRMED` for no confirmation by exposure end without a recorded initiation failure. |
| `F1` | [Check](11_evaluation_metrics.md#mdl-evl-sample-v1) at a grid tick (`GRID`), first dwell (`PREPOINT`), before an opportunistic update (`PREUPDATE`), at termination (`TERM`) or at run end (`END`). `MISASSOC` takes precedence once marked. |
| `F2A` or `F2B` | Deletion test `EXISTENCE`, `COUNT_K`, `SCORE`, `NO_UPDATE` or `COVARIANCE`, or `COVERAGE_EXIT` under the [grace rule](11_evaluation_metrics.md#predicted-exit), dated at the track's termination. |
| `F3` | `REJECT` for refusal of admission or `SHED` for removal from service. |
| `CENSORED` | `COVERAGE` for leaving coverage, `TRUTH_END` for lifetime end, `SCENARIO_END` for run end or `COVEXIT_PRED` for predicted exit. |
| `EXCLUDED` | `NO_COVERAGE` for no entry, `NO_CUE` for no cue before exposure end or `SHORT` for [less time than the nominal confirmation lower bound](11_evaluation_metrics.md#eq-11-002). |

**Service and deletion.** Columns 25–28 are empty unless the primary track ended strictly before the target's `t_end_us`. The other columns always have a value. Without `F1`, wasted time and energy are zero.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 25 | `t_del_us` | µs | Deletion time. |
| 26 | `del_reason` | — | [Track end reason](#1261-trackscsv) for that deletion. |
| 27 | `lambda_del_us` | µs | Deletion time minus F1 time when both exist, for [metrics 57](11_evaluation_metrics.md#eq-11-016) and [75](11_evaluation_metrics.md#eq-11-055). |
| 28 | `lambda_vis_us` | µs | Duration of the [final uninterrupted period without visibility](11_evaluation_metrics.md#eq-11-016) at deletion, if present. Empty for `REJECT`. |
| 29 | `waste_time_us` | µs | Wasted beam time after F1, [metric 58](11_evaluation_metrics.md#eq-11-016). |
| 30 | `waste_energy_j` | J | Energy spent on the same jobs. |
| 31 | `tc` | — | [Primary track completeness, metric 9](11_evaluation_metrics.md#eq-11-026). |
| 61 | `n_dl_miss` | — | Deadline misses of the primary track's `TRACK` jobs with `release_us` at or after both `t_in_us` and `t_conf_us` and before `t_evt_us`, for [metric 7](11_evaluation_metrics.md#eq-11-025). |
| 69 | `tc_any` | — | [Completeness over all confirmed tracks, metric 80](11_evaluation_metrics.md#eq-11-054). |

**Accuracy after updates.** Each target has its own sums and counts, zero without samples. The run's [sample selection](11_evaluation_metrics.md#mdl-evl-acc-v1) can omit some targets. With the default `evaluation.acc.sample_set` = `MAINTAINED`, only rows with `state` = `CENSORED` contribute to the accuracy metrics. The three maneuver arrays follow `evaluation.acc.maneuver_thr_mps2` in order, starting at index 0. Only positions beyond the configured length are empty.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 32 | `n_acc` | — | [Updated looks](11_evaluation_metrics.md#eq-11-019) contributing one error sample each. |
| 33 | `sse_pos_m2` | m² | Sum of squared position errors, metric 10. |
| 34 | `sse_vel_m2ps2` | m²/s² | Sum of squared velocity errors, metric 11. |
| 35–38 | `sse_pos_man0_m2`, `sse_pos_man1_m2`, `sse_pos_man2_m2`, `sse_pos_man3_m2` | m² | Position sums for [maneuver samples](11_evaluation_metrics.md#eq-11-022) at each threshold. Metrics 12–15 split the samples at each of the first two thresholds. |
| 39–42 | `n_acc_man0`, `n_acc_man1`, `n_acc_man2`, `n_acc_man3` | — | Maneuver sample counts at those thresholds. |
| 48–49 | `sum_nees3`, `sum_nees6` | — | Sums of [normalized estimation error squared](11_evaluation_metrics.md#eq-11-021) per dimension for position and the full state, metrics 24 and 25. |
| 50 | `n_nees` | — | Number of terms in each of the two estimation error sums. |
| 51 | `sum_nis` | — | Sum of $`d_u^2/m_u`$ for [metric 26](11_evaluation_metrics.md#eq-11-021). Both the statistic and the divisor refer to the components used in each update. |
| 52 | `n_nis` | — | Number of innovations contributing to `sum_nis`. |
| 63–66 | `sse_vel_man0_m2ps2`, `sse_vel_man1_m2ps2`, `sse_vel_man2_m2ps2`, `sse_vel_man3_m2ps2` | m²/s² | Velocity sums for maneuver samples, paired with columns 39–42. Metrics 16–19 use the same split as 12–15. |
| 72 | `sse_acc_m2ps4` | m²/s⁴ | Sum of squared acceleration errors, [metric 82](11_evaluation_metrics.md#eq-11-019). |

For metric 17, the nonmaneuver sum of squared velocity errors is `sse_vel_m2ps2` minus `sse_vel_man0_m2ps2`, and the corresponding count is `n_acc` minus `n_acc_man0`.

**Pointing.** [Metrics 20–23](11_evaluation_metrics.md#eq-11-020) compare the command with truth at the first dwell. All fields are present and zero without samples.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 43 | `n_pt` | — | Pointing samples. |
| 44 | `sse_ptr_m2` | m² | Sum of squared range offsets, metric 20. |
| 45 | `sse_ptx_m2` | m² | Sum of squared cross-range offsets, metric 21. |
| 46 | `sum_nu` | — | Sum of the larger absolute angular offset in beamwidths for each sample, metric 22. |
| 47 | `sum_ploss_db` | dB | Sum of pointing losses, metric 23. |
| 62 | `n_pl` | — | Pointing loss samples, equal to `n_pt`. |
| 80 | `n_norow` | — | Pointing samples for which the sensor supplied no truth row for the bound target at dwell index 0. |

**Cost.** The [cost calculation](11_evaluation_metrics.md#mdl-evl-cost-v1) counts completed looks that start during exposure on any track bound to this target. Columns 53–55 are zero without looks. Columns 56–60 are empty without positive exposure.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 53 | `n_looks` | — | Looks in the cost calculation. |
| 54 | `energy_j` | J | Sum of dwell count times energy per dwell, one product per look in start order. |
| 55 | `radar_time_s` | s | Sum of `k * dwell_us` for the selected looks, converted to seconds after summing in µs. Excludes switching. |
| 56 | `e_bar_jps` | J/s | Energy per second of exposure, metric 46. |
| 57 | `t_bar` | — | Dwell time per second of exposure, metric 47. |
| 58–59 | `c1`, `c2` | J/s | [Energy and time costs](11_evaluation_metrics.md#eq-11-035), metrics 48 and 49. |
| 60 | `t_samp_s` | s | [Mean sampling period](11_evaluation_metrics.md#eq-11-037), metric 50. Also empty with no looks. |

**Grid accuracy.** These fields retain the totals even at levels that omit [`grid_err.csv`](#1267-grid_errcsv). They are zero without samples.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 73 | `n_grid` | — | Retained grid samples. |
| 74 | `sse_pos_grid_m2` | m² | Sum of squared grid position errors, [metric 64](11_evaluation_metrics.md#eq-11-052). |
| 75 | `sse_vel_grid_m2ps2` | m²/s² | Sum of squared grid velocity errors, [metric 65](11_evaluation_metrics.md#eq-11-052). |
| 76 | `sse_acc_grid_m2ps4` | m²/s⁴ | Sum of squared grid acceleration errors, [metric 66](11_evaluation_metrics.md#eq-11-053). |
| 77 | `n_man_on` | — | [Maneuver onsets](11_evaluation_metrics.md#eq-11-053) at the first threshold. |
| 78 | `n_man_undet` | — | Onsets without a detected maneuver in their detection window. |
| 79 | `sum_lambda_man_us` | µs | Sum of detection delays for the other onsets, metric 67. |

### 12.6.3 truth.csv

This file gives the target states on the [20 Hz grid](05_target_models.md#514-truth-logging), whether or not the antenna observed them. At each tick from zero in steps of 50,000 µs, PHAROS writes one row per live target. The key and ascending order are (`t_us`, `target_id`). Minimum `logging.level` is `L2` ([schema](../../schemas/truth.schema.toml)).

**Sampling.** A target appears at its spawn time if that time is on the grid. Its [lifetime](03_execution_semantics.md#324-truth-lifetime) excludes its stop time, so a tick at $`T_{end}`$ contributes no rows. All three fields are present.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `t_us` | µs | Grid time from run start. |
| 3 | `target_id` | — | Live target ID. |

**State and coverage.** The [truth query](05_target_models.md#513-query-api) gives position, velocity and acceleration in east, north, up (ENU) order. Range, bearing and elevation (columns 13–15) are defined only from a range of 1 m and stay empty for a nearer sample. All other fields are present.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 4–6 | `p_e_m`, `p_n_m`, `p_u_m` | m | Position. |
| 7–9 | `v_e_mps`, `v_n_mps`, `v_u_mps` | m/s | Velocity. |
| 10–12 | `a_e_mps2`, `a_n_mps2`, `a_u_mps2` | m/s² | Acceleration. |
| 13–15 | `range_m`, `b_rad`, `e_rad` | m, rad, rad | [Slant range, bearing and elevation](04_coordinates_earth.md#eq-04-009), in that order. |
| 16 | `in_cov` | — | [Coverage](11_evaluation_metrics.md#eq-11-001) with the longest dwell at this tick, 1 inside or 0 outside. |
| 17 | `rcs_mean_m2` | m² | Mean radar cross section at this tick. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-014"></a>REQ-LOG-014 | The position, velocity and acceleration supplied for `truth.csv` shall match `query_enu` for the same target and time bit for bit. | All nine components agree in all 3,300 rows observed before CSV formatting for `SCN-BLAIR-T1`. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` |

### 12.6.4 summary.csv

Each row gives one run metric or count and the inputs for [combining runs](#12104-aggregation-rules). The key within a run is (`metric`, `group`). PHAROS writes 84 metrics in increasing metric number (`e`), then 27 counts and 14 warning counts. Minimum `logging.level` is `L0` ([schema](../../schemas/summary.schema.toml)).

**Identity.** Of columns 1–7, only `e` can be empty. [CH11's metric table](11_evaluation_metrics.md#1101-model-items) maps each number to the exact token, unit, population and definition. The [aggregation table](11_evaluation_metrics.md#111010-metric-ordinals-and-aggregation-forms) gives the `form` for each metric.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `status` | — | [Run status](#1213-completion-and-done) when the rows were built. `OK` means completed. `ABORT_PLUGIN`, `ABORT_NUMERIC`, `ABORT_RESOURCE`, `ABORT_IO` and `ABORT_USER` mark plug-in, numerical, resource, file and user stops, respectively. |
| 3 | `result_hash16` | — | First 16 hexadecimal digits of the [result hash](03_execution_semantics.md#383-framing-and-combination). |
| 4 | `e` | — | Metric number, empty for counts. |
| 5 | `metric` | — | Metric or count name. |
| 6 | `group` | — | `ALL` for a numbered metric. For counts, the population or warning code below. |
| 7 | `form` | — | `RATIO` for a ratio of sums, `RMS` for its square root, `MEAN` for one observation per run, `QUANT` for a quantile or `COUNT` for a count. |

**Values.** For `OK`, the four real-valued columns use the metric's units or those of its inputs. A dash in the table below [EQ-12-015](#eq-12-015) means an empty cell. The integer `n` is always present.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 8 | `a` | Metric-specific | Numerator sum $`a_r`$. |
| 9 | `b` | Metric-specific | Denominator sum $`b_r`$. |
| 10 | `y` | Metric-specific | Run observation $`y_r`$. |
| 11 | `value` | Metric-specific | Run point value $`v_r`$. |
| 12 | `n` | — | Sample or term count, or the count itself. |

<a id="eq-12-015"></a>
**EQ-12-015 Run point value for a defined row** [D]

```math
v_r =
\begin{cases}
a_r/b_r & \mathrm{RATIO},\\
\sqrt{a_r/b_r} & \mathrm{RMS},\\
y_r & \mathrm{MEAN},\\
Q_p(\mathcal V_r) & \mathrm{QUANT},\\
n & \mathrm{COUNT}.
\end{cases}
```

Here $`Q_p`$ is the [nearest-rank quantile](11_evaluation_metrics.md#eq-11-041) at the metric's probability $`p`$ over the run's samples $`\mathcal V_r`$, including repetitions. Use binary64 for the division and for the subsequent square root in `RMS`, rounding each separately. For `COUNT`, convert the integer count $`n`$ to binary64.

| `form` | `a` | `b` | `y` | `n` when defined |
|---|---|---|---|---|
| `RATIO` | $`a_r`$ | $`b_r`$ | — | Numerator terms, including zero terms |
| `RMS` | $`a_r`$ | $`b_r`$ | — | Denominator count |
| `MEAN` | — | — | $`y_r`$ | 1 |
| `QUANT` | — | — | — | Samples before grouping |
| `COUNT` | — | — | — | Count |

For an undefined metric, `value` is empty and `n` is 0. An undefined `MEAN` also leaves `y` empty. For `RATIO` and `RMS`, a zero `b` makes the result undefined but both sums remain. With fewer than two maneuver thresholds or three quantile probabilities, the rows for the missing ones stay and are undefined. For `RATIO`, `n` equals `b` except in these metrics: 22–26 and 67 count the targets of the [accuracy set](11_evaluation_metrics.md#mdl-evl-acc-v1), 45, 55, 57, 73 and 81 the evaluated targets and 58 the evaluated targets with F1.

For example, a zero term count can still give a defined value. In a 1,000,000 µs run with no F1 failures, [metric 58](11_evaluation_metrics.md#eq-11-016) has `a` = 0 µs, `b` = 1,000,000 µs and `n` = 0. Dividing 0 by 1,000,000 gives `value` = `0`.

**Row order.** The numbered rows cover 1–60, 63–67, 69–73 and 76–89. The cell-only [survival and delay estimates](11_evaluation_metrics.md#111010-metric-ordinals-and-aggregation-forms) use [`targets.csv`](#1262-targetscsv). They have no run rows.

The [counts](11_evaluation_metrics.md#count-rows) follow in the order below. Each listed group takes one row, including a group with count zero.

| Data rows | `metric` | `group` in order |
|---|---|---|
| 85–86 | `N_TARGETS` | `ALL`, `CLASS_AIRCRAFT` |
| 87 | `N_EVALUATED` | `ALL` |
| 88–90 | `N_EXCLUDED` | `NO_COVERAGE`, `NO_CUE`, `SHORT` |
| 91 | `N_TRACKS` | `ALL` |
| 92–95 | `N_LOOKS` | `KIND_TRACK`, `KIND_INIT`, `KIND_CONFIRM`, `KIND_SEARCH` |
| 96–99 | `N_JOBS_DISCARDED` | Same four groups |
| 100–103 | `N_JOBS_CANCELLED` | Same four groups |
| 104–107 | `N_JOBS_UNSERVED` | Same four groups |
| 108 | `N_CLAMP` | `ALL` |
| 109 | `N_STOPS` | `DECISION` |
| 110 | `N_DECISIONS` | `ALL` |
| 111 | `N_MAN_UNDETECTED` | `ALL` |
| 112–125 | `WARN_COUNT` | `W-NUMBOUND`, `W-SAMEBIN`, `W-MONODOMAIN`, `W-BACKPRED`, `W-CUEDUP`, `W-PDEST`, `W-POINTFOV`, `W-POINTRMIN`, `W-PLG`, `W-UNCUED`, `W-CUEOUTCOV`, `W-EVLBWCLAMP`, `W-EVLRMIN`, `W-NEESPD` |

**Before hashing.** The warning counts include all runtime warnings through plug-in finalization, even those filtered out of `events.csv` by `logging.level`. They exclude validation messages reported as `CFG_WARNING`. PHAROS checks all 125 rows under the [CSV rules](#1221-csv) before hashing the first [`METRIC` record](#hash-metric). A nonfinite value gives `E-NUM NONFINITE` with the file and column name.

**Status.** For a stopped or rejected run, [completion](#1213-completion-and-done) describes the remaining rows and why their `status` can differ from `DONE`.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-015"></a>REQ-LOG-015 | PHAROS shall build `summary.csv` in the specified order and [form for the status](#1213-completion-and-done). For `OK`, `a`, `b`, `y` and `n` shall match the [`METRIC` fields](#hash-metric), with an empty cell encoded as zero. | 125 ordered rows for completion and each of five stops, zero data rows for rejection. Exact cells for the status cases and byte equality for four sample `METRIC` records. | [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix]` and [test_summary.cpp](../../tests/unit/logs/test_summary.cpp) `[logs][summary]` |

### 12.6.5 eval_events.csv

This file explains how the evaluator reached an outcome. Each row records one judgment or assignment event. Its position in emission order identifies it within the run. Several events can share a time. Minimum `logging.level` is `L1` ([schema](../../schemas/eval_events.schema.toml)).

**Times and participants.** Processing time can differ from event time. For example, the evaluator can report failed initiation at exposure end and give the earlier failure time in `t_evt_us`. Only the track ID and new assignment can be empty in this group.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `t_us` | µs | Processing time when the event was recorded. |
| 3 | `t_evt_us` | µs | Time to which the evaluator assigns the event. |
| 4 | `kind` | — | `EVAL_COV_ENTER` marks coverage entry, `EVAL_PRIMARY` primary selection, `EVAL_MISASSOC` the misassociation marker and `EVAL_SWAP` an assignment change. `EVAL_FAIL`, `EVAL_CENSOR` and `EVAL_EXCLUDE` report failure, censoring and exclusion. |
| 5 | `target_id` | — | Target ID. For [a swap](11_evaluation_metrics.md#eq-11-005), the previous assignment. |
| 6 | `track_id` | — | Track involved, empty if none. After a failed initiation or rejection this need not be the primary track. |
| 17 | `swap_to` | — | New target ID only for `EVAL_SWAP`. A swap leaves the scoring binding unchanged. |

**Judgment.** [Cause and reason tokens](#target-outcome) describe this event, even if a later event changes the outcome. Only `F1`, `F2A` and `F2B` fill columns 11–16. For an [estimated range below 1 m](11_evaluation_metrics.md#eq-11-013), only the range error and normalized distance remain.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 7 | `cause` | — | Failure cause or `NONE`. |
| 8 | `sub` | — | Subreason, empty outside failure, censoring and exclusion. |
| 9 | `sub_cov` | — | Failed coverage test for `COVERAGE` only. |
| 10 | `axes` | — | Limits violated at `F1`, in order of bearing (`B`), elevation (`E`), range (`R`) and angular separation (`A`). Empty otherwise. |
| 11 | `dr_m` | m | [Range error](11_evaluation_metrics.md#eq-11-009), truth minus estimate. |
| 12–13 | `db_rad`, `de_rad` | rad | Bearing and elevation errors, truth minus estimate with bearing wrapped. |
| 14–15 | `thb_rad`, `the_rad` | rad | [Two-way beamwidths](11_evaluation_metrics.md#eq-11-010) at the estimated direction, bearing then elevation. |
| 16 | `dn` | — | [Normalized distance](11_evaluation_metrics.md#eq-11-013) for the loss test. |

### 12.6.6 quant.csv

This file preserves the samples for pooling [quantiles](11_evaluation_metrics.md#eq-11-041) across runs. Each row gives the frequency of one distinct sample. The key and ascending order are (`e`, `value`). Minimum `logging.level` is `L0` ([schema](../../schemas/quant.schema.toml)).

**Sample counts.** All cells are present. A metric with no samples or no configured probability has no rows here, even though it has a [summary row](#1264-summarycsv).

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `e` | — | Metric number. [28–31](11_evaluation_metrics.md#eq-11-029) use tracking lateness and [33 and 77](11_evaluation_metrics.md#eq-11-030) use primary and all-track revisit intervals. [69–70](11_evaluation_metrics.md#eq-11-029) take the run's maximum tracking lateness and [71–72](11_evaluation_metrics.md#eq-11-030) its longest primary-track revisit interval. |
| 3 | `value` | Metric-specific | Sample in µs, stored as a real number. Lateness can be negative. |
| 4 | `count` | — | Multiplicity. For a completed run the sum for one metric equals its `n` in `summary.csv`. |

### 12.6.7 grid_err.csv

This file shows how estimation errors vary over time. At run end PHAROS writes one row per [retained primary-track sample](11_evaluation_metrics.md#eq-11-052), keyed and sorted by (`target_id`, `t_us`), both increasing. Minimum `logging.level` is `L2` ([schema](../../schemas/grid_err.schema.toml)).

**Sample times.** All fields are present. While scoring is open and the primary track is live, the target contributes a row at each tick from the later of coverage entry and primary confirmation up to but excluding `t_evt_us`. These are the `n_grid` samples in [`targets.csv`](#1262-targetscsv).

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `target_id` | — | Target ID. |
| 3 | `t_us` | µs | Grid time since run start. |
| 4 | `t_rel_us` | µs | `t_us` minus `t_in_us`, the time from coverage entry used for [campaign alignment](#12104-aggregation-rules). |
| 5 | `track_id` | — | Primary track ID. |

**Errors.** All three cells contain squared ENU error norms. For each target, summing each column from 0.0 in file order in binary64 reproduces the corresponding sum in [`targets.csv`](#1262-targetscsv).

| # | Column | Unit | Meaning |
|---|---|---|---|
| 6 | `e2_pos_m2` | m² | Position, [metric 64](11_evaluation_metrics.md#eq-11-052). |
| 7 | `e2_vel_m2ps2` | m²/s² | Velocity, [metric 65](11_evaluation_metrics.md#eq-11-052). |
| 8 | `e2_acc_m2ps4` | m²/s⁴ | Acceleration, [metric 66](11_evaluation_metrics.md#eq-11-053). |

### 12.6.8 gospa.csv

[Generalized optimal subpattern assignment (GOSPA)](11_evaluation_metrics.md#mdl-evl-gospa-v1) measures error across the whole set of tracks and targets. With `evaluation.gospa.enable` = `ON`, PHAROS writes one row per evaluation tick strictly before $`T_{end}`$, keyed and sorted by increasing `t_us`. Minimum `logging.level` is `L2` ([schema](../../schemas/gospa.schema.toml)).

**Time and assignment.** All fields are present, even for empty sets. Each [assignment](11_evaluation_metrics.md#eq-11-038) applies only at this tick.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `run` | — | Run index $`r`$. |
| 2 | `t_us` | µs | Evaluation grid time. |
| 7 | `n_tracks` | — | Live confirmed tracks at this tick. |
| 8 | `n_truth` | — | Live targets in their exposure intervals. |
| 9 | `n_assigned` | — | Matched track–target pairs. |

**Distances.** The [total and components](11_evaluation_metrics.md#eq-11-039) are all present in meters. For each column, sum from 0.0 in row order in binary64 and divide once by the row count to reproduce the run's `y`.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 3 | `gospa_m` | m | Overall set error, metric 51. |
| 4 | `loc_m` | m | Localization error of assigned pairs, metric 52. |
| 5 | `miss_m` | m | Penalty for unmatched targets, metric 53. |
| 6 | `false_m` | m | Penalty for unmatched tracks, metric 54. |

## 12.7 manifest.json (INF-MANIFEST-v1)

<a id="inf-manifest-v1"></a>
### INF-MANIFEST-v1 Run manifest

`manifest.json` records what ran, which program ran it and how it ended. The starting point depends on the question.

| Question | Where to start |
|---|---|
| How can I repeat the run? | Use `tool`, `build` and `registry` to identify the program, `config` for inputs and resolved settings and `run` for the seed and index. Compare [result hashes](03_execution_semantics.md#383-framing-and-combination). |
| Has a CSV or configuration file changed since the run? | Check `manifest.json` against [`DONE`](#1213-completion-and-done), then compare the file's SHA-256 with `log.files[].sha256` or `config.files[].sha256`. |
| Which exploratory reasons were recorded? | Read `flags.exploratory` and the [ordered reasons](#1274-exploratory-classification). Check the code tag and `dirty` separately. |

### 12.7.1 Fields

Within each object, the fields appear below in the order PHAROS writes them. Hashes use 64 lowercase hexadecimal digits unless a shorter form is specified. In a field path, `[]` means one array element. The [JSON rules](#1223-json) apply throughout. A [rejection or stop](#1275-write-timing-and-contents-by-status) can leave whole groups empty.

**Top level**

| Field | Meaning |
|---|---|
| `$schema` | `urn:x-pharos:manifest:1.0` identifies the [run schema](#1276-json-schema). |
| `tool` | Program, specification and source revision. |
| `build` | Compiler, build settings and executable identity. |
| `run` | Run identity and outcome. |
| `flags` | Permissions, settings and exploratory classification. |
| `registry` | Registry embedded in the executable. |
| `plugin_api` | Host plug-in interface version, `1.1`. |
| `schemas` | CSV and result-stream format versions. |
| `config` | Resolved inputs and hashes. |
| `scenario` | Estimated demand, generation statistics and observed target extent. |
| `models` | [Registry items](#1272-model-items-and-plugins) used, in ascending item ID byte order. |
| `plugins` | [Initialized plug-ins](#1272-model-items-and-plugins) in increasing index order. |
| `admission` | [Counts](#1272-model-items-and-plugins) present only if the policy deferred at least one admission decision. |
| `logmeta` | How to interpret tracker modes and classes. |
| `rng` | Random streams and draws during execution. |
| `tables` | Detection thresholds. |
| `log` | Recording level and CSV inventory. |
| `validation` | Findings in validation message order. |
| `results` | Stream digests and result hash, null on rejection. See the [diagnostic case](#1276-json-schema) for a subsequent schema failure. |
| `env` | Machine, floating-point settings and timing. |
| `manifest_digest` | [Manifest digest](#eq-12-004) $`h_{man}`$. |

**Program and source revision**

| Field | Meaning |
|---|---|
| `tool.name` | `PHAROS`. |
| `tool.spec_version` | Specification version selected at build time, default `1.0.0`. |
| `tool.code` | PHAROS source identity recorded at build time. |
| `tool.policy_folders` | Present only for builds with [policy folders](../policy_guide.md#keep-a-policy-in-a-folder-of-its-own). One record per folder in build order, including policies the run did not select. |

| Field | Meaning |
|---|---|
| `tool.code.tag` | Tag from `git describe --tags --exact-match HEAD` or the source archive, null if absent. |
| `tool.code.commit` | Commit ID, 40 lowercase hexadecimal digits. |
| `tool.code.dirty` | For a Git build, false only when the status check succeeds and reports no tracked changes. Untracked files are ignored. |

Without Git or a `.git` entry at the source root, a build takes the commit and optional tag from the first two lines of `SOURCE_COMMIT` and records `dirty` as false. A missing or invalid commit gives 40 zeros, a null tag and `dirty` true.

| Field of `tool.policy_folders[]` | Meaning |
|---|---|
| `name` | Last component of the folder path. The parent path is omitted. |
| `alg_ids` | ALG IDs added by the folder, sorted in byte order. |
| `sha256` | SHA-256 of the file list below, in lowercase hexadecimal. |
| `commit` | HEAD of the Git repository containing this folder, null without a commit. |
| `dirty` | True if Git reports a changed or untracked file within the folder, false otherwise. Null outside Git. |

To reproduce the checksum, skip files and directories whose names begin with a dot. Sort the remaining files by the UTF-8 bytes of their paths relative to the folder, with `/` as separator. For each file write its lowercase SHA-256 in hexadecimal, two spaces, the path and one LF. Hash the concatenated UTF-8 lines, including the final LF. Folder records do not enter the result hash.

**Build**

| Field | Meaning |
|---|---|
| `build.config` | `Debug` for a debug build, `Release` for every other build. |
| `build.msc_full_ver` | Full Microsoft C++ compiler version (`_MSC_FULL_VER`) as a decimal string. |
| `build.windows_sdk` | Windows Software Development Kit version. |
| `build.crt_link` | C runtime linkage, `STATIC` for static or `DYNAMIC` for dynamic. |
| `build.compile_options` | [Compiler flags](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64) in command-line order, separated by single spaces. The [build](../../cmake/BuildInfo.cmake) omits macro definitions, include paths and vectorizer report options. |
| `build.cmake_version` | CMake version used for configuration. |
| `build.generator` | CMake generator name. |
| `build.exe_sha256` | SHA-256 of the executable bytes. [Resume](#1214-resume) checks this value. The [`MIXED_BUILD` check](#campaign-reasons) compares the entire `build` object. |

**Run and outcome**

| Field | Meaning |
|---|---|
| `run.status` | `OK` for completion, `REJECTED` for validation failure or one of the [abort statuses](#1213-completion-and-done) for a stop. |
| `run.mode` | `GUI` for an interactive run, `RUN` for a single command-line run, `CAMPAIGN` for one run of a campaign. |
| `run.policy_name` | [Recorded name](08_resource_management.md#862-policy-combinations-and-names) composed from layer owners, or `NONE` before naming. |
| `run.scenario_id` | Scenario `meta.id`, including for a campaign's base scenario. |
| `run.master_seed` | Master seed $`M`$ as a decimal string, 0 through $`2^{63}-1`$. |
| `run.run_index` | Run index $`r`$, an integer from 0 through $`2^{32}-1`$. |
| `run.run_id` | [Run folder](#1211-paths) relative to the run's output root. |
| `run.campaign` | Campaign position, null for a single run. |
| `run.stop` | Stop details for `ABORT_*`, null for `OK` and `REJECTED`. |

**Campaign position**

| Field | Meaning |
|---|---|
| `run.campaign.id` | Campaign identifier. |
| `run.campaign.cell` | Zero-based cell index $`c`$. |
| `run.campaign.stage` | 1 for the initial sample, 2 for [additional runs](10_scenarios.md#eq-10-022). |
| `run.campaign.arm` | Arm name, null without an arm. |

**Stop**

| Field | Meaning |
|---|---|
| `run.stop.t_us` | Simulated time in µs as a decimal string, `"-1"` when no time is available. |
| `run.stop.code` | `E-PLG` (plug-in), `E-NUM` (numeric), `E-RES` (resource or engine) or `E-IO` (input/output). Null for a user stop. |
| `run.stop.rule` | Rule token identifying the cause, including `STOP_USER` for a user stop. |
| `run.stop.message` | Diagnostic text, or the failing location for [`E-IO MANIFEST_SCHEMA`](#1276-json-schema). |

**Classification**

| Field | Meaning |
|---|---|
| `flags.exploratory` | True when the run has at least one reason in [Algorithm 12.3](#alg-12-3). |
| `flags.exploratory_reasons` | Ordered reason tokens, `[]` if there are none. |
| `flags.oracle` | True when `oracle.enabled` permits the policy to read target acceleration. |
| `flags.plugin_lenient` | True when `plugins.error_mode` is `LENIENT`. |
| `flags.allow_unknown_keys` | Permission to ignore eligible unknown keys, even when none occur. |
| `flags.experimental_marks` | Experimental keys, experimental values of target or group fields as `path=VALUE`, `scenario.minsep.mode=OFF` when selected, and the token `SCN_BLAIRGEO` from [configuration and scenario checks](10_scenarios.md#1016-variant-selection-exploratory-flags-and-purpose). |
| `flags.reference_marks` | Paths of changed reference fields in targets and groups, plus `scenario.min_elev_deg` and `scenario.minsep.range_bins` when they differ from their defaults. |

The `scenario` settings belong to `INF-CONFIG-v1`, which has no parameters in `models[]`. Both mark lists omit bracketed element selectors from paths, keep any `=VALUE` suffix and sort distinct strings in ASCII order. A field changed in several targets therefore appears once.

**Registry**

| Field | Meaning |
|---|---|
| `registry.hash` | SHA-256 of the [canonical JSON](10_scenarios.md#eq-10-003) of one object mapping each path `registry/<name>.toml` to the [JSON form](10_scenarios.md#eq-10-002) of that embedded file ([CH02 EQ-02-001](02_system_architecture.md#eq-02-001)). |
| `registry.n_entries` | Total embedded entry count, including items unused by the run. |
| `registry.deviations_doc` | Document-level deviation IDs. The supplied registry gives `[]`. |

**Schema versions**

| Field | Meaning |
|---|---|
| `schemas.csv` | [CSV schema name](#1225-schema-files-and-versions) to `MAJOR.MINOR`, including logs omitted at the effective recording level. |
| `schemas.streams` | [Result-stream name](#1281-streams-and-versions) to integer major version. |

**Configuration**

| Field | Meaning |
|---|---|
| `config.hash` | [Full configuration hash](10_scenarios.md#1019-configuration-and-scenario-hashes-eq-10-002--eq-10-004), the SHA-256 of `config.resolved` in canonical JSON with no exclusions. |
| `config.hash_result_keys` | [Hash of the result settings](#eq-12-013) $`h^{res}_{cfg}`$ for this run. |
| `config.hash_cell` | [Cell hash](10_scenarios.md#eq-10-003) $`H_{cfg}`$, common to runs of one cell. |
| `config.hash_scenario` | [Scenario hash](10_scenarios.md#eq-10-004) $`H_{scn}`$ of the generated scenario. |
| `config.resolved` | [JSON form](10_scenarios.md#eq-10-002) of the resolved configuration, with every TOML integer written as a decimal string. |
| `config.files` | Scenario file, used presets and successfully written resolved TOML files, sorted by path bytes with ties in original order. |

| Field | Meaning |
|---|---|
| `config.files[].path` | Input path in [message form](10_scenarios.md#1053-message-format), or `config.resolved.toml` or `scenario.resolved.toml` relative to the run folder. The scenario file may have any name. |
| `config.files[].sha256` | SHA-256 of the file bytes, including formatting. |

**Scenario**

| Field | Meaning |
|---|---|
| `scenario.load` | [Static demand estimate](10_scenarios.md#eq-10-019), null when unavailable. |
| `scenario.groups` | One entry per generated target group in input order. |
| `scenario.truth_envelope` | Extent across the truth samples received at a range of at least 1 m, null before the first of them. |

**Load**

| Field | Meaning |
|---|---|
| `scenario.load.max` | Largest grid value. |
| `scenario.load.mean` | Arithmetic mean of the grid values. |
| `scenario.load.t_max_us` | First grid time attaining the maximum, in µs as a decimal string. |
| `scenario.load.q10`, `scenario.load.q50`, `scenario.load.q90` | Nearest-rank 10th, 50th and 90th percentiles, respectively. |
| `scenario.load.n_cov` | Target counts in coverage at 60 s, 120 s and the earlier of 180 s and the last grid time before $`T_{end}`$. Each of the first two is null if its time reaches or exceeds $`T_{end}`$. |

**Groups**

| Field | Meaning |
|---|---|
| `scenario.groups[].name` | Name from the [group definition](10_scenarios.md#1037-target-group-schema). |
| `scenario.groups[].count` | Requested member count. |
| `scenario.groups[].attempts_mean` | Mean number of attempts per accepted member, including the successful attempt. Zero if none were accepted. |
| `scenario.groups[].reject_spawn` | Attempts rejected at the [spawn check](10_scenarios.md#eq-10-015). |
| `scenario.groups[].reject_minsep` | Attempts rejected for minimum separation under `REDRAW`. |

**Truth envelope.** For each axis take the minimum and maximum over the [truth rows](#1263-truthcsv) with a range and angles, before recording-level filtering. A stopped run includes just the samples delivered so far.

| Field | Meaning |
|---|---|
| `scenario.truth_envelope.range_m` | Slant range pair in m from `range_m`. |
| `scenario.truth_envelope.elev_rad` | Geometric elevation pair in radians from `e_rad`. |
| `scenario.truth_envelope.bearing_rad` | Bearing pair in radians from `b_rad`, using ordinary numeric order. |
| `scenario.truth_envelope.outside` | Axis tokens in the order below. Include a token once if either extreme lies strictly outside the closed interval. |

The bounds of [REQ-SYS-090](01_requirements.md#req-sys-090) have no configuration keys. Convert the degree bounds to radians by [EQ-04-012](04_coordinates_earth.md#eq-04-012) and compare without tolerance [A] so that each boundary itself counts as inside (ADR-0124).

| Quantity | Value | Purpose |
|---|---|---|
| Slant range | 20,000 to 120,000 m | Test `RANGE`. |
| Elevation | 2° to 80° | Test `ELEV`. |
| Bearing | −60° to 60° | Test `BEARING`. |

**Track metadata**

| Field | Meaning |
|---|---|
| `logmeta.tracker_modes` | Mode names in the selected [tracker variant](07_tracker_track_management.md#mdl-trk-imm-v1), split at hyphens. This is the order of `mu_0` through `mu_2` in [`looks.csv`](#1252-columns). |
| `logmeta.track_class_source` | `SCENARIO_PROVIDED_NO_CLASSIFIER` means the scenario supplies track classes. |

**Random numbers**

| Field | Meaning |
|---|---|
| `rng.draws` | One entry per [purpose](03_execution_semantics.md#361-purpose-codes) with at least one stream or draw, in increasing code order. The counts exclude scenario generation and campaign resampling. |

| Field | Meaning |
|---|---|
| `rng.draws[].purpose` | Numeric purpose code. |
| `rng.draws[].name` | Purpose name for that code. |
| `rng.draws[].streams` | Number of streams opened. |
| `rng.draws[].draws` | Raw random words consumed, including those discarded in a transform. |

**Thresholds**

| Field | Meaning |
|---|---|
| `tables.eta_k` | [Detection threshold](08_resource_management.md#eq-08-028) for each dwell count from 1 through `radar.max_dwells_per_look`, in increasing order of dwell count. |

| Field | Meaning |
|---|---|
| `tables.eta_k[].k` | Dwells in the look. |
| `tables.eta_k[].pfa` | False-alarm probability per decision unit, `radar_control.pfa_lin` for every dwell count. |
| `tables.eta_k[].eta_hex` | Threshold's binary64 bits as `0x` and 16 lowercase hexadecimal digits, most significant first. |

**CSV inventory**

| Field | Meaning |
|---|---|
| `log.level` | Effective `logging.level` after the [campaign detail rule](#121a2-effective-level). The [inventory](#1212-files-in-a-run-folder) lists the files for each recording level. |
| `log.files` | CSV files opened for this run, sorted by path bytes. |

| Field | Meaning |
|---|---|
| `log.files[].path` | File name relative to the run folder. |
| `log.files[].schema` | File's `MAJOR.MINOR` schema version. |
| `log.files[].rows` | Data rows submitted to the writer, excluding the header. |
| `log.files[].bytes` | Bytes in complete writes that also flushed successfully, including the header. |
| `log.files[].sha256` | SHA-256 of those successfully flushed bytes. |
| `log.files[].sha256_content` | SHA-256 of the header and all formatted rows supplied to the writer, including any that failed to flush. |

The two hashes agree on a successful write. If a write or flush fails, the affected bytes contribute only to `sha256_content`.

**Validation finding**

| Field | Meaning |
|---|---|
| `validation[].severity` | `ERROR` for an error, `WARNING` for a warning. |
| `validation[].code` | Message class, for example `E-CFG`. |
| `validation[].rule` | Rule that produced the finding. |
| `validation[].key` | Configuration path, null for an empty path or `-`. |
| `validation[].message` | Full [message line](10_scenarios.md#1053-message-format), including the source location. |

**Result hashes**

| Field | Meaning |
|---|---|
| `results.variant` | `SHA256-RECORDS`, the [binary record hash](03_execution_semantics.md#inf-hash-v2). |
| `results.result_hash` | Result hash combining the five stream digests. |
| `results.result_hash16` | First 16 hexadecimal digits of that hash. |
| `results.streams` | Stream summaries in [combination order](03_execution_semantics.md#383-framing-and-combination). |

| Field | Meaning |
|---|---|
| `results.streams.truth` | Target world. |
| `results.streams.timeline` | Beam timeline. |
| `results.streams.meas` | Measurements. |
| `results.streams.track` | Tracking. |
| `results.streams.eval` | Evaluation. |

Each stream has the same three members.

| Field | Meaning |
|---|---|
| `results.streams.truth.major`, `results.streams.timeline.major`, `results.streams.meas.major`, `results.streams.track.major`, `results.streams.eval.major` | Format major version of the [hashed records](#1281-streams-and-versions). |
| `results.streams.truth.records`, `results.streams.timeline.records`, `results.streams.meas.records`, `results.streams.track.records`, `results.streams.eval.records` | Number of records, excluding the stream header. |
| `results.streams.truth.digest`, `results.streams.timeline.digest`, `results.streams.meas.digest`, `results.streams.track.digest`, `results.streams.eval.digest` | Stream digest, the SHA-256 of the framed header and records. |

**Environment.** The initial sample is taken after configuration processing, before opening the working folder. The final sample precedes writing the manifest.

| Field | Meaning |
|---|---|
| `env.cpu_model` | Processor name with surrounding spaces removed, or `unknown` if unavailable. |
| `env.fma3_enable_ret` | Return value of `_set_FMA3_enable(0)` at program startup. |
| `env.mxcsr_start` | Value of the [floating-point control and status register](03_execution_semantics.md#eq-03-022) at the start, including status flags. |
| `env.mxcsr_end` | Value at the end check, or the current value at finalization if there was no end sample. Both register values use `0x` and four lowercase hexadecimal digits. |
| `env.threads` | Campaign worker limit even if fewer workers start, 1 for a single run. |
| `env.os` | `Windows` with `major.minor.build` appended when available. |
| `env.wall_start_utc` | Initial wall clock in UTC, `YYYY-MM-DDThh:mm:ssZ`. |
| `env.wall_end_utc` | Final wall clock in the same format. |
| `env.wall_s` | Elapsed seconds measured by a monotonic clock. |
| `env.perf` | Pacing measurements of a GUI run, `{}` if none. |

The GUI reports the following pacing measurements in µs. It samples wall-clock lag at the start of each paced instant, skipping single steps and maximum speed. Both lag statistics are zero without samples.

| Field | Meaning |
|---|---|
| `env.perf.gui_lag_w_us_q99` | Nearest-rank 99th percentile of sampled wall-clock lag. |
| `env.perf.gui_lag_w_us_max` | Maximum sampled wall-clock lag. |
| `env.perf.gui_drop_us` | Accumulated simulated lag discarded when pacing falls behind. |
| `env.perf.gui_timer_res_us` | Timer resolution used for pacing. |

### 12.7.2 Model items and plugins

`models` records the choices made during configuration. `plugins` records the policy objects that completed initialization. To find a plug-in's parameters, match `plugins[].alg_id` to `models[].id`. A selected algorithm can lack a plug-in entry if the run stops before it initializes.

**Model items.** Each [used item](00_document_guide.md#063-model-items-versions-and-variants) contributes one entry. The registry supplies the description and references in declaration order, while resolution supplies the variant and parameter values.

| Field | Meaning |
|---|---|
| `models[].id` | Registry identifier, including the version suffix. |
| `models[].version` | Version number from the entry. |
| `models[].variant` | Variant selected for this run. |
| `models[].title` | Registry title. |
| `models[].role` | `WORLD` supplies truth or sensor output, `CONTROL` manages tracks or jobs, `PLAN` estimates quantities for control, `EVAL` scores the run and `INF` supplies shared services. |
| `models[].result_impact` | `RESULT` can change a result, `NONE` leaves it unchanged. The schema also allows `ORACLE` for a test reference, excluded from the used items. |
| `models[].status` | Used items are `ACTIVE`. `ALG-QRAM-v1` and `INF-PERF-v1` are registered as `DEFERRED` and are not implemented. |
| `models[].basis` | [Basis of the default variant](00_document_guide.md#010-evidence-tags-and-evidence-types), retained for other variants. `SOURCE` follows a source, `CORRECTED` corrects it, `DERIVED` derives a result and `DESIGN` supplies a design choice. |
| `models[].deviations` | Deviation IDs listed for the item across variants. |
| `models[].adr` | Decision IDs and, for extensions, local `EXT:<label>` references. |
| `models[].deviations_run` | Deviations selected for this run. The supplied registry has no per-run selection data, so this array is empty even for items with listed deviations. |
| `models[].citations` | Entry citations in [registry notation](00_document_guide.md#011-citations). |
| `models[].equations` | Equation IDs from the entry. |
| `models[].validation` | Verification references for the item. |
| `models[].approx` | Registry description of approximations and their bounds. |
| `models[].params` | Resolved values keyed by full, literal dotted names, with integers written as decimal strings as in `config.resolved`. |
| `models[].params_changed` | Parameter keys whose values differ from a comparison default as defined below. |
| `models[].card_params` | Keys in `params` marked `card = true` in the registry. |
| `models[].class` | Selected variant class, `STANDARD` for ordinary use, `VALIDATION` for validation or `EXPERIMENTAL` for experimental use. |
| `models[].experimental_values` | Experimental enumeration values in `params`, each as `key=VALUE`. |
| `models[].validation_values` | Validation enumeration values in the same form. |
| `models[].reference_changed` | Changed keys in layer `REFERENCE` except those with a value in either classification list above. |

| Field | Meaning |
|---|---|
| `models[].validation.tv` | Test-vector IDs. |
| `models[].validation.tst` | Test IDs. |

**Parameter selection and comparison.** Start with the item's registry parameters to derive `params_changed`, `card_params`, `experimental_values`, `validation_values` and `reference_changed`.

1. Keep a shared key only for its first listed owner. Omit target and group fields, expand `<class>` over the run's track classes and keep only keys present in the resolved configuration.
2. For a track class key, use the registry [`class_values`](00_document_guide.md#07-parameter-tables) entry for that class or, if absent, the entry for `aircraft`. Plug-in class keys use their own defaults. For any other key, use the first matching [`default_if`](10_scenarios.md#1016a-used-items-and-active-keys). If no entry matches, use `default`. Compare the JSON values. Omit keys without a comparison default, `run.master_seed` and `run.index` from `params_changed`.
3. Classify string values and individual strings in arrays even when unchanged. Sort all five lists by ASCII bytes and remove duplicates from the two value lists and `reference_changed`.

**Plug-ins.** The host records the [metadata](../../include/pharos/plugin_api.hpp) of each plug-in that passed the checks after `init`. It stops at the first failure. The host supplies the index, while the resolved settings supply any explicit order and the evidence for decision times.

| Field | Meaning |
|---|---|
| `plugins[].index` | Zero-based [plug-in index](08_resource_management.md#862-policy-combinations-and-names) assigned by lowest owned layer. |
| `plugins[].alg_id` | Algorithm ID. |
| `plugins[].variant` | Variant reported by the initialized plug-in. |
| `plugins[].short_name` | Display name in that declaration, such as `EDF`. |
| `plugins[].layers` | Owned layers in order, L1 for requests, L2 for dispatch and L3 for admission and resources. |
| `plugins[].api_required` | Required interface version, `MAJOR.MINOR`. |
| `plugins[].l2_mode` | `KEY` supplies ordering keys, `SELECT` chooses the job. Null without L2. |
| `plugins[].requires_may_change` | The plug-in's required [permissions](08_resource_management.md#863-prohibited-actions-and-policy_may_change) in order, `K` to request a count different from the class count, `SHED` to drop a track and `REJECT` to refuse admission. This list can be empty even when the scenario allows all three. |
| `plugins[].decision_kinds` | Decisions with declared worst-case execution time (WCET), in declaration order. |
| `plugins[].counters` | Counter declarations in declaration order. |
| `plugins[].uses_rng` | True if the plug-in declares use of random numbers or called `rng()` in this run. |
| `plugins[].reads_class_meta` | Declares use of track-class metadata. |
| `plugins[].admission_release_rule` | Declared rule for releasing a deleted task's utilization, null for an empty declaration. |
| `plugins[].interface` | `POLICY` for the combined `IPolicy` interface. Absent for the separate layer interfaces. |
| `plugins[].events` | Only for `IPolicy`, subscribed [events](08_resource_management.md#86a2-hooks-and-timing) in the order below, `[]` for none. |
| `plugins[].order` | Zero-based position in `policy.order` for either interface. Absent if that key is unset. |

The subscription order in `events` is `TRACK_CONFIRMED` (confirmation), `LOOK_END` (look completion), `JOB_DISCARDED` (expiry), `TRACK_DELETED` (termination), `FRAME` (frame boundary), `TIMER` (policy timer) and `BEAM_IDLE` (idle antenna). The array skips events the plug-in did not request.

**Decision kinds.** The source and basis arrays use the same zero-based positions as the declarations. In these keys, `<s>` is the [prefix formed from the algorithm ID](00_document_guide.md#07-parameter-tables). [CH08 8.13.2](08_resource_management.md#8132-wcet-provenance-keys) gives their formats.

| Field | Meaning |
|---|---|
| `plugins[].decision_kinds[].name` | Declared decision name. Hyphens separate groups of uppercase letters and digits. The first character must be a letter. |
| `plugins[].decision_kinds[].wcet_us` | Declared cost in µs as a decimal string. |
| `plugins[].decision_kinds[].source` | `alg.<s>.wcet_source` entry, `MEASURED` for a measurement, `PUBLISHED` for a source or `DESIGN` for a design value. A missing or empty entry counts as `DESIGN`. |
| `plugins[].decision_kinds[].basis` | Corresponding `alg.<s>.wcet_basis` text, empty if absent. |

**Counters**

| Field | Meaning |
|---|---|
| `plugins[].counters[].name` | Declared counter name. |
| `plugins[].counters[].integer` | True for an integer counter, false for a real one. |

**Admission.** The host reports these counts for [deferred decisions](08_resource_management.md#admission-transitions) at finalization. A deferral and its outcome can occur in the same callback. Direct decisions without a deferral contribute nothing.

| Field | Meaning |
|---|---|
| `admission.deferred` | Tracks deferred, once per track. |
| `admission.admitted` | Deferred tracks explicitly admitted. |
| `admission.auto_admitted` | Deferred tracks admitted at the time limit. |
| `admission.rejected` | Deferred tracks refused admission. |
| `admission.ended` | Tracks that ended while still awaiting a decision. |

### 12.7.3 Manifest digest and result-related configuration hash

To check whether two `OK` runs produced the same results, compare `results.result_hash`. [CH10 10.1.9](10_scenarios.md#1019-configuration-and-scenario-hashes-eq-10-002--eq-10-004) explains what each hash checks and defines the canonical JSON encoding (JCS).

| Value | What enters | What stays out |
|---|---|---|
| `manifest_sha256` in [`DONE`](#1213-completion-and-done) | Every byte of `manifest.json`, including the final line feed | Nothing in the file |
| `manifest_digest` | All remaining top-level members, including input paths and file hashes, findings, plug-ins, admission counts when present, CSV inventory and results | Only `env` and `manifest_digest` |

<a id="eq-12-004"></a>
**EQ-12-004 Manifest digest** [D]

```math
h_{man}=\mathrm{SHA256}\bigl(\mathrm{UTF8}(\mathrm{JCS}(\mathcal M\setminus
\{\texttt{env},\texttt{manifest\_digest}\}))\bigr).
```

Here $`\mathcal M`$ is the parsed manifest. The exclusions apply only at the root. For example, appending a TOML comment on a new line leaves the resolved settings unchanged while changing `config.files[].sha256` and therefore $`h_{man}`$.

<a id="eq-12-013"></a>
**EQ-12-013 Hash of the result settings** [D]

```math
\begin{aligned}
K_\varnothing &= X\setminus\{\texttt{run.master\_seed},\texttt{run.index}\},\\
h^{res}_{cfg} &= \mathrm{SHA256}\bigl(\mathrm{UTF8}(\mathrm{JCS}(
P_{K_\varnothing}(J(\mathcal C))))\bigr).
\end{aligned}
```

Here $`J(\mathcal C)`$ denotes `config.resolved`. The JSON mapping $`J(\cdot)`$, exclusion set $`X`$ and pruning operation $`P`$ follow [CH10 10.1.9](10_scenarios.md#eq-10-002). The hash retains the master seed and run index.

The [TV-LOG-002 input and canonical bytes](../../tests/vectors/TV-LOG-002.toml) give a short check on number formatting and pruning. Changing only `logging.level` changes the full configuration hash and preserves the hash of the result settings [D].

### 12.7.4 Exploratory classification

You can reproduce the ordered reasons from `models`, `flags` and the purpose in `config.resolved` alone. [CH10 10.1.6](10_scenarios.md#1016-variant-selection-exploratory-flags-and-purpose) explains which settings can contribute. A run from `scenario.resolved.toml` [omits the reasons](10_scenarios.md#1018-writing-resolved-files-in-canonical-form) that come only from settings for generating targets.

<a id="alg-12-3"></a>
**Algorithm 12.3 EXPLORATORY**

PHAROS builds `flags.exploratory_reasons` from an empty list by appending each matching reason once, in table order. It sets `flags.exploratory` to true exactly when the list is nonempty.

| Reason | Condition |
|---|---|
| `UNDOCUMENTED_BASIS` | At least one item has `basis` other than `SOURCE` and both `deviations` and `adr` empty. This uses the registry list, even when `deviations_run` is empty. |
| `DEFERRED_ITEM` | An item has `status` = `DEFERRED`. [Item selection](00_document_guide.md#063-model-items-versions-and-variants) excludes such items in configured runs. |
| `UNKNOWN_KEYS_ALLOWED` | `flags.allow_unknown_keys` is true. |
| `ORACLE` | `flags.oracle` is true. |
| `PLUGIN_LENIENT` | `flags.plugin_lenient` is true. |
| `EXPERIMENTAL_VARIANT` | `flags.experimental_marks` is nonempty or an item has `class` = `EXPERIMENTAL` or nonempty `experimental_values`. |
| `REFERENCE_CHANGED` | `flags.reference_marks` is nonempty or an item has nonempty `reference_changed`. |
| `VALIDATION_VARIANT` | An item has `class` = `VALIDATION` or nonempty `validation_values`, and `config.resolved.meta.purpose` is neither `VALIDATION` nor `TEST`. A missing purpose also allows the reason. |

### 12.7.5 Write timing and contents by status

PHAROS builds the manifest after closing the CSV logs, using the information available at that point. In this table, the hash of `{}` is the SHA-256 of those two UTF-8 bytes.

| Outcome or last step reached | Contents at finalization |
|---|---|
| Configuration not accepted ([S0 to S2](10_scenarios.md#1015-resolution-stages)) | `config.resolved` is `{}` and all four hashes in `config` equal the hash of `{}`. `config.files`, `models`, `plugins`, both mark lists, `logmeta.tracker_modes`, `rng.draws`, `tables.eta_k` and `scenario.groups` are empty. `scenario.load` and `scenario.truth_envelope` are null. `flags.oracle` and `flags.plugin_lenient` are false. `run.policy_name` is `NONE` and `log.level` gives the fallback value `L1` for `logging.level`. The identity, unknown-key permission, validation findings and environment remain. |
| Configuration accepted, scenario or run assembly rejected | The three configuration hashes, resolved object, `config.files`, `log.level`, models, tracker modes, flags, policy name, thresholds and findings remain. The scenario hash is the hash of `{}`. Load, groups, truth envelope, plug-ins and random draw counts keep the defaults above. |
| Any `REJECTED` | `run.stop` and `results` are null. `log.files` lists just `summary.csv`, which contains the header alone. |
| `ABORT_*` | `run.stop` records the stop. Results, admission counts and random draw counts cover the run so far. Only [initialized plug-ins](#1272-model-items-and-plugins) appear in `plugins`. With no records, each stream digest covers only its header. With `E-RES MXCSR_START`, `run.policy_name` is `NONE` and `tables.eta_k` is empty even if the configuration was accepted. |
| `OK` | The results include the run-end records and final counts. `run.stop` is null. |

`config.files` lists each resolved file only after a successful write. A stop before scenario acceptance leaves the scenario hash at the hash of `{}`. After a late failure, [completion](#1213-completion-and-done) determines which files remain.

### 12.7.6 JSON Schema

The [run schema](../../schemas/manifest.schema.json) defines the required fields, types, ranges and spellings. Before writing, PHAROS checks that all values can be written as JSON, that the object with its digest satisfies the schema and that only items with IDs starting with `ALG-EXT-` use `EXT:` labels in `models[].adr`.

**Diagnostic manifest.** If a check fails, PHAROS writes `run.status` = `ABORT_IO`, `run.stop.code` = `E-IO` and `run.stop.rule` = `MANIFEST_SCHEMA`. `run.stop.message` gives the first failing JSON Pointer, empty for the root. The diagnostic manifest includes `results` even if the run was rejected. In that case the five streams contain no records and their combined result hash matches `DONE`. PHAROS keeps any earlier stop time. Otherwise the time is $`T_{end}`$ for a completed run or −1 µs for a rejection. PHAROS recomputes the [manifest digest](#eq-12-004) and writes the object without another check or a model card.

### 12.7.7 TV-LOG-006 Sample manifest

The [sample manifest](../../tests/vectors/data/tv-log-006_manifest.json) is a synthetic formatting example. It includes populated deviation lists and uses the [TV-LOG-002](../../tests/vectors/TV-LOG-002.toml) configuration. The [expected values and edits](../../tests/vectors/TV-LOG-006.toml) let a writer check file bytes, configuration hashes and the manifest digest independently [D].

**Record of INF-MANIFEST-v1** ([registry](../../registry/log.toml))

| Field | Specification |
|---|---|
| Variants | `JSON-2020-12` (default) [B] uses JSON Schema Draft 2020-12 ([Wright et al. (2022)](C_references.md#json-schema-2020-12)). |
| Domain and errors | [Writer checks and diagnostic output](#1276-json-schema). |
| Code | [manifest.cpp](../../src/log/manifest.cpp), [manifest_models.cpp](../../src/log/manifest_models.cpp), [run_manifest.cpp](../../src/app/run_manifest.cpp) |
| Tests | [TV-LOG-002](#tv-log-002), [TV-LOG-006](#tv-log-006), [TST-LOG-019](#tst-log-019) |
| Sources | SHA-256 [B] ([National Institute of Standards and Technology (2015)](C_references.md#nist-fips180-4)). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-016"></a>REQ-LOG-016 | The writer shall check a normal manifest against the [run schema](#1276-json-schema) and report a failed check in a diagnostic manifest. | The sample passes. Adding `run.hostname` or deleting `scenario.load.q10`, `plugin_api`, `models[0].deviations_run` or `models[0].class` gives `ABORT_IO` and the expected pointer. A failed schema check preserves a prior stop time. | [test_tv_log_006.cpp](../../tests/unit/manifest/test_tv_log_006.cpp) `[manifest][TV-LOG-006]` and [test_status_rules.cpp](../../tests/unit/manifest/test_status_rules.cpp) `[manifest][status]` |
| <a id="req-log-017"></a>REQ-LOG-017 | Generated environment metadata shall omit account, host, output path and network address fields. Compiler options shall omit definitions and include paths. | No such environment fields or `/D`, `/I` or `/external:I` options. | [test_build_info.cpp](../../tests/unit/manifest/test_build_info.cpp) `[manifest][build_info]` checks `/D` and `/I`. [CTest `pu_manifest_build_info_options`](../../cmake/BuildInfo.cmake) also checks `/external:I`. [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-017]` checks the generated run environment against the declared fields and platform values. |
| <a id="req-log-018"></a>REQ-LOG-018 | `manifest_digest` shall equal [EQ-12-004](#eq-12-004) for the included fields. | Exact sample digest, unchanged by the environment edits and changed by the run-index edit. | [test_tv_log_006.cpp](../../tests/unit/manifest/test_tv_log_006.cpp) `[manifest][TV-LOG-006]` |
| <a id="req-log-019"></a>REQ-LOG-019 | `flags.exploratory` and `flags.exploratory_reasons` shall follow [Algorithm 12.3](#alg-12-3). | Exact lists for eight isolated reasons, all eight in order and none. Both a validation class and a validation value respect the `VALIDATION` and `TEST` purposes. | [test_status_rules.cpp](../../tests/unit/manifest/test_status_rules.cpp) `[manifest][explore][TST-LOG-019]` |
| <a id="req-log-020"></a>REQ-LOG-020 | `config.hash_result_keys` shall equal [EQ-12-013](#eq-12-013). | Exact sample hash, changed by the seed edit. Identical across all four `logging.level` values in each of three scenarios. | [test_tv_log_002.cpp](../../tests/unit/manifest/test_tv_log_002.cpp) `[manifest][TV-LOG-002]` and [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration][TST-LOG-004][TST-LOG-005]` |

## 12.8 Result-hash records (INF-HASH-v2)

<a id="inf-hash-v2"></a>
To recompute the result hash from `manifest.json`, [combine the five stream digests](03_execution_semantics.md#eq-03-025) in `results.streams`. To recompute a stream digest, [frame](03_execution_semantics.md#eq-03-024) its header and [records](#1283-record-formats) in [emission order](#1284-record-emission-and-ordering).

PHAROS does not save the binary records. To locate a difference, reconstruct the affected stream from the CSV files of an `OK` run at `logging.level` = `L3`. Two cases need extra care.

- For a target that spawns between [sampling ticks](#1263-truthcsv), the CSV files lack the position and velocity in `SPAWN`.
- `INIT_STATE` holds the fitted state and covariance. [`looks.csv`](#1252-columns) reports the combination over modes, whose last digits can differ with nondefault [initial mode probabilities](07_tracker_track_management.md#eq-07-022).

### 12.8.1 Streams and versions

All five [stream headers](03_execution_semantics.md#381-streams) use format version 1. The record numbers below are local to each stream. Completed runs differing only in policy have the same `truth/1` digest ([REQ-EXE-018](03_execution_semantics.md#req-exe-018)). A run that stops early can have fewer truth records.

### 12.8.2 Enumeration codes

A `code` field is a two-byte number from the enumeration named in the record table. One token can have different numbers. For example, `SCENARIO_END` is 4 in `job_end_cause` and 10 in `track_end_reason`. Zero means the field does not apply, except in `cause`, where it means `NONE`. Reserved codes have no token. The [campaign hash](#eq-12-012) uses `run_status`. No `JOB` record has state `RUNNING`.

| Enumeration | Code and token |
|---|---|
| `task_kind` | 1 `TRACK`, 2 `INIT`, 3 `CONFIRM`, 4 `SEARCH`, 5 `RESERVED`, 6 `OVERHEAD` |
| `combine` | 1 `BLAIR-OR`, 2 `NCI` |
| `job_state` | 1 `DONE`, 2 `DISCARDED`, 3 `CANCELLED`, 4 `PENDING`, 5 `RELEASED`, 6 `RUNNING` |
| `job_end_cause` | 1 `EXPIRY`, 2 `PLUGIN`, 3 `TRACK_END`, 4 `SCENARIO_END` |
| `stop_kind` | 1 `DECISION`, 2 reserved |
| `angle_src` | 1 `MONOPULSE`, 2 reserved |
| `init_cause` | 1 `CUE`, 2 reserved |
| `track_end_reason` | 1 `EXISTENCE`, 2 `COUNT_K`, 3 `SCORE`, 4 `NO_UPDATE`, 5 `COVARIANCE`, 6 `COVERAGE_EXIT`, 7 `SHED`, 8 `REJECT`, 9 `INIT_FAIL`, 10 `SCENARIO_END` |
| `target_class` | 1 `AIRCRAFT`, 2 reserved |
| `truth_end_reason` | 1 `DECLARED_END`, 2 reserved, 3 `SCENARIO_END` |
| `cov_reason` | 1 `FOV_ANGLE`, 2 `RANGE_WINDOW`, 3 `EARTH_BLOCK` |
| `out_reason` | 1 `FOV_ANGLE`, 2 `RANGE_WINDOW`, 3 `EARTH_BLOCK`, 4 `TRUTH_END`, 5 reserved, 6 `SCENARIO_END` |
| `eval_kind` | 1 `EVAL_COV_ENTER`, 2 `EVAL_PRIMARY`, 3 `EVAL_MISASSOC`, 4 `EVAL_SWAP`, 5 `EVAL_FAIL`, 6 `EVAL_CENSOR`, 7 `EVAL_EXCLUDE` |
| `eval_state` | 1 `FAILED`, 2 `CENSORED`, 3 `EXCLUDED` |
| `cause` | 0 `NONE`, 1 `F0`, 2 `F1`, 3 `F2A`, 4 `F2B`, 5 `F3` |
| `sub` | 1 `INIT_FAIL`, 2 `NOT_CONFIRMED`, 3 `GRID`, 4 `PREPOINT`, 5 `TERM`, 6 `END`, 7 `UPDATE`, 8 `MISASSOC`, 9 `SHED`, 10 `REJECT`, 11 `EXISTENCE`, 12 `COUNT_K`, 13 `SCORE`, 14 `NO_UPDATE`, 15 `COVARIANCE`, 16 `COVERAGE`, 17 `TRUTH_END`, 18 reserved, 19 `SCENARIO_END`, 20 `COVEXIT_PRED`, 21 `NO_COVERAGE`, 22 `NO_CUE`, 23 `SHORT`, 24 `COVERAGE_EXIT`, 25 `PREUPDATE` |
| `form` | 1 `RATIO`, 2 `RMS`, 3 `MEAN`, 4 `QUANT`, 5 `COUNT`, 6 `KM`, 7 `AJ` |
| `run_status` | 1 `OK`, 2 `REJECTED`, 3 `ABORT_PLUGIN`, 4 `ABORT_NUMERIC`, 5 `ABORT_RESOURCE`, 6 `ABORT_IO`, 7 `ABORT_USER` |

The `axes` byte in `EVENT` is the sum of the bits for the [violated limits](#1265-eval_eventscsv), 1 for `B`, 2 for `E`, 4 for `R` and 8 for `A`.

### 12.8.3 Record formats

Each payload starts with the two-byte record number `rec`. The lengths exclude the four-byte frame length, and `len` counts UTF-8 bytes. [Canonical encoding](03_execution_semantics.md#382-canonical-encoding) defines the types, strings and absent values. Within a row the type applies to each field from left to right. Brackets give the array length without an extra count. Times are in µs, bearing and elevation in radians, and three-component vectors in east, north, up order.

#### `truth/1`

**`SAMPLE` (86 bytes).** One live target at a [`truth.csv` grid point](#1263-truthcsv).

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 1 (`SAMPLE`). |
| 2 | `target_id` | `u32` | Sampled target. |
| 3 | `t_us` | `i64` | Grid time. |
| 4–6 | `p_enu_m`, `v_enu_mps`, `a_enu_mps2` | `f64[3]` | Position (m), velocity (m/s) and acceleration (m/s²). |

**`SPAWN` (72 bytes).** Initial state at the start of a target's lifetime.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 2 (`SPAWN`). |
| 2 | `target_id` | `u32` | New target. |
| 3 | `t_us` | `i64` | Spawn time. |
| 4 | `cls` | `code` | `target_class`. |
| 5 | `rcs_mean_m2` | `f64` | Mean radar cross section (m²). |
| 6–7 | `p_enu_m`, `v_enu_mps` | `f64[3]` | Initial position (m) and velocity (m/s). |

**`END` (16 bytes).** Only a declared lifetime ending before run end produces this record. Record number 3 is unused in this stream.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 4 (`END`). |
| 2 | `target_id` | `u32` | Departing target. |
| 3 | `t_us` | `i64` | Lifetime end. |
| 4 | `reason` | `code` | `truth_end_reason`, always `DECLARED_END` here. |

#### `timeline/1`

**`DWELL` (77 bytes).** One [dwell command](08_resource_management.md#83a3-remaining-dwell-command-fields), regardless of how many [`dwells.csv` rows](#1241-dwellscsv) describe it. A `SEARCH` look has no commands.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 1 (`DWELL`). |
| 2–3 | `start_us`, `end_us` | `i64` | Start of this dwell and start plus this job's duration per dwell. |
| 4 | `task_kind` | `code` | Kind of job. |
| 5 | `track_id` | `u32` | Track addressed by the command. |
| 6 | `job_id` | `u64` | Job executing the look. |
| 7–8 | `idx`, `k` | `u8` | Zero-based dwell index and number of dwells in the look. |
| 9 | `waveform` | `u8` | Waveform number. |
| 10 | `combine` | `code` | Rule for combining dwells. |
| 11–12 | `b_hat_rad`, `e_hat_rad` | `f64` | Commanded beam bearing and elevation. |
| 13–14 | `r_hat_m`, `gate_half_m` | `f64` | Range gate center and half-width (m). |
| 15 | `threshold_lin` | `f64` | Detection threshold in linear units. |

**`JOB` (62 bytes).** Final report for one job, including a job left pending or released at run end.
The `dwell_us` column and the event arguments are outside the five binary record layouts. The selected duration can still affect the result hash through dwell times, measurements and metrics, including [nominal utilization](11_evaluation_metrics.md#eq-11-032) for a job that never starts.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 2 (`JOB`). |
| 2 | `t_us` | `i64` | Time of completion, discard, cancellation or run-end reporting. |
| 3 | `job_id` | `u64` | Reported job. |
| 4 | `task_kind` | `code` | Job kind. |
| 5 | `track_id` | `u32` | Track ID, zero for `SEARCH`. |
| 6–7 | `state`, `end_cause` | `code` | `job_state` and `job_end_cause`. The `end_cause` code is 0 for `DONE`, `EXPIRY` for `DISCARDED`, `PLUGIN` or `TRACK_END` for `CANCELLED`, and `SCENARIO_END` for `PENDING` or `RELEASED`. |
| 8–9 | `release_us`, `deadline_us` | `i64` | Effective release and deadline. |
| 10–11 | `start_us`, `end_us` | `i64` | Actual look interval, both −1 for an unstarted job. |
| 12 | `k` | `u8` | Dwell count. |
| 13 | `clamped` | `boolean` | Whether the effective release was clamped. |

**`STOP` (20 bytes).** One uninterrupted segment of antenna time held for a decision under [`HOLD-DECLARED`](08_resource_management.md#mdl-rrm-decovh-v1).

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 3 (`STOP`). |
| 2–3 | `start_us`, `end_us` | `i64` | Start and scheduled end of this hold, even if the end falls after run end. |
| 4 | `stop_kind` | `code` | `DECISION`. |

**`RESERVED` (26 bytes).** One reserved interval.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 4 (`RESERVED`). |
| 2–3 | `start_us`, `end_us` | `i64` | Start and scheduled end of the block, even when it extends past run end. |
| 4 | `block_no` | `u64` | Zero-based block number. |

**`COUNT` (18 + `len(counter)` bytes).** One `PLUGIN_COUNT` result, including a declared counter whose value is zero.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 5 (`COUNT`). |
| 2 | `plugin_index` | `u32` | Zero-based plug-in index. |
| 3 | `counter` | `str` | Declared counter name. |
| 4 | `value` | `f64` | Final counter value. |

#### `meas/1`

**`DET` (122 bytes).** One [detection](#1242-detectionscsv) before association. The binary record places bearing before elevation.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 1 (`DET`). |
| 2 | `det_id` | `u64` | Detection ID. |
| 3 | `start_us` | `i64` | Dwell start for `BLAIR-OR`, first dwell start for `NCI`. |
| 4–5 | `idx`, `k_int` | `u8` | Zero-based dwell index and 1 for `BLAIR-OR`, zero and the look's dwell count for `NCI`. |
| 6 | `bin` | `i32` | Range bin. |
| 7 | `snr_lin` | `f64` | Observed sum-channel power in noise units, summed across dwells for `NCI`. |
| 8–10 | `range_m`, `b_rad`, `e_rad` | `f64` | Measured range (m), bearing and elevation. |
| 11–12 | `r_b_lin`, `r_e_lin` | `f64` | Bearing and elevation monopulse ratios. |
| 13–15 | `sigma_r_m`, `sigma_b_rad`, `sigma_e_rad` | `f64` | Standard deviations for range (m), bearing and elevation. |
| 16 | `rho_be` | `f64` | Bearing–elevation correlation. |
| 17 | `t_meas_us` | `i64` | [Measurement time](06_radar_sensor_model.md#eq-06-014). |
| 18 | `angle_src` | `code` | `MONOPULSE`. |
| 19 | `domain_warn` | `boolean` | Whether the angle estimate triggered the monopulse domain warning. |
| 20 | `provenance` | `u32` | [Origin target](06_radar_sensor_model.md#eq-06-040), `0xFFFFFFFF` for a false alarm. |
| 21–22 | `merged`, `false_alarm` | `boolean` | `merged` marks at least two contributors. `false_alarm` marks none. |
| 23 | `n_contrib` | `u8` | Distinct contributors to the bin, capped at 255. `NCI` uses the union over dwells. |

**`TRUTH_ROW` (128 bytes).** One [contributing target](06_radar_sensor_model.md#eq-06-039) in one dwell, even for `NCI`. Only [`dwells.csv`](#1241-dwellscsv) rows with `truth_in_gate` = 1 qualify.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 2 (`TRUTH_ROW`). |
| 2 | `start_us` | `i64` | Dwell start. |
| 3 | `idx` | `u8` | Zero-based dwell index. |
| 4 | `target_id` | `u32` | Contributor. |
| 5 | `t_truth_us` | `i64` | Time of the truth query. |
| 6–8 | `range_m`, `b_rad`, `e_rad` | `f64` | True range (m), bearing and elevation. |
| 9 | `vr_mps` | `f64` | Radial velocity (m/s). |
| 10 | `bin` | `i32` | Contributor's range bin. |
| 11 | `rcs_m2` | `f64` | Radar cross section for this illumination (m²). |
| 12 | `snr_mean_lin` | `f64` | Link signal-to-noise ratio at the mean cross section, before beam, scan and Doppler factors. |
| 13 | `snr_inst_lin` | `f64` | This target's noiseless sum-channel power in noise units, including those factors. |
| 14 | `sigma_lin` | `f64` | Sum-pattern voltage response. |
| 15–17 | `pointing_loss_db`, `scan_gain_db`, `doppler_loss_db` | `f64` | Pointing loss, scan gain and Doppler loss (dB). |
| 18 | `illum` | `u32` | Illumination counter before its look-end increment. |
| 19 | `has_obs` | `boolean` | Whether bin power is present. Every contributing bin is evaluated, so this is 1. |
| 20 | `obs_snr_lin` | `f64` | Observed power in noise units for this dwell, common to all contributors in the bin. |

#### `track/1`

**`INIT` (24 bytes).** Creation of a track from a cue.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 1 (`INIT`). |
| 2 | `track_id` | `u32` | New track. |
| 3 | `t_us` | `i64` | `TRACK_INIT` time. |
| 4 | `cause` | `code` | `init_cause`, always `CUE`. |
| 5 | `source_id` | `u64` | Cue ID, numbered from zero in processing order within the run. |

**`UPDATE` (257 + 8 × `n_modes` bytes).** One filter update, which can use [several detections](07_tracker_track_management.md#722-measurements-per-look).

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 2 (`UPDATE`). |
| 2 | `track_id` | `u32` | Updated track. |
| 3 | `t_post_us` | `i64` | Time of the posterior state. |
| 4 | `det_id` | `u64` | First detection used. Under `IPDA-PDA`, the first gated detection in bin order. |
| 5 | `opportunistic` | `boolean` | Whether the look addressed another track. |
| 6 | `x` | `f64[6]` | Posterior position (m), then velocity (m/s). |
| 7 | `p_ut` | `f64[21]` | Posterior covariance, upper triangle in [EQ-12-005](#eq-12-005) order. |
| 8 | `n_modes` | `u8` | Number of tracker modes. |
| 9 | `mu` | `f64[n_modes]` | Posterior mode probabilities in `logmeta.tracker_modes` order. |
| 10 | `has_p` | `boolean` | Whether the track maintains an existence probability. |
| 11 | `p_exist` | `f64` | Existence probability at the update, zero if `has_p` = 0. |
| 12 | `nis` | `f64` | First detection's three-dimensional [squared distance from the combined prediction](07_tracker_track_management.md#eq-07-032), even when `has_p` = 0. |

The [update join](#1254-updatescsv) identifies the other detections. A least-squares fix produces no `UPDATE` record.

**`MISS` (43 bytes).** A missed detection on the track's own `TRACK`, `INIT` or `CONFIRM` look.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 3 (`MISS`). |
| 2 | `track_id` | `u32` | Addressed track. |
| 3 | `t_us` | `i64` | Look completion time. |
| 4 | `job_id` | `u64` | Job that executed the look. |
| 5 | `has_p` | `boolean` | Whether the track maintains an existence probability. |
| 6–7 | `p_exist`, `pd_hat_used` | `f64` | Existence probability after the look and estimated detection probability used, both zero if `has_p` = 0. |
| 8 | `cons_miss` | `i32` | Consecutive missed detections after this look. |

**`CONFIRM` (22 bytes).** Delivery of the confirmation decision.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 4 (`CONFIRM`). |
| 2 | `track_id` | `u32` | Confirmed track. |
| 3 | `t_us` | `i64` | `TRACK_CONFIRM` time. |
| 4 | `p_exist` | `f64` | Existence probability saved at the decision. |

**`END` (16 bytes).** Termination of one track.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 5 (`END`). |
| 2 | `track_id` | `u32` | Terminated track. |
| 3 | `t_us` | `i64` | Time of `TRACK_DELETE` or `COVERAGE_EXIT`. |
| 4 | `reason` | `code` | `track_end_reason`, including `COVERAGE_EXIT` for any predicted coverage exit. |

**`INIT_STATE` (230 bytes).** [Filter initialization](07_tracker_track_management.md#eq-07-039) from the least-squares fit. All modes start with the same state and covariance.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 6 (`INIT_STATE`). |
| 2 | `track_id` | `u32` | Initialized track. |
| 3 | `t_post_us` | `i64` | Reference time of the last fix. |
| 4 | `x` | `f64[6]` | Fitted position (m), then velocity (m/s). |
| 5 | `p_ut` | `f64[21]` | Initial covariance in the same order as `UPDATE`. |

#### `eval/1`

**`EVENT` (88 bytes).** One judgment or notification from [`eval_events.csv`](#1265-eval_eventscsv).

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 1 (`EVENT`). |
| 2–3 | `t_us`, `t_evt_us` | `i64` | Processing time and evaluation event time. |
| 4 | `kind` | `code` | `eval_kind`. |
| 5–6 | `target_id`, `track_id` | `u32` | Target and associated track, with track ID 0 when absent. |
| 7–9 | `cause`, `sub`, `sub_cov` | `code` | Failure cause, reason and `cov_reason` for `COVERAGE`. |
| 10 | `axes` | `u8` | [F1 bit mask](#1282-enumeration-codes). |
| 11 | `has_err` | `boolean` | Whether an estimate supplies errors. Zero clears all six following fields. |
| 12 | `dr_m` | `f64` | Range error (m). |
| 13–16 | `db_rad`, `de_rad`, `thb_rad`, `the_rad` | `f64` | Bearing and elevation errors, then beamwidths. All four are zero even with `has_err` = 1 if estimated range is below 1 m. |
| 17 | `dn` | `f64` | Normalized distance. |
| 18 | `swap_to` | `u32` | New target for `EVAL_SWAP`, `0xFFFFFFFF` otherwise. |

**`TARGET` (449 + `len(class_id)` + 24 × `n_man` bytes).** One [`targets.csv`](#1262-targetscsv) result. Each maneuver array has one entry per configured threshold in declaration order. Unused CSV positions take no bytes.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 2 (`TARGET`). |
| 2 | `target_id` | `u32` | Scenario target, including an excluded one. |
| 3 | `cls` | `code` | `target_class`. |
| 4 | `class_id` | `str` | Track class name. |
| 5 | `weight` | `f64` | Class weight. |
| 6 | `decl_waveform` | `u8` | Declared waveform. |
| 7 | `rcs_mean_m2` | `f64` | Mean radar cross section (m²). |
| 8–9 | `t_spawn_us`, `t_end_us` | `i64` | Lifetime bounds. |
| 10 | `end_reason` | `code` | `truth_end_reason`. |
| 11–13 | `t_cue_us`, `t_in_us`, `t_out_g_us` | `i64` | Cue, coverage entry and end of exposure. |
| 14–18 | `out_reason`, `state`, `cause`, `sub`, `sub_cov` | `code` | Exposure end reason, `eval_state`, failure cause, reason and `cov_reason`. |
| 19 | `t_evt_us` | `i64` | Time of the final outcome. |
| 20 | `primary_track_id` | `u32` | Primary track, zero without one. |
| 21–22 | `t_conf_us`, `t_mis_us` | `i64` | Confirmation and misassociation times. |
| 23 | `n_swap` | `i32` | Primary track swaps. |
| 24–25 | `t_f1_us`, `t_del_us` | `i64` | F1 and deletion times. |
| 26 | `del_reason` | `code` | `track_end_reason` at deletion. |
| 27–28 | `lambda_del_us`, `lambda_vis_us` | `i64` | Deletion delay and duration without visibility. |
| 29 | `waste_time_us` | `i64` | Wasted beam time. |
| 30–31 | `waste_energy_j`, `tc` | `f64` | Wasted energy and primary track completeness. |
| 32 | `n_acc` | `i64` | Accuracy sample count. |
| 33–34 | `sse_pos_m2`, `sse_vel_m2ps2` | `f64` | Sums of squared position and velocity errors. |
| 35 | `n_man` | `u8` | Number of entries in `evaluation.acc.maneuver_thr_mps2` (1–4). |
| 36 | `sse_pos_man_m2` | `f64[n_man]` | Sums of squared position errors by threshold. |
| 37 | `n_acc_man` | `i64[n_man]` | Corresponding sample counts. |
| 38 | `n_pt` | `i64` | Pointing sample count. |
| 39–40 | `sse_ptr_m2`, `sse_ptx_m2` | `f64` | Sums of squared range and cross-range pointing errors. |
| 41–42 | `sum_nu`, `sum_ploss_db` | `f64` | Sums of normalized pointing error and pointing loss. |
| 43–44 | `sum_nees3`, `sum_nees6` | `f64` | Sums of normalized position and full-state estimation errors squared. |
| 45 | `n_nees` | `i64` | Sample count for each estimation error sum. |
| 46 | `sum_nis` | `f64` | Sum of [normalized innovation squared per component used](11_evaluation_metrics.md#eq-11-021) over the retained updates. |
| 47–48 | `n_nis`, `n_looks` | `i64` | Innovation sample count and look count for cost. |
| 49–50 | `energy_j`, `radar_time_s` | `f64` | Energy and dwell time. |
| 51 | `has_cost` | `boolean` | Whether exposure is positive. Zero clears all five following fields. |
| 52–53 | `e_bar_jps`, `t_bar` | `f64` | Energy and dwell time per second of exposure. |
| 54–55 | `c1`, `c2` | `f64` | Energy and time costs. |
| 56 | `t_samp_s` | `f64` | Mean sampling period, also zero when `n_looks` = 0. |
| 57–58 | `n_dl_miss`, `n_pl` | `i32` | Deadline misses and pointing loss sample count. |
| 59 | `sse_vel_man_m2ps2` | `f64[n_man]` | Sums of squared velocity errors by threshold. |
| 60–61 | `t_ref_us`, `covexit_residual_us` | `i64` | Acquisition reference time and residual exposure at predicted exit, each −1 if absent. |
| 62 | `tc_any` | `f64` | Completeness over all confirmed tracks. |
| 63–64 | `n_grid_cov`, `n_lowelev` | `i64` | Exposure grid count and low-elevation count. |
| 65 | `sse_acc_m2ps4` | `f64` | Sum of squared acceleration errors. |
| 66 | `n_grid` | `i64` | Accuracy grid count. |
| 67–69 | `sse_pos_grid_m2`, `sse_vel_grid_m2ps2`, `sse_acc_grid_m2ps4` | `f64` | Grid sums of squared position, velocity and acceleration errors. |
| 70–71 | `n_man_on`, `n_man_undet` | `i32` | Maneuver onsets and undetected onsets. |
| 72 | `sum_lambda_man_us` | `i64` | Total maneuver detection delay. |
| 73 | `n_norow` | `i32` | Pointing samples without a matching truth row. |

<a id="hash-metric"></a>
**`METRIC` (49 + `len(metric)` + `len(group)` bytes).** One record per [checked summary row](#1264-summarycsv), including `QUANT` and `COUNT` rows. The displayed `value` has no field of its own.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 3 (`METRIC`). |
| 2 | `e` | `u32` | Metric number, zero for a count. |
| 3–4 | `metric`, `group` | `str` | Metric and group tokens. |
| 5 | `form` | `code` | Aggregation form. |
| 6 | `defined` | `boolean` | Whether `value` is defined. |
| 7–8 | `a`, `b` | `f64` | Numerator and denominator for `RATIO` and `RMS` even when undefined, zero for other forms. |
| 9 | `y` | `f64` | Run observation only for a defined `MEAN`. All other cases, including `QUANT`, use zero. |
| 10 | `n` | `i64` | `n` of the [summary row](#1264-summarycsv), including the count itself for `COUNT`. |

**`QUANT` (10 + 16 × `n_pairs` bytes).** One [quantile sample set](#1266-quantcsv), including an empty set. Repeat fields 4 and 5 together once per pair.

| Order | Field | Type | Meaning |
|---|---|---|---|
| 1 | `rec` | `u16` | 4 (`QUANT`). |
| 2 | `e` | `u32` | Metric number. |
| 3 | `n_pairs` | `u32` | Number of distinct values, zero for an empty set. |
| 4 | `value` | `f64` | Sample value in strictly increasing order. |
| 5 | `count` | `u64` | Multiplicity of this value. |

### 12.8.4 Record emission and ordering

[Only the order within each stream matters](03_execution_semantics.md#381-streams). It follows the [event loop](03_execution_semantics.md#333-processing-loop), including new work at the same instant. Preserve the order of emission even when a record carries an earlier measurement or judgment time. For example, a look ending on a grid tick finishes before the tick, while the dwell starting at that instant follows it.

| Stream | Record order during the run |
|---|---|
| `truth` | At one time, `SPAWN` first, then `END`, then `SAMPLE`, each in increasing target ID order. |
| `timeline` | `JOB` on completion, discard or cancellation. A track ending before run end cancels unstarted jobs in increasing job ID order. `STOP` and `RESERVED` at the start of their intervals, `DWELL` at each dwell start. |
| `meas` | At look end, all `DET` in increasing detection ID order, then all `TRUTH_ROW` in increasing order of (dwell index, target ID). |
| `track` | `INIT` at `TRACK_INIT` and `CONFIRM` at `TRACK_CONFIRM` if the track still exists. At look end, `UPDATE` records form one group per nonempty dwell in dwell order for `BLAIR-OR`, at most one group for `NCI`. Within each group, updates follow increasing track ID. Then come `INIT_STATE`, `MISS` and `END` as applicable. Terminations (`END`) follow increasing track ID at `TM_TICK` and action order for policy terminations. |
| `eval` | `EVENT` in [evaluator call order](11_evaluation_metrics.md#1103-inputs-and-call-sites). At a grid tick the [grid order](11_evaluation_metrics.md#grid-order) applies. |

**At run end.** [Algorithm 12.1b](#alg-12-1b) gives the order of the final records.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-021"></a>REQ-LOG-021 | The five streams shall use the [record formats](#1283-record-formats) and [emission order](#1284-record-emission-and-ordering) above. | Exact bytes for all 20 record kinds in the layout test. Exact lengths and bytes for the 20 [sample records](#1285-tv-log-003-sample-records), five stream counts, byte totals and digests, and result hash. All five record counts match for `SCN-BLAIR-T1`. | [test_record_layouts.cpp](../../tests/unit/records/test_record_layouts.cpp) `[records][layout]`, [test_tv_log_003.cpp](../../tests/unit/records/test_tv_log_003.cpp) `[records][TV-LOG-003]` and [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]`. [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[REQ-LOG-021]` checks the full truth sequence. No single test observes the complete emission order of all five streams. |
| <a id="req-log-022"></a>REQ-LOG-022 | The truth stream shall emit records only at target spawns, declared ends and the 20 Hz grid. | `SCN-BLAIR-T1` has 3,301 truth records and 3,300 truth rows. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` checks both counts. [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[REQ-LOG-022]` reconstructs the digest for two targets with a spawn and a declared end between grid ticks. |

### 12.8.5 TV-LOG-003 sample records

**A missed detection takes 43 payload bytes.** [D] In sample 11 of [TV-LOG-003](../../tests/vectors/TV-LOG-003.toml), job 3 on track 1 ends at 3,002,000 µs with a consecutive missed-detection count of 1. The existence probability is present. The four framing bytes are `2b 00 00 00`. Offset 0 starts immediately after them.

| Offset | Field | Value | Bytes in write order (hex) |
|---|---|---|---|
| 0 | `rec` | 3 (`MISS`) | `03 00` |
| 2 | `track_id` | 1 | `01 00 00 00` |
| 6 | `t_us` | 3,002,000 | `90 ce 2d 00 00 00 00 00` |
| 14 | `job_id` | 3 | `03 00 00 00 00 00 00 00` |
| 22 | `has_p` | 1 | `01` |
| 23 | `p_exist` | 0.9 | `cd cc cc cc cc cc ec 3f` |
| 31 | `pd_hat_used` | 0.85 | `33 33 33 33 33 33 eb 3f` |
| 39 | `cons_miss` | 1 | `01 00 00 00` |

The vector gives the inputs and payload bytes for the other samples. It uses `class` for `cls` and `P_ut` for `p_ut`, writes job and detection IDs as hexadecimal strings and lists `QUANT` values and counts under `pairs`. Its final case lists the streams and encoded payloads in matching order, with the expected counts, byte totals, five digests and combined result hash.

## 12.9 Model-card generation (INF-MODELCARD-v1)

<a id="inf-modelcard-v1"></a>
### INF-MODELCARD-v1 Generate a model card from a manifest

A model card summarizes the models and policy plug-ins of one run for a paper or report. The Markdown page gives the run identity and outcome above two tables. The LaTeX file has the same tables without that header. A one-line note in both files explains how to read the model table. Both use the [entries saved with the run](#1272-model-items-and-plugins), so regeneration needs no registry files.

### 12.9.1 Generation rules

The run writes `model_card.md` after writing `manifest.json` if the manifest passed its schema check and the status is not `REJECTED`. This includes runs that stopped early. The results view can fill in missing formats without replacing existing files.

`--model-card <run_dir>` reads only `manifest.json`. If it passes the embedded [schema](#1276-json-schema) and `run.status` is not `REJECTED`, the command replaces `model_card.md` and then `model_card.tex`. A difference between the saved `registry.hash` and the executable's registry hash produces `W-REGISTRY` on standard error and one extra Markdown bullet. It leaves both tables unchanged.

The results view and the command hold the [output lock](#1211-paths) of the run or its campaign while they write the files. The manifest tells which lock covers the folder, so they read it once to find the lock and again under the lock. They write the cards into the folder that they locked, even if a link to it changes meanwhile. While another writer holds this lock, they write nothing and give the reason. The command gives the same reason for a folder that has no manifest yet because its run is still being written. It looks for such a writer only if the path has the form of a [run folder](#1211-paths).

<a id="alg-12-4"></a>
**Algorithm 12.4 MODEL_CARD_RUN**

The [Markdown](../../tests/unit/manifest/data/tv_log_008_model_card.md) and [LaTeX](../../tests/unit/manifest/data/tv_log_008_model_card.tex) examples fix the English labels, punctuation, table headings and column formats. Both files use UTF-8 and end every line with LF. Lists preserve manifest order and use a comma and a space unless specified below. Empty table cells display `-`, as do empty permission and class-reader lists in the header.

**Markdown header.** The title ends with the scenario ID and `s` followed by the master seed, `-r` and the run index padded on the left with zeros to at least five digits. A blank line separates the title from the following bullets.

| Bullet | Content |
|---|---|
| Tool | Name, specification version, code tag (`untagged` for null), first 12 commit characters and `dirty` or `clean`. |
| Policy folder | One bullet per `tool.policy_folders` record, giving the name, ALG IDs and first 16 digits of `sha256`. |
| Policy | `run.policy_name`. |
| Registry hash and hash of the result settings | First 16 characters each of `registry.hash` and `config.hash_result_keys`. |
| Result hash and status | `results.result_hash16` (`-` for null `results`) and `run.status`. |
| Standard options only | `yes` unless `flags.exploratory` is true, then `no` followed by the [reasons](#1274-exploratory-classification) in parentheses. For purpose `VALIDATION` or `TEST`, a validation variant adds no reason, so the line reads `yes` unless another reason applies. |
| Flags | `oracle` and `plugin_lenient` as `1` for true and `0` for false. |
| Policy may change | Allowed actions in the order of `config.resolved.radar_control.policy_may_change`. The default displays `K, SHED, REJECT`. An absent or empty list displays `-`. |
| Source target envelope | `-` for null `scenario.truth_envelope`, `inside` for an empty `outside` list, otherwise `outside` followed by the listed axes, each followed by ` (PRM-402)`. |
| Document-level premises | Only if `registry.deviations_doc` is not empty, its IDs. |
| Class metadata read by | Short names of plug-ins with `reads_class_meta` true, in plug-in table order. |
| Warning | Only on a registry difference, `- Warning: W-REGISTRY (registry of this executable differs from the manifest)`. |

**Model table.** Rows sort by area, then by full ID in ascending byte order. The area is the first hyphen-separated component for `INF` and `ALG` IDs and the second for all others. The order is `INF`, `GEO`, `TGT`, `RAD`, `TRK`, `RRM`, `PLN`, `EVL`, `SCN`, `VV`, `ALG`.

The first four cells give `id`, `title`, `role` and `variant`. **Key parameters** takes the union of `card_params` and `params_changed`, sorted by full key in ascending byte order. Each key contributes `key=value` with a trailing `*` if changed. Entries are separated by a semicolon and a space.

Values use `true` and `false`, decimal integers, [EQ-12-001](#eq-12-001) for reals and unquoted strings. Arrays use `[value, value]`.

The remaining cells give `equations`, `citations` separated by a semicolon and a space, `basis`, `deviations`, the combined list of `validation.tv` then `validation.tst`, and `approx`. **Deviations** therefore lists every deviation in the item's registry entry, even one of a variant that the run does not use. A dash says that the entry lists none.

**Note on the model table.** One line explains the `*` and the **Deviations** column to a reader of the card. Markdown puts it above the model table, with a blank line before and after. LaTeX puts it directly below that table and writes the asterisk as `\texttt{*}`.

**Plug-in table.** Rows sort by increasing `index`. The cells give `index`, `alg_id`, `variant`, `layers`, `l2_mode`, `requires_may_change`, declared worst-case execution times (WCETs), `reads_class_meta` and `uses_rng`. The last two use `yes` and `no`.

Each decision kind contributes `name=wcet_us (source)` in declaration order, separated by a semicolon and a space.

**Escaping table cells.** Markdown puts a backslash before each backslash and vertical bar. LaTeX puts one before `&`, `%`, `$`, `#`, `_`, `{` and `}` and writes `\textbackslash{}`, `\textasciitilde{}` and `\textasciicircum{}` for backslash, tilde and caret.

**Record of INF-MODELCARD-v1** ([registry](../../registry/log.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default) [A] uses one saved description for both formats so their tables agree (ADR-0124). |
| Domain and errors | Unreadable, malformed, schema-invalid or `REJECTED` input gives `E-CFG MODELCARD_INPUT` (exit code 2). A lock held by another writer gives [`E-IO OUTPUT_CREATE`](10_scenarios.md#1052-rule-list) (exit code 1). A lock file that cannot be created or the first write failure gives `E-IO MODELCARD_WRITE` (exit code 1). |
| Code | [model_card.cpp](../../src/log/model_card.cpp), [cli.cpp](../../src/app/cli.cpp). |
| Tests | [TV-LOG-008](#tv-log-008), [TST-LOG-023](#tst-log-023). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-023"></a>REQ-LOG-023 | The same manifest bytes and registry comparison outcome shall produce identical bytes for each format. | Both sample files match byte for byte and all four [TV-LOG-008](#tv-log-008) SHA-256 values match. | [test_model_card.cpp](../../tests/unit/manifest/test_model_card.cpp) `[manifest][TV-LOG-008]` |

### 12.9.2 Campaign model cards

Each run in a campaign follows the [run card rules](#1291-generation-rules). The campaign itself has no card. With no readable `manifest.json` and a regular `campaign_manifest.json`, `--model-card` gives `E-CFG CLI_NOT_BUILT` (exit code 2).

### 12.9.3 TV-LOG-008

[TV-LOG-008](../../tests/vectors/TV-LOG-008.toml) gives the expected hashes for the two renderings of the [sample manifest](#1277-tv-log-006-sample-manifest) and for two Markdown variations, a registry difference and an excursion outside the envelope on two axes. The sample shows why the two flags alone cannot establish that a run used only standard options.

```text
- Standard options only: no (VALIDATION_VARIANT)
- Flags: oracle=0, plugin_lenient=0
- Policy may change: -
```

## 12.10 Campaign outputs

Which policy lost a smaller fraction of targets at a given load, and how certain is the difference? In [`batch_pairs.csv`](#batch_pairscsv-18-columns), metric 3 (`FAIL_F1_FRAC`) measures [loss](11_evaluation_metrics.md#1151-failure-causes) and metric 1 (`FAIL_FRAC`) covers all failures. A negative `diff` favors the candidate over the baseline for either metric. Check `comparable`, `n_common`, `n_abort` and the [interval or test](11_evaluation_metrics.md#11107-paired-comparisons).

The two [cell numbers](10_scenarios.md#inf-campaign-v1) in a comparison lead to the arms and loads in [`campaign_manifest.json`](#12102-campaign_manifestjson) and to each policy's estimates in [`batch_cells.csv`](#batch_cellscsv-22-columns).

### 12.10.1 Directory layout

The campaign folder is `<out>/<campaign.id>/`. It contains a `README.txt` explaining the files and columns, the manifest, [five CSV tables](#12103-batch_runscsv-batch_cellscsv-batch_pairscsv-batch_capacitycsv-batch_timeseriescsv) and one [folder per run](#1211-paths).

The folder names identify both sides of a comparison. For example, the [paper campaign without search](../../campaigns/exp_alg_ladder_paper.toml) lists five target counts per arm, starting at 100 and increasing by 100. The first two arms are `Static-EDF` and `Static-WMDD`. At 300 targets the zero-based axis index is 2, so the [cell numbers](10_scenarios.md#eq-10-020) are 2 and 7 (5 + 2) [D].

For run index 0 the corresponding folders below the campaign folder are `c00002/r00000/` and `c00007/r00000/`. The pair has `cell_a` = 7 and `cell_b` = 2.

### 12.10.2 campaign_manifest.json

The [schema](../../schemas/campaign_manifest.schema.json) defines the required members and their types. The tables give the [writer's](../../src/log/manifest_campaign.cpp) field order within each object. The [JSON format](#1223-json) is the same as for the run manifest. [TV-LOG-010](../../tests/vectors/TV-LOG-010.toml) tests the digest and schema against a [sample manifest](../../tests/vectors/data/tv-log-010_campaign_manifest.json).

**Root.** To identify the experiment, compare `campaign.def_hash`, the base file hashes and the cell configurations. The campaign hash checks the run results, and the file hashes check the table bytes.

| Field | Meaning |
|---|---|
| `$schema` | `urn:x-pharos:campaign-manifest:1.0` |
| `tool` | Program and source revision used for aggregation |
| `build` | Build of that program |
| `campaign` | Input identity, sampling plan and design |
| `cells` | All cells in increasing cell number, including excluded cells |
| `stage2` | First-stage decisions and extension plan for a two-stage `DECISION` campaign, even when no runs are added. Otherwise `null`. |
| `counts` | Run totals by status, including zeros |
| `excluded` | Every non-`OK` run, ordered by cell then run index |
| `exploratory` | True if `exploratory_reasons` is nonempty |
| `exploratory_reasons` | Ordered run and campaign reasons [below](#campaign-reasons) |
| `warnings` | Campaign warnings in emission order |
| `campaign_hash` | $`H_{camp}`$, the [hash of run records](#eq-12-012) |
| `batch_files` | The five tables in byte order of path, including tables with just a header |
| `env` | Execution environment, timing and folder recovery |
| `manifest_digest` | [EQ-12-004](#eq-12-004) applied to this manifest, omitting `env` and `manifest_digest` |

**Program and build.** `tool` and `build` have the fields and meanings of the [run manifest](#1271-fields). They describe the executable that wrote the tables, even when the campaign reuses runs.

| Field | Meaning |
|---|---|
| `tool.name`, `tool.spec_version`, `tool.code` | Program, specification version and source identity |
| `tool.code.tag`, `tool.code.commit`, `tool.code.dirty` | Release tag or `null`, commit and whether the build reports local changes |
| `tool.policy_folders` | When present, the [same folder records as in a run](#1271-fields) |
| `build.config`, `build.msc_full_ver`, `build.windows_sdk`, `build.crt_link`, `build.compile_options`, `build.cmake_version`, `build.generator`, `build.exe_sha256` | Build settings and SHA-256 of the executable. The compiler version is a decimal string. |

**Campaign definition.** Cell 0 supplies the run counts and recording settings even if excluded. The [campaign rules](10_scenarios.md#inf-campaign-v1) define how the file expands into cells and runs.

| Field | Meaning |
|---|---|
| `campaign.id` | Campaign ID and folder name |
| `campaign.file_sha256` | SHA-256 of the campaign file bytes |
| `campaign.def_hash` | [Definition hash](10_scenarios.md#1086-execution-and-resumption) $`H_{cdef}`$ of the campaign file's canonical content |
| `campaign.base_files` | Base scenario and its presets in byte order of path |
| `campaign.master_seed` | Master seed $`M`$ as a decimal string |
| `campaign.cell_kind` | `LOOK` uses a fixed sample. `DECISION` also assesses failure against a limit and can extend the sample. |
| `campaign.run_index_base` | First run index $`r_0`$ in each cell |
| `campaign.runs_per_cell` | Stage-one run count per included cell |
| `campaign.runs_total` | Planned total for a cell selected for extension, equal to `campaign.runs_per_cell` when sampling has one stage |
| `campaign.log_level` | Base `logging.level`, from `L0` through `L3` ([file sets](#1212-files-in-a-run-folder)) |
| `campaign.detail_runs_per_cell` | Configured number $`n_{dr}`$ of initial stage-one runs per cell selected for [detailed recording](#121a2-effective-level) |
| `campaign.axes` | Axes in declaration order |
| `campaign.arms` | Arms in declaration order, empty if none |
| `campaign.t1_double` | `ON` identifies the [six-preset layout](10_scenarios.md#1085-campaign-labels-passed-to-the-evaluator) for [double weighting of T1](11_evaluation_metrics.md#mdl-evl-cost-v1) in a combined report. `OFF` otherwise. The tables retain separate cells. |

**Base files**

| Field | Meaning |
|---|---|
| `campaign.base_files[].path` | Relative [source path](10_scenarios.md#1053-message-format) with `/` separators |
| `campaign.base_files[].sha256` | SHA-256 of the file bytes |

**Axes.** Axis values, arm overrides and cell values use the [conversion of EQ-10-002](10_scenarios.md#eq-10-002), so integers appear as decimal strings.

| Field | Meaning |
|---|---|
| `campaign.axes[].keys` | Paths varied together, in file order. A single `key` gives a one-element array. |
| `campaign.axes[].values` | Choices in file order. For `key` each choice is a value. For `keys` it is an array in key order. |

**Arms**

| Field | Meaning |
|---|---|
| `campaign.arms[].name` | Arm name |
| `campaign.arms[].set` | This arm's overrides in file order |

**Arm overrides**

| Field | Meaning |
|---|---|
| `campaign.arms[].set[].key` | Path to override |
| `campaign.arms[].set[].value` | Value supplied by the arm |

**Cells.** The two stage counts include reused runs, rejections and stops. An excluded cell has zero runs and no batch rows.

| Field | Meaning |
|---|---|
| `cells[].cell` | Zero-based cell number $`c`$ |
| `cells[].arm` | Arm name or `null` without arms |
| `cells[].values` | Map from each axis key to its selected input value. |
| `cells[].config_hash` | [Cell hash](10_scenarios.md#eq-10-003) $`H_{cfg}`$, equal to `config.hash_cell` in the run manifests of this cell. |
| `cells[].excluded` | True if the cell matches an exclusion |
| `cells[].n_stage1` | Runs assigned to stage one in this pass's plan |
| `cells[].n_stage2` | Runs assigned to stage two in the same plan |
| `cells[].decision` | Metric 1 [decision](#campaign-decisions) under `evaluation.cap.criterion` over all stages included so far. The value is `null` for `LOOK` and excluded cells. |
| `cells[].n_rejected` | Number of `REJECTED` runs in this cell |

**Stage two.** The [extension plan](10_scenarios.md#eq-10-022) keeps the stage-one results even after a second pass updates `cells`.

| Field | Meaning |
|---|---|
| `stage2.rule` | `EXTEND-UNDECIDED` selects cells whose first decision is `UNDECIDED` |
| `stage2.cells` | One entry per included cell in cell order |

**First-stage result for each included cell**

| Field | Meaning |
|---|---|
| `stage2.cells[].cell` | Cell number |
| `stage2.cells[].criterion` | Value of `evaluation.cap.criterion`. `POOLED` uses `ALL`. `PER-CLASS-MAX` uses the combined class decision `PER_CLASS_MAX`. |
| `stage2.cells[].decision1` | Stage-one [decision](#campaign-decisions) for metric 1 under this criterion |
| `stage2.cells[].lower` | Lower decision bound for `POOLED`, otherwise `null` |
| `stage2.cells[].upper` | Upper decision bound for `POOLED`, otherwise `null` |
| `stage2.cells[].n_stopped` | Stage-one stops in this cell |
| `stage2.cells[].add_runs` | Planned additional runs, `campaign.runs_total` minus `campaign.runs_per_cell` for a selected cell and zero otherwise |

**Run outcomes.** Each planned run contributes to one count. An [environment stop](#1213-completion-and-done) blocks publication, so `counts.ABORT_IO` and `counts.ABORT_USER` are zero in a completed pass.

| Field | Meaning |
|---|---|
| `counts.OK`, `counts.REJECTED`, `counts.ABORT_PLUGIN`, `counts.ABORT_NUMERIC`, `counts.ABORT_RESOURCE`, `counts.ABORT_IO`, `counts.ABORT_USER` | Number of runs with each [status](#1213-completion-and-done) |

Descriptive estimates omit the runs in `excluded`, and rows with `form` = `MEAN` or `COUNT` also omit runs [without a value](#batch_cellscsv-22-columns). The [aggregation rules](#12104-aggregation-rules) explain where stopped runs still contribute.

| Field | Meaning |
|---|---|
| `excluded[].cell` | Cell number |
| `excluded[].run` | Run index |
| `excluded[].status` | [Status](#1213-completion-and-done) other than `OK`, using the tokens in `counts` |

<a id="campaign-reasons"></a>
**Exploratory reasons.** Each distinct run reason appears once, in the order of [Algorithm 12.3](#alg-12-3). The applicable campaign reasons follow in this order.

1. `MIXED_BUILD` if the run manifests differ in canonical JSON for `tool.code.commit`, `tool.spec_version`, the entire `build` object or `registry.hash`.
2. `PLUGIN_ABORT` if any run has status `ABORT_PLUGIN`.

**Warnings.** Duplicate configurations come first, in cell order. Each included cell then contributes its stop warnings, at most one empty-cell warning and its bootstrap warnings in row order. The bootstrap warnings of paired comparisons come last, in the row order of [`batch_pairs.csv`](#batch_pairscsv-18-columns).

| Field | Meaning |
|---|---|
| `warnings[].code` | Warning category from the table below |
| `warnings[].cell` | Cell number to which the warning applies, `null` for a paired comparison |
| `warnings[].message` | `<code> campaign:c<cell> <name> = <value>: <text>` with unpadded decimal numbers, or `<code> campaign <name> = <value>: <text>` without a cell |

| Code and condition | `<name> = <value>` | `<text>` |
|---|---|---|
| `W-CAMPDUP` · Earlier included cell with the same $`H_{cfg}`$ | `config_hash = <first 16 hex digits>` | `same configuration hash as cell <first such cell>` |
| `W-ABORTED` · One or more stops | `n_abort = <stop count>` | `stopped runs are left out of the cell estimates; decision limits count them with assumed outcomes; in pairs of stage-one runs the failure fraction counts all their targets as failed and the other metrics get no estimate` |
| `W-EMPTYCELL` · No evaluated target in successful runs | `n_targets = 0` | `no evaluated target in the cell` |
| `W-BOOTUNDEF` · Unavailable [bootstrap component](11_evaluation_metrics.md#eq-11-043) for a cell row | `e = <metric number>` | `undefined bootstrap replicates <omitted> of <total> in the <row_kind> row of group <group>` |
| `W-BOOTUNDEF` · Every run of a decision cell was rejected | `e = <metric number>` | `no runs for the bootstrap in the <row_kind> row of group <group>` |
| `W-BOOTUNDEF` · Unavailable bootstrap interval of a [paired comparison](11_evaluation_metrics.md#11107-paired-comparisons) | `e = <metric number>` | `undefined bootstrap replicates <omitted> of <total> for the pair cell_a = <cell>, cell_b = <cell>; its paired interval is dropped` |

For `W-BOOTUNDEF`, `<total>` is 9,999, the fixed [number of bootstrap replicates](11_evaluation_metrics.md#evl-constants). `<omitted>` counts undefined estimates among them, using the upper-limit sample for a decision. The other placeholders name the affected row by its columns in [`batch_cells.csv`](#batch_cellscsv-22-columns) or `batch_pairs.csv`.

**Table inventory.** The hashes cover the CSV files only.

| Field | Meaning |
|---|---|
| `batch_files[].path` | File name relative to the campaign folder |
| `batch_files[].rows` | Data row count without the header |
| `batch_files[].sha256` | SHA-256 of the complete file, including the header |

**Execution.** Otherwise equal campaigns can have different worker limits and wall times, so the manifest bytes can differ while `manifest_digest` agrees.

| Field | Meaning |
|---|---|
| `env.threads` | Selected worker limit, even when fewer workers start |
| `env.cpu_model` | Processor model |
| `env.os` | Operating system |
| `env.wall_start_utc` | Campaign start in UTC |
| `env.wall_end_utc` | UTC time when PHAROS prepares this pass's manifest inputs, before writing the tables |
| `env.wall_s` | Elapsed seconds from campaign start to that preparation |
| `env.finalize_failures` | Runs for which this pass retried folder publication, in [plan order](#alg-12-5) |

**Folder publication retries**

| Field | Meaning |
|---|---|
| `env.finalize_failures[].cell` | Cell number |
| `env.finalize_failures[].run` | Run index |

### 12.10.3 batch_runs.csv, batch_cells.csv, batch_pairs.csv, batch_capacity.csv, batch_timeseries.csv

Every successful aggregation writes all five tables at every `logging.level`, each with a header even when there are no data rows. The batch files have no separate schemas. The [writer](../../src/app/aggregate.cpp) defines the columns, and `README.txt` in the campaign folder gives their [descriptions](../../src/log/output_guide_data.inc).

The [CSV rules](#1221-csv) apply throughout. The writer leaves a cell empty for an absent or nonfinite real. For a metric-specific unit, look up `e` in the [metric table](11_evaluation_metrics.md#1101-model-items). [CH11 11.10.12](11_evaluation_metrics.md#111012-reporting-format) explains how the results fit together.

#### batch_runs.csv (15 columns)

Each row reports one metric or count in one run. Its key is `(cell, run, metric, group)`. Rows include every planned run and follow increasing cell number, then increasing run index, then [summary order](#1264-summarycsv).

**Run identity.** Only a rejection leaves the hash prefix empty. The plan supplies the first three columns, `DONE` supplies status and hash, and the run manifest supplies the exploratory flag.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `cell` | — | Cell number $`c`$ |
| 2 | `run` | — | Run index $`r`$ |
| 3 | `stage` | — | 1 for initial sampling, 2 for an extension |
| 4 | `status` | — | [Run status](#1213-completion-and-done). `OK` completed, `REJECTED` refused, `ABORT_PLUGIN` plug-in stop, `ABORT_NUMERIC` numerical stop or `ABORT_RESOURCE` deterministic resource stop. |
| 5 | `exploratory` | — | Run's `flags.exploratory` |
| 6 | `result_hash16` | — | First 16 hexadecimal digits of the result hash |

**Summary fields.** PHAROS writes the parsed fields again in [summary format](#1264-summarycsv). For a rejected run it supplies the same fixed rows as for a stopped run, with `a`, `b`, `y` and `value` empty and `n` zero.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 7 | `e` | — | Metric number, empty for counts |
| 8 | `metric` | — | Metric or count name |
| 9 | `group` | — | `ALL` for metrics, the [summary group](11_evaluation_metrics.md#count-rows) for a count |
| 10 | `form` | — | `RATIO` ratio of totals, `RMS` root mean square, `MEAN` one observation per run, `QUANT` quantile or `COUNT` count |
| 11–12 | `a`, `b` | Metric-specific | Numerator $`a_r`$ and denominator $`b_r`$ for `RATIO` and `RMS`, empty for other forms |
| 13 | `y` | Metric-specific | Run value $`y_r`$ for a defined `MEAN`, empty otherwise |
| 14 | `value` | Metric-specific | [Run estimate](#eq-12-015) $`v_r`$ or count, empty if undefined |
| 15 | `n` | — | [Sample count](#1264-summarycsv) or the count itself for `COUNT` |

#### batch_cells.csv (22 columns)

Each row gives a descriptive estimate (`DESC`) or a decision (`DECISION`) for one metric or count and group in a cell. The key is `(cell, row_kind, metric, group)`. Included cells follow in increasing order, each with these rows.

1. `DESC` in [summary order](#1264-summarycsv), then whole-cell survival and delay rows by increasing `e`.
2. `DESC` for each track class represented among evaluated targets in `OK` runs, in ASCII class-name order. Within a class, sort the [target-level metrics](11_evaluation_metrics.md#evl-target-terms), including survival and delay, by increasing `e`.
3. In `DECISION` cells only, `DECISION` rows for 1 (all failures), then 3 (position-error loss). For each, write `ALL`, the classes in the same order and `PER_CLASS_MAX`, regardless of the criterion selected for extension.

**Identity.** The arm is empty in a campaign without arms, and `e` is empty for counts.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `cell` | — | Cell number |
| 2 | `arm` | — | Arm name |
| 3 | `row_kind` | — | `DESC` reports the result for successful runs. `DECISION` tests a failure fraction against `evaluation.cap.f_max`. |
| 4 | `e` | — | Metric number |
| 5 | `metric` | — | Summary name, or `ACQ_DELAY_KM_MEDIAN_US` (74), `DEL_DELAY_KM_MEDIAN_US` (75), `KM_S_<j>` or `AJ_CIF_<cause>_<j>`. The suffix `<j>` indexes [report times](11_evaluation_metrics.md#eq-11-017) from zero. |
| 6 | `group` | — | Original summary group, `ALL` for whole-cell results, `CLASS:<class>` for one `class_id` or `PER_CLASS_MAX` for the combined class decision |
| 7 | `form` | — | The [run forms](#batch_runscsv-15-columns) plus `KM` for Kaplan–Meier survival or delay medians and `AJ` for Aalen–Johansen cumulative incidence. Decisions use `RATIO`. |

**Estimate and confidence interval.** An undefined estimate is empty. Without bounds, both limits and the confidence level are empty. A decision for `ALL` or one class retains its limits and level even when invalid. A `PER_CLASS_MAX` decision has no limits or level.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 8 | `estimate` | Metric-specific | [Estimate](11_evaluation_metrics.md#evl-methods) from `OK` runs. For `PER_CLASS_MAX`, the largest class estimate if at least one class exists and all estimates are defined. |
| 9–10 | `ci_lo`, `ci_hi` | Metric-specific | Lower and upper bounds. For decisions these are the [separate one-sided limits](11_evaluation_metrics.md#eq-11-045). |
| 11 | `ci_method` | — | [Method](11_evaluation_metrics.md#evl-methods). `CP` Clopper–Pearson, `BOOT_PCT` percentile bootstrap, `DEC_MAX` combined limits of a decision or of a [target fraction with few runs or events](11_evaluation_metrics.md#eq-11-058), or `NONE` without limits, including `PER_CLASS_MAX`. |
| 12 | `ci_level` | — | Two-sided confidence level for `DESC` or one-sided level for each decision limit |

**Sample sizes.** These counts are always present. Decision rows count the stops for which PHAROS substitutes [target outcomes](11_evaluation_metrics.md#eq-11-045), although the point estimate uses only successful runs. `PER_CLASS_MAX` repeats the sizes of the same metric's `ALL` decision.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 13 | `n_runs` | runs | `DESC` uses all `OK` runs except that `MEAN` and `COUNT` require a defined run value. `DECISION` counts all non-rejected runs. |
| 14 | `n_targets` | targets | Evaluated targets in the runs used, even for job metrics. Class rows count only targets in the class. Decisions add the corresponding target counts of stopped runs. |
| 15 | `n_samples` | samples | Sum of run `n` for summary rows. Class rows count added terms including zero denominators for `RATIO`, sum denominators for `RMS` and count defined runs for metric 8. Survival and delay-median rows count pooled observations. For decisions use `n_targets`. |

<a id="campaign-decisions"></a>
**Cell status and decision.** Only `decision` can be empty. The status counts, stage and flags repeat across all rows of the cell.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 16 | `n_ok` | runs | Successful runs across all stages included |
| 17 | `n_abort` | runs | Deterministic stops |
| 18 | `n_rejected` | runs | Rejections |
| 19 | `stage_max` | — | Highest stage represented, 1 or 2 |
| 20 | `decision` | — | Empty for `DESC`. Any rejection in either stage gives `INVALID`. Otherwise [`PASS`, `FAIL` or `UNDECIDED`](11_evaluation_metrics.md#eq-11-045) means the limit is met, exceeded or unresolved. |
| 21 | `exploratory` | — | True if any run in the cell is exploratory |
| 22 | `search_share_low` | — | True when estimated search occupancy (38 and 39 together) falls below 99% of the [nominal share](11_evaluation_metrics.md#evl-comparable). |

#### batch_pairs.csv (18 columns)

One row compares a candidate and baseline for one requested metric. The key within a `[[pair]]` declaration is `(cell_a, cell_b, e)`. Rows follow declaration order, then increasing candidate cell number, then the order of `pair.metrics`. Without a matching pair the file has just the header.

[CH11 11.10.7](11_evaluation_metrics.md#paired-metrics) defines which cells are compared. With `pair.arms` omitted or empty, every arm except `pair.base` is a candidate.

**Identity.** All six fields are present. The candidate comes first.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `hypothesis` | — | Comparison label `pair.hypothesis` |
| 2 | `cell_a` | — | Candidate cell |
| 3 | `cell_b` | — | Baseline cell |
| 4–5 | `e`, `metric` | — | Requested metric number and its summary name |
| 6 | `form` | — | [Aggregation form](11_evaluation_metrics.md#111010-metric-ordinals-and-aggregation-forms), `RATIO`, `RMS`, `MEAN` or `QUANT` |

**Matched sample and difference.** The [pairing rules](11_evaluation_metrics.md#paired-runs) select stage-one runs. With a stopped pair, every metric except 1 retains its counts but leaves `diff`, the interval, `p` and `r_ab` empty, with `ci_method` = `NONE`.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 7 | `n_common` | run pairs | Pairs with both runs `OK`, before filtering observations |
| 8 | `n_surv` | target pairs | [Retained target pairs](11_evaluation_metrics.md#eq-11-023) over common runs for metrics 10–26, 64–67 and 82, including zero and values for suppressed comparisons. Empty for other metrics. |
| 9 | `diff` | Metric-specific | [Paired difference](11_evaluation_metrics.md#11107-paired-comparisons), candidate minus baseline, empty when undefined or suppressed |

**Uncertainty.** Fewer than two usable pairs leave only the point difference if defined. An unavailable interval leaves both bounds and the level empty.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 10–11 | `ci_lo`, `ci_hi` | Metric-specific | Lower and upper confidence limits for `diff` |
| 12 | `ci_method` | — | [Paired method](11_evaluation_metrics.md#evl-methods). `T` paired Student t, `BOOT_PCT` paired percentile bootstrap, `MCNEMAR` exact test without interval, `NONE` no interval or test. |
| 13 | `ci_level` | — | Two-sided confidence level |
| 14 | `p` | — | Two-sided probability for `T` with positive standard deviation of differences, or for `MCNEMAR`. Empty otherwise. |

**Conditions on the comparison.** Only the correlation can be empty. The two flags use the whole cells, including any second stage.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 15 | `exploratory` | — | True if either cell is exploratory |
| 16 | `r_ab` | — | Pearson correlation of paired run values, `y` for `MEAN` and `a/b` for `RATIO` and `RMS` with both denominators positive. Empty for `QUANT`, suppression, fewer than three usable pairs or zero variance on either side. |
| 17 | `n_abort` | run pairs | Pairs with one or two stops after dropping rejections |
| 18 | `comparable` | — | Whether the metric passes the [search and metric checks](#campaign-comparable), independently of whether `diff` is defined |

<a id="campaign-comparable"></a>
**How PHAROS sets `comparable`.** The flag follows the [search and metric requirements](11_evaluation_metrics.md#evl-comparable). For each row with `comparable` = 0, the campaign's `README.txt` identifies the pair, metric and failed condition. For metrics requiring a common L1 rule, each cell needs at least one `OK` run. In every such [run manifest](#1272-model-items-and-plugins), exactly one `plugins[]` entry must list `L1` in `layers`. A missing, ambiguous or unusable owner makes these metrics incomparable.

The owner's parameters are at `config.resolved.alg.<s>` (default `{}`), where `<s>` is the [plug-in prefix](00_document_guide.md#07-parameter-tables) formed from `alg_id`. For example, `ALG-EDF-v1` uses `config.resolved.alg.edf`. The L1 check also compares `config.resolved.track_class.<class>.dwells` by class name. Other class settings, the display name `short_name` and callback `order` do not enter the L1 check.

<a id="batch_capacitycsv-15-columns"></a>
#### batch_capacity.csv (16 columns)

One row gives a tested load on a capacity curve. The last column repeats the search flag of this cell. Files from v1.0.0 and v1.0.1 have only the first 15 columns. For them, join `cell` to `batch_cells.csv` to recover the flag. The key is `(cap, cell)`. The file has data rows only for a `DECISION` campaign with `evaluation.cap.axis`.

A curve holds the arm and all other axis indices fixed. PHAROS visits these combinations by smallest cell number. For each it takes metric 1 then 3, each first for `POOLED` then for `PER-CLASS-MAX`. Curve numbers start at zero and include curves with no present point. Within a curve, loads increase, with ties in axis order.

**Curve and point.** Only the arm can be empty. An integer or an integral real on the axis becomes an integer load. For a target-count axis the unit is targets. [CH10 10.8.1](10_scenarios.md#1081-schema) defines the input axis.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `cap` | — | Curve number |
| 2 | `arm` | — | Arm name, empty without arms |
| 3 | `e` | — | 1 for all failures or 3 for position-error loss |
| 4 | `criterion` | — | `POOLED` uses the `ALL` estimate from `DESC` and verdict from `DECISION`. `PER-CLASS-MAX` takes both from the `PER_CLASS_MAX` decision. |
| 5 | `n` | Axis unit | Integer load at this axis position |
| 6 | `cell` | — | Cell at this point. Use `cells[].values` for the remaining settings on the axes. |

**Cell result.** Only an undefined estimate is empty.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 7 | `estimate` | — | Failure fraction for this metric and criterion |
| 8 | `decision` | — | [Cell decision](#campaign-decisions), `PASS`, `FAIL`, `UNDECIDED` or `INVALID` |
| 9 | `stage` | — | Last stage reached, 1 or 2 |

**Curve result and search service.** Columns 10–15 repeat on every row of a curve. Column 16 applies only to the load on that row. [Both capacities](11_evaluation_metrics.md#eq-11-027) use the full grid, where an excluded cell counts as a gap even though it has no row. A curve with no present point has no rows.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 10 | `n_star_pt` | Axis unit | Last load reached using point estimates, zero if none |
| 11 | `n_star_cons` | Axis unit | Last load reached using `PASS` decisions, zero if none |
| 12–13 | `below_grid_pt`, `below_grid_cons` | — | True when the respective scan accepts no load, so the result is zero |
| 14–15 | `above_grid_pt`, `above_grid_cons` | — | True when the respective scan accepts every load, so the result is a lower bound |
| 16 | `search_share_low` | — | Same flag as in `batch_cells.csv` for this load. A shortfall leaves the decision and both capacities unchanged. |

Compare capacities only when neither arm has a flagged load along the part of the grid used to establish them. Under overload, `RESERVED` search protects the declared share.

#### batch_timeseries.csv (6 columns)

One row gives the root mean square errors at one sampled time since coverage entry in one cell. The key and sort order are `(cell, t_rel_us)`, both increasing. Data require [`grid_err.csv`](#1267-grid_errcsv), available from effective `logging.level` = `L2`.

The [time series rule](11_evaluation_metrics.md#time-series) admits only cells with exactly one evaluated target in every `OK` run.

**Samples.** Only represented times have rows, with all three fields filled.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 1 | `cell` | — | Cell number |
| 2 | `t_rel_us` | µs | Exact relative time from `grid_err.csv` |
| 3 | `n_runs` | runs | Runs contributing a sample at this time |

**Errors.** All three fields are present. For each time, the sums start at zero and follow increasing run order in binary64.

| # | Column | Unit | Meaning |
|---|---|---|---|
| 4 | `rmse_pos_m` | m | Position error from `e2_pos_m2` |
| 5 | `rmse_vel_mps` | m/s | Velocity error from `e2_vel_m2ps2` |
| 6 | `rmse_acc_mps2` | m/s² | Acceleration error from `e2_acc_m2ps4` |

### 12.10.4 Aggregation rules

PHAROS holds the [lock](#1211-paths) of the campaign folder, `<out>/<campaign.id>.lock`, across both stages and their aggregation passes. It releases the lock after writing the last `campaign_manifest.json` or when the campaign ends early.

Each aggregation pass checks the run folders, computes the [rows](#12103-batch_runscsv-batch_cellscsv-batch_pairscsv-batch_capacitycsv-batch_timeseriescsv) and publishes the campaign files. It includes reused runs and, after an [extension](10_scenarios.md#eq-10-022), covers **both** stages. [CH10 10.8.6](10_scenarios.md#1086-execution-and-resumption) gives the conditions for starting a pass and the exit codes.

<a id="alg-12-5"></a>
**Algorithm 12.5 AGGREGATE**

**1. Check the plan before reading metric files.** Plan order is stage one followed by any stage-two additions, each in increasing cell and then run order.

PHAROS completes these checks for one run before moving to the next. The first error stops the pass and identifies the run.

| Order | Check | Failure |
|---|---|---|
| 1 | If the final folder is absent and its `.tmp` sibling contains `DONE`, record the attempt in `env.finalize_failures` and repeat the [folder publication procedure](#1213-completion-and-done) once. Read `DONE` from the final folder. | Missing or invalid `DONE` gives `E-IO AGGREGATE_DONE <run id>: no run folder with a valid DONE`. |
| 2 | Read `manifest.json`, check its byte hash against `manifest_sha256` in `DONE`, then parse the JSON. | Read, hash or parse failure gives `E-IO AGGREGATE_HASH <run id>: <detail>`. |
| 3 | Match `run.status` to `DONE`. For `REJECTED` require an empty result hash in `DONE` and `results` equal to `null`. Otherwise match `results.result_hash` to the full hash in `DONE`. | Disagreement gives `E-IO AGGREGATE_HASH`. |

**2. Report environment stops.** During the scan PHAROS collects [environment stops](#1213-completion-and-done). After a successful scan it prints one line per such stop to standard error in plan order. Any such stop ends the pass here, before PHAROS loads a CSV or replaces a campaign file.

Each line has the form `ENV_STOP c<cell> r<run> <status> <rule> t=<t_us>` with unpadded cell and run numbers. Replace `ENV_STOP` with `REPEATED` when the status, `run.stop.rule` and `run.stop.t_us` all match the stop saved for that cell and run on [resume](#1214-resume).

**3. Load one cell at a time.** The [reader](../../src/app/aggregate_read.cpp) visits included cells in increasing order and runs by increasing index. For each run it rechecks `DONE` and the manifest, then visits the four files below in order, each identified by its `path` in `log.files`. An unlisted optional file is skipped. Every listed file in this table must be readable and match `sha256_content`, even for a rejected or stopped run.

| File | Must be listed for | Data read after checking the hash |
|---|---|---|
| [`summary.csv`](#1264-summarycsv) | `OK` and stopped runs | Check the exact 12-column header before parsing any rows. Read the metric and count fields. |
| [`quant.csv`](#1266-quantcsv) | `OK` | Add `count` copies of `value` to the sample pool for `e`. |
| [`targets.csv`](#1262-targetscsv) | `OK` | Read the target outcomes and contributions to class, survival and paired accuracy estimates. |
| [`grid_err.csv`](#1267-grid_errcsv) | `OK` with effective `logging.level` of `L2` or `L3` in `log.level` | Read the target ID, relative time and three squared errors for the time series. |

Each file must have a header, as many fields per row as in the header and an LF after every line. The reader finds fields by header name.

After all four files, the reader checks the fixed [summary sequence](#1264-summarycsv) of (`e`, `metric`, `group`, `form`) for `OK` and stopped runs. For stops, every row must have empty `a`, `b`, `y` and `value` and zero `n`.

A stopped run also requires `scenario.resolved.toml` if the campaign uses `DECISION` or the run's arm serves as a baseline or candidate. This applies even if the opposite cell is excluded. The reader checks the bytes against `sha256` in the last `scenario.resolved.toml` entry of `config.files` before parsing the TOML. It counts the expanded `target` entries overall and by `track_class`.

Any failed file check in this step, including a failed recheck, stops aggregation with `E-IO AGGREGATE_HASH <run id>: <detail>`. The separate [resume checks](#1214-resume) determine which runs to retry.

**4. Compute the rows.** [CH11 11.10](11_evaluation_metrics.md#mdl-evl-stat-v1) defines the statistics. The cell's prepared configuration supplies `evaluation.acc.sample_set`, `evaluation.cost.sample_set`, `evaluation.rt.quantiles`, the survival report times and the nominal search share. [CH11 11.10.11](11_evaluation_metrics.md#111011-sample-size-rules) identifies the settings shared by the campaign.

| Output | Inputs and order |
|---|---|
| [Descriptive rows](#batch_cellscsv-22-columns) | From `OK` runs, `a` and `b` for `RATIO` and `RMS`, `y` for `MEAN`, pooled samples for `QUANT` and `value` for the mean of counts. Metric 1's `b` gives the number of evaluated targets. |
| [Survival and delay](11_evaluation_metrics.md#11109-intervals-for-survival-estimates) | Eligible targets of `OK` runs. [CH11 11.5.3](11_evaluation_metrics.md#1153-survival-and-cause-specific-cumulative-incidence) gives the report times in µs and the row numbers. |
| [Class descriptions](11_evaluation_metrics.md#evl-target-terms) | Recompute each class from `targets.csv`. For non-survival metrics, take integer differences before converting to binary64. Sum the [target contributions](../../src/eval/stats/target_terms.cpp) from zero in increasing target ID order within each run, then combine the run totals as in [TV-LOG-011](#tv-log-011). Different grouping of additions can change the last bits relative to `ALL`. |
| [Decisions](11_evaluation_metrics.md#eq-11-045) | For `OK` runs, `a` and `b` for `ALL` and summed target contributions for each class. For stopped runs, the resolved target counts. |
| [Time series](#batch_timeseriescsv-6-columns) | Accumulate the eligible grid samples by exact relative time. |

After all cells PHAROS computes the [capacity curves](#batch_capacitycsv-15-columns) and then the [pairs](#batch_pairscsv-18-columns) under the [paired rules](11_evaluation_metrics.md#11107-paired-comparisons).

A statistical error stops the pass with `E-RES AGGREGATE <rule>`. [Campaign warnings and exploratory reasons](#campaign-reasons) enter the manifest without stopping publication.

<a id="eq-12-012"></a>
**EQ-12-012 Campaign hash** [D] ([TV-LOG-009](#tv-log-009))

```math
\begin{aligned}
\rho(c,r) &= \mathrm{u32le}(c)\Vert\mathrm{u32le}(r)
  \Vert\mathrm{u8}(\mathrm{stage})\Vert\mathrm{u16le}(\mathrm{status})\Vert H_{c,r},\\
H_{camp} &= \mathrm{SHA256}\bigl(\mathrm{frame}(\texttt{campaign/1})
  \Vert\mathrm{frame}(\rho_1)\Vert\cdots\Vert\mathrm{frame}(\rho_n)\bigr).
\end{aligned}
```

Here $`\rho_1,\ldots,\rho_n`$ are the records of all $`n`$ planned runs ordered by **cell, then run index** across stages. Each 43-byte record contains the two unsigned 32-bit indices, one stage byte, the unsigned 16-bit [status code](#1282-enumeration-codes) and $`H_{c,r}`$, the 32 raw result-hash bytes or 32 zero bytes for `REJECTED`. Multibyte integers are little-endian. Frame the ASCII header `campaign/1` and each record separately by [EQ-03-024](03_execution_semantics.md#eq-03-024).

**5. Publish the pass.** The [campaign writer](../../src/app/campaign.cpp) replaces files individually. The first failure ends publication.

1. Write `batch_capacity.csv`, `batch_cells.csv`, `batch_pairs.csv`, `batch_runs.csv` and `batch_timeseries.csv` in that order, recording the data row count and SHA-256 for each.
2. Load the embedded campaign schema. Failure gives `E-RES SCHEMA_EMBEDDED`. Generate the manifest and check that its values can be written before checking the schema. Failure gives `E-IO MANIFEST_SCHEMA campaign_manifest.json <path>` with the first failing path.
3. Write `README.txt`, then `campaign_manifest.json` last.

For each file, the writer creates or truncates `<name>.part`, writes the bytes and closes the file. Failure gives `E-IO FILE_WRITE <name>`. It then attempts to remove the old destination and renames the part file with write-through. Rename failure gives `E-IO FILE_RENAME <name>`.

An error before publication leaves the earlier campaign files in place. During publication there is no rollback. A failed second pass can therefore leave the stage-one set intact, a mix of files from both stages or a missing destination. Check the manifest's `batch_files` against the tables before using the set.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-024"></a>REQ-LOG-024 | With the same build, campaign inputs, plan and run data, PHAROS shall reproduce the five batch files, `campaign_hash` and `manifest_digest` across worker counts, completion orders and resume. | Identical bytes in all five tables and equal values of both hashes with 1 and 4 workers and after interruption with 3 and resume with 2. | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` and [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` |
| <a id="req-log-025"></a>REQ-LOG-025 | PHAROS shall omit non-`OK` runs from descriptive estimates, record their counts and identities in the manifest and withhold publication for a pass with an environment stop. | With one stop in three runs, `n_runs` is 2 in the tested descriptive row and 3 in the decision row. A rejection gives six `INVALID` decisions in its cell. The [sample manifest](#tv-log-010) with five `OK` runs and one `ABORT_NUMERIC` matches byte for byte. Environment stops are distinguished from deterministic stops. | [test_aggregate_tv.cpp](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]` and `[campaign][tv]`. [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[REQ-LOG-025]` checks that an environment stop and its repetition withhold all seven campaign files and that a successful retry publishes them. |

## 12.11 Replay and verification records

### 12.11.1 Run results and record rows

A caller can read the outcome of a run when it returns, or follow the run by receiving rows as they become complete. The [record pipeline](#1203-record-pipeline) supplies both.

**Run result.** [`run_one`](../../src/app/run.hpp) returns a `RunResult` with the following values.

| Value | Meaning |
|---|---|
| `status` | Final `RunStatus` using the [run status codes](#1282-enumeration-codes). A failure to publish gives `ABORT_IO`. |
| `reject` | `PATH` (2) if the run has no usable folder identity, `OUTPUT_EXISTS` (1) if the destination exists after recovery without a permitted overwrite, `CFG` (3) for a finalized rejection, `NONE` (0) otherwise. |
| `result_hash` | The 32 result bytes, all zero for `REJECTED` or an early return before finalization. |
| `run_id` | Relative run folder name, empty on an early return. |
| `errors` | Validation error lines for a finalized rejection. |
| `stop` | Recorded stop, if any. |
| `renamed` | True if the working folder received its final name. |
| `recovery_error` | Diagnostic naming the folders to preserve if overwrite recovery fails or the folders conflict. |
| `output_error` | Reason PHAROS could not lock the single run, empty otherwise. |

An early return before the [working folder](#1211-paths) and logger are ready bypasses the observer. After finalization the caller receives the folder name even if publication failed. If `renamed` is false, the destination can still hold the previous run. Check the working folder for the new files and [`DONE`](#1213-completion-and-done).

**Observation.** An optional [run observer](../../src/app/run_observer.hpp) receives the run constants before the first row. Its attached consumer receives complete rows before `logging.level` filters files and events, with warnings delivered through `warn`. At the end the observer receives the final status, result hash and any recorded stop. A rejection or early abort can end without a start notification.

A [`RowView`](../../src/core/records/row_view.hpp) names the CSV file and presents one `Cell` per column in schema order. Each cell is empty or holds a typed value. Calls are synchronous, so a consumer retaining a row must copy the cells and any borrowed text.

### 12.11.4 Replay

**File → Replay saved run...** reconstructs the time axis from saved records. It needs effective `logging.level` of `L2` or `L3`, `DONE`, `manifest.json`, both resolved TOML files and every file in `log.files`. The command-line option `--replay` returns `E-CFG CLI_NOT_BUILT`.

**Opening a folder.** Replay checks the folder in the order below and reports the first failure. A file counts as unreadable if its listed path starts with a slash, contains an empty, `.` or `..` component or leaves the run folder after links and junctions are resolved.

| Check | Rule and first failure |
|---|---|
| 1. Completion | Resolve the directory (`NOT_A_FOLDER`), read `DONE` (`NO_DONE`) and check its [three lines](#1213-completion-and-done) (`DONE_FORMAT`). Refuse `REJECTED`. A stopped run can pass. |
| 2. Manifest | Read `manifest.json` (`NO_MANIFEST`), compare its byte SHA-256 with `DONE` (`MANIFEST_HASH`), parse JSON (`MANIFEST_JSON`) and validate the [schema](#1276-json-schema) (`MANIFEST_SCHEMA`). Check status and then the full result hash against `DONE` (`DONE_MANIFEST`). |
| 2a. Level and files | Require `log.level` of `L2` or higher (`LEVEL`). Check that `log.files` lists `summary.csv`, `quant.csv`, `targets.csv`, `tracks.csv`, `events.csv`, `eval_events.csv`, `looks.csv` and `truth.csv`, in that check order. `FILE_SET` names the first missing entry. |
| 3. Contents | In manifest order, read every listed log file (`FILE_MISSING`) and compare its byte SHA-256 with `sha256_content` (`FILE_HASH`), including unrecognized files. |
| 4. Versions | For each recognized CSV, compare the major number in `schemas.csv` under its schema name, then the one in `log.files[].schema`, with the built-in major number (`SCHEMA_MAJOR`). |
| 5. Resolved inputs | Read `config.resolved.toml` then `scenario.resolved.toml`. For each, compare the byte SHA-256 with `sha256` in the matching `config.files` entry. An unreadable file, missing entry or mismatch gives `CONFIG_FILE`. Other configuration inputs are unnecessary. |

**Building the time axis.** Replay reads both resolved files and every recognized CSV. Even after the folder checks, an unexpected [header](#1221-csv), a row of the wrong width, a missing final LF or an unreadable number can prevent replay.
Replay also needs saved settings that pass the [validation](10_scenarios.md#1051-validation-stages-and-ordering) of the program in use. If a run of another version fails this validation, the message explains the first error, and the CSV files of the run stay readable.
The [version rules](#1225-schema-files-and-versions) allow the fixed-duration layout of v1.0.1. The [resolved-file rule](10_scenarios.md#1016-variant-selection-exploratory-flags-and-purpose) supplies `BLAIR` when the archived inputs omit the dwell selector.

Replay takes completed looks from [`looks.csv`](#1251-row-rules), target positions from [`truth.csv`](#1263-truthcsv) and decision holds and reserved search blocks from [`events.csv`](#1232-event-table). `STOP_START` gives the end of a hold in `i1` and `BLOCK_START` the end of a block in `i2`. At `logging.level` = `L3`, replay also shows individual dwells, detections and update positions. For a waiting job, replay shows the final dwell count even before a count revision, and the details of the job mark it as final where a later revision can have set it. At `L2`, the release time, the deadline and the dwell length of the job are the final ones too, with the same mark in the details. The track table shows the deadline and the resulting slack without a mark. Jobs still waiting when a run stopped have no row in `looks.csv`, and the last look before the stop can lack one. At `L3`, replay rebuilds both from their events and leaves the dwell count of a waiting job empty where no event gives it. At `L2`, no file records them, and replay says so. For a selected time interval that extends past the last recorded look, the timeline then gives no idle time, while the Resources page counts the time of a missing last look as idle and says so in a note. The axis ends at the recorded stop time if nonnegative, otherwise at $`T_{end}`$.

**Side-by-side comparison.** A comparison requires two `OK` runs with the same master seed and run index. The folder chooser also requires the same scenario ID. At any `logging.level`, each folder must pass checks 1 and 2, list `summary.csv` and `targets.csv`, then pass checks 3 and 4. Pairing individual targets requires matching truth stream digests. A shared time axis also requires both runs to open for replay.

An archived run can omit `models.MDL-RAD-MULTITGT-v1` from `config.resolved`. Compare treats the omission as equal to an explicit `SUPERPOSE-ALL` only if the archived `models[]` entry records that variant. A change to [`OWN-ECHO`](06_radar_sensor_model.md#mdl-rad-multitgt-v1) counts as a difference outside the policy.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-log-027"></a>REQ-LOG-027 | Replay shall require effective `logging.level` of at least `L2`, the minimum file set and all five folder checks. | The `L2` and `L3` test folders open. Missing `DONE`, a changed manifest or log, an incompatible major version, `L1`, a missing minimum entry or a missing resolved input gives the corresponding refusal. | [test_open_checks.cpp](../../tests/unit/gui_replay/test_open_checks.cpp) `[gui_replay][REQ-LOG-027]`, [test_view_rules.cpp](../../tests/unit/gui_replay/test_view_rules.cpp) `[gui_replay][13.2.15]` |

### 12.11.5 Tracker-input records for verification

The [tracking filter check](../validation.md#tracking-filter) uses [an extraction script](../../tools/exp/tracker_replay_extract.ps1) to read measurements from runs saved with `logging.level` = `L3`.

## 12.12 Test vectors and test summary

### 12.12.1 Test vectors

Each TOML file gives the inputs and expected outputs. The [test runner](../../tests/unit/tv/test_tv_vectors.cpp) registers the ID as the test name. The last column links to the vector and the code that computes the actual outputs for each case.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| TV-LOG-001 | <a id="tv-log-001"></a>Binary64 bit patterns formatted for CSV and JSON, TOML, and canonical JSON (JCS). | Exact text | [TOML](../../tests/vectors/TV-LOG-001.toml) and [bind_log.cpp](../../tests/harness/bindings/bind_log.cpp) `[TV][LOG][engine][TST-LOG-007]` |
| TV-LOG-002 | <a id="tv-log-002"></a>JCS text and byte count, full configuration hash and hash of the result settings before and after a change to `logging.level`. | Exact | [TOML](../../tests/vectors/TV-LOG-002.toml) and [bind_log.cpp](../../tests/harness/bindings/bind_log.cpp) `[TV][LOG][engine]` |
| TV-LOG-003 | <a id="tv-log-003"></a>Encoding of 20 records. A separate case hashes supplied record bytes and checks the counts and digests of all five streams and the full and shortened result hashes. | Exact | [TOML](../../tests/vectors/TV-LOG-003.toml) and [bind_log.cpp](../../tests/harness/bindings/bind_log.cpp) `[TV][LOG][engine]` |
| TV-LOG-004 | <a id="tv-log-004"></a>Header, rows and SHA-256 of each of the 13 sample CSV files. | Exact bytes and hashes | [TOML](../../tests/vectors/TV-LOG-004.toml) and [bind_log.cpp](../../tests/harness/bindings/bind_log.cpp) `[TV][LOG][engine]` |
| TV-LOG-006 | <a id="tv-log-006"></a>Run manifest size, original and rewritten file hashes, manifest digest and configuration hashes, schema checks on the manifest and on `decision_kinds` fragments. | Exact | [TOML](../../tests/vectors/TV-LOG-006.toml) and [bind_log.cpp](../../tests/harness/bindings/bind_log.cpp) `[TV][LOG][engine]` |
| TV-LOG-007 | <a id="tv-log-007"></a>Three campaign paths, one single-run path and the contents, size and SHA-256 of `DONE`. | Exact | [TOML](../../tests/vectors/TV-LOG-007.toml) and [bind_log_run.cpp](../../tests/harness/bindings/bind_log_run.cpp) `[TV][LOG][engine]` |
| TV-LOG-008 | <a id="tv-log-008"></a>Markdown and, where requested, LaTeX model cards and their hashes, plus the registry warning flag. | Exact | [TOML](../../tests/vectors/TV-LOG-008.toml) and [bind_log_run.cpp](../../tests/harness/bindings/bind_log_run.cpp) `[TV][LOG][engine]` |
| TV-LOG-009 | <a id="tv-log-009"></a>The first [campaign record](#eq-12-012), campaign hash and complete `batch_runs.csv` and `batch_cells.csv` text for two cells of three runs each, including one `ABORT_NUMERIC`. | Exact bytes and hash | [TOML](../../tests/vectors/TV-LOG-009.toml) and [bind_campaign.cpp](../../tests/harness/bindings/bind_campaign.cpp) `[TV][LOG][engine]` |
| TV-LOG-010 | <a id="tv-log-010"></a>Campaign manifest size, original and rewritten hashes, digest with changed thread count and elapsed time, and schema checks with and without a stage-two cell's `criterion`. | Exact | [TOML](../../tests/vectors/TV-LOG-010.toml) and [bind_log.cpp](../../tests/harness/bindings/bind_log.cpp) `[TV][LOG][engine]` |
| TV-LOG-011 | <a id="tv-log-011"></a>Nine descriptive rows and their file hash for two runs with two target classes, including failed targets, under `MAINTAINED`. | Exact bytes and hash | [TOML](../../tests/vectors/TV-LOG-011.toml) and [bind_campaign.cpp](../../tests/harness/bindings/bind_campaign.cpp) `[TV][LOG][engine]` |

TV-LOG-003, TV-LOG-004 and TV-LOG-006 to TV-LOG-011 test file formats with synthetic rows, manifests, folder names and model cards. Their values need not describe a single consistent run.

### 12.12.2 TV-LOG-004 sample CSV rows

[TV-LOG-004](../../tests/vectors/TV-LOG-004.toml) gives the columns and input rows of each file, with `{}` for an empty cell. The `content` field gives the expected header and rows, including line endings.

The sample shows how to follow a job across files. In run 7, `job_id` 2 and `track_id` 1 link the rows in `dwells.csv`, `detections.csv`, `looks.csv` and `updates.csv`. The dwell's `truth_det_id` is 2, which matches `det_id` in the other three files.

### 12.12.3 TV-LOG-007 directory names and DONE

[TV-LOG-007](../../tests/vectors/TV-LOG-007.toml) gives examples of [run paths](#1211-paths), including `SAMPLE-CAMP-1/c123456/r01000` for cell 123,456 and run 1,000. It also gives all three lines of [`DONE`](#1213-completion-and-done). The third line holds the SHA-256 of the [TV-LOG-006 manifest](../../tests/vectors/data/tv-log-006_manifest.json).

### 12.12.4 Required tests

Each entry names the public test and the part of the requirement it checks.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-log-001"></a>TST-LOG-001 | Campaign and single-run paths, including a zero seed, zero indices and indices wider than five digits. | Exact paths | [test_vectors.cpp](../../tests/unit/logs/test_vectors.cpp) `[logs][TV-LOG-007]` |
| <a id="tst-log-002"></a>TST-LOG-002 | Final folder, `DONE` and file inventory for an `OK` run. A simulated busy destination triggers two waits before a successful rename. | Exact | [test_finalize.cpp](../../tests/unit/logs/test_finalize.cpp) `[logs][finalize]` |
| <a id="tst-log-003"></a>TST-LOG-003 | A configuration mismatch preserves the campaign outputs. An `ABORT_IO` marker causes the run to be repeated. Resume also handles a partial folder and a truncated `DONE`. | Exact status and output | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
| <a id="tst-log-004"></a>TST-LOG-004 | File sets at each `logging.level` in three scenarios and for the first two detailed runs per cell at run-index bases 0 and 100. | Exact | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-004]` and [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[TST-LOG-004]` |
| <a id="tst-log-005"></a>TST-LOG-005 | All five stream digests, the result hash and `config.hash_result_keys` agree across the four `logging.level` values. The digests and the result hash also agree for a campaign run with and without detailed recording. | Exact hashes | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-005]` |
| <a id="tst-log-006"></a>TST-LOG-006 | The 13 CSV headers match the samples. Row widths, file bytes and SHA-256 match, with no carriage returns or quotes. | Exact | [test_schema_table.cpp](../../tests/unit/logs/test_schema_table.cpp) `[logs][schema]` and [test_csv.cpp](../../tests/unit/serial/test_csv.cpp) `[serial][TV-LOG-004]` |
| <a id="tst-log-007"></a>TST-LOG-007 | Number strings in [TV-LOG-001](#tv-log-001) and the CSV format of finite values among 1,000,000 random bit patterns. | Exact text | [test_number.cpp](../../tests/unit/serial/test_number.cpp) `[TST-LOG-007]` |
| <a id="tst-log-008"></a>TST-LOG-008 | Parsing each CSV, TOML and JCS example recovers the input binary64 value. | Bitwise, −0 becomes +0 | [test_number.cpp](../../tests/unit/serial/test_number.cpp) `[serial][TV-LOG-001]` |
| <a id="tst-log-009"></a>TST-LOG-009 | File and schema names, versions, minimum `logging.level`, column order, types and nullability agree with the TOML schemas. Units and descriptions are present. | Exact match, nonempty text | [test_schema_table.cpp](../../tests/unit/logs/test_schema_table.cpp) `[logs][schema]` |
| <a id="tst-log-011"></a>TST-LOG-011 | Filtering `events.csv` from `logging.level` = `L3` by event and warning code reproduces the files at `logging.level` = `L1` and `L2` for 42 distinct events, each followed by a warning. | Exact bytes | [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix][TST-LOG-004]` |
| <a id="tst-log-012"></a>TST-LOG-012 | Pointing loss and scan gain recomputed from `dwells.csv` in two scenarios, and the `BLAIR-OR` threshold decision in `SCN-BLAIR-T1`. | $`10^{-9}`$ dB each, exact decision | [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]` |
| <a id="tst-log-013"></a>TST-LOG-013 | Look row count against completed looks plus canceled, discarded and unserved jobs. An interrupted look contributes no row in the stop case. | Exact counts | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration]` |
| <a id="tst-log-014"></a>TST-LOG-014 | The 3,300 truth rows observed in `SCN-BLAIR-T1` agree with the target state at each grid time in position, velocity and acceleration. | Bitwise | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` |
| <a id="tst-log-015"></a>TST-LOG-015 | Size and order of the 125-row summary set, selected row identities and detection of swapped, renamed or missing evaluator rows. | Exact | [test_summary.cpp](../../tests/unit/logs/test_summary.cpp) `[logs][summary]` |
| <a id="tst-log-016"></a>TST-LOG-016 | The sample run manifest passes. An added `hostname` or a missing required member produces `ABORT_IO` with `E-IO MANIFEST_SCHEMA` and the expected path. | Exact | [test_tv_log_006.cpp](../../tests/unit/manifest/test_tv_log_006.cpp) `[manifest][TV-LOG-006]` |
| <a id="tst-log-017"></a>TST-LOG-017 | The environment object of a run manifest has exactly the declared fields, with the values of the platform. | Exact | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-017]` |
| <a id="tst-log-018"></a>TST-LOG-018 | Reading the manifest back or changing environment data preserves its digest. Changing the run index changes the digest. | Exact digest and inequality | [test_tv_log_006.cpp](../../tests/unit/manifest/test_tv_log_006.cpp) `[manifest][TV-LOG-006]` |
| <a id="tst-log-019"></a>TST-LOG-019 | Exploratory flag and ordered reasons for a manifest with no reasons, each reason separately and all eight together. | Exact | [test_status_rules.cpp](../../tests/unit/manifest/test_status_rules.cpp) `[manifest][explore][TST-LOG-019]` |
| <a id="tst-log-020"></a>TST-LOG-020 | Changing `logging.level` preserves the hash of the result settings while changing the master seed changes it. | Exact hashes and inequalities | [test_tv_log_002.cpp](../../tests/unit/manifest/test_tv_log_002.cpp) `[manifest][TV-LOG-002]` |
| <a id="tst-log-021"></a>TST-LOG-021 | The encoded sample records give the expected lengths, stream counts and hashes, result hash and short form. | Exact bytes and hashes | [test_tv_log_003.cpp](../../tests/unit/records/test_tv_log_003.cpp) `[records][TV-LOG-003]` |
| <a id="tst-log-022"></a>TST-LOG-022 | Truth digest, truth rows and all cue fields agree across EDF, VKB and WB. | Exact | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-022]` |
| <a id="tst-log-023"></a>TST-LOG-023 | Markdown and LaTeX cards match the samples. Separate cases check the registry warning, the line for a target outside the source envelope and an empty list of premises. | Exact bytes and hashes | [test_model_card.cpp](../../tests/unit/manifest/test_model_card.cpp) `[manifest][TV-LOG-008]` |
| <a id="tst-log-024"></a>TST-LOG-024 | The five batch files, `campaign_hash` and `manifest_digest` agree across worker counts and after resume. [TV-LOG-011](#tv-log-011) checks the class rows separately. | Exact bytes and hashes | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` and [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` |
| <a id="tst-log-025"></a>TST-LOG-025 | Stop classification, exclusion from descriptive estimates, imputation in decision rows and invalid decisions for a cell with a rejection. | Exact counts and tokens | [test_aggregate_tv.cpp](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]` |
| <a id="tst-log-027"></a>TST-LOG-027 | Replay opens the sample folder and reports the expected reason for a missing `DONE`, altered manifest or CSV, incompatible schema major version or `logging.level` = `L1`. | Exact | [test_open_checks.cpp](../../tests/unit/gui_replay/test_open_checks.cpp) `[gui_replay][REQ-LOG-027]` |
| <a id="tst-log-028"></a>TST-LOG-028 | The update row contains the lower triangle of the innovation covariance. Recomputing the normalized innovation squared from the row reproduces `nis`. | Bitwise | [test_rows.cpp](../../tests/unit/tracker/test_rows.cpp) `[tracker][rows][MDL-TRK-GATE-v1]` |

TST-LOG-017 covers the run manifest only. A scan of all output files for personal data remains untested.
