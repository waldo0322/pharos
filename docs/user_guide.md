<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# PHAROS user guide

Describes PHAROS v1.1.0.

1. [What PHAROS simulates](#what-pharos-simulates)
2. [Install and start](#install-and-start)
3. [A first comparison in the GUI](#a-first-comparison-in-the-gui)
4. [The command line](#the-command-line)
5. [Output files](#output-files)
6. [Reading results](#reading-results)
7. [Fair comparison](#fair-comparison)
8. [Changing the experiment](#changing-the-experiment)
9. [Campaigns](#campaigns)
10. [Determinism and reproducibility](#determinism-and-reproducibility)
11. [Messages and troubleshooting](#messages-and-troubleshooting)
12. [Glossary](#glossary)
13. [Sources](#sources)

## What PHAROS simulates

PHAROS (PHased-Array Radar Open Simulator) models a single radar antenna that points its beam in one direction at a time. Search and tracking share the antenna much as tasks share a single processor. The GUI calls the antenna's time *beam time*.

Each confirmed track in service acts like a recurring task: it generates a stream of observation jobs. A job becomes eligible at its release time and should finish by its deadline. The dispatcher selects an eligible job when the antenna is free. Execution is *non-preemptive*: once a job starts, no other job can interrupt it, and even a more urgent one waits until it finishes.

| Term | Meaning in the experiment |
|---|---|
| Dwell | One transmit-and-receive interval. |
| Look | One observation job consisting of one or more dwells. Its duration is the switching time plus the dwell count times the dwell length. |
| Revisit | Another look at a track. The realized revisit interval is the time between successive look starts. |
| Track | The tracker's estimate of a target's position and motion, predicted between detections. A track starts as tentative. Once confirmed, it can receive regular looks, subject to any admission policy. |
| Search | Looking for new targets. PHAROS models only the beam time, as scheduled jobs or reserved blocks. Search can be disabled. |
| Track initiation | A scenario cue stands in for a search detection and supplies a tentative track's first measurement. Follow-up looks compete for the antenna. The default `IMMEDIATE` rule confirms the track when initiation succeeds. Experimental `M-OF-N` and `EXISTENCE` add confirmation looks. |

By default the [radar](model_guide.md#why-dwell-length-depends-on-range) selects 1, 1.5 or 2 ms per dwell from the predicted distance to the track, because a distant echo takes longer to return. The same rule applies to every policy. With zero switching time (`radar.beam_switch_us`, the default), a two-dwell look takes 2 ms at 100 km, 3 ms at 150 km and 4 ms at 250 km. A policy can choose when to request a tracking look, how many dwells to use and whether to try again. [Choosing the dwell rule](#choosing-the-dwell-rule) explains how to use one length throughout a run.

The tracker associates measurements with tracks and updates their estimates. Even an on-time look can yield no detection, and a delayed look leaves the tracker predicting for longer. The evaluator compares estimates with the simulated target states, called *truth*. [One observation, step by step](model_guide.md#one-observation-step-by-step)

A scheduling policy has three layers. L1 requests observations, L2 chooses the next eligible job and L3 controls admission and resources. **Static+EDF**, the default, uses one plug-in, `ALG-EDF-v1`, to read L1 observation periods from the static revisit table. With no L2 plug-in, PHAROS uses earliest deadline first (EDF), choosing the eligible job with the earliest absolute deadline. The first comparison changes only the dispatch rule.

## Install and start

1. Unpack the Windows x64 binary package in a writable folder. Keep `bin` with `registry`, `presets`, `scenarios`, `campaigns`, `schemas` and `tests`. `--verify vectors` reads `tests`. The initially empty `gui` holds session and layout settings. [Start with the binary package](../README.md#start-with-the-binary-package)
2. Open PowerShell there. The first command prints build information and the second opens the GUI in its **Setup** workspace. Opening `bin\pharos.exe` in Explorer also starts the GUI.

```powershell
.\bin\pharos.exe --version
.\bin\pharos.exe
```

`--version` prints `key=value` lines. Read `tool.code.tag` for the release or, if empty, `tool.code.commit` for the revision. `plugin_api=1.1` identifies the plug-in interface and `tool.spec_version=1.0.0` the design specification.

*From source.* Use the executable in the build's `win-release\bin` folder. Only the checkout includes the scripts in `tools/`, calibration inputs in `experiments/` and records in `results/`. [Build and test from source](../README.md#build-and-test-from-source)

By default the GUI saves runs in `out` beside `bin`, under the unpacked package or the source build's `win-release` folder. **Setup** → **Run settings** → **Output destination** shows the configured path. Point at the editable field to see the full path.

## A first comparison in the GUI

### The four workspaces

The tabs below the menu bar select **Setup**, **Run**, **Results** and **Compare**.

| Workspace | What to do there |
|---|---|
| **Setup** | Choose inputs in **Scenario**, **Experiment settings** and **Scheduling policy**, and run options in **Run settings** and **Recording**. **Experiment overview** describes the run and explains why a start is blocked. |
| **Run** | Follow the schedule. Select a job to compare its requested timing with its beam time. |
| **Results** | Read one run's target outcomes and timing metrics. Select a target or track to investigate it. |
| **Compare** | Compare the inputs, metrics and target outcomes of baseline A and candidate B. |

![Run workspace for the overload scenario with a track map, a track list and a paused beam timeline](../assets/gui-run.png)

*The Run workspace shows the 300-target overload scenario. The walkthrough starts with 100 targets.*

Each run has a scenario, policy, seed and run index. The seed and run index together select its random inputs. Check all four when opening a saved result.

### Run the 100-target example

1. In **Choose a scenario**, select **100 targets sharing one antenna**. This opens `scenarios/scn_load_base.toml`. **Experiment overview** identifies **Static+EDF**, seed `20270202` and run index `0` (labeled **Run number**). Search and tracking share the antenna for 180 s of simulated time.
2. Read **Input checks**. Errors block a run. This example groups its warnings under **Targets closer than the minimum separation** (`W-MINSEP` in `--validate`). You can proceed, and the saved run retains them. Under **Run settings**, choose **×1** for **Starting speed** so you can inspect the first jobs. Recording levels `L0` through `L3` set how much detail is saved and are separate from the policy layers L1 to L3. The default level, `L1`, saves enough for **Results** and **Compare**. For playback, read the optional note below before starting.
3. Select **Start run**. If **Start paused** is selected, choose **Resume**. After several tracking jobs finish, select **Pause** and wait for **Paused**. In **Beam timeline**, set **Rows** to **Job kind**. Zoom in until you see **Bars: individual jobs**, then select a bar in the **Track** row. The job details show its release, start and finish. **Deadline** is the effective deadline (the requested deadline after any adjustment). The gap from release to start is its wait for the antenna. **Pin record** keeps it visible while you inspect another job.
4. Set **When done** to **Open results**, change **Requested speed** to **Maximum** and select **Resume**. When the run finishes saving, read **Run summary**. Expect 0 of 100 evaluated targets to fail and a **Tracking deadline-miss ratio** of 0%.

*Optional playback.* To play both runs on a common time axis, choose recording level `L2` or `L3` under **Recording** before the first run. The supplied example is read-only, so select **Save scenario copy...**, give the copy a distinct scenario ID and use it for both runs.

Another example, **Follow one target**, opens `scn_arc_single.toml` to show successive looks at one target with search disabled.

### Run it again with another dispatch rule

In **Results**, choose **Run again with another policy...**. PHAROS keeps the completed run as baseline A and opens **Setup** for candidate B with the same scenario, seed and run index. If another version of PHAROS recorded A with other settings, run the scenario again first.

1. Under **Scheduling policy**, keep **Observation requests (L1)** at **Static revisit table** and leave **Admission and resources (L3)** unchanged. Change **Job dispatch (L2)** from **Non-preemptive EDF (built-in)** to **Non-preemptive DM**. DM (deadline monotonic) favors the shortest relative deadline and EDF the earliest absolute deadline.
2. In **Composed policy**, check that **Baseline A** shows **Static+EDF** and **Candidate B** shows **Static+DM**. B's components apply only to this run. **Copy to B** restores A's components. Keep A's random inputs and recording level.
3. Select **Start run B** and resume if paused. Set **When done** to **Open comparison**. Once both results are saved, the pair opens in **Compare**. If B's saved report or its final live view is on screen, select **Open comparison** there.

### Read the comparison

Expand **Comparison checks** before interpreting the differences.

- **Simulated worlds** compares the truth digest from each run. A match means both policies faced the same target trajectories, so you can pair target IDs.
- **Search share** checks whether each run received at least 99% of its declared search time. A shortfall blocks ranking on every metric. **Deadlines** checks the effective deadline-miss ratio. **Requested deadlines** appears when its result or reason differs. **Requested utilization** checks whether the two values can represent requested beam time. Hover over **Not comparable** in the table for the reason. [What a pair of runs must share](#what-a-pair-of-runs-must-share) explains the checks.
- **Settings outside the policy** identifies other changes that could explain a difference. **Requested periods** appears when both runs set the same entry of the static revisit table to different values. **Builds** appears when the builds differ. **Scheduling overhead** appears only when the overhead models differ and each run has at least one policy component that declares a decision. Under **Input differences**, Compare counts `track_class.<class>.dwells` as a policy setting. Class weights, motion limits and policy permissions belong to **Settings outside the policy**.
- **Results identical** appears when the result hashes and compared settings match, even across builds. When an older run omits the [dwell rule](#choosing-the-dwell-rule) or [target echoes](model_guide.md#own-echo) from its settings, Compare checks its model records. A recorded `BLAIR` or `SUPERPOSE-ALL` matches the same explicit choice. **Linked playback** reports whether the recordings share a playback time axis.

Under **Metric differences**, **At a glance** shows four overall (`ALL`) rows. **Tracking deadline-miss ratio** measures missed tracking deadlines and **Mean requested utilization** estimates beam demand from the deadlines. **Target failure fraction** counts targets with any scored failure. **Position-error loss** counts those whose first failure was a track estimate too far from the target in angle or range. Differences are B minus A, in percentage points for percentages.

For these 100 targets, expect about 46% mean requested utilization in both runs. Neither misses a tracking deadline or scores a target failure, so the other three rows read 0% on both sides.

To see where dispatch differs, open **All metrics** and set **Viewpoint** to **Analyst view**. **Mean primary revisit** gives the average spacing of tracking looks. **Primary revisit jitter**, the variation in observation timing, is about 1.1 ms for A and 1.5 ms for B. **Grid position RMSE**, the root mean square position error at common sampling times, is about 65 m for A and 62 m for B. **Target pairs** shows which targets failed on either side. With one run per side, the GUI shows no confidence interval.

To see deadline misses, open `scenarios/scn_overload_demo.toml` via **File** → **Open scenario...**. Keep its default seed and run index and repeat the two policies. With 300 targets, **Tracking deadline-miss ratio** is about 51% for **Static+EDF** and 14% for **Static+DM**. **Target failure fraction** rises from about 6% to 24%. Compare marks these rows **Not comparable**, because search receives only about 97% of its declared time under **Static+EDF**. The values describe the two runs and [do not rank the policies](#what-a-pair-of-runs-must-share). [Where Results gets its numbers](#where-results-gets-its-numbers) shows the counts for **Static+EDF**.

### Controls worth knowing

| Run control | Effect |
|---|---|
| **Pause** / **Resume** | Pause after all events at the current simulation time finish, or resume the run. Wait for **Paused** before stepping. |
| **Step** → **Next observation** | Advance to the end of the next look. |
| **Next tracking observation** | Advance to the end of the next tracking look. Other jobs can run first. |
| **Next observation for selected track** | Advance to the end of the next look at the selected track. |
| **Next engine event** | Advance one event, which can fall within a look. |
| **Requested speed** / **Actual speed** | Choose ×0.1 through ×1000, or **Maximum** for unpaced execution. Actual speed is simulated seconds per wall-clock second. The live display can lag. |
| **Stop run...** | Confirm **Stop run** to save partial records with status `ABORT_USER`. |
| **When done** | Choose **Open results** for the saved report, **Open comparison** for candidate B, or **Stay in Run** to inspect the final view. |

| Beam timeline | How to read it |
|---|---|
| **Rows** | **Job kind** groups jobs by function. **Shared antenna** shows all antenna use in one lane. **Selected track** gives each selected track a lane. |
| **Zoom in** / **Zoom out** | A wide window groups beam time into intervals. Zoom in to select a particular job. |
| **Markers** | **Late job** marks a late finish, **Release delayed** an adjusted release, **Canceled or discarded job** an unserved job that left the queue, and **Policy decision** a scheduling decision. |
| Job times | **Requested release** is when the policy wants the job to become eligible. **Release** includes any adjustment. **Start** and **Finish** bound execution. **Deadline** shows the effective deadline. A job can have a release and deadline without running. |

| Workspace | View or tab | What it shows |
|---|---|---|
| **Run**, **Results**, **Compare** | **Viewpoint** | **Radar observations** shows what the radar and tracker know. **Analyst view** adds truth and evaluation data. |
| **Run**, map | **Plan view (PPI)**, **Range-bearing (B-scope)**, **Bearing-elevation (C-scope)** | The scene around the radar, range against bearing, or elevation against bearing. A track symbol marks an estimate and its ellipse shows estimated uncertainty. |
| **Run**, lists | **Tracks** | Current estimates. **Predicting (no detection)** means the track continues by prediction. |
| **Run**, lists | **Events** | Recorded engine actions in order. |
| **Run**, lists | **Resources** | How the beam time is used. |
| **Results** | **Run summary** | Failures, timing and warnings for the whole run. |
| **Results** | **Target outcomes** | Which targets failed, when and why. |
| **Results** | **Recorded tracks** | Which tracks existed and how many observations each received. |
| **Results** | **Metrics** | Each metric by group. |
| **Results** | **Target lifetimes** | When each target was present, in coverage and associated with a recorded track. Select **Analyst view** to enable this tab. |

Outside an A/B comparison, **Results** offers **Repeat run** for the run just completed and saved in this session. Repeat its settings or prepare the next seed or run index. **Compare with another run...** pairs the result on screen with a saved one. Both need status `OK` and the same scenario ID, seed and run index.

The **File** menu offers **Open saved results...**, **Replay saved run...** and **Compare saved runs...**. Replay needs recording level `L2` or `L3`. **Help** → **Keyboard shortcuts** lists key bindings, including `F5` to start a ready run.

## The command line

From the package or repository root, set `$exe` once for this PowerShell session. Adjust the source-build path if needed.

```powershell
$exe = ".\bin\pharos.exe"
if (-not (Test-Path -LiteralPath $exe)) { $exe = ".\out\build\_units\x_pub\win-release\bin\pharos.exe" }
```

With arguments, each invocation takes exactly one command. Separate options and values with spaces, quote paths containing spaces and use unsigned decimal integers for numeric options. Only `--set` can repeat.

| Command | Effect |
|---|---|
| (no arguments) | Open the GUI. |
| `--help` | Print the available commands, options and exit codes. |
| `--version` | Print build, plug-in API and registry information. |
| `--list models` | List registry IDs, status and default variants, including deferred entries. |
| `--list plugins` | List registered plug-ins, required API versions and static validator availability. |
| `--validate <file>` | Check inputs and estimate load. Validation uses run index 0 for a scenario and `run_index_base` for a campaign. |
| `--run <scenario_file>` | Run one scenario. Requires `--out`. |
| `--campaign <campaign_file>` | Run or resume a campaign and aggregate its results. Requires `--out`. |
| `--verify [bundle]` | `smoke` (default) checks basic operation, `vectors` checks test vectors, `golden` compares hashes with fixtures, and `all` runs all three. Golden rows read `SKIP` in the package, which ships no golden fixtures. |
| `--model-card <run_dir>` | Write `model_card.md` and `model_card.tex` from the manifest, replacing existing cards. The command refuses rejected runs, reports `CLI_NOT_BUILT` for a campaign folder and stops if another PHAROS program is writing the run or its campaign. |

The parser also accepts `--replay <run_dir>` and `--gui-script <script_file>`. Both return `CLI_NOT_BUILT`. Use the **File** menu for replay.

| Option | Applies to | Meaning |
|---|---|---|
| `--set <path>=<value>` | Run, campaign, validate | Override a key with a TOML value, for example `--set "logging.level='L2'"`. Later assignments take precedence. A campaign refuses a key that one of its axes or arms sets. |
| `--allow-unknown-keys` | Run, campaign, validate | Ignore eligible unknown keys, report `W-CFGUNKNOWN` and [mark the run exploratory](#what-a-change-does-to-the-standing-of-a-run). |
| `--seed <M>` | Run, scenario validation | Override `run.master_seed` (0 to 9223372036854775807). Campaigns always use their own seed. |
| `--run-index <r>` | Run | Override `run.index` (0 to 4294967295, default 0). |
| `--out <DIR>` | Run, campaign, verify | Required output root for runs and campaigns. For verify, retains `verify.csv` and generated golden runs. |
| `--threads <N>` | Campaign | Workers (1 to 256). The default is the logical processor count clipped to this range. |
| `--rerun-aborted` | Campaign | Also retry stops classified as deterministic on [campaign resume](#read-or-resume-a-campaign). |
| `--verify-done` | Campaign | Recheck completion records, manifests and file hashes on resume. Retry damaged runs. |
| `--overwrite` | Run | Replace an existing run folder at finalization. Separate output roots keep both runs. |

*Single run.* Use seed 1996 for the first of six [single-target benchmark scenarios](#choose-a-starting-scenario). `--validate` prints a `cell=` line, any findings and a `summary` line. The cell line gives the configuration hash and load estimates, including the mean (`load_estimate`) and peak (`load_max`). Load is the declared search share (the fraction of beam time requested for search) plus static revisit table demand for targets in coverage.
For this estimate PHAROS uses the true range at each grid time to choose a dwell length for each covered target, including those without cues. Actual jobs use track predictions.

The cell line ends with `exploratory=` and the comma-separated [reasons for the exploratory mark](#what-a-change-does-to-the-standing-of-a-run). For a valid scenario, `exploratory=-` means the run is standard.

```powershell
& $exe --validate scenarios/scn_blair_t1.toml --seed 1996
& $exe --run scenarios/scn_blair_t1.toml --seed 1996 --run-index 0 --out out/first
```

`--run` succeeds silently (`$LASTEXITCODE` is 0). Check `DONE` in `out/first/SCN-BLAIR-T1/s1996-r00000/` for `status=OK`. On the [reference build](#determinism-and-reproducibility), `result_hash` begins with `9acb09f497ca5bad`.

If validation rejects the run (exit 2), `--run` prints the errors on standard error. For all findings, including warnings, read `validation` in `manifest.json` or use `--validate` with the same scenario, seed and overrides. A missing scenario or an existing run folder also produces a console message.

*Campaign.* Two `--set` overrides reduce this [campaign](#campaigns) from 1,200 first-stage runs (up to 6,000 total) to 60 runs, 10 for each of six trajectories. Disabling stage two marks every run exploratory (`EXPERIMENTAL_VARIANT`). `--threads` limits concurrent runs.

```powershell
& $exe --campaign campaigns/blair96_all.toml --out out/blair --threads 4 --set "evaluation.stat.runs_stage1=10" --set "evaluation.stat.two_stage='OFF'"
```

On success it prints nothing. If any run is rejected or stops, `--campaign` prints the run count for each status on standard error after it has read all runs, then the cause and the folder of the first such run. Find the [tables and run folders](#read-or-resume-a-campaign) in `out/blair/SCN-BLAIR-ALL/`.

*Verification.* Exit code 0 can include `SKIP` or `NOT-RUN` rows, so read the individual verdicts.

```powershell
& $exe --verify smoke --out out/verification
$LASTEXITCODE
```

Exit codes are 0 for success, 1 for an internal error, 2 for a command/configuration error or rejected run, 3 for a stopped run, 4 for a failed verification and 5 for interruption. Failure to create the output root gives 1. Under `--run`, failure to write the final files or publish the folder gives `ABORT_IO` and 3. Check the reported `.tmp` folder before retrying. A run with target failures can finish successfully.

In a campaign, the first Ctrl+C stops new runs from starting and lets active runs finish. A second Ctrl+C exits immediately and can leave temporary folders.

## Output files

### Find the run and check its status

| Launch method | Run folder below the output root |
|---|---|
| `--run` | `<scenario_id>/s<master_seed>-r<run_index>/` |
| GUI | `h<first 12 digits of config.hash_cell>/<scenario_id>/s<master_seed>-r<run_index>/` |
| `--campaign` | `<campaign_id>/c<cell>/r<run_index>/` |

Folder names use at least five digits for the cell and run index. PHAROS writes to a sibling `.tmp` folder, then renames it. Open the final folder.

**Use separate output roots when comparing policies with `--run`.** The folder name depends on the scenario ID, seed and run index, so changing the policy alone selects the same folder. While PHAROS writes, an empty `.lock` file beside the run or campaign folder keeps a second writer out, even with `--overwrite`. The file disappears when the writer finishes or stops. You can still open, replay and compare finished runs.

| File | What to read |
|---|---|
| `DONE` | `status`, `result_hash` and `manifest_sha256`. `OK` means the run completed. For `ABORT_*`, the result hash covers records produced before the stop. Only `REJECTED`, a run refused at validation, has an empty result hash. |
| `README.txt` | File inventory, column definitions, units, missing values and event payloads. |
| `manifest.json` | `run` gives status, seed and run index. `config` identifies inputs and `scenario` gives load, groups and target extent. `models` and `plugins` list components, `validation` lists findings and `flags.exploratory_reasons` explains the exploratory mark. [Identity fields](#determinism-and-reproducibility) |
| `config.resolved.toml` | Effective settings after defaults, presets and overrides. |
| `scenario.resolved.toml` | The target world generated for this seed and run index. |
| `model_card.md` | Summarizes the run's policy, models and settings. The `Tool:` line gives the tag or `untagged` after `code`. Export `model_card.tex` for LaTeX with **Results** or `--model-card <run_dir>`. Regeneration reports `W-REGISTRY` for a registry mismatch. |
| Record CSVs | The manifest gives the recording level in `log.level` and file paths, schemas, sizes, row counts and hashes in `log.files`. |

A `REJECTED` folder holds `DONE`, `manifest.json`, `README.txt`, a header-only `summary.csv` and, if resolved, `config.resolved.toml`. A stopped run can retain partial events. If it stopped before its summary was built, the rows have empty `a`, `b`, `y` and `value` and zero `n`. [Where Results gets its numbers](#where-results-gets-its-numbers)

The GUI and PHAROS paper tables use **Static+EDF** and **Static+WMDD**. The manifest (`run.policy_name`) and model card (`Policy`) record `EDF` and `EDF+WMDD`. The walkthrough's **Static+DM** appears there as `EDF+DM`.

IDs in model cards, registry entries and source comments refer to the PHAROS [design specification](spec/00_document_guide.md) identified by `tool.spec_version`. Registry IDs, such as model `MDL-RRM-SEARCH-v1`, algorithm `ALG-EDF-v1` and infrastructure item `INF-EDFCAL-v1`, stay the same across files. Other IDs include section CH08 8.6.4, equation EQ-06-059, deviation PRM-604, design decision ADR-0081 and test vector TV-RRM-031.

### Record files and main columns

Each recording level includes the preceding levels. Empty fields mean missing or inapplicable values. A header alone means no records. `_us` columns use microseconds. Events can share a timestamp, so match rows across a run's files by `target_id`, `track_id`, `job_id` or `det_id`.

| Minimum recording level | File | What one row records |
|---|---|---|
| `L0` | `summary.csv` | A metric or count for a `group` (`ALL` for the whole run). |
| `L0` | `quant.csv` | Frequency (`count`) of a sample `value` for metric `e`. |
| `L0` | `targets.csv` | Target outcome (`state`, `cause`, `sub`, `t_evt_us`) and `primary_track_id`. Read `t_cue_us` for cue time, `t_in_us` and `t_out_g_us` for the coverage interval, and `n_dl_miss` for primary-track deadline misses. |
| `L1` | `tracks.csv` | Track lifetime, service and assignment. Start with `track_id` and `end_reason`. |
| `L1` | `events.csv` | An event in recording order, with its `t_us`, `event`, IDs, `reason` and `code`. At `L3`, `JOB_REQUEST` and `JOB_UPDATE` give dwell length in µs in `f1` and the range used for selection in meters in `f2` when applicable. `LOOK_START` repeats the length in `f1`. |
| `L1` | `eval_events.csv` | A scoring decision at `t_evt_us`, processed at `t_us`. On error-test rows, `dr_m`, `db_rad` and `de_rad` are actual minus estimated range, bearing (wrapped) and elevation. Angle errors require an estimate at least 1 m from the radar. |
| `L2` | `looks.csv` | One job, even if unserved. Find `job_id`, `task_kind` and `track_id`. Multiply `k` by `dwell_us` and add one switch to recover the job's final cost in µs. Compare `release_req_us`, `release_us`, `deadline_us`, `start_us` and `end_us` with `job_state`, `end_cause` and `lateness_us`. |
| `L2` | `truth.csv` | Target state and potential coverage with the longest dwell on the 20 Hz world grid. |
| `L2` | `grid_err.csv` | Squared estimation errors on the evaluation grid. `t_rel_us` is time since coverage entry. |
| `L2` | `gospa.csv` | Set-level error and its components if `evaluation.gospa.enable = "ON"`. |
| `L3` | `dwells.csv` | One row per target considered in a dwell, or one empty-target row if none. Scheduled search generates no sensor-dwell rows. |
| `L3` | `detections.csv` | A measured range and direction, dwell and association decision. |
| `L3` | `updates.csv` | A tracker update identified by `t_us`, `track_id`, `job_id` and `det_id`. `nis` measures innovation consistency and `est_err_pos_m` gives position error. |

### Where Results gets its numbers

![Results workspace showing target outcomes and timing for the overload example](../assets/gui-results.png)

The overload scenario (`SCN-OVERLOAD-DEMO`) runs for 180 s at recording level `L3`. With **Static+EDF**, seed `20270303` and run index `0`, 18,146 of 35,837 counted tracking jobs miss their effective deadline (about 51%). Mean requested utilization is about 104%. Of 300 evaluated targets, 17 fail and 283 have no scored failure. [Reading results](#reading-results) defines job misses and target failures.

**Run summary** gets target outcomes from `targets.csv`. Timing and demand come from `DEADLINE_MISS_FRAC` and `U_NOM_MEAN_FRAC` in the `ALL` group of `summary.csv`. Start warnings come from manifest findings and run warnings from `WARN_COUNT`. **Target outcomes** links to `eval_events.csv` and `events.csv`. **Recorded tracks** uses `tracks.csv`. **Target lifetimes** aligns target and track times.

**Metrics** reads `summary.csv` at every recording level. Select a `metric` and `group`, then look up its `form` below.

| `form` | `value` | Meaning of `n` |
|---|---|---|
| `RATIO` | `a` divided by `b` | Number of numerator terms, including zeros |
| `RMS` | Square root of the ratio `a/b` | Number of observations averaged, which can be targets on the evaluation grid |
| `MEAN` | Run-level observation `y` | 1 if defined, otherwise 0 |
| `QUANT` | Selected quantile | Number of samples |
| `COUNT` | `n` | The count itself |

Use `e` to locate a metric family.

| `e` in `summary.csv` | Quantity summarized |
|---|---|
| 1–6 | Overall target failure and first failures by cause. |
| 7–9, 80 | Deadline-clean and weighted tracking success, and coverage-time completeness for the primary track or any confirmed track of the target. |
| 10–19, 82 | Position, velocity and acceleration error after each primary track's last update in a look, including maneuver subsets. |
| 20–26 | Beam pointing errors, signal loss, normalized estimation error squared (NEES) and normalized innovation squared (NIS). |
| 27–31, 83–87 | Misses of effective or requested deadlines, lateness, deadline adjustments, policy cancellations, nonimplicit deadlines and search misses. |
| 32–35, 76–79 | Revisit spacing, jitter and update gaps. The first set follows primary tracks until the target outcome. The second covers each confirmed track's lifetime, excluding tracks refused or still deferred by an admission policy (L3). |
| 36–44 | Beam occupancy by activity, requested utilization and requests adjusted for minimum spacing. |
| 45–50 | Confirmation delay, energy, beam time, cost and mean sampling period. |
| 51–54 | GOSPA and its localization, missed-target and false-track components. |
| 55–60, 63, 73 | Misassociation, swaps, deletion delay and beam share after a loss, false or redundant tracks, and predicted coverage exits. |
| 64–67, 81 | Grid accuracy, maneuver-detection delay and low-elevation samples. |
| 69–72 | This run's maximum lateness or revisit interval. Campaigns report the median and 95th percentile across run maxima. |
| 88–89 | Crowded looks and dwell count per tracking look. |
| Empty | Counts by group, including targets, tracks, jobs, decisions and warnings. |

For the [single-target example](#the-command-line), read the failure and deadline-miss counts.

```powershell
$run = "out/first/SCN-BLAIR-T1/s1996-r00000"
$rows = Import-Csv "$run/summary.csv"
$metrics = "FAIL_FRAC","DEADLINE_MISS_FRAC"
$rows | Where-Object { $_.group -eq "ALL" -and $_.metric -in $metrics } | Select-Object metric,a,b,value,n
```

## Reading results

### Deadlines, revisit timing and beam demand

**Tracking deadline-miss ratio** is the share of counted tracking jobs that miss their effective deadline. Every completed job counts. Lateness is finish time minus effective deadline: positive means a miss, zero means exactly on time and negative means early.

The resource manager *cancels* an unstarted job at the policy's request or when its track ends during the run. It *discards* one that expires. An unserved job enters the ratio only if its effective deadline has passed at cancellation, discard or run end. It counts as a miss. Search has its own ratio, `DEADLINE_MISS_SEARCH_FRAC`. For a late finish, compare waiting time (start minus release) with execution time (finish minus start).

**Mean primary revisit** measures the spacing of tracking-look starts on the primary track used to score a target. `INTERVAL_MAX_US` gives the longest spacing. `JITTER_RMS_US` compares start spacing with effective-release spacing. A look can yield no update. `UPDATE_GAP_MAX_MEAN_US` averages each eligible primary track's longest gap without an accepted update, including the waits before its first update and after its last within the scoring span.

**Mean requested utilization** is the time average of demand, analogous to $\sum C_i/T_i$. Demand starts with the declared search share. Each confirmed track in service adds a fraction for its latest uncanceled tracking request, if any. The fraction is the look cost divided by the larger of that cost and the interval from requested release to effective deadline. The cost uses the job's final dwell count and length, even if the job never started. Each fraction is at most 1, but total demand can exceed 100%. This represents requested beam time only when each deadline falls one revisit interval after release. Shorter deadlines can raise the estimate even if the policy requests the same looks. For time actually used on tracking, read `OCC_TRACK_FRAC`.

Occupancy includes the switch and all dwells of each completed look. Per-target radar time excludes the switch, and energy depends on the transmitted pulses. `OCC_INIT_CONFIRM_FRAC` covers initiation and confirmation, which demand leaves out. Before attributing better tracking to a policy, compare the sum of `OCC_SEARCH_FRAC` and `OCC_RESERVED_FRAC` with the declared search share.

### Target loss and accuracy

The failure fraction is failed targets divided by evaluated targets (failed or `CENSORED`). Neither count includes `EXCLUDED` targets. Reasons include `NO_COVERAGE`, `NO_CUE` and `SHORT`. The [minimum confirmation time](spec/11_evaluation_metrics.md#eq-11-002) used for `SHORT` assumes the shortest dwell. A distant target can qualify for scoring yet need longer to confirm.

Scoring can end without failure (censoring) when a target with a primary track leaves coverage, its trajectory ends or the run ends. The tracker can also delete the primary track when its predicted position leaves coverage (`COVERAGE_EXIT`). With the default `evaluation.fail.covexit_rule = "CENSOR"`, this can censor a target still in coverage. `COVEXIT_PRED_FRAC` gives the share of evaluated targets with `sub` = `COVEXIT_PRED`.

With the target still in coverage, PHAROS checks F1 first by default. If F1 does not apply, primary-track deletions for `EXISTENCE`, `COUNT_K`, `SCORE`, `NO_UPDATE` or `COVARIANCE` score F2A or F2B as shown below. Under experimental `GRACE`, `COVERAGE_EXIT` can also score F2A or F2B if the target stays in coverage past the grace period.

| First failure | Interpretation |
|---|---|
| F0 · **Never confirmed** | The target's eligible exposure ended without a primary confirmed track. Inspect the cue and initiation attempts. |
| F1 · **Position-error loss** | By default, the primary track's bearing or elevation error exceeded one two-way beamwidth at the estimated direction, or its range error exceeded 2,362.5 m (1.5 range gates of 1,575 m each). A track can remain alive after F1. |
| F2A · **Primary track deleted near target** | The target was in radar coverage, and a beam and range gate centered on the estimate would still have contained it. `EXISTENCE` means the track's existence probability fell below the deletion threshold. Check `FAIL_F2A_FRAC` when [comparing policies that retry quickly](policy_guide.md#comparing-policies-with-different-revisit-intervals). |
| F2B · **Primary track deleted off target** | The target was in radar coverage but outside that beam or gate. |
| F3 · **Policy rejection or drop** | The policy refused admission or shed the primary track. In `events.csv`, `TRACK_REJECT` and `TRACK_SHED` identify the track. If the policy [reports a reason](policy_guide.md#l3-admission-and-shedding), look for the preceding `DECISION_REPORT` at recording level `L2` or higher and read its `tag`. |

Each target has at most one first failure. Job misses alone do not explain a target's loss. Find its event time and primary track in `targets.csv` and inspect the preceding looks if recorded.

`RMSE_POS_M` takes the root mean square over updated looks, using the last update of each. Targets with more updated looks carry more weight. `RMSE_GRID_POS_M` samples at common times. It averages squared position errors within each contributing target, then takes the square root of the mean across targets. Each target carries equal weight.

The default accuracy sample set, `MAINTAINED`, selects censored targets. Experimental `PRE-FAILURE` also includes eligible samples from failed targets before failure. Losing harder targets can lower RMSE, so report sample counts and each policy's failure fraction. For paired accuracy, keep only targets in both runs' sample sets.

## Fair comparison

<a name="make-a-fair-comparison"></a>

### What a pair of runs must share

1. Match the scenario, seed, run index, build, non-policy models and scoring rules. Keep the waveform, dwell length rule, maximum dwell count, search, sensor, tracker and policy permissions fixed. Changing the receive window can change which randomly drawn targets pass the placement checks, even with the same seed. Check the truth digest under **Simulated worlds**. Detections can still diverge when observation times differ.
2. To isolate dispatch, change only policy layer L2. Under **Input differences**, check that L1 shows **Same**, then review **Settings outside the policy**. The L1 check covers the request rule, its parameters and the dwell count of every track class. **Policy folder changed** means that both runs name the same L1 policy, but its [source folder outside the PHAROS checkout](policy_guide.md#keep-a-policy-in-a-folder-of-its-own) has different checksums or supplies it in only one run. If this is the only L1 difference, deadline checks show **Unknown** unless another condition already rules out comparison.
3. Check search first. In each run, `OCC_SEARCH_FRAC` plus `OCC_RESERVED_FRAC` must reach 99% of the declared share. Otherwise tracking can gain time at the expense of search and **no metric can rank the pair**. In overload comparisons use `RESERVED` search to protect that share.
4. L1 sets the deadlines. To rank effective deadline-miss ratios, the runs must pass the L1 check and each of the three fractions below must be defined and zero in both runs. Each denominator counts all tracking jobs. Both runs must also have zero `FAIL_F3_FRAC` and zero `N_JOBS_DISCARDED` for `KIND_TRACK`.
5. Different L1 rules set different workloads. With sufficient search service, compare realized revisits, tracking occupancy, failures and grid accuracy. Compare requested utilization only when fractions 84 and 86 are defined and zero in both runs.
6. Compare `COVEXIT_PRED_FRAC` and `COVEXIT_PRED_RESID_FRAC` across both runs because, by default, a predicted exit can end scoring without a failure while the target is still in coverage.
7. Check the overhead model. The default, `ZERO`, charges no simulated time for policy computation.

| Check in `summary.csv` | Which tracking jobs enter the numerator |
|---|---|
| `DEADLINE_POSTPONED_FRAC` (`e` = 84) | Jobs whose effective deadline is later than their requested deadline. They can meet the effective deadline and miss the requested deadline. |
| `CANCEL_BEFORE_DEADLINE_FRAC` (`e` = 85) | Jobs canceled by the policy at or before their effective deadline. They drop out of the effective deadline-miss ratio. |
| `DEADLINE_NONIMPLICIT_FRAC` (`e` = 86) | An explicit L1 request gives release and deadline times. Count the job if its relative deadline (requested deadline minus requested release) differs from its requested revisit interval. That interval ends at the requested release and begins at the start or the first dwell of the track's last look before the request. The two differ only with a beam switch time above zero. A periodic request gives a period. Periodic jobs and jobs without an earlier look enter only the denominator. |

To rank requested deadline-miss ratios (`DEADLINE_MISS_REQ_FRAC`), keep the search, L1, F3 and discard requirements above. Of the three fractions, `CANCEL_BEFORE_DEADLINE_FRAC` and `DEADLINE_NONIMPLICIT_FRAC` must be defined and zero in both runs. A job canceled at or before its requested deadline drops out of this ratio as well. Postponed deadlines are allowed, because this ratio still tests the requested deadline.

Rejecting or dropping a track (F3) removes future jobs. A drop after the target had already failed for another reason does not count as F3, so also look for `TRACK_SHED` in `events.csv`, which a run writes at recording level `L1` or higher. A tracking look that expires at or before its deadline through `latest_start_us` drops out of the ratio. Either can hide late work. Even one discarded tracking look blocks both miss ratios. Compare `FAIL_FRAC` for all causes of target failure. `TSR_DL_FRAC` already counts F3 as a failure, but a discarded look can still hide a miss there.

### Where the static observation periods come from

The static request rule uses the range of the track's most recent updated estimate to choose a band in its class table, `[alg.edf.<class>]`. Each lower edge in `band_edges_m` has a period in `period_us` and a dwell count in `k`. An estimate on an edge uses the band beginning there.

A confirmed track acts like a recurring task with a band-dependent period and an implicit deadline. At confirmation, the first requested release normally falls one band period after the first dwell of the last look. Its requested deadline is one period later.

For later jobs the static rule gives the period and dwell count to the simulator, called the host. Under `DEFER-MINREV`, the next release is the latest of the preceding job's effective deadline, its finish and its start plus the minimum revisit interval. A late finish or a start less than one minimum revisit interval before the deadline delays the next release. Dispatchers using the same table can therefore produce different revisit intervals.

[Calibration](spec/15_experiment_protocol.md#inf-edfcal-v1) sets the band periods without a simulation. The design period $T_0$ (`target_period_us`) is the intended mean time between detections. If a look at the design point detects the design target with probability $P_j$, looks spaced by $T_0 P_j$ give one detection per $T_0$ on average.

The design point is each band's far edge, up to the shortest dwell's receive limit of 135,865.94 m in the supplied calibrations. Calibration computes the per-dwell signal-to-noise ratio (SNR) there for a 1 m² design radar cross section at broadside (perpendicular to the radar face). The look rule combines dwell returns or accepts a detection from any dwell. It determines $P_j$ together with the SNR, dwell count, fluctuation model and false-alarm probability. Let $T_{\min}$ be the larger of the table minimum (100 ms) and the minimum revisit interval (`radar.min_set_interval_us`, default 100 ms). The design period must be at least $T_{\min}$. The band period is

```math
T_j = \min\{T_0,\ \max\{T_{\min},\ 10\,\text{ms}\cdot\mathrm{round}(T_0 P_j / (10\,\text{ms}))\}\}.
```

The calculation rounds $T_0 P_j$ to the nearest 10 ms and keeps it between $T_{\min}$ and $T_0$. A weaker return can shorten the period. The intended detection interval assumes the antenna serves the requests on schedule.

The preset, scenario, look rule, fluctuation model, class, design cross section and design period are specified in [experiments/exp_cal/edfcal.toml](../experiments/exp_cal/edfcal.toml). If `world_scenario` names a resolved file from a run (`config.resolved.toml` or `scenario.resolved.toml`), calibration skips preset lookup because the file already contains the preset values. If the [dwell rule](#choosing-the-dwell-rule) is still unspecified after the table's `set` assignments, calibration uses `BLAIR` for a resolved file and `BY-RANGE` for an ordinary scenario.

| Table in `presets/` | Design period | Dwells per look | Where it is used |
|---|---:|---:|---|
| `std_edf_cal_ladder.toml` | 1 s | 2 | The 100-target load, overload and weighted load scenarios. Both PHAROS paper campaigns repeat its values for their four static policies. |
| `std_edf_cal_blair6.toml` | 1 s | 1 | The six single-target benchmark scenarios use it with the per-dwell `BLAIR-OR` look rule. |
| `std_edf_cal_ladder_t05.toml` | 0.5 s | 2 | Optional. No supplied scenario or campaign selects it. |
| `std_edf_cal_ladder_t2.toml` | 2 s | 2 | Optional. No supplied scenario or campaign selects it. |

The record `results/EXP-CAL/calibration_ladder.csv` gives a per-dwell SNR of 14.40 dB and $P_j = 0.8830$ for 100 to 120 km. Multiplying by the 1 s design period gives about 883,000 µs, rounded to 880,000 µs. For lower edges of 0, 20, 40, 60, 80, 100 and 120 km the table gives `period_us = [1000000, 1000000, 1000000, 990000, 970000, 880000, 760000]`. The last band starts at 120 km and keeps its 760,000 µs period even beyond 135.9 km. The table has no separate calibration there. Each `calibration_<name>.json` carries the SHA-256 hashes of its table, scenario and settings. [Calibration records](../results/EXP-CAL)

Run the calibration from a checkout with Python 3.11 or later. `Compare-Object` prints nothing when the supplied and regenerated ladder presets match. [Calibration program](../tools/exp/edf_calibrate.py)

```powershell
python -I -B tools/exp/edf_calibrate.py experiments/exp_cal/edfcal.toml --out out/cal
Compare-Object (Get-Content presets/std_edf_cal_ladder.toml) (Get-Content out/cal/presets/std_edf_cal_ladder.toml)
```

For a policy comparison, check the design point, the request rule and the load estimate.

- The calibrated periods assume the design cross section at broadside for every track, regardless of its actual cross section or direction. `SCN-ARC-SINGLE` and `SCN-DEMO-50AC` use their own single band with a 1 s period and two dwells.
- **Static+EDF**, **Static+WMDD**, **Static+TB** and **Static+HPEDF** can share one static revisit table to isolate dispatch. **VKB+EDF** and **WB+EDF** choose their own periods.
- To estimate load, `--validate` and **Estimated utilization** need each track class's static revisit table, even for adaptive policies. They read the scenario and its presets and ignore campaign-arm and `--set` table overrides. **Mean requested utilization** uses the requests made during the run and depends on their deadlines.

### What to report with a comparison

Report the scenario ID, target count, seed, run index values, plug-ins, variants and parameters, including the dwell rule and its active settings. Record the release tag or commit, executable hash and `registry.hash`. Give the declared search share and measured search occupancy, the three deadline checks, miss ratios for the effective and requested deadlines, counts of failed and evaluated targets, and the accuracy sample set.

For paired runs, give the difference, confidence-interval method and level, matched run count and number of targets retained for paired accuracy. Account for stopped or rejected runs and excluded targets.

## Changing the experiment

### Choosing the dwell rule

In **Setup**, choose the radar's dwell rule and timing settings. In a scenario file, select the rule with `MDL-RAD-DWELL-v1` in `[models]`. An ordinary scenario defaults to `"BY-RANGE"`. Under `[radar]`, `dwell_time_us` sets the shortest dwell (1,000 µs), `dwell_step_us` the increment (500 µs), `dwell_max_us` the longest (2,000 µs) and `dwell_margin_m` the allowance for motion and range error (5,000 m). Both `BY-RANGE` and the fixed-length variant `BLAIR` are standard. Changing an active reference setting from its default marks the run exploratory.

**To use one length**, add the following entries to the corresponding tables, creating each table only if absent. This example keeps a 2.5 ms dwell for every look.

```toml
[models]
MDL-RAD-DWELL-v1 = "BLAIR"

[radar]
dwell_time_us = 2500
```

With `BLAIR`, omit the step, maximum and margin. For a fixed 1 ms dwell as in Blair and Watson (1996), set `dwell_time_us = 1000`. To set `dwell_time_us` above 2,000 µs, either select `BLAIR` to use that length for every dwell or raise `dwell_max_us` to at least `dwell_time_us` under `BY-RANGE`. The shortest dwell must be at least 188 µs for a complete echo. Check the [search timing](#messages-and-troubleshooting) whenever you change it.

**Range limits.** Initial horizontal distance, arc and group slant ranges and declared cue distances can reach 500 km. The automatic `PD-LEVEL` cue distance is capped at 500 km with `BY-RANGE` and 200 km with `BLAIR`. The default longest dwell can receive a complete echo only out to about 285.8 km. The target must also be in view, have a clear line of sight and meet the cue condition before tracking starts. A target with its own `[[target]]` entry must enter [coverage](#glossary) during the run. It must also start there unless you set its `spawn_outside_ok` to `true`. A target may be in coverage yet return no detection.

### Choose a starting scenario

| File under `scenarios/` | What it exercises |
|---|---|
| `scn_arc_single.toml` | One target on an arc at a nominal slant range of 90 km, interrupted by two full turns. Tracking looks use two dwells and a 1 s period. Search is off. |
| `scn_blair_t1.toml` through `scn_blair_t6.toml` | Six single-target trajectories reconstructed from figures and a table in Blair and Watson (1996). Differences from the original trajectory files are unknown. All six share presets for geometry, radar rules and the static revisit table. |
| `scn_load_base.toml` | Group `ac` supplies 100 targets in the first 10 s of a 180 s run. Search requests 300 dwells of the shortest length, 1 ms, per 999,600 µs frame, about 30.012% of the beam time. |
| `scn_demo_50ac.toml` / `scn_overload_demo.toml` | Both use recording level `L3`. The first has 50 targets and 100 search dwells per second. The second has 300 targets and 600 search dwells per 999,600 µs frame. |
| `scn_load_w2.toml` | Two groups of 50 targets with different class weights for weighted dispatch. |

To change the target count, edit the group in a scenario copy under **Setup** → **Scenario** → **Targets** → **Target groups**, or override it by name with `--set`. To change search, set `models.MDL-RRM-SEARCH-v1` to `SCHEDULED` (`search.dwells_per_frame` jobs per `search.frame_us`), `RESERVED` (`search.block_us` per `search.block_period_us`) or `NONE`. Scenario cues start track initiation under all three.

For a [matched pair](#what-a-pair-of-runs-must-share), keep `run.master_seed` and `run.index` fixed. Change the run index for the next pair. Set [`$exe`](#the-command-line) first. These runs share the target count, random inputs and static revisit table. Separate output roots keep both.

```powershell
& $exe --run scenarios/scn_load_base.toml --set "target_group[ac].count=200" --seed 20270202 --run-index 3 --out out/edf200
& $exe --run scenarios/scn_load_base.toml --set "target_group[ac].count=200" --set "policy.plugins=['ALG-EDF-v1','ALG-DM-v1']" --seed 20270202 --run-index 3 --out out/dm200
```

### What a change does to the standing of a run

In the configuration schema, `layer` gives each key's role. `EXPERIMENT` and `SCENARIO` cover study variables such as policy, weight and target count. `USER-PREFERENCE` covers recording detail and `FILE-FORMAT` describes file structure. Changing a `REFERENCE` key, such as `radar.beam_switch_us`, from its applicable default can mark the run exploratory. [Configuration schema](../schemas/config.schema.toml)

An *exploratory* run can finish and be scored as usual. Disclose the settings or permissions that caused the mark. Find the reasons under **Run summary** → **Run identity and limitations**, in the manifest (`flags.exploratory`, `flags.exploratory_reasons`) or in parentheses after `Standard options only: no` in the model card.

For a run whose purpose is `VALIDATION` or `TEST`, a validation variant does not trigger the exploratory mark. The model card shows `Standard options only: yes` unless another reason applies.

| Reason | Meaning |
|---|---|
| `UNDOCUMENTED_BASIS` | A selected item has a `basis` other than `SOURCE` and lists no deviation or design decision. |
| `DEFERRED_ITEM` | The manifest includes a deferred item. |
| `UNKNOWN_KEYS_ALLOWED` | The run allows unknown keys. |
| `ORACLE` | The run allows access to privileged information. |
| `PLUGIN_LENIENT` | Plug-in errors receive lenient handling. |
| `EXPERIMENTAL_VARIANT` | A selected variant or parameter value is experimental. |
| `REFERENCE_CHANGED` | A `REFERENCE` key differs from its applicable default. |
| `VALIDATION_VARIANT` | A validation choice such as [`OWN-ECHO`](model_guide.md#own-echo) is used outside a `VALIDATION` or `TEST` scenario. |

If you repeat a run from its `scenario.resolved.toml`, keep the manifest of the first run. The second one omits reasons that come only from settings for generating targets, because that file holds the generated targets instead.

### Write a scenario file

1. Copy a scenario with suitable motion or choose **New from template...**. Give `meta.id` a distinct value such as `SCN-MY-T1`. After `SCN-`, use groups of uppercase letters or digits separated by single hyphens. Save as UTF-8 TOML without a byte-order mark.
2. Set `meta.kind = "SCENARIO"`, format version and presets. PHAROS uses defaults for missing values. It applies presets in list order, then scenario settings, campaign overrides and command-line overrides. Later values take precedence: tables merge by key and arrays replace earlier arrays. PHAROS searches `presets` beside the scenario file and beside `bin`. A source build refreshes the copy beside `bin` in `win-release`, so rebuild after adding a repository preset.
3. Set `run.end_us` and `run.master_seed`. Select models under `[models]` and plug-ins under `[policy]`. The example below uses recording level `L2` for replay.
4. Use `[[target]]` for a named trajectory (`BLAIR-PRESET`, `AIRCRAFT-ARC` or `AIRCRAFT-SEGMENTS`), or `[[target_group]]` for a group. `--set` edits existing named entries. The `DECLARED` cue range rule uses a stated range. The default `PD-LEVEL` derives one from a detection-probability threshold.
5. Validate before running. For a generated group, inspect the resolved scenario for the run index you used.

Save as `scenarios/my_t1.toml`. The presets select flat-earth geometry without earth blockage, the per-dwell `BLAIR-OR` look rule and the static revisit table. `preset = "T1"` selects the trajectory. Set `purpose = "VALIDATION"` for these validation-only geometry and detection choices. The default purpose, `EXPERIMENT`, marks them exploratory (`VALIDATION_VARIANT`).

```toml
[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-MY-T1"
title = "Single target with recorded looks"
purpose = "VALIDATION"
presets = ["blair96_geometry", "blair96_radar", "std_edf_cal_blair6"]

[run]
master_seed = 1996
end_us = 165_000_000

[models]
MDL-TGT-BLAIR6-v1 = "RECON-FIG"
MDL-RRM-SEARCH-v1 = "NONE"

[policy]
plugins = ["ALG-EDF-v1"]

[logging]
level = "L2"

[[target]]
name = "t"
kind = "BLAIR-PRESET"
preset = "T1"
spawn_us = 0
cue_range_rule = "DECLARED"
cue_range_m = 200_000.0
```

```powershell
& $exe --validate scenarios/my_t1.toml
& $exe --run scenarios/my_t1.toml --out out/my_t1
```

The [configuration schema](../schemas/config.schema.toml) lists each allowed key, its type, the files that accept it, and any default or bounds. For complete examples, open the [scenarios](../scenarios) and [presets](../presets).

<a name="track-classes-and-the-static-request-table"></a>

### Track classes and the static revisit table

A group selects its track class with `target_group.track_class` (default `aircraft`). In a new `[track_class.<class>]`, use `inherit = "aircraft"` to take the parent's settings unless overridden. When neither declared nor inherited, `weight` defaults to 1.0 and `dwells` to 1. When the policy leaves the count unspecified (`k = 0`), the host uses `dwells` for that tracking look.

Without inheritance a new class must supply seven tracker motion settings: `v_min_mps`, `v_max_mps`, `a_lat_max_mps2`, `a_lon_max_mps2`, `cv_sigma_frac`, `man_sigma_frac` and `omega_tau_s`. Each missing key produces `CFG_REQUIRED`.

The static rule requires a separate `[alg.edf.<class>]` table for each track class. In `scn_load_w2.toml`, `aircraft_w10` inherits two dwells from `aircraft` and sets its weight to 10.0. Its table repeats the parent's, so both classes request the same period and dwell count at a given range. A dispatcher that uses the weights can still prefer one class.

Give each table 1 to 16 increasing lower edges, starting at 0 m. Each band needs a period (100,000 to 10,000,000 µs) and 1 to 5 dwells. Every period must also be at least `radar.min_set_interval_us`, even for bands no target reaches. A band can request a different count from the class default unless the scenario withholds `K`. In that case every band's `k` must match its class's `dwells`.

### Select a policy

Choose components under **Scheduling policy** or list their IDs in `policy.plugins`. `policy.name` is a free label. Exactly one component owns L1, and at most one owns each other layer.

By default, a policy can vary the dwell count (`K`), drop an admitted track (`SHED`) and refuse admission (`REJECT`). To restrict these actions, set `radar_control.policy_may_change` to the list you want to allow. For example, `["SHED", "REJECT"]` fixes the dwell count at the class value. An empty list (`[]`) forbids all three. In **Policy permissions**, **Add required permissions** restores the actions a selected component needs.

| Selection or plug-in ID | Layer | What it selects | Source |
|---|---|---|---|
| **Non-preemptive EDF (built-in)** | L2 default | The eligible job with the earliest effective deadline runs first. Ties are broken by effective release and job ID. | Jeffay, Stanat and Martel (1991) |
| `ALG-EDF-v1` | L1 | **Static revisit table** selects period and dwell count by class and range band. | PHAROS calibrated presets |
| `ALG-VKB-v1` | L1 | **Van Keuk–Blackman revisit rule** uses predicted uncertainty relative to beamwidth. | van Keuk and Blackman (1993) |
| `ALG-WB-v1` | L1 | **Watson–Blair revisit rule** compares predicted position uncertainty with a measurement-based threshold. | Watson and Blair (1994) |
| `ALG-DM-v1` | L2 | **Non-preemptive DM** favors the shortest relative deadline (from requested release to effective deadline). | Leung and Whitehead (1982) |
| `ALG-WEDD-v1` | L2 | **Weighted earliest due date (WEDD)** weights the time remaining to a deadline. | Kanet and Li (2004) |
| `ALG-WMDD-v1` | L2 | **Weighted modified due date (WMDD)** uses weight, job cost and time remaining. | Kanet and Li (2004), Jeong et al. (2023) |
| `ALG-TB-v1` | L2 | **Time-balance selection rule** chooses by priority level and then accumulated time balance. | Çayır and Candan (2018) |
| `ALG-HPEDF-v1` | L2 | **HiPrEDF composite-rank selection rule** combines deadline rank and job-type priority rank among eligible jobs. | Li et al. (2020) |
| `ALG-EXT-CLASSFP-v1` | L2 | The job with the highest class weight runs first. The host breaks ties. | PHAROS class-weight example |
| `ALG-MWMR-v1` | L1 and L2 | **Maneuver-state revisit and priority dispatch** uses the estimated maneuver state. Its sole variant, `DOC`, marks the run `EXPERIMENTAL_VARIANT`. | MathWorks managed-radar example |

For **Static+EDF**, use `["ALG-EDF-v1"]`. Add `ALG-DM-v1` or `ALG-WMDD-v1` to change dispatch. `["ALG-VKB-v1"]` combines adaptive requests with EDF. `["ALG-WB-v1", "ALG-TB-v1"]` pairs WB requests with time-balance dispatch.

With equal weights WEDD follows EDF. Equal relative deadlines tie under DM, so the host orders jobs by absolute deadline. Dispatchers can make the same choices throughout a small run.

No supplied component owns L3. Deferred entries in `--list models` cannot be selected. [Policy rules](policy_guide.md#the-policies-in-the-tree) · [Write a policy](policy_guide.md)

## Campaigns

### Define cells and repetitions

A campaign repeats each configuration, or *cell*, using one seed. Cells start at the same run index, so corresponding runs can be paired. Set `meta.kind = "CAMPAIGN"` and `meta.format_version = "1.0"`.

| Entry | Purpose |
|---|---|
| `[campaign]` | Set `id`, `base` (path to the base scenario, relative to the campaign file), `master_seed` and `cell_kind`. `run_index_base` sets the first run index and `set` gives shared overrides. `arm_role = "POLICY"` enables fairness checks across policy arms. |
| `[[axis]]` | Use `key` and `values` for one input, or `keys` and rows of values for inputs that vary together. Each combination of axis values forms one cell per arm, or one cell if no arms are specified. |
| `[[arm]]` | Name an alternative with `name` and specify its settings with `set`. |
| `[[exclude]]` | In `match`, each `{ key = ..., value = ... }` compares an axis key with a value, or `arm` with an arm name. A cell matching all entries stays in the record and skips execution. |
| `[[pair]]` | Set the `hypothesis`, `base` arm, candidate `arms` and `metrics`. Empty `arms` selects all other arms. |

At the same position on every axis, `POLICY` arms may choose different dwell counts through `track_class.<class>.dwells`. They must share all other class settings and the same `radar_control.policy_may_change` list. [Policy settings checked across arms](policy_guide.md#pair-the-runs)

Within a cell, each key can be set only once. If one entry renames a target or target group, the cell cannot set any other key of that element.

A cell of type `LOOK` estimates metrics from a fixed number of runs (`evaluation.stat.runs_look_metric`, default 50). A `DECISION` cell tests the failure fraction against a limit after `evaluation.stat.runs_stage1` runs (default 200). With default two-stage sampling, an undecided cell extends once to `evaluation.stat.runs_total_stage2` runs (default 1,000 total). [How to read the decision](#read-or-resume-a-campaign)

In stage one, the first `logging.detail_runs_per_cell` runs (default two) use recording level `L3`. The rest use the base recording level, usually `L1`.

| Supplied campaign | Design |
|---|---|
| [blair96_all.toml](../campaigns/blair96_all.toml) | Six `DECISION` cells. Each pairs one benchmark trajectory with its end time. |
| [exp_alg_ladder_paper.toml](../campaigns/exp_alg_ladder_paper.toml) and [exp_alg_sched_paper.toml](../campaigns/exp_alg_sched_paper.toml) | Each has 30 `LOOK` cells and 30 runs per cell. They share the policy and target-count grid but differ in search. Both select `BLAIR`, which keeps every dwell at 1 ms as in the paper. |
| [exp_load_ladder.toml](../campaigns/exp_load_ladder.toml) | Three arms × three search loads × ten target counts give 90 `DECISION` cells. |
| [perf_reference.toml](../campaigns/perf_reference.toml) | The performance reference has 90 `LOOK` cells and 10 runs per cell. |

### Read or resume a campaign

1. `--validate` lists each cell's configuration hash, load estimate, [exploratory reasons](#what-a-change-does-to-the-standing-of-a-run) and findings. Excluded cells and cells with errors show `-` for both load and reasons. A valid cell without a load estimate still shows its reasons. Launch with `--campaign` and `--out`.
2. In the campaign folder, `<output root>/<campaign_id>/`, `README.txt` explains the columns and `campaign_manifest.json` records the design, run outcomes and table checksums. For the cause of a rejected or stopped run, read `validation` or `run.stop` in `c<cell>/r<run_index>/manifest.json`.
3. Resume with the same command and output root. PHAROS checks that configuration, seed, run index, executable and registry still match. It reuses completed and rejected runs and retries `ABORT_IO` and `ABORT_USER`. For `ABORT_RESOURCE`, it retries environmental stops such as `MEMORY`. Use `--rerun-aborted` for deterministic stops, including `ABORT_PLUGIN` and `ABORT_NUMERIC`.

| Campaign table | What it tells you |
|---|---|
| `batch_runs.csv` | One run-level metric or count per row. Locate the run folder with `cell` and `run`. Check `status` and `result_hash16` against the status and first 16 hash digits in `DONE`. |
| `batch_cells.csv` | Estimates, decisions, intervals, counts, stage, exploratory status and `search_share_low`. `ci_method` names the [method of the interval](spec/11_evaluation_metrics.md#evl-methods). `NONE` means that the row has no interval, for example because a quantile has too few values. |
| `batch_pairs.csv` | `diff` subtracts the baseline (`cell_b`) from the candidate (`cell_a`), as the GUI subtracts baseline A from candidate B. `n_common` counts matched successful stage-one runs. For accuracy, `n_surv` counts target pairs retained across those runs. Check `n_abort`, `comparable` and the interval. For `comparable` = 0, see the reasons at the end of `README.txt`. |
| `batch_capacity.csv` | Tested loads, such as target counts, with capacity estimates, grid limits and the cell's `search_share_low` flag at each load. Files from v1.0.0 and v1.0.1 lack this flag. For them, look up `cell` in `batch_cells.csv`. |
| `batch_timeseries.csv` | Grid RMSE and contributing runs by time since coverage entry for qualifying single-target cells. |

For a positive declared search share, `search_share_low` flags a cell if search and reserved occupancy are both defined and their sum is below 99% of that share. For the [comparison rules](#what-a-pair-of-runs-must-share), use the cell estimates over all stages. Discarded tracking looks are averaged per successful run. A flag on either cell of a pair sets `comparable` to false. A capacity can still include a flagged load, even one marked `PASS`. Compare capacities only if neither arm has a flag at any load used to establish them.

For `DECISION` cells, `batch_cells.csv` tests overall failure (`e` = 1) and position-error loss (`e` = 3). Its `ALL` and `CLASS:<class>` rows give `PASS` if the interval's upper bound is at or below `evaluation.cap.f_max` (default 0.04), `FAIL` if the lower bound exceeds it, and `UNDECIDED` otherwise. The estimate uses successful runs. Deterministic stops count as failures for the upper bound and successes for the lower. A rejected run makes the cell's decision rows `INVALID`. Read `n_abort` and `n_rejected`.

The `PER_CLASS_MAX` row has no interval. Unless the cell is `INVALID`, this row gives `FAIL` if any class fails, `PASS` if all pass and `UNDECIDED` otherwise, including when no class row exists. With the default `POOLED` criterion, only `ALL` for `e` = 1 controls extension to stage two.

### Reproduce the paper tables

The PHAROS paper reports [two campaigns](spec/15_experiment_protocol.md#1537a-reduced-paper-campaigns). `EXP-ALG-LADDER-PAPER` disables search and `EXP-ALG-SCHED-PAPER` schedules it. Each crosses six policies with 100, 200, 300, 400 and 500 targets. With seed `20270601` and run index values 0–29, each campaign has 900 runs, 1,800 in total. Four policies share the static revisit table. **VKB+EDF** and **WB+EDF** set their own periods. The arm `Static-EDF` appears as **Static+EDF** in the paper. [Paper citation](../README.md#citation)

The [v1.0.0 paper archive](../results/EXP-PAPER) holds the derived tables, `exclusions.csv` (eligibility), `files.csv` (inventory) and `provenance.txt` (source, executable and checksums). Follow the [reproduction instructions](../README.md#reproduce-the-paper-results) to run and audit both campaigns. Choose the reference table for your release.

- **v1.0.0 and v1.0.1** — Compare full result hashes with [`run_hashes.csv`](../results/EXP-PAPER/run_hashes.csv).
- **v1.1.0 and later** — Compare the first 16 hex digits of the `truth`, `timeline`, `meas` and `track` digests with [`stream_hashes.csv`](../results/EXP-PAPER/stream_hashes.csv). The spot check also reports full hash matches. A partial update can change [`NIS_MEAN`](spec/11_evaluation_metrics.md#eq-11-021) in `eval`, which contributes to the full hash. The derived tables keep their estimates, but some [confidence limits](spec/11_evaluation_metrics.md#eq-11-058) differ.

## Determinism and reproducibility

Repeating a completed run with the same platform, build, resolved inputs, seed and run index reproduces its result hash. Pacing, recording level and campaign worker count do not affect it. The GUI and command line share the run function, integer-microsecond clock and random draws keyed by purpose, entity and sample index.

To repeat a run, pass its `config.resolved.toml` to `--run` with a new output root. The file holds the settings, seed and run index. For example, this command repeats the single run shown under [The command line](#the-command-line). Then compare `result_hash` in the two `DONE` files.

```powershell
& $exe --run out/first/SCN-BLAIR-T1/s1996-r00000/config.resolved.toml --out out/repeat
```

**Reusing v1.0.1 inputs.** When you run `config.resolved.toml` (`CONFIG`) or `scenario.resolved.toml` (`FULL`) without a dwell selector in any input or override, PHAROS uses `BLAIR` and the file's own `radar.dwell_time_us`. Both resolved outputs record the chosen rule. The setup page leaves the files of a run as they are and saves your changes as a copy, which also names `BLAIR`. This copy is an ordinary scenario. It names no presets, because the resolved file already holds their values, and its targets are checked like targets written by hand, so each of them must enter the coverage. Replay uses the same fixed length for a v1.0.1 `looks.csv` without `dwell_us`.

An ordinary scenario without a dwell selector uses `BY-RANGE`. Results can differ through coverage, cues, target draws or a longer look, even one still waiting at run end. The configuration hash differs from v1.0.1 even when the result hash matches. The resolved settings add `MDL-RAD-DWELL-v1` with `radar.dwell_step_us`, `radar.dwell_max_us` and `radar.dwell_margin_m`, and `MDL-RAD-MULTITGT-v1` (default `SUPERPOSE-ALL`). They omit `MDL-RRM-OVERLOAD-v1` and `MDL-RRM-RELOOK-v1`. If the scenario omits [`radar_control.policy_may_change`](#select-a-policy), the default changes from `[]` to `["K", "SHED", "REJECT"]`. Explicit lists stay unchanged. A scenario that combines `IPDA-PDA` with `BLAIR-OR` allows at most one dwell per look. Without the list it now needs `radar.max_dwells_per_look = 1`, because a policy could request more. Start a new campaign in a fresh output folder if its configuration, registry or executable differs.

Do not compare [`NIS_MEAN`](spec/11_evaluation_metrics.md#eq-11-021) from v1.0.0 or v1.0.1 with values from later releases. Those two versions divide the statistic for all three measurement components by the number of components each update used. Later releases compute the statistic using only the components used in that update.

The hash prefixes below use the *reference build*, the v1.1.0 Windows x64 Release build compiled with MSVC 19.44.35228. Across machines or compilers, compare full hashes for identical inputs. They can differ. In `manifest.json`, `build` records the compiler and options.

| Manifest field or completion checksum | What it identifies |
|---|---|
| `results.streams` | Five ordered streams, `truth` (target world), `timeline` (schedule), `meas` (measurements), `track` (tracking) and `eval` (evaluation). Each has a format version, record count and SHA-256 digest of a versioned header and length-framed records in production order. |
| `results.result_hash` | SHA-256 of the five raw digests concatenated in stream order. `results.result_hash16` and CSV `result_hash16` give the first 16 hex digits. |
| `registry.hash` | SHA-256 of the parsed registry TOML, keyed by path and canonically serialized. Formatting and comments do not affect it. |
| `config` | Configuration hashes (`hash`, `hash_cell`, `hash_result_keys`), resolved-world hash `hash_scenario`, resolved settings and the SHA-256 of each input file under `files`. |
| `scenario` | Load estimate, generation statistics for each group and the extent of the target trajectories in range, bearing and elevation (`truth_envelope`). |
| `build.exe_sha256` and `tool.code` | Executable identity and source revision. |
| `manifest_sha256` in `DONE` | Hash of the `manifest.json` bytes. The manifest's `manifest_digest` hashes its canonical form excluding `env` and `manifest_digest`. |

If hashes differ, check status, build, registry and resolved inputs, then compare stream digests. A different truth digest means a different target world. With matching truth digests, a change in dispatch can still change the schedule and measurements.

For a self-check, use the default seed and run index 0. Compare the first 16 hex digits of `result_hash` in `DONE` with the test suite's prefix.

| Scenario | Seed | Expected prefix |
|---|---:|---|
| `scn_blair_t1.toml` | 1996 | `9acb09f497ca5bad` |
| `scn_arc_single.toml` | 1101 | `dbdeb92af3d397b2` |
| `scn_load_base.toml` | 20270202 | `e991d4614b409021` |

For the T1 example, inspect the stream digests and compare the hash of `manifest.json` with `manifest_sha256` in `DONE`.

```powershell
$run = "out/first/SCN-BLAIR-T1/s1996-r00000"
$manifest = Get-Content -Raw "$run/manifest.json" | ConvertFrom-Json
$manifest.results.streams | ConvertTo-Json
Get-Content "$run/DONE"
(Get-FileHash -Algorithm SHA256 "$run/manifest.json").Hash.ToLowerInvariant()
```

*Rerun requirements*

- *Package.* The binary package runs scenarios, campaigns and built-in verification. It skips golden hash checks because their reference files are absent.
- *Checkout.* Table calibration needs the source tree and Python. A spot check of the paper runs also needs a PHAROS executable.
- *Build.* Compile the source to run the unit tests.
- *MATLAB.* `tools/exp/tracker_replay.m` replays extracted measurements through a stock tracking filter in MATLAB R2026b with the Sensor Fusion and Tracking Toolbox.
- *Recorded.* `tests/unit/radar/tv_rad_matlab_data.hpp` contains MATLAB detection probabilities for direct comparison.

In `results/VALIDATION`, measured results are archived v1.0.0 records. `unit_tests.txt`, `verify_vectors.txt`, `ctest_summary.txt` and `paper_rehash.txt` contain v1.1.0 output. [Validation records](../results/VALIDATION) · [Validation and verification report](validation.md#summary-of-the-checks)

## Messages and troubleshooting

**Input checks** and `--validate` check inputs in four stages. S0 reads TOML, S1 checks types and scope, S2 checks combinations and S3 checks the generated world and demand. A command-line finding reads `<class> <rule> <source> <key> = <value>: <text>`. The [source](spec/10_scenarios.md#1053-message-format) names where the finding comes from, for example `file:line:column`, `--set#1`, `campaign:c0`, `registry` or a target and time. Look up input errors (class `E-CFG`) by rule and warnings by class in the table below.

For example, `scenarios/scn_load_base.toml` produces `W-MINSEP SCN_MINSEP target[ac-7]#65543@145550000 target[ac-7] = -: minimum separation (ONE-WAY) violated with target id 65536`. This identifies the two targets and the time, 145.55 s.

If an exception interrupts S3, `--validate` reports an `E-CFG` error for the affected cell, keeps earlier findings and checks the remaining campaign cells. The final line, `summary cells=<n> errors=<n> warnings=<n>`, gives the totals. The command returns exit code 2 if any check failed.

For a stopped run, `--run` prints the status, the simulated time in microseconds, the rule with its message and the run folder on standard error. The manifest records the details in `run.stop`. If publication itself fails, the console identifies the working folder. `ABORT_PLUGIN` identifies a policy error, `ABORT_NUMERIC` a numerical error, `ABORT_RESOURCE` a resource or engine failure, `ABORT_IO` a file error, and `ABORT_USER` a user stop.

| Symptom or message | What to check |
|---|---|
| **Start run** unavailable | Read **Experiment overview** and **Input checks**. Finish pending edits and save. **Start run B** needs a validated policy change. |
| `CFG_TOML_SYNTAX`, `CFG_BOM`, `CFG_TYPE`, `CFG_RANGE` | Check file position, UTF-8 encoding, type, unit and bounds. Quote string or array arguments to `--set`. |
| `CFG_UNKNOWN_KEY`, `CFG_SECTION_NOT_ALLOWED`, `W-CFGINACTIVE` | Check the key's spelling and where the schema allows it (file or override). An inactive key is known but unused by the selected model. |
| `CFG_PRESET_NOT_FOUND` or `CFG_PRESET_AMBIGUOUS` | Check `meta.presets` against both preset folders. If a file exists in both, their bytes must match. |
| `CFG_PLUGIN`, `CFG_COMBINATION`, `CFG_FAIRNESS` | Check `--list plugins`, policy layers, parameters, permissions and differences between arms. |
| `CFG_SEARCH_GRID` or `W-HIGHLOAD` | For scheduled search, `search.frame_us` divided by `search.dwells_per_frame` must be an integer in microseconds greater than `radar.dwell_time_us` plus `radar.beam_switch_us`. For reserved search, `search.block_us` and `search.block_period_us` must be multiples of the shortest dwell (`radar.dwell_time_us`), and the block must be shorter than its period. A valid search grid can still leave a tracking job unserved. A look can start only if it can finish by the next reserved block or run end, whichever comes first. For example, 2 ms blocks every 3 ms leave 1 ms gaps, too short for even one 1.5 ms dwell. `W-HIGHLOAD` indicates a peak load of at least 100%. Check measured occupancy. |
| `W-NOCUE` or visible target without a track | Check cue range and time in coverage. A target can appear in **Analyst view** before initiation. |
| `W-MINSEP` | Inspect both targets at the reported time and check the scenario's minimum separation rule. |
| `CLI_NOT_APPLICABLE`, `CLI_REQUIRED`, `OUTPUT_EXISTS` | Check options and `--out`. To keep a prior single run, choose another output root. |
| `E-IO OUTPUT_CREATE` | If another PHAROS program is writing this run or campaign, wait for it to finish or choose another output folder. For other lock failures, check write permissions. PHAROS reuses an empty `.lock` file left after a power failure and leaves a file with contents untouched. |
| `RESUME_MISMATCH` | Check the cell configuration, seed, run index, executable and registry. Use the original combination to resume or a fresh output root for a changed experiment. |
| Partial report, replay refused or pair unavailable | Open the individual run folder. Check `DONE`, manifest checksum, status, recording level and files. If the saved settings or targets fail the checks of this version, the replay message explains the first error. Pair two `OK` runs with the same scenario ID, seed and run index. |
| Empty metric, gaps or disappearing track | Check viewpoint, filters, recording level, sample count and scoring cutoff. Inspect `tracks.csv`, target outcome and live-history notice. |
| Requested speed exceeds actual speed | Even at **Maximum**, simulation and recording take wall-clock time. Compare runs in simulated time. |

## Glossary

| Term | Meaning in PHAROS |
|---|---|
| Admission | Deciding whether a confirmed track receives service. Shedding ends service. |
| Arm | A named alternative in a campaign, such as a policy. |
| Association | Matching a detection to a track. The evaluator separately matches tracks to targets. |
| Baseline A / candidate B | The two runs in a GUI comparison. Differences are B minus A. |
| Beam time | The antenna's time, shared by search and tracking. |
| Beam timeline | Job execution plotted against simulated time. |
| Bearing | Horizontal angle from the direction the radar face points. |
| Campaign | Repeated runs across a grid of settings, with statistics across runs. |
| Cell | One combination of arm and axis settings in a campaign. |
| Censored | Scoring ended without failure, possibly on a predicted coverage exit. The target counts as evaluated. |
| Confirmation | Acceptance of a tentative track for continued tracking. |
| Coverage | Region within the field of view and line of sight where a full echo fits. Potential coverage uses the longest dwell. Echoes use the actual look's dwell length. |
| Cue | A scenario's first measurement of a target. It stands in for a search detection and starts track initiation. |
| Deadline | Time by which a job should finish. The effective deadline includes any adjustment to the requested deadline and determines the main miss ratio. |
| Detection | A measurement available for association with a track. |
| Dispatch | Choosing an eligible job when the antenna is free. |
| Dwell | One pulse and its listening time. The [radar](#choosing-the-dwell-rule) selects one length for all dwells of a look. |
| Elevation | Angle to the target above the local horizontal. |
| Evaluated target | A failed or censored target in the failure-fraction denominator. |
| Excluded | Omitted from scoring for a recorded eligibility reason. |
| Exploratory run | A run flagged in its manifest because it uses settings or permissions to disclose with the result. |
| Exposure | Time over which a target is eligible for scoring. |
| Failure cause | First failure, classified as `F0`, `F1`, `F2A`, `F2B` or `F3`. [Target loss and accuracy](#target-loss-and-accuracy) |
| GOSPA | Generalized optimal subpattern assignment. Error across a set of tracks, including missed targets and false tracks. |
| Ground range | Horizontal distance to a target's projection on the ground plane. |
| Host | Simulator side of the plug-in interface. It sets periodic releases and supplies EDF dispatch if no component owns L2. |
| Job | A request for beam time with a release, deadline and cost. |
| L1, L2, L3 (policy layers) | Observation requests, job dispatch, and admission and resources, respectively. |
| `L0` to `L3` (recording levels) | `L0` saves outcomes, `L1` adds tracks and events, `L2` enables replay, and `L3` adds dwell, detection and update records. |
| Lateness | Finish time minus effective deadline. Positive lateness means a miss. |
| Look | One observation job on the antenna, including switching and dwells. |
| Manifest | `manifest.json` records inputs, models, provenance, warnings and file checksums. |
| Model card | `model_card.md` describes a run's models and settings. |
| Non-preemptive | A running job holds the antenna until it finishes. |
| Occupancy | Fraction of simulated time spent on an activity. |
| Policy, component, plug-in | A policy combines components. A plug-in implements one or more policy layers. |
| Preset | Named settings applied in the order the scenario lists them. |
| Primary track | The confirmed track used to score a target. |
| Radar cross section (RCS) | Effective reflecting area that characterizes a target's radar return. |
| Registry | Model and policy definitions, parameters and variants embedded in the executable. |
| Release | Time a job becomes eligible. The effective release includes any adjustment to the requested release. |
| Replay | Playback of saved observations and jobs on their original time axis. |
| Requested utilization | Demand estimated from tracking deadlines and the declared search share. |
| Result hash | Digest of five ordered record streams. [Determinism and reproducibility](#determinism-and-reproducibility) |
| Revisit | A further look at the same track. The realized interval is measured between look starts. |
| RMSE | Root mean square error. Position RMSE is in meters. |
| Run | One simulation with a resolved scenario, policy, seed and run index. |
| Run index | Selects random inputs together with the seed. Keep both fixed for paired policies. |
| Scenario | Target world and settings of an experiment. |
| Search | Scheduled jobs or reserved blocks that take beam time. Cues stand in for search detections. |
| Seed | Input to the random streams, used together with the run index. |
| Signal-to-noise ratio (SNR) | Signal strength relative to noise, expressed in decibels in the calibration data. |
| Slack | Time to the deadline less the job's remaining execution time. |
| Slant range | Straight-line distance from radar to target. |
| Static revisit table | Requested periods and dwell counts by track class and estimated-range band, stored in `[alg.edf.<class>]`. |
| Target | An entity with a simulated trajectory, whether tracked or untracked. |
| Track | Estimate of a target's position and motion, updated by observations and predicted between them. |
| Track class | Named track properties, including weight and dwell count. |
| Track initiation | Establishing a tentative track from a cue and follow-up looks. |
| Truth | Simulated target states used to evaluate tracking. |
| Truth digest | Hash of the ordered stream of simulated target states. |
| Variant | One form of a model or algorithm, such as `SCHEDULED` for search. |

## Sources

Blair and Watson supply the default shortest dwell and the benchmark trajectory figures and table. The other papers describe scheduling rules.

- W. D. Blair and G. A. Watson (1996). *Benchmark Problem for Radar Resource Allocation and Tracking Maneuvering Targets in the Presence of ECM*.
- K. Jeffay, D. F. Stanat and C. U. Martel (1991). *On Non-Preemptive Scheduling of Periodic and Sporadic Tasks*.
- J. Y.-T. Leung and J. Whitehead (1982). *On the Complexity of Fixed-Priority Scheduling of Periodic, Real-Time Tasks*.
- G. van Keuk and S. S. Blackman (1993). *On Phased-Array Radar Tracking and Parameter Control*.
- G. A. Watson and W. D. Blair (1994). *Tracking Performance of a Phased Array Radar with Revisit Time Controlled Using the IMM Algorithm*.
- J. J. Kanet and X. Li (2004). *A Weighted Modified Due Date Rule for Sequencing to Minimize Weighted Tardiness*.
- N.-H. Jeong, M. Kim, J.-H. Choi and K.-T. Kim (2023). *Beam Scheduling of Maritime Multifunctional Radar Based on Binary Integration*.
- Ö. Çayır and Ç. Candan (2018). *Performance Improvement of Time-Balance Radar Schedulers Through Decision Policies*.
- B. Li, L. Tian, D. Chen and Y. Han (2020). *A Task Scheduling Algorithm for Phased-Array Radar Based on Dynamic Three-Way Decision*.
