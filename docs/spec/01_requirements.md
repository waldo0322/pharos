<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 01 Requirements

Describes PHAROS v1.1.0.

How does a scheduling policy affect tracking when many targets share one radar antenna? The order in which the radar observes its targets can change where it points the beam and which targets it loses.

This chapter explains which policies PHAROS can compare, what the comparison assumes, what PHAROS promises and how to check it.

| What you want to know | Section |
|---|---|
| How do I check a promise? | [Chapter conventions](#10-chapter-conventions) |
| Does PHAROS fit my research question? | [Purpose](#111-purpose) and [exclusions](#115-exclusions) |
| Which assumptions affect the load and the observations? | [Default assumptions](#118-default-assumptions-that-affect-results) |
| What does each task require and deliver? | [Use cases](#12-use-cases-ucs) and [traceability](#1211-use-case-traceability) |
| What must PHAROS do? | [System-level functional requirements](#13-system-level-functional-requirements) |
| What can I reproduce, and under what conditions? | [Nonfunctional requirements](#14-nonfunctional-requirements) |
| Where can I find a system test or test vector? | [Acceptance and traceability](#15-acceptance-and-traceability) |

## 1.0 Chapter conventions

### 1.0.1 Requirement hierarchy

A use case (`UC-nn`) names a task and the result its user needs. A system requirement (`REQ-SYS-nnn`) states what PHAROS shall do to deliver it. Each module's chapter specifies its part.

In a [requirement table](00_document_guide.md#062-requirement-format), **Acceptance** gives the condition to check. **Test** identifies the public test or states that none checks the condition.

### 1.0.2 The Related field

Links within each requirement row take the place of a separate Related field.

### 1.0.3 Requirement quality

The sentence with [shall](00_document_guide.md#05-normative-wording) states the obligation.

### 1.0.4 Symbols

The only equation in this chapter, [EQ-01-004](#eq-01-004), defines the symbols it uses to estimate the observation rate. The [evidence tags](00_document_guide.md#010-evidence-tags-and-evidence-types) [A], [D] and [P] mark design assumptions, derived or tested results and support from a primary source. A `PRM` number names a deviation from a source or a choice the source leaves open.

## 1.1 Purpose, boundary, and exclusions

### 1.1.1 Purpose

From the scheduler's point of view, jobs share the antenna as they would a single processor. One observation, or *look*, is **one non-preemptive job**. A look holds the antenna for one or more transmit-and-receive intervals called *dwells*. The time it holds the antenna is its *beam time*.

A target's first position report, its *cue*, starts a *track*, the radar's estimate of the target's position and motion. Detections in the first looks confirm the track. The radar then needs repeated looks to keep the estimate current. If the target moves farther than predicted while a job waits, the beam may point away from it and the track may receive no detection. Repeated *missed detections* can end the track.

An updated estimate can change the next request, so PHAROS simulates the whole loop from scheduling through observation and tracking to the next decision. It scores the estimates against the simulated target states, or *truth*. The master seed and run index select the [random streams](03_execution_semantics.md#36-purpose-codes-and-crn-keys) for a trial.

The [policy interface](../policy_guide.md#the-model-in-scheduling-terms) separates three kinds of scheduling decisions into layers so that you can vary one at a time.

| Your question | Does PHAROS fit? |
|---|---|
| Which waiting job should the antenna serve next? | Yes. Layer L2 chooses among the jobs eligible to start. |
| When should the radar observe a target, how many dwells should it use and what should it do after a missed detection? | Yes. The layer L1 request rule sets a period or an explicit release and deadline. It also chooses the dwell count and decides whether and when to retry. |
| Which tracks should get service when there is too little beam time for all of them? | Yes. Layer L3 decides which confirmed tracks to admit for service and when to drop an admitted track. |
| How much does search limit tracking? | Yes, through the beam time it takes. Search finds no targets in PHAROS, so a run does not show how delaying search affects the discovery of targets. |
| Can a policy guarantee that every job meets its deadline? | Not by itself. PHAROS reports deadline misses. A guarantee requires the policy author's schedulability analysis. |
| How would preemption, deliberate idling with eligible work, execution-time overruns or several antennas change the result? | No. PHAROS [does not model](../model_guide.md#not-modeled) these cases. |
| How often would a real radar lose a target? | No. PHAROS cannot predict that rate. The [checks](../validation.md#what-this-report-shows) support comparisons under the modeled conditions, with no outside reference for the whole loop. |

The [default assumptions](#118-default-assumptions-that-affect-results) determine how much beam time a policy needs and what it can learn from a look.

### 1.1.2 Stakeholders

| Who uses PHAROS | What they need | Use case |
|---|---|---|
| Experimenter | Follow an experiment, replay an observation or compare two recordings. | [UC-01](#uc-01), [UC-07](#uc-07), [UC-08](#uc-08) |
| Real-time researcher | Compare policies over repeated trials at different loads. | [UC-02](#uc-02), [UC-09](#uc-09) |
| Policy author | Add a scheduling rule through the public interface. | [UC-03](#uc-03) |
| Reviewer | Identify the models behind a result and check whether it repeats. | [UC-05](#uc-05), [UC-10](#uc-10) |

### 1.1.3 System boundary

PHAROS runs the policy, manages search and requests the first looks needed to confirm a track after a cue. The policy requests subsequent looks and can control dispatch and admission. The [component map](02_system_architecture.md#211-component-map) shows how evaluation receives the schedule, estimates and truth without feeding scores back to the policy.

The [truth firewall](02_system_architecture.md#23-truth-firewall) keeps true positions, target identities and the sources of detections out of the policy interface. The experimental [oracle](02_system_architecture.md#233-oracle-exception), off by default, lets a policy ask for the true acceleration of the target bound to a track it can see.

### 1.1.4 External interfaces

A *run* simulates one scenario under one policy with one master seed and run index. A *campaign* repeats runs at one or more settings. The directions in the table are relative to PHAROS.

| Interface | Direction | What crosses the boundary |
|---|---|---|
| [Command line](02_system_architecture.md#251-commands) | In and out | `pharos.exe` accepts commands and options and returns text and [exit codes](02_system_architecture.md#eq-02-003). |
| [Graphical user interface (GUI)](13_gui.md) | In and out | The user controls execution and inspects live views and saved results. |
| [Configuration files](10_scenarios.md#eq-10-001) | In and out | Scenarios, [campaign files](10_scenarios.md#inf-campaign-v1) and presets use the TOML file format. Scenario settings override presets. The GUI can [save a scenario](13_gui.md#1333-saving-scenarios). |
| [Model registry](02_system_architecture.md#28-model-registry-and-configuration-resolution) | In at build time | The build embeds model declarations from `registry/*.toml` and the configuration schema in the executable. |
| [Policy interface 1.1](08_resource_management.md#inf-pluginapi-v1) | In and out | The [C++ interface](../../include/pharos/plugin_api.hpp) supplies views and callbacks and accepts policy requests. |
| [External policy folders](../policy_guide.md#keep-a-policy-in-a-folder-of-its-own) | In at build time | `build.ps1 -Policies` takes folders outside the checkout with `policies.cmake`, `registry.toml` and a source directory per policy. |
| [Run folder](12_logs_manifest.md#121-run-folder-structure) | Out and in | A completed (`OK`) run saves its status, a manifest identifying the inputs and build, a model card and records. It also saves the *resolved inputs*, the settings after defaults and overrides. PHAROS reads the folder for resume, replay, **Compare**, `--model-card` and repeat runs. |
| [Campaign folder](12_logs_manifest.md#1210-campaign-outputs) | Out and in | PHAROS writes run folders, a campaign manifest and aggregate tables. It reads saved runs on resume. |
| [Verification files](02_system_architecture.md#255-gui-start-and---verify-bundles) | In and out | `--verify` looks for vector files and any saved reference hashes in the package folder (the folder containing `bin`). With `--out` it writes `verify.csv`. |
| [GUI files](13_gui.md#1362-gui-session-file-not-simulation-configuration) | In and out | Only the GUI reads and writes preferences, recent paths and the window layout. |

### 1.1.5 Exclusions

**Not simulated.** PHAROS omits echoes from the surroundings and echoes arriving by multiple paths (clutter and multipath, PRM-003). It also omits electronic countermeasures (PRM-002) and [echoes from earlier dwells](04_coordinates_earth.md#452-range-window) (PRM-405). [Refraction](04_coordinates_earth.md#434-scope-of-refraction) can affect only visibility (PRM-404). The default receiver matches the frequency shift caused by target motion without [Doppler mismatch loss](06_radar_sensor_model.md#mdl-rad-doppler-v1) (PRM-618). The [model guide](../model_guide.md#not-modeled) lists the other omissions.

**Left to the policy.** After a missed detection in a tracking look, the [policy](../policy_guide.md#the-model-in-scheduling-terms) decides whether and when to try again. It can set an expiry for a waiting tracking job or drop an admitted track.

### 1.1.6 Excluded and deferred features

A policy for Q-RAM resource allocation ([ALG-QRAM-v1](../../registry/alg.toml)) and a performance probe ([INF-PERF-v1](../../registry/arc.toml)) are registered as `DEFERRED` and have no implementation.

### 1.1.7 Assumptions and dependencies

PHAROS runs on [Windows x64](../user_guide.md#install-and-start). The [source build](../../tools/build/README.md#toolchain) uses MSVC, Ninja, CMake 3.26 or later, Python 3.11 or later and [Catch2](../../tools/build/README.md#catch2-once-per-clone).

### 1.1.8 Default assumptions that affect results

The policies of a [comparison](#134-common-rules-for-policy-comparison) share these settings. Only the rule for charging decision overhead may differ between them. PHAROS assumes zero beam switching time by default.

| Question | How the default affects a comparison | Alternative |
|---|---|---|
| [How long is a dwell?](06_radar_sensor_model.md#mdl-rad-dwell-v1) | A distant target can cost more beam time under every policy because `BY-RANGE` allows more time for its echo to return [A]. A dwell lasts 1 ms through about 130.9 km, 1.5 ms through about 205.8 km and 2 ms beyond. A two-dwell look therefore takes 2 ms at a predicted range of 100 km and 3 ms at 150 km [D]. | `BLAIR` fixes the length at `radar.dwell_time_us`, 1 ms in the [two paper campaigns](#uc-09). If this changes the longest dwell, the same seed can generate different targets. |
| [How does search compete with tracking?](08_resource_management.md#mdl-rrm-search-v1) | Delaying search can free beam time for tracking without delaying any cue. If the share used or reserved for search falls below 99% of the [nominal share](08_resource_management.md#eq-08-025) under either of two policies, [no metric can rank them](11_evaluation_metrics.md#evl-comparable). With `SCHEDULED`, each search job takes one dwell of the shortest length and yields no detections. | `RESERVED` sets time aside for search even under overload. `NONE` disables search. |
| [What starts a track?](05_target_models.md#mdl-tgt-cue-v1) | Every policy receives the same cues at the same times. Only a cue starts a track (PRM-517). Each target supplies at most one, so it gets no new track after rejection, drop or deletion. PHAROS requests the [first looks](08_resource_management.md#mdl-rrm-hostjob-v1), which cost beam time even before admission. | The experimental confirmation rules `M-OF-N` and `EXISTENCE` require additional looks. |
| [How far away can a target supply a cue?](10_scenarios.md#eq-10-013) | A target with a weaker echo may have to come closer before tracking can begin. `PD-LEVEL` derives the cue range from a one-dwell detection probability of 0.9 and the target's mean radar cross section (a measure of echo strength), ignoring pointing loss. | `DECLARED` sets the cue range directly. |
| [How soon can the next look start?](08_resource_management.md#823-minimum-revisit-clamp) | A quick retry can be late before it may start, because look starts on the same track must be at least 100 ms apart (PRM-604). PHAROS delays a release requested too early and keeps the explicit deadline. | `radar.min_set_interval_us` changes the minimum interval for every policy. |
| [What happens to periodic requests under overload?](08_resource_management.md#851-release-rules) | A track served late can ask for less beam time than its period suggests. After a look finishes, `DEFER-MINREV` sets the next release to the latest of the previous deadline, the finish time and the earliest allowed start. The next deadline follows one requested period later. | A policy can keep deadlines on a fixed grid by specifying each release and deadline. |
| [What may the policy change?](08_resource_management.md#863-prohibited-actions-and-policy_may_change) | Refusing or dropping a track removes future work and can count as a [target failure](11_evaluation_metrics.md#1151-failure-causes) (`F3`). The default permissions let a policy override the dwell count set for the target's class (`K`), drop an admitted track (`SHED`) and refuse admission (`REJECT`). | An explicit `radar_control.policy_may_change` list replaces these permissions for every policy. |
| [Does computing a decision cost time?](08_resource_management.md#mdl-rrm-decovh-v1) | A slower algorithm loses no beam time to computation under `ZERO`. The policy can act on a result as soon as the look ends because signal processing and tracking add no delay. | Two experimental rules use the declared cost of each reported decision. `HOLD-DECLARED` blocks beam time for it, while `RESERVE-ONLY` only adds up the costs. |
| [When does PHAROS aim the beam?](08_resource_management.md#mdl-rrm-pointing-v1) | Updates during a wait can improve the aim because `LOOK-START` uses the latest estimate to predict the target's position at the start of the first dwell. | Experimental `REQUEST-TIME` keeps the aim computed at the request or its last revision. |
| [How do several dwells help detection?](06_radar_sensor_model.md#mdl-rad-lookcomb-v1) | More dwells cost more beam time and can raise the chance of detection. Noncoherent integration (`NCI`) adds received power across dwells in each range interval before testing for a detection. | `BLAIR-OR` tests each dwell separately for validation. |
| [How does echo strength fluctuate?](05_target_models.md#mdl-tgt-rcscorr-v1) | Even a quick retry can encounter a different echo strength. `INDEPENDENT` draws fresh values for a fluctuating target on each look that illuminates it. | Experimental `OU-GRID` correlates the draws over time. |
| [Can nearby targets affect each other?](06_radar_sensor_model.md#mdl-rad-multitgt-v1) | A neighbor can change the measurement. A detection can also [update a neighboring track](07_tracker_track_management.md#766-opportunistic-updates-and-unassociated-detections) without a look of its own. `SUPERPOSE-ALL` combines echoes in the same range interval. | For validation, `OWN-ECHO` keeps only the echo of the target that supplied the cue and lets only the scheduled track receive detections. |
| [Can noise alone produce a detection?](06_radar_sensor_model.md#mdl-rad-fa-v1) | The tracker receives no detections from noise alone, but the declared false-alarm probability still sets the detection threshold. With false alarms `OFF`, PHAROS skips range intervals with no contributing target (PRM-620). | Experimental `ON` includes noise-only detections. |
| [When is a track deleted?](07_tracker_track_management.md#mdl-trk-delete-v1) | Rapid retries can end a confirmed track sooner under `EXISTENCE` because successive missed detections can drive the estimated probability of tracking a target below 0.1. | With any rule, including experimental `COUNT-K`, `SCORE` and `NO-UPDATE`, a long gap can end a track if the predicted position becomes too uncertain. |

PHAROS marks a run with `meta.purpose` = `EXPERIMENT` as [exploratory](10_scenarios.md#1016-variant-selection-exploratory-flags-and-purpose) if it uses an experimental or validation alternative. Such a run is scored as usual, but disclose the setting with its results.

**Inputs of earlier versions.** Resolved files from v1.0.1 and earlier name no dwell rule. PHAROS runs them with `BLAIR` and their own `radar.dwell_time_us` unless an override selects a rule. An ordinary scenario without a rule uses `BY-RANGE`. The [user guide](../user_guide.md#determinism-and-reproducibility) covers the other differences.

## 1.2 Use cases (UCs)

Each use case states what a task needs, what it delivers and what can stop it. **Steps** links to the procedure.

<a id="uc-01"></a>
### UC-01 Run one experiment in the GUI

**Aim** Follow the schedule and inspect each target's outcome.

**Needs** A valid scenario file and a writable output folder. The **Setup** workspace can open either [resolved file](12_logs_manifest.md#1212-files-in-a-run-folder) from a previous run and saves edits only as a [copy](13_gui.md#1333-saving-scenarios).

**Result** An `OK` run saves each target's outcome in `targets.csv` at every [recording level](12_logs_manifest.md#121a1-levels). At recording levels `L2` and `L3`, the run folder also holds histories of looks and target positions.

**Stops or refuses when** an input changes after validation, a check fails or a folder conflict remains unresolved. A user stop gives `ABORT_USER`. A plug-in, numerical, resource or input/output error ends the run with the corresponding [status](12_logs_manifest.md#1213-completion-and-done).

**Steps** [Run the 100-target example](../user_guide.md#run-the-100-target-example)

<a id="uc-02"></a>
### UC-02 Run or resume a campaign

**Aim** Estimate outcomes across repeated runs at each setting.

**Needs** A [campaign file](10_scenarios.md#inf-campaign-v1), its base scenario and a writable output root. An *arm* is one policy configuration of a campaign. Each *axis* lists the values to try for a setting such as target count. A *cell* combines one arm, if present, with one value on each axis.

**Result** PHAROS produces one folder per run and [aggregate tables](12_logs_manifest.md#1210-campaign-outputs) for the campaign. A campaign that tests a failure limit (`campaign.cell_kind` = `DECISION`) can use two stages. With two stages enabled, only cells whose [overall failure decision](11_evaluation_metrics.md#11106-two-stage-sampling) remains `UNDECIDED` after the first stage get more runs. Estimates for an extended cell include both stages.

Repeating the command with the same output root [resumes the campaign](12_logs_manifest.md#1214-resume). PHAROS keeps valid `OK` and `REJECTED` runs and retries [environment stops](12_logs_manifest.md#1213-completion-and-done), such as a failed write. It retries other stops only with `--rerun-aborted`.

**Stops or refuses when** a campaign or cell setting is invalid, an override conflicts with the campaign, another writer holds the lock or a saved run [differs in settings, master seed, run index, executable or registry](12_logs_manifest.md#1214-resume) (`E-CFG RESUME_MISMATCH`).

The first Ctrl+C lets active runs finish. The command exits with code 5 if the interrupt leaves runs unstarted. A stage with missing runs or an environment stop produces no new tables.

**Steps** [Read or resume a campaign](../user_guide.md#read-or-resume-a-campaign)

<a id="uc-03"></a>
### UC-03 Add a scheduling policy

**Aim** Test a scheduling rule without changing the simulation engine.

**Needs** A [source build](#117-assumptions-and-dependencies) and a C++ plug-in in `src/plugins/` or an [external policy folder](#114-external-interfaces).

**Result** The rebuilt executable accepts the plug-in's algorithm ID in `policy.plugins`. For an external folder the manifest also records its [algorithm IDs and checksum](12_logs_manifest.md#1271-fields).

**Stops or refuses when** an ID is duplicated or a folder passed with `-Policies` is inside the checkout, lacks required files or registers IDs that disagree with `registry.toml`. If the plug-in's declarations fail the [registry check](02_system_architecture.md#27a2-metadataregistry-agreement), PHAROS exits at startup with `E-RES SELF_CHECK`.

**Steps** [Registering and configuring a policy](../policy_guide.md#registering-and-configuring-a-policy)

<a id="uc-05"></a>
### UC-05 Inspect a run's models and settings

**Aim** Identify the models and variants behind a result.

**Needs** The run's `manifest.json`. To regenerate the model card, PHAROS needs write access with no other program writing the run or its campaign.

**Result** The [model card](12_logs_manifest.md#1291-generation-rules) lists the selected variants, key parameters and supporting evidence. The manifest explains any exploratory classification in `flags.exploratory_reasons`. The `--model-card` command writes both `model_card.md` and `model_card.tex`.

**Stops or refuses when** PHAROS cannot lock the folder or write the files, the manifest is invalid or the run is `REJECTED`. Passing a campaign folder to `--model-card` gives `E-CFG CLI_NOT_BUILT`.

**Steps** [Find the run and check its status](../user_guide.md#find-the-run-and-check-its-status)

<a id="uc-07"></a>
### UC-07 Replay a saved run

**Aim** Review observations and jobs on their original time axis without rerunning the engine.

**Needs** A run with recording level `L2` or `L3` in `manifest.json` (`log.level`) and all [required files](12_logs_manifest.md#12114-replay). The default for a single run is `logging.level` = `L1`, so select a higher recording level before the run. A stopped run can qualify.

**Result** The **File** → **Replay saved run...** command reconstructs the recorded interval.

**Stops or refuses when** the run is `REJECTED`, a file check fails or the [saved inputs fail validation](13_gui.md#13215-replay-replay). The GUI reports the reason.

**Steps** [Controls worth knowing](../user_guide.md#controls-worth-knowing)

<a id="uc-08"></a>
### UC-08 Compare two saved runs

**Aim** Compare candidate B with baseline A under matched conditions.

**Needs** Two `OK` runs selected in the [folder chooser](13_gui.md#13213-comparing-runs-compare). The runs may come from different versions of PHAROS.

**Result** **Compare** shows differences in settings and outcomes. It pairs targets by ID when both target tables are readable and the hashes of the simulated target histories (truth stream digests) are present and equal.

A pair can open even when a metric cannot rank the policies. **Compare** reports the [ranking checks for each metric](11_evaluation_metrics.md#evl-comparable). For a fair comparison, the runs must share the build, simulated world and scoring rules and give search at least 99% of its [nominal share](#134-common-rules-for-policy-comparison) of beam time. Ranking by tracking deadline misses also requires the same layer L1 request rule and settings.

**Linked playback** requires both runs to open for [replay](#uc-07). If either cannot play, the report stays open and gives the reason.

**Stops or refuses when** a folder fails the opening checks or the two selected runs differ in scenario ID, master seed or run index.

**Steps** [What a pair of runs must share](../user_guide.md#what-a-pair-of-runs-must-share)

<a id="uc-09"></a>
### UC-09 Compare policies across target counts

**Aim** Measure how tracking changes with load under a common search rule.

**Needs** A [campaign](#uc-02) with one arm per policy, `campaign.arm_role` = `POLICY` and target count as an axis. A `[[pair]]` table supplies a comparison label, the baseline arm and the metrics to compare. The [two campaigns of the PHAROS paper](15_experiment_protocol.md#1537a-reduced-paper-campaigns) are complete examples. [`EXP-ALG-LADDER-PAPER`](../../campaigns/exp_alg_ladder_paper.toml) disables search and [`EXP-ALG-SCHED-PAPER`](../../campaigns/exp_alg_sched_paper.toml) schedules it.

**Result** PHAROS reports estimates for each [cell](#uc-02) that runs, here one policy at one target count, and, where defined, differences from the baseline. It [pairs first-stage runs](11_evaluation_metrics.md#11107-paired-comparisons) by run index at the same axis positions and drops both sides if either was rejected. A `LOOK` campaign uses a fixed number of runs per cell to estimate and compare metrics. [Tracking capacity](11_evaluation_metrics.md#eq-11-027) requires a `DECISION` campaign that tests a failure limit and names the load axis in `evaluation.cap.axis`.

**Stops or refuses when** cells to be run at the same axis positions differ outside the [permitted settings](#134-common-rules-for-policy-comparison) (`E-CFG CFG_FAIRNESS`). If a metric fails a ranking check, the row stays in `batch_pairs.csv` with `comparable` = `0` and the campaign's `README.txt` gives the reason.

**Steps** [Vary target count and seed](../policy_guide.md#vary-target-count-and-seed) for your own policies or [reproduce the paper tables](../user_guide.md#reproduce-the-paper-tables). [Chapter 15](15_experiment_protocol.md#1521-fairness-rules) distinguishes the automatic checks from what the researcher must keep equal.

<a id="uc-10"></a>
### UC-10 Reproduce a run from its saved inputs

**Aim** Check whether repeating an `OK` run gives the same result.

**Needs** The original run folder, the executable that made it and the same [execution conditions](03_execution_semantics.md#eq-03-001). Pass either `config.resolved.toml` or `scenario.resolved.toml` to `--run` with a new `--out` root. Both files record the master seed and run index.

**Result** With unchanged inputs and deterministic plug-ins, both `OK` runs give the same full result hash (`result_hash`) in `DONE`. If the hashes differ, the five [stream digests](03_execution_semantics.md#381-streams) show whether the target world, schedule, measurements, tracks or evaluation changed.

**Stops or refuses when** validation or output creation fails. Only `OK` runs qualify for the comparison. Another build or version carries no equality guarantee. The [validation report](../validation.md#repeatability-and-paper-results) compares v1.1.0 with the published paper runs.

**Steps** [Determinism and reproducibility](../user_guide.md#determinism-and-reproducibility)

### 1.2.11 Use-case traceability

Each task links to its main requirements.

| Use case | Requirements |
|---|---|
| [UC-01](#uc-01) | [REQ-SYS-004](#req-sys-004), [REQ-SYS-037](#req-sys-037), [REQ-SYS-042](#req-sys-042) |
| [UC-02](#uc-02) | [REQ-SYS-032](#req-sys-032), [REQ-SYS-033](#req-sys-033), [REQ-SYS-034](#req-sys-034), [REQ-SYS-035](#req-sys-035) |
| [UC-03](#uc-03) | [REQ-SYS-047](#req-sys-047), [REQ-SYS-049](#req-sys-049) |
| [UC-05](#uc-05) | [REQ-SYS-038](#req-sys-038), [REQ-SYS-039](#req-sys-039) |
| [UC-07](#uc-07) | [REQ-SYS-045](#req-sys-045) |
| [UC-08](#uc-08) | [REQ-SYS-014](#req-sys-014), [REQ-SYS-046](#req-sys-046) |
| [UC-09](#uc-09) | [REQ-SYS-012](#req-sys-012), [REQ-SYS-014](#req-sys-014), [REQ-SYS-025](#req-sys-025) |
| [UC-10](#uc-10) | [REQ-SYS-052](#req-sys-052), [REQ-SYS-055](#req-sys-055) |

## 1.3 System-level functional requirements

### 1.3.1 Executable and execution modes

The packaged `pharos.exe` runs scenarios in the graphical user interface (GUI) or on the [command line](02_system_architecture.md#251-commands), which also runs campaigns.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-001"></a>REQ-SYS-001 | The executable shall support both modes. | Starting without arguments opens a window and writes `gui/session.toml`. For `SCN-BLAIR-T1`, `--run` returns 0 and writes one `DONE` with status `OK`. | [TST-ARC-023](02_system_architecture.md#tst-arc-023), [window check](../../tools/build/bundle_check.ps1) `-OpenWindow` |
| <a id="req-sys-002"></a>REQ-SYS-002 | Both modes shall give the same result hash for `OK` runs under [identical conditions](03_execution_semantics.md#eq-03-001). | For `SCN-BLAIR-T1` and `SCN-ARC-SINGLE`, result hashes, stream digests, draw counts and resolved file bytes match exactly. | [TST-ARC-005](02_system_architecture.md#tst-arc-005) |
| <a id="req-sys-003"></a>REQ-SYS-003 | The command line shall accept valid [commands and options](02_system_architecture.md#25-execution-modes-and-command-line). | In [TV-ARC-010](02_system_architecture.md#tv-arc-010) four commands parse. Each of 24 invalid commands gives exit code 2, the expected diagnostic prefix and empty standard output. | [TST-ARC-008](02_system_architecture.md#tst-arc-008) |
| <a id="req-sys-004"></a>REQ-SYS-004 | The GUI shall [verify inputs](13_gui.md#133a2-transitions) before a run and lock edits during it. | A changed preset fails the hash check and raises `FILES_CHANGED` once. Requests to edit, save or open leave the GUI `RUNNING` on the same file with no pending edits. | [TST-GUI-005](13_gui.md#tst-gui-005) |

### 1.3.2 Closed-loop behavior

Earlier observations guide tracking looks. They tell the radar where to point the beam and which ranges to examine (the *range gate*). A missed detection can lower the estimated probability that a track represents a real target and lead to deletion.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-005"></a>REQ-SYS-005 | For tracking looks, the beam and range gate shall follow the [track prediction](08_resource_management.md#83a1-pointing-prediction). | Each dwell matches the first-dwell prediction bit for bit in bearing, elevation, range and range rate. | [TST-SYS-004](#tst-sys-004) (a) |
| <a id="req-sys-006"></a>REQ-SYS-006 | The sensor shall apply pointing loss and range gating per dwell before combining returns. | Reusing the antenna model on logged directions reproduces in-gate pointing loss and scan gain within 10⁻⁹ dB. Only the in-gate target contributes in the edge test. | [TST-SYS-004](#tst-sys-004) (b), [TST-RAD-006](06_radar_sensor_model.md#tst-rad-006) |
| <a id="req-sys-007"></a>REQ-SYS-007 | An initialized track shall rely on prediction and remain subject to [deletion](07_tracker_track_management.md#7103-decision-order-and-effects) if its look has no assigned detection. | One missed detection leaves measurement and update fields empty in `looks.csv` and sets `cons_miss` to 1. At one look per second, deletion by the existence rule follows 2 to 8 consecutive missed detections. | [test_rows.cpp](../../tests/unit/tracker/test_rows.cpp) `[tracker][rows]`, [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[TST-TRK-016]` |
| <a id="req-sys-008"></a>REQ-SYS-008 | Ending a track before scenario end shall cancel its unstarted jobs. | When a policy drops a track, its waiting job ends as `CANCELLED` with reason `TRACK_END`. | [TST-RRM-025](08_resource_management.md#tst-rrm-025) |
| <a id="req-sys-009"></a>REQ-SYS-009 | Each [pointing rule](08_resource_management.md#mdl-rrm-pointing-v1) shall use the track prediction at its specified time. | With `REQUEST-TIME`, both dwells of a look released at 10,000 µs but started at 60,000 µs use the aim for 10,000 µs. With `LOOK-START`, all three dwells of a look exactly match the prediction for its first dwell. | [TST-RRM-007](08_resource_management.md#tst-rrm-007) |

### 1.3.3 Truth firewall

The [truth firewall](02_system_architecture.md#23-truth-firewall) limits a policy to what the radar can know.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-010"></a>REQ-SYS-010 | Control and policy interfaces shall hide target IDs, truth, detection sources and scores except for the [oracle acceleration query](08_resource_management.md#87-truth-barrier-and-the-oracle-exception). | Scans find no forbidden names or plug-in includes of world or evaluation headers. The oracle returns `ERR_NOT_PERMITTED` by default. When enabled, it returns current acceleration for a visible track, `ERR_OUT_OF_RANGE` for a future time and `ERR_NO_TRACK` for an unseen track. | [TST-ARC-001](02_system_architecture.md#tst-arc-001), [TST-ARC-003](02_system_architecture.md#tst-arc-003), [TST-RRM-013](08_resource_management.md#tst-rrm-013) |
| <a id="req-sys-011"></a>REQ-SYS-011 | Enabling the oracle shall mark the run exploratory. | In the manifest test, `flags.oracle` alone gives the reason `ORACLE`. A configuration with `oracle.enabled` = `true` gives `EXPERIMENTAL_VARIANT`. | [TST-LOG-019](12_logs_manifest.md#tst-log-019), [test_exploratory.cpp](../../tests/unit/config/test_exploratory.cpp) `[TST-LOG-019]` |

### 1.3.4 Common rules for policy comparison

**What stays the same?** Policies share target motion and cues, the sensor and waveform, the rule for dwell length by range, search, the tracker, permissions and scoring. PHAROS also sets the [looks that start a track](08_resource_management.md#mdl-rrm-hostjob-v1) and minimum spacing between starts on one track.

**What can a policy change?** The [layer L1 request rule](08_resource_management.md#861-layers) sets the timing, dwell count and latest start of a tracking look, including whether and when to retry after a missed detection. It can specify release and deadline or a [period](08_resource_management.md#mdl-rrm-overload-v1), and revise or cancel unstarted requests. Layer L2 chooses among eligible jobs. Layer L3 can [admit, defer or reject](08_resource_management.md#admission-transitions) confirmed tracks and end service for admitted tracks.

The [default permissions](#118-default-assumptions-that-affect-results) allow all of these actions.

**Which differences are allowed?** With `campaign.arm_role` = `POLICY`, PHAROS compares the resolved settings of [cells](#uc-02) to be run at the same axis positions, such as two arms at the same target count. Plug-ins, policy parameters (including static revisit tables), decision overhead models and class dwell counts may differ. The check does not apply to `GENERAL` (the default) or across campaigns.

**Passing the check does not make every metric comparable.** If search and reserved blocks together receive [less than 99% of the nominal search share](#req-sys-087) in either cell, no metric can rank the pair. Layer L1 sets the deadlines of tracking looks, so [ranking by tracking deadline misses](11_evaluation_metrics.md#evl-comparable) also requires identical layer L1 request rules, settings and class dwell counts. Changing only `track_class.aircraft.dwells` from 2 to 3 passes the check but rules out this ranking.

To compare your policy, follow the [procedure](15_experiment_protocol.md#1503-procedure-order) and apply the [fairness rules](15_experiment_protocol.md#1521-fairness-rules).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-012"></a>REQ-SYS-012 | A `POLICY` campaign shall reject differences in settings the [fairness check](10_scenarios.md#1086-execution-and-resumption) does not exempt. | Different class weights or permissions give `E-CFG CFG_FAIRNESS`. Dwell counts 2 and 3 pass and each cell retains its count. | [TST-SCN-024](10_scenarios.md#tst-scn-024) |
| <a id="req-sys-013"></a>REQ-SYS-013 | PHAROS shall restrict [actions](08_resource_management.md#86a1-actions) by role, permission and state. | An action outside a role gives `ERR_FORBIDDEN_FOR_LAYER` and a disallowed override gives `ERR_NOT_PERMITTED`. A duplicate pending request stops a [`STRICT`](08_resource_management.md#86b-errors) run. `LENIENT` warns and skips it. | [TST-RRM-012](08_resource_management.md#tst-rrm-012), [TST-RRM-002](08_resource_management.md#tst-rrm-002) |
| <a id="req-sys-014"></a>REQ-SYS-014 | Changing only the policy shall preserve truth and cues. | For 12 targets over 15 s, `ALG-EDF-v1`, `ALG-VKB-v1` and `ALG-WB-v1` give identical truth stream digests, `truth.csv` bytes and `CUE` rows. | [TST-EXE-014](03_execution_semantics.md#tst-exe-014) |
| <a id="req-sys-015"></a>REQ-SYS-015 | Evaluation shall score all policies without feedback to control. | Changing only the maneuver scoring thresholds from `[5.0]` to `[5.0, 1.0]` m/s² preserves truth, timeline, measurement and track digests. | [TST-EVL-001](11_evaluation_metrics.md#tst-evl-001) |
| <a id="req-sys-089"></a>REQ-SYS-089 | Static arms of the [two paper campaigns](15_experiment_protocol.md#1537a-reduced-paper-campaigns) shall share a [static revisit table](../../presets/std_edf_cal_ladder.toml) of periods by range. | Every `ALG-EDF-v1` arm matches the preset's `aircraft` band edges, periods and dwell counts. | [test_paper_tables.py](../../tools/exp/test_paper_tables.py) `test_tracked_design` |

### 1.3.5 Models and sources

The [manifest](12_logs_manifest.md#1272-model-items-and-plugins) lists the models. The [registry](00_document_guide.md#063-model-items-versions-and-variants) links deviations to variants.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-016"></a>REQ-SYS-016 | PHAROS shall identify each item and variant used. | Manifest entries match resolved IDs in order, selected variants and registry titles and versions. | [test_models.cpp](../../tests/unit/manifest/test_models.cpp) `[manifest][models]` |
| <a id="req-sys-017"></a>REQ-SYS-017 | The [radar link](06_radar_sensor_model.md#mdl-rad-link-v1) shall reproduce published signal-to-noise ratios. | At 100 km and 1 m² radar cross section, `PUBLISHED` matches [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.2, within 0.5 dB for waveforms 1–2 and 0.05 dB for 3–8. | [TV-RAD-001](06_radar_sensor_model.md#tv-rad-001) |
| <a id="req-sys-018"></a>REQ-SYS-018 | PHAROS shall reject changes to the [waveform](06_radar_sensor_model.md#mdl-rad-waveform-v1) or its table. | Waveform ID 7 or a change to a pulse duration, range bin width or subpulse count gives `E-CFG CFG_RANGE`. | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[TV-SCN-016]`, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` |
| <a id="req-sys-019"></a>REQ-SYS-019 | Each look shall respect count and spacing limits and use one [dwell length](06_radar_sensor_model.md#eq-06-092). | Default spacing is at least 100,000 µs per track. Six dwells exceed the limit of five. Near 95, 160 and 243 km, `BY-RANGE` gives 1,000, 1,500 and 2,000 µs, respectively. | [TST-RAD-004](06_radar_sensor_model.md#tst-rad-004), [TST-RRM-001](08_resource_management.md#tst-rrm-001), [test_dwell_runs.cpp](../../tests/unit/app/test_dwell_runs.cpp) `[app][dwell_runs]` |
| <a id="req-sys-020"></a>REQ-SYS-020 | The sensor shall default to [noncoherent integration](06_radar_sensor_model.md#mdl-rad-lookcomb-v1) (`NCI`) and support `BLAIR-OR`. | The default is `NCI`. Four dwells under `NCI` give one detection and three under `BLAIR-OR` give one per dwell. | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[TV-SCN-016]`, [TST-RAD-012](06_radar_sensor_model.md#tst-rad-012) |
| <a id="req-sys-021"></a>REQ-SYS-021 | The [radar cross section model](05_target_models.md#mdl-tgt-rcsfluct-v1) shall support Swerling cases `SW1` to `SW4` and default to `SW3`. | `pharos.exe --list models` lists `SW3`. Four successive illuminations per case match the vector within relative error 10⁻¹². | [TV-TGT-028](05_target_models.md#tv-tgt-028) |
| <a id="req-sys-022"></a>REQ-SYS-022 | Sensor decisions shall share one false-alarm probability, `radar_control.pfa_lin`. | The schema defaults to 10⁻⁶. For five probabilities and 1 to 5 dwells, `NCI` thresholds match the references within relative error 10⁻¹². `BLAIR-OR` thresholds equal the negative natural logarithm of the probability. | [test_schema.cpp](../../tests/unit/config/test_schema.cpp) `[config][schema]`, [TST-RRM-016](08_resource_management.md#tst-rrm-016) |
| <a id="req-sys-023"></a>REQ-SYS-023 | Every job shall carry waveform ID 8. | The job, radar view and every dwell command in [TV-RRM-019](08_resource_management.md#tv-rrm-019) agree on 8. | [TST-RRM-016](08_resource_management.md#tst-rrm-016) |
| <a id="req-sys-024"></a>REQ-SYS-024 | The default policy shall combine [static revisit periods](09_scheduling_algorithms.md#alg-edf-v1) with non-preemptive earliest deadline first (EDF) dispatch. | At 50 and 120 km, periods of 1 and 0.5 s added to starts at 100,000 and 101,000 µs give releases at 1,100,000 and 601,000 µs. EDF starts each job at release with no deadline miss. | [TST-ALG-006](09_scheduling_algorithms.md#tst-alg-006) |
| <a id="req-sys-025"></a>REQ-SYS-025 | [Search](08_resource_management.md#mdl-rrm-search-v1) shall default to `SCHEDULED` and allow `RESERVED` and `NONE`. | `pharos.exe --list models` lists `SCHEDULED`. After waiting for the antenna, a search job runs from 5,000 to 6,000 µs. With 17 tracks and 1,000 µs reserved every 10,000 µs, one 5,000 µs look starts immediately after each block. | [TST-RRM-015](08_resource_management.md#tst-rrm-015) |

### 1.3.6 Evaluation

The evaluator compares tracks with truth and records at most one [first failure](11_evaluation_metrics.md#1151-failure-causes) per target. Causes are no confirmation (`F0`), excessive position error (`F1`), deletion (`F2A` or `F2B`) and rejection or dropping by the policy (`F3`).

[`FAIL_FRAC`](11_evaluation_metrics.md#eq-11-024) is the fraction of evaluated targets that failed. A target is evaluated only if it stays in coverage for at least a [minimum time](11_evaluation_metrics.md#eq-11-002) after its cue. In `batch_cells.csv`, a `DESC` row [pools counts](11_evaluation_metrics.md#eq-11-040) across the cell's `OK` runs. A `DECISION` row tests the [failure limit](11_evaluation_metrics.md#11106-two-stage-sampling), 4% by default. [Paired comparisons](11_evaluation_metrics.md#11107-paired-comparisons) match runs by index.

[Tracking capacity](11_evaluation_metrics.md#eq-11-027) is the highest load on the grid that meets the failure limit together with every lower load. Point capacity (`n_star_pt`) judges each load by its estimated failure fraction, conservative capacity (`n_star_cons`) by a `PASS` decision. [Chapter 11](11_evaluation_metrics.md) defines the metrics and their confidence intervals.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-026"></a>REQ-SYS-026 | The first qualifying [position error](11_evaluation_metrics.md#mdl-evl-lost-v1) during scoring shall give `F1`. | At the 2,362.5 m range limit, 2,362 m passes and 2,363 m fails. For a beamwidth of about 1.594°, bearing errors of 1.59° and 1.61° pass and fail, respectively. Recovery leaves `F1` unchanged. | [TST-EVL-005](11_evaluation_metrics.md#tst-evl-005), [TST-EVL-007](11_evaluation_metrics.md#tst-evl-007) |
| <a id="req-sys-027"></a>REQ-SYS-027 | The tracker shall default to [existence-based deletion](07_tracker_track_management.md#mdl-trk-delete-v1) with [`CMLE-LB`](07_tracker_track_management.md#mdl-trk-pdest-v1) to estimate detection probability. | `pharos.exe --list models` shows `EXISTENCE` and `CMLE-LB`. Defaults omit `COUNT-K`, `SCORE` and `MEDIAN5` keys. At look end, `EXISTENCE` takes precedence over `COVARIANCE`. | [test_resolve_rules.cpp](../../tests/unit/config/test_resolve_rules.cpp) `[config][fill][variants]`, [TST-TRK-022](07_tracker_track_management.md#tst-trk-022) |
| <a id="req-sys-028"></a>REQ-SYS-028 | Target results and run summaries shall distinguish the five failure causes. | At deletion, `F2A` means the target is inside both the beam and range gate centered on the estimate. `F2B` means it is outside at least one. Simultaneous loss and deletion give `F1`. | [TV-EVL-004](11_evaluation_metrics.md#tv-evl-004), [TST-EVL-010](11_evaluation_metrics.md#tst-evl-010) |
| <a id="req-sys-029"></a>REQ-SYS-029 | Campaign accuracy results shall have failure results for the same cell and group. | Each tested accuracy row has `DESC` and `DECISION` rows for `FAIL_FRAC`. Paired accuracy rows give a target count (`n_surv`). | [TST-EVL-014](11_evaluation_metrics.md#tst-evl-014) |
| <a id="req-sys-030"></a>REQ-SYS-030 | A capacity of 0 shall show whether load 0 was accepted. | When 0 passes and 10 fails, both capacities are 0 and `below_grid_pt` and `below_grid_cons` are false. Each flag is true if its scan accepts no load. | [TST-EVL-015](11_evaluation_metrics.md#tst-evl-015) |
| <a id="req-sys-087"></a>REQ-SYS-087 | PHAROS shall flag combined search and reserved occupancy below 99% of a positive nominal share when both values are known. | With a nominal share of 0.5 and no reserve, `search_share_low` is 1 at search occupancy 0.494 and 0 at 0.495 [D]. | [test_aggregate_tv.cpp](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]` |
| <a id="req-sys-091"></a>REQ-SYS-091 | The [benchmark campaign](../../campaigns/blair96_all.toml) shall score the six target presets separately. | Presets `T1` to `T6` give six `DECISION` cells. The manifest [labels the benchmark](10_scenarios.md#1085-campaign-labels-passed-to-the-evaluator) with `campaign.t1_double` = `ON`. | [TST-SCN-025](10_scenarios.md#tst-scn-025) |

### 1.3.7 Scenarios and campaigns

PHAROS [validates](10_scenarios.md#1051-validation-stages-and-ordering) settings and output paths before simulation.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-031"></a>REQ-SYS-031 | PHAROS shall simulate multiple [target groups](10_scenarios.md#1037-target-group-schema) together. | Groups of 3 and 2 give status `OK` and the five expected IDs in the resolved scenario. | [TST-SYS-009](#tst-sys-009) |
| <a id="req-sys-032"></a>REQ-SYS-032 | PHAROS shall reject invalid or conflicting settings before execution. | A limit of 9 dwells gives `REJECTED` with no looks. Setting an axis or arm key via `--set` gives `E-CFG CFG_CAMPAIGN_CONFLICT`, even through an enclosing table. | [TST-SCN-004](10_scenarios.md#tst-scn-004), [TST-SCN-024](10_scenarios.md#tst-scn-024) |
| <a id="req-sys-033"></a>REQ-SYS-033 | Worker count and resume shall preserve [campaign results](12_logs_manifest.md#1210-campaign-outputs). | With 1 and 4 workers the five batch files match byte for byte and campaign manifest digests agree. Resume reproduces the result hashes. | [TST-LOG-024](12_logs_manifest.md#tst-log-024) |
| <a id="req-sys-034"></a>REQ-SYS-034 | [Resume](12_logs_manifest.md#1214-resume) shall check identity before reusing runs. | A changed class weight gives `E-CFG RESUME_MISMATCH` before deletion. Matching `OK` and `REJECTED` runs are reused. With `--verify-done`, missing `config.resolved.toml` forces an `OK` run to repeat. | [TST-LOG-003](12_logs_manifest.md#tst-log-003), [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
| <a id="req-sys-035"></a>REQ-SYS-035 | A [two-stage](10_scenarios.md#eq-10-022) campaign shall extend only undecided cells. | With 10 initial runs and 12 planned in total, undecided cells get 2 more runs and decided cells get none. | [TST-SCN-023](10_scenarios.md#tst-scn-023) |

### 1.3.8 Logs, manifests, and model cards

The [manifest](12_logs_manifest.md#1213-completion-and-done) identifies the run. The model card summarizes model choices except for rejected runs, which have no card. The [recording level](12_logs_manifest.md#121a2-effective-level) decides how much detail a run saves, such as individual looks.

The manifest lists the reasons for marking a run [exploratory](12_logs_manifest.md#1274-exploratory-classification), such as enabling the oracle.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-036"></a>REQ-SYS-036 | Folders [published](12_logs_manifest.md#1213-completion-and-done) under their final name shall contain `manifest.json` and `DONE`. | For `OK`, `DONE` gives status, result hash and manifest SHA-256. Blocked final writes leave only the [working folder](12_logs_manifest.md#1211-paths). Schema failure gives `ABORT_IO` with `E-IO MANIFEST_SCHEMA` and no card. | [TST-LOG-002](12_logs_manifest.md#tst-log-002), [test_error_paths.cpp](../../tests/unit/logs/test_error_paths.cpp) `[logs][errors]`, [test_log_sink.cpp](../../tests/unit/manifest/test_log_sink.cpp) `[manifest][finalize]` |
| <a id="req-sys-037"></a>REQ-SYS-037 | An `OK` run shall list all targets in `targets.csv` and, at recording level `L3`, identify the track's target in [`dwells.csv`](12_logs_manifest.md#1241-dwellscsv) even on deletion. | Groups of 3 and 2 give one row per target. The terminating look has `truth_bound` = 1 even outside the gate (`RANGE_GATE`). | [TST-SYS-009](#tst-sys-009), [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app][rows]` |
| <a id="req-sys-038"></a>REQ-SYS-038 | The [model card command](12_logs_manifest.md#1291-generation-rules) shall produce both formats for schema-valid run manifests except for `REJECTED`. | With a matching registry, Markdown and LaTeX match stored files byte for byte, as does the run-end Markdown. | [TST-LOG-023](12_logs_manifest.md#tst-log-023) |
| <a id="req-sys-039"></a>REQ-SYS-039 | The manifest shall set `flags.exploratory` exactly when `flags.exploratory_reasons` is nonempty. | The reason list matches exactly for each reason alone, all in order and none. The flag is true with all reasons and false with none. | [TST-LOG-019](12_logs_manifest.md#tst-log-019) |
| <a id="req-sys-040"></a>REQ-SYS-040 | The [table generator](../../tools/exp/paper_tables.py) shall reject campaigns of different origin and exclude ineligible results. | Unequal tags, commits or registry hashes stop generation. Modified, untagged source excludes all tested cells. Excluded campaigns contribute no differences. | [test_campaign_check.py](../../tools/exp/test_campaign_check.py) `test_publication_requires_tag_and_unmodified_source`, [test_paper_tables.py](../../tools/exp/test_paper_tables.py) `test_provenance_must_agree`, `test_ineligible_cells_never_enter_a_difference` |
| <a id="req-sys-090"></a>REQ-SYS-090 | The Markdown card shall flag each axis on which [sampled truth](12_logs_manifest.md#1271-fields) falls outside the limits of [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 [P]. | Limits are inclusive at 20,000 to 120,000 m slant range, 2° to 80° geometric elevation and −60° to 60° bearing. One binary64 step outside either range or bearing limit gives `RANGE` or `BEARING`. One step below 2° gives `ELEV`. | [test_envelope.cpp](../../tests/unit/manifest/test_envelope.cpp) `[manifest][envelope]`, [TST-LOG-023](12_logs_manifest.md#tst-log-023) |

### 1.3.9 GUI

The GUI displays live runs, replays saved runs and compares pairs.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-041"></a>REQ-SYS-041 | The editor shall use schema fields and list policies by layer. | Field paths and types match the schema, and layer choices match registrations. Saving and rerunning a resolved scenario reproduces its result hash. | [TST-GUI-023](13_gui.md#tst-gui-023), [test_shell_engine.cpp](../../tests/unit/gui_engine/test_shell_engine.cpp) `[gui_engine][setup]` |
| <a id="req-sys-042"></a>REQ-SYS-042 | Run controls shall follow the [GUI state machine](13_gui.md#133a-state-machine). | One look step goes from `PAUSED` through `STEPPING` to `PAUSED`. Finalization gives `FINISHED` for `OK` and `ABORTED` for `ABORT_USER`. | [TV-GUI-005](13_gui.md#tv-gui-005), [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[gui_engine][live][REQ-GUI-009]` |
| <a id="req-sys-043"></a>REQ-SYS-043 | Live views shall show the timeline, maps, tracks, events and resources. | The hidden window for `SCN-BLAIR-T1` shows the map, timeline, tracks and target details at pauses triggered at 30 and 90 s and at completion. All three map projections and resources are available from `RUNNING` through `FINISHED`. | [engine_selftest.cpp](../../tests/unit/gui_engine/engine_selftest.cpp) `pu_gui_engine_selftest`, [test_strings_session.cpp](../../tests/unit/gui/test_strings_session.cpp) `[gui_shell][screens]` |
| <a id="req-sys-044"></a>REQ-SYS-044 | Showing truth or delaying display shall preserve the result. | Two `SCN-BLAIR-T1` runs match the result hash and five stream digests of `--run`. One shows truth at the 90 s pause. The other reads only the final snapshot. | [engine_selftest.cpp](../../tests/unit/gui_engine/engine_selftest.cpp) `pu_gui_engine_selftest`, [TST-ARC-011](02_system_architecture.md#tst-arc-011) |
| <a id="req-sys-045"></a>REQ-SYS-045 | [Replay](13_gui.md#13215-replay-replay) shall use verified files at recording level `L2` or higher without rerunning. | With one or three dwell lengths, replay matches the live view at 50 times per synthetic run. Missing `DONE`, altered `looks.csv` or recording level `L1` prevents replay. | [TST-GUI-013](13_gui.md#tst-gui-013), [TST-LOG-027](12_logs_manifest.md#tst-log-027) |
| <a id="req-sys-046"></a>REQ-SYS-046 | [**Compare**](13_gui.md#13213-comparing-runs-compare) shall pair targets only when both truth stream digests are present and equal. | Equal digests pair four targets. Unequal digests give a summary without target pairs. Different seeds or `ABORT_USER` prevent opening. | [TST-GUI-014](13_gui.md#tst-gui-014) |

### 1.3.10 Plug-ins and built-in algorithms

Policies compile against the [public interface](../../include/pharos/plugin_api.hpp), version 1.1. Plug-ins can require [1.0 or 1.1](02_system_architecture.md#27a3-version-rules). [Chapter 08](08_resource_management.md#inf-pluginapi-v1) defines the calls, including a [preview](08_resource_management.md#look-preview) of a look's cost. [Chapter 09](09_scheduling_algorithms.md) describes the supplied policies.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-047"></a>REQ-SYS-047 | PHAROS shall accept compatible external policy folders without simulator edits. | The test adds two policies to the registry, schema and folder record without editing the checkout or compiling them. API 1.0 passes and 1.2 gives `E-CFG CFG_PLUGIN`. | [test_workflow.py](../../tests/plugin/test_workflow.py) `check_folders`, [TV-ARC-006](02_system_architecture.md#tv-arc-006) |
| <a id="req-sys-049"></a>REQ-SYS-049 | The package shall supply active built-ins and `ALG-EXT-CLASSFP-v1`. | Built-ins match their `ACTIVE` entries in layers and parameters. With equal weights in `SCN-LOAD-BASE`, adding CLASSFP to EDF preserves the result hash. | [TST-SYS-012](#tst-sys-012), [TST-SYS-011](#tst-sys-011) |

### 1.3.11 MATLAB use

The tests compare detection probabilities with [stored MATLAB values](../../tests/unit/radar/tv_rad_matlab_data.hpp).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-050"></a>REQ-SYS-050 | PHAROS shall build and run without MATLAB. | Same acceptance as [REQ-ARC-035](02_system_architecture.md#req-arc-035). | Not tested in the public suite. |
| <a id="req-sys-051"></a>REQ-SYS-051 | The test [reference calculation](../../tests/unit/radar/pdcalc_oracle.cpp) shall match MATLAB R2026b. | For 132 inputs per rule and fluctuation case, absolute limits are $`1.2\times10^{-13}`$ for `NCI`, $`4.5\times10^{-11}`$ for `BLAIR-OR` with `SW1` or `SW3` and $`10^{-14}`$ for other `BLAIR-OR` cases, each plus $`10^{-15}`$ for rounding. PHAROS matches the reference within 10⁻¹² for `NCI` and 10⁻¹⁰ for `BLAIR-OR`. | [TV-RAD-031](06_radar_sensor_model.md#tv-rad-031) |

## 1.4 Nonfunctional requirements

These requirements cover repeatability, distribution and execution.

### 1.4.1 Determinism and reproducibility

Two `OK` runs must agree when they share the executable, platform, floating-point environment, resolved configuration, master seed $`M`$ and run index $`r`$ ([EQ-03-001](03_execution_semantics.md#eq-03-001)). Plug-ins must obey the [determinism rules](03_execution_semantics.md#373-plugin-determinism-contract-and-violation-detection).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-052"></a>REQ-SYS-052 | Both runs shall produce identical ordered records. | Same acceptance as [REQ-EXE-001](03_execution_semantics.md#req-exe-001). | [TST-EXE-001](03_execution_semantics.md#tst-exe-001) |
| <a id="req-sys-053"></a>REQ-SYS-053 | A clean rebuild of the same source tag with the same tools and compiler options shall be checked against the reference hashes. | Same acceptance as [REQ-EXE-027](03_execution_semantics.md#req-exe-027). | Not tested in the public suite. |
| <a id="req-sys-055"></a>REQ-SYS-055 | PHAROS shall read `config.resolved.toml` as a scenario and repeat the run. | Four rereads preserve bytes, cell hash and full configuration hash. Two fixed-dwell examples, rerun from resolved files without the dwell rule, and saved four-target `SCN-LOAD-BASE` copies reproduce the original result hashes. | [TST-ARC-016](02_system_architecture.md#tst-arc-016), [test_shell_engine.cpp](../../tests/unit/gui_engine/test_shell_engine.cpp) `[gui_engine][setup]` |

The [recording level](12_logs_manifest.md#tst-log-005) and the [GUI pace and worker count](03_execution_semantics.md#39-execution-control-and-threading) do not change results. The promise does not extend to other machines or clean rebuilds, which need [separate checks](03_execution_semantics.md#385-reproducibility-grades).

Results may differ across releases. Use separate folders for different builds because [resume](12_logs_manifest.md#1214-resume) rejects executable hash mismatches.

### 1.4.2 Performance targets

No acceptance limit applies to processing time per look (<a id="req-sys-056"></a>REQ-SYS-056), [performance reference campaign](../../campaigns/perf_reference.toml) duration (<a id="req-sys-057"></a>REQ-SYS-057), GUI frame rate or pacing accuracy (<a id="req-sys-058"></a>REQ-SYS-058), or peak memory per run (<a id="req-sys-059"></a>REQ-SYS-059).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-060"></a>REQ-SYS-060 | Wall-clock delays after dispatch shall preserve results. The [manifest digest](12_logs_manifest.md#eq-12-004) shall exclude `env`. | Three 2 ms delays preserve all stream digests and the result hash. Changing only `env` preserves the manifest digest. | [TST-RRM-019](08_resource_management.md#tst-rrm-019), [TST-LOG-018](12_logs_manifest.md#tst-log-018) |

[EQ-01-004](#eq-01-004) estimates how many looks PHAROS processes per simulated second. When jobs demand more beam time than there is, it scales search and tracking equally [A] to preserve the mix. PHAROS assumes zero beam switching time by default.

<a id="eq-01-004"></a>
**EQ-01-004 Look-processing rate for the overload demonstration** [D]

```math
\kappa=\min\left(1,\frac{1}{t_d(nk/T+1/T_s)}\right),\qquad
\lambda_{look}=\kappa\left(\frac{n}{T}+\frac{1}{T_s}\right).
```

Each of $`n`$ targets needs a $`k`$-dwell look every $`T`$ seconds. [Search](08_resource_management.md#eq-08-024) needs one dwell every $`T_s`$ seconds. With a common dwell length $`t_d`$ in seconds, serving a fraction $`\kappa`$ of each demand gives $`\lambda_{look}`$ looks per simulated second.

**[TV-SYS-004](#tv-sys-004).** With 1 ms dwells, 300 targets needing two dwells once a second and 600 search looks per 0.9996 s frame ($`T_s=0.001666`$ s) demand about 1.20024 s of beam time per second. The estimate gives $`\kappa\approx0.833167`$ and **750.05 looks per simulated second** [D].

<a id="eq-01-001"></a><a id="eq-01-002"></a><a id="eq-01-003"></a><a id="eq-01-006"></a><a id="eq-01-009"></a>
**EQ-01-001**, **EQ-01-002**, **EQ-01-003**, **EQ-01-006** and **EQ-01-009** cover timing measurements and have no public text.

<a id="eq-01-005"></a>
**EQ-01-005** (GUI lag and clock reset) is given by [EQ-13-010](13_gui.md#eq-13-010) and [EQ-13-011](13_gui.md#eq-13-011).

### 1.4.3 Portability and build

The [reference build](02_system_architecture.md#2101-tools-and-reference-toolset) needs no downloads after [setup](../../tools/build/README.md#toolchain).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-061"></a>REQ-SYS-061 | The default Release build shall use local dependencies. | Same acceptance as [REQ-ARC-040](02_system_architecture.md#req-arc-040). | Not tested in the public suite. |
| <a id="req-sys-062"></a>REQ-SYS-062 | The engine and command-line libraries shall isolate Win32 in the [platform layer](../../src/app/platform) and stay independent of Direct3D and GUI libraries. | [REQ-ARC-003](02_system_architecture.md#req-arc-003) covers Win32. Neither library links Direct3D or GUI libraries. | Not tested in the public suite. |

### 1.4.4 Licenses

The MIT license covers PHAROS code and first-party data. Documents marked `CC-BY-4.0` use CC BY 4.0. In the GUI, **About PHAROS** lists third-party components and points to their notices.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-063"></a>REQ-SYS-063 | The package shall retain third-party notices. | The [notice file](../../THIRD_PARTY_NOTICES) hash matches the repository copy. | [TST-ARC-023](02_system_architecture.md#tst-arc-023) |
| <a id="req-sys-064"></a>REQ-SYS-064 | The package shall include both licenses. | The [MIT](../../LICENSE) and [CC BY 4.0](../../LICENSES/CC-BY-4.0.txt) file hashes match the repository copies. | [TST-ARC-023](02_system_architecture.md#tst-arc-023) |
| <a id="req-sys-065"></a>REQ-SYS-065 | The repository and package shall exclude MathWorks examples and data files and MATLAB Coder output. | Same acceptance as [REQ-ARC-037](02_system_architecture.md#req-arc-037). | Not tested in the public suite. |

### 1.4.5 Separation of public and private material

All inputs in the released package are public. The registry names a source or design decision for every active model.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-066"></a>REQ-SYS-066 | The [package](02_system_architecture.md#2109-distribution) shall by default contain only `pharos.exe`, its notices, `README.txt`, the build's registry, schema, preset, scenario, campaign and test input folders, plus an empty `gui/` folder. | In a package copy, `SCN-BLAIR-T1` validates and finishes with `OK`. | [TST-ARC-023](02_system_architecture.md#tst-arc-023) (scenario only) |
| <a id="req-sys-068"></a>REQ-SYS-068 | Active registry entries shall cite a source or design decision. | Each has a nonblank citation or valid decision ID. Extensions can use local IDs. | [TST-SYS-007](#tst-sys-007) (fields only) |

### 1.4.6 Identity information

The manifest's `env` records processor and operating system but has no user name, computer name or network address fields.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-069"></a>REQ-SYS-069 | [Packaging](../../tools/build/bundle.ps1) shall reject executables containing the repository path or the build user's profile path. | Neither path occurs in UTF-8 or UTF-16LE with either slash direction. | Not tested in the public suite. |
| <a id="req-sys-071"></a>REQ-SYS-071 | The run manifest shall restrict `env` to [declared fields](12_logs_manifest.md#1271-fields). | The field set matches exactly. The CPU model and operating system match the platform. | [TST-LOG-017](12_logs_manifest.md#tst-log-017) |

Before sharing a run, look for names you want to keep private in the metadata of `config.resolved`, the input names in `config.files` and the external policy folder names in `tool.policy_folders`. [`gui/session.toml`](13_gui.md#1362-gui-session-file-not-simulation-configuration) can list recent scenario and result paths.

<a id="req-sys-070"></a>REQ-SYS-070 (wording of public files) has no public text.

### 1.4.7 Language

The GUI and source code use English.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-072"></a>REQ-SYS-072 | The [GUI](13_gui.md#1353-string-tables-and-language) shall use English. | The tested English labels match exactly. | [TST-GUI-015](13_gui.md#tst-gui-015) |
| <a id="req-sys-073"></a>REQ-SYS-073 | PHAROS source identifiers and comments shall use English. | A source review finds no exceptions. | Not tested in the public suite. |

### 1.4.8 Reliability and execution environment

Exit codes report outcomes and `DONE` records published runs. Supplied policies need no network.

<a id="eq-01-007"></a>
**EQ-01-007** is the [exit code rule EQ-02-003](02_system_architecture.md#eq-02-003).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-075"></a>REQ-SYS-075 | The command line shall report outcomes by exit code. | Without a higher-priority error, `--run` returns 0 for `OK`, 2 for `REJECTED` and 3 for any `ABORT_*`. | [TV-SYS-005](#tv-sys-005) |
| <a id="req-sys-076"></a>REQ-SYS-076 | Each published run shall record its final status. | As in [REQ-SYS-036](#req-sys-036), `DONE` gives status and manifest hash for every outcome. | [TST-SYS-024](#tst-sys-024) |
| <a id="req-sys-077"></a>REQ-SYS-077 | Simulation settings shall come from [declared inputs](10_scenarios.md#eq-10-001) and defaults, independent of environment variables, the Windows registry and user profiles. | Inputs follow the declared precedence. | [TST-SCN-002](10_scenarios.md#tst-scn-002) (precedence only) |
| <a id="req-sys-078"></a>REQ-SYS-078 | The supplied policies shall run offline with local inputs and output. | `SCN-BLAIR-T1` completes with `OK` without a network connection. | Not tested in the public suite. |

[Chapter 12](12_logs_manifest.md) covers [locks and interrupted overwrites](12_logs_manifest.md#1211-paths), [resume](12_logs_manifest.md#1214-resume) and [aggregation after a failed run](12_logs_manifest.md#12104-aggregation-rules).

### 1.4.9 Traceability and change control

Design decision records (ADRs) explain changes across releases.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-081"></a>REQ-SYS-081 | Published [identifiers](00_document_guide.md#06-identifiers) shall retain their meaning. | Each ID keeps its subject. | Not tested in the public suite. |
| <a id="req-sys-082"></a>REQ-SYS-082 | Changes to fixed requirements, defaults or tolerances shall have an ADR. | Each change has a matching record. | Not tested in the public suite. |

### 1.4.10 Result reproduction

The [README](../../README.md#reproduce-the-paper-results) gives both campaign commands and [Section 15.3.10](15_experiment_protocol.md#15310-output-formats) the output formats.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-sys-085"></a>REQ-SYS-085 | The paper archive shall identify inputs and outputs. | [provenance.txt](../../results/EXP-PAPER/provenance.txt) identifies the v1.0.0 code, executable, campaign hashes and run list hashes. [files.csv](../../results/EXP-PAPER/files.csv) gives table sizes and hashes. | [TST-SYS-030](#tst-sys-030) (test inputs only) |
| <a id="req-sys-086"></a>REQ-SYS-086 | The closed-loop test shall check for increases in root mean square errors in cross-range aim and target position as revisit periods grow on `SCN-ARC-SINGLE`. | Same acceptance as [REQ-VV-011](14_verification_validation.md#req-vv-011). | [TST-VV-014](14_verification_validation.md#tst-vv-014) |

The v1.1.0 campaign files name the dwell rule, so their hashes differ from those in `provenance.txt`. The [validation report](../validation.md#repeatability-and-paper-results) compares the 1,800 runs of v1.1.0 with the archive.

## 1.5 Acceptance and traceability

The indexes list system checks and vectors. [Chapter 14](14_verification_validation.md) defines the [statistical decisions](14_verification_validation.md#1473-statistical-decision-rules). The [validation report](../validation.md#finding-a-test) explains how to find a test by ID and [Section 14.10](14_verification_validation.md#1410-test-definitions) how to run it.

### 1.5.5 Tests delegated to CH14

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-sys-004"></a>TST-SYS-004 | In `SCN-BLAIR-T1` and `SCN-ARC-SINGLE`, (a) commands against a fresh prediction at the first dwell start and (b) pointing loss and scan gain recomputed from in-gate `dwells.csv` rows at recording level `L3`. | (a) Bitwise bearing, elevation, range and range rate. (b) Absolute error at most 10⁻⁹ dB each. | [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]`, also `[TST-RRM-007]` for (a) |
| <a id="tst-sys-007"></a>TST-SYS-007 | References of active entries and evidence for tagged defaults | Each active entry cites a source or decision. Each tagged default has evidence beyond `B` and `U`. | [verify.py](../../tools/registry/verify.py) `pu_registry_verify_owners` |
| <a id="tst-sys-009"></a>TST-SYS-009 | EDF with WMDD, groups of 3 and 2 targets, 30 s at recording level `L3` | One target row per resolved ID, exact 50 ms truth grid within each lifetime and valid links between looks and tracks | [test_multi_target.cpp](../../tests/unit/app/test_multi_target.cpp) `[app][multi]` |
| <a id="tst-sys-011"></a>TST-SYS-011 | Three jobs under CLASSFP and default EDF. EDF with and without CLASSFP on `SCN-LOAD-BASE` at run index 0. Policy creation, editing, refusal and removal. | Exact job IDs and start times in µs, equal result hashes, unchanged files on refusal and original files after removal | [test_dispatch.cpp](../../tests/plugin/test_dispatch.cpp) `[extension-order][TST-SYS-011]` (`plugin_example_dispatch`), [test_workflow.py](../../tests/plugin/test_workflow.py) `plugin_example_equal_weights`, `plugin_policy_files` |
| <a id="tst-sys-012"></a>TST-SYS-012 | Plug-in list against registrations and built-in metadata against the registry | Exact IDs in order, matching layers and parameter declarations, no registration errors | [test_commands.cpp](../../tests/unit/cli/test_commands.cpp) `[cli][list]`, [test_staging_runs.cpp](../../tests/unit/registry/test_staging_runs.cpp) `[registry][staging]` |
| <a id="tst-sys-024"></a>TST-SYS-024 | [Exit codes](#tv-sys-005), `DONE` for each status, blocked final files and a simulated `ABORT_USER` in a campaign | Exact status and manifest file hash, no publication with blocked files and retry of the stopped run alone | [test_status_matrix.cpp](../../tests/unit/logs/test_status_matrix.cpp) `[logs][matrix]`, [test_error_paths.cpp](../../tests/unit/logs/test_error_paths.cpp) `[logs][errors]`, [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[REQ-LOG-025]` |
| <a id="tst-sys-030"></a>TST-SYS-030 | Archive inventory and provenance for test inputs | Exact file set, sizes, hashes and provenance bytes. The inventory omits its own hash. | [test_paper_tables.py](../../tools/exp/test_paper_tables.py) `test_archive_contents` |

These IDs refer to checks defined elsewhere.

| ID | Where the check is defined |
|---|---|
| <a id="tst-sys-001"></a>TST-SYS-001 | [TST-ARC-023](02_system_architecture.md#tst-arc-023) |
| <a id="tst-sys-002"></a>TST-SYS-002 | [TST-ARC-005](02_system_architecture.md#tst-arc-005) |
| <a id="tst-sys-003"></a>TST-SYS-003 | [TST-ARC-008](02_system_architecture.md#tst-arc-008), [TST-ARC-009](02_system_architecture.md#tst-arc-009) |
| <a id="tst-sys-005"></a>TST-SYS-005 | [REQ-SYS-010](#req-sys-010) |
| <a id="tst-sys-006"></a>TST-SYS-006 | [REQ-SYS-012](#req-sys-012), [REQ-SYS-014](#req-sys-014) |
| <a id="tst-sys-008"></a>TST-SYS-008 | [REQ-SYS-018](#req-sys-018) |
| <a id="tst-sys-010"></a>TST-SYS-010 | [TST-GUI-005](13_gui.md#tst-gui-005) |
| <a id="tst-sys-020"></a>TST-SYS-020 | [TST-ARC-023](02_system_architecture.md#tst-arc-023) |
| <a id="tst-sys-023"></a>TST-SYS-023 | [TST-GUI-015](13_gui.md#tst-gui-015) |
| <a id="tst-sys-029"></a>TST-SYS-029 | [TST-GUI-014](13_gui.md#tst-gui-014) |
| <a id="tst-sys-032"></a>TST-SYS-032 | [REQ-SYS-087](#req-sys-087), [REQ-SYS-029](#req-sys-029) |
| <a id="tst-sys-034"></a>TST-SYS-034 | [REQ-SYS-089](#req-sys-089) |
| <a id="tst-sys-035"></a>TST-SYS-035 | [REQ-SYS-090](#req-sys-090) |
| <a id="tst-sys-036"></a>TST-SYS-036 | [REQ-SYS-091](#req-sys-091), [REQ-SYS-035](#req-sys-035) |

No public test covers <a id="tst-sys-013"></a>TST-SYS-013 (build without MATLAB), <a id="tst-sys-014"></a>TST-SYS-014 (MATLAB version behind stored reference values), <a id="tst-sys-015"></a>TST-SYS-015 (processing time per look), <a id="tst-sys-016"></a>TST-SYS-016 (campaign time limit), <a id="tst-sys-017"></a>TST-SYS-017 (GUI timing limits), <a id="tst-sys-018"></a>TST-SYS-018 (peak memory), <a id="tst-sys-019"></a>TST-SYS-019 (clean offline build), <a id="tst-sys-021"></a>TST-SYS-021 (repository classification), <a id="tst-sys-022"></a>TST-SYS-022 (private information), <a id="tst-sys-025"></a>TST-SYS-025 (hidden inputs and blocked network), <a id="tst-sys-028"></a>TST-SYS-028 (rerun from the manifest alone) and <a id="tst-sys-031"></a>TST-SYS-031 (delay, pointing error and missed detections under multi-target overload).

### 1.5.6 Test vectors

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-sys-001"></a>TV-SYS-001 | [Item ID syntax](00_document_guide.md#061a-format-checks) for model and algorithm versions | Exact acceptance or refusal | [test_regtool_fields.cpp](../../tests/unit/registry/test_regtool_fields.cpp) `[registry][regtool]`, [test_template.cpp](../../tests/unit/plugin_route/test_template.cpp) compile-time assertions |
| <a id="tv-sys-004"></a>TV-SYS-004 | Proportional reduction and rates in the [fixed-dwell example](#eq-01-004) | Relative $`10^{-6}`$ against the rounded values | [TV-GUI-007](13_gui.md#tv-gui-007) |
| <a id="tv-sys-005"></a>TV-SYS-005 | [Exit code precedence](02_system_architecture.md#24b6-exit-codes), including campaign interruption with unstarted runs | Exact integers | [TV-ARC-003](02_system_architecture.md#tv-arc-003) |

No public test covers <a id="tv-sys-003"></a>TV-SYS-003 (fixed-period workload budget) or <a id="tv-sys-007"></a>TV-SYS-007 (processing time percentiles).

## 1.6 Open items

The list of open review questions has no public text.
