<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 15 Experiment protocol

Describes PHAROS v1.1.0.

A fair comparison isolates the effect of a scheduling policy on tracking. It meets three conditions.

1. **The policies face the same world.** They share targets, initial position reports (*cues*) and random number streams so neither policy draws an easier sample.
2. **Only the policy choice under study varies.** The radar, search, tracker and scoring rules stay the same. To compare job order, both policies can request observations (*looks*) from one *static revisit table* of periods by range.
3. **The run plan is fixed in advance.** Before the first run, choose the number of runs or the rule for adding more. Account for every run, including stops and rejections.

The two campaigns of the [PHAROS paper](../../README.md#citation) illustrate these rules.

| What you want to know | Section |
|---|---|
| How do I set up a fair comparison? | [Procedure](#1503-procedure-order) and [fairness rules](#1521-fairness-rules) |
| How do I add my own policy? | [Your campaign](#1525-experiments-defined-elsewhere) |
| What do I fix before the runs and report afterward? | [Common protocol](#151-common-protocol) |
| Where do the static periods come from, and how do I make my own table? | [Calibration](#inf-edfcal-v1) and [diagnostics](#15112-rule-tokens) |
| What exactly did the paper run? | [Policies and parameters](#1535-policies-and-shared-rules) and [campaign settings](#1537a-reduced-paper-campaigns) |
| How are the paper tables built and checked? | [Audit](#1519-published-tables), [comparisons](#1539-descriptive-comparisons-and-observations) and [formats](#15310-output-formats) |
| How precise are the differences? | [Statistical analysis](#155-statistical-analysis) |
| How are the calibration and the paper tools tested? | [Test vectors and tests](#157-test-vectors-and-tests) |

## 15.0 Overview

### 15.0.1 Experiments and the registry item

A *campaign* runs simulations over a grid of settings. An *axis* varies a setting such as target count. An *arm* specifies one policy configuration. An arm at one combination of axis values is a *cell*. One simulation of a cell is a *run*.

The [two paper campaigns](#1537a-reduced-paper-campaigns) compare six arms at five target counts. In the paper tables, the `world` column gives the search setting, or *search world*, as `NONE` (without search) or `SCHEDULED-300` (with search). The [paper archive](../../results/EXP-PAPER/provenance.txt) identifies the v1.0.0 build.

| ID | Question | Input | Published results |
|---|---|---|---|
| `EXP-ALG-LADDER-PAPER` | How do the policies perform without search? | [Campaign without search](../../campaigns/exp_alg_ladder_paper.toml) | [Paper tables](../../results/EXP-PAPER/files.csv) for `NONE` |
| `EXP-ALG-SCHED-PAPER` | What changes when search competes for the antenna? | [Campaign with search](../../campaigns/exp_alg_sched_paper.toml) | Tables for `SCHEDULED-300` and [differences from `NONE`](../../results/EXP-PAPER/search.csv) |
| `EXP-CAL` | What period should a static policy request in each range band? | [Calibration settings](../../experiments/exp_cal/edfcal.toml) | [Calibration records](../../results/EXP-CAL) for v1.1.0 |

[Chapter 10](10_scenarios.md#1062-standard-presets) lists the other supplied campaigns.

### 15.0.2 Notation

One look is one job on the antenna, even if it spans several transmit-and-receive intervals (*dwells*). Times are in microseconds (µs) unless otherwise stated. The [evidence tags](00_document_guide.md#010-evidence-tags-and-evidence-types) [A], [D] and [P] mark design assumptions, derived or tested results and support from a primary source. An `ADR` number names a design decision.

| Symbol | Meaning |
|---|---|
| $`M,r`$ | Master seed and run index |
| $`n,w`$ | Target count and search world |
| $`R,T,k`$ | Slant range in meters, static revisit period and number of dwells per look |
| $`k^{decl},T^{tgt}`$ | *Class dwell count*, the dwells per look set for the target's class (`track_class.<class>.dwells`), and *design period*, the intended mean time between detections in the calibration |
| $`t_{\min},t_{\max}`$ | Shortest and longest dwell lengths |
| $`T_{min},T_{end}`$ | Minimum time between starts of looks on one track and run end time |
| $`\rho_s`$ | Nominal share of beam time for search |
| $`e`$ | [Metric number](11_evaluation_metrics.md#111010-metric-ordinals-and-aggregation-forms) |

### 15.0.3 Procedure order

A policy comparison takes five steps. The [README](../../README.md#reproduce-the-paper-results) gives the commands for the paper campaigns.

1. Choose a baseline and what to vary. A static baseline needs a [static revisit table](#1522-static-design-family).
2. Specify one [arm per policy configuration](#1525-experiments-defined-elsewhere), the axes, the comparisons (`[[pair]]`) and the [run plan](#1514-repetition-counts). Set `campaign.arm_role` = `POLICY`, because PHAROS checks the fairness of a campaign only then.
3. Check the campaign file with `pharos.exe --validate`. It reports [fairness violations](#1521-fairness-rules) and shows each cell's [estimated load](#1533-load-axis-and-search-worlds) when the base scenario supplies a usable table for every target class.
4. Run the campaign with one executable in a new output folder and [keep the files](#1518-outputs-and-retention) for verification.
5. [Account for every run](#1515-exclusions) that did not finish with status `OK`. For each pair and metric in `batch_pairs.csv`, check that `comparable` = 1 before interpreting the [difference and its interval](11_evaluation_metrics.md#11107-paired-comparisons).

The paper procedure adds an [audit](#1519-published-tables) of both campaign folders before producing the tables.

## 15.1 Common protocol

### 15.1.2 Master seed and common random numbers

*Common random numbers* let two policies face the same targets and cues in each run. All cells that run share a master seed $`M`$ and start with the [same run indices](03_execution_semantics.md#362-run-indices-and-cells). To compare two arms at the same axis positions, pair their [first-stage runs](11_evaluation_metrics.md#paired-runs) by $`(M,r)`$.

[Measurements can still differ](03_execution_semantics.md#363-what-crn-does-and-does-not-guarantee) when the policies observe a target at different times. By default, the first look to receive an echo from a target draws the same [fluctuation](05_target_models.md#mdl-tgt-rcscorr-v1) under both policies, whenever it happens and whichever track it serves. So do the second and every later one. Receiver noise depends on the dwell start, the dwell's position in the look and the range bin's position in the [gate](06_radar_sensor_model.md#mdl-rad-range-v1).

Repeating an `OK` run under the [same execution conditions](03_execution_semantics.md#eq-03-001) gives the same full result hash ([repeatability tests](14_verification_validation.md#1464-determinism-crn-and-cross-build-reproducibility)). The hash includes evaluation, which can change between releases. To [compare v1.1.0 with the paper archive](../validation.md#repeatability-and-paper-results), match runs by campaign, cell and index. Compare the first 16 hexadecimal digits of the *stream digests*, the hashes of the target world (`truth`), schedule (`timeline`), measurements (`meas`) and tracks (`track`), with [stream_hashes.csv](../../results/EXP-PAPER/stream_hashes.csv).

### 15.1.4 Repetition counts

The [run plan](11_evaluation_metrics.md#111011-sample-size-rules) depends on whether you want an estimate or a decision about a failure limit.

| Purpose | Run plan per cell |
|---|---|
| Estimate metrics (`LOOK`) | The count is fixed by `evaluation.stat.runs_look_metric`, with a default of 50. |
| Test a failure limit (`DECISION`) | The default [two-stage rule](11_evaluation_metrics.md#11106-two-stage-sampling) starts with 200 runs. Only a cell still `UNDECIDED` on overall failure ($`e=1`$) adds 800 runs for a total of 1,000. |

For a reported confidence interval, [Section 11.10.4](11_evaluation_metrics.md#11104-run-level-bootstrap) recommends at least 30 runs and more if a conclusion depends on the interval's width.

### 15.1.5 Exclusions

A stop or rejection is part of the result. Report counts, indices and causes by cell without substituting other indices or discarding outliers. Before a retry replaces a run folder, save the [status](12_logs_manifest.md#1213-completion-and-done) from `DONE` and the cause from `manifest.json` (`validation` for a rejection, `run.stop.rule` for a stop).

Report stops caused by the environment, such as a failed write or a user interruption, separately from stops that PHAROS treats as deterministic, such as a plug-in error. [Resume](12_logs_manifest.md#alg-12-2) retries an environment stop automatically and a deterministic one only with `--rerun-aborted`. PHAROS [cannot aggregate](12_logs_manifest.md#alg-12-5) while an environment stop remains. Stopped and rejected runs count differently in [decisions](11_evaluation_metrics.md#11106-two-stage-sampling) and [paired comparisons](11_evaluation_metrics.md#paired-runs).

**The paper tables require every run to be `OK`.** Any other status stops export. Even with status `OK`, one run marked [exploratory](10_scenarios.md#1016-variant-selection-exploratory-flags-and-purpose), for example for an experimental setting, excludes its cell from the estimates.

### 15.1.6 Registry defaults and experiment arms

An arm need only specify its overrides. The base scenario, its presets and the [defaults](01_requirements.md#118-default-assumptions-that-affect-results) supply values the campaign leaves open. Make shared settings explicit in `campaign.set` if they affect your conclusion, as in the [paper campaigns](#1537a-reduced-paper-campaigns).

### 15.1.7 Shared world

All arms share the waveform, dwell length rule, search, sensor, tracker, initial looks and minimum spacing between looks on one track. By default, a look can receive [echoes from other targets](06_radar_sensor_model.md#mdl-rad-multitgt-v1).

After a cue, PHAROS requests [initial looks](07_tracker_track_management.md#mdl-trk-init-v1). By default, each has one dwell and a relative deadline of 100 ms, and the tracker confirms a track on the eighth position measurement within 12 looks.

For a confirmed track, [the policy decides](01_requirements.md#134-common-rules-for-policy-comparison) on periods, deadlines, job order, dwell counts and whether and when to retry after a missed detection. It can [preview the cost of a look](08_resource_management.md#look-preview) and, with permission, end service. PHAROS enforces [minimum spacing](08_resource_management.md#eq-08-002) and applies one [release rule](08_resource_management.md#alg-8-2) to all periodic requests.

### 15.1.8 Outputs and retention

Keep the campaign file, base scenario, presets and any `--set` overrides with the hashes of the executable and registry. Retain every run folder unchanged for [resume](12_logs_manifest.md#alg-12-2) and [aggregation](12_logs_manifest.md#alg-12-5). Publishing the paper tables also requires the launch log, `campaign_manifest.json` and the five [batch files](12_logs_manifest.md#1210-campaign-outputs).

### 15.1.9 Published tables

**The audit checks the folders against the declared experiment.** It does not recompute the campaign estimates. The launcher in [campaign_check.py](../../tools/exp/campaign_check.py) starts a campaign only if the executable has the expected SHA-256 hash. It records the command, working directory, input and executable hashes, times and exit code in the launch log.

The table generator, [paper_tables.py](../../tools/exp/paper_tables.py), checks each folder against its input file and the campaigns against each other. The first mismatch stops export.

| Question | Required agreement |
|---|---|
| Is this the declared experiment? | The campaign, base scenario, presets, settings, arms, pairs and target counts match the paper design. Every planned run is present and [finished successfully](#1515-exclusions). |
| Did one program make all runs? | The executable hash, source version and registry hash agree throughout. The launch log covers both campaigns, each with a successful final launch. |
| Do the records agree? | Each `DONE` matches its manifest. The [batch files](12_logs_manifest.md#1210-campaign-outputs) match the recorded hashes and row counts. Each declared pair has all runs in common. |
| Do the two campaigns belong together? | Corresponding cells have the same policy and target count. Both campaigns use the same base files, master seed and run indices. |

A missing [model card](12_logs_manifest.md#inf-modelcard-v1) stops the audit. When the files pass these checks, the table generator keeps the run hashes and records each omission and its reason in [exclusions.csv](../../results/EXP-PAPER/exclusions.csv).

| `kind` | Reason for omission |
|---|---|
| `run` | The build reported source changes or no tag, the run was exploratory or the model card did not give `- Standard options only: yes` as its only answer. |
| `cell` | The estimate includes an ineligible run or a cell row is exploratory. |
| `measure` | The cell estimate is undefined. |
| `pair` | A cell is ineligible, the pair is exploratory, a metric fails a [ranking condition](#1521-fairness-rules) other than search service, or the difference is undefined. |
| `world_difference` | Either cell is ineligible, a metric condition fails or an estimate is undefined, including accuracy on [common targets](#1539-descriptive-comparisons-and-observations). |

**A search shortfall alone leaves the difference in the table.** The row reports `search_share_low` = 1 and both measured occupancies. The difference is descriptive and cannot support a ranking.

The paper archive omits 10 comparisons of tracking deadline misses (metric 27) in each campaign because [two candidates change the request rule](#1539-descriptive-comparisons-and-observations). Without search, all 25 comparisons of search deadline misses (metric 87) are undefined. Of 375 planned differences per campaign, [paired.csv](../../results/EXP-PAPER/paired.csv) therefore contains 340 without search and 365 with search [D].

For a [spot check](../../README.md#reproduce-the-paper-results), [paper_rehash.py](../../tools/exp/paper_rehash.py) repeats a sample of runs or reads their saved manifests and [compares the hashes](#1512-master-seed-and-common-random-numbers) with the archive.

### 15.1.10 Requirement

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exp-004"></a>REQ-EXP-004 | Under the [repeatability conditions](03_execution_semantics.md#eq-03-001), `OK` runs with the same $`M,r`$ and identical resolved inputs apart from `evaluation.stat.*` shall have the same result hash across campaigns. | Copy a campaign with a different `campaign.id` and different `evaluation.stat.*` values. Full result hashes agree for every common index of corresponding cells. | Not tested in the public suite. [TST-ARC-005](02_system_architecture.md#tst-arc-005) compares a campaign cell with a single run. |

### 15.1.12 Rule tokens

The calibration command, [edf_calibrate.py](../../tools/exp/edf_calibrate.py), reports errors on standard error. It writes files only after all tables pass its checks.

| Diagnostic | Exit code | Condition |
|---|---|---|
| <a id="edfcal_file"></a>`E-CFG EDFCAL_FILE` | 2 | The settings, scenario, preset or generated table breaks an [input or format rule](#calibration-input). This includes a nonnumeric band edge. For a [checked scenario value](#calibration-checks) outside its schema range, the message names the [rule](10_scenarios.md#1052-rule-list). |
| <a id="edfcal_grid"></a>`E-CFG EDFCAL_GRID` | 2 | The numeric array `edfcal.band_edges_m` violates the [grid limits](#calibration-input). |
| `E-NUM` | 1 | An iteration or series fails to finish within its limit, the link constant, broadside sum or design signal-to-noise ratio in [EQ-15-039](#eq-15-039) cannot be computed as a positive finite number, or a number to write is nonfinite. One example is `radar.pt_w` = `1e300`. |
| `E-IO` | 1 | Creating an output directory or writing an output file fails. Earlier files can remain. |

## 15.2 Fair comparison and external experiments

### 15.2.1 Fairness rules

A fair comparison holds everything outside the policy fixed. With `campaign.arm_role` = `POLICY`, PHAROS [compares the resolved settings](10_scenarios.md#1086-execution-and-resumption) of cells to be run at the same axis positions, such as two arms at the same target count. For example, changing the weight of class `aircraft` from 1 in cell 0 to 3 in cell 2 gives `E-CFG CFG_FAIRNESS campaign:c0 track_class.aircraft.weight = 1: differs from cell 2 (3) outside the policy keys`.

To isolate *dispatch* (the choice of the next job), the arms must share the [layer L1 request rule](08_resource_management.md#861-layers), which sets the requested timing and the dwell count of each tracking look.

| Rule | Why | Automatic check | Author's responsibility |
|---|---|---|---|
| <a id="f1"></a>F1 Same world | A different sensor, tracker or target population changes the task. | PHAROS rejects differences outside the [permitted settings](10_scenarios.md#1086-execution-and-resumption). | Fix the [world](#1517-shared-world) and compare `truth` digests. Check shared inputs across campaigns. |
| <a id="f2"></a>F2 Same information | Access to true motion gives a policy an advantage. | The [truth firewall](02_system_architecture.md#23-truth-firewall) withholds true states and target identities. Enabling the [oracle](02_system_architecture.md#233-oracle-exception) for true acceleration makes a run exploratory. | Use the policy interface with the oracle disabled. |
| <a id="f3"></a>F3 Same tuning budget | A wider parameter search can favor one arm. | PHAROS does not check the budget. | Allow equal budgets and disclose [how you selected settings](#1523-tuning). |
| <a id="f4"></a>F4 Same look composition | More dwells affect detection and beam time. | Waveform, dwell rule and permissions must match. Requesting another dwell count than the target's class sets requires [permission `K`](08_resource_management.md#863-prohibited-actions-and-policy_may_change). | Fix $`k`$ unless it is under study. Report mean dwells per tracking look. |
| <a id="f5"></a>F5 Same overhead rule | Charging time for decisions can delay jobs. | The overhead model may differ. | Fix the [cost model](#1536-policy-decision-time) unless testing it. |
| <a id="f6"></a>F6 Common random numbers | One arm could draw easier targets. | All cells that run share the master seed and the [first-stage run indices](03_execution_semantics.md#362-run-indices-and-cells). | Keep target and cue settings equal. |
| <a id="f7"></a>F7 Same evaluation | Different scoring rules or targets can change measured errors. | Scoring settings must match. By default, [paired position and velocity errors](11_evaluation_metrics.md#eq-11-023) use only targets that failed under neither policy. | Report retained counts and failures. Check the ranking conditions. |
| <a id="f8"></a>F8 Static design family | Periods affect workload. | PHAROS does not select the baseline for you. | Explain the [baseline](#1522-static-design-family) and keep its table. |
| <a id="f10"></a>F10 Complete disclosure | Omissions can change conclusions. | Outputs record status and exploratory flags. | Account for all arms, comparisons, exclusions and exploratory results. |

**What may differ.** Arms may change the policy plug-ins and their parameters, the decision overhead model and a track class's dwell count. [Section 10.8.6](10_scenarios.md#1086-execution-and-resumption) lists the keys.

**What can be ranked.** Validation alone does not establish comparability. If the share of beam time used or reserved for search falls below 99% of the nominal share in either cell, tracking may have gained time at the expense of search. No metric can then rank the pair. The request rule sets deadlines, so ranking by tracking deadline misses requires the same layer L1 request rule, parameters and class dwell counts. Postponed deadlines, canceled jobs and refused or dropped tracks can rule it out as well. The `comparable` column of `batch_pairs.csv` gives the [verdict for each pair and metric](11_evaluation_metrics.md#evl-comparable).

### 15.2.2 Static design family

The four static arms in the paper share the [`ladder` table](../../presets/std_edf_cal_ladder.toml), [calibrated](#inf-edfcal-v1) for a design period of 1 s. They differ only in dispatch. Arms may use different static periods or class dwell counts in one campaign, but [tracking deadline metrics cannot rank them](11_evaluation_metrics.md#evl-comparable). Compare overall failure, realized revisit intervals and tracking occupancy instead.

### 15.2.3 Tuning

Apart from the [static revisit table](#1535-policies-and-shared-rules), the paper arms use the defaults in [Chapter 09](09_scheduling_algorithms.md). For tuning, report the budget, settings tried, selection criterion, master seeds and run indices so readers can tell whether tuning and evaluation share runs.

### 15.2.5 Experiments defined elsewhere

To compare your own policy, add it as an arm in a [campaign file](10_scenarios.md#1081-schema). The [policy guide](../policy_guide.md#vary-target-count-and-seed) gives a complete example and commands to check and run it.

- Name the plug-ins and parameters in each arm. Static arms can inherit a common table from a preset of the base scenario.
- Put shared settings in `campaign.set`. For each comparison, specify a baseline, candidates and metric numbers in `[[pair]]`.
- Assign each setting only once per cell. Overlaps among `campaign.set`, an arm and the axes give `E-CFG CFG_CAMPAIGN_CONFLICT`.
- Keep the [policy source and build record](../policy_guide.md#checklist-before-publishing-results-obtained-with-a-policy) and [report the comparison details](../user_guide.md#what-to-report-with-a-comparison).

The [campaign audit](#1519-published-tables) can check your own folder ([command](../../README.md#reproduce-the-paper-results)). It expects the form of the [paper campaign files](../../campaigns/exp_alg_sched_paper.toml): `LOOK` cells, `target_group[ac].count` as the only axis, no exclusions, only `name` and `set` in each arm, `arms` in each pair, and `evaluation.stat.runs_look_metric` in `campaign.set`. Unless overridden there, the audit expects `logging.level = "L1"` and `logging.detail_runs_per_cell = 2`. It reads base presets only from `presets/` at the checkout root, so put a copy of your own table there. Only the paper designs qualify for the published tables, so read your differences in [`batch_pairs.csv`](11_evaluation_metrics.md#11107-paired-comparisons).

## 15.3 EXP-ALG: algorithm comparison

### 15.3.1 Purpose

The paper asks how job order and observation period affect tracking, with and without search. The campaign files and paper tables label two [descriptive comparisons](#1539-descriptive-comparisons-and-observations).

- **Between policies** (`H-ALG-102` in `[[pair]]` and `paired.csv`), the difference is the candidate minus `Static-EDF` at the same target count and in the same search world. Three candidates keep the static revisit table and change dispatch. Two keep earliest-deadline-first (EDF) dispatch and adapt the observation period.
- **Between search worlds** (`H-ALG-104` in `exclusions.csv`), the difference is `SCHEDULED-300` minus `NONE` for the same policy and target count.

### 15.3.2 Scenarios

Both [campaigns](#1537a-reduced-paper-campaigns) vary the size of group `ac` in [SCN-LOAD-BASE](../../scenarios/scn_load_base.toml). Targets appear 20–100 km away in the first 10 s, start inbound and maneuver at random. All arms in a campaign share the [target distributions](10_scenarios.md#1065-shared-aircraft-group-distribution) and [search load](10_scenarios.md#1066-scn-load-n).

### 15.3.3 Load axis and search worlds

The **scenario load** estimates the fraction of beam time a common static policy would request, even for an arm that chooses its own periods. Actual [beam occupancy](11_evaluation_metrics.md#eq-11-031) depends on the jobs served.

**Search.** `NONE` contributes zero. In `SCHEDULED-300`, 300 recurring [search jobs](08_resource_management.md#eq-08-024) each request one dwell of 1,000 µs per 999,600 µs frame. Their [nominal share](08_resource_management.md#eq-08-025) is $`\rho_s=300{,}000/999{,}600\approx0.300120`$ [D]. Search produces no detections, so delaying it can free beam time without delaying a cue.

**Tracking.** Every 50 ms the [load estimate](10_scenarios.md#1054-load-estimate-eq-10-018-eq-10-019) adds to $`\rho_s`$ the cost of one look divided by the band period for each live target in coverage. The band comes from true slant range and the base scenario's static revisit table, even if an arm changes the table. The paper arms share one estimate per target count, search world and run index.

**Load bands.** An average can hide a short overload, so the table generator uses the peak `scenario.load.max` from the `Static-EDF` manifest for run 0.

<a id="eq-15-011"></a>
**EQ-15-011 Underload and overload cell sets** [A] to leave room for initial looks at low load and identify peaks that reach the full beam time budget

```math
\begin{aligned}
\hat U^{max}_{scn}(n,w)&=\max_{0\le t\lt T_{end}}\hat U_{scn}(t),\\
\mathcal N_{under}(w)&=\{n:\hat U^{max}_{scn}(n,w)\le 0.6\},\\
\mathcal N_{over}(w)&=\{n:\hat U^{max}_{scn}(n,w)\ge 1\}.
\end{aligned}
```

At grid instant $`t`$, $`\hat U_{scn}(t)`$ is the [sampled load](10_scenarios.md#eq-10-019). Counts outside `underload` and `overload` fall in `middle`. The [load table](../../results/EXP-PAPER/load_bands.csv) lists the band for each count and search world.

**Example [D].** Search moves the 400-target cell from `middle` to `overload`. In the package folder, these commands print the estimates for that cell at run index 0 without starting a simulation.

```powershell
.\bin\pharos.exe --validate campaigns/exp_alg_ladder_paper.toml | Select-String '^cell=3 '
.\bin\pharos.exe --validate campaigns/exp_alg_sched_paper.toml | Select-String '^cell=3 '
```

Cell 3 is `Static-EDF` at 400 targets. Its `load_max` is 0.802247 without search and 1.102367 with search, rounded to six decimals. The increase equals $`\rho_s`$. On the same line, `load_estimate` is the mean.

A band gives no deadline guarantee. The paper campaigns use `LOOK` cells and therefore report no [capacity](11_evaluation_metrics.md#eq-11-027).

<a id="eq-15-036"></a>
**EQ-15-036 Additional no-search overload cells**

The [paper grid](#1537a-reduced-paper-campaigns) ends at 500 targets and uses no extension.

### 15.3.4 EXP-CAL: shared static period tables (INF-EDFCAL-v1)

<a id="inf-edfcal-v1"></a>
**EXP-CAL multiplies the [design period](#1502-notation) by the detection probability at each band's far edge, then rounds and limits the result.** Shorter periods give the radar more chances to detect distant targets.

INF-EDFCAL-v1 calculates the static revisit table without simulation. To isolate the effect of range, it assumes a look every $`T`$ µs, independent detections with probability $`P>0`$ per look and one track update per detection [A]. The mean wait is $`1/P`$ looks, so the mean update interval is $`T/P`$ [D]. Static arms share one table to isolate the effect of dispatch [A] (ADR-9010). Calibration guarantees neither track retention nor schedulability.

**When to recalibrate.** Make a new table when you change the radar settings, the look rule, the false-alarm probability, the echo fluctuation model, the bands, the class dwell count, the design radar cross section or the design period. Target counts and positions do not enter the calculation. With default radar settings and bands, two dwells per look, a design radar cross section of 1 m² and a design period of 1 s, you get the [`ladder` table](#calibrated-tables). The class default is one dwell, so set `dwells = 2` under `[track_class.aircraft]` in your scenario.

The [scenario file](../user_guide.md#write-a-scenario-file) must be inside the checkout. A missing preset stops calibration, so add it to `meta.presets` only after creating it.

1. Save the [calibration inputs](#calibration-input) in `my_cal.toml` at the checkout root. This example uses class `aircraft` in `scenarios/my_scenario.toml`.

   ```toml
   [[edfcal.table]]
   file = "presets/std_edf_cal_my_scenario.toml"
   world_scenario = "scenarios/my_scenario.toml"
   classes = ["aircraft"]
   design_rcs_m2 = 1.0
   target_period_us = 1_000_000
   ```

2. From the checkout root, run `python -I -B tools/exp/edf_calibrate.py my_cal.toml --out out/cal` with Python 3.11 or later.
3. Copy `out/cal/presets/std_edf_cal_my_scenario.toml` into `scenarios/presets/`, creating the folder if needed. In the scenario's `[meta]` table, set `presets = ["std_edf_cal_my_scenario"]` or append the name to the existing list. Remove any `[alg.edf.aircraft]` table from the scenario because it overrides the preset.
4. Check the scenario with `pharos.exe --validate scenarios/my_scenario.toml`. The static policy (`ALG-EDF-v1`) can now use the preset's periods. Repeat step 2 so that the [JSON record](#calibration-output) has the hash of the edited scenario.

<a id="alg-15-1"></a>
**Algorithm 15.1 EDF_CALIBRATE**

1. Check the [settings file](#calibration-input). For each entry in file order, combine the presets, scenario and `set` assignments and apply the [scenario checks](#calibration-checks).
2. For each requested class in order, verify that a target or group uses it, then check the band edges against all [grid limits](#calibration-input). In band order, compute the [design range](#eq-15-038), the [detection probability](#eq-15-039) there and the [period and dwell count](#eq-15-040).
3. Once all entries and their generated presets pass, write each preset and its [CSV and JSON records](#calibration-output) under `--out` in entry order.

<a id="eq-15-038"></a>
**EQ-15-038 Bands and design ranges** [A] to sample the weakest return in each band within the calibration range under default conditions

```math
\begin{aligned}
\mathcal B_j &=
\begin{cases}
\bigl[R^{lo}_j,R^{lo}_{j+1}\bigr) & j\lt N_B-1,\\
\bigl[R^{lo}_j,\infty\bigr) & j=N_B-1,
\end{cases}
&
R^{far}_j &=
\begin{cases}
R^{lo}_{j+1} & j\lt N_B-1,\\
R^{rx}_{max} & j=N_B-1,
\end{cases}\\
R^{rx}_{max} &= \bigl(c(t_{\min}/10^6-\tau_e)\bigr)\,0.5 .
\end{aligned}
```

The $`N_B`$ bands $`\mathcal B_j`$ start at $`R^{lo}_j`$ (`band_edges_m`, meters), indexed from zero. Each nonzero edge [begins a band](09_scheduling_algorithms.md#eq-09-004) and sets the previous band's design range $`R^{far}_j`$.

**The last design range is the shortest dwell's [receive limit](04_coordinates_earth.md#eq-04-037)** even under `BY-RANGE`. Use $`c=299{,}792{,}458`$ m/s, `radar.dwell_time_us` for $`t_{\min}`$ in µs and pulse duration $`\tau_e`$ in seconds. Do not round this limit.

With the default [range gain](06_radar_sensor_model.md#eq-06-002), the design signal-to-noise ratio (SNR) falls as $`1/R`$ below 30 km and as $`1/R^4`$ above it [D]. The calculation uses the far edge for any `radar.stc.exponent`.

<a id="eq-15-039"></a>
**EQ-15-039 Design SNR and look-detection probability** [D] using [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.8), and [Shnidman (2002)](C_references.md#shnidman2002required), eqs. (6)–(7) for noncoherent integration (`NCI`) [P]

```math
\begin{aligned}
\bar S^{des}(R)&=\frac{\Omega_0\,\tau_e\,\sigma^{des}\,G_{stc}(R)}{R^4}
\,\Sigma_0^4,\\
P^{des}_j&=P_d^{EXACT}\bigl(\bar S^{des}(R^{far}_j),k^{decl},P_{fa},
\text{fluctuation},\text{combination}\bigr).
\end{aligned}
```

A target of mean radar cross section $`\sigma^{des}`$ (`design_rcs_m2`, m²) lies at slant range $`R`$ on broadside, perpendicular to the antenna face. Each dwell has the same linear mean SNR $`\bar S^{des}`$. The calculation ignores motion and losses from pointing, scan and Doppler. The [projection](06_radar_sensor_model.md#eq-06-028) at broadside is 1.

- $`\Omega_0`$ is the [link constant](06_radar_sensor_model.md#eq-06-006), $`G_{stc}`$ the [range gain](06_radar_sensor_model.md#eq-06-002) and $`\Sigma_0`$ the [broadside sum](06_radar_sensor_model.md#eq-06-022). In binary64, evaluate the fraction in the order of [EQ-06-007](06_radar_sensor_model.md#eq-06-007), then multiply by $`\Sigma_0`$ four times. Prevent intermediate underflow or overflow.
- $`P_d^{EXACT}`$ uses the [N5 series](03_execution_semantics.md#3105-n5-pd-mixture-series-detection-probability) with the unmodified design SNR, the class dwell count $`k^{decl}`$ (`track_class.<class>.dwells`) and the [fluctuation model](05_target_models.md#mdl-tgt-rcsfluct-v1) selected by `models.MDL-TGT-RCSFLUCT-v1`.
- The [look rule](06_radar_sensor_model.md#mdl-rad-lookcomb-v1) applies the false-alarm probability $`P_{fa}`$ (`radar_control.pfa_lin`) once to the summed powers under `NCI`. Under `BLAIR-OR` it applies per dwell and any detection suffices.

<a id="eq-15-040"></a>
**EQ-15-040 Band periods and dwell counts** [A] to compensate for missed detections while keeping the class dwell count (ADR-9010)

```math
\begin{aligned}
T_j &= \min\!\left(T^{tgt},\max\!\left(100{,}000,T_{min},
\delta_T\,\mathrm{llround}\!\left(\frac{T^{tgt}P^{des}_j}{\delta_T}\right)\right)\right),\\
\delta_T &= 10{,}000\ \mu\mathrm{s},\qquad k_j=k^{decl}.
\end{aligned}
```

Multiply the design period $`T^{tgt}`$ (`target_period_us`, µs) by the unrounded look probability $`P^{des}_j`$, then divide by $`\delta_T`$ in binary64. Round to the nearest integer, ties away from zero, then multiply by the step in integer arithmetic.

Limit $`T_j`$ **after rounding**. Its lower limit is the larger of the [table minimum](09_scheduling_algorithms.md#923-parameters) of 100,000 µs and the same-track minimum $`T_{min}`$ (`radar.min_set_interval_us`). Its upper limit is $`T^{tgt}`$. Neither limit has to be a multiple of 10,000 µs. The 100,000 µs spacing default follows [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1 [P].

**Example [D].** The last band of `ladder` starts at 120 km. Its 0.76 s period aims for one update per second at the design range. With waveform 8 (93.6 µs pulse) and a 1,000 µs shortest dwell the limit is $`299{,}792{,}458(0.001-0.0000936)/2=135{,}865.9419656`$ m. For a 1 m² target, unit range gain, the published link constant and a broadside sum of about 1.0146247693,

```math
\bar S^{des}\approx
\frac{10^{25.76}\,(0.0000936)\,(1)\,(1)}{135{,}865.9419656^4}
(1.0146247693)^4\approx16.75156\quad(12.2406\ \mathrm{dB}).
```

For two `NCI` dwells sharing one Swerling case 3 (`SW3`) fluctuation, the [reference threshold](../../tools/python/ch15/ch15_edfcal_check.py) solves $`(1+\eta_2)\exp(-\eta_2)=P_{fa}=10^{-6}`$, giving $`\eta_2\approx16.688421`$. With $`u=\eta_2/(1+\bar S^{des})\approx0.940110`$, the probability is $`(1+u)\exp(-u)\approx0.7577776`$. Multiplying by 1,000,000 µs gives about 757,778 µs, rounded to [760,000 µs](../../results/EXP-CAL/calibration_ladder.csv) within the 100,000 to 1,000,000 µs limits. The mean interval is about 1.003 s.

<a id="calibrated-tables"></a>
**Supplied tables.** All use class `aircraft` and `SW3` with lower edges **0, 20, 40, 60, 80, 100 and 120 km** to compare periods at common ranges [A]. The 1 m² target and 1 s design period follow [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.2 and the approximate nonadaptive sampling interval on pp. 1-4 and 1-5 [P].

| File in `presets/` | Calibration scenario | Design period | Look rule | Dwells per look |
|---|---|---:|---|---:|
| [std_edf_cal_ladder.toml](../../presets/std_edf_cal_ladder.toml) | [SCN-LOAD-BASE](../../scenarios/scn_load_base.toml) | 1 s | `NCI` | 2 |
| [std_edf_cal_ladder_t05.toml](../../presets/std_edf_cal_ladder_t05.toml) | `SCN-LOAD-BASE` | 0.5 s | `NCI` | 2 |
| [std_edf_cal_ladder_t2.toml](../../presets/std_edf_cal_ladder_t2.toml) | `SCN-LOAD-BASE` | 2 s | `NCI` | 2 |
| [std_edf_cal_blair6.toml](../../presets/std_edf_cal_blair6.toml) | [SCN-BLAIR-T1](../../scenarios/scn_blair_t1.toml) | 1 s | `BLAIR-OR` | 1 |

[Section 10.6.2](10_scenarios.md#1062-standard-presets) lists the periods of each table and the scenarios that use it.

<a id="calibration-input"></a>
**Calibration input.** The [supplied settings](../../experiments/exp_cal/edfcal.toml) illustrate the UTF-8 TOML 1.0 format. Only these fields are allowed. Supply at least one `[[edfcal.table]]` entry, one per preset.

| Field in `[edfcal]` | Type | Rule |
|---|---|---|
| `band_edges_m` | Real array | The grid defaults to the [seven lower edges](#calibrated-tables) in meters. It must contain 1 to 16 finite values, starting at zero and increasing strictly. The last must be below each scenario's [receive limit](#eq-15-038). |

| Field in `[[edfcal.table]]` | Type | Rule |
|---|---|---|
| `file` | String | Unique output path `presets/std_edf_cal_<name>.toml` under `--out`. The name matches `[a-z0-9_]+`. |
| `world_scenario` | String | Existing file with `meta.kind` = `"SCENARIO"`. Use a relative path inside the repository, from its root, without a drive prefix. |
| `set` | Array of assignments | The overrides apply in order. The default is `[]`. |
| `classes` | String array | The list must be nonempty, with distinct names matching `[a-z][a-z0-9_]{0,31}`. Each class must occur in a target or group. |
| `design_rcs_m2` | Real number | Mean cross section in m², greater than zero and at most 1,000. |
| `target_period_us` | Integer | Design period from the [period lower limit](#eq-15-040) through 10,000,000 µs, inclusive. |

Real inputs accept integers of magnitude at most $`2^{53}`$. Each `set` entry has a string `key` and a `value` only, as in `{ key = "models.MDL-RAD-LOOKCOMB-v1", value = "NCI" }`. Each `key` names one [setting](10_scenarios.md#1013-configuration-paths-and-selectors) that a [campaign](10_scenarios.md#1081-schema) may assign and may occur only once. The calibration command refuses a whole table as an assignment.

<a id="calibration-checks"></a>
**Resolution and checks.** The calibration command applies presets, the scenario and `set` in [that order](10_scenarios.md#1014-resolution-order-eq-10-001). It checks `presets/` beside the scenario first, then at the checkout root. The [packaged simulator](10_scenarios.md#1012-metadata-table-meta-and-file-locations) uses the package folder for the second location. A [resolved file](../user_guide.md#where-the-static-observation-periods-come-from) already contains its preset values, so the command skips lookup.

The command checks only the values it reads against the [schema](10_scenarios.md#1017-schema-definition-and-file) and the following rules. Use `pharos.exe --validate` with the same overrides for the rest.

- The dwell length and counts must meet the [dwell limits](10_scenarios.md#1052a-cross-key-rules-cfg_cross_key-s2), and the shortest dwell must fit any active [search grid](08_resource_management.md#8163-e-cfg-combinations).
- Every target and group must use a standard or declared [class](10_scenarios.md#1025-track_classclass). Its dwell count must be between 1 and `radar.max_dwells_per_look`, even if `classes` omits it.
- The [combination rules](10_scenarios.md#1052-rule-list) exclude `OU-GRID` with `SW2` or `SW4`. They exclude `IPDA-PDA` with `BLAIR-OR` when the maximum dwell count for that check is at least two.

<a id="calibration-output"></a>
**Preset and record formats.** Each entry yields a preset and two records of its calculation, all in UTF-8 without a byte order mark and with one LF at the end of each line. The [`ladder` preset](../../presets/std_edf_cal_ladder.toml) has the following exact contents. Other presets use their own `<name>` in place of `ladder`.

```toml
# SPDX-License-Identifier: MIT
# presets/std_edf_cal_ladder.toml -- shared static period table (CH15 15.3.4)
# Written by tools/exp/edf_calibrate.py (INF-EDFCAL-v1). Do not edit by hand.
[meta]
kind = "PRESET"
format_version = "1.0"
title = "Shared static period table: table ladder"
description = "Calibration record: results/EXP-CAL/calibration_ladder.json"

[alg.edf.aircraft]
band_edges_m = [0.0, 20000.0, 40000.0, 60000.0, 80000.0, 1e+05, 120000.0]
period_us = [1000000, 1000000, 1000000, 990000, 970000, 880000, 760000]
k = [2, 2, 2, 2, 2, 2, 2]
```

Class tables appear in `classes` order, each after a blank line. The lower edges are [TOML reals](12_logs_manifest.md#1224-real-numbers-in-toml-output). A table written by hand can vary the dwell count by band, with [permission `K`](08_resource_management.md#863-prohibited-actions-and-policy_may_change) required for any count that differs from the class dwell count.

The [records](../../results/EXP-CAL) share the stem `results/EXP-CAL/calibration_<name>`. The CSV has one row per class and band, in class order then band order, below this header.

```text
class,band,lower_edge_m,far_edge_m,snr_db,p_look,T_us,k
```

`snr_db` is $`10\log_{10}\bar S^{des}`$ at `far_edge_m` and `p_look` is the probability for the whole look. Write the real values in both records with [EQ-12-001](12_logs_manifest.md#eq-12-001).

The [JSON record](../../results/EXP-CAL/calibration_ladder.json) uses the [layout of the manifests](12_logs_manifest.md#1223-json) and the following field order.

| Fields in order | Contents |
|---|---|
| `table_file`, `table_sha256` | Output path from `file` and SHA-256 of the preset bytes. |
| `world_scenario`, `world_scenario_sha256`, `set` | Input path, SHA-256 of that scenario file's bytes and ordered assignments, `key` before `value`. |
| `waveform`, `classes` | Waveform ID and an array of objects with `class` followed by `k`. |
| `edfcal`, `edfcal_sha256` | Object containing `band_edges_m` after defaulting, then SHA-256 of the **entire settings file**. |
| `design_rcs_m2`, `target_period_us` | Design inputs of this entry. |
| `tool` | Object with `code_tag` followed by `code_commit`. |

The `tool` object identifies the [source revision](02_system_architecture.md#2102-cmake-configuration), so it can differ between a published record (`code_tag` = `"v1.1.0"`, `code_commit` = `null`) and one you regenerate.

<a id="freezing-and-use"></a>
**Freezing and use**

1. **Generate before comparison.** The [user guide](../user_guide.md#where-the-static-observation-periods-come-from) gives the command and a line comparison for `ladder`.
2. **Check the files.** Compare regenerated presets and CSVs [byte for byte](../validation.md#static-revisit-tables) with the supplied files and compare JSON fields except `tool`. Keep settings, preset and records together.
3. **Share the load reference.** All arms use the [base scenario's table](#1533-load-axis-and-search-worlds) for the load estimate.
4. **Share the request table across static arms.** An `ALG-EDF-v1` arm can inherit a preset from the base scenario. The paper campaigns also specify the three `ladder` arrays in each static arm, so repeating them in `campaign.set` would give [`E-CFG CFG_CAMPAIGN_CONFLICT`](10_scenarios.md#1081-schema). Each used class needs its own table. In [SCN-LOAD-W2-BASE](../../scenarios/scn_load_w2.toml), `aircraft_w10` inherits from `aircraft` and repeats its arrays.

**Record of INF-EDFCAL-v1** ([registry](../../registry/exp.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (only variant) [A] for a common design point across dispatchers. |
| Domain and errors | [Diagnostics and exit codes](#15112-rule-tokens) distinguish input, numerical and output errors. A failed check or calculation writes no file. |
| Code | [Calibration command](../../tools/exp/edf_calibrate.py) and [reference calculation](../../tools/python/ch15/ch15_edfcal_check.py) |
| Tests | [TV-EXP-015](#tv-exp-015), [TV-EXP-016](#tv-exp-016) and [TST-EXP-010](#tst-exp-010) |

### 15.3.5 Policies and shared rules

Each candidate changes one [policy layer](08_resource_management.md#861-layers) from `Static-EDF`. Layer L1 requests the next look and layer L2 selects an eligible job. Without a layer L2 plug-in, PHAROS uses non-preemptive EDF dispatch.

| Campaign arm | Graphical interface and [README](../../README.md) | `policy.plugins` in order | Layer changed | Rule |
|---|---|---|---|---|
| `Static-EDF` | **Static+EDF** | [`ALG-EDF-v1`](09_scheduling_algorithms.md#alg-edf-v1) | Baseline | Request by range band and dispatch by EDF. |
| `Static-WMDD` | **Static+WMDD** | `ALG-EDF-v1`, [`ALG-WMDD-v1`](09_scheduling_algorithms.md#alg-wmdd-v1) | L2 | Divide the larger of job duration and time to deadline by job weight. Take the smallest result. |
| `Static-TB` | **Static+TB** | `ALG-EDF-v1`, [`ALG-TB-v1`](09_scheduling_algorithms.md#alg-tb-v1) | L2 | Take the earliest due time at the highest eligible priority. |
| `Static-HPEDF` | **Static+HPEDF** | `ALG-EDF-v1`, [`ALG-HPEDF-v1`](09_scheduling_algorithms.md#alg-hpedf-v1) | L2 | Maximize the weighted sum of deadline and observation-type ranks. |
| `VKB-EDF` | **VKB+EDF** | [`ALG-VKB-v1`](09_scheduling_algorithms.md#alg-vkb-v1) | L1 | Base the interval on predicted angular uncertainty relative to beamwidth. |
| `WB-EDF` | **WB+EDF** | [`ALG-WB-v1`](09_scheduling_algorithms.md#alg-wb-v1) | L1 | Compare predicted position uncertainty with a limit set by the last measurement. |

Arms set only their plug-ins and, for Static, the [static revisit table](#calibrated-tables). All other policy parameters keep their [defaults](09_scheduling_algorithms.md). [Section 15.3.7a](#1537a-reduced-paper-campaigns) lists the shared settings.

Every tracking look has two dwells. Static uses its table and WB and VKB use the track class for this count. No arm uses a layer L3 admission plug-in, so PHAROS admits every live confirmed track.

### 15.3.6 Policy decision time

Both paper campaigns set [`models.MDL-RRM-DECOVH-v1`](08_resource_management.md#813-decision-overhead-mdl-rrm-decovh-v1) to `"ZERO"`. PHAROS counts decision reports without advancing simulated time or consuming beam time.

### 15.3.7 Reference campaigns

This section covered larger reference campaigns and has no public text.

### 15.3.7a Reduced paper campaigns

The paper ran the [six policies](#1535-policies-and-shared-rules) at five target counts with 30 runs each, once without search and once with it.

| Setting | Specification |
|---|---|
| [`EXP-ALG-LADDER-PAPER`](../../campaigns/exp_alg_ladder_paper.toml) | `NONE` disables search. |
| [`EXP-ALG-SCHED-PAPER`](../../campaigns/exp_alg_sched_paper.toml) | `SCHEDULED-300` selects `SCHEDULED` with 300 search dwells per 999,600 µs frame. |
| [Base scenario](../../scenarios/scn_load_base.toml) | `SCN-LOAD-BASE` supplies the [workload](#1532-scenarios) with $`T_{end}`$ = 180 s. |
| Arms in file order | `Static-EDF`, `Static-WMDD`, `Static-TB`, `Static-HPEDF`, `VKB-EDF`, `WB-EDF`, with `campaign.arm_role` = `POLICY`. All use two dwells per tracking look. The first four share the [static revisit table](../../presets/std_edf_cal_ladder.toml). |
| Axis and runs | Axis `n` varies `target_group[ac].count` over 100, 200, 300, 400 and 500. Each `LOOK` cell has 30 runs with master seed $`M`$ = 20,270,601 and run indices $`r`$ = 0–29. |

Both files use `campaign.set` to override [defaults](01_requirements.md#118-default-assumptions-that-affect-results) or supply required values.

| Setting | Paper campaigns | Default |
|---|---|---|
| `models.MDL-RAD-DWELL-v1` | `BLAIR` fixes every dwell at 1,000 µs. | [`BY-RANGE`](06_radar_sensor_model.md#eq-06-092) selects 1,000 to 2,000 µs according to range. |
| `models.MDL-RRM-SEARCH-v1` | `NONE` or `SCHEDULED` with `search.dwells_per_frame` = 300 | `SCHEDULED`, which requires `search.frame_us` and `search.dwells_per_frame` |
| `evaluation.gospa.enable` | `ON` | `OFF` |
| `evaluation.cap.axis` | `target_group[ac].count` | No capacity axis |
| `evaluation.stat.runs_look_metric` | 30 | 50 |

Both files explicitly keep the defaults for detection (`NCI`), echo fluctuations (`SW3`), [decision time](#1536-policy-decision-time) (`ZERO`) and `radar_control.policy_may_change` (`["K", "SHED", "REJECT"]`). The defaults `logging.level` = `L1` and `logging.detail_runs_per_cell` = 2 give runs 0 and 1 [recording level `L3`](12_logs_manifest.md#121a2-effective-level) and the other runs recording level `L1`.

The sensor uses waveform 8. With [`SUPERPOSE-ALL`](06_radar_sensor_model.md#mdl-rad-multitgt-v1), a measurement can include echoes from other targets. The false-alarm probability $`10^{-6}`$ sets the detection threshold even though false-alarm generation is `OFF`. PHAROS computes [GOSPA](11_evaluation_metrics.md#mdl-evl-gospa-v1), a distance between the sets of tracks and targets, but the [paper tables](#15310-output-formats) omit it.

| Comparison | Cells and metrics |
|---|---|
| Between policies (`H-ALG-102`) | The sole `[[pair]]` uses `arms = []` for all five candidates. At each $`n`$, subtract `Static-EDF` (`base`, `cell_b`) from each candidate (`cell_a`) for metrics 1, 2, 3, 4, 5, 6, 64, 65, 27, 32, 33, 34, 35, 38 and 87. |
| Between search worlds (`H-ALG-104`) | For the same arm and $`n`$, subtract `NONE` from `SCHEDULED-300` for that list followed by 36, 37, 39, 41 and 42. |

Each campaign has 30 cells, 900 runs and $`5 \times 5 \times 15 = 375`$ policy comparisons before exclusions [D]. [Cells](10_scenarios.md#eq-10-020) start at zero with counts varying fastest. For example, `Static-TB` at 400 targets is cell $`2 \times 5 + 3 = 13`$, so run 7 is [`c00013/r00007`](12_logs_manifest.md#1211-paths) in both search worlds.

### 15.3.8 Metrics

**The main comparison is the difference in all-cause failure fraction.**

| Question | Metric numbers (`e`) and interpretation |
|---|---|
| How often did tracking fail? | [1](11_evaluation_metrics.md#eq-11-024) gives the all-cause fraction. Metrics 2–6 split it by [first cause](11_evaluation_metrics.md#1151-failure-causes): no confirmation (`F0`), excessive position error (`F1`), deletion (`F2A`, `F2B`) and rejection or dropping by the policy (`F3`). |
| Did jobs meet deadlines? | [27 and 87](11_evaluation_metrics.md#eq-11-029) give tracking and search deadline miss fractions. Without search, 87 is undefined. [84–86](11_evaluation_metrics.md#eq-11-057) give the shares of tracking jobs with a postponed deadline, a policy cancellation by the deadline or an explicit request whose relative deadline differs from the requested revisit interval. |
| How regular were revisits? | [32–35](11_evaluation_metrics.md#eq-11-030), in µs, give mean and maximum intervals between starts, root mean square (RMS) change in start delay and the mean of each primary track's longest update gap. |
| How was beam time used? | [36–39 and 41](11_evaluation_metrics.md#eq-11-031) give shares for tracking, initiation and confirmation, search, reservation and idle time. [42](11_evaluation_metrics.md#eq-11-032) gives mean requested utilization and [89](11_evaluation_metrics.md#crowded-looks) mean dwells per completed `TRACK` look. |
| How accurate were the estimates? | [21 and 22](11_evaluation_metrics.md#eq-11-020) give the RMS cross-range pointing error in meters and the mean angular offset in two-way beamwidths, using the larger offset across axes. [25](11_evaluation_metrics.md#eq-11-021) normalizes squared position and velocity error by covariance and dimension. |
| How well did tracks follow motion? | [64 and 65](11_evaluation_metrics.md#eq-11-052) give position and velocity RMS errors on a 20 Hz grid. [66 and 67](11_evaluation_metrics.md#eq-11-053) give grid acceleration RMS error and mean delay for detected maneuvers. |

### 15.3.9 Descriptive comparisons and observations

A negative `H-ALG-102` difference for metric 1 means a lower observed failure fraction than `Static-EDF` at that target count in that search world. A [confidence interval](#1551-principles) describes the uncertainty in the difference. If it includes zero, the direction remains uncertain. These samples establish no capacity or tracking guarantee.

**Eligibility.** The [audit](#1519-published-tables) omits metric 27 for `VKB-EDF` and `WB-EDF` because they change the layer L1 request rule. A row with `search_share_low` = 1 supports [no ranking](#1521-fairness-rules) by any metric, because search fell short in at least one of its cells. In [`paired.csv`](../../results/EXP-PAPER/paired.csv) this holds for every pair at 500 targets with search and for `Static-TB` and `Static-HPEDF` at 400 [D].

**Common targets.** Position and velocity error differences (64 and 65) use only targets that failed on neither side (`state` = `CENSORED` in `targets.csv`), the [common survivors](11_evaluation_metrics.md#eq-11-023). `n_surv` counts these matches across runs, even if a target has no grid samples. Lost targets do not enter, so read the errors with the failure fraction. The table generator applies the same rule between search worlds, matching by run and target ID in `targets.csv` to compute [each side's errors](11_evaluation_metrics.md#eq-11-052).

**Search effect.** In `search.csv`, `on_minus_off` subtracts the printed `off` estimate from `on` in decimal arithmetic. It has no interval of its own. The limits beside it belong to the two cells. Metrics 64 and 65 omit these limits because the estimates use only common survivors.

### 15.3.10 Output formats

The [table generator](../../tools/exp/paper_tables.py) produces the files archived in [results/EXP-PAPER](../../results/EXP-PAPER) after the [audit](#1519-published-tables) and uses the [display names](#1535-policies-and-shared-rules) of the arms.

| File | One row per | Input, main columns and use |
|---|---|---|
| [`failure.csv`](../../results/EXP-PAPER/failure.csv) | Cell, metric 1 | Failure by `world`, `targets`, `policy` and `cell`. |
| [`causes.csv`](../../results/EXP-PAPER/causes.csv) | Cell and metric 2–6 | First failure causes. |
| [`timing_resources.csv`](../../results/EXP-PAPER/timing_resources.csv) | Cell and metric 27, 32–39, 41, 42, 84–87 | Timing and beam time. |
| [`context.csv`](../../results/EXP-PAPER/context.csv) | Cell and metric 21, 22, 25, 64–67, 89 | Accuracy, detection delay and dwell counts. |
| [`paired.csv`](../../results/EXP-PAPER/paired.csv) | Retained `H-ALG-102` pair and metric | `batch_pairs.csv` gives `cell_a`, `cell_b`, `diff`, limits, `n_common`, `n_surv`, [correlation `r_ab`](11_evaluation_metrics.md#11107-paired-comparisons) and `comparable`. |
| [`search.csv`](../../results/EXP-PAPER/search.csv) | Retained arm, count and metric | Cell results and `targets.csv` give `off`, `on`, limits, `on_minus_off` and `n_surv`. `n_common` is the number of runs per cell. |
| [`load_bands.csv`](../../results/EXP-PAPER/load_bands.csv) | Eligible `Static-EDF` cell | Run 0's `scenario.load` supplies `max`, `mean`, `q10`, `q50`, `q90` and coverage counts at 60 s, 120 s and the last sample. `max` sets the [band](#eq-15-011). |
| [`exclusions.csv`](../../results/EXP-PAPER/exclusions.csv) | Omission | `kind` and `reason` cover runs, cells, measures, pairs and differences between search worlds. `campaign` is `H-ALG-104` for `world_difference`. |
| [`run_hashes.csv`](../../results/EXP-PAPER/run_hashes.csv) | Run, including exclusions | `campaign`, `world`, `targets`, `policy`, `cell`, `master_seed`, `run_index`, `status` and `result_hash`. |
| [`stream_hashes.csv`](../../results/EXP-PAPER/stream_hashes.csv) | Same runs | Adds the first 16 of 64 lowercase hexadecimal digits per digest in `truth`, `timeline`, `meas`, `track` order. Both lists sort by search world (`NONE` first), cell and run index. |
| [`provenance.txt`](../../results/EXP-PAPER/provenance.txt) | Line `name: value` | Tag, commit, executable, registry and launch log digests, then each local log digest, campaign path, digest and run count, then both hash list digests. Missing tags or local logs read `absent`. |
| [`files.csv`](../../results/EXP-PAPER/files.csv) | File in name order | `file`, `bytes` and `sha256`. Its own size includes its row and its own digest is blank. |

The first four files keep the defined estimates of eligible cells from the rows of [`batch_cells.csv`](12_logs_manifest.md#batch_cellscsv-22-columns) with `row_kind` = `DESC` and `group` = `ALL`. Each records `e`, `metric`, `form`, `estimate`, limits, method, level, run, target and sample counts, and `search_share_low`.

The first six add `failure`, `failure_lo` and `failure_hi` from metric 1, `track_dwells` from 89, `search_occupancy` from the decimal sum of 38 and 39, and `search_miss` from 87. Missing values stay blank. Comparisons prefix these fields with `arm_` and `base_` or `off_` and `on_`.

The CSV files are UTF-8 with a header line and LF line ends.

### 15.3.11 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exp-010"></a>REQ-EXP-010 | The supplied [static revisit tables](#calibrated-tables) shall follow [INF-EDFCAL-v1](#inf-edfcal-v1), and the static arms of the paper campaigns shall share one of them. | All four presets regenerate byte for byte. [REQ-SYS-089](01_requirements.md#req-sys-089) covers the arms. | [TST-EXP-010](#tst-exp-010) |
| <a id="req-exp-011"></a>REQ-EXP-011 | The resolved settings of `POLICY` cells to be run at equal axis indices shall agree outside the [permitted differences](10_scenarios.md#1086-execution-and-resumption). | Same acceptance as [REQ-SYS-012](01_requirements.md#req-sys-012). | [TST-SCN-024](10_scenarios.md#tst-scn-024) |

<a id="req-exp-012"></a>REQ-EXP-012 (additional no-search counts, [EQ-15-036](#eq-15-036)) has no public text.

## 15.4 EXP-SEN: experimental sensitivity

This section covered a sensitivity study and has no public text beyond the [policy settings](#1535-policies-and-shared-rules).

### 15.4.1 Design

The design for varying one factor at a time has no public text.

### 15.4.2 Factors

[Section 15.3.5](#1535-policies-and-shared-rules) identifies the policy parameters set by the paper arms. [Chapter 09](09_scheduling_algorithms.md) gives the sources and evidence for [Static](09_scheduling_algorithms.md#923-parameters), [TB](09_scheduling_algorithms.md#alg-tb-v1), [HPEDF](09_scheduling_algorithms.md#99a5-procedure-and-parameters), [VKB](09_scheduling_algorithms.md#965-procedure-and-parameters), [WB](09_scheduling_algorithms.md#974-procedure-and-parameters) and the [job weights](09_scheduling_algorithms.md#eq-09-009) used by WMDD.

### 15.4.3 Classification

<a id="eq-15-017"></a>
**EQ-15-017** on reversals and weakening of policy differences has no public calculation.

### 15.4.4 Output formats and requirement

<a id="req-exp-015"></a>REQ-EXP-015 (classification of policy differences) has no public text.

## 15.5 Statistical analysis

### 15.5.1 Principles

Each policy comparison in the [paper campaigns](#1537a-reduced-paper-campaigns) uses 30 matched run indices. All [recorded runs](../../results/EXP-PAPER/run_hashes.csv) finished with status `OK`. The method for a two-sided 95% confidence interval depends on the metric.

- **Search occupancy (38)** is a mean over runs. PHAROS subtracts the two occupancies within each pair, averages the differences and uses a [paired t interval](11_evaluation_metrics.md#eq-11-047).
- **The longest revisit interval (33)** is a maximum and has no confidence interval in v1.1.0. The archive retains the v1.0.0 intervals, which [differ for this metric and rare failure causes](../../README.md#reproduce-the-paper-results).
- **The other policy differences**, including the failure fraction (1), use the [run-level bootstrap](11_evaluation_metrics.md#11104-run-level-bootstrap). PHAROS draws 30 pairs of runs with replacement and recomputes the difference. It repeats this 9,999 times and takes the limits from the distribution of the results. The [wider limits for rare failures](11_evaluation_metrics.md#eq-11-058) (`DEC_MAX`) apply only to individual cells.

For one comparison, the interval aims to cover the true difference in 95% of repeated experiments. Among hundreds of comparisons some intervals can exclude zero by chance. A conclusion based on several tests needs an [adjustment for multiple comparisons](11_evaluation_metrics.md#11108-multiple-comparisons) where valid [p-values](11_evaluation_metrics.md#11107-paired-comparisons) are available. Bootstrap differences have none.

## 15.7 Test vectors and tests

### 15.7.1 Test vectors

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-exp-015"></a>TV-EXP-015 | Four generated tables of seven bands against expected values kept in the test file. | Exact lower edges, periods and dwell counts. Absolute errors at most 0.05 m for far edges, 0.0001 dB for design SNR and $`10^{-6}`$ for look probability. | [`test_edf_calibrate.py`](../../tools/exp/test_edf_calibrate.py), `Tables.test_tv_exp_015` |
| [TV-EXP-015](#tv-exp-015) | Reference calculation against presets and CSV files, plus 2,000,000 simulated looks per band for each of `NCI` with two dwells and `BLAIR-OR` with one. | As above with $`10^{-6}`$ m for far edges. All 14 rates must lie within two standard errors of the corresponding probability $`P`$. One standard error is $`\sqrt{P(1-P)/2{,}000{,}000}`$. | [`ch15_edfcal_check.py`](../../tools/python/ch15/ch15_edfcal_check.py), `main`, [run separately](../validation.md#static-revisit-tables) with NumPy and mpmath |
| <a id="tv-exp-016"></a>TV-EXP-016 | Nine rounded and clamped periods, a grid beyond the receive limit and a duplicate output path. | Exact periods, `EDFCAL_GRID` for the grid and `EDFCAL_FILE` for the duplicate ([rule tokens](#15112-rule-tokens)). | [`test_edf_calibrate.py`](../../tools/exp/test_edf_calibrate.py), `Rounding.test_tv_exp_016` and `Rejection` |

<a id="tv-exp-002"></a>TV-EXP-002 (larger design size) and <a id="tv-exp-013"></a>TV-EXP-013 (load sets and extra counts) have no public test.

### 15.7.2 Tests

The [CTest entries](../../cmake/units/campaign.cmake) below require Python 3.11 or later.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-exp-010"></a>TST-EXP-010 | [Test vectors](#1571-test-vectors), supplied presets, available records and the tables used by the supplied scenarios. The calibration command's [number formatting](12_logs_manifest.md#eq-12-001), [thresholds](03_execution_semantics.md#3104-n4-eta-detection-threshold) and [probabilities](03_execution_semantics.md#3105-n5-pd-mixture-series-detection-probability), invalid settings and scenario values. | Vector limits, exact number text, relative threshold error at most $`4\cdot10^{-16}`$ and absolute probability error at most $`10^{-13}`$. Identical preset and CSV bytes, equal JSON values outside `tool` and exact error tokens. Two refusal cases check exit codes and the absence of output files. | [`test_edf_calibrate.py`](../../tools/exp/test_edf_calibrate.py), `pu_exp_edfcal_tests` |
| Campaign audit | Synthetic runs with changed identities, digests, model cards or comparison inputs. One failing model card must exclude its cell and give 75 excluded pairs. | Exact rejection, exclusion or search flag. | [`test_campaign_check.py`](../../tools/exp/test_campaign_check.py), `pu_exp_campaign_check_tests` |
| <a id="paper-tables-tests"></a>Paper tables | `test_tracked_design` checks arm order, plug-ins, arrays, counts, seed, first index, recording, search mode and pair metrics. Synthetic cases check copied differences, search subtraction, survivors, exclusions and inventory. | Exact declarations, selected values, sizes and hashes. | [`test_paper_tables.py`](../../tools/exp/test_paper_tables.py), `pu_exp_paper_tables_tests` |
| Sample comparison | Selection of the two [spot check](../../README.md#reproduce-the-paper-results) samples, `cell30` and `run0`, hash matching and worker count. | Exact selection, policy, status and four stream prefixes, or full hash without stream columns. Incomplete prefixes fail. | [`test_paper_rehash.py`](../../tools/exp/test_paper_rehash.py), `pu_exp_paper_rehash_tests` |

<a id="tst-exp-004"></a>TST-EXP-004 (copied campaign), <a id="tst-exp-011"></a>TST-EXP-011 (all resolved arm differences), <a id="tst-exp-012"></a>TST-EXP-012 (extra counts) and <a id="tst-exp-015"></a>TST-EXP-015 (sensitivity classification) have no public test.

## 15.8 Unresolved items

The list of open review questions has no public text.
