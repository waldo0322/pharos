<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 11 Evaluation models and metrics

Describes PHAROS v1.1.0.

A track is the radar's estimate of a target's position and motion. The evaluator compares tracks with **truth**, the simulated target states, and records the outcome without directing the radar. A target can count as lost while the scheduler still gives its track beam time.

One run shows which targets failed and why, how accurately the radar tracked them, which jobs met their deadlines and how much beam time and energy the policy used. Each job requests one [look](08_resource_management.md#811-task-kinds-and-jobs) on the antenna. A look consists of one or more *dwells*, each a transmit-and-receive interval. A campaign groups repeated runs at the same settings into a *cell*, estimates metrics across runs and compares policies on paired runs.

## 11.0 Overview

### 11.0.1 Model items

| ID | Question answered | Section |
|---|---|---|
| [MDL-EVL-ASSIGN-v1](#mdl-evl-assign-v1) | Which target does a track represent, even when it follows another target? | 11.2 |
| [MDL-EVL-SAMPLE-v1](#mdl-evl-sample-v1) | When does the evaluator compare an estimate with truth? | 11.3 |
| [MDL-EVL-LOST-v1](#mdl-evl-lost-v1) | How large a position error constitutes loss (F1)? | 11.4 |
| [MDL-EVL-FAIL-v1](#mdl-evl-fail-v1) | Which targets count, when does scoring end and what caused the first failure? | [11.1](#111-principles), [11.5](#mdl-evl-fail-v1) |
| [MDL-EVL-ACC-v1](#mdl-evl-acc-v1) | How accurate are the estimates and the beam pointing? | 11.6 |
| [MDL-EVL-CAP-v1](#mdl-evl-cap-v1) | How complete is tracking and what load meets a failure limit? | 11.7 |
| [MDL-EVL-RT-v1](#mdl-evl-rt-v1) | Were deadlines met, how often did tracks get service and where did beam time go? | 11.8 |
| [MDL-EVL-COST-v1](#mdl-evl-cost-v1) | How much energy and radar time went to each target? | 11.8 |
| [MDL-EVL-GOSPA-v1](#mdl-evl-gospa-v1) | How well does the set of confirmed tracks match the set of targets? | 11.9 |
| [MDL-EVL-STAT-v1](#mdl-evl-stat-v1) | How are estimates, intervals and policy differences calculated? | 11.10 |

**Finding a metric.** Look up the `metric` name or its number `e` from `summary.csv` or `batch_cells.csv` in the table below. Rows of `summary.csv` without `e` are [counts](#count-rows), and [CH12 12.6.4](12_logs_manifest.md#1264-summarycsv) explains its other columns, such as `a`, `b` and `n`. In `batch_cells.csv` the group `CLASS:<class>` restricts a metric to one track class. [11.10.10](#111010-metric-ordinals-and-aggregation-forms) tells how runs are combined. Unless stated otherwise, an empty population gives a blank value. In `summary.csv` undefined values have `n` = 0. A dash in the unit column marks a dimensionless value.

- An *evaluated* target had enough time in [coverage](04_coordinates_earth.md#eq-04-038) after its [cue](05_target_models.md#mdl-tgt-cue-v1), the initial position report, to meet the nominal lower bound on confirmation time ([EQ-11-002](#eq-11-002)).
- Its *primary track* is the confirmed track used to score it ([11.2](#mdl-evl-assign-v1)).
- By default the *accuracy set* and the *cost set* contain the evaluated targets that did not fail ([11.6](#mdl-evl-acc-v1), [11.8](#mdl-evl-cost-v1)).
- A job is *counted* for a deadline if it completed, or if it never started and that deadline had passed when its end was reported ([EQ-11-029](#eq-11-029)).
- The *requested* deadline is the one set when the job was created. The *effective* deadline is the one in force when the job ended.
- Cell estimates use runs that finished successfully (`OK`). [Decision bounds](#11106-two-stage-sampling) also account for stopped runs.

| `e` | Name in the files | What it measures | Unit | Population | Definition |
|---|---|---|---|---|---|
| 1 | `FAIL_FRAC` | Share of targets that failed, for any cause | — | Evaluated targets | [EQ-11-024](#eq-11-024) |
| 2–6 | `FAIL_F0_FRAC`, `FAIL_F1_FRAC`, `FAIL_F2A_FRAC`, `FAIL_F2B_FRAC`, `FAIL_F3_FRAC` | Share of targets whose first failure had the named [cause](#1151-failure-causes) | — | Evaluated targets | [EQ-11-024](#eq-11-024) |
| 7 | `TSR_DL_FRAC` | Share of targets that did not fail and whose primary track missed no effective deadline in `TRACK` jobs with an effective release while the target was scored | — | Evaluated targets | [EQ-11-025](#eq-11-025) |
| 8 | `W_SUCCESS_SUM` | Sum of the class weights of the targets that did not fail | — | One sum per run over evaluated targets | [EQ-11-024](#eq-11-024) |
| 9 | `TC_FRAC` | Share of a target's coverage time with its primary track confirmed and the target still scored | — | Evaluated targets, equal weight | [EQ-11-026](#eq-11-026) |
| 10, 11 | `RMSE_POS_M`, `RMSE_VEL_MPS` | Root mean square (RMS) errors of position and velocity after the last update of each look | m, m/s | [Updated looks](#updated-looks) on the primary tracks of the accuracy set | [EQ-11-019](#eq-11-019) |
| 12–15 | `RMSE_POS_MAN0_M`, `RMSE_POS_NOMAN0_M`, `RMSE_POS_MAN1_M`, `RMSE_POS_NOMAN1_M` | 10 split into looks during (`MAN`) and outside (`NOMAN`) maneuvers, for the first (`0`) and second (`1`) acceleration threshold | m | Looks of 10 | [EQ-11-022](#eq-11-022) |
| 16–19 | `RMSE_VEL_MAN0_MPS`, `RMSE_VEL_NOMAN0_MPS`, `RMSE_VEL_MAN1_MPS`, `RMSE_VEL_NOMAN1_MPS` | 11 with the same split | m/s | Looks of 10 | [EQ-11-022](#eq-11-022) |
| 20, 21 | `AIM_ERR_RMS_R_M`, `AIM_ERR_RMS_CROSS_M` | RMS distance between the commanded aim and the target, in range and across the line of sight | m | `TRACK` looks with a [pointing sample](#eq-11-020) at the primary tracks of the accuracy set | [EQ-11-020](#eq-11-020) |
| 22 | `AIM_ERR_NORM_MEAN` | Mean angular aim error in two-way beamwidths, larger of the two axes | — | Looks of 20 | [EQ-11-020](#eq-11-020) |
| 23 | `POINT_LOSS_MEAN_DB` | Mean two-way signal loss because the commanded beam is not centered on the target | dB | Looks of 20 | [EQ-11-020](#eq-11-020) |
| 24, 25 | `NEES3_MEAN`, `NEES6_MEAN` | Mean squared errors of position and of position with velocity, normalized by the track covariance and dimension | — | Looks of 10 with a usable covariance | [EQ-11-021](#eq-11-021) |
| 26 | `NIS_MEAN` | Mean squared discrepancy between measurement and prediction over the components the update used, scaled by its covariance and divided by their number | — | Every update in the looks of 10 | [EQ-11-021](#eq-11-021) |
| 27 | `DEADLINE_MISS_FRAC` | Share of tracking jobs that missed the effective deadline | — | Counted `TRACK` jobs | [EQ-11-029](#eq-11-029) |
| 28–30 | `LATENESS_Q0_US`, `LATENESS_Q1_US`, `LATENESS_Q2_US` | Finish minus effective deadline at the quantiles of `evaluation.rt.quantiles` (0.5, 0.95 and 0.99 by default) | µs | Completed `TRACK` jobs | [EQ-11-029](#eq-11-029) |
| 31 | `LATENESS_MAX_US` | Largest finish minus effective deadline | µs | Completed `TRACK` jobs | [EQ-11-029](#eq-11-029) |
| 32, 33 | `INTERVAL_MEAN_US`, `INTERVAL_MAX_US` | Mean and longest time between the starts of successive looks at a track | µs | Pairs of successive completed `TRACK` looks at an evaluated target's primary track, the first started while the target was scored | [EQ-11-030](#eq-11-030) |
| 34 | `JITTER_RMS_US` | RMS change of the start delay (start minus release) from one look to the next | µs | Intervals of 32 | [EQ-11-030](#eq-11-030) |
| 35 | `UPDATE_GAP_MAX_MEAN_US` | Longest time a track went without an update, averaged over tracks | µs | One value per primary track of an evaluated target | [EQ-11-030](#eq-11-030) |
| 36–41 | `OCC_TRACK_FRAC`, `OCC_INIT_CONFIRM_FRAC`, `OCC_SEARCH_FRAC`, `OCC_RESERVED_FRAC`, `OCC_OVERHEAD_FRAC`, `OCC_IDLE_FRAC` | Share of the run the antenna spent on tracking, on initiation and confirmation, on search jobs, in reserved search blocks, waiting for policy decisions, and idle | — | Whole run | [EQ-11-031](#eq-11-031) |
| 42, 43 | `U_NOM_MEAN_FRAC`, `U_NOM_END_FRAC` | Declared search share plus tracking demand estimated from deadline windows (*requested utilization*), averaged over the run and just before its end | — | Whole run | [EQ-11-032](#eq-11-032) |
| 44 | `CLAMP_FRAC` | Minimum revisit [clamps](08_resource_management.md#823-minimum-revisit-clamp) per tracking job, including repeated clamps of one job | — | All `TRACK` jobs | [EQ-11-057](#eq-11-057) |
| 45 | `ACQ_DELAY_MEAN_US` | Mean time from the cue to the confirmation of the primary track | µs | Evaluated targets with a primary track | [EQ-11-033](#eq-11-033) |
| 46, 47 | `E_BAR_JPS`, `T_BAR` | Transmitted energy and dwell time spent on a target per second of coverage | J/s, — | Cost set, equal weight | [EQ-11-034](#eq-11-034) |
| 48, 49 | `C1_JPS`, `C2_JPS` | Benchmark costs that add 47, weighted by 1,000 W and by 100,000 W, to 46 | J/s | Cost set, equal weight | [EQ-11-035](#eq-11-035) |
| 50 | `SAMPLE_PERIOD_MEAN_S` | Coverage time per completed look at the target | s | Targets of the cost set with a look | [EQ-11-037](#eq-11-037) |
| 51 | `GOSPA_MEAN_M` | Distance between the set of confirmed tracks and the set of targets | m | Grid instants, only with `evaluation.gospa.enable` = `ON` | [EQ-11-039](#eq-11-039) |
| 52–54 | `GOSPA_LOC_M`, `GOSPA_MISS_M`, `GOSPA_FALSE_M` | Parts of 51 due to position errors, targets without a track and tracks without a target | m | Grid instants with GOSPA enabled | [EQ-11-039](#eq-11-039) |
| 55 | `MISASSOC_FRAC` | Share of targets marked for misassociation before scoring ended, because successive updates used detections from other sources | — | Evaluated targets with a primary track | [EQ-11-004](#eq-11-004) |
| 56 | `N_SWAP` | Changes from one assigned target to another | swaps | One sum per run over confirmed tracks | [EQ-11-005](#eq-11-005) |
| 57 | `DEL_DELAY_MEAN_US` | Mean time from F1 to the deletion of the track | µs | Evaluated targets with F1 and a recorded deletion | [EQ-11-016](#eq-11-016) |
| 58 | `WASTED_BEAM_FRAC` | Beam time spent on targets after F1, as a share of the run | — | Whole run | [EQ-11-016](#eq-11-016) |
| 59, 60 | `N_FALSE_TRACKS`, `N_REDUNDANT_TRACKS` | Confirmed tracks without a target, and confirmed tracks bound to a target but not selected as primary | tracks | One count per run | [EQ-11-003](#eq-11-003) |
| 63 | `COVEXIT_PRED_FRAC` | Share of targets whose scoring ended without a failure because the tracker predicted a coverage exit | — | Evaluated targets | [EQ-11-015](#eq-11-015) |
| 64–66 | `RMSE_GRID_POS_M`, `RMSE_GRID_VEL_MPS`, `RMSE_GRID_ACC_MPS2` | RMS error of position, velocity and acceleration sampled every 50 ms, each target with the same weight | m, m/s, m/s² | Targets of the accuracy set with grid samples | [EQ-11-052](#eq-11-052), [EQ-11-053](#eq-11-053) |
| 67 | `MAN_DET_DELAY_MEAN_US` | Mean time from the start of a maneuver to the first grid instant at which the estimated acceleration is above the first threshold | µs | Detected maneuver onsets in the accuracy set | [EQ-11-053](#eq-11-053) |
| 69, 70 | `LATENESS_RUNMAX_Q50_US`, `LATENESS_RUNMAX_Q95_US` | Median and 95th percentile of the largest lateness of a run | µs | One value of 31 per run | [EQ-11-029](#eq-11-029) |
| 71, 72 | `INTERVAL_RUNMAX_Q50_US`, `INTERVAL_RUNMAX_Q95_US` | Median and 95th percentile of the longest revisit interval of a run | µs | One value of 33 per run | [EQ-11-030](#eq-11-030) |
| 73 | `COVEXIT_PRED_RESID_FRAC` | Share of coverage time left unscored after the predicted exits of 63 | — | Coverage time of evaluated targets | [EQ-11-015](#eq-11-015) |
| 74 | `ACQ_DELAY_KM_MEDIAN_US` | Median of the delay in 45 that also accounts for targets never confirmed | µs | Evaluated targets | [EQ-11-055](#eq-11-055) |
| 75 | `DEL_DELAY_KM_MEDIAN_US` | Median of the delay in 57 that also accounts for tracks never deleted | µs | Evaluated targets with F1 | [EQ-11-055](#eq-11-055) |
| 76–79 | `INTERVAL_MEAN_ALLTRK_US`, `INTERVAL_MAX_ALLTRK_US`, `JITTER_RMS_ALLTRK_US`, `UPDATE_GAP_MAX_MEAN_ALLTRK_US` | 32–35 from confirmation to track end, even after the target failed | µs | Every confirmed track that entered service | [EQ-11-030](#eq-11-030) |
| 80 | `TC_ANY_FRAC` | Share of a target's coverage time with any confirmed track of it, even after its failure | — | Evaluated targets, equal weight | [EQ-11-054](#eq-11-054) |
| 81 | `LOWELEV_FRAC` | Fraction of covered grid samples with the target less than one beamwidth above the horizontal | — | Grid instants in coverage of evaluated targets | [EQ-11-056](#eq-11-056) |
| 82 | `RMSE_ACC_MPS2` | RMS error of acceleration after the last update of each look | m/s² | Looks of 10 | [EQ-11-019](#eq-11-019) |
| 83 | `DEADLINE_MISS_REQ_FRAC` | Share of tracking jobs that missed the requested deadline | — | Counted `TRACK` jobs | [EQ-11-057](#eq-11-057) |
| 84 | `DEADLINE_POSTPONED_FRAC` | Share of tracking jobs whose effective deadline is later than the requested one | — | All `TRACK` jobs | [EQ-11-057](#eq-11-057) |
| 85 | `CANCEL_BEFORE_DEADLINE_FRAC` | Share of tracking jobs canceled by the policy no later than their effective deadline | — | All `TRACK` jobs | [EQ-11-057](#eq-11-057) |
| 86 | `DEADLINE_NONIMPLICIT_FRAC` | Share of tracking jobs with an explicit release whose requested relative deadline differs from the requested revisit interval | — | All `TRACK` jobs | [EQ-11-057](#eq-11-057) |
| 87 | `DEADLINE_MISS_SEARCH_FRAC` | Share of search jobs that missed the effective deadline | — | Counted `SEARCH` jobs | [EQ-11-029](#eq-11-029) |
| 88 | `CROWDED_LOOK_FRAC` | Share of looks with another target in the same beam and range gate | — | Completed `TRACK` jobs | [11.10.10](#crowded-looks) |
| 89 | `TRACK_LOOK_DWELLS_MEAN` | Mean number of dwells per look | dwells | Completed `TRACK` jobs | [11.10.10](#crowded-looks) |
| 100–109 | `KM_S_j` | Probability that a target has not failed by report time `j` after coverage entry | — | Evaluated targets | [EQ-11-017](#eq-11-017) |
| 200–249 | `AJ_CIF_q_j` | Probability that a target has failed by report time `j` with first cause `q` | — | Evaluated targets | [EQ-11-018](#eq-11-018) |

The two median delays (74 and 75) and the survival and incidence rows appear at cell level. In the last two names substitute the zero-based report index for `j` and the cause token for `q`, as in `AJ_CIF_F2B_0` (metric 230, the first report time for F2B).

<a id="count-rows"></a>
**Count rows.** Rows of `summary.csv` without `e` give the following counts. In an `OK` run an empty group counts as zero.

| Name | Group | What is counted |
|---|---|---|
| `N_TARGETS` | `ALL`, `CLASS_AIRCRAFT` | All scenario targets and those of class `AIRCRAFT`, respectively |
| `N_EVALUATED` | `ALL` | Evaluated targets |
| `N_EXCLUDED` | `NO_COVERAGE`, `NO_CUE`, `SHORT` | Targets left out, by [reason](#eq-11-002) |
| `N_TRACKS` | `ALL` | Tracks started, confirmed or not |
| `N_LOOKS` | `KIND_TRACK`, `KIND_INIT`, `KIND_CONFIRM`, `KIND_SEARCH` | Completed jobs of that kind |
| `N_JOBS_DISCARDED`, `N_JOBS_CANCELLED`, `N_JOBS_UNSERVED` | The four `N_LOOKS` groups | Jobs that expired, were canceled, or were still waiting at run end |
| `N_CLAMP` | `ALL` | Minimum revisit clamp events across job kinds, including repeated clamps of one job |
| `N_STOPS` | `DECISION` | Intervals in which the antenna waited for policy decisions. One wait can span several intervals ([EQ-08-031](08_resource_management.md#eq-08-031)). |
| `N_DECISIONS` | `ALL` | Reported policy decisions |
| `N_MAN_UNDETECTED` | `ALL` | Maneuver onsets in the accuracy set without a [detection](#eq-11-053) before the next onset or the end of scoring |
| `WARN_COUNT` | The warning code, such as `W-CUEDUP` | Warnings of that code |

### 11.0.2 Notation

Times and durations are integer microseconds (µs) unless marked otherwise. Use [CH03 time arithmetic](03_execution_semantics.md#inf-time-v1) and the [CH08 job times](08_resource_management.md#802-main-symbols). Positions and velocities use east, north and up (ENU) at the radar site. Angles are in radians unless given in degrees. Brackets around a condition denote 1 if true and 0 otherwise.

| Symbol | Meaning and column | Unit |
|---|---|---|
| $`i,c,J`$ | Target, track and job | — |
| $`t,\tau`$ | Time in the run, and the time that a check judges | µs |
| $`T_{end},t_{end,i}`$ | Run end, and end of target $`i`$, at most $`T_{end}`$ | µs |
| $`\mathcal G,\Delta_E`$ | Evaluation grid, and its spacing of 50,000 µs | µs |
| $`\mathbf p_i,\mathbf v_i,\mathbf a_i`$ | True position, velocity and acceleration of target $`i`$. A hat and the index $`c`$ mark the estimate of track $`c`$. | m, m/s, m/s² |
| $`t_{in,i},t^G_{out,i}`$ | Start and end of the first coverage interval (`t_in_us`, `t_out_g_us`) | µs |
| $`t_{cue,i},t_{ref,i}`$ | Cue time, also the reference time for the confirmation test (`t_cue_us`) | µs |
| $`\mathcal N`$ | Evaluated targets | — |
| $`\pi(c),c_i`$ | Target bound to track $`c`$, and primary track of target $`i`$ (`primary_track_id`) | — |
| $`\mathcal Y(t),\mathcal A(t)`$ | Targets in their first coverage interval, and live confirmed tracks | — |
| $`t_{conf,c},t_{a,i}`$ | Confirmation (`t_conf_us`), and the later of confirmation and coverage entry, from which loss is checked | µs |
| $`t_{evt,i},T_i`$ | End of scoring by failure or censoring (`t_evt_us`), and elapsed time since coverage entry | µs |
| $`\delta_i,J_i`$ | 1 if the target failed (`state`), and its first cause (`cause`) | — |
| $`u,t_u,\ell`$ | One update, its measurement time, and one look that updated the track | —, µs, — |
| $`r^{req}_J,r_J`$ | Requested and effective release | µs |
| $`d^{req}_J,d_J`$ | Requested and effective deadline | µs |
| $`s_J,t_s,f_J`$ | Dispatch, start of the first dwell, and finish | µs |
| $`k_J,t_{d,J},t_{sw},C_J`$ | Dwell count (also $`k`$), duration of each dwell in job $`J`$, switching time and job cost | —, µs, µs, µs |
| $`t_{\min},t_{\max}`$ | Shortest and longest [dwell lengths](06_radar_sensor_model.md#mdl-rad-dwell-v1) | µs |
| $`\tau_e(w),P_t`$ | Pulse duration of waveform $`w`$ and peak transmit power | s, W |
| $`\delta r,\delta b,\delta e,\gamma`$ | Track errors in range, bearing and elevation (truth minus estimate), and angular separation | m, rad, rad, rad |
| $`\theta^B,\theta^E`$ | Two-way half-power beamwidths in bearing and elevation | rad |
| $`d_N`$ | Largest track error in units of its loss limit (`dn`) | — |
| $`F,F_{max},\alpha`$ | Failure fraction, its limit, and the allowed probability of a wrong decision | — |
| $`e,\varrho,\mathcal R,R`$ | Metric number, run index, and set and number of runs | — |
| $`a_\varrho,b_\varrho,y_\varrho`$ | Numerator, denominator or single value of one run (`a`, `b`, `y`) | Of the terms for `a` and `b`, of the metric for `y` |

### 11.0.3 Inputs and call sites

The evaluator observes the following events without changing the run. [CH03 3.4](03_execution_semantics.md#34-one-closed-loop-cycle) gives the order of events around a look. [`evaluator_api.hpp`](../../src/eval/evaluator_api.hpp) and the [service interfaces](../../src/core/services.hpp) describe the inputs.

| Event | What the evaluator does |
|---|---|
| Run setup | Uses the [resolved settings](../../src/eval/eval_config.hpp) and registers targets in ID order with lifetime, class, class weight and mean radar cross section at spawn. |
| Cue | Receives the cue ID and target ID before control. A cue can [open the coverage interval](#eq-11-001). |
| Track initiation | [Binds](#eq-11-003) the track to the target of its cue. |
| Track confirmation | Considers the track for [primary](#eq-11-003) status once, during look processing. |
| Grid instant, every 50 ms before run end | Checks coverage and [loss](#mdl-evl-lost-v1), counts [swaps](#eq-11-005), takes [grid samples](#eq-11-052) and, if enabled, compares the [sets of tracks and targets](#mdl-evl-gospa-v1). |
| Dispatch of `INIT`, `CONFIRM` or `TRACK` | Receives the actual track ID, dispatch time, dwell length, prediction for the first dwell and [commanded aim](08_resource_management.md#83a3-remaining-dwell-command-fields) (range in m, bearing and elevation in rad) for every look at a track. Under experimental [`REQUEST-TIME`](08_resource_management.md#83a1-pointing-prediction) pointing the command dates from the time the request was accepted or last revised, so the evaluator predicts the live track again for the first dwell. Only a primary's own `TRACK` look supplies [pointing samples](#eq-11-020) and their warnings. |
| Sensor return, before tracking | Receives target rows by dwell and keeps the true source of each detection for the [misassociation marker](#eq-11-004). |
| Track update | Compares the estimate with available truth at measurement time. An *opportunistic* update comes from another track's look and can trigger a [pre-update check](#mdl-evl-sample-v1). |
| End of a job (completed, discarded, canceled or unserved) | Receives one job record for [timing](#mdl-evl-rt-v1) and [cost](#mdl-evl-cost-v1). |
| Policy decision, release clamp, decision hold, reserved block | Counts it or adds its duration to the [antenna time](#eq-11-031). |
| Admission decision | `DEFER` starts the wait for service and `ADMIT` ends it for the [all-track metrics](#eq-11-030). A rejection or removal takes effect in scoring at [termination](#algorithm-11-5). |
| Track termination other than scenario shutdown | Makes the last loss check and [classifies](#algorithm-11-5) the termination while a prediction is still possible. |
| Target end, run end | Ends the remaining exposure. At run end it first makes a last loss check of each primary track whose target is still scored. |
| End of a successful run | Writes target results, metrics with warning counts and quantile samples ([11.12](#1112-evaluation-output-types)). |

At look end each update identifies the track and job, gives the measurement time and detection IDs, and indicates whether it was opportunistic. It supplies the position prediction before the update, the updated position, velocity and covariance, and the [inputs to normalized innovation squared](#eq-11-021).

For a live track the evaluator uses the tracker's own prediction without changing the track. If the prediction fails or the requested acceleration is unavailable, the run stops with `E-RES` (`INTERNAL`), source `EVALUATOR`.

**Job data.** The record gives the job's ID, kind and track, its request time, its requested release (as last revised) and requested deadline, its effective release and deadline, start, finish, dwell count, duration per dwell, the waveform of each dwell, clamp flag and release mode. It also gives the [state and end cause](08_resource_management.md#824-state-machine) and the time at which the job's end was reported, $`T_{end}`$ for a job still unserved then.

## 11.1 Principles

**Compare the same targets.** With the same world inputs, master seed and run index, [truth and cues agree](03_execution_semantics.md#363-what-crn-does-and-does-not-guarantee) between two policies. Whether a target counts depends only on its coverage and cue times and on the evaluation and host timing settings. PHAROS keeps this choice independent of the schedule [A] so a policy still answers for targets it never confirms.

**Scoring can end before exposure.** A target's *exposure* is its first interval in radar coverage. It ends at the first grid instant outside coverage, at the target's end or at run end. Scoring ends at the first failure or at *censoring*, the end of observation without failure. The run and the exposure count continue, so completeness and the beam time spent on a lost track remain measurable [A] (ADR-0004).

**A policy cannot read the judgment.** Evaluation results reach no control or plug-in interface, and scoring a run draws no random numbers. The [experimental oracle](08_resource_management.md#87-truth-barrier-and-the-oracle-exception) gives a policy the true acceleration of the live target bound to a live track, but neither the target's ID nor its judgment.

### 11.1.1 Evaluation interval

The evaluator considers only the first interval in radar coverage. It counts the target if that interval meets the lower bound on time from cue to confirmation. The interval $`[t_{in,i},t^G_{out,i})`$ includes the entry sample and omits the exit sample. Ignoring reentry gives each target at most one outcome [A].

<a id="eq-11-001"></a>
**EQ-11-001 Coverage and evaluation interval** [A] to measure exposure independently of tracking decisions (ADR-1101)

```math
\begin{aligned}
\chi_i(t)&=C(\mathbf p_i(t);\tau_e(w_i),0),\qquad
\mathcal G=\{m\Delta_E:m=0,1,\ldots,\ m\Delta_E\lt T_{end}\},\\
t_{in,i}&=\min\{t\in\mathcal G\cup\{t_{cue,i}\}:t_{spawn,i}\le t\lt t_{end,i},\ \chi_i(t)\},\\
t^G_{out,i}&=\min\big(\{t\in\mathcal G:t_{in,i}\lt t\lt t_{end,i},\ \neg\chi_i(t)\}
                       \cup\{t_{end,i}\}\big).
\end{aligned}
```

For a target alive from $`t_{spawn,i}`$ to just before $`t_{end,i}`$, use the [CH04 coverage test](04_coordinates_earth.md#eq-04-038) with the [longest dwell](06_radar_sensor_model.md#mdl-rad-dwell-v1), zero range margin and the pulse duration $`\tau_e(w_i)`$ of the common [waveform 8](06_radar_sensor_model.md#mdl-rad-waveform-v1) (ADR-0018). The evaluation grid has one instant, or *tick*, every $`\Delta_E`$ = 50,000 µs, from time zero to just before run end. [Cue generation](05_target_models.md#eq-05-060) uses the same test and grid with an additional range limit and gives at most one cue per target. Omit the cue time from the minimum if there is no cue. A cued target has therefore entered coverage by its cue time [D]. If it left and returned, the cue can come after the first exit.

For a target that entered coverage, compare the time available from its cue with the nominal lower bound on the duration of the confirmation sequence.

<a id="eq-11-002"></a>
**EQ-11-002 Time from cue to end of exposure, and evaluated targets** [A] to use the same inclusion threshold for every policy

```math
\begin{aligned}
t_{ref,i}&=t_{cue,i},\quad \varepsilon_i=t^G_{out,i}-t_{ref,i},\\
T_{cm}&=(n_{init}-1+m_c)T_{min}+k_{init} t_{\min}+t_{sw},\\
m_c&=\begin{cases}
0 & \text{IMMEDIATE},\\
1 & \text{EXISTENCE},\\
M_{conf} & \text{M-OF-N},
\end{cases}\\
\mathcal N&=\{i:t_{in,i}\ \text{exists},\ t_{cue,i}\ \text{exists},\quad
t_{cue,i}\lt t^G_{out,i},\ \varepsilon_i\ge T_{cm}\}.
\end{aligned}
```

Here $`n_{init}`$ is `track_mgmt.n_init` for [`CUE-LS` initiation](07_tracker_track_management.md#mdl-trk-init-v1), $`m_c`$ counts the extra looks of the [confirmation rule](07_tracker_track_management.md#mdl-trk-confirm-v1) and $`M_{conf}`$ is `track_mgmt.confirm.m`. `IMMEDIATE` is the default. `EXISTENCE` and `M-OF-N` are experimental. Each [host look](08_resource_management.md#eq-08-030) takes $`k_{init}`$ dwells (`track_mgmt.init_dwells`). Use the **shortest** dwell in $`T_{cm}`$. This policy-independent lower bound allows minimum spacing between starts and one final look. At longer ranges each host look can take up to $`k_{init}(t_{\max}-t_{\min})`$ µs longer. A look longer than $`T_{min}`$ can also delay the next start.

**Equality qualifies.** With eight initiation looks, `IMMEDIATE`, $`T_{min}=100{,}000`$ µs, one dwell of 1,000 µs per look and $`t_{sw}=0`$, seven spacings and one dwell give 701,000 µs. A cue at 1,000,000 µs and a declared target end at 1,701,000 µs with no earlier coverage exit or run end leave exactly that much time.
If all eight looks need 2 ms dwells, the last one can finish no earlier than 702,000 µs after the cue. A target with 701,000 µs after its cue still qualifies. The outcome can therefore be `F0` (`NOT_CONFIRMED`) even without competing work.

Three kinds of target do not count. The first matching row applies at exposure end. It replaces any earlier decision on the target, while preserving the event records. All other targets belong to $`\mathcal N`$.

| Exclusion | Condition |
|---|---|
| `NO_COVERAGE` | The target never entered coverage. Its exposure ends at $`t_{end,i}`$. |
| `NO_CUE` | It entered coverage, but no cue came before its exposure ended. Each such target gives one `W-UNCUED`. |
| `SHORT` | $`\varepsilon_i\lt T_{cm}`$, so the time from the cue to the end of exposure was too short to confirm a track. |

**Low elevation.** [Blair and Watson (1996)](C_references.md#blair1996tr), p. 7-1, restrict target altitude to avoid sea-surface multipath [P]. PHAROS reports the fraction of covered grid samples below one two-way beamwidth as a diagnostic of low-elevation exposure [A]. It changes no judgment.

<a id="eq-11-056"></a>
**EQ-11-056 Low-elevation exposure fraction** [D]

```math
\begin{aligned}
\mathcal G_i^{cov}&=\mathcal G\cap[t_{in,i},t^G_{out,i}),\\
n_{low,i}&=\sum_{t\in\mathcal G_i^{cov}}
  [E_i(t)\lt\theta_{2w}(\min(\lvert E_i(t)-e_b\rvert,60^\circ))],\qquad
\phi_i=\frac{n_{low,i}}{\lvert\mathcal G_i^{cov}\rvert}.
\end{aligned}
```

Compare signed true elevation $`E_i`$ above the local horizontal with the `MODEL` width in [EQ-11-010](#eq-11-010) at the offset from the face tilt $`e_b`$, even when loss uses `TEXT`. Continue counting after failure up to but excluding exposure end. For metric 81 sum `n_lowelev` and `n_grid_cov` over evaluated targets and divide the first sum by the second.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-001"></a>REQ-EVL-001 | Changing only evaluation settings shall preserve the other four [stream hashes](03_execution_semantics.md#381-streams) for repeatable, successful runs with the oracle disabled. | Zero differences in `truth`, `timeline`, `meas` and `track`. | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-EVL-001]` compares `evaluation.acc.maneuver_thr_mps2` set to `[5.0]` and `[5.0, 1.0]`. |
| <a id="req-evl-002"></a>REQ-EVL-002 | Control and plug-in interfaces shall expose no evaluator state or outcome. | Two evaluation headers guarded before includes and no direct quoted `eval/` includes in the eight service headers checked. | [test_headers.cpp](../../tests/unit/services/test_headers.cpp) `[services][headers]` |
| <a id="req-evl-003"></a>REQ-EVL-003 | The evaluator shall apply [EQ-11-001](#eq-11-001) and [EQ-11-002](#eq-11-002) to determine the interval and inclusion. | [TV-EVL-004](#tv-evl-004) C02b and C04 `SHORT`, C03 F0 at 1,201,000 µs, C14 `NO_CUE`. With the example settings, changing $`T_{min}`$ to 200,000 µs changes $`T_{cm}`$ to 1,401,000 µs. | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]` and [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` |
| <a id="req-evl-029"></a>REQ-EVL-029 | The evaluator shall count low-elevation exposure by [EQ-11-056](#eq-11-056). | Three of five samples in [TV-EVL-021](#tv-evl-021). In the evaluator case, 0 low out of 100 covered. | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost]` and [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[EVL][evaluator]` |

## 11.2 Track-to-truth correspondence (MDL-EVL-ASSIGN-v1)

<a id="mdl-evl-assign-v1"></a>
### MDL-EVL-ASSIGN-v1 Binding, primary tracks and track swaps

Each track starts from a cue. The evaluator *binds* the track to the target of that cue, even if the track later follows another target. The first track confirmed for a target while scoring is active becomes its **primary track**. The *misassociation marker* detects successive updates with detections from elsewhere, while the *swap counter* records changes of assignment under [Algorithm 11.2](#algorithm-11-2).

<a id="eq-11-003"></a>
**EQ-11-003 Binding, primary tracks, false and duplicate tracks** [A] to keep the scoring reference fixed through association errors (ADR-1106)

```math
\begin{aligned}
\pi(c)&=\begin{cases}
i & \text{if the initiating cue of track }c\text{ identifies target }i,\\
\mathrm{NONE}&\text{otherwise},
\end{cases}\\
c_i&=\mathrm{first}\{c:\pi(c)=i,\ i\text{ is OPEN when the confirmation of }c\text{ is processed}\}.
\end{aligned}
```

A track without a matching target has $`\pi(c)=\mathrm{NONE}`$. A target is `OPEN` from coverage entry while scoring remains active. Selection follows processing order even at equal times. Until selection the primary track ID is 0. Selection produces `EVAL_PRIMARY` and fixes $`c_i`$ for the rest of the run.

Assign the following roles in `tracks.csv` at run end. Count confirmed tracks even if they have since been removed.

| Track | Role | Contribution to metrics 59 and 60 |
|---|---|---|
| Never confirmed | `UNCONFIRMED` | Neither |
| Confirmed without a bound target | `FALSE_TRACK` | One false track (59) |
| Confirmed and selected for its target | `PRIMARY` | Neither |
| Confirmed and bound but not selected, even if the target has no primary | `REDUNDANT` | One redundant track (60) |

Every cue in a run comes from a target, and each target supplies at most one cue. Thus `N_FALSE_TRACKS` is zero and `N_REDUNDANT_TRACKS` counts only tracks confirmed after their target's exposure ended [D].

<a id="eq-11-004"></a>
**EQ-11-004 `MISASSOC` marker under `PROVENANCE`** [A] to distinguish sustained foreign updates from isolated ones

```math
n_c\gets\begin{cases}
n_c+1 & \exists d\in D_u:\mathrm{source}(d)\ne\pi(c),\\
0 & \text{otherwise}.
\end{cases}
```

Start the consecutive count $`n_c`$ at zero when $`c`$ becomes primary. For each individual update $`u`$ of that track, while the target remains `OPEN`, inspect the full list $`D_u`$ of detection IDs. Use the single [origin label](06_radar_sensor_model.md#eq-06-040) for each detection, even for a merged return. One foreign detection suffices, including a false alarm, which has no target. An empty list resets the count, while a look without an update leaves it unchanged.

With [`OWN-ECHO`](06_radar_sensor_model.md#mdl-rad-multitgt-v1) no neighbor can supply a detection. Only false alarms can advance the count for `MISASSOC_FRAC`.

Apply any [pre-update check](#eq-11-006) first. On first reaching the required count $`M_{sw}`$, emit `EVAL_MISASSOC` with event time $`t_{mis,i}=t_u`$ and record time `t_us` at look end. The marker persists. It can label a later F1, but cannot cause one. Metric 55 gives the fraction of evaluated targets with a primary for which the marker exists and $`t_{mis,i}\lt t_{evt,i}`$.

<a id="eq-11-005"></a>
**EQ-11-005 Swap counter** [A] to count changes of assignment without changing the scoring reference

```math
\begin{aligned}
\mathcal Y(t)&=\{i:t_{in,i}\le t\lt t^G_{out,i}\},\\
j^*(c,t)&=\arg\min_{j\in\mathcal Y(t)}(d_N(c,j,t),j),\\
N_{swap,c}&=\sum_t[a_c^-(t)\ne\mathrm{NONE}]\,[a_c^+(t)\ne a_c^-(t)].
\end{aligned}
```

At each grid instant after the target checks, process live confirmed tracks $`\mathcal A(t)`$ independently in increasing track ID. Include all targets still in their first coverage interval, even after failure or if later excluded. Compare the track prediction with each such truth position using [EQ-11-013](#eq-11-013). Break ties by smaller target ID. The best candidate $`j^*`$ qualifies only if it exists and its distance is **strictly less** than the assignment threshold $`A_{th}`$.

<a id="algorithm-11-2"></a>
**Algorithm 11.2 Swap assignment at a grid instant**

Divergence means that the distance to the assigned target exceeds the divergence threshold $`D_{th}`$. Start with assignment $`a_c=\mathrm{NONE}`$, no divergence and zero swaps. Superscripts $`-`$ and $`+`$ denote assignment before and after the step. Use the first matching row.

| Prior assignment | Action |
|---|---|
| None | Take the qualifying candidate, if any. The first assignment does not increment the swap count. |
| Assigned target has left $`\mathcal Y(t)`$ | Take a qualifying candidate and clear divergence. Otherwise keep the old assignment and flag. |
| Assigned target remains and its distance exceeds $`D_{th}`$ | Set the divergence flag. If a candidate qualifies, take it and clear the flag. |
| Assigned target remains at distance $`\le D_{th}`$ | Keep it even if another target is closer. Clear divergence. |

For each change from one target to another, increment the track's swap count and emit `EVAL_SWAP` at the grid time with the previous `target_id` and the new `swap_to`. The target row reports its primary's count. Metric 56 sums the counts of all confirmed tracks. Because `N_SWAP` compares positions, it can count a change of assignment even under [`OWN-ECHO`](06_radar_sensor_model.md#mdl-rad-multitgt-v1), when neither track used the other's echo.

For example, a closer neighbor need not cause a swap. Start with no assignment, targets 1 and 2 present and both thresholds 1. Distances (0.5, 3.0) assign target 1. At (0.5, 0.4) keep target 1. At (2.0, 0.4) the track diverges from target 1 and qualifies for target 2. Count one swap and clear the divergence flag.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.misassoc_count` | $`M_{sw}`$ | Consecutive foreign updates | — | `int64` | 3 | [1, 100] | Require persistence across updates (ADR-1112) | [A] | `REFERENCE` |
| `evaluation.assign.assign_thr` | $`A_{th}`$ | Assignment threshold in $`d_N`$ | — | `float64` | 1.0 | (0, 10] | Assign inside the loss boundary (ADR-1106) | [A] | `REFERENCE` |
| `evaluation.assign.diverge_thr` | $`D_{th}`$ | Divergence threshold in $`d_N`$ | — | `float64` | 1.0 | (0, 10] | Use that same boundary for divergence (ADR-1106) | [A] | `REFERENCE` |

**Record of MDL-EVL-ASSIGN-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `PROVENANCE` (default, only variant) binds the track by cue. |
| Domain and errors | $`D_{th}\lt A_{th}`$ gives `E-CFG` (`CFG_CROSS_KEY`). |
| Code | [assignment.cpp](../../src/eval/assignment.cpp), [judge.cpp](../../src/eval/judge.cpp), [evaluator.cpp](../../src/eval/evaluator.cpp) |
| Tests | [TV-EVL-004](#tv-evl-004), [TV-EVL-017](#tv-evl-017), [TST-EVL-011](#tst-evl-011), [TST-EVL-012](#tst-evl-012) |
| Sources | [MathWorks (2026)](C_references.md#mw-trackassignmentmetrics), `trackAssignmentMetrics` [B] for assignment, divergence and swaps |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-011"></a>REQ-EVL-011 | The evaluator shall bind once by [EQ-11-003](#eq-11-003) and mark consecutive foreign updates by [EQ-11-004](#eq-11-004). | With $`M_{sw}=2`$, primary track 1, `MISASSOC` at 3,000,500 µs and F1 labeled `MISASSOC` at 4,000,500 µs. In the multiple-track case, one false and one redundant track. | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) and [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][evaluator]` |
| <a id="req-evl-012"></a>REQ-EVL-012 | Swap counting shall follow [Algorithm 11.2](#algorithm-11-2). | Exact assignments, swap counts and divergence flags in [TV-EVL-017](#tv-evl-017) S1–S4. The separate target-exit case gives one swap and a clear divergence flag. | [test_assignment.cpp](../../tests/unit/eval/test_assignment.cpp) `[TV][EVL][assign]` |

## 11.3 Evaluation times (MDL-EVL-SAMPLE-v1)

<a id="mdl-evl-sample-v1"></a>
### MDL-EVL-SAMPLE-v1 F1 evaluation times

A loss check compares the primary track with truth at the **sample time** $`\tau`$. The default rule `GRID-PREDWELL-EVENT` checks every 50 ms, even when the scheduler gives the track no looks. Four other checks cover the first dwell, updates from other looks, termination and run end.

A check triggered by an update runs at look end but keeps the measurement time as its sample time. The check kind determines which estimate to compare and which decisions are possible.

| Kind | Sample time | Estimate | Possible judgment |
|---|---|---|---|
| `GRID` | Grid instant before $`T_{end}`$ | Predict at the tick | Coverage censoring or F1 between looks or during a look |
| `PREPOINT` | First dwell start $`t_s=s_J+t_{sw}`$ of the primary's own `TRACK` look | Prediction for $`t_s`$ obtained at dispatch | Coverage censoring or F1 before the look's measurements |
| `PREUPDATE` | $`t_u`$ of each opportunistic update from another look | Saved position immediately before that update | Coverage censoring or F1 before incorporating another look's detection |
| `TERM` | Termination time before removal | Predict for the primary at termination | Coverage, F1, then any remaining [termination decision](#1151-failure-causes) |
| `END` | $`T_{end}`$ for an open primary with exposure remaining | Predict at run end | Coverage or F1, then end of exposure |

<a id="eq-11-006"></a>
**EQ-11-006 `GRID-PREDWELL-EVENT` evaluation-time set** [A] to check predictions before corrections and during gaps in service (ADR-0025)

```math
\begin{aligned}
c&=c_i,\qquad t_{a,i}=\max(t_{conf,c},t_{in,i}),\\
\mathcal T^{F1}_i&=\mathcal G
  \cup\{t_s(J):J\text{ is an own TRACK look of }c\}
  \cup\{t_u:u\in\mathcal U^{oth}_c\}\cup\mathcal T^X_i .
\end{aligned}
```

These are candidate times for a track that has become primary. $`\mathcal U^{oth}_c`$ contains updates from other looks ([CH07 7.6.6](07_tracker_track_management.md#766-opportunistic-updates-and-unassociated-detections), ADR-0029) and $`\mathcal T^X_i`$ contains primary termination and scenario end where applicable. Checks that fall on the same time stay separate and run one after the other. A check on a look or update needs truth at its sample time. [Algorithm 11.3](#algorithm-11-3) processes each check in turn, including **the one that ends scoring**, whereas [accuracy samples](#mdl-evl-acc-v1) must lie before $`t_{evt,i}`$.

<a id="eq-11-007"></a>
**EQ-11-007 Experimental `POST-UPDATE` evaluation-time set** [A] to isolate errors remaining after correction

```math
\mathcal T^{F1,PU}_i=\{t_{post}(\ell):\ell\text{ updates }c_i,\ f_{J(\ell)}>t_{conf,c_i}\}.
```

Experimental `POST-UPDATE` tests for F1 only at the last measurement time $`t_{post}(\ell)`$ of each [updated look](#updated-looks) $`\ell`$ whose job $`J(\ell)`$ ends after confirmation (`UPDATE`). It makes no `PREPOINT` or `PREUPDATE` check, so only `GRID`, `UPDATE`, `TERM` and `END` can censor a target as `COVERAGE`. Terminations are judged as usual. At look end, apply the [marker rule](#eq-11-004) to every update first. Then check the updated primaries in increasing track ID order, before any termination from the look. Only direct evaluator tests can select this rule.

<a id="eq-11-008"></a>
**EQ-11-008 Estimate used at an evaluation time** [D]

```math
\hat{\mathbf p}_c(\tau)=
\begin{cases}
\mathbf p^-_c(\tau) & \text{GRID, TERM, END},\\
\mathbf p^-_c(t_s\mid s_J) & \text{PREPOINT},\\
\mathbf p^-_{c,u} & \text{PREUPDATE},\\
\mathbf p^+_{c,\ell} & \text{UPDATE}.
\end{cases}
```

Here $`\mathbf p^-`$ is the position from the [combined prediction](07_tracker_track_management.md#eq-07-027). For `PREPOINT` use the [dispatch prediction](#1103-inputs-and-call-sites), and for `PREUPDATE` the position predicted immediately before update $`u`$. The last row uses the position from the final [combined posterior](07_tracker_track_management.md#eq-07-031).

A target whose lifetime [ends before run end](03_execution_semantics.md#324-truth-lifetime) gets no final F1 check. A check at $`T_{end}`$ uses the target's state at that time, also if its lifetime ends exactly there. `GRID` takes no sample at run end.

<a id="algorithm-11-3"></a>
**Algorithm 11.3 Processing one loss check**

1. Skip the check unless the target is `OPEN` and $`\tau\ge t_{in,i}`$. When a track ends (`TERM`) while the target has another track as its primary, skip it too.
2. Take the estimate for this kind from [EQ-11-008](#eq-11-008). An F1 decision needs a primary track, $`\tau\ge t_{a,i}`$, an available estimate and a check kind that the chosen rule uses for F1 ([EQ-11-006](#eq-11-006) or [EQ-11-007](#eq-11-007)).
3. Apply the first matching row of [Algorithm 11.5](#algorithm-11-5). Rows 1 and 2 apply to every kind and the later rows only to `TERM`.

<a id="first-dwell-checks"></a>
**First-dwell checks.** With the default switching time of zero, $`t_s=s_J`$ and the check runs at dispatch. With a positive switching time it waits until $`t_s`$ and runs before the evaluator handles any later event, including a target's spawn but not a sensor return, a release clamp, `DEFER` or `ADMIT`. Grid work at $`t_s`$ comes first, so a grid loss at that instant wins.

The event keeps $`t_s`$ as its event time and records when the check ran. A check due at or after $`T_{end}`$ is dropped. In `looks.csv`, `f1_pre_ok` is true if the in-coverage F1 test passed, false if it found loss and empty if no such test ran. [Visibility](#eq-11-016) is sampled independently while the primary lives. For tests (`meta.purpose` = `TEST`), `test.eval.prepoint_off` = `true` turns the first-dwell checks off.

**Delay.** Under [EQ-11-006](#eq-11-006), a position error that stays above a limit through the next grid check is detected within 50 ms [D] while the target remains in coverage and its primary is still scored. A shorter excursion can go unobserved. A check reported at look end can lag its sample by up to $`k\,t_{d,J}`$.

The grid spacing has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| $`\Delta_E`$ | 50,000 µs | Sample at the 20 Hz trajectory rate of [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1, B-5 [P]. |

**Record of MDL-EVL-SAMPLE-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `GRID-PREDWELL-EVENT` (default), prediction checks. `POST-UPDATE` (experimental), grouped posterior checks. |
| Domain and errors | Selecting `POST-UPDATE` in configuration gives `E-CFG` (`CFG_MODEL_ID`). |
| Numerical method | [CH03](03_execution_semantics.md#inf-num-v1) N1 and N3 through the tracker prediction. |
| Deviations | PRM-113 adds grid checks between looks to the pre-update order of [Blair and Watson (1996)](C_references.md#blair1996tr), fig. 1.2, p. 1-3. |
| Code | [evaluator.cpp](../../src/eval/evaluator.cpp), [judge.cpp](../../src/eval/judge.cpp) |
| Tests | [TV-EVL-003](#tv-evl-003), [TST-EVL-004](#tst-evl-004) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-004"></a>REQ-EVL-004 | The evaluator shall use the check kind and state when the check runs to select F1 samples and the estimates in [EQ-11-008](#eq-11-008). | In [TV-EVL-003](#tv-evl-003), F1 at 18,521,811 µs (`PREPOINT`) with either pointing variant, at 18,550,000 µs (`GRID`) with first-dwell checks disabled, and F2B at 25,522,811 µs in the direct `POST-UPDATE` case. | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-004]` |

## 11.4 Truth-based loss (MDL-EVL-LOST-v1)

<a id="mdl-evl-lost-v1"></a>
### MDL-EVL-LOST-v1 Truth-based loss (F1)

By default a target counts as lost (F1) as soon as a [loss check](#mdl-evl-sample-v1) finds its primary track off by **more than one two-way beamwidth** in bearing or elevation, or by **more than 2,362.5 m** in range. This width is the full angle within which a target returns at least half the signal power it would return at the beam center ([EQ-06-027](06_radar_sensor_model.md#eq-06-027)). It is taken at the estimated direction because that is where a beam following the estimate would point [A]. It grows from about 1.594° straight ahead of the antenna face (*broadside*) to 3.188° at 60° off it [D]. The [pointing metrics](#eq-11-020) use the actual command.

<a id="eq-11-009"></a>
**EQ-11-009 Axis errors and estimated broadside angles** [D]

```math
\begin{aligned}
(r,B,E)&=g_{BE}(\mathbf p_i),&
(\hat r,\hat b,\hat e)&=g_{BE}(\hat{\mathbf p}_c),\\
\delta r&=r-\hat r,&
\delta b&=\mathrm{wrap}(B-\hat b),\qquad\delta e=E-\hat e,\\
\hat x_b&=\hat b,& \hat x_e&=\hat e-e_b,\\
\gamma&=2\arcsin\!\left(\min\!\left(1,\tfrac12\lVert\mathbf d_i-\hat{\mathbf d}_c\rVert\right)\right).
\end{aligned}
```

Use [CH04's radar coordinates](04_coordinates_earth.md#eq-04-009) for slant range, bearing relative to the face azimuth and elevation. Hats here denote the estimate. Wrap [only the bearing difference](04_coordinates_earth.md#eq-04-011) (ADR-0401). The two broadside angles measure offsets from the face normal, with tilt $`e_b`$ in elevation. For separation $`\gamma`$, use the ENU unit directions to target and estimate in [EQ-04-018](04_coordinates_earth.md#eq-04-018).

<a id="eq-11-010"></a>
**EQ-11-010 Beamwidth** [A] to keep the reference pattern fixed across sensor settings (ADR-1105)

```math
\begin{aligned}
\theta^B&=\Theta(\min(\lvert\hat x_b\rvert,60^\circ)),\qquad
\theta^E=\Theta(\min(\lvert\hat x_e\rvert,60^\circ)),\\
\Theta(x)&=\begin{cases}
\theta_{2w}(x)&\text{MODEL},\\
\theta_T/\cos x&\text{TEXT}.
\end{cases}
\end{aligned}
```

For `MODEL`, take the **full two-way half-power width** from the [CH06 table](06_radar_sensor_model.md#eq-06-027) for `BLAIR-PI` (power 4) on each axis. Experimental `TEXT` joins the two published widths, 1.6° at broadside and 3.2° at 60° [P], by a secant law [A] to reproduce both endpoints ([Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1).

<a id="eq-11-011"></a>
**EQ-11-011 `AXIS` loss test** [P] limits from Blair and Watson, p. 6-1, [A] separate angles to follow the two pattern axes

```math
L_i(\tau)=[\lvert\delta b\rvert>\theta^B]\ \lor
[\lvert\delta e\rvert>\theta^E]\ \lor
[\lvert\delta r\rvert>\rho_g G_r].
```

Here $`\rho_g`$ is the number of gates and $`G_r`$ the gate length. The range limit is $`1.5\times1{,}575=2{,}362.5`$ m [D]. Compare magnitudes directly. **Equality passes** on each axis. The column `axes` of `eval_events.csv` lists every violated limit in this order, `B` for bearing, `E` for elevation and `R` for range.

<a id="eq-11-012"></a>
**EQ-11-012 Experimental `ANGULAR` loss test** [A] to apply the tighter width to the total angular separation

```math
L_i(\tau)=[\gamma>\min(\theta^B,\theta^E)]\ \lor
[\lvert\delta r\rvert>\rho_g G_r].
```

This criterion records `A` for angular separation and `R` for range, written `RA` if both fail. The [visibility test](#eq-11-014) remains axis by axis.

<a id="eq-11-013"></a>
**EQ-11-013 Normalized distance** [D]

```math
d_N=\begin{cases}
\dfrac{\lvert\delta r\rvert}{\rho_g G_r}&\hat r\lt 1\ \mathrm{m},\\[3pt]
\max\!\left(\dfrac{\lvert\delta b\rvert}{\theta^B},
            \dfrac{\lvert\delta e\rvert}{\theta^E},
            \dfrac{\lvert\delta r\rvert}{\rho_g G_r}\right)&\text{AXIS otherwise},\\[3pt]
\max\!\left(\dfrac{\gamma}{\min(\theta^B,\theta^E)},
            \dfrac{\lvert\delta r\rvert}{\rho_g G_r}\right)&\text{ANGULAR otherwise}.
\end{cases}
```

Use $`d_N`$ in [swap counting](#eq-11-005) and event records. Dividing first could round a ratio at the boundary, so use the original comparisons for F1 [A].

**Near the radar.** Below 1 m the direction is undefined. For an estimate that close, test range alone, set visibility false and leave both angular errors and both widths empty in `eval_events.csv`. A beam commanded from a near-site prediction uses the [substitute aim](08_resource_management.md#83a1-pointing-prediction), which is the command used for pointing error. A target closer than 1 m is outside coverage, counts as invisible and gives no pointing sample.

For a true range of at least 1 m, report `W-EVLRMIN` for a range-only estimate and `W-EVLBWCLAMP` when either width argument exceeds 60° in magnitude. Each comes at most once per track, whether the comparison serves a loss check, visibility or swap counting. A first-dwell check dates it at dispatch.

**Example.** A bearing change of 0.02° can change the decision. Use `AXIS`, `MODEL`, tilt 15°, range 80,000 m and elevation 15° for both truth and estimate. With estimated bearing 0°, both widths are about 1.5936962°. At true bearing 1.59° the largest ratio is $`1.59/1.5936962\approx0.997681`$ and the track passes. At 1.61° it is about 1.010230 and the sole violation is `B`.

These constants have no configuration keys.

| Quantity | Value | Purpose |
|---|---|---|
| $`\theta_T`$ | 1.6° | Broadside width for `TEXT` [P], Blair and Watson, p. 2-1 |
| Maximum angle | 60° | Limit the width argument to the [table endpoint](06_radar_sensor_model.md#eq-06-027) [D]. |

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.lost.bw_source` | — | Width source (`TEXT` experimental) | — | `enum{MODEL, TEXT}` | MODEL | — | Match the reference pattern (ADR-0008) | [A] | `REFERENCE` |
| `evaluation.lost.range_gates` | $`\rho_g`$ | Range limit in gates | — | `float64` | 1.5 | 1.5 (fixed) | Blair and Watson, p. 6-1 | [P] | `REFERENCE` |
| `evaluation.lost.gate_len_m` | $`G_r`$ | Gate length for loss | m | `float64` | 1575.0 | 1575.0 (fixed) | Blair and Watson, p. 2-1 | [P] | `REFERENCE` |

**Record of MDL-EVL-LOST-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `AXIS` (default) compares bearing and elevation separately. `ANGULAR` (experimental) compares the angle between directions. |
| Domain and errors | Selecting `ANGULAR` in configuration gives `E-CFG` (`CFG_MODEL_ID`). |
| Deviations | PRM-112 uses the two-way width of p. 6-1 for the beamwidth on p. 1-2. PRM-611 takes `MODEL` widths from the pattern. PRM-612 distinguishes the gate length for loss from the [sensor's ±775 m gate](06_radar_sensor_model.md#mdl-rad-range-v1). |
| Code | [lost.cpp](../../src/eval/lost.cpp), [evaluator.cpp](../../src/eval/evaluator.cpp) |
| Tests | [TV-EVL-001](#tv-evl-001), [TV-EVL-002](#tv-evl-002), [TV-EVL-004](#tv-evl-004), [TST-EVL-005](#tst-evl-005), [TST-EVL-006](#tst-evl-006), [TST-EVL-007](#tst-evl-007) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-005"></a>REQ-EVL-005 | The evaluator shall apply the strict loss limits in [EQ-11-011](#eq-11-011) or [EQ-11-012](#eq-11-012). | [TV-EVL-002](#tv-evl-002) A–I with `MODEL`, both decisions and visibility, `AXIS` mask and distance. With `TEXT`, `AXIS` mask and distance. Absolute distance tolerance $`10^{-6}`$. In J, `MODEL` at 0.5 m estimated range, `R` alone and invisible for both criteria. | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-005]` |
| <a id="req-evl-006"></a>REQ-EVL-006 | The evaluator shall use the two-way table at each estimated broadside angle for `MODEL`. | [TV-EVL-001](#tv-evl-001) widths for both sources at eight angles within $`10^{-9}`$ rad absolute. With two tracks, one beyond the width limit and one near the radar, one warning of each kind across repeated checks. | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-006]` and [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-005][TST-EVL-006]` |
| <a id="req-evl-007"></a>REQ-EVL-007 | Subsequent recovery shall leave the first F1 decision unchanged. | [TV-EVL-004](#tv-evl-004) C05 retains F1 at 40,050,000 µs after recovery. | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]` |

## 11.5 Failure causes and survival (MDL-EVL-FAIL-v1)

<a id="mdl-evl-fail-v1"></a>
### MDL-EVL-FAIL-v1 Failure causes, censoring, and survival

Scoring ends at the first failure. An evaluated target whose observation ends without failure is *censored* and counts as a success. [Survival](#1153-survival-and-cause-specific-cumulative-incidence) also takes account of how long each target was observed.

### 11.5.1 Failure causes

**Loss** means F1 alone. [Track termination](07_tracker_track_management.md#mdl-trk-delete-v1) can occur after loss or supply a separate failure cause.

| Cause | The target fails when |
|---|---|
| `F0` | No track of the target had been confirmed when its exposure ended, unless `F3` came first. |
| `F1` | A loss check found the primary track farther from the target than the [limits of 11.4](#mdl-evl-lost-v1). The track itself may live on. |
| `F2A` | The tracker deleted the primary track while the target was in coverage, and a beam and range gate centered on the estimate would still have contained the target ([EQ-11-014](#eq-11-014)). |
| `F2B` | The same deletion, but the target lay outside that beam or gate. |
| `F3` | The policy refused to admit the track (`REJECT`) or dropped it (`SHED`). |

Metrics 2–6 split [overall failure](#eq-11-024) by cause in this order. By default a deletion for a [predicted exit](#predicted-exit) censors the target. The evaluator keeps one state per target until it can determine the outcome.

| State | Meaning | What can change it |
|---|---|---|
| `PRE` | No entry yet | Enter `OPEN` at [coverage entry](#eq-11-001) and emit `EVAL_COV_ENTER`, or exclude at exposure end. |
| `OPEN` | Active, with or without a primary | A check can end scoring or start a hold. Exposure end settles any remaining decision. |
| `HELD` | Predicted exit awaits the remaining exposure under `GRACE` | Only coverage checks continue until the decision or exclusion. |
| `FAILED` | First failure recorded as `EVAL_FAIL` | Only a final exclusion can change the result. |
| `CENSORED` | Observation ended without failure, recorded as `EVAL_CENSOR` | Only a final exclusion can change the result. |
| `EXCLUDED` | Outside $`\mathcal N`$, recorded as `EVAL_EXCLUDE` | Final. |

**Visibility at deletion.** To distinguish two outcomes of an in-coverage deletion, ask whether a beam centered on the estimate would put the target within the specified range and angle window. This geometric test is independent of detection.

<a id="eq-11-014"></a>
**EQ-11-014 Visibility condition** [P] range window from [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.14), p. 2-5, [A] angle window to test proximity to the beam center

```math
V_i(\tau)=[\lvert\delta r\rvert\le h_V]\ \land
[\lvert\delta b\rvert\le f_V\theta^B]\ \land
[\lvert\delta e\rvert\le f_V\theta^E].
```

At deletion use the termination prediction in [EQ-11-008](#eq-11-008) and the errors and widths in [EQ-11-009](#eq-11-009) and [EQ-11-010](#eq-11-010). The range half-length is $`h_V`$ and the angular limit is a fraction $`f_V`$ of each full width. **All three boundaries are inclusive.** The [near-site rules](#eq-11-013) still apply.

<a id="algorithm-11-5"></a>
**Algorithm 11.5 Target state transitions**

Process events in [CH03 queue order](03_execution_semantics.md#331-queue-key). Within one check the first matching row below applies. At a grid instant, a track that ended at look end is judged before the grid check and one ended by the [management tick](07_tracker_track_management.md#7103-decision-order-and-effects) after it.

| Order | Condition | Decision and subreason |
|---|---|---|
| 1 | True position outside coverage | With a primary, censor as `COVERAGE` and put `FOV_ANGLE`, `RANGE_WINDOW` or `EARTH_BLOCK` in `sub_cov`. Without one, stop this check without a decision. |
| 2 | An F1 decision is possible ([step 2](#algorithm-11-3)) and the position error exceeds a [limit](#mdl-evl-lost-v1) | `F1`. Use `MISASSOC` if [already marked](#eq-11-004), otherwise the check kind in [11.3](#eq-11-006). |
| 3 | Primary terminates by `SHED` or `REJECT` | `F3`, with the corresponding reason. Rejection includes a [deferred admission](08_resource_management.md#admission-transitions) decided later. |
| 4 | Primary terminates by `COVERAGE_EXIT` while truth remains inside | Apply the predicted-exit rule below. |
| 5 | Target still in coverage and primary deleted for `EXISTENCE`, `COUNT_K`, `SCORE`, `NO_UPDATE` or `COVARIANCE` | `F2A` if the estimate passes the [visibility test](#eq-11-014), `F2B` if it fails. Keep the deletion reason. |
| 6 | No primary and a bound track terminates by `REJECT` | `F3`, `REJECT`. |
| 7 | No primary and a bound track terminates by `INIT_FAIL` | Save only the first such termination time and track as a provisional `F0`. Stay `OPEN`. |

If no row applies, leave the state unchanged. [11.12](#1112-evaluation-output-types) tells which errors an event row holds.

For example, a deletion can score F2B even when the track passes the F1 check. Suppose an evaluated target is still `OPEN` and in coverage when its primary is deleted for `NO_UPDATE`. With default settings, true range 80,000 m, estimated range 79,100 m and both angular errors zero, the 900 m range error is below the F1 limit of 2,362.5 m but exceeds the visibility limit of 775 m.

<a id="predicted-exit"></a>
**Predicted exit.** The tracker can end a track for a [predicted departure from coverage](07_tracker_track_management.md#mdl-trk-covexit-v1) (`COVERAGE_EXIT`), while the target itself may still be inside. By default (`CENSOR`) the target is then censored as `COVEXIT_PRED` at the termination, because the predicted crossing can come earlier than the true one [A]. The experimental rule `GRACE` puts the target in `HELD`. It keeps any errors, widths, normalized distance and visibility of the estimate at the termination time $`t_{term}`$ and decides at exposure end or at the first grid instant $`t`$ checked in `HELD` with $`t-t_{term}\ge h_C`$, whichever comes first. Here $`h_C`$ is the allowed remaining exposure. At a grid exit it settles exposure end before it tests the elapsed time.

- If exposure ended and $`t^G_{out,i}-t_{term}\le h_C`$, the target is censored as `COVEXIT_PRED`.
- Otherwise row 5 applies to the saved estimate, with subreason `COVERAGE_EXIT`. The event keeps the time $`t_{term}`$.

For example, a predicted exit at 70 s can produce two different outcomes from the same estimate. Suppose the target is evaluated with a confirmed primary, remains in coverage until the grid exit at 80 s and has a visible termination estimate that passes F1. With $`h_C=5`$ s the 75 s tick records F2A dated 70 s. With $`h_C=10`$ s the exit coincides with the limit, so the 80 s tick records censoring dated 70 s.

<a id="grid-order"></a>
**Grid order.** Before run end, visit targets in increasing ID. For each live target whose exposure has not ended, process entry, `GRID`, first exit and the [low-elevation counts](#eq-11-056), in that order. Then decide any due hold and observe [visibility](#eq-11-016) for a live primary. Once all targets have been checked, process [swaps](#eq-11-005), grid accuracy for open primaries, [GOSPA](#mdl-evl-gospa-v1) if enabled and finally equal-time [first-dwell checks](#first-dwell-checks).

**Exposure end.** End exposure once, on the first applicable endpoint in [EQ-11-001](#eq-11-001). Test for [exclusion](#eq-11-002) first, discarding any hold on an excluded target. For evaluated targets, settle a hold as above or keep an existing decision. For a target still open use the first applicable row.

| Condition at exposure end | Result | Event time |
|---|---|---|
| A primary exists | Censor with `COVERAGE` and its reason, `TRUTH_END` or `SCENARIO_END` as applicable | $`t^G_{out,i}`$ |
| A provisional initiation failure exists | `F0`, `INIT_FAIL`, with the saved track ID | Saved termination time |
| Neither a primary nor a provisional failure | `F0`, `NOT_CONFIRMED`, without a track ID | $`\max(t_{ref,i}+T_{cm},t_{in,i})`$ |

**Event time and record time.** `t_evt_us` is the instant being judged and `t_us` the time at which the decision was recorded. They agree unless the decision had to wait. A `PREUPDATE` or `UPDATE` check is recorded at look end, a [first-dwell check](#first-dwell-checks) when it runs, a decision held under `GRACE` when it is settled and `F0` at exposure end. An exclusion takes exposure end for both times.

<a id="eq-11-015"></a>
**EQ-11-015 Event time and cause** [D]

```math
T_i=t_{evt,i}-t_{in,i},\qquad
\delta_i=[\mathrm{state}_i=\mathrm{FAILED}],\qquad
J_i\in\{\mathrm{F0},\mathrm{F1},\mathrm{F2A},\mathrm{F2B},\mathrm{F3}\}\quad(\delta_i=1).
```

For each evaluated target $`T_i`$ measures time from **coverage entry**, including any wait for the cue. $`\delta_i`$ indicates a failure with cause $`J_i`$. Censored targets have cause `NONE`. Metric 63 is the fraction of evaluated targets censored as `COVEXIT_PRED`. For each such target set `covexit_residual_us` to $`t^G_{out,i}-t_{evt,i}`$. Metric 73 divides their summed residual by $`\sum_{i\in\mathcal N}(t^G_{out,i}-t_{in,i})`$.

### 11.5.2 Resources wasted after F1

A lost target's track can live on and keep using the antenna until the tracker deletes it. The evaluator reports that delay (`lambda_del_us`) and the beam time (`waste_time_us`) and energy (`waste_energy_j`) spent during that delay. The deletion time $`t_{del,c}`$ (`t_del_us`) is the time of any termination of the primary track strictly before $`t_{end,i}`$, including a rejection. Otherwise the track counts as not deleted, and its deletion time, delay and deletion reason stay empty in `targets.csv`.

<a id="eq-11-016"></a>
**EQ-11-016 Post-loss deletion delay and wasted beam time** [D]

```math
\begin{aligned}
t_{w,i}&=\begin{cases}t_{del,c}&\text{if recorded},\\t_{end,i}&\text{otherwise},\end{cases}
&\Lambda_i&=t_{del,c}-t_{F1,i}\quad\text{if recorded},\\
\mathcal W_i&=\{J\in\mathcal J_c:t_{F1,i}\le s_J\lt t_{w,i}\},\\
W_i^{time}&=\sum_{J\in\mathcal W_i}(k_Jt_{d,J}+t_{sw}),&
W_i^{energy}&=\sum_{J\in\mathcal W_i} k_J\big(P_t\tau_e(w)\big).
\end{aligned}
```

Here $`t_{F1,i}`$ is the F1 event time and $`\mathcal J_c`$ contains the completed jobs of primary $`c=c_i`$. Count the entire job if its start falls in the interval. A job already in progress at loss contributes nothing. Sum each job's dwell time and one switch in integer microseconds. For joules compute [energy per dwell](06_radar_sensor_model.md#eq-06-076) first, multiply by dwell count and add in increasing start order from 0.0 in binary64. Both sums are zero without F1.

Metric 57 averages $`\Lambda_i`$ for evaluated F1 targets with recorded deletion. [Metric 75](#eq-11-055) also accounts for undeleted tracks. Metric 58 divides the sum of wasted beam time over evaluated F1 targets by run duration $`T_{end}`$. With no F1 the numerator and term count are both zero.

**Delay after loss of visibility.** The delay `lambda_vis_us`, $`\Lambda_i^{vis}`$, measures the final uninterrupted series of invisible samples through deletion. It does not require F1.

```math
\Lambda_i^{vis}=t_{del,c}-t_{vis,i},\qquad
t_{vis,i}=\min\{\tau\in\mathcal T^V_c:
  \forall \tau'\in\mathcal T^V_c\cap[\tau,t_{del,c}],\ \neg V_i(\tau')\}.
```

Form $`\mathcal T^V_c`$ from grid instants at or after confirmation, own first-dwell starts and termination while the primary is live and truth exists, including observations after scoring ends. Use the corresponding predictions in [EQ-11-008](#eq-11-008) and [apply](#first-dwell-checks) the first-dwell observation at its sample time in the sequence. Start the series on the first false result and clear it on every true one. If termination starts the series, the delay is zero.

Report this delay only for a recorded deletion other than `REJECT` or `INIT_FAIL` with a series still open at termination. Otherwise it stays empty.

### 11.5.3 Survival and cause-specific cumulative incidence

Survival estimates the probability that a target has not yet failed by an elapsed time. Cumulative incidence estimates the probability of failure by that time from one particular cause. For each cell pool the [observations](#eq-11-015) of evaluated targets from `OK` runs, for `ALL` and for each reported class separately. An empty pool gives undefined estimates.

Let $`u_m`$ be the distinct failure times in increasing order. The risk count $`n_m`$ includes targets still under observation immediately before $`u_m`$, **including those censored at that time**. Of the $`d_m`$ failures then, $`d_{q,m}`$ have cause $`q`$.

<a id="eq-11-017"></a>
**EQ-11-017 Kaplan–Meier survival** [D]

```math
n_m=\sum_i[T_i\ge u_m],\qquad
d_m=\sum_i[T_i=u_m]\delta_i,\qquad
\hat S(x)=\prod_{u_m\le x}\left(1-\frac{d_m}{n_m}\right).
```

<a id="eq-11-018"></a>
**EQ-11-018 Aalen–Johansen cause-specific cumulative incidence** [D]

```math
d_{q,m}=\sum_{i:\delta_i=1}[T_i=u_m][J_i=q],\qquad
\widehat{\mathrm{CIF}}_q(x)=\sum_{u_m\le x}
\frac{\hat S(u_{m-1})\,d_{q,m}}{n_m},\qquad \hat S(u_0)=1.
```

At elapsed time $`x`$ include the step exactly at $`x`$. Start survival at 1 and all incidences at 0. At each failure time first update each cause with a positive count, multiplying the **previous** survival by that count before dividing by the risk count. Then multiply survival by $`1-d_m/n_m`$. Censoring alone makes no step. The incidences sum to $`1-\hat S(x)`$ [D].

For example, a target censored at a failure time stays in that time's denominator. Start with four targets. At 10 s one fails by F1 and one is censored. At 20 s one fails by F3 and the other is censored. At 10 s survival is $`3/4`$ and F1 incidence is $`1/4`$. Two remain at risk at 20 s. F3 incidence increases by $`(3/4)\times1/2=3/8`$, leaving survival $`3/8`$.

For each report time $`\tau_j`$ in seconds evaluate at `llround` of $`10^6\tau_j`$ (nearest microsecond, half up). The zero-based index $`j`$ gives metric $`100+j`$ for survival and $`200+10q+j`$ for incidence, numbering causes from 0 in the order at the start of [11.5](#mdl-evl-fail-v1). Use nondecreasing report times. Equal entries retain their separate indices. [Section 11.10.9](#11109-intervals-for-survival-estimates) gives the intervals.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.fail.vis_range_m` | $`h_V`$ | Range half-length | m | `float64` | 775.0 | 775.0 (fixed) | [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.14), p. 2-5 | [P] | `REFERENCE` |
| `evaluation.fail.vis_bw_frac` | $`f_V`$ | Fraction of each two-way width | — | `float64` | 0.5 | (0, 1] | Use half the full width on each side (ADR-0026) | [A] | `REFERENCE` |
| `evaluation.fail.covexit_rule` | — | Predicted exit (`GRACE` experimental) | — | `enum{CENSOR, GRACE}` | CENSOR | — | Allow prediction to lead true exit (ADR-1102) | [A] | `REFERENCE` |
| `evaluation.fail.covexit_grace_us` | $`h_C`$ | Remaining exposure allowed, required for `GRACE` | µs | `int64` | None; required if `evaluation.fail.covexit_rule = GRACE` | [0, 60000000] | Limit the lead allowed for censoring (ADR-1102) | [A] | `REFERENCE · experimental` |
| `evaluation.survival.report_times_s` | $`\tau_j`$ | Time from coverage entry | s | `array<float64>` | [60.0, 120.0, 180.0] | (0, 3600]; Length 1 to 10 | Report at minute intervals through 180 s, within the trajectory duration range of Blair and Watson, table 6.1 (ADR-1104) | [A] | `EXPERIMENT · experimental` |

**Record of MDL-EVL-FAIL-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `FIRST-EVENT` (default, only variant) retains the first outcome subject to the [exclusions](#eq-11-002). |
| Domain and errors | Missing $`h_C`$ under `GRACE` gives `E-CFG` (`CFG_REQUIRED`). Decreasing report times give `E-CFG` (`CFG_CROSS_KEY`). A time overflow gives `E-RES` (`TIME_OVERFLOW`). |
| Deviations | PRM-111 counts every failure cause for overall failure capacity. PRM-114 uses operational deletion for the insufficient-measurements category of Blair and Watson, p. B-6. |
| Code | [judge.cpp](../../src/eval/judge.cpp), [evaluator.cpp](../../src/eval/evaluator.cpp), [survival.cpp](../../src/eval/stats/survival.cpp), [target_terms.cpp](../../src/eval/stats/target_terms.cpp) |
| Tests | [TV-EVL-003](#tv-evl-003), [TV-EVL-004](#tv-evl-004), [TV-EVL-011](#tv-evl-011), [TV-EVL-016](#tv-evl-016), [TV-EVL-021](#tv-evl-021), [TST-EVL-008](#tst-evl-008), [TST-EVL-009](#tst-evl-009), [TST-EVL-010](#tst-evl-010), [TST-EVL-021](#tst-evl-021), [TST-EVL-027](#tst-evl-027), [TST-EVL-029](#tst-evl-029) |
| Sources | [Kaplan and Meier (1958)](C_references.md#kaplan1958nonparametric) and [Aalen and Johansen (1978)](C_references.md#aalen1978empirical) [B] for the estimators |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-008"></a>REQ-EVL-008 | Target outcomes shall follow [Algorithm 11.3](#algorithm-11-3) and [Algorithm 11.5](#algorithm-11-5). | In the 21 classification cases of [TV-EVL-004](#tv-evl-004), exact state, cause, subreason, coverage reason, event and record times in µs. | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]` |
| <a id="req-evl-009"></a>REQ-EVL-009 | An in-coverage operational deletion reaching the visibility decision shall give F2A if the estimate passes the visibility test and F2B otherwise. | [TV-EVL-004](#tv-evl-004) C06 gives F2A, C07 and C15 give F2B. | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]` |
| <a id="req-evl-010"></a>REQ-EVL-010 | A termination check shall test coverage first, then F1 where [Algorithm 11.3](#algorithm-11-3) allows it, then the cause of the termination. | [TV-EVL-004](#tv-evl-004) C08 censors at 60,001,000 µs and C11 gives F1 at 33,001,000 µs. | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]` |
| <a id="req-evl-021"></a>REQ-EVL-021 | The experimental survival and incidence estimates shall follow [EQ-11-017](#eq-11-017) and [EQ-11-018](#eq-11-018). | At five failure times in [TV-EVL-011](#tv-evl-011), absolute error at most $`10^{-10}`$ for each estimate and $`10^{-12}`$ for the deviation of their sum from 1. | [test_survival.cpp](../../tests/unit/eval_stats/test_survival.cpp) `[eval_stats][TV-EVL-011][TST-EVL-021]` |
| <a id="req-evl-027"></a>REQ-EVL-027 | The evaluator shall compute deletion delays and waste by [EQ-11-016](#eq-11-016). | [TV-EVL-003](#tv-evl-003) gives 7,001,000 µs from F1, 9,472,811 µs from loss of visibility, 8,000 µs wasted and 748.8 J within $`10^{-12}`$ relative. | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-004]` |

## 11.6 Accuracy metrics (MDL-EVL-ACC-v1)

<a id="mdl-evl-acc-v1"></a>
### MDL-EVL-ACC-v1 Accuracy metrics

PHAROS measures how closely the primary track follows its target and how closely the beam points at it. Three sampling rules answer different questions.

| Question | Sample | Weight in the error metric |
|---|---|---|
| How accurate is the estimate after new information arrives? | Estimate after the last update (posterior) in each look that updates the track, including another track's look | One per updated look |
| How accurate is the estimate between looks? | Prediction at each retained evaluation grid time | Equal times within a target, then equal targets |
| Where did the radar actually point? | First dwell command of each `TRACK` look on the primary track, even without a detection | One per look |

**Which samples count.** The key `evaluation.acc.sample_set` selects the targets whose samples count, separately for each cell. The default `MAINTAINED` keeps only `CENSORED` targets. Experimental `PRE-FAILURE` also keeps `FAILED` targets. Both omit `EXCLUDED` targets.

Both sets require a sample time **strictly before** the target's event time $`t_{evt,i}`$ from [EQ-11-015](#eq-11-015). Thus the reported root mean square error (RMSE) omits any sample timed at the failure itself.

<a id="updated-looks"></a>
**Updated looks.** All updates of track $`c`$ at a common look end form one group $`\ell`$, whether the look was its own or another track's. Use the last posterior of the group, at measurement time $`t_\ell`$. The whole group counts if the track is primary for target $`i`$, the look ends strictly after confirmation $`t_{conf,c}`$, truth exists at $`t_\ell`$ and $`t_{in,i}\le t_\ell\lt t_{evt,i}`$.

Let $`\mathcal S`$ collect these groups for the selected targets. A superscript $`+`$ denotes the combined posterior at $`t_\ell`$ ([CH07 EQ-07-031](07_tracker_track_management.md#eq-07-031)). Obtain acceleration from the [prediction service](#1103-inputs-and-call-sites) at that time when processing the last update ([CH07 EQ-07-062](07_tracker_track_management.md#eq-07-062)).

<a id="eq-11-019"></a>
**EQ-11-019 Post-update errors and RMSE** [D] with one posterior per look [A] to give a look the same weight regardless of the number of dwell updates

```math
\begin{aligned}
\mathbf e_{p,\ell}&=\hat{\mathbf p}^+_\ell-\mathbf p_i(t_\ell),&
\mathbf e_{v,\ell}&=\hat{\mathbf v}^+_\ell-\mathbf v_i(t_\ell),&
\mathbf e_{a,\ell}&=\hat{\mathbf a}^+_\ell-\mathbf a_i(t_\ell),\\
\mathrm{RMSE}_z&=\sqrt{\frac{\sum_{\ell\in\mathcal S}\lVert\mathbf e_{z,\ell}\rVert^2}
{\lvert\mathcal S\rvert}},&&z\in\{p,v,a\}.
\end{aligned}
```

Here $`p,v,a`$ identify position, velocity and acceleration.

**Grid samples.** At a grid time $`t`$ after the [target checks](#algorithm-11-5), take a sample only if the target is still `OPEN`, truth is available and its primary track is live. Use the combined prediction of [EQ-11-008](#eq-11-008), including updates already processed at $`t`$, and query acceleration at $`t`$.

The retained set $`\mathcal G_i`$ contains the samples in $`[t_{a,i},t_{evt,i})`$, where $`t_{a,i}`$ is the later of confirmation and coverage entry ([EQ-11-006](#eq-11-006)). Compute a mean squared error (MSE) for each target. Let $`\mathcal N^G_\varrho`$ contain the selected targets with at least one retained sample in run $`\varrho`$.

<a id="eq-11-052"></a>
**EQ-11-052 Position and velocity errors at grid times** [D] with equal target weights [A] to keep long tracks from dominating the result (ADR-1103)

```math
\begin{aligned}
\mathrm{MSE}^G_{z,i}&=\frac{\sum_{t\in\mathcal G_i}
 \lVert\hat{\mathbf z}_c(t)-\mathbf z_i(t)\rVert^2}{\lvert\mathcal G_i\rvert},
\qquad z\in\{p,v\},\\
\mathrm{RMSE}^G_z&=\sqrt{\frac{\sum_\varrho\sum_{i\in\mathcal N^G_\varrho}
\mathrm{MSE}^G_{z,i}}{\sum_\varrho\lvert\mathcal N^G_\varrho\rvert}}.
\end{aligned}
```

For example, more updated looks on one target give it more weight in [EQ-11-019](#eq-11-019). Suppose two maintained targets in one run have position error magnitudes of 3 m and 9 m respectively at every sample of both kinds. With three updated looks on the first and one on the second, the post-update result is $`\sqrt{(3\cdot9+81)/4}=\sqrt{27}`$ m. With two grid samples on each, the grid result is $`\sqrt{(9+81)/2}=\sqrt{45}`$ m [D].

**Pointing samples.** A `TRACK` look on the confirmed primary track gives one sample if its first dwell start $`t_s`$ satisfies $`t_{in,i}\le t_s\lt t_{evt,i}`$ and the target is then alive and at least 1 m from the site. Coverage is not checked again. The sample compares the first command with truth at $`t_s`$. The command is the one actually sent, with its gate center and [commanded angles](08_resource_management.md#eq-08-011). It can be a [near-site substitute](08_resource_management.md#83a1-pointing-prediction) or, under `REQUEST-TIME`, one stored when the request was accepted or last revised, so it can differ from the prediction used for the [loss check](#eq-11-008). The sample and the first-dwell check share the [width warning](#eq-11-013), dated at dispatch.

<a id="eq-11-020"></a>
**EQ-11-020 Pointing error** [D]

```math
\begin{aligned}
\epsilon_r&=\hat r-r,&\epsilon_b&=\mathrm{wrap}(\hat B-B),&
\epsilon_e&=\hat E-E,&\epsilon_x&=r\gamma,\\
\nu_b&=\epsilon_b/\theta^B,&\nu_e&=\epsilon_e/\theta^E,&
\nu&=\max(\lvert\nu_b\rvert,\lvert\nu_e\rvert).
\end{aligned}
```

The hats here denote the command. [EQ-04-011](04_coordinates_earth.md#eq-04-011) wraps the bearing difference. Use truth $`(r,B,E)`$ and the separation angle $`\gamma`$ of [EQ-11-009](#eq-11-009) with the command direction in place of the estimate. Evaluate the two-way beamwidths of [EQ-11-010](#eq-11-010) at commanded bearing and commanded elevation minus face tilt. The signed errors are command minus truth, while cross-range error $`\epsilon_x`$ is an arc length.

Calculate pointing loss $`L_p`$ from truth and command with the sensor's pattern and parameters ([EQ-06-023](06_radar_sensor_model.md#eq-06-023), [EQ-06-087](06_radar_sensor_model.md#eq-06-087)). Every sample contributes, even outside the range gate. Thus `n_pl` equals `n_pt` in `targets.csv`.

**Maneuver split.** The maneuver marker separates post-update position and velocity errors by true acceleration. Evaluate it at $`t_\ell`$ for each threshold $`a_{th}`$ in configuration order. A hold of $`h_M`$ µs can extend the marker after a grid sample above the threshold.

<a id="eq-11-022"></a>
**EQ-11-022 Maneuver flag** [A] to include filter transients after a maneuver when a hold is requested (ADR-1103)

```math
\begin{aligned}
\kappa_{a_{th}}(t)={}&[\lVert\mathbf a_i(t)\rVert>a_{th}]\\
&{}\lor [h_M>0\ \land\ \exists\,\tau\in\mathcal G\cap[\max(0,t-h_M),t]:
\lVert\mathbf a_i(\tau)\rVert>a_{th}].
\end{aligned}
```

Treat unavailable acceleration in the grid search as zero. For each target accumulate counts and squared errors for marked samples at up to four thresholds. Obtain unmarked sums and counts by subtracting the marked values from the totals **before** combining targets. Only the first two thresholds have split metrics. With one threshold, metrics 14, 15, 18 and 19 have zero numerator, denominator and count, and no value.

**Maneuver detection.** The grid samples also give the acceleration error and show how soon the estimated acceleration signals a maneuver. The delay uses only the first threshold $`a_{th,1}`$.

<a id="eq-11-053"></a>
**EQ-11-053 Grid acceleration error and maneuver-detection delay** [D] with a separate search per onset [A] so one crossing cannot answer two onsets

```math
\begin{aligned}
\mathrm{MSE}^G_{a,i}&=\frac{\sum_{t\in\mathcal G_i}
 \lVert\hat{\mathbf a}_c(t)-\mathbf a_i(t)\rVert^2}{\lvert\mathcal G_i\rvert},\\
\Lambda^{man}_{i,h}&=\min\{t\in\mathcal G_i:
t_{on,h}\le t\lt t_{on,h+1},\quad
\lVert\hat{\mathbf a}_c(t)\rVert>a_{th,1}\}-t_{on,h}.
\end{aligned}
```

An onset $`t_{on,h}`$ is a change from false to true between consecutive retained grid markers. The first sample cannot start an onset. The search includes the onset itself, so zero delay is possible. It stops before the next onset, using $`t_{evt,i}`$ for the last upper bound. An empty search result adds one to `N_MAN_UNDETECTED` for the selected targets and contributes no delay.

**Normalized errors.** Normalized estimation error squared (NEES) scales the posterior error by the uncertainty reported by the tracker. With unbiased errors and a correct covariance, the expected value per dimension is 1 [D]. A persistently larger mean suggests that the tracker understates its errors. For each updated look use the position block $`\mathbf P_{pp,\ell}`$ and the full position–velocity covariance $`\mathbf P_\ell`$ of the last posterior. Write $`\mathbf e_\ell`$ for the position error stacked above the velocity error.

Normalized innovation squared (NIS) measures the discrepancy between a measurement and the combined prediction. The logged `nis` is the [gate statistic](07_tracker_track_management.md#eq-07-032) over range, bearing and elevation. Its dimension `nis_dim` is 3 after every filter update.

For each update $`u`$, [CH07 7.2.2](07_tracker_track_management.md#722-measurements-per-look) identifies the detection and components used for the metric. Select the $`m_u`$ corresponding entries of the combined innovation $`\boldsymbol\nu_c`$ and the matching rows and columns of its covariance $`\mathbf S_c`$ at that update. This gives $`\boldsymbol\nu_u`$ and $`\mathbf S_u`$. Use $`m_u=1`$ for range alone, 2 for the angles alone and 3 for all components. In the last case $`d_u^2`$ equals the gate statistic $`d_c^2`$ for that detection.

<a id="eq-11-021"></a>
**EQ-11-021 NEES and NIS** [D]

```math
\begin{aligned}
\eta^{(3)}_\ell&=\mathbf e_{p,\ell}^{\mathsf T}\mathbf P_{pp,\ell}^{-1}\mathbf e_{p,\ell},&
\eta^{(6)}_\ell&=\mathbf e_\ell^{\mathsf T}\mathbf P_\ell^{-1}\mathbf e_\ell,\\
\overline{\mathrm{NEES}}_d&=\frac{\sum_{\ell\in\mathcal S_P}\eta^{(d)}_\ell/d}{\lvert\mathcal S_P\rvert},
\quad d\in\{3,6\},&
d_u^2&=\boldsymbol\nu_u^{\mathsf T}\mathbf S_u^{-1}\boldsymbol\nu_u,\\
\overline{\mathrm{NIS}}&=\frac{\sum_{u\in\mathcal U}d_u^2/m_u}{\lvert\mathcal U\rvert}.
\end{aligned}
```

$`\mathcal S_P`$ contains the groups in $`\mathcal S`$ for which both Cholesky factorizations succeed. $`\mathcal U`$ contains every update of every group in $`\mathcal S`$, including groups without NEES. Sum the normalized terms in update order. The individual `nees3` and `nees6` fields in `updates.csv` and `looks.csv` give the raw quadratic forms.

In v1.0.0 and v1.0.1, metric 26 (`NIS_MEAN`) divides the gate statistic for all three components by the number of components the update used. Do not compare those values with metric 26 from later releases.

**Errors in `tracks.csv`.** The position and velocity RMSEs of a track use the last own filter update or acquisition fix of each completed own look, `INIT` and `CONFIRM` looks included, if truth exists at its measurement time. Divide the corresponding sums of squared errors by `n_err` and take square roots, in m and m/s respectively. Both fields are empty for zero such looks.

**Accuracy metrics.** Metric 66 averages the target values of [EQ-11-053](#eq-11-053) as in [EQ-11-052](#eq-11-052).

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 10, 11, 82 · Position, velocity, acceleration RMSE | Updated looks $`\mathcal S`$ | [EQ-11-019](#eq-11-019) | m, m/s, m/s² |
| 12–15 · Position RMSE by maneuver | Marked, unmarked for threshold 1, then marked, unmarked for threshold 2 | [EQ-11-019](#eq-11-019) on each subset | m |
| 16–19 · Velocity RMSE by maneuver | Same four subsets | Same with velocity | m/s |
| 20, 21 · Range and cross-range pointing error | Pointing samples | RMS of $`\epsilon_r`$, RMS of $`\epsilon_x`$ | m |
| 22, 23 · Larger of the two normalized angular offsets, and pointing loss | Pointing samples | Mean of $`\nu`$, mean of $`L_p`$ | —, dB |
| 24, 25 · Position and full-state NEES per dimension | $`\mathcal S_P`$ | [EQ-11-021](#eq-11-021) with 3 and 6 | — |
| 26 · Normalized innovation | $`\mathcal U`$ | Mean of $`d_u^2/m_u`$ | — |
| 64–66 · Grid position, velocity and acceleration RMSE | Targets with grid samples | Square root of the average of the target MSEs | m, m/s, m/s² |
| 67 · Maneuver detection delay | Onsets minus undetected onsets | Mean of $`\Lambda^{man}_{i,h}`$ | µs |

<a id="time-series"></a>
**Time series.** `batch_timeseries.csv` shows how a cell's accuracy changes with time since coverage entry. A cell qualifies if it has at least one `OK` run and every `OK` run has exactly one evaluated target. For each `OK` run with `grid_err.csv` (`logging.level` of `L2` or `L3`), apply the cell's accuracy selection to that target and use only its rows. Group by `t_rel_us`, time since coverage entry. For each represented time, report the count and the square roots of the mean squared errors across contributing runs for position, velocity and acceleration, in m, m/s and m/s² respectively. Omit times with no samples.

**Paired accuracy.** In a policy comparison each policy is one *arm*. For metrics 10–26, 64–67 and 82, match targets by ID within each run of [stage one](#11106-two-stage-sampling) that finished successfully in both arms ([11.10.7](#11107-paired-comparisons)). Drop pairs with an excluded target and test the others separately in arms $`A`$ and $`B`$. For arm $`X`$, $`b^X_{\varrho,i,e}`$ is the target's denominator for metric $`e`$, zero if it has no term.

<a id="eq-11-023"></a>
**EQ-11-023 Common survivors** [D]

```math
\begin{aligned}
K_X(\varrho,i,e)&=
\begin{cases}
[\delta^X_{\varrho,i}=0] & \mathrm{MAINTAINED},\\
[b^X_{\varrho,i,e}>0] & \mathrm{PRE\text{-}FAILURE},
\end{cases}\\
\mathcal K^{all}_{A,B,e}
&=\{(\varrho,i)\text{ matched and evaluated in both arms}:
K_A(\varrho,i,e)\land K_B(\varrho,i,e)\}.
\end{aligned}
```

Recompute each arm's run terms on the retained pairs in target ID order. `n_surv` counts these pairs across the common runs, even when a stopped run leaves the accuracy difference blank. With two `MAINTAINED` arms the set is the common survivors $`\mathcal K_{A,B}`$, independent of $`e`$.

For example, if evaluated target 7 fails under A and is censored under B, using `MAINTAINED` in both arms excludes it from both accuracy estimates and from `n_surv`. If the arms use different sample sets, each applies its own test, and a target counts only if it passes both.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.acc.sample_set` | — | Accuracy selection | — | `enum{MAINTAINED, PRE-FAILURE}` | MAINTAINED | — | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 1-2 and B-7 | [P] | `REFERENCE` |
| `evaluation.acc.maneuver_thr_mps2` | $`a_{th}`$ | Maneuver thresholds | m/s² | `array<float64>` | [5.0, 1.0] | (0, 100]; Length 1 to 4 | 5 from [Blair and Watson (1996)](C_references.md#blair1996tr), p. 6-2. For 1, [CH05 5.3.8](05_target_models.md#538-differences-from-the-source) | [P] + [D] | `REFERENCE` |
| `evaluation.acc.maneuver_hold_us` | $`h_M`$ | Marker hold time | µs | `int64` | 0 | [0, 60000000] | Use instantaneous acceleration by default (ADR-1103) | [A] | `REFERENCE · experimental` |

**Record of MDL-EVL-ACC-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) [A] to compare errors at both observation times and common times. |
| Domain and errors | If either NEES factorization fails, omit both NEES values and issue `W-NEESPD` once per track and posterior time across the metric and look calculations. For NIS the tracker factors $`\mathbf S_u`$ before reporting the update. A failed pivot stops the run with `E-NUM NUM_CHOL_PIVOT` and a nonfinite statistic with `E-NUM NONFINITE`. |
| Numerical method | Apply [Cholesky](03_execution_semantics.md#eq-03-027) to the position block first, then the full covariance. For each, [solve](03_execution_semantics.md#eq-03-028) with the lower factor and sum the squares of the solution. Sum the squares of a three-component error as $`(e_0^2+e_1^2)+e_2^2`$ in east, north, up order. Add samples in collection order within a target, then targets by ID and runs by index. |
| Deviations | PRM-503 compares maneuver thresholds. PRM-115 groups updates by look. |
| Code | [gate.cpp](../../src/control/tracker/gate.cpp), [accuracy.cpp](../../src/eval/accuracy.cpp), [evaluator.cpp](../../src/eval/evaluator.cpp), [summary.cpp](../../src/eval/summary.cpp) |
| Tests | [TV-EVL-005](#tv-evl-005), [TV-EVL-006](#tv-evl-006), [TV-EVL-020](#tv-evl-020), [TV-EVL-028](#tv-evl-028), [TST-EVL-013](#tst-evl-013) |
| Sources | Position, velocity and acceleration RMSE plots [P], [Blair and Watson (1996)](C_references.md#blair1996tr), p. 6-2. NEES and NIS [B], [Bar-Shalom et al. (2001)](C_references.md#barshalom2001estimation). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-013"></a>REQ-EVL-013 | PHAROS shall use the selected targets and the updated-look, grid and pointing samples defined above. | Update counts 6 and 7 for `MAINTAINED` and `PRE-FAILURE` respectively. Update and grid RMSEs checked to relative $`10^{-10}`$, detected delay 100,000 µs. Pointing range within $`10^{-8}`$ m, cross-range within relative $`10^{-10}`$, beamwidths within $`5\times10^{-11}`$ rad and normalized angles within $`5\times10^{-11}`$. The sums for 20, 21 and 22 have absolute tolerances $`10^{-6}`$ m², $`5\times10^{-7}`$ m² and $`5\times10^{-11}`$ respectively. Pointing-loss totals agree bit for bit with first-dwell sums. | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][acc][TST-EVL-013]`, [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-013]`, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app][TST-EVL-013]` |
| <a id="req-evl-014"></a>REQ-EVL-014 | Campaign results shall include the cell's failure fraction alongside accuracy, cost and GOSPA results, with a decision row for a decision cell and `n_surv` for paired accuracy. | The synthetic campaign has descriptive and decision rows for metric 1 and 25 retained pairs for metric 10. The mixed-selection case retains one pair. | [test_aggregate_tv.cpp](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]` checks these cases. [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[TST-EVL-014]` checks the accompanying failure rows by cell and group and the survivor counts in `batch_pairs.csv`. |

## 11.7 Capacity and mission metrics (MDL-EVL-CAP-v1)

<a id="mdl-evl-cap-v1"></a>
### MDL-EVL-CAP-v1 TSR, weighted success, completeness, and capacity

A run can succeed on a target even if some jobs miss deadlines. PHAROS reports tracking success both with and without a deadline condition, measures the fraction of time tracked and uses failures to estimate capacity.

**Failure and success.** For a cell, use the set $`\mathcal R`$ of `OK` runs. In run $`\varrho`$, let $`\mathcal N_\varrho`$ be the evaluated targets ([EQ-11-002](#eq-11-002)) and $`N_\varrho`$ their number. Each `FAILED` target has $`\delta_{\varrho,i}=1`$ and one first cause $`J_i`$ from [11.5](#eq-11-015). Each `CENSORED` target has $`\delta_{\varrho,i}=0`$ and counts as a success. For a class result restrict the target set to that class.

The tracking success ratio (TSR) is the complement of the failure fraction. Both give each target the same weight. Weighted success credits each success with its declared class weight $`\omega_i`$ (`track_class.<class>.weight`, default 1.0). Let $`\mathcal R_\omega`$ contain runs with a defined success sum.

<a id="eq-11-024"></a>
**EQ-11-024 Failure proportion, TSR and weighted success** [D]

```math
\begin{aligned}
N&=\sum_{\varrho\in\mathcal R}N_\varrho,&
F&=\frac{\sum_\varrho\sum_{i\in\mathcal N_\varrho}\delta_{\varrho,i}}{N},\\
F_q&=\frac{\sum_\varrho\sum_{i\in\mathcal N_\varrho}[J_i=q]}{N},&
\mathrm{TSR}&=1-F=1-\sum_q F_q,\\
S_{\omega,\varrho}&=\sum_{i\in\mathcal N_\varrho}\omega_i(1-\delta_{\varrho,i}),&
S_\omega&=\frac{\sum_{\varrho\in\mathcal R_\omega}S_{\omega,\varrho}}{\lvert\mathcal R_\omega\rvert}.
\end{aligned}
```

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 1 · Any failure (`FAIL_FRAC`) | All evaluated targets | $`F`$ | — |
| 2–6 · First failure by cause | Same denominator, causes F0, F1, F2A, F2B, F3 respectively | $`F_q`$ | — |
| TSR · Tracking success | Same targets | $`1-F`$, derived from metric 1 | — |
| 8 · Weighted successes per run | Runs with a defined sum in $`\mathcal R_\omega`$ | $`S_\omega`$ | — |

A run with no evaluated targets adds zero to both counts of each fraction. Its `ALL` success sum is zero. In a class with no evaluated target in that run the sum is undefined, so omit that run from the class mean. If $`N=0`$ for the cell, leave the failure estimates blank.

**Success with deadline compliance.** Metric 7 (`TSR_DL_FRAC`) adds a timing condition. For the primary track, count `TRACK` jobs whose **effective release** $`r_J`$ is in $`[t_{a,i},t_{evt,i})`$ and that miss the effective deadline by [EQ-11-029](#eq-11-029). Use the full run to judge these jobs, even if they finish after scoring ends. Store the count $`n^{DL}_{\varrho,i}`$ in `targets.csv` as `n_dl_miss`. It is zero when there is no such job.

<a id="eq-11-025"></a>
**EQ-11-025 Experimental deadline-conditioned success ratio TSR-DL** [A] to measure tracking success subject to the policy's deadlines

```math
\mathrm{TSR}_{DL}=
\frac{\sum_\varrho\sum_{i\in\mathcal N_\varrho}
[\delta_{\varrho,i}=0\ \land\ n^{DL}_{\varrho,i}=0]}{N}.
```

Two policies can be compared in this ratio only under the conditions of [11.10.12](#evl-comparable).

**Completeness.** Track completeness measures the fraction of a trajectory tracked [P], [Labreuche et al. (2020)](C_references.md#labreuche2020multicriteria), sec. 2, p. 7. PHAROS uses the coverage interval $`I_i=[t_{in,i},t^G_{out,i})`$ from [EQ-11-001](#eq-11-001). For time intervals, $`\lvert\cdot\rvert`$ denotes duration in µs.

<a id="eq-11-026"></a>
**EQ-11-026 Track completeness** [A] to credit the primary track only while its target is being scored (PRM-117)

```math
\mathrm{TC}_i=
\frac{\lvert I_i\cap[t_{conf,c},t_{evt,i})\rvert}{\lvert I_i\rvert},
\qquad
\mathrm{TC}=\frac{\sum_\varrho\sum_{i\in\mathcal N_\varrho}\mathrm{TC}_i}{N}.
```

The supplementary measure uses the actual lifetimes of all confirmed tracks bound to the target by [EQ-11-003](#eq-11-003). For each track $`c`$, take $`t_{end,c}`$ as its termination time, or $`t_{end,i}`$ if no termination was recorded. A track that survives a scored loss can still contribute.

<a id="eq-11-054"></a>
**EQ-11-054 Experimental supplementary completeness over all confirmed tracks** [A] to count confirmed service beyond the primary scoring interval without counting overlap twice

```math
\mathrm{TC}^{any}_i =
\frac{\left\lvert I_i\cap
\bigcup_{c:\,\pi(c)=i,\ c\ \mathrm{confirmed}}[t_{conf,c},t_{end,c})\right\rvert}{\lvert I_i\rvert}.
```

A target without a confirmed track, or without coverage time, gets zero in both measures.

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 9 · Primary completeness | Evaluated targets | Mean $`\mathrm{TC}_i`$ | — |
| 80 · Any confirmed track | Evaluated targets | Mean $`\mathrm{TC}^{any}_i`$ | — |

**Capacity.** Capacity is the highest tested load for which the policy meets the failure limit $`F_{max}`$ at that load and every lower tested load. The *point* capacity (`n_star_pt`) asks only that the estimated failure fraction stay within the limit. The *conservative* capacity (`n_star_cons`) asks for a `PASS` under [11.10.6](#11106-two-stage-sampling), which also covers the uncertainty of a finite number of runs.

PHAROS computes capacity only for a campaign of [decision cells](#11101-principles) whose `evaluation.cap.axis` names the load axis. The key picks one integer load $`n`$ from each row of that axis. For a target-count axis, capacity is in targets.

Hold the arm and the other axes fixed. For each combination, calculate capacity separately for metrics 1 and 3, each under **both** criteria below. The setting `evaluation.cap.criterion` selects which decision for metric 1 controls extension to stage two ([EQ-11-045](#eq-11-045)).

The [cell decision rule](#11106-two-stage-sampling) defines the class list and decisions used below.

| Criterion | Estimate $`\hat F(n)`$ for the chosen metric | Decision | Rows required for a point to be present |
|---|---|---|---|
| `POOLED` | Fraction across classes | Pooled decision | `ALL` rows of both kinds, `DESC` and `DECISION` |
| `PER-CLASS-MAX` (experimental) | Largest class estimate | Combined class decision | `PER_CLASS_MAX` row of kind `DECISION` |

**Scanning the loads.** Sort the configured points by increasing $`n`$, preserving axis order for ties. A gap is an excluded cell or a point missing a required row. Loads between the configured values are not tested. Use two independent scans starting at the first point. A gap stops both. At a present point the first scan tests the estimate alone and the second tests the decision alone. An absent decision value acts as `UNDECIDED`.

<a id="eq-11-027"></a>
**EQ-11-027 Tracking capacity** [A] to require evidence at every lower configured load (ADR-0026)

```math
\begin{aligned}
n^*_{pt}&=\max\{n_j:\ \forall l\le j,\quad
\text{point }l\text{ present with defined }\hat F(n_l)\le F_{max}\},\\
n^*_{cons}&=\max\{n_j:\ \forall l\le j,\quad
\text{point }l\text{ present with decision PASS}\}.
\end{aligned}
```

Each scan returns its last accepted load, or zero if no load qualified. For each result (`n_star_pt` or `n_star_cons`), the corresponding `below_grid_pt` or `below_grid_cons` flag is true when no load qualified, which distinguishes this zero from an accepted load of zero. The corresponding `above_grid_pt` or `above_grid_cons` flag is true when every point of a nonempty grid qualifies. A later pass cannot restart a stopped scan. An `INVALID` decision stops the conservative scan but leaves a defined point estimate usable.

For example, a gap limits capacity even when the highest load passes. Take loads of 25, 50, 75 and 100 targets in order, with $`F_{max}=0.04`$. The pooled estimates are 0.01, 0.03, absent and 0.02, with decisions `PASS`, `UNDECIDED`, absent and `PASS`. The point scan stops at the gap and returns 50 targets. The conservative scan stops at the undecided load of 50 and returns 25 targets [D].

**What a conservative capacity guarantees.** With probability at least $`1-\alpha`$ (0.95 by default), the true failure fraction meets the limit at every tested load up to the conservative capacity. This holds on an increasing grid of positive loads if the [limits of every cell](#eq-11-046) are valid at their stated level. For a fixed criterion let $`n_F`$ be the first load whose true failure fraction exceeds the limit, if any. Reaching it requires a false `PASS` there. This is an intersection–union argument [B], [Berger (1982)](C_references.md#berger1982multiparameter).

<a id="eq-11-028"></a>
**EQ-11-028 Error probability for conservative capacity** [D] conditional on the cell error bound in [EQ-11-046](#eq-11-046)

```math
\Pr(n^*_{cons}\ge n_F)
\le \Pr(\mathrm{decision}(n_F)=\mathrm{PASS})\le\alpha.
```

The last inequality requires valid upper bounds at each stage. With several targets per run the [bounds](#11105-decision-bounds-for-failure-proportion) are approximate.

If `above_grid_cons` is set, all tested loads passed and capacity may exceed the largest load tested. The `search_share_low` flag in `batch_capacity.csv` identifies a load where search received less than 99% of its declared share. It leaves both capacities unchanged. Compare capacities only when neither arm has a flag at any load used to establish them. Use `RESERVED` search to protect the share under overload.

The campaign does not test a difference between capacities. To compare policies at a load, use the [paired failure fraction](#11107-paired-comparisons) there.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.cap.f_max` | $`F_{max}`$ | Allowed failure fraction | — | `float64` | 0.04 | (0, 1) | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 1-2 and 6-1 for 4%. Apply it also to all causes to include earlier failures (PRM-111) | [P] + [A] | `REFERENCE` |
| `evaluation.cap.axis` | $`n`$ | Key of the load axis | — | `string` | None | — | Select the load independently of the other axes (ADR-1005) | [A] | `EXPERIMENT` |
| `evaluation.cap.criterion` | — | Class criterion for extension | — | `enum{POOLED, PER-CLASS-MAX}` | POOLED | — | Use all evaluated targets together by default (ADR-0026) | [A] | `REFERENCE` |

**Record of MDL-EVL-CAP-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) [A] to compare point and decision results on the same grid. |
| Domain and errors | A supplied axis key must name a campaign axis key. Accept integer values. A floating-point value must be integral with magnitude below $`9\times10^{15}`$. Otherwise `E-CFG` (`CFG_CAMPAIGN`). |
| Deviations | PRM-111 extends the loss limit to all causes. PRM-117 defines tracked time relative to coverage. |
| Code | [summary.cpp](../../src/eval/summary.cpp), [accuracy.cpp](../../src/eval/accuracy.cpp), [capacity.cpp](../../src/eval/stats/capacity.cpp), [aggregate.cpp](../../src/app/aggregate.cpp) |
| Tests | [TV-EVL-009](#tv-evl-009), [TV-EVL-016](#tv-evl-016), [TV-EVL-019](#tv-evl-019), [TST-EVL-015](#tst-evl-015), [TST-EVL-016](#tst-evl-016) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-015"></a>REQ-EVL-015 | PHAROS shall compute both capacities by [EQ-11-027](#eq-11-027) when the campaign supplies a capacity grid for decisions. | Point 125 targets, conservative 50, neither above nor below grid. Reordering preserves both values. Excluding 75 in the four-point gap case gives 50 for both. | [test_capacity.cpp](../../tests/unit/eval_stats/test_capacity.cpp) `[eval_stats][TV-EVL-009][TST-EVL-015]` |
| <a id="req-evl-016"></a>REQ-EVL-016 | PHAROS shall calculate failure and success by [EQ-11-024](#eq-11-024) and [EQ-11-025](#eq-11-025) and both completeness measures by [EQ-11-026](#eq-11-026) and [EQ-11-054](#eq-11-054). | In three runs, 5 failures among 8 targets, one per cause, and 2 successes with no deadline miss. Weighted mean $`4/3`$ and primary completeness $`6{,}547{,}483/9{,}600{,}000`$ within relative $`10^{-12}`$. The separate union case gives $`97{,}699/100{,}000`$ at the same tolerance. | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][cap][TST-EVL-016]` |

## 11.8 Real-time and resource metrics (MDL-EVL-RT-v1, MDL-EVL-COST-v1)

<a id="mdl-evl-rt-v1"></a>
### MDL-EVL-RT-v1 Real-time and resource metrics

These metrics show whether jobs met their deadlines, how regularly tracks were served, how long confirmation and deletion took, and where the antenna time went.

**Deadline misses.** The deadline-miss ratio counts late completions and jobs that went unserved past their deadlines. Counting `DEADLINE_MISS` events alone would omit jobs that never started. PHAROS judges every `TRACK` and `SEARCH` job once, including jobs on false tracks and jobs after a target's failure.

For job $`J`$, let $`f_J`$ be its finish if completed and $`\varsigma_J`$ its reporting time at completion, discard or cancellation, or $`T_{end}`$ if unserved. The statistics of a run extend to the cutoff $`t_{cut}`$, which is $`T_{end}`$, or the current time in a live display. The table tests a deadline $`d`$, for metrics 27 and 87 the effective deadline $`d_J`$ in force at the end of the job.

| [Job state](08_resource_management.md#824-state-machine) | Enters the denominator | Counts as a deadline miss | Lateness sample |
|---|---|---|---|
| `DONE` | Always | $`f_J>d`$ | Only for `TRACK`, against $`d_J`$ |
| `DISCARDED` (expiry) | $`\min(\varsigma_J,t_{cut})>d`$ | Whenever included | None |
| `CANCELLED` (`PLUGIN` or `TRACK_END`) | $`\min(\varsigma_J,t_{cut})>d`$ | Whenever included | None |
| `PENDING` or `RELEASED` at cutoff | $`t_{cut}>d`$ | Whenever included | None |

A job that finishes exactly at its deadline is on time. L1 can set [`latest_start_us`](08_resource_management.md#j7) to one microsecond before the deadline to discard a job still waiting at the deadline. Such a job does not enter metric 27, so read [`N_JOBS_DISCARDED`](#count-rows) for `KIND_TRACK` alongside it. `INIT` and `CONFIRM` have no deadline ratio.

<a id="eq-11-029"></a>
**EQ-11-029 Deadline misses and lateness** [D]

```math
L_J=f_J-d_J,\qquad
\rho_{dm}=\frac{\sum_{J\in\mathcal J^{DL}}\mu_J}{\lvert\mathcal J^{DL}\rvert}.
```

For each kind, $`\mathcal J^{DL}`$ contains the jobs included by the table with $`d=d_J`$. The indicator $`\mu_J`$ is 1 for a deadline miss and 0 otherwise. A completed job can have negative lateness. Only positive lateness generates a [`DEADLINE_MISS` event](08_resource_management.md#852-late-jobs-and-records).

Use the nearest rank [EQ-11-041](#eq-11-041) for quantiles.

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 27 · Tracking deadline-miss ratio | Included `TRACK` jobs | $`\rho_{dm}`$ | — |
| 87 · Search deadline-miss ratio | Included `SEARCH` jobs | $`\rho_{dm}`$ | — |
| 28–30 · Tracking lateness quantiles | Completed `TRACK` jobs | Quantiles of $`L_J`$ at the first three configured probabilities, in order. A missing probability leaves that quantile blank and its sample pool empty. | µs |
| 31 · Worst tracking lateness | Same completions | $`\max_J L_J`$ | µs |
| 69, 70 · Typical and upper-tail worst lateness | One maximum per run with such a completion | 0.5 and 0.95 quantiles of the maxima | µs |

**What changed after the request.** A policy can revise a waiting job. Metric 83 repeats the test against the requested deadline $`d^{req}_J`$ set when the job was created.

Use $`\mathcal J^{DL,req}`$ and $`\mu^{req}_J`$ for the population and indicator obtained by applying the job state table again with $`d=d^{req}_J`$. The three fractions that describe changes and deadline choices use **all** reported `TRACK` jobs $`\mathcal J^{trk}`$, including those that enter neither deadline ratio.

<a id="eq-11-057"></a>
**EQ-11-057 Requested-deadline misses, deadline changes and departures from implicit deadlines** [D]

```math
\rho^{req}_{dm}=
\frac{\sum_{J\in\mathcal J^{DL,req}}\mu^{req}_J}
     {\lvert\mathcal J^{DL,req}\rvert},
\qquad
q_x=\frac{\sum_{J\in\mathcal J^{trk}}[J\text{ meets condition }x]}
           {\lvert\mathcal J^{trk}\rvert},
\qquad x\in\{post,cxl,imp\}.
```

For the implicit-deadline test, find the latest start $`s^{prev}_J`$ of any completed look on the same track **strictly before** the request time, including `INIT` and `CONFIRM`. Here $`r^{req}_J`$ is the last requested release before [clamping](08_resource_management.md#eq-08-002). A request follows the implicit rule when the deadline window equals the interval that ends at the requested release and begins either at that start or at the look's first dwell, one [beam switch](08_resource_management.md#837-parameters) $`t_{sw}`$ later. The first dwell counts only if the release lies after it. A policy knows both times and may measure its periods from either. They coincide with the default $`t_{sw}=0`$.

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 83 · Requested-deadline miss ratio | `TRACK` jobs in $`\mathcal J^{DL,req}`$ | $`\rho^{req}_{dm}`$ | — |
| 84 · Net postponement | All `TRACK` jobs | $`q_{post}`$, count $`d_J>d^{req}_J`$ once regardless of the number of edits | — |
| 85 · Policy cancellation by deadline | All `TRACK` jobs | $`q_{cxl}`$, count `CANCELLED` with cause `PLUGIN` and $`\varsigma_J\le d_J`$ | — |
| 86 · Departure from implicit deadlines | All `TRACK` jobs | $`q_{imp}`$, count `EXPLICIT` jobs with a previous start whose window $`d^{req}_J-r^{req}_J`$ equals neither $`r^{req}_J-s^{prev}_J`$ nor a positive $`r^{req}_J-s^{prev}_J-t_{sw}`$ | — |
| 44 · Release clamps per tracking job | All `TRACK` jobs | Number of `CLAMP_MIN_REVISIT` records matched by ID to those jobs, divided by the number of jobs | — |

A `PERIODIC` job or a job without a previous start contributes only to the denominator of 86. A single job can generate repeated clamps on revision, so 44 can exceed 1.

**Example.** A deadline extension can change both the numerator and the denominator. Consider these six `TRACK` records at a cutoff of 10,000 µs. All times are in µs. For an unfinished job the time column gives the report time.

| Job | State and cause | Finish or report | Requested deadline | Effective deadline | 27 | 83 |
|---|---|---|---|---|---|---|
| A | `DONE` | 2,000 | 2,000 | 2,000 | On time | On time |
| B | `DONE` | 4,000 | 3,000 | 5,000 | On time | Deadline miss |
| C | `CANCELLED`, `PLUGIN` | 6,500 | 6,000 | 6,500 | Omitted | Deadline miss |
| D | `DISCARDED`, `EXPIRY` | 7,000 | 7,000 | 7,000 | Omitted | Omitted |
| E | `RELEASED` | 10,000 | 9,000 | 9,000 | Deadline miss | Deadline miss |
| F | `PENDING` | 10,000 | 11,000 | 11,000 | Omitted | Omitted |

Of A, B and E in metric 27, only E counts as a deadline miss, so the ratio is $`1/3`$. B finished after its requested deadline and C was canceled after its requested deadline, so 83 is $`3/4`$. Canceling C at 6,000 µs instead would remove it from 83 as well. B and C give $`2/6`$ for 84 and C gives $`1/6`$ for 85. Only A and B supply lateness samples, 0 and −1,000 µs.

**Which tracks count.** The primary-track metrics 32–35 follow the primary track of an evaluated target while the target is scored. The all-track metrics 76–79 follow every confirmed track that entered service by the cutoff, including false and redundant tracks, from confirmation until the track ended or the cutoff came. A track that waited for admission keeps its confirmation time as its start. A track that was refused, or was still waiting when it ended or at the cutoff, is left out. A track shed after admission counts until it ended. For the events that set these limits, see the [admission and track events](08_resource_management.md#admission-transitions).

**Revisits and update gaps.** A revisit interval measures the spacing of actual looks. An update gap measures how long a track went without a new posterior. For track $`c`$, order its completed `TRACK` looks by start time and pair neighbors. Let $`m`$ index these looks and use their effective releases $`r_{c,m}`$.

<a id="eq-11-030"></a>
**EQ-11-030 Revisit intervals, jitter and update gaps** [D]

```math
\begin{aligned}
\Delta^s_{c,m}&=s_{c,m+1}-s_{c,m}, &
\Delta^r_{c,m}&=r_{c,m+1}-r_{c,m},\\
\xi_{c,m}&=\Delta^s_{c,m}-\Delta^r_{c,m}, &
g_c&=\max_h(t^{post}_{c,h+1}-t^{post}_{c,h}).
\end{aligned}
```

Here $`\xi`$ is the change in [start delay](08_resource_management.md#852-late-jobs-and-records) $`s-r`$ between looks. After confirmation, retain the posterior times of all updates, including those from other tracks' looks, in record order until termination. A time counts only if it exceeds the last one retained. For $`g_c`$, form the ordered sequence $`t^{post}_{c,h}`$ from the window endpoints and all retained posterior times strictly inside. Without an interior update the gap spans the whole window. A missing track end defaults to the cutoff, and a window ending at or before its start contributes zero.

| Population | Include a pair when | Gap window |
|---|---|---|
| Primary, metrics 32–35 | The track is primary for evaluated target $`i`$ and the **first** start is in $`[t_{a,i},t_{evt,i})`$. The second can lie beyond the window. | $`t_{a,i}`$ to the earlier of track end and $`t_{evt,i}`$, even if the track never gained admission. A primary rejected at confirmation adds a gap of 0 to metric 35. |
| All tracks, metrics 76–79 | The track passed the admission test above. Keep every pair. | Confirmation to the earlier of track end and cutoff, even after a target failure |

Pool pairs by increasing track ID, then by start time. Compute both intervals and their difference in integer µs, keeping the sums of intervals and gaps as integers. For jitter, convert each $`\xi`$ to binary64 before squaring and accumulating. Each selected track contributes one gap maximum even if it has no pair.

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 32, 76 · Mean revisit interval | Primary pairs, all-track pairs respectively | Mean $`\Delta^s`$ | µs |
| 33, 77 · Longest revisit interval | Same pairs | Maximum $`\Delta^s`$ | µs |
| 34, 78 · Revisit jitter | Same pairs | Square root of mean $`\xi^2`$ | µs |
| 35, 79 · Mean worst update gap | Primary tracks, all admitted tracks respectively | Mean $`g_c`$ | µs |
| 71, 72 · Typical and upper-tail longest primary interval | One maximum per run with primary pairs | 0.5 and 0.95 quantiles of the maxima | µs |

**Time to confirmation and deletion.** The acquisition clock starts at the target's cue, $`t_{ref,i}`$ in [EQ-11-002](#eq-11-002). A mean over confirmations omits targets never confirmed. Two experimental Kaplan–Meier medians retain censored observations so that an unobserved confirmation or deletion still contributes time at risk [A] (ADR-1107).

<a id="eq-11-033"></a>
**EQ-11-033 Acquisition delay** [D]

```math
\Lambda^{acq}_i=t_{conf,i}-t_{ref,i}.
```

Here $`t_{conf,i}`$ is the confirmation time of the primary track. For each median, pool the observations of the selected group from `OK` runs in the cell. Apply [EQ-11-017](#eq-11-017) to delays. At each distinct event delay $`u_m`$ in increasing order, $`d_m`$ counts events there and $`n_m`$ counts all delays at least that large, including censoring ties.

<a id="eq-11-055"></a>
**EQ-11-055 Experimental Kaplan–Meier delay median** [D]

```math
\hat S_\Lambda(u)=\prod_{u_m\le u}\left(1-\frac{d_m}{n_m}\right),\qquad
\mathrm{med}_\Lambda=\min\{u_m:\hat S_\Lambda(u_m)\le 0.5\}.
```

Decide each crossing in exact integer arithmetic, $`2\prod_{j\le m}(n_j-d_j)\le\prod_{j\le m}n_j`$, so that rounding cannot move the median when the estimate is exactly one half.

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 45 · Mean acquisition delay | Evaluated targets with confirmation | Mean $`\Lambda^{acq}_i`$ | µs |
| 74 · Median acquisition delay | All evaluated targets | Event at $`\Lambda^{acq}_i`$, otherwise censor at $`t^G_{out,i}-t_{ref,i}`$. Blank also if the curve never reaches one half. | µs |
| 75 · Median deletion delay | Evaluated targets with F1 | Event at [deletion delay](#eq-11-016) $`\Lambda_i`$ if recorded, otherwise censor at $`t_{end,i}-t_{F1,i}`$. Blank also if the curve never reaches one half. | µs |

For a defined run value of 45, `n` counts evaluated targets and `b` counts confirmations. Their difference gives the number omitted. If none were confirmed, `n` is zero and `N_EVALUATED` gives the omitted count.

**Antenna time.** Occupancy measures elapsed beam time over $`[0,t_{cut})`$. Charge the full interval $`[s_J,s_J+C_J)`$ of a completed look to its kind, using [EQ-08-001](08_resource_management.md#eq-08-001) with that job's duration per dwell (the shortest for scheduled search). A beam switch counts with its look here, while the [antenna ledger](08_resource_management.md#eq-08-038) lists it separately. Add reserved blocks and decision holds as separate kinds.

<a id="eq-11-031"></a>
**EQ-11-031 Beam occupancy** [D]

```math
B_o=\sum_{[a,b)\,\in\,o}\lvert[a,b)\cap[0,t_{cut})\rvert,\qquad
\rho_o=\frac{B_o}{t_{cut}},\qquad
\rho_{idle}=\frac{t_{cut}-\sum_o B_o}{t_{cut}}.
```

For each kind $`o`$, the bars measure duration in µs. Sum the clipped lengths $`B_o`$ and subtract busy time from the cutoff in integer µs before any division.

| Metric and meaning | Population | Calculation | Unit | No such intervals |
|---|---|---|---|---|
| 36 · Tracking | `TRACK` looks | $`B_{TRACK}/t_{cut}`$ | — | 0 |
| 37 · Initiation and confirmation | `INIT` and `CONFIRM` looks | $`(B_{INIT}+B_{CONFIRM})/t_{cut}`$ | — | 0 |
| 38 · Search | `SEARCH` looks | $`B_{SEARCH}/t_{cut}`$ | — | 0 |
| 39 · Reserved search | Reserved blocks | $`B_{RESERVED}/t_{cut}`$ | — | 0 |
| 40 · Overhead | All hold segments | $`B_{OVERHEAD}/t_{cut}`$ | — | 0 |
| 41 · Idle | All busy intervals | $`\rho_{idle}`$ | — | 1 |

**Nominal utilization.** This estimates demand even when the antenna cannot serve every request. Each track contributes the look cost divided by the larger of that cost and the time from requested release to effective deadline. This represents requested beam time only when each deadline falls one revisit interval after release. Otherwise use `OCC_TRACK_FRAC` (36) to compare tracking time used. Reconstruct $`U_{nom}`$ by the [step procedure in 8.15.2](08_resource_management.md#8152-nominal-utilization) with the same admission filter as 76–79.
Use the final count and duration per dwell for each selected job, even if it never started. Apply these values from the original request time. A revision contributes no step of its own. The live query uses current values instead.

<a id="eq-11-032"></a>
**EQ-11-032 Nominal utilization** [D]

```math
\overline U_{nom}=\frac{\sum_h U_{nom}(t_h)(t_{h+1}-t_h)}{t_{cut}},
\qquad U^{end}_{nom}=U_{nom}(t_{cut}^-).
```

Use the retained change times $`t_h`$ starting at zero and append the cutoff as the last right endpoint. The baseline $`\rho_s`$ is the [nominal search share](08_resource_management.md#eq-08-025).

| Metric and meaning | Population | Calculation | Unit | No tracking demand |
|---|---|---|---|---|
| 42 · Mean nominal utilization | All steps in the window | $`\overline U_{nom}`$ | — | $`\rho_s`$ |
| 43 · Final nominal utilization | Last step before cutoff | $`U^{end}_{nom}`$ | — | $`\rho_s`$ |

<a id="deadline-comparisons"></a>
**Comparing two policies.** A difference in a deadline metric is meaningful only if both policies were judged under the same deadline rule. [11.10.12](#evl-comparable) gives the conditions and the flag that reports them.

**Recomputing from files.** Given the run settings, [`rt_metrics`](../../src/eval/rt_metrics.hpp) computes 27–31, 36–44, 69, 70, 76–79 and 83–87 from job and event records. To recompute them, join `looks.csv` and `events.csv` by job ID at `logging.level` = `L3`. At `logging.level` = `L2`, `JOB_REQUEST` and `TRACK_UPDATE` are absent, and these files suffice for the listed metrics except 79, 83, 84 and 86.
For [v1.0.1 logs](12_logs_manifest.md#1225-schema-files-and-versions), use `radar.dwell_time_us` from that run in place of `dwell_us`.

| Input | Fields and order |
|---|---|
| Jobs, ascending `job_id` | From `looks.csv` take `task_kind`, `track_id` (blank means 0), `t_req_us`, `release_req_us`, `release_us`, `deadline_us`, `start_us`, `end_us` (blank times mean −1), `k`, `dwell_us`, `job_state`, `end_cause` and, as reporting time, `t_term_us`. |
| Request | Join the job's `JOB_REQUEST` in `events.csv`. Use `i2` for $`d^{req}_J`$ and `reason` for release mode. |
| Holds and blocks | Use `STOP_START` (`reason`, `t_us`, `i1` for kind, start, end) and `BLOCK_START` (`i1`, `t_us`, `i2` for number, start, end). Order each sequence by increasing start time, retaining record order on ties. |
| Clamps | The `job_id` of each `CLAMP_MIN_REVISIT`. |
| Confirmed tracks | In increasing track ID order, confirmation (`TRACK_CONFIRM`) and end (`COVERAGE_EXIT` or `TRACK_DELETE`), both by `t_us`, admission status from the [admission records](08_resource_management.md#admission-transitions) and the increasing posterior times of `TRACK_UPDATE` (`i2`). |

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.rt.quantiles` | — | Lateness quantiles for 28–30 | — | `array<float64>` | [0.5, 0.95, 0.99] | (0, 1] | Show the center and upper tail (ADR-1107) | [A] | `REFERENCE` |

**Record of MDL-EVL-RT-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) [A] uses the same real-time calculations for final and live values so the two can be compared (ADR-1107). |
| Domain and errors | Probabilities must be nondecreasing, including entries beyond the first three. A decrease gives `E-CFG` (`CFG_CROSS_KEY`). |
| Code | [realtime.cpp](../../src/eval/realtime.cpp), [evaluator.cpp](../../src/eval/evaluator.cpp), [rt_feed.cpp](../../src/gui/panels/resources/rt_feed.cpp), [survival.cpp](../../src/eval/stats/survival.cpp), [aggregate.cpp](../../src/app/aggregate.cpp) |
| Tests | [TV-EVL-015](#tv-evl-015), [TV-EVL-018](#tv-evl-018), [TV-EVL-022](#tv-evl-022), [TV-EVL-023](#tv-evl-023), [TV-EVL-024](#tv-evl-024), [TV-EVL-026](#tv-evl-026), [TST-EVL-024](#tst-evl-024) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-024"></a>REQ-EVL-024 | PHAROS shall compute metrics 27–31, 36–44, 69, 70, 76–79 and 83–87 from job and event records and run settings with [`rt_metrics`](../../src/eval/rt_metrics.hpp), and 32–35, 45, 71, 72, 74 and 75 from the primary tracks and target outcomes as defined above. | TV-EVL-015 gives mean nominal utilization $`1{,}667/100{,}000`$ within relative $`10^{-12}`$. TV-EVL-024 gives 1/3 for 27 and 3/4 for 83. TV-EVL-022 gives a longest primary interval of 2,900,000 µs and a gap of 2,800,000 µs. TV-EVL-023 gives a median of 450,000 µs. Admission replay marks 0 of 5 tracks as admitted at 199 µs and 3 of 6 at 300 µs. The run-end display fixture reproduces the metric values and samples bit for bit. | [test_rt_metrics.cpp](../../tests/unit/eval/test_rt_metrics.cpp) `[TV][EVL][rt]`, [test_survival.cpp](../../tests/unit/eval_stats/test_survival.cpp) `[eval_stats][TV-EVL-023]`, [test_rt_feed.cpp](../../tests/unit/gui_resources/test_rt_feed.cpp) `[rt_feed][replay_admission]` and `[rt_feed][REQ-GUI-015]` |

<a id="mdl-evl-cost-v1"></a>
### MDL-EVL-COST-v1 Blair energy and time costs

The cost model measures how much energy and dwell time the radar spends on a target per second of exposure. It also reports the mean sampling period. These measures use all tracks bound to that target, including tracks that never reached confirmation.

For target $`i`$, collect in $`\mathcal J_i`$ every completed `INIT`, `CONFIRM` and `TRACK` look on those tracks whose start lies in $`[t_{in,i},t^G_{out,i})`$. This includes initiation as in [Blair and Watson (1996)](C_references.md#blair1996tr), p. 6-1 [P]. Charge all dwells of each selected look, even across the right endpoint. Search, reserved blocks and switching contribute no dwell cost. A failure does not shorten this interval.

<a id="eq-11-034"></a>
**EQ-11-034 Mean energy and radar time per second**, source p. 6-1 [P] with the exposure and look selection above [A] to measure resources actually spent during coverage

```math
H_i=\frac{t^G_{out,i}-t_{in,i}}{10^6},\qquad
\bar E_i=\frac{\sum_{J\in\mathcal J_i}k_J(P_t\,\tau_e(w))}{H_i},
\qquad
\bar T_i=\frac{(\sum_{J\in\mathcal J_i}k_Jt_{d,J})/10^6}{H_i}.
```

Here $`H_i`$ is the exposure in seconds. One dwell costs $`P_t\,\tau_e(w)`$ joules ([EQ-06-076](06_radar_sensor_model.md#eq-06-076)). Add the energies in increasing start order and the dwell lengths in integer µs.
For example, two 1,500 µs dwells and a 200 µs switch occupy 3,200 µs. A qualifying look contributes 3,000 µs of radar time and 187.2 J at the reference power and pulse duration [D].

<a id="eq-11-035"></a>
**EQ-11-035 Costs**, source eqs. (6.1)–(6.2), p. 6-1 [P]

```math
C_{1,i}=\bar E_i+10^3\bar T_i,\qquad
C_{2,i}=\bar E_i+10^5\bar T_i.
```

The two fixed weights are in W because $`\bar T_i`$ is a fraction of time. When dwell lengths vary, equal dwell counts can cost the same energy but different amounts of radar time. With one fixed length, power and waveform, both costs scale with $`\bar T_i`$. For example, with 1 MW, waveform 8 at 93.6 µs and 1,000 µs per dwell, each dwell costs 93.6 J. The factors multiplying $`\bar T_i`$ for $`\bar E_i`$, $`C_{1,i}`$ and $`C_{2,i}`$ are then 93,600, 94,600 and 193,600 J/s respectively [D].

**Which targets count.** The default `evaluation.cost.sample_set` is `MAINTAINED`, the evaluated targets that finished `CENSORED` (source p. 1-2 [P] for maintained tracks). Experimental `ALL` includes failed targets as well. Use $`\mathcal N_C`$ for the selected targets with positive exposure.

<a id="eq-11-036"></a>
**EQ-11-036 Target mean** [D]

```math
\bar C_q=\frac{1}{\lvert\mathcal N_C\rvert}\sum_{i\in\mathcal N_C} C_{q,i},\qquad q\in\{1,2\}.
```

Sum in target ID order. The cell pools these target contributions across runs. The same rule applies to energy, time and the sampling periods that are defined.

<a id="eq-11-037"></a>
**EQ-11-037 Mean sampling period** [A] to express the achieved sampling rate as seconds per executed look

```math
\bar T^{samp}_i=H_i/\lvert\mathcal J_i\rvert .
```

A target with no look and positive exposure has zero energy, time and costs. Its `t_samp_s` is blank. A target without positive exposure has none of these five values.

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 46 · Energy per second | $`\mathcal N_C`$ | Mean $`\bar E_i`$ | J/s |
| 47 · Dwell time per second | $`\mathcal N_C`$ | Mean $`\bar T_i`$ | — |
| 48, 49 · Energy and time costs | $`\mathcal N_C`$ | $`\bar C_1`$, $`\bar C_2`$ respectively | J/s |
| 50 · Mean sampling period | Members of $`\mathcal N_C`$ with at least one look | Mean $`\bar T^{samp}_i`$ | s |

**Six-target reporting.** Table 6.1 of the source lists six benchmark targets, and its `Ave` row counts target 1 twice (p. 6-2, footnote) [P]. To compare with that row, average the values of six cells, one per target, as $`(2C_{T1}+C_{T2}+\cdots+C_{T6})/7`$. The campaign manifest identifies the layout with `t1_double` = `ON` ([CH10 10.8.5](10_scenarios.md#1085-campaign-labels-passed-to-the-evaluator)). The batch results retain the individual cell values.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.cost.c1_time_weight_w` | — | Time weight in $`C_1`$ | W | `float64` | 1000.0 | 1000.0 (fixed) | Source eq. (6.1) | [P] | `REFERENCE` |
| `evaluation.cost.c2_time_weight_w` | — | Time weight in $`C_2`$ | W | `float64` | 100000.0 | 100000.0 (fixed) | Source eq. (6.2) | [P] | `REFERENCE` |
| `evaluation.cost.sample_set` | — | Cost selection | — | `enum{MAINTAINED, ALL}` | MAINTAINED | — | Source p. 1-2 | [P] | `REFERENCE` |

**Record of MDL-EVL-COST-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR` (default, only variant) [A] keeps the benchmark's two weights for comparison with its cost columns (ADR-1110). |
| Deviations | PRM-116 uses executed looks per second of evaluation exposure in place of requested dwells per trajectory second. |
| Code | [evaluator.cpp](../../src/eval/evaluator.cpp), [accuracy.cpp](../../src/eval/accuracy.cpp), [summary.cpp](../../src/eval/summary.cpp) |
| Tests | [TV-EVL-014](#tv-evl-014), [TST-EVL-023](#tst-evl-023) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-023"></a>REQ-EVL-023 | PHAROS shall calculate costs and sampling periods by [EQ-11-034](#eq-11-034) through [EQ-11-037](#eq-11-037), including initiation dwells and excluding search. | For 223 dwells in 163 looks over 165 s, costs 127.8533333333 and 261.6533333333 J/s and period 1.0122699387 s. The six costs average 107.5 J/s even when target 1 has twice the weight of each other target. Relative tolerance $`10^{-10}`$ for these arithmetic checks. | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][cost][TST-EVL-023]` |

## 11.9 GOSPA (MDL-EVL-GOSPA-v1)

<a id="mdl-evl-gospa-v1"></a>
### MDL-EVL-GOSPA-v1 GOSPA on the 20 Hz grid

Generalized optimal subpattern assignment (GOSPA) measures the distance between the set of confirmed tracks and the set of targets. It combines position errors of matched pairs with penalties for unmatched targets and tracks. The metric is off by default (`evaluation.gospa.enable` = `OFF`). Each grid instant gets a new assignment independent of the binding used to judge loss. The method is due to [Rahmathullah et al. (2017)](C_references.md#rahmathullah2017gospa) [B].

**Assignment.** Use the [evaluation grid](#eq-11-001) $`\mathcal G`$, which ends before $`T_{end}`$. At time $`t`$ form two lists of positions in site ENU, in meters. Keep distinct entries even at identical positions.

- $`X`$ contains the [combined prediction](#eq-11-008) $`\hat{\mathbf p}_c(t)`$ for each live confirmed track in $`\mathcal A(t)`$, in increasing track ID order. Include false, redundant and still-deferred tracks.
- $`Y`$ contains the truth positions $`\mathbf p_i(t)`$ of live targets in $`\mathcal Y(t)`$ ([EQ-11-005](#eq-11-005)), in increasing target ID order. Include targets even after failure or if later excluded.

Let $`s_{xy}`$ be the squared distance between entries $`x`$ and $`y`$ and $`D_{xy}=\sqrt{s_{xy}}`$. The cutoff $`c_G`$ limits the distance at which a pairing counts. A partial assignment $`\Gamma`$ uses each entry at most once and admits only pairs with $`D_{xy}\lt c_G`$.

<a id="eq-11-038"></a>
**EQ-11-038 GOSPA with assignment parameter $`\alpha_G=2`$** [D]

```math
\mathrm{GOSPA}^2=
\min_\Gamma\left(
\sum_{(x,y)\in\Gamma}s_{xy}
+\frac{c_G^2}{2}\big(\lvert X\rvert+\lvert Y\rvert-2\lvert\Gamma\rvert\big)
\right).
```

An unmatched entry costs $`c_G^2/2`$ in squared distance. At the cutoff, leaving both entries unmatched costs as much as pairing them. Pairs at or beyond the cutoff therefore never lower the cost, so the entries split into connected groups (*components*) that can be solved independently.

1. For each pair, subtract truth from estimate in east, north and up order. For differences $`\Delta x,\Delta y,\Delta z`$, compute $`s_{xy}=((\Delta x)^2+(\Delta y)^2)+(\Delta z)^2`$. Connect the entries in a bipartite graph only if $`\sqrt{s_{xy}}\lt c_G`$.
2. Leave isolated entries unmatched. Visit components with edges by increasing smallest track ID. Within each component keep rows in track ID order and columns in target ID order.
3. Use a square cost matrix of order equal to the larger of the two component counts. Fill real pairs with $`\min(s_{xy},c_G^2)`$, and pad missing rows or columns with $`c_G^2/2`$. Solve with [N10](03_execution_semantics.md#31011-n10-munkres-assignment), including its tie order.
4. In row order retain only assigned real pairs connected by an edge. Add their original $`s_{xy}`$ to a running localization sum starting at zero, continuing across components. Count retained pairs in $`\lvert\Gamma\rvert`$.

<a id="eq-11-039"></a>
**EQ-11-039 Components and time averages** [D]

```math
\begin{aligned}
S_{loc}&=\sum_{(x,y)\in\Gamma}s_{xy},\\
S_{miss}&=(c_G^2/2)(\lvert Y\rvert-\lvert\Gamma\rvert),\\
S_{false}&=(c_G^2/2)(\lvert X\rvert-\lvert\Gamma\rvert),\\
\mathrm{GOSPA}(t)&=\sqrt{(S_{loc}+S_{miss})+S_{false}},\\
G_q(t)&=\sqrt{S_q},\qquad q\in\{loc,miss,false\},\\
\overline Z&=\frac{\sum_{t\in\mathcal G} Z(t)}{\lvert\mathcal G\rvert}.
\end{aligned}
```

Add each distance $`Z`$ in time order, then divide once by the number of ticks. Two empty lists contribute zero to every sum and still count as a tick. With one list empty, only the penalty for entries in the other list contributes. With GOSPA disabled or no ticks, all four values are blank.

| Metric and meaning | Population | Calculation | Unit |
|---|---|---|---|
| 51 · Overall set error | All evaluation ticks before run end | Mean $`\mathrm{GOSPA}(t)`$ | m |
| 52 · Localization of assigned pairs | Same ticks | Mean $`G_{loc}(t)`$ | m |
| 53 · Missed-target component | Same ticks | Mean $`G_{miss}(t)`$ | m |
| 54 · False-track component | Same ticks | Mean $`G_{false}(t)`$ | m |

At `logging.level` = `L2` or `L3`, [`gospa.csv`](../../schemas/gospa.schema.toml) gives the tick time and four distances. Its counts are `n_tracks` = $`\lvert X\rvert`$, `n_truth` = $`\lvert Y\rvert`$ and `n_assigned` = $`\lvert\Gamma\rvert`$.

The following constants are fixed in the calculation and have no configuration keys.

| Quantity | Value | Purpose |
|---|---|---|
| Distance order $`p_G`$ | 2 | Combine squared distances before taking the square root. |
| Assignment parameter $`\alpha_G`$ | 2.0 | Charge each unmatched entry half the squared cutoff. |

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.gospa.enable` | — | Calculate GOSPA | — | `enum{OFF, ON}` | OFF | — | Skip assignment unless a set comparison is needed (ADR-1108) | [A] | `EXPERIMENT` |
| `evaluation.gospa.c_m` | $`c_G`$ | Cutoff distance | m | `float64` | 2362.5 | (0, 1000000] | Match the default F1 range threshold (ADR-1113) | [A] | `REFERENCE` |

**Record of MDL-EVL-GOSPA-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) uses equal penalties [A] to give unmatched tracks and targets the same weight. |
| Code | [assignment.cpp](../../src/eval/assignment.cpp), [evaluator.cpp](../../src/eval/evaluator.cpp), [eval_rows.cpp](../../src/eval/eval_rows.cpp) |
| Tests | [TV-EVL-013](#tv-evl-013), [TST-EVL-022](#tst-evl-022) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-022"></a>REQ-EVL-022 | PHAROS shall compute [EQ-11-038](#eq-11-038) and [EQ-11-039](#eq-11-039) by component and exclude the terminal tick. | Four fixed cases check all distances to relative $`10^{-12}`$ or absolute $`10^{-12}`$ m at zero, and counts exactly. With end at 200,000 µs, four rows and mean 1,261.9429464124 m within relative $`10^{-12}`$. For 1,000 generated pairs, squared GOSPA differs from full assignment cost $`C_{full}`$ in m² by at most $`10^{-9}(1+C_{full})`$ m². | [test_assignment.cpp](../../tests/unit/eval/test_assignment.cpp) `[TV][EVL][gospa]` and `[EVL][gospa]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][gospa]` |

## 11.10 Statistical estimation and tests (MDL-EVL-STAT-v1)

<a id="mdl-evl-stat-v1"></a>
### MDL-EVL-STAT-v1 Cell estimates, intervals, decisions, and paired comparisons

How precise is the estimate for one campaign setting, or *cell*? Does policy B perform better than policy A on the same runs?

PHAROS treats runs with distinct indices within a cell as independent repetitions [A] because they use separate [random streams](03_execution_semantics.md#362-run-indices-and-cells). Targets in one run compete for the same antenna, so a run stays together when resampling. Across policies, match the run indices to make use of [common random numbers](03_execution_semantics.md#363-what-crn-does-and-does-not-guarantee).

### 11.10.1 Principles

The campaign file sets the kind of its cells with `campaign.cell_kind`. A `LOOK` cell only estimates the metrics. Its name does not refer to a look of the antenna. A `DECISION` cell also tests whether overall failure (metric 1) and position-error loss (metric 3) stay within the failure limit $`F_{max}`$ of [11.7](#mdl-evl-cap-v1). Both kinds support paired comparisons. The metric number $`e`$, or *ordinal*, identifies the quantity and the [form](#111010-metric-ordinals-and-aggregation-forms) in which its runs are combined.

For descriptive estimates (`DESC`) and paired tests, a **single-target cell** has at least one `OK` run and at most one evaluated target in each `OK` run. For descriptive estimates take the runs of all completed stages, for paired tests those of stage one, which supplies all pairs. Apply this test to the whole cell even for a class description. A [decision](#eq-11-045) uses a separate test for each group.

<a id="evl-methods"></a>

| Result | Estimator | Interval or test |
|---|---|---|
| `DESC` for 1–7 and 63 in a single-target cell | Pooled proportion | `CP`, [Clopper–Pearson](#eq-11-042) |
| `DESC` for 1–7 and 63 in any other cell | Pooled proportion | `BOOT_PCT`, or `DEC_MAX` with [few runs or events](#eq-11-058) |
| `DESC` for 31, 33 and 77, and for `COUNT` rows | Maximum for the three ordinals, mean of run counts for `COUNT` | `NONE` |
| Other `DESC` rows | [Pooled ratio, root mean square (RMS), mean or quantile](#eq-11-040), or [survival statistic](#11109-intervals-for-survival-estimates) | `BOOT_PCT`, [percentile bootstrap](#eq-11-043) |
| `DECISION` for 1 and 3 | Pooled proportion for `ALL` or one class, maximum of class proportions for `PER_CLASS_MAX` | [One-sided limits](#eq-11-044) (`CP` or `DEC_MAX`), `NONE` for the class maximum |
| Paired 1 with two single-target cells | Difference of pooled proportions | `MCNEMAR`, [exact test](#eq-11-048) |
| Paired `MEAN` | Mean of run differences | `T`, [paired Student t](#eq-11-047) |
| Paired 31, 33 and 77 | Difference of two maxima on matched runs | `NONE` |
| Other paired `RATIO`, `RMS` and `QUANT` | Difference of two cell estimators on matched runs | `BOOT_PCT`, [resampling pairs](#11107-paired-comparisons) |

A quantile of [too few values](#eq-11-058) has no interval, alone or in a pair.

For a descriptive interval, require a defined estimate and at least two retained runs. For paired inference, require at least two pairs under the method's [selection rule](#11107-paired-comparisons). Otherwise keep any defined point estimate and use `NONE`. Decisions retain their limits even with one run.

**Run status.** A *stopped* run ended in a deterministic abort (`ABORT_NUMERIC`, `ABORT_PLUGIN` or a deterministic `ABORT_RESOURCE`). Only `OK` runs contribute to `DESC`. A run refused at validation is `REJECTED`. [Decisions](#eq-11-045) and [pairs](#11107-paired-comparisons) have their own rules for stopped and rejected runs. A cell with stopped runs gives one `W-ABORTED`. A campaign with an unresolved [environment stop](03_execution_semantics.md#392-campaign-threading-model) is not aggregated. For a stopped run the number of evaluated targets is unknown. For a decision campaign or a paired cell, the verified `scenario.resolved.toml` gives the upper bound $`N^{max}_\varrho`$, the number of targets, overall and by class.

### 11.10.2 Cell estimators

The form determines how much weight each run receives. Take runs in increasing index order within each cell. Start each sum at zero and use [binary64 arithmetic](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64) in the indicated order.

<a id="eq-11-040"></a>
**EQ-11-040 Cell estimators** [D]

```math
\begin{aligned}
\hat\theta_{\mathrm{RATIO}}&=\frac{\sum_{\varrho\in\mathcal R}a_\varrho}
{\sum_{\varrho\in\mathcal R}b_\varrho},&
\hat\theta_{\mathrm{RMS}}&=\sqrt{\hat\theta_{\mathrm{RATIO}}},\\
\hat\theta_{\mathrm{MEAN}}&=\frac{\sum_{\varrho\in\mathcal R}y_\varrho}{R},&
\hat\theta_{\mathrm{QUANT}}&=Q_p\left(\biguplus_{\varrho\in\mathcal R}\mathcal V_\varrho\right).
\end{aligned}
```

Here $`\mathcal R`$ contains the $`R`$ retained run indices. `MEAN` and `COUNT` retain only runs with a defined value $`y_\varrho`$, while the other forms retain even empty contributions.

The run totals $`a_\varrho,b_\varrho`$ supply the numerator and denominator. Divide only after summing, including for the mean. For a quantile, pool sample multisets $`\mathcal V_\varrho`$ with all repetitions. A zero pooled denominator, no defined mean inputs or an empty pool leaves the respective estimate blank.

For the failure fraction, pooling gives each evaluated target equal weight. For example, two `OK` runs with one failure among two evaluated targets and none among eight give a cell failure fraction of $`(1+0)/(2+8)=0.10`$. Averaging the two run fractions would give 0.25 [D].

<a id="eq-11-041"></a>
**EQ-11-041 Quantiles** [A] to return an observed sample even for integer times

```math
Q_p(\mathcal V)=
\begin{cases}
v_{(1)} & p=0,\\
v_{(\lceil pn\rceil)} & 0\lt p\le1.
\end{cases}
```

Order the $`n`$ samples as $`v_{(1)}\le\cdots\le v_{(n)}`$. Compute the rank with `ceil` on the binary64 product of the probability $`p`$ and $`n`$, without interpolation. For example, $`0.07\times100`$ rounds just above 7, giving rank 8 [D].

### 11.10.3 Clopper–Pearson intervals

The Clopper–Pearson method (`CP`, numerical method N13 `BINOM-BOUND`) inverts binomial tails to give limits for the probability of an event that occurred $`x`$ times in $`n`$ independent trials ($`0\le x\le n`$). Let $`Z_p`$ be binomial with trial count $`n`$ and probability $`p`$. Each limit has nominal one-sided level $`1-a`$ for tail probability $`0\lt a\lt1`$. For a two-sided descriptive interval take $`a=(1-\texttt{ci\_level})/2`$ from `evaluation.stat.ci_level`. Apply `llround` to the pooled numerator for $`x`$ and separately to the pooled denominator for $`n`$.

<a id="eq-11-042"></a>
**EQ-11-042 One-sided Clopper–Pearson limits** [D]

```math
\begin{aligned}
U_a(x,n)&=\begin{cases}
1 & x=n,\\
\min\{p:\Pr(Z_p\le x)\le a\} & x\lt n,
\end{cases}\\
L_a(x,n)&=\begin{cases}
0 & x=0,\\
\max\{p:\Pr(Z_p\ge x)\le a\} & x>0.
\end{cases}
\end{aligned}
```

Return the boundary values directly, including $`[0,1]`$ when $`n=0`$. For each other endpoint start with $`[l,h]=[0,1]`$. At each of the [fixed bisection steps](#evl-constants), set $`m=(l+h)\cdot0.5`$. Write $`P(j;n,m)=\Pr(Z_m\le j)`$.

| Limit | If the test holds | Otherwise | Return |
|---|---|---|---|
| Upper | If $`P(x;n,m)>a`$, set $`l=m`$. | Set $`h=m`$. | $`h`$ |
| Lower | If $`1-P(x-1;n,m)>a`$, set $`h=m`$. | Set $`l=m`$. | $`l`$ |

For $`P(j;n,m)`$, compute $`u=\ln m`$ with `log` and $`v=\ln(1-m)`$ with `log1p(-m)`. Generate the log probabilities in increasing index order, once to find the maximum and again to sum the scaled terms.

```math
\begin{aligned}
\lambda_0&=nv,&
\lambda_{z+1}&=\lambda_z+\ln(n-z)-\ln(z+1)+u-v,\\
\lambda_*&=\max_{0\le z\le j}\lambda_z,&
P(j;n,m)&=\min\left(1,\exp(\lambda_*)\sum_{z=0}^{j}\exp(\lambda_z-\lambda_*)\right).
\end{aligned}
```

### 11.10.4 Run-level bootstrap

The bootstrap estimates uncertainty by repeating the calculation on samples of whole runs drawn with replacement. For each bootstrap row in the [method table](#evl-methods), resample the runs retained by that estimator. Use the [tail probability for descriptive intervals](#11103-clopperpearson-intervals) for paired intervals as well, and the [stage tail probability](#eq-11-045) for decision limits.

<a id="eq-11-043"></a>
**EQ-11-043 Resampling and percentile limits** [A] to keep corresponding draws aligned across policies

```math
\begin{aligned}
\mathcal R&=(\varrho_0,\ldots,\varrho_{R-1}),\qquad \varrho_0\lt\cdots\lt\varrho_{R-1},\\
\mathcal R_b^*&=(\varrho_{u_{b,1}},\ldots,\varrho_{u_{b,R}}),\qquad
\hat\theta_b^*=\hat\theta(\mathcal R_b^*),\\
L_a^{boot}&=\hat\theta^*_{(r_{lo})},\qquad U_a^{boot}=\hat\theta^*_{(r_{hi})}.
\end{aligned}
```

1. For each of the [fixed number of replicates](#evl-constants) $`b=1,\ldots,N_{boot}`$, start a fresh [stream](03_execution_semantics.md#361-purpose-codes) with key $`K(M,2^{64}-1,10,e,b)`$. Here $`M`$ is the campaign master seed and 10 denotes `EVAL`. Take $`R`$ consecutive [`uniform_int(0,R-1)`](03_execution_semantics.md#353-distribution-transforms) draws as the zero-based positions $`u_{b,1},\ldots,u_{b,R}`$.
2. Recompute the statistic in draw order, including repeated runs. For a pair, apply the same positions to both arms. Omit an undefined replicate and do not redraw it. This includes a zero denominator, an empty sample pool, an absent median or an undefined result on either side of a difference.
3. With $`N'_{boot}`$ values left, reject the interval if $`(N_{boot}-N'_{boot})/N_{boot}`$ exceeds the [omission limit](#evl-constants).
4. Set $`g=(N'_{boot}+1)a`$. For the lower rank $`r_{lo}`$ take `round(g)` if $`\lvert g-\mathrm{round}(g)\rvert\le10^{-9}`$, otherwise `floor(g)`. The upper rank is $`r_{hi}=N'_{boot}+1-r_{lo}`$. Reject the interval if either one-based rank lies outside $`1,\ldots,N'_{boot}`$. Otherwise sort defined replicates by increasing value, then increasing replicate number, and take the two ranked values.

A rejected interval leaves `DESC` and paired bounds blank with method `NONE`. A decision drops only the unavailable bootstrap term. Report `W-BOOTUNDEF` with the ordinal and the omitted count for each affected cell row and each affected paired comparison. A `DESC` row without an estimate or a pair without a difference has no interval to reject and gives no warning. A decision cell whose runs were all rejected has nothing to resample, and its warning says so instead of giving a count.

The positions depend only on $`M`$, $`e`$, $`b`$ and $`R`$, so cells, classes and comparisons with the same metric and run count share them.

**When percentile limits are used.** A resample repeats only what the runs contain. Suppose 30 runs with 100 evaluated targets each and no failure. Every resample gives a failure fraction of 0, so both limits would be 0, although 3,000 targets without a failure leave room for a fraction up to 0.0012 [D]. In the same way, no resample exceeds the largest observed value. Descriptive limits therefore depend on the following conditions, with $`X`$, $`N`$, $`R'`$ and $`\mathrm{DEFF}`$ from [11.10.5](#11105-decision-bounds-for-failure-proportion).

<a id="eq-11-058"></a>
**EQ-11-058 Conditions for percentile limits** [A] to avoid intervals that rare events or a maximum make too narrow

```math
\begin{aligned}
R'\ge30\ \text{ and }\ \frac{\min(X,N-X)}{\mathrm{DEFF}}&\ge30&&\text{for a target fraction (1–7 and 63)},\\
\max(p,1-p)^{n}&\le a&&\text{for a quantile with probability }p\text{ of }n\text{ values}.
\end{aligned}
```

- *Target fractions.* The first condition asks for 30 runs with an evaluated target, 30 effective events and 30 effective targets without one. If it fails, a cell with several targets per run takes the [decision limits](#eq-11-044) `DEC_MAX` at the tail probability of the descriptive interval on both sides. For no failure among 3,000 targets they are 0 and 0.0012. A rejected bootstrap still leaves the row without an interval.
- *Quantiles.* Independent values of a continuous distribution all lie below the quantile with probability $`p^n`$ and all above it with probability $`(1-p)^n`$. Values equal to the quantile only lower these probabilities. Compute the larger probability by repeated multiplication in binary64 and compare it with $`a=(1-\texttt{ci\_level})/2`$ in binary64. If it exceeds $`a`$, the row or pair keeps its estimate without an interval. A maximum ($`p=1`$) never has one. Metrics 69–72 take one value from each run that has a maximum, so the default interval needs 6 such runs for a median and 72 for a 0.95 quantile [D].

**What the limits do not promise.** The conditions remove limits that are clearly too narrow. The remaining ones are still approximate. Suppose each run contributes one independent value from the same continuous distribution. The default interval of a median then contains the true one in 88 % of all cases with 6 runs and in 93 % with 30. For a 0.95 quantile it is 87 % with 72 runs and 93 % with 200 [D]. If runs contribute several values, these shares do not follow from the number of values. The design effect measures how strongly failures cluster within runs only from failures that occurred. With rare failures that tend to strike several targets of one run together, even `DEC_MAX` can therefore be too narrow. Other metrics and paired differences have no such model. If all runs agree, for example without a missed deadline, their two limits coincide. This says that the runs did not differ, not that the event cannot occur. Use at least 30 runs for an interval that you report and more if a conclusion depends on its width.

### 11.10.5 Decision bounds for failure proportion

Each decision compares the failure fraction with $`F_{max}`$ (`evaluation.cap.f_max`). Compute the upper and lower limits separately. [Section 11.10.6](#11106-two-stage-sampling) specifies which counts enter each side.

Let $`X_\varrho`$ count failures of the selected kind out of $`N_\varrho`$ evaluated or imputed targets in the group. Set $`X=\sum_\varrho X_\varrho`$, $`N=\sum_\varrho N_\varrho`$ and let $`R'`$ count runs with $`N_\varrho>0`$. For a [single-target decision](#eq-11-045) use [EQ-11-042](#eq-11-042) alone. Otherwise `DEC_MAX` combines three limits. The bootstrap captures variation across runs, the binomial term keeps the upper limit positive even with no failures, and a *design effect* reduces the effective sample size when run counts vary more than the binomial model predicts.

<a id="eq-11-044"></a>
**EQ-11-044 One-sided decision limits** [A] to allow for sparse failures and dependence among targets in one run (ADR-1104)

```math
\begin{aligned}
U^{dec}_a&=
\begin{cases}
U_a(X,N)&\mathrm{CP},\\
\max\{U_a^{boot},U_a(X,N),U_a(x^\uparrow,n')\}&\mathrm{DEC\_MAX},
\end{cases}\\
L^{dec}_a&=
\begin{cases}
L_a(X,N)&\mathrm{CP},\\
\min\{L_a^{boot},L_a(X,N),L_a(x^\downarrow,n')\}&\mathrm{DEC\_MAX}.
\end{cases}
\end{aligned}
```

Use [EQ-11-043](#eq-11-043) on the pooled failure ratio, with all runs in the data set, even those with zero targets. With no runs omit the bootstrap term. For the third term compute the following quantities in order for $`N>0`$.

```math
\begin{aligned}
\hat F&=X/N,\qquad d_\varrho=X_\varrho-\hat F N_\varrho,\qquad
S_d=\sum_\varrho d_\varrho^2,\\
v_C&=\left(\frac{R'}{R'-1}S_d\right)/(N\cdot N),\qquad
v_B=(\hat F(1-\hat F))/N,\\
\mathrm{DEFF}&=
\begin{cases}
1& R'\le1\ \text{or}\ X\in\{0,N\},\\
\max(1,v_C/v_B)&\text{otherwise},
\end{cases}\\
n'&=\left\lfloor N/\mathrm{DEFF}\right\rfloor,\qquad
x^\uparrow=\left\lceil Xn'/N\right\rceil,\qquad
x^\downarrow=\left\lfloor Xn'/N\right\rfloor.
\end{aligned}
```

Here $`v_C`$ estimates variance from run deviations $`d_\varrho`$ and $`v_B`$ is the binomial variance of the proportion. Compute $`v_C`$ only for $`R'>1`$, summing the squares in increasing run order. Take the floor of the rounded binary64 quotient for $`n'`$, then use integer arithmetic for the two effective failure counts. For $`N=0`$ set $`n'=x^\uparrow=x^\downarrow=0`$.

### 11.10.6 Two-stage sampling

A decision cell tests whether the failure fraction is at most $`F_{max}`$. It starts with $`R_1`$ runs (200 by default). With two stages enabled, an undecided cell can extend to $`R_2`$ runs in total (1,000 by default) for a final decision. An upper limit at or below $`F_{max}`$ gives `PASS` and a lower limit above it gives `FAIL`. Otherwise the decision is `UNDECIDED`. A rejected run overrides these results with `INVALID`.

At each stage, pool all runs through that stage for `ALL`, then evaluate classes in ASCII order. Include a class if an `OK` run has an evaluated target of that class. For each `OK` run, convert the group numerator and denominator separately with `llround`. The point estimate uses only those counts and stays blank if their pooled denominator is zero. At stage $`s`$ allocate tail probability $`a_s`$ from the nominal decision error level $`\alpha`$. Compute the limits on separate data sets [A] so a stop cannot count as evidence in favor of either decision (ADR-1104).

<a id="eq-11-045"></a>
**EQ-11-045 Cell decision** [A] to require evidence on the appropriate side of the failure limit

```math
\begin{aligned}
\mathcal D^\pm &=
\{(X_\varrho,N_\varrho):\varrho\in\mathcal R\}
\uplus\{(x_\varrho^\pm,N^{max}_\varrho):\varrho\in\mathcal R_{ab}\},\\
x_\varrho^+&=N^{max}_\varrho,\qquad x_\varrho^-=0,\qquad
a_s=\begin{cases}
\alpha/2&\text{two stages enabled},\\
\alpha&\text{otherwise},
\end{cases}\\
\mathrm{decision}_s&=
\begin{cases}
\mathrm{INVALID}&\text{any run in the cell is rejected},\\
\mathrm{PASS}&U^{dec}_{a_s}(\mathcal D^+)\le F_{max},\\
\mathrm{FAIL}&L^{dec}_{a_s}(\mathcal D^-)>F_{max},\\
\mathrm{UNDECIDED}&\text{otherwise}.
\end{cases}
\end{aligned}
```

1. Merge the `OK` run indices $`\mathcal R`$ and stopped indices $`\mathcal R_{ab}`$ in ascending order, keeping repeated count pairs. Omit rejected runs from both data sets. Use the [resolved count](#11101-principles) for the group on each stopped run, zero for an absent class.
2. Choose `CP` exactly when there is at least one `OK` run and every denominator in $`\mathcal D^+`$ is at most one. Otherwise choose `DEC_MAX`, including when every run stopped. Recompute [EQ-11-044](#eq-11-044) separately on each side, using the same bootstrap positions.
3. Retain the limits even for `INVALID`. Apply the cases from top to bottom. With zero total denominator the limits are 0 and 1, giving `UNDECIDED` unless invalid. Record `W-EMPTYCELL` once per cell when any decision group has zero total targets or a target-level description has no evaluated targets across `OK` runs.

**Class maximum and extension.** For `PER_CLASS_MAX`, take the largest class estimate only if there is at least one class and every class estimate exists. A rejection gives `INVALID`. Otherwise return `FAIL` if any class fails and `PASS` if at least one class exists and all pass. Return `UNDECIDED` in the remaining cases, including no classes.

Only metric 1 controls [stage-two entry](03_execution_semantics.md#392-campaign-threading-model). With `evaluation.stat.two_stage` set to `ON`, extend exactly the cells whose `ALL` decision (`POOLED` criterion) or `PER_CLASS_MAX` decision (`PER-CLASS-MAX` criterion) is `UNDECIDED`. The second decision is final. Descriptive intervals use the accumulated runs without adjusting for selection.

**Example.** Stops can leave a cell undecided even when the completed runs alone would pass. Take a cumulative total of 1,000 runs with one target each, 990 `OK` with 27 failures, ten deterministic stops and no rejections. With two stages enabled, $`\alpha=0.05`$ and $`F_{max}=0.04`$, the upper limit from the completed runs alone is $`U_{0.025}(27,990)\approx0.039434`$. Counting the stops gives $`L_{0.025}(27,1{,}000)\approx0.017867`$ and $`U_{0.025}(37,1{,}000)\approx0.050641`$. The limit of 0.04 falls between them [D].

**What the bounds establish.** Adding only failures cannot lower a proportion, and adding only successes cannot raise it. Each stopped run has at most $`N^{max}_\varrho`$ evaluated targets, so the failure fraction that the runs would have given without stops lies between the proportions of $`\mathcal D^-`$ and $`\mathcal D^+`$ [D]. How reliably the limits contain the true fraction is a separate question.

For a true fraction $`F>F_{max}`$, let $`U_s`$ be the upper limit at the [fixed cumulative sample size](#111011-sample-size-rules) $`R_s`$ of stage $`s`$, whether or not the cell reaches it. If each such limit falls below $`F`$ with probability at most $`\alpha/2`$, the union bound gives the following error limit.

<a id="eq-11-046"></a>
**EQ-11-046 Error probability under two-stage sampling** [D] conditional on valid fixed-sample limits

```math
\Pr_F(\mathrm{PASS})\le
\Pr_F(U_1\le F_{max})+\Pr_F(U_2\le F_{max})
\le \alpha/2+\alpha/2=\alpha.
```

The same argument for lower limits bounds a false `FAIL` when $`F\le F_{max}`$. It requires no independence between stages. If the runs are independent, each has exactly one evaluated target and none stops, each binomial limit errs with probability at most its tail level [D]. With several targets per run the bootstrap and design-effect terms are approximations, and with stopped runs the level is not established.

### 11.10.7 Paired comparisons

A paired comparison measures the change from **baseline A** to **candidate B** on matched runs. The file `batch_pairs.csv` reverses the letters. The candidate is `cell_a` and the baseline is `cell_b`, so `diff` is **candidate minus baseline**. A negative difference favors B for failure fraction, while a positive difference favors B for weighted success.

**When does a difference count?** Read a row of `batch_pairs.csv` in this order.

1. `comparable` is true. Otherwise a [comparison condition](#evl-comparable) failed. The campaign's `README.txt` lists the reasons by pair and metric. The [user guide](../user_guide.md#fair-comparison) lists what else the two policies must share.
2. `diff` is present. With a [stopped pair](#paired-runs) only overall failure (metric 1) can pass this step.
3. The interval from `ci_lo` to `ci_hi` (95% by default) excludes zero. With both limits below zero the candidate has the smaller value. With both above zero it has the larger one. An interval that contains zero leaves the direction open and does not show that the policies are equal. For `MCNEMAR` there is no interval. Compare the two-sided probability `p` with a level chosen in advance. With method `NONE` the row gives no statistical test.
4. If several rows support one conclusion, adjust the available probabilities before testing (Holm, [11.10.8](#11108-multiple-comparisons)). Bootstrap rows have no probability.

**An interval can leave the direction open.** Consider one comparable bootstrap comparison of metric 1. A row with `diff` = −0.06 and limits −0.09 and −0.03 puts the candidate's failure fraction 3 to 9 percentage points below the baseline's. With limits −0.13 and 0.01 the same difference does not count.

<a id="paired-metrics"></a>
**Which cells enter?** Each `[[pair]]` in a campaign file selects a baseline, candidate arms and metrics to compare. A candidate cell is compared with the baseline cell at the same position on every other axis. The comparison is skipped if either cell is excluded. Every numbered metric of `summary.csv` except 81 and 88 can be compared.

<a id="paired-runs"></a>
**Which runs enter?** Match stage-one runs by index, in ascending order. Drop an unmatched index and drop both sides if either is `REJECTED`. Among the remaining pairs, a common run has two `OK` outcomes and a stopped pair has one or two stops. Count common pairs (`n_common`) and stopped pairs (`n_abort`) before filtering observations for a metric.

If `n_abort` is positive, include stopped pairs for metric 1, replacing each stopped side's failure and target counts by its own resolved target count. Keep the actual counts on an `OK` side. This charges the stopped policy for every possible failure [A] to discourage selective stopping (ADR-1104). With a stopped pair, all other metrics retain the counts but leave the difference, interval, correlation and test probability blank with method `NONE`.

**Which targets enter?** For accuracy (10–26, 64–67 and 82), match target IDs within each common run and keep the pairs of [EQ-11-023](#eq-11-023), which applies each arm's own `evaluation.acc.sample_set`. Other paired metrics use each arm's own `ALL` run summary.

**Which method applies?** Follow the [method table](#evl-methods). Metric 1 gets McNemar's test (`MCNEMAR`) if both cells are [single-target cells](#11101-principles) in stage one. $`R`$ below counts the pairs that the method retains.

| Method | Pairs retained | Difference |
|---|---|---|
| `MCNEMAR` | Require a nonzero denominator on both sides. | Subtract the two pooled failure fractions. |
| `T` | Require a defined run value on both sides. | Average the differences. With no usable pair, leave the difference and interval blank. |
| `BOOT_PCT` | Keep the full matched set for the metric, including empty contributions. | Compute each arm's [estimate](#eq-11-040) separately, then subtract. For `QUANT` use each arm's own probability. Repeat on each shared resample. |
| `NONE` | Use the rule of the method that the metric would otherwise get. For maxima and quantiles of [too few values](#eq-11-058) this is `BOOT_PCT`. | Keep the difference, if defined, without an interval or test. |

For example, a stopped pair contributes to the failure difference even though `n_common` excludes it. Take four matched stage-one indices 0–3, ten evaluated targets per completed run and ten resolved targets on the stopped side. Let A have failure counts 0, 1, 0, 1 and B have 1, 0, a stop, 2. The three common runs and one stopped pair give a failure difference of $`13/40-2/40=0.275`$. The accuracy difference is blank [D].

**Method `T`.** For a `MEAN` metric let $`y_{B,\varrho}`$ and $`y_{A,\varrho}`$ be the run values. With $`R\ge2`$, set degrees of freedom $`\mathrm{df}=R-1`$ and $`q_I=1-(1-\texttt{ci\_level})/2`$. The interval uses the Student t quantile $`t_{q_I,\mathrm{df}}`$. Its nominal coverage assumes independent, identically distributed normal differences with positive variance.

<a id="eq-11-047"></a>
**EQ-11-047 Paired differences and t intervals** [D]

```math
\begin{aligned}
D_\varrho&=y_{B,\varrho}-y_{A,\varrho},&
\bar D&=\frac{\sum_\varrho D_\varrho}{R},\\
s_D&=\sqrt{\frac{\sum_\varrho(D_\varrho-\bar D)^2}{R-1}},&
I&=\bar D\ \pm\ t_{q_I,\mathrm{df}}\left(\frac{s_D}{\sqrt R}\right).
\end{aligned}
```

Compute the mean in run order, then sum the squared deviations in a second pass unless all differences compare equal, in which case set $`s_D=0`$ directly. For zero standard deviation both limits equal the mean and the test probability is absent. Otherwise the two-sided test of zero mean difference gives

```math
p_{2s}=\max\left(0,2\left[1-F_t\left(\frac{\sqrt R\,\lvert\bar D\rvert}{s_D};\mathrm{df}\right)\right]\right).
```

**Student t calculation (N14 `T-QUANT`).** To evaluate the cumulative probability $`F_t`$ at $`x`$, set $`\vartheta=\arctan(\lvert x\rvert/\sqrt{\mathrm{df}})`$, $`c_t=\cos\vartheta`$ and $`s_t=\sin\vartheta`$.

```math
\begin{aligned}
A_t&=\begin{cases}
(2/\pi)\left(\vartheta+s_t\displaystyle\sum_{k=0}^{(\mathrm{df}-3)/2}\beta_k c_t^{2k+1}\right)
&\mathrm{df}\ \text{odd},\\
s_t\displaystyle\sum_{k=0}^{(\mathrm{df}-2)/2}\beta'_k c_t^{2k}
&\mathrm{df}\ \text{even},
\end{cases}\\
F_t(x;\mathrm{df})&=0.5+0.5\,\mathrm{sgn}(x)\min(1,A_t),\\
\beta_0&=\beta'_0=1,\qquad
\beta_k=(\beta_{k-1}\cdot 2k)/(2k+1),\qquad
\beta'_k=(\beta'_{k-1}\cdot(2k-1))/(2k).
\end{aligned}
```

Sum in increasing $`k`$, multiplying each previous coefficient by the numerator factor before dividing. The odd sum is empty for one degree of freedom. Start the power at $`c_t`$ for odd degrees or 1 for even degrees, then multiply the preceding power by $`(c_t c_t)`$ each time.

For the quantile, bisect $`[l,h]=[0,10^6]`$ for the [fixed number of steps](#evl-constants). At $`m=(l+h)\cdot0.5`$, set $`h=m`$ if $`F_t(m;\mathrm{df})\ge q_I`$, otherwise $`l=m`$. Return $`h`$.

**Method `MCNEMAR`.** Each side of a pair either failed, with a failure count of at least one, or succeeded. Count pairs where only B fails as $`n_{10}`$ and pairs where only A fails as $`n_{01}`$. The test assumes independent pairs with equal probabilities for the two discordant outcomes under the null hypothesis. Conditional on $`n_d=n_{10}+n_{01}`$ such pairs, use the [binomial calculation](#eq-11-042).

<a id="eq-11-048"></a>
**EQ-11-048 Exact McNemar test for paired binary outcomes** [D]

```math
\begin{aligned}
p_{2s}&=\min\{1,2P(\min(n_{10},n_{01});n_d,0.5)\},\\
p_{1s}&=P(n_{01};n_d,0.5).
\end{aligned}
```

With no discordance set both probabilities to 1. The one-sided alternative is more failures for B. The campaign reports only the two-sided probability and no interval.

**Correlation.** Compute Pearson's $`r_{AB}`$ on the paired run values for `MEAN`. For `RATIO` and `RMS` use the run ratios $`a_\varrho/b_\varrho`$ before any square root, retaining only pairs with two positive denominators. Include metric 1 imputations. Leave correlation blank for `QUANT`, fewer than three retained values per side or a constant list on either side.

Compute the two means first. In a second pass sum products of deviations from those means ($`S_{AB}`$) and the two sums of squared deviations ($`S_{AA},S_{BB}`$). If either square sum is zero leave the result blank, otherwise return $`S_{AB}/\sqrt{S_{AA}S_{BB}}`$.

### 11.10.8 Multiple comparisons

A campaign reports unadjusted probabilities where available. Testing several metrics, loads or policies for one conclusion can increase the chance of a false rejection. For valid $`p`$-values, the [Holm (1979)](C_references.md#holm1979simple) adjustment bounds that chance by a chosen family error level $`\alpha_H`$ [B]. Sort the $`m_H`$ probabilities for the conclusion in increasing order, breaking ties lexicographically by comparison ID.

<a id="eq-11-050"></a>
**EQ-11-050 Holm adjustment** [D]

```math
\widetilde p_{(k)}=\max_{1\le j\le k}\min\{1,(m_H-j+1)p_{(j)}\},\qquad
\mathrm{reject}_{(k)}\iff\widetilde p_{(k)}\le\alpha_H.
```

For example, three comparisons with probabilities 0.01, 0.03 and 0.04 give adjusted values 0.03, 0.06 and 0.06. At $`\alpha_H`$ = 0.05 only the first difference counts [D].

### 11.10.9 Intervals for survival estimates

For survival and cumulative incidence, pool evaluated targets across the retained runs and repeat the calculation on the full pool in each resample. Apply [EQ-11-017](#eq-11-017) for Kaplan–Meier (`KM`), [EQ-11-018](#eq-11-018) for Aalen–Johansen (`AJ`) and [EQ-11-055](#eq-11-055) for the two delay medians. An empty pool or an unreached median gives an undefined estimate. Apply the [replicate omission rule](#eq-11-043) to undefined resamples.

[Section 11.5.3](#1153-survival-and-cause-specific-cumulative-incidence) gives the ordinals of the survival and incidence rows. Only configured report times, at most ten, produce rows. The medians 74 and 75 do not depend on them.

### 11.10.10 Metric ordinals and aggregation forms

The form of a metric decides what has equal weight when runs are combined by [EQ-11-040](#eq-11-040). The numerator `a`, the denominator `b` or the value `y` of a run are those of the definition, restricted to that run.

| Form | Metrics | What has equal weight |
|---|---|---|
| `RATIO` | 1–7, 9, 22–27, 32, 35, 44–50, 55, 57, 58, 63, 67, 73, 76, 79–81, 83–89 | Every counted item of the denominator, such as a target, a job or a look |
| `RMS` | 10–21, 34, 64–66, 78, 82 | Every squared error. For 64–66 it is one mean squared error per target. |
| `MEAN` | 8, 36–43, 51–54, 56, 59, 60 | Every run with a value |
| `QUANT` | 28–31, 33, 69–72, 77 | Every sample of all runs. For 69–72 it is one maximum per run. |
| `KM`, `AJ` | 74, 75, 100–109, 200–249 | Every target of all runs |

<a id="evl-target-terms"></a>
Each class with an evaluated target in an `OK` run has rows for 1–26, 45–50, 55, 57, 63–67, 73–75, 80–82, 100–109 and 200–249. Restrict to that `class_id` and add target terms in increasing target ID order, using the cell's own [accuracy](#mdl-evl-acc-v1) and [cost](#mdl-evl-cost-v1) sets.

<a id="crowded-looks"></a>
**Completed tracking looks.** Metrics 88 and 89 both divide by the number of completed `TRACK` jobs. For 89 the numerator is the integer sum of their dwell counts $`k_J`$.

**Metric 88 (`CROWDED_LOOK_FRAC`).** This fraction measures how often another target lies in the same beam and range gate [A] to quantify encounters with nearby targets (ADR-1510). This geometric test still counts encounters under [`OWN-ECHO`](06_radar_sensor_model.md#mdl-rad-multitgt-v1). At dispatch compare the command of the first dwell with truth at its start $`t_s`$ for every target except the one bound to the track. For an unbound track this is every target. Count the look once if any of these targets has a position in [coverage](04_coordinates_earth.md#eq-04-038) for that look's actual dwell length and satisfies all three conditions below.

```math
\lvert r_i-\hat r\rvert\le h_V,\qquad
\lvert\mathrm{wrap}(B_i-\hat b)\rvert\le\tfrac12\theta^B_{1w}(\hat b),\qquad
\lvert E_i-\hat e\rvert\le\tfrac12\theta^E_{1w}(\hat e-e_b).
```

Here $`r_i,B_i,E_i`$ are true range, bearing and elevation, the hats denote the command, and $`e_b`$ is the face tilt. Use the [wrapped bearing difference](04_coordinates_earth.md#eq-04-011), $`h_V`$ from [EQ-11-014](#eq-11-014) and the [one-way width table](06_radar_sensor_model.md#eq-06-027) for both axes. The factor of one half is independent of `evaluation.fail.vis_bw_frac`. This width lookup issues no `W-EVLBWCLAMP`.

### 11.10.11 Sample-size rules

A `LOOK` cell uses $`R_L`$ runs (50 by default). A `DECISION` cell uses $`R_1`$ runs and, after an [extension](#eq-11-045), $`R_2`$ in total. [CH03 3.6.2](03_execution_semantics.md#362-run-indices-and-cells) gives the run indices. The first cell with a resolved configuration supplies the [statistical settings](#111012-reporting-format), failure limit, capacity criterion and axis.

With default settings, one evaluated target per run and all runs `OK`, stage one gives `PASS` for at most 2 failures in 200 runs and `FAIL` for 15 or more. After extension the corresponding cutoffs are at most 27 and at least 54 in 1,000 runs [D]. These cutoffs apply separately to each tested fraction. At the same 4% failure limit with zero failures, the minimum number of trials for `PASS` is 91 at the 97.5% one-sided level and 74 at 95% [D].

### 11.10.12 Reporting format

A campaign folder holds the files below. Its `README.txt` explains the columns ([CH12 12.10.3](12_logs_manifest.md#12103-batch_runscsv-batch_cellscsv-batch_pairscsv-batch_capacitycsv-batch_timeseriescsv)).

| File | One row per | What to read |
|---|---|---|
| `batch_runs.csv` | Run and metric or count | Numerator `a`, denominator `b` or value `y` of the run, with its status and stage. A rejected or stopped run has blank values. |
| `batch_cells.csv`, `DESC` rows | Cell, metric and group | Estimate from `OK` runs and a two-sided interval when available. Includes [count groups](#count-rows) and [class rows](#evl-target-terms). |
| `batch_cells.csv`, `DECISION` rows | Decision cell, metric 1 or 3, and group | [Decision](#11106-two-stage-sampling) with one-sided limits for `ALL` and classes, plus `PER_CLASS_MAX` without limits. Counts include stop imputations. |
| `batch_pairs.csv` | Comparison, matched cells and metric | [Difference](#11107-paired-comparisons), interval or probability, `comparable`, pairs with two `OK` runs (`n_common`), pairs with a stop (`n_abort`) and, for accuracy, the retained target pairs (`n_surv`). |
| `batch_capacity.csv` | Curve and present load | Estimate and decision at the load, and the two [capacities](#eq-11-027) of the curve with their grid flags. |
| `batch_timeseries.csv` | Cell and time since coverage entry | [Grid errors over time](#time-series) for qualifying cells. |
| `campaign_manifest.json` | Campaign | Runs by status, runs that were not `OK`, warnings, stages per cell and final decisions. |

A cell or pair is marked `exploratory` if any of its runs is.

<a id="evl-comparable"></a>
**Comparability.** `comparable` in `batch_pairs.csv` is true if both conditions below hold. The flag leaves the calculated results unchanged. Use the `DESC` estimates over all stages, with group `ALL` except where specified.

1. *Search service.* A cell has `search_share_low` set on all its rows of `batch_cells.csv` if its [nominal search share](08_resource_management.md#eq-08-025) $`\rho_s`$ is positive, metrics 38 and 39 are defined and their sum is strictly below $`0.99\rho_s`$ [A] to allow a 1% shortfall (ADR-1111). The flag in either cell makes every metric of the pair incomparable.
2. *Metric requirements.* The table gives what each metric requires of **both** cells. [Layer L1](08_resource_management.md#861-layers) requests tracking looks.

| Metrics | Same L1 rule, parameters and class dwell counts | Must be defined and exactly zero |
|---|---|---|
| 7 (target success with deadline compliance) | Yes | 84, 85, 86 and discarded tracking looks |
| 27–31, 69, 70 (effective misses and lateness) | Yes | 6, 84, 85, 86 and discarded tracking looks |
| 83 (requested misses) | Yes | 6, 85, 86 and discarded tracking looks |
| 42, 43 (requested utilization) | No | 84 and 86 |
| All others, including 87 | No | None |

Discarded tracking looks are the mean count per run in `N_JOBS_DISCARDED`, group `KIND_TRACK`. Even one expiry can remove a potential miss from the deadline test. Rejecting or dropping a track (F3, metric 6) removes future jobs and can reduce observed lateness. Metric 6 counts only the first failure of a target, so the flag misses a track that the policy drops after its target has failed for another reason. At recording level `L1` or higher, `events.csv` records every drop as `TRACK_SHED`, so repeat an `L0` run at a higher level to see these events. Metric 7 already counts an F3 target as failed. Compare all-cause failure (1) when these actions prevent ranking by misses.

For 42 and 43, metrics 84 and 86 check for postponed deadlines and departures from a one-interval window. Metric 86 cannot test a request without a previous start. Check the policy's first request separately.

L1 matches only if every `OK` run in both cells records the same nonempty identity. The identity includes the [owner's](08_resource_management.md#813-components-within-radar-control-software) `alg_id`, `variant`, sorted `layers` and, when recorded, `interface` and sorted `events`. It includes the owner's resolved `alg.<s>` parameters (an empty object if absent), with [`<s>`](00_document_guide.md#07-parameter-tables) formed from `alg_id`. PHAROS compares the identities as canonical JSON, preserving array order within parameters.

When L1 requests `k = 0`, the look uses the dwell count in `track_class.<class>.dwells`. The L1 identity therefore includes these counts by class name. As a precaution, a different count in any resolved class blocks the comparison even for a rule such as Static, whose range bands determine the count. If the record contains no class dwell counts, the identity omits this member.

For two individual runs, the **Compare** page also checks the `sha256` of the [policy folder](12_logs_manifest.md#1271-fields) whose `alg_ids` include the L1 owner. If the checksums differ or only one run records such a folder, each check for metrics 7, 27–31, 69, 70 and 83 gives **Unknown** unless it already gives **Not comparable**.

**Metric 85 protects metric 83 only approximately.** A policy could lower either deadline-miss ratio by canceling jobs that would be late, because a job canceled in time never enters it. Metric 85 finds these cancellations by the *effective* deadline, whereas 83 tests the *requested* one. If a deadline was postponed, a job canceled between the requested and the effective deadline counts as a deadline miss in 83 and still blocks the comparison. If a deadline was moved earlier, a job canceled between the effective and the requested deadline drops out of 83, but 85 does not count it.

**A postponement can affect one comparison and leave another intact.** Suppose two arms have the same recorded L1 identity, zero nominal search share and 100 tracking jobs each. With no discarded tracking looks and metrics 6 and 84–86 all zero in both cells, 27 and 83 are comparable. If one job in one arm now has an effective deadline later than its requested deadline and the other conditions stay fixed, 84 rises to 0.01 there. This blocks 27, 42 and 43, while 83 and the failure fraction remain comparable [D].

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `evaluation.stat.alpha` | $`\alpha`$ | Nominal error limit to budget each decision across stages | — | `float64` | 0.05 | [0.001, 0.2] | Budget the error across stages (ADR-1104) | [A] | `REFERENCE` |
| `evaluation.stat.ci_level` | — | Common two-sided level to compare descriptive and paired intervals | — | `float64` | 0.95 | [0.8, 0.999] | Use the same level for both interval types (ADR-1104) | [A] | `REFERENCE` |
| `evaluation.stat.two_stage` | — | Enable extension of decision cells. `OFF` is experimental. | — | `enum{ON, OFF}` | ON | — | [EQ-11-046](#eq-11-046) | [D] | `REFERENCE` |
| `evaluation.stat.runs_stage1` | $`R_1`$ | First-stage runs per decision cell | — | `int64` | 200 | [10, 100000] | [TV-EVL-008](#tv-evl-008) | [D] | `EXPERIMENT` |
| `evaluation.stat.runs_total_stage2` | $`R_2`$ | Cumulative runs after extension | — | `int64` | 1000 | (10, 1000000] | [TV-EVL-008](#tv-evl-008) | [D] | `EXPERIMENT` |
| `evaluation.stat.runs_look_metric` | $`R_L`$ | Fixed runs per `LOOK` cell | — | `int64` | 50 | [10, 100000] | Limit the cost of a descriptive sweep (ADR-1104) | [A] | `EXPERIMENT` |

<a id="evl-constants"></a>
These constants have no configuration keys.

| Quantity | Value | Purpose |
|---|---|---|
| Bootstrap replicates $`N_{boot}`$ | 9,999 | [A] to give integer ranks for the default tails with all replicates defined |
| Binomial bisection steps | 64 | [A] to fix the bisection depth for binomial limits |
| Student t bisection steps | 200 | [A] to fix the bisection depth over the wider t range |
| Maximum omitted fraction | 0.01 | [A] to limit the fraction of omitted replicates |
| Least number of runs, of effective events and of effective targets without one for percentile limits | 30 each | [A] to use them for a target fraction only when both outcomes are common enough ([EQ-11-058](#eq-11-058)) |

**Record of MDL-EVL-STAT-v1** ([registry](../../registry/evl.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) [A] to apply one set of estimation rules across policies. |
| Domain and errors | With `evaluation.stat.two_stage` set to `ON`, $`R_2\le R_1`$ gives `E-CFG` (`CFG_CROSS_KEY`) on `evaluation.stat.runs_total_stage2`. A statistics error stops aggregation with `E-RES` (`AGGREGATE`) and the violated rule. |
| Random draws | Resample whole runs with the key and draw count in [EQ-11-043](#eq-11-043). |
| Numerical method | [N13](#eq-11-042), [N14](#eq-11-047) |
| Code | [estimators.cpp](../../src/eval/stats/estimators.cpp), [bootstrap.cpp](../../src/eval/stats/bootstrap.cpp), [decision.cpp](../../src/eval/stats/decision.cpp), [paired.cpp](../../src/eval/stats/paired.cpp), [metric_row.cpp](../../src/eval/stats/metric_row.cpp), [target_terms.cpp](../../src/eval/stats/target_terms.cpp), [survival.cpp](../../src/eval/stats/survival.cpp), [numerical methods](../../src/core/num/stat_bounds.cpp), [campaign aggregation](../../src/app/aggregate.cpp) |
| Tests | [TV-EVL-007](#tv-evl-007), [008](#tv-evl-008), [010](#tv-evl-010), [011](#tv-evl-011), [012](#tv-evl-012), [025](#tv-evl-025), [027](#tv-evl-027), [TST-EVL-017](#tst-evl-017), [018](#tst-evl-018), [019](#tst-evl-019), [020](#tst-evl-020), [025](#tst-evl-025), [026](#tst-evl-026) |
| Sources | [B] Binomial limits, [Clopper and Pearson (1934)](C_references.md#clopper1934use). Bootstrap, [Efron (1979)](C_references.md#efron1979bootstrap), [Davison and Hinkley (1997)](C_references.md#davison1997bootstrap) and [Field and Welsh (2007)](C_references.md#field2007bootstrapping). Paired binary outcomes, [McNemar (1947)](C_references.md#mcnemar1947note). Multiple tests, [Holm (1979)](C_references.md#holm1979simple) and the intersection–union principle, [Berger (1982)](C_references.md#berger1982multiparameter). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-017"></a>REQ-EVL-017 | PHAROS shall invert the binomial tails by [EQ-11-042](#eq-11-042). | For 15 cases both limits agree within absolute `1e-10`. The upper is at most `1e-14` below its beta reference and the lower at most `1e-14` above. | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-007][TST-EVL-017]` |
| <a id="req-evl-018"></a>REQ-EVL-018 | Decision cells shall apply [EQ-11-044](#eq-11-044) and [EQ-11-045](#eq-11-045). | Both [stage cutoffs](#111011-sample-size-rules) and decisions match exactly. Stop and empty-cell limits agree within absolute `1e-10`. Rejection gives `INVALID` without extension. | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-008]`, `[eval_stats][TV-EVL-025]`, `[eval_stats][decision]` |
| <a id="req-evl-019"></a>REQ-EVL-019 | The bootstrap shall follow the key, draw order and ranks in [EQ-11-043](#eq-11-043), and descriptive rows and pairs the conditions in [EQ-11-058](#eq-11-058). | The first three sequences of eight indices each, their ratios and the limits at both tested levels match exactly. Failure fractions below and at 30 runs and 30 effective events take the limits of the independent calculation within absolute `1e-12`. A maximum and a quantile of too few values have no interval. | [test_bootstrap.cpp](../../tests/unit/eval_stats/test_bootstrap.cpp) `[eval_stats][TV-EVL-012]`, `[eval_stats][bootstrap]`, [test_rows.cpp](../../tests/unit/eval_stats/test_rows.cpp) `[eval_stats][rows]`, [test_paired.cpp](../../tests/unit/eval_stats/test_paired.cpp) `[eval_stats][paired]` |
| <a id="req-evl-020"></a>REQ-EVL-020 | PHAROS shall [pair stage-one runs](#11107-paired-comparisons) and apply [Holm](#eq-11-050) separately to a supplied family. | Three common runs and one stopped pair give the exact failure difference and limits and no metric 64 difference. The t quantiles agree within relative `1e-9`, McNemar probabilities within absolute `1e-10` and adjusted probabilities within absolute `1e-15`. Holm rejections match exactly. | [test_paired.cpp](../../tests/unit/eval_stats/test_paired.cpp) `[eval_stats][TV-EVL-010][TST-EVL-020]`, `[eval_stats][TV-EVL-027][TST-EVL-020]` |
| <a id="req-evl-025"></a>REQ-EVL-025 | The campaign shall report stops by cell and pair, omit them from descriptions and use the prescribed imputations for decisions and paired failure. | With one stop the fixture gives 2 runs and 20 targets for the description, 3 runs and 30 targets for the decision and one stopped pair in the affected comparisons. The separate file check recovers 2 targets and rejects a changed scenario. | [test_aggregate_tv.cpp](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]`, `[campaign][read]` |
| <a id="req-evl-026"></a>REQ-EVL-026 | Aggregation shall use cell then run order and [EQ-11-041](#eq-11-041) regardless of completion order. | Across 20 shuffles the checked estimates, limits and correlation agree bit for bit after ordering. Four lateness quantiles match exactly. | [test_rows.cpp](../../tests/unit/eval_stats/test_rows.cpp) `[eval_stats][rows]`, [test_estimators.cpp](../../tests/unit/eval_stats/test_estimators.cpp) `[eval_stats][TV-EVL-015]` |

## 11.12 Evaluation output types

The run records explain individual judgments and supply the [metric inputs](#111010-metric-ordinals-and-aggregation-forms) for [campaign aggregation](#111012-reporting-format). The linked schemas describe every column.

| Record | One row per | Meaning | When absent (`logging.level`) |
|---|---|---|---|
| `EVENT` in [`eval_events.csv`](../../schemas/eval_events.schema.toml) | Evaluation event | Judgment for a target, with record time `t_us` and event time `t_evt_us` in µs | Below `L1` or no such event |
| `TARGET` in [`targets.csv`](../../schemas/targets.schema.toml) | Target, including each excluded target | Identity, class and weight, lifetime, cue and coverage times, outcome, primary track, service and metric inputs | No completed evaluation. Available from `L0`. |
| Evaluation in [`tracks.csv`](../../schemas/tracks.schema.toml) | Track | Final binding, role, target outcome if bound, swaps and position and velocity RMS errors from own updates with truth on completed looks | Below `L1`. No RMS without such samples. |
| Evaluation in [`looks.csv`](../../schemas/looks.schema.toml) | Job, including unserved jobs | Binding and F1 status at row time. For a completed look at a track, the pointing errors belong to the first dwell. Truth, estimation errors and maneuver flags belong to the measurement time of the job's last own update, an acquisition fix included. Without an own update, they belong to the first dwell and its prediction. | Below `L2`. Errors require truth and the corresponding command or estimate. |
| Evaluation in [`updates.csv`](../../schemas/updates.schema.toml) | Filter update | Binding at row time, truth and errors at the posterior time, and consistency statistics when computable | Below `L3` or a least-squares acquisition fix. Truth-dependent values require bound truth. |
| [`grid_err.csv`](../../schemas/grid_err.schema.toml) | Retained primary-track grid sample | Squared errors and time relative to coverage entry | Below `L2` or no retained sample |
| [`gospa.csv`](../../schemas/gospa.schema.toml) | Grid tick before $`T_{end}`$ | Set error and its components | Below `L2` or `evaluation.gospa.enable` is `OFF` |
| `METRIC` in [`summary.csv`](../../schemas/summary.schema.toml) | Fixed metric or count | Run estimate and its aggregation inputs | Header only on rejection. Available from `L0`. |
| [`quant.csv`](../../schemas/quant.schema.toml) | Distinct sample value within a quantile metric | Multiplicity for reconstructing the sample pool | Empty or unconfigured sample set. Available from `L0`. |

**Reading an event.** `track_id` is blank without a track. For `F3` before primary selection the event can identify the rejected track. Only `EVAL_SWAP` gives the new target in `swap_to`. The coverage subtype appears only for `COVERAGE` and the violated axes only for `F1`. Only `F1`, `F2A` and `F2B` rows give errors, beamwidths and normalized distance. For a [near-site estimate](#eq-11-013) both angle errors and both beamwidths are blank.

**Reading a target.** `class` is the target class and `class_id` the tracking class used for grouping. `end_reason` says how the lifetime ended, `DECLARED_END` before run end and `SCENARIO_END` otherwise. `out_reason` says how the exposure ended, with the coverage reason of a grid exit, `TRUTH_END` at an earlier end of the lifetime or `SCENARIO_END` at run end. A time, delay or track ID that does not exist is blank (−1 for times and delays and 0 for IDs in the hashed record).

**Reading a summary.** [CH12 12.6.4](12_logs_manifest.md#1264-summarycsv) explains how to read the value, aggregation inputs and sample count for each metric or count in `summary.csv`.

**Evaluation hash stream.** [CH12 12.8.4](12_logs_manifest.md#1284-record-emission-and-ordering) gives the order of the evaluation records during the run and at run end.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-evl-028"></a>REQ-EVL-028 | The evaluator and recorder shall supply events, target outcomes, metric rows and quantile samples in evaluation stream order. | The evaluator fixture matches the fixed 84 metric and 27 count definitions. For `SCN-BLAIR-T1` the file counts are 1 target and 125 summary rows. The stream count equals the event row count plus 1, 125 and 10. | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[EVL][evaluator]`, [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` |

## 11.13 Test vectors and tests

### 11.13.1 Test vectors

The linked tests contain the inputs and expected values. See the [shared geometry fixture](../../tests/unit/eval/eval_fakes.hpp) for the test site. Tolerances are absolute (abs) or relative (rel).

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-evl-001"></a>TV-EVL-001 | Two-way widths at eight angles, sign symmetry for `MODEL` and clamping for both sources | abs `1e-9` rad, `TEXT` at 60° abs `1e-9`° | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-006]` |
| <a id="tv-evl-002"></a>TV-EVL-002 | A–I compare axis loss, visibility and angular loss for `MODEL` and axes and distance for `TEXT`. J checks an estimate less than 1 m from the radar. | abs `1e-6` m, `1e-7`° and `1e-6` normalized distance (`1e-9` in J). Exact decisions | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-005]` |
| <a id="tv-evl-003"></a>TV-EVL-003 | `PREPOINT` under both pointing variants, grid loss with the first-dwell check disabled, `POST-UPDATE` deletion, delays and waste | Exact times and causes, rel `1e-7` for sampled errors and width, rel `1e-12` for energy | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-004]` |
| <a id="tv-evl-004"></a>TV-EVL-004 | C01–C15, C17 and C20 classify outcomes and distinguish event and record times. C12a–e check misassociation time and event count. | Exact | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]`, `[TV][EVL][judge]` |
| <a id="tv-evl-005"></a>TV-EVL-005 | Position, velocity and acceleration after updates, position splits at two maneuver thresholds and sample selection | rel `1e-10`, exact counts | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][acc][TST-EVL-013]` |
| <a id="tv-evl-006"></a>TV-EVL-006 | Three- and six-component NEES, normalization and rejection of an invalid covariance | rel `1e-10`, exact validity | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][acc]` |
| <a id="tv-evl-007"></a>TV-EVL-007 | Binomial limits, directional beta checks and integer decision thresholds | abs `1e-10`, one-sided `1e-14` as in [REQ-EVL-017](#req-evl-017), exact thresholds | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-007][TST-EVL-017]`, [test_stat_bounds.cpp](../../tests/unit/num/test_stat_bounds.cpp) `[num][N13][TV-EVL-007][TST-EVL-017]` |
| <a id="tv-evl-008"></a>TV-EVL-008 | Stage cutoffs, outcome and extension probabilities, expected run count and decisions at the boundaries | Exact cutoffs and decisions, abs `1e-6` for probabilities and 0.005 runs for the expectation | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-008]` |
| <a id="tv-evl-009"></a>TV-EVL-009 | Unit design effects, an upper limit at design effect 2, passing prefix, grid order, missing points, boundary flags and class combinations | abs `5e-7` for the limits of the grid, `1e-10` for the limit at design effect 2, otherwise exact | [test_capacity.cpp](../../tests/unit/eval_stats/test_capacity.cpp) `[eval_stats][TV-EVL-009][TST-EVL-015]`, [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-009]` |
| <a id="tv-evl-010"></a>TV-EVL-010 | Student t quantiles, both McNemar tails and Holm adjustment including ties | rel `1e-9` for t, abs `1e-10` for McNemar and `1e-15` for Holm, exact rejections | [test_paired.cpp](../../tests/unit/eval_stats/test_paired.cpp) `[eval_stats][TV-EVL-010][TST-EVL-020]`, [test_stat_bounds.cpp](../../tests/unit/num/test_stat_bounds.cpp) `[num][N14][TV-EVL-010][TST-EVL-020]` |
| <a id="tv-evl-011"></a>TV-EVL-011 | Risk sets, survival and cumulative incidence at and between event times, including tied censoring | Exact counts and times, abs `1e-10` for probabilities and `1e-12` for their sum | [test_survival.cpp](../../tests/unit/eval_stats/test_survival.cpp) `[eval_stats][TV-EVL-011][TST-EVL-021]` |
| <a id="tv-evl-012"></a>TV-EVL-012 | Stream key, first resamples, percentile and paired limits, correlation and design-effect adjustment | Exact draws, bootstrap limits and effective counts. rel `1e-10` for correlation, abs `1e-12` for its square, abs `1e-10` for variances, design effect and binomial limits | [test_bootstrap.cpp](../../tests/unit/eval_stats/test_bootstrap.cpp) `[eval_stats][TV-EVL-012]`, `[eval_stats][TV-EVL-012][TST-EVL-020]`, [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-012]` |
| <a id="tv-evl-013"></a>TV-EVL-013 | Four static GOSPA cases, component identity and exclusion of the terminal tick from the mean | rel `1e-12`, abs `1e-12` at zero and `1e-6` m² for the squared identity. Exact counts | [test_assignment.cpp](../../tests/unit/eval/test_assignment.cpp) `[TV][EVL][gospa]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][gospa]` |
| <a id="tv-evl-014"></a>TV-EVL-014 | Mean energy rate, time fraction, cost scores, sampling period and target means | rel `1e-10` | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][cost][TST-EVL-023]` |
| <a id="tv-evl-015"></a>TV-EVL-015 | Deadline counts, run and pooled lateness quantiles, utilization, occupancy and revisit terms | rel `1e-12` for nonzero occupancy and utilization, exact counts, times and squared jitter sum | [test_rt_metrics.cpp](../../tests/unit/eval/test_rt_metrics.cpp) `[TV][EVL][rt]`, [test_estimators.cpp](../../tests/unit/eval_stats/test_estimators.cpp) `[eval_stats][TV-EVL-015]` |
| <a id="tv-evl-016"></a>TV-EVL-016 | Primary completeness and the union of confirmed intervals, with separate and overlapping intervals | rel `1e-12` for the interval calculation, bitwise for the evaluator fixture | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][cap][TST-EVL-016]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][evaluator]` |
| <a id="tv-evl-017"></a>TV-EVL-017 | S1–S4, independent counters, assignment before and after a swap and exit of the assigned target | Exact | [test_assignment.cpp](../../tests/unit/eval/test_assignment.cpp) `[TV][EVL][assign]` |
| <a id="tv-evl-018"></a>TV-EVL-018 | Counted jobs and executed and unexecuted deadline misses | Exact | [test_rt_metrics.cpp](../../tests/unit/eval/test_rt_metrics.cpp) `[TV][EVL][rt]` |
| <a id="tv-evl-019"></a>TV-EVL-019 | Failure by cause, deadline-qualified and weighted success, completeness and residual exposure across three runs | rel `1e-12` for completeness, residual fraction and run-weight mean, exact counts | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][cap][TST-EVL-016]`, [test_rows.cpp](../../tests/unit/eval_stats/test_rows.cpp) `[eval_stats][TV-EVL-019][TST-EVL-016]` |
| <a id="tv-evl-020"></a>TV-EVL-020 | Per-target grid errors, pooled RMS, maneuver onset, detection delay and undetected count | rel `1e-10` for nonzero errors, exact counts, zeros and times | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][acc][TST-EVL-013]` |
| <a id="tv-evl-021"></a>TV-EVL-021 | Width, classification and low-elevation count at five elevations | abs `1e-7`° for width, exact classifications and count | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost]` |
| <a id="tv-evl-022"></a>TV-EVL-022 | Primary and all-track revisit intervals, jitter, update gaps and quantiles of run maxima | rel `1e-12` for jitter, exact times and counts | [test_rt_metrics.cpp](../../tests/unit/eval/test_rt_metrics.cpp) `[TV][EVL][rt]` |
| <a id="tv-evl-023"></a>TV-EVL-023 | Delay median including absent medians and products exactly equal to one half | abs `1e-15` for checked survival probabilities, exact risk sets and median times | [test_survival.cpp](../../tests/unit/eval_stats/test_survival.cpp) `[eval_stats][TV-EVL-023]` |
| <a id="tv-evl-024"></a>TV-EVL-024 | Requested and effective deadline populations and deadline misses, postponements and cancellations | Exact counts | [test_rt_metrics.cpp](../../tests/unit/eval/test_rt_metrics.cpp) `[TV][EVL][rt]` |
| <a id="tv-evl-025"></a>TV-EVL-025 | Decision limits with stops, completed runs alone and zero evaluated targets | abs `1e-10` for limits, exact counts, empty bounds and decisions | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-025]` |
| <a id="tv-evl-026"></a>TV-EVL-026 | Two deadline rules on the same revisit sequence, including departures from implicit deadlines, with and without a beam switch time | Exact counts and mean interval | [test_rt_metrics.cpp](../../tests/unit/eval/test_rt_metrics.cpp) `[TV][EVL][rt]` |
| <a id="tv-evl-027"></a>TV-EVL-027 | Matched and stopped pairs, imputed failure difference, paired resamples, missing metric 64 result and binary test | Exact counts, differences and bootstrap limits. rel `1e-10` for correlation, abs `1e-12` for its square and `1e-15` for McNemar | [test_paired.cpp](../../tests/unit/eval_stats/test_paired.cpp) `[eval_stats][TV-EVL-027][TST-EVL-020]` |
| <a id="tv-evl-028"></a>TV-EVL-028 | Range and cross-range pointing errors, beamwidths, normalized errors and numerators of 20–22 | abs `1e-8` m for range, rel `1e-10` for cross-range, abs `5e-11` for widths in rad and normalized errors. Numerators in order, abs `1e-6` m², `5e-7` m² and `5e-11` | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-013]` |

### 11.13.2 Test index

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-evl-001"></a>TST-EVL-001 | Invariance of truth, timeline, measurement and track hashes under changes to evaluation settings | Exact | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-EVL-001]` |
| <a id="tst-evl-002"></a>TST-EVL-002 | Guards, direct includes in selected headers and availability of oracle acceleration | Exact | [test_headers.cpp](../../tests/unit/services/test_headers.cpp) `[services][headers]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tst-evl-003"></a>TST-EVL-003 | Short exposure, confirmation timeout and absent cue in C02b, C03, C04 and C14 | Exact states and times | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]` |
| <a id="tst-evl-004"></a>TST-EVL-004 | [TV-EVL-003](#tv-evl-003) under both pointing choices and the two alternate checks, delayed pre-update decision and first-dwell check order | Exact times, causes and retained counts | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-004]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][evaluator]` |
| <a id="tst-evl-005"></a>TST-EVL-005 | [TV-EVL-002](#tv-evl-002) and a single `W-EVLRMIN` for repeated occurrences on one track | Vector tolerances, exact warning count | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-005]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-005][TST-EVL-006]` |
| <a id="tst-evl-006"></a>TST-EVL-006 | [TV-EVL-001](#tv-evl-001) and a single `W-EVLBWCLAMP` on the tested track | Vector tolerances, exact warning count | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-006]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-005][TST-EVL-006]` |
| <a id="tst-evl-007"></a>TST-EVL-007 | C05 retains the first `F1` after recovery | Exact cause and times | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]` |
| <a id="tst-evl-008"></a>TST-EVL-008 | Cause selection and predicted exits at the grace limit and one grid step later | Exact outcomes and times | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][evaluator]` |
| <a id="tst-evl-009"></a>TST-EVL-009 | C06, C07 and C15, both visibility outcomes, visibility delay and the `POST-UPDATE` case | Exact causes and times | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][evaluator]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-004]` |
| <a id="tst-evl-010"></a>TST-EVL-010 | C08 coverage censoring, C11 loss precedence and grid versus deletion order at a shared time | Exact | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][evaluator]` |
| <a id="tst-evl-011"></a>TST-EVL-011 | Misassociation sequences, attribution to `F1` and delayed event recording | Exact identifiers, counts and times | [test_judge.cpp](../../tests/unit/eval/test_judge.cpp) `[TV][EVL][judge][TST-EVL-010]`, `[TV][EVL][judge]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[EVL][evaluator]` |
| <a id="tst-evl-012"></a>TST-EVL-012 | Assignment, swaps and divergence in [TV-EVL-017](#tv-evl-017) | Exact | [test_assignment.cpp](../../tests/unit/eval/test_assignment.cpp) `[TV][EVL][assign]` |
| <a id="tst-evl-013"></a>TST-EVL-013 | [TV-EVL-005](#tv-evl-005), [020](#tv-evl-020), [028](#tv-evl-028) and the sum of sensor pointing losses with different antenna parameters | Vector tolerances, bitwise loss sum and exact sample count | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][acc][TST-EVL-013]`, [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost][TST-EVL-013]`, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app][TST-EVL-013]` |
| <a id="tst-evl-014"></a>TST-EVL-014 | Failure fractions and decisions for accuracy, cost and GOSPA rows in a two-arm campaign, plus `n_surv` for paired accuracy | Exact row presence and nonempty counts | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[TST-EVL-014]` |
| <a id="tst-evl-015"></a>TST-EVL-015 | [TV-EVL-009](#tv-evl-009) including shuffled points, subgrids, gaps and class decisions | Exact capacities, flags and decisions | [test_capacity.cpp](../../tests/unit/eval_stats/test_capacity.cpp) `[eval_stats][TV-EVL-009][TST-EVL-015]` |
| <a id="tst-evl-016"></a>TST-EVL-016 | [TV-EVL-016](#tv-evl-016) and [019](#tv-evl-019) from individual intervals through pooled estimates | Vector tolerances | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][cap][TST-EVL-016]`, [test_rows.cpp](../../tests/unit/eval_stats/test_rows.cpp) `[eval_stats][TV-EVL-019][TST-EVL-016]` |
| <a id="tst-evl-017"></a>TST-EVL-017 | [TV-EVL-007](#tv-evl-007), numerical endpoints, thresholds and invalid arguments | Vector tolerances, exact boundary values and status | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-007][TST-EVL-017]`, [test_stat_bounds.cpp](../../tests/unit/num/test_stat_bounds.cpp) `[num][N13][TV-EVL-007][TST-EVL-017]`, `[num][N13][TST-EVL-017]` |
| <a id="tst-evl-018"></a>TST-EVL-018 | [TV-EVL-008](#tv-evl-008), [025](#tv-evl-025), rejection without extension, one injected stop, and `DEC_MAX` limits set by the bootstrap or design-effect term or without the bootstrap term | Vector tolerances, exact decisions and injected-stop limits, abs `1e-14` for binomial terms | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) `[eval_stats][TV-EVL-008]`, `[eval_stats][TV-EVL-025]`, `[eval_stats][decision]` |
| <a id="tst-evl-019"></a>TST-EVL-019 | [TV-EVL-012](#tv-evl-012) resampling, omitted replicates, ranks at other levels, selection of the interval method, the smallest number of values for a quantile and the five campaign tables with one and four workers and after resume | Exact draws and bootstrap results, abs `1e-10` for binomial limits, bytewise tables | [test_bootstrap.cpp](../../tests/unit/eval_stats/test_bootstrap.cpp) `[eval_stats][TV-EVL-012]`, `[eval_stats][bootstrap]`, `[eval_stats][rows]`, [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
| <a id="tst-evl-020"></a>TST-EVL-020 | [TV-EVL-010](#tv-evl-010), [012](#tv-evl-012) and [027](#tv-evl-027), rejection on either side, unmatched indices, different quantile levels and accuracy sets, constant differences, and `RMS`, `QUANT` and `MEAN` pairs against an independent [Python calculation](../../tools/python/ch11/ref_stat_rows.py) | Vector tolerances, exact membership, retained count, quantile limits and mixed-set difference. For the independent reference, rel `1e-9` for t limits and probability, abs `1e-12` for correlation | [test_paired.cpp](../../tests/unit/eval_stats/test_paired.cpp) `[eval_stats][TV-EVL-010][TST-EVL-020]`, `[eval_stats][TV-EVL-027][TST-EVL-020]`, `[eval_stats][paired]`, [test_bootstrap.cpp](../../tests/unit/eval_stats/test_bootstrap.cpp) `[eval_stats][TV-EVL-012][TST-EVL-020]`, [test_aggregate_tv.cpp](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]`, [test_stat_bounds.cpp](../../tests/unit/num/test_stat_bounds.cpp) `[num][N14][TV-EVL-010][TST-EVL-020]` |
| <a id="tst-evl-021"></a>TST-EVL-021 | [TV-EVL-011](#tv-evl-011) and an independent run bootstrap for survival and incidence | Vector tolerances, abs `1e-15` for the bootstrap fixture's estimates and limits | [test_survival.cpp](../../tests/unit/eval_stats/test_survival.cpp) `[eval_stats][TV-EVL-011][TST-EVL-021]`, `[eval_stats][rows]` |
| <a id="tst-evl-022"></a>TST-EVL-022 | [TV-EVL-013](#tv-evl-013) and 1,000 comparisons of decomposed GOSPA with full assignment | Vector tolerances, squared cost within $`10^{-9}(1+C_{full})`$ of full squared cost $`C_{full}`$ | [test_assignment.cpp](../../tests/unit/eval/test_assignment.cpp) `[TV][EVL][gospa]`, `[EVL][gospa]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][gospa]` |
| <a id="tst-evl-023"></a>TST-EVL-023 | [TV-EVL-014](#tv-evl-014) costs and sampling period | rel `1e-10` | [test_accuracy.cpp](../../tests/unit/eval/test_accuracy.cpp) `[TV][EVL][cost][TST-EVL-023]` |
| <a id="tst-evl-024"></a>TST-EVL-024 | [TV-EVL-015](#tv-evl-015), [018](#tv-evl-018), [022](#tv-evl-022), [024](#tv-evl-024) and [026](#tv-evl-026), search deadline counts, admission through termination for 76–79, reconstructed nominal utilization, crowded looks and mean dwell count (88 and 89) | Vector tolerances, exact counts and bitwise reconstructed mean and end utilization, abs `1e-5`° for full one-way widths and `5e-6`° for half-widths | [test_rt_metrics.cpp](../../tests/unit/eval/test_rt_metrics.cpp) `[TV][EVL][rt]`, `[EVL][rt]`, [test_rt_paths.cpp](../../tests/unit/eval/test_rt_paths.cpp) `[EVL][rt]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][admission]`, [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[EVL][lost]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][evaluator]` |
| <a id="tst-evl-025"></a>TST-EVL-025 | Synthetic campaign status counts, decision sample sizes, rejection placeholders, scenario verification, both comparability flags with the owner identity, time series selection and [TV-EVL-027](#tv-evl-027) separately | Exact counts and placeholders, vector tolerances | [test_aggregate_tv.cpp](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]`, `[campaign][read]`, [test_paired.cpp](../../tests/unit/eval_stats/test_paired.cpp) `[eval_stats][TV-EVL-027][TST-EVL-020]` |
| <a id="tst-evl-026"></a>TST-EVL-026 | Unordered descriptions rejected, ordered estimates and limits, decisions and pairs after 20 shuffles, pooled quantiles, estimator forms and ranks, and descriptive rows against an independent [Python calculation](../../tools/python/ch11/ref_stat_rows.py) | Bitwise checked estimates, limits and correlation, exact decisions and quantiles | [test_rows.cpp](../../tests/unit/eval_stats/test_rows.cpp) `[eval_stats][rows]`, [test_estimators.cpp](../../tests/unit/eval_stats/test_estimators.cpp) `[eval_stats][TV-EVL-015]`, `[eval_stats][forms]`, `[eval_stats][quantile]` |
| <a id="tst-evl-027"></a>TST-EVL-027 | Wasted beam time and energy in [TV-EVL-003](#tv-evl-003) | Exact time, rel `1e-12` for energy | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[TV][EVL][evaluator][TST-EVL-004]` |
| <a id="tst-evl-028"></a>TST-EVL-028 | [REQ-EVL-028](#req-evl-028) summary definitions, target row size, quantile values, evaluation stream counts and job and track row counts | Exact | [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[EVL][evaluator]`, [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]`, [test_evaluator_paths.cpp](../../tests/unit/eval/test_evaluator_paths.cpp) `[EVL][summary]`, [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration]` |
| <a id="tst-evl-029"></a>TST-EVL-029 | [TV-EVL-021](#tv-evl-021) classifications and the evaluator's coverage and low-elevation counters in one run | Vector tolerances, exact counters | [test_lost.cpp](../../tests/unit/eval/test_lost.cpp) `[TV][EVL][lost]`, [test_evaluator.cpp](../../tests/unit/eval/test_evaluator.cpp) `[EVL][evaluator]` |

### 11.13.3 MATLAB oracle procedure

This section on external checks of assignment ([TV-EVL-017](#tv-evl-017), [TST-EVL-012](#tst-evl-012)) and GOSPA ([TV-EVL-013](#tv-evl-013), [TST-EVL-022](#tst-evl-022)) has no public text.

## 11.14 Unresolved items

The list of open review questions has no public text.
