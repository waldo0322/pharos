<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 08 Resource management and the beam timeline

Describes PHAROS v1.1.0.

The antenna can serve only one job at a time. Each job requests one *look*, a set of one or more transmit-and-receive intervals called *dwells*. Once a look starts, it occupies the antenna through the last dwell, so scheduling is non-preemptive.

A *track* estimates a target's position and motion. Initiating a track, confirming it and observing it again all take beam time. Search can compete for that time too.

A job's **release** is the earliest time it can compete for beam time, and its **deadline** is when the look should finish. At dispatch, only jobs that fit in the available time can start. Delaying a look changes when the radar observes the targets, which can change the measurements, the track estimate and the next request.

| To find | Section and [registry](../../registry/rrm.toml) item |
|---|---|
| Tasks, requests, job fields and state changes | [8.1](#81-concepts-and-terminology) and [8.2 MDL-RRM-JOB-v1](#mdl-rrm-job-v1) |
| When a job can start and what happens at each event | [8.3 MDL-RRM-TIMELINE-v1](#mdl-rrm-timeline-v1) |
| Where the beam points and which ranges the sensor examines | [8.3a MDL-RRM-POINTING-v1](#mdl-rrm-pointing-v1) |
| Which job starts and when to release its successor | [8.4 MDL-RRM-DISPATCH-v1](#mdl-rrm-dispatch-v1) and [8.5 MDL-RRM-OVERLOAD-v1](#mdl-rrm-overload-v1) |
| Policy interfaces, callbacks, admission, errors and access to simulated target states | [8.6 INF-PLUGINAPI-v1](#inf-pluginapi-v1) through [8.7](#87-truth-barrier-and-the-oracle-exception) |
| Search demand and the detection threshold | [8.8 MDL-RRM-SEARCH-v1](#mdl-rrm-search-v1) and [8.10 MDL-RRM-PFA-v1](#mdl-rrm-pfa-v1) |
| Missed detections and jobs for tentative tracks | [8.11 MDL-RRM-RELOOK-v1](#mdl-rrm-relook-v1) and [8.12 MDL-RRM-HOSTJOB-v1](#mdl-rrm-hostjob-v1) |
| Time charged for decisions and antenna use | [8.13 MDL-RRM-DECOVH-v1](#mdl-rrm-decovh-v1) and [8.15 EQ-08-038](#eq-08-038), [EQ-08-039](#eq-08-039) |
| Tests | [8.16](#816-tests), starting with the job checks in [TV-RRM-001](#tv-rrm-001) |

[CH03](03_execution_semantics.md#inf-eventq-v1) defines event order within a microsecond and [CH09](09_scheduling_algorithms.md) defines the supplied policies.

## 8.0 Notation

### 8.0.1 Common rules

Times and durations are integer microseconds (µs) unless stated otherwise. A missing time is `kNoTime` (−1). In formulas, the minimum of an empty set is $`+\infty`$. Compare tuples by the first unequal component.

Use [CH03 time arithmetic](03_execution_semantics.md#inf-time-v1) for costs and event times and [EQ-03-003](03_execution_semantics.md#eq-03-003) for conversion to seconds. A checked operation can stop the run with `E-RES` (`TIME_OVERFLOW`) even after request validation. The cost calculation reports `kNoTime` as the error time and release calculations report the processing time.

### 8.0.2 Main symbols

| Symbol | Meaning | Unit |
|---|---|---|
| $`\tau_i,\ J_{i,q}`$ | Task $`i`$ and its job with index $`q`$. Write $`J`$ for one job and omit $`i`$ when the task is clear. | — |
| $`t,\ T_{end}`$ | Current processing time and run end | µs |
| $`t_{d,J},\ k_J,\ k_{max}`$ | Duration of each dwell in job $`J`$, dwell count of the job (also $`k`$) and maximum count per look | µs, —, — |
| $`t_{\min},t_{\max}`$ | Shortest and longest dwell under the selected radar rule | µs |
| $`k^{decl}`$ | Declared dwell count of a track | — |
| $`t_{sw},\ C_J`$ | Beam-switch time and job execution time | µs |
| $`T,\ T_q,\ T_{min}`$ | Period supplied with a periodic request, relative deadline $`T_q=d_q-r_q`$ and minimum revisit interval for one track | µs |
| $`r^{req}_J,\ r_J,\ d_J`$ | Requested release, **release** after clamping and absolute deadline for completion | µs |
| $`\ell_J,\ x_J`$ | Inclusive latest start if supplied and exclusive expiry ($`+\infty`$ if absent) | µs |
| $`s_J,\ t_s,\ f_J,\ L_J`$ | Job start at dispatch, first dwell start, completion and signed lateness | µs |
| $`s^{prev}_i`$ | Most recent job start on track $`i`$, across initiation, confirmation and tracking | µs |
| $`\phi_s,\ T_f,\ n_s,\ T_s,\ D_s`$ | Search phase, frame length, cells per frame, spacing between initial cell releases and relative search deadline | µs, µs, —, µs, µs |
| $`B_s,\ P_s,\ b_m,\ \beta(t)`$ | Reserved block length, period, start of block $`m`$ and next start at or after $`t`$ within the run | µs |
| $`\rho_s,\ U_{nom},\ U,\ \hat U`$ | Nominal search share, live nominal utilization, utilization of a fixed task set and utilization estimated from declared costs and periods | — |
| $`\hat r,\ \hat B,\ \hat E,\ \hat{\dot r}`$ | Commanded gate-center range, bearing, elevation and range rate | m, rad, rad, m/s |
| $`e_b`$ | Elevation of the antenna face normal | rad |
| $`W,\ \eta_J`$ | Pending hold time and detection threshold for the job | µs, — |

By default, the [radar](06_radar_sensor_model.md#mdl-rad-dwell-v1) uses 1,000, 1,500 or 2,000 µs per dwell, depending on the predicted slant range of the track (`BY-RANGE`). The defaults also allow up to five dwells per look and require at least 100,000 µs between job starts on one track. PHAROS assumes zero beam switching time by default.

## 8.1 Concepts and terminology

### 8.1.1 Task kinds and jobs

A *task* groups jobs that serve the same purpose for one track or search cell. PHAROS identifies a task by `(kind, number)` [A] so each task has its own waiting job and release history (ADR-0081).

| Job kind | Task number | When the job is requested |
|---|---|---|
| `INIT` | Track ID | The first position report, or [cue](05_target_models.md#mdl-tgt-cue-v1), starts acquisition. Further initiation looks follow as needed. |
| `CONFIRM` | Track ID | If the confirmation rule needs more looks after acquisition, they follow until it confirms or ends the track. The default rule needs none. [Host timing](#eq-08-030) applies to `INIT` and `CONFIRM`. |
| `TRACK` | Track ID | Once the track enters service, the policy requests looks and decides [how to respond to a missed detection](#mdl-rrm-relook-v1). |
| `SEARCH` | Cell index from 0 through $`n_s-1`$ | For [scheduled search](#eq-08-024), PHAROS creates one job per cell at the first frame boundary and a successor on completion. |

A scheduled search job consumes beam time without making a measurement. [Reserved search](#eq-08-005) and [decision holds](#eq-08-031) occupy intervals directly and never enter the job queue.

<a id="eq-08-001"></a>
**EQ-08-001 Job execution time** [D]

```math
C_J=k_J t_{d,J}+t_{sw}.
```

Use the resolved count, the [duration per dwell](06_radar_sensor_model.md#eq-06-092) selected for this job and one switch. A `SEARCH` job uses one shortest dwell. The host sets the count for `INIT` and `CONFIRM`. The policy requests a count for `TRACK` within its permissions. No plug-in sets the duration.

**When the cost is fixed.** At job creation, resolve the effective release $`r_J`$ first. Under `BY-RANGE` with distinct limits, predict the track at $`\max(r_J,t)`$, where $`t`$ is the current time. Use its slant range to select a duration for the entire look. This calculation is separate from [pointing](#eq-08-008). It issues no warnings and increments no counters.

Repeat the selection only when an accepted `update_pending` changes the **effective** release. Changing only the count scales the dwell part of $`C_J`$. An update that changes only a deadline or latest start keeps the duration. So does an empty update or a release that clamps to the same value. Waiting, receiving another estimate and dispatching the job also leave it unchanged. Moving the release away and back, or canceling and requesting a new job, starts a new selection. A policy can [preview the cost](#look-preview) before acting.

### 8.1.2 Mapping to real-time scheduling

The table gives the quantity and rule behind each scheduling term. The [model guide](../model_guide.md#real-time-terms-in-radar-words) explains how these quantities affect tracking.

| Scheduling term | Quantity | Rule |
|---|---|---|
| Processor, task, job | Antenna, $`\tau_i`$, $`J_{i,q}`$ | [8.1.1](#811-task-kinds-and-jobs) |
| Execution time, start, completion | $`C_J,\ s_J,\ f_J`$ | [EQ-08-001](#eq-08-001), [EQ-08-003](#eq-08-003) |
| Release, absolute deadline | $`r_J,\ d_J`$ | [EQ-08-002](#eq-08-002), [periodic deadlines](#eq-08-014) |
| Start delay, response time, lateness | $`s_J-r_J,\ f_J-r_J,\ L_J=f_J-d_J`$ | [EQ-08-003](#eq-08-003), [records](#852-late-jobs-and-records) |
| Period, realized revisit interval | $`T`$, difference between successive starts on one track | [EQ-08-015](#eq-08-015), [EQ-08-020](#eq-08-020) |
| Non-preemptive blocking | Remaining time of a running job | [EQ-08-003](#eq-08-003), [bounds](#853-properties) |
| Fixed demand, live demand including search, recorded demand | $`U,\ U_{nom}`$, reconstructed steps | [EQ-08-023](#eq-08-023), [EQ-08-039](#eq-08-039), [CH11 EQ-11-032](11_evaluation_metrics.md#eq-11-032) |
| Search load | $`\rho_s`$ | [EQ-08-025](#eq-08-025) |
| Admission and shedding | Start or end service for a track | [L3](#admission-transitions) |

### 8.1.3 Components within radar control software

The **host** is the part of PHAROS that maintains the tracks, jobs and antenna timeline. It creates initiation, confirmation and scheduled search jobs. A **policy** consists of one or more **plug-ins** that the host calls at defined events through functions called *hooks*.

**Confirmation** means the track manager has decided that a tentative track qualifies for tracking. **Admission** puts the confirmed track into service. A track can wait for admission, and once admitted it still needs a request for its first tracking job.

Each plug-in owns one or more **layers** of scheduling decisions. L1 requests looks for admitted tracks, L2 chooses the next eligible job and L3 decides which confirmed tracks enter or leave service. [Section 8.6.1](#861-layers) gives the interfaces and the host's defaults when a layer has no owner.

## 8.2 Job model (MDL-RRM-JOB-v1)

<a id="mdl-rrm-job-v1"></a>
### MDL-RRM-JOB-v1 Job (look = dwell set) model, constraints, state machine and minimum-revisit clamp

A successful request creates **one job**, even when it specifies a period. The host keeps the job under the same ID for the run. A policy can change its timing or dwell count while it waits, so the job seen at dispatch can differ from the one first requested.

### 8.2.1 Fields

[`JobView`](../../include/pharos/plugin_api.hpp) gives a read-only copy. [Section 8.6.4](#track-visibility) describes the lookups and which track IDs they hide.

| Field | Type | Value in the plug-in view |
|---|---|---|
| `id` | `JobId` | Unsigned 64-bit creation number from 1, shared by all job kinds. The [event queue](03_execution_semantics.md#inf-eventq-v1) requires this ID to be below $`2^{48}`$. |
| `kind` | `JobKind` | `TRACK` (1), `INIT` (2), `CONFIRM` (3) or `SEARCH` (4). |
| `track` | `TrackId` | Unsigned 32-bit track ID for `TRACK`, zero for all other kinds. |
| `state` | `JobState` | `PENDING` (4), `RELEASED` (5), `RUNNING` (6), `DONE` (1), `DISCARDED` (2) or `CANCELLED` (3). |
| `mode` | `ReleaseMode` | `EXPLICIT` (0) specifies release and deadline. `PERIODIC` (1) asks the host to calculate them. Host-created jobs use `EXPLICIT`, including recurring search. |
| `request_us` | `Time` | Time of creation, unchanged by a revision. |
| `release_req_us`, `release_us` | `Time` | Current $`r^{req}_J`$ and $`r_J`$. An edit to the requested time replaces the former value. |
| `deadline_us` | `Time` | Current $`d_J`$, including any edit. |
| `clamped` | `bool` | True exactly when $`r_J>r^{req}_J`$. |
| `expiry_us`, `latest_start_us` | `Time` | $`x_J`$ and $`\ell_J`$. Each absent field is `kNoTime`. |
| `period_us` | `Time` | Original period of a `PERIODIC` request, otherwise `kNoTime`. A revision preserves this field even if it changes the deadline. |
| `fixed_start_us` | `Time` | Always `kNoTime` on the [selectable timeline](#835-planned-explicit-plans-not-offered-in-this-version). |
| `start_us`, `end_us` | `Time` | Both `kNoTime` until dispatch sets both $`s_J`$ and $`f_J`$. |
| `k`, `waveform` | `int8_t` | Resolved dwell count and the [configured waveform ID](06_radar_sensor_model.md#mdl-rad-waveform-v1), 8. |
| `exec_us` | `Time` | $`C_J`$ from [EQ-08-001](#eq-08-001), using the current count and selected duration. |
| `weight` | `double` | `track_class.<class>.weight` for a job on a track, `search.weight` for a search job. Both range over $`(0,100]`$ and default to 1.0. |
| `search_cell` | `int32_t` | Zero-based cell index for `SEARCH`, −1 otherwise. |
| `version` | `uint32_t` | Zero at creation. Each revision increments it by one, with unsigned 32-bit wraparound. |

The host retains the track ID of `INIT` and `CONFIRM` jobs, a separate copy of the original deadline and, under `REQUEST-TIME`, the [stored aim](#eq-08-010). `JobView` omits these details.

### 8.2.2 Creation constraints

Use [`LookRequest`](../../include/pharos/plugin_api.hpp) for an L1 request. Its default mode is `PERIODIC`. The host checks the following conditions in order, stopping at the first failure. A refused request that returns to the caller carries the indicated [`ApiStatus`](#864-types-and-c-declarations) and job ID zero. The [error rules](#86b-errors) determine what happens to the run.

| Order | Check or calculation | Status on failure |
|---|---|---|
| 1 | In `PolicyContext`, require ownership of L1. The separate layer API exposes `request_look` through L1. | `ERR_FORBIDDEN_FOR_LAYER` |
| 2 | For a nonzero `track`, reject a confirmed track still waiting for [admission](#admission-transitions), whether its decision is deferred or it is the current offer and not yet admitted. | `ERR_NOT_ADMITTED` |
| 3 | Require a live track visible to L1. This excludes ID zero. | `ERR_NO_TRACK` |
| 4 · <a id="j2"></a>J2 | Require that the task has no unstarted job. Both `PENDING` and `RELEASED` count. | `ERR_PENDING_EXISTS` |
| 5 | Require the mode `EXPLICIT` or `PERIODIC`. For `PERIODIC`, require `release_us` and `deadline_us` equal to `kNoTime`. For `EXPLICIT`, require `period_us` equal to `kNoTime`. | `ERR_OUT_OF_RANGE` |
| 6 · <a id="j1"></a>J1 | Require $`0\le k\le k_{max}`$ on input. Zero selects the track's declared count $`k^{decl}`$. The configured declaration ensures $`1\le k_J\le k_{max}`$ after resolution. | `ERR_OUT_OF_RANGE` |
| 7 | If `radar_control.policy_may_change` omits `K`, require zero or $`k^{decl}`$ on input. | `ERR_NOT_PERMITTED` |
| 8 · <a id="j4"></a>J4 | For an explicit request, require $`0\le r^{req}_J\le d_J\lt 2^{62}`$. | `ERR_OUT_OF_RANGE` |
| 8 · <a id="j5"></a>J5 | For a periodic request, require $`T_{min}\le T\le 3{,}600{,}000{,}000`$ µs. | `ERR_OUT_OF_RANGE` |
| 9 · <a id="j6"></a>J6 | For a periodic request, reject a [predecessor](#851-release-rules) that is still `RUNNING`. An explicit request can create a separate successor while a look runs. | `ERR_ALREADY_STARTED` |
| 10 · <a id="j7"></a>J7 | For a latest start other than `kNoTime`, require $`0\le\ell_J\le 2^{62}-2`$ so the next microsecond exists. | `ERR_OUT_OF_RANGE` |
| 11 · <a id="j3"></a>J3 | Preview the request. For `PERIODIC`, resolve the requested release and deadline by [Algorithm 8.2](#alg-8-2). For either mode, compute expiry from the latest start if supplied, then [clamp the release](#eq-08-002) to enforce spacing between starts. | Checked [time arithmetic](#801-common-rules) |
| 12 | For a supplied latest start require $`\ell_J\ge\max(r_J,t)`$. Then require $`x_J>\max(r_J,t)`$ if there is an expiry. | `ERR_OUT_OF_RANGE` |

**Expiry** is the first instant when a waiting job can no longer start. In either request mode, a policy that supplies `latest_start_us` sets $`x_J=\ell_J+1`$ µs. Without this limit the job has no expiry. Host-created jobs never expire.

**Configured counts.** S2 checks the dwell count of each used class, the count in every active EDF band and `track_mgmt.init_dwells` for [host jobs](#mdl-rrm-hostjob-v1) against $`k_{max}`$. Exceeding the limit gives `E-CFG` (`CFG_CROSS_KEY`). The [threshold lookup](#mdl-rrm-pfa-v1) checks the count again at dispatch.

### 8.2.3 Minimum-revisit clamp

The minimum revisit interval separates **starts on one track**. A start in the acquisition stage can therefore constrain the first tracking job even though the jobs belong to different tasks.

<a id="eq-08-002"></a>
**EQ-08-002 Release after the minimum-revisit clamp** [A] to keep successive looks at one track far enough apart across task changes (ADR-0081)

```math
r_J =
\begin{cases}
\max(r^{req}_J,s^{prev}_i+T_{min}) & \text{if track } i \text{ has a previous start},\\
r^{req}_J & \text{otherwise}.
\end{cases}
```

Use the most recent dispatch time $`s^{prev}_i`$ of an `INIT`, `CONFIRM` or `TRACK` job on the track, including a running job. An unstarted job contributes no start. Search takes the second branch.

Clamping leaves $`d_J`$ unchanged. The resulting release can exceed the deadline if the expiry test still passes. A past release stays in the job record, while the release event is queued at $`\max(t,r_J)`$.

The default interval is based on the 0.1 s between dwell sets in [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1, and the 100 ms between illuminations of the same target in [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 191–192 [P].

### 8.2.4 State machine

A job is *unstarted* while `PENDING` or `RELEASED`. The *ready set* consists of the `RELEASED` jobs. Maintain the unstarted and ready sets in job ID order and allow at most one unstarted job for each task. The initial end cause is `NONE` (0).

| State before | Event or action | Condition | State after | Side effect |
|---|---|---|---|---|
| No job | Creation | Request accepted | `PENDING` | Queue release and any expiry. |
| Any or absent | Release or expiry | ID missing, version unequal or state outside the corresponding row below | Unchanged | Ignore the stale item, with no record or control wakeup. |
| `PENDING` | `JOB_RELEASE` | Current version | `RELEASED` | Enter the ready set and record release. |
| `PENDING` | Revision | Any revised release | `PENDING` | Queue a replacement release, even if due at this instant. |
| `RELEASED` | Revision | $`r_J>t`$ | `PENDING` | Leave the ready set and queue a replacement release. |
| `RELEASED` | Revision | $`r_J\le t`$ | `RELEASED` | Stay ready without another release event. |
| `RELEASED` | Dispatch | Selected from the [eligible set](#eq-08-004) | `RUNNING` | Set both execution times and update the applicable start histories. |
| `RUNNING` | `LOOK_END` | Active job at its completion time | `DONE` | Free the antenna and record completion. |
| Either unstarted state | `JOB_EXPIRE` | Current version | `DISCARDED` | Set cause `EXPIRY` (1) and initiate [discard processing](#alg-8-13). |
| Either unstarted state | Cancellation | Policy cancellation or track termination before scenario close | `CANCELLED` | Set cause `PLUGIN` (2) or `TRACK_END` (3). No discard hook follows. |
| Either unstarted state | `SCENARIO_END` | Still unstarted | Unchanged | Record `JOB_UNSERVED` in increasing job ID order with the current state and record cause `SCENARIO_END` (4). |

A *revision* is an accepted `update_pending`. All three revision rows use the [same version and expiry procedure](#alg-8-14).

While a look runs on a visible track, `drop` returns `ERR_ALREADY_STARTED` and the track manager skips that track on a tick (`TM_TICK`).

`DONE`, `DISCARDED` and `CANCELLED` are terminal. Each terminal transition and each unserved job produces one [job record](#852-late-jobs-and-records).

### 8.2.5 Parameters

The [radar settings](#802-main-symbols) supply the timing and dwell limit. Each class has a default count. The policy can override it per tracking look unless the scenario withholds `K`.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_class.<class>.dwells` | $`k^{decl}`$ | Dwells per tracking look when the policy requests `k = 0` | — | `int64` | 1 | [1, 5] | Use one dwell as the minimum observation (ADR-0081) | [A] | `EXPERIMENT` |
| `radar_control.policy_may_change` | — | Actions the scenario allows for the policy | — | `array<enum{K, SHED, REJECT}>` | [K, SHED, REJECT] | — | Allow a scenario to restrict policy actions (ADR-0088) | [A] | `EXPERIMENT` |

[Section 8.6.3](#863-prohibited-actions-and-policy_may_change) defines the permissions.

**Record of MDL-RRM-JOB-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR` (default, only variant) groups a dwell set into one job [A] to schedule the whole observation together. |
| Domain and errors | [Request checks](#822-creation-constraints) return action statuses. A failed [insertion invariant](#alg-8-1) gives `E-RES` (`INTERNAL`). |
| Deviations | PRM-604 measures spacing from start to start. PRM-801 exempts search because search jobs have no associated track. |
| Code | [job.cpp](../../src/control/rrm/job.cpp), [job_table.cpp](../../src/control/rrm/job_table.cpp) |
| Tests | [TV-RRM-001](#tv-rrm-001), [TV-RRM-002](#tv-rrm-002), [TV-RRM-019](#tv-rrm-019), [TST-RRM-001](#tst-rrm-001), [TST-RRM-002](#tst-rrm-002), [TST-RRM-003](#tst-rrm-003) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 5-1. [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 191–192. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-001"></a>REQ-RRM-001 | Look starts on the same track shall differ by at least the configured $`T_{min}`$. | At 100,000 µs, exact release, event time and clamp flag in five cases. Minimum gap 100,000 µs among adjacent looks on the same track in each application case. | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` [TV-RRM-001](#tv-rrm-001) and [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]` for `SCN-BLAIR-T1` and `SCN-ARC-SINGLE`. |
| <a id="req-rrm-002"></a>REQ-RRM-002 | After the role, admission and visibility checks the host shall refuse a second unstarted tracking job for the same track. | `ERR_PENDING_EXISTS` even with an invalid dwell count. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) and [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm][TST-RRM-002]` |
| <a id="req-rrm-003"></a>REQ-RRM-003 | At [J1](#j1) the host shall reject a negative count or one above $`k_{max}`$ with `ERR_OUT_OF_RANGE` and resolve zero to the declared count. | At limit 5, refuse −1, 6 and 7. Accept zero on an otherwise valid request. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) and [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm][TST-RRM-002]` check the statuses. |
| <a id="req-rrm-004"></a>REQ-RRM-004 | Job state and fields shall change only through the [state table](#824-state-machine) and its procedures. | Two revisions give versions 1 and 2 and releases at 0 and 20,000 µs only. With just a running job, update, cancellation and periodic request return `ERR_ALREADY_STARTED`. | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` checks these transitions and refusals. |
| <a id="req-rrm-038"></a>REQ-RRM-038 | The host shall set `radar.waveform.id` in every job and every dwell command. | ID 8 in the tracking job, commands and radar view, and in the populated waveform cells for all four job kinds. | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` [TV-RRM-019](#tv-rrm-019) checks tracking. [test_rows.cpp](../../tests/unit/rrm/test_rows.cpp) `[rrm][rows]` checks in-memory rows. |

## 8.3 Beam-timeline semantics (MDL-RRM-TIMELINE-v1)

<a id="mdl-rrm-timeline-v1"></a>
### MDL-RRM-TIMELINE-v1 Single-beam non-preemptive timeline, preemption unit and beam-switching time

The timeline assigns beam time to looks, decision holds and reserved search blocks. A look must fit in one uninterrupted interval. The host tests that fit before asking a dispatcher to choose a job.

### 8.3.1 Beam state and occupied intervals

The antenna starts `FREE` at time zero. A busy interval includes its start and excludes its end, so an interval ending at $`t`$ leaves the antenna available for another start at $`t`$. The busy end $`u(t)`$ returned by `busy_until_us()` is the end of the interval while busy and the current time while free.

<a id="eq-08-003"></a>
**EQ-08-003 Look interval and dwell starts** [D]

```math
[s_J,f_J),\qquad f_J=s_J+C_J,\qquad
t_s=s_J+t_{sw},\qquad
t^{dw}_{J,h}=t_s+h\,t_{d,J},\quad h=0,\ldots,k_J-1.
```

Here $`h`$ indexes consecutive dwells in the look. The sensor uses $`t_s`$ in [EQ-06-012](06_radar_sensor_model.md#eq-06-012) and the individual dwell starts in [EQ-06-013](06_radar_sensor_model.md#eq-06-013). Dispatch reserves the entire cost from [EQ-08-001](#eq-08-001).

| `BeamState` | Occupied interval | What ends it |
|---|---|---|
| `LOOK` (1) | $`[s_J,f_J)`$, including a search look | `LOOK_END` |
| `OVERHEAD` (2) | $`[t,t+w)`$ for one segment of duration $`w`$ under `HOLD-DECLARED` | `OVERHEAD_END` |
| `RESERVED` (3) | $`[b_m,b_m+B_s)`$ for block $`m`$ | `RESERVED_BLOCK_END` |
| `FREE` (0) | No occupied interval | A look, hold or block starts. |

A hold or block may extend past $`T_{end}`$. Its recorded end is the full end time. [Accounting](#eq-08-038) includes only the part through run end.

### 8.3.2 Reserved blocks

With `RESERVED` search, the host sets aside $`B_s`$ µs every $`P_s`$ µs starting at phase $`\phi_s`$. [Section 8.8.4](#884-parameters) gives the search settings.

<a id="eq-08-005"></a>
**EQ-08-005 Reserved search intervals** [A] to give search fixed access to the antenna

```math
b_m=\phi_s+mP_s,\qquad [b_m,b_m+B_s),\qquad
m=0,1,\ldots,\quad b_m\lt T_{end}.
```

The phase is nonnegative and $`0\lt B_s\lt P_s`$. Both lengths are multiples of the shortest dwell $`t_{\min}`$ ([8.16.3](#8163-e-cfg-combinations)).

<a id="eq-08-006"></a>
**EQ-08-006 Next block start for dispatch** [D]

```math
\beta(t)=\min\{b_m:t\le b_m\lt T_{end}\}.
```

If search is not reserved, return $`+\infty`$. Otherwise use $`m=0`$ through $`t=\phi_s`$. For $`t>\phi_s`$, divide $`t-\phi_s`$ by $`P_s`$ and add one to the integer quotient for a nonzero remainder. Compute $`mP_s`$ and then $`b_m`$ with checked arithmetic **before** comparing with $`T_{end}`$. Return $`b_m`$ if it precedes run end and $`+\infty`$ otherwise.

The policy query `next_block_start_us()` returns the nominal $`b_m`$ without the run-end test, or `kNoTime` outside `RESERVED`.

### 8.3.3 Start eligibility

When the antenna is free, a pending decision hold takes precedence. Otherwise dispatch forms the eligible set $`\mathcal E(t)`$ from the ready set.

<a id="eq-08-004"></a>
**EQ-08-004 Start eligibility** [A] to keep each complete look within the available interval (ADR-0082)

```math
\begin{aligned}
J\in\mathcal E(t)\ \iff & (1)\ J.\mathrm{state}=\mathrm{RELEASED}\\
 {}\land{} & (2)\ t\ge r_J\\
 {}\land{} & (3)\ t\lt x_J\\
 {}\land{} & (4)\ t+C_J\le T_{end}\\
 {}\land{} & (5)\ t+C_J\le\beta(t).
\end{aligned}
```

Stop at the first failed test. Skip the expiry comparison if `expiry_us` is `kNoTime`. After (3) passes, compute the checked sum $`t+C_J`$, once for (4) and (5). Evaluate [EQ-08-006](#eq-08-006) only after (4) succeeds. Finishing exactly at either boundary is allowed. Passing the deadline alone does not affect eligibility.

For example, suppose the antenna is free at 8,000 µs, the next block starts at 10,000 µs and the run ends at 20,000 µs. Two jobs released at 8,000 µs have no expiry. With 1 ms dwells and zero switching time, a two-dwell job fits exactly, while a three-dwell job stays ready for a later dispatch [D].

A valid search grid does not guarantee service. For example, 2 ms blocks every 3 ms leave 1 ms gaps. Even a single 1.5 ms dwell cannot fit in any gap. If the blocks start at zero and continue throughout the run, such a job can remain unserved.

### 8.3.4 Invariants

These conditions apply to normal execution. A *control instant* is one at which the [engine](03_execution_semantics.md#inf-eventq-v1) reaches dispatch with its control flag set.

| ID | Invariant | Enforcement |
|---|---|---|
| <a id="i1"></a>I1 | Look, hold and reserved intervals are disjoint. | Ignore empty intervals. Appending a positive interval that starts before the last interval ends stops the run with `E-RES` (`INTERNAL`) at the offending start. |
| <a id="i2"></a>I2 | Consecutive starts on a track are at least $`T_{min}`$ apart. | [EQ-08-002](#eq-08-002) |
| <a id="i3"></a>I3 | Each executed look has $`1\le k_J\le k_{max}`$. | [J1](#j1), [configured counts](#822-creation-constraints) and [threshold lookup at dispatch](#mdl-rrm-pfa-v1) |
| <a id="i4"></a>I4 | Only unstarted jobs can be revised or canceled. | [State table](#824-state-machine) |
| <a id="i5"></a>I5 | At most one job per task is unstarted. | [J2](#j2) |
| <a id="i6"></a>I6 | Each look ends by $`T_{end}`$. | [EQ-08-004](#eq-08-004) (4) |
| <a id="i7"></a>I7 | At a control instant with a free antenna and eligible work, a hold or one look starts. | [Algorithm 8.4](#alg-8-4) |
| <a id="i8"></a>I8 | Within a look with commands, only `key.idx` and `key.start_us` vary. | [Dwell-command fields](#83a3-remaining-dwell-command-fields) |
| <a id="i9"></a>I9 | Busy time by activity plus idle time equals elapsed time. | [EQ-08-038](#eq-08-038) |
| <a id="i10"></a>I10 | $`r_J\ge r^{req}_J`$. | [EQ-08-002](#eq-08-002) |

<a id="835-planned-explicit-plans-api-11"></a>
### 8.3.5 `PLANNED` explicit plans (not offered in this version)

<a id="eq-08-007"></a><a id="req-rrm-008"></a>
Configured runs with API 1.1 exclude explicit plans (`MDL-RRM-TIMELINE-v1:PLANNED`, EQ-08-007 and REQ-RRM-008). Configuration rejects the variant with `E-CFG` (`CFG_MODEL_ID`) and `submit_plan` returns `ERR_FORBIDDEN_FOR_LAYER`. The unit tests [TV-RRM-010](#tv-rrm-010) and [TST-RRM-006](#tst-rrm-006) exercise the plan code separately.

### 8.3.6 Timeline engine procedures

Each procedure runs to completion before the [event queue](03_execution_semantics.md#inf-eventq-v1) supplies the next item. [CH03 3.2.2](03_execution_semantics.md#322-queued-events) defines the entity number, payload words and version of a queue item. Unspecified words and versions are zero.

<a id="alg-8-1"></a>
**Algorithm 8.1 REQUEST**

1. For L1, apply [8.2.2](#822-creation-constraints). Resolve the dwell count, then the class weight. A host request enters with the values supplied by the [host look](#eq-08-030) or [search](#eq-08-024) rule.
2. Assign the next ID. Set kind, track, task number, `PENDING`, mode, request time $`t`$ and requested release. Compute the release by [EQ-08-002](#eq-08-002). An expiry at or before $`\max(t,r_J)`$ here is `E-RES` (`INTERNAL`).
3. Set the original and current deadlines to $`d_J`$. Copy expiry, latest start, period, count and configured waveform. Select and store the job's dwell length and compute [EQ-08-001](#eq-08-001). Then set weight, cell, clamp flag and version zero.
4. Check the next sequential ID, `PENDING` state and absence of an unstarted job for this task, in that order. Failure gives `E-RES` (`INTERNAL`). Insert the record, update the [job sets](#824-state-machine) and count the request toward any applicable [`next_*` fields](#852-late-jobs-and-records).
5. For a job on a track under `REQUEST-TIME`, compute and store the [aim](#eq-08-010). If the release was clamped, emit `CLAMP_MIN_REVISIT` and immediately notify the evaluator.
6. Queue `JOB_RELEASE` at $`\max(t,r_J)`$, then `JOB_EXPIRE` at $`x_J`$ if set. On both items use the job ID as entity and `a`, and the job version as `version`. Emit `JOB_REQUEST`. Return the job ID, with `OK` for L1.

<a id="alg-8-3"></a>
**Algorithm 8.3 ON_JOB_RELEASE**

For `JOB_RELEASE`, find the job by `a`. Return on the [stale conditions](#824-state-machine). Otherwise set `RELEASED`, insert the ID in the ready set and emit `JOB_RELEASE`.

<a id="alg-8-13"></a>
**Algorithm 8.13 ON_JOB_EXPIRE**

1. For `JOB_EXPIRE`, find the job by `a` and return if the item is [stale](#824-state-machine).
2. Set `DISCARDED`, then cause `EXPIRY`. Emit `JOB_DISCARD` and the [terminal job record](#852-late-jobs-and-records).
3. Queue `HOOK_JOB_DISCARDED` at $`t`$ for [delivery](#alg-8-12) with the track ID as entity.

<a id="alg-8-14"></a>
**Algorithm 8.14 REVISE**

Increment `version` even if the values are unchanged. Apply the appropriate [revision row](#824-state-machine). For a resulting `PENDING` job, queue release at $`\max(t,r_J)`$. For either resulting state, queue expiry if set. Use the item layout of [Algorithm 8.1](#alg-8-1) with the incremented version. Leave earlier items in the queue.

<a id="alg-8-17"></a>
**Algorithm 8.17 UPDATE_PENDING**

1. For both update and cancellation, require L1 ownership in `PolicyContext`, then L1 visibility. Fail with `ERR_FORBIDDEN_FOR_LAYER` or `ERR_NO_TRACK`, respectively. Find the unstarted `TRACK` job. If none exists, return `ERR_ALREADY_STARTED` if a look on this track is running, else `ERR_NO_PENDING`. If a waiting successor exists, act on that successor.
2. On update check a supplied `k` as in steps 6 and 7 of [8.2.2](#822-creation-constraints). Use the current values for omitted fields. If either release or deadline is supplied, apply [J4](#j4) to the resulting requested release and deadline in **either** mode.
3. Apply [J7](#j7)'s input range to a supplied latest start. Omitting it retains the current bound. Supplying −1 fails, so an update cannot clear it. Preview the resolved count, deadline, requested release and latest start. Clamp the release, then recompute expiry from the resulting latest start. Apply [step 12](#822-creation-constraints), checking the latest start itself only if supplied. Timing violations return `ERR_OUT_OF_RANGE`.
4. On success, apply a supplied count. Apply any deadline, requested release and latest start in that order. Recalculate release and the clamp flag. If the effective release changes, select the dwell length again. Compute [EQ-08-001](#eq-08-001) with the resulting count and duration. If clamped, emit the clamp record and notify the evaluator even when the release did not change.
5. Recompute expiry. Refresh the stored aim under `REQUEST-TIME`, run [Algorithm 8.14](#alg-8-14), emit `JOB_UPDATE` and return `OK`. The request time, original deadline, mode and period stay fixed.

<a id="alg-8-18"></a>
**Algorithm 8.18 CANCEL**

For `cancel_pending`, apply step 1 of [Algorithm 8.17](#alg-8-17). Use cause `PLUGIN`. For track termination outside scenario close, gather the unstarted jobs of all three associated kinds and cancel them in increasing ID order with cause `TRACK_END`.

For each such job set `CANCELLED`, set its cause, emit `JOB_CANCEL` and write its job record. The policy action returns `OK`.

<a id="alg-8-4"></a>
**Algorithm 8.4 DISPATCH**

The engine calls dispatch after the queue has drained at a [control instant](#834-invariants). The result determines whether the engine can try again at the same time.

| Order | Condition and action | Result |
|---|---|---|
| 1 | If the antenna is busy, preserve the current look and return immediately. | `BEAM_BUSY` |
| 2 | If $`W>0`$, compute and deduct the segment $`w`$ by [EQ-08-031](#eq-08-031) and run [Algorithm 8.8](#alg-8-8). Otherwise continue to step 3. | `STARTED` if $`W>0`$ on entry |
| 3 | Traverse the ready IDs in increasing order, retaining the jobs that pass [EQ-08-004](#eq-08-004). Return here if the set is empty. | `NOT_STARTED` |
| 4 | [Select one job](#mdl-rrm-dispatch-v1), even for a singleton, and run [Algorithm 8.5](#alg-8-5). | `STARTED` |

On `BEAM_BUSY` the instant ends. On `STARTED` the engine resumes queue processing at $`t`$. Only `NOT_STARTED` can trigger `on_beam_idle`.

The **idle flag** allows one notification per uninterrupted idle interval. It starts clear. On `NOT_STARTED`, end the instant if the flag is already set. Otherwise set it, even if the [recipient list](#86a2-hooks-and-timing) is empty. With no recipients, end the instant. With recipients, call them and return to the queue at $`t`$ for another dispatch attempt, even if the hooks queued nothing. Starting a look, hold segment or reserved block clears the flag.

<a id="alg-8-5"></a>
**Algorithm 8.5 START_LOOK**

1. Mark the chosen job `RUNNING`, set $`s_J=t`$ and compute $`f_J`$ by [EQ-08-003](#eq-08-003). Store the running ID. For a track, save its previous start, replace it with $`t`$ in the track history and increment the look count. For `INIT` and `CONFIRM` also set the last host start to $`t`$.
2. Compute $`t_s`$. Record the job ID, kind, track, start $`s_J`$, first dwell start $`t_s`$, dwell count, duration per dwell and waveform ID for each dwell. Initialize the threshold to a quiet NaN and store the combining rule.
3. For a job on a track, obtain the [threshold](#eq-08-028), populate each [dwell command](#83a3-remaining-dwell-command-fields) and fill the pointing fields. Save the first command's aim. Notify the evaluator with track ID, **dispatch time**, duration per dwell, the [prediction for the first dwell](#eq-08-008) and the command's range and two angles. Search skips this step.
4. Emit `LOOK_START`. If there are commands, retain them in dwell order and queue `DWELL_START` for each $`h`$ at $`t^{dw}_{J,h}`$ with entity and `a` both equal to $`h`$.
5. Queue `LOOK_END` at $`f_J`$ with the track ID as entity, or the job ID for search. Put the job ID in `a` and $`t_s`$ in `b`. Account for $`[t,t_s)`$ under switching and $`[t_s,f_J)`$ under the job kind. Set `LOOK`, busy until $`f_J`$, and clear the idle flag.
6. For a look with commands, the run context calls [`begin_look`](06_radar_sensor_model.md#6132-interface) before the next event. It supplies the first dwell start, count, selected duration and target of the track's cue. The dispatcher supplies no target identity. At each `DWELL_START`, require a started look and an index within its retained commands, else stop with `E-RES` (`INTERNAL`). Record the dwell before passing that command to the [sensor](06_radar_sensor_model.md#6131-boundary-types).

<a id="alg-8-6"></a>
**Algorithm 8.6 ON_LOOK_END**

1. Require the active look to match the job ID in `a`. Then require that the job exists, is `RUNNING` and has `end_us` equal to $`t`$. Either failure gives `E-RES` (`INTERNAL`).
2. Set `FREE`, set the busy end to $`t`$, clear the running ID and set `DONE`. Emit `LOOK_END`, write the [job record](#852-late-jobs-and-records), then emit `DEADLINE_MISS` only for positive lateness.
3. For `SEARCH`, create the cell's successor by [Algorithm 8.7](#alg-8-7).

[CH03 3.4](03_execution_semantics.md#34-one-closed-loop-cycle) gives the order of the sensor return, tracking and [completion hooks](#86a2-hooks-and-timing). The policy decides [whether to request another look after a missed detection on a `TRACK` job](#mdl-rrm-relook-v1).

<a id="alg-8-8"></a>
**Algorithm 8.8 START_STOP**

For a positive hold segment compute its end $`t+w`$. Set `OVERHEAD`, clear the idle flag and emit `STOP_START`. Append the `DECISION` stop to the stop list, write the timeline stop and notify the evaluator. Charge the interval to decision holds, queue `OVERHEAD_END` at its end with entity zero and the stop kind in `a`, then set the busy end.

<a id="alg-8-9"></a>
**Algorithm 8.9 ON_OVERHEAD_END**

Set `FREE`, set the busy end to $`t`$ and emit `STOP_END` for the kind in `a`.

<a id="alg-8-10"></a>
**Algorithm 8.10 ON_RESERVED_BLOCK_START**

1. Queue the first `RESERVED_BLOCK_START` at initialization only if $`\phi_s\lt T_{end}`$ under `RESERVED`. Block items use entity zero and block index $`m`$ in `a`. On delivery recompute $`b_m`$ by [EQ-08-005](#eq-08-005). Require `FREE` and $`t=b_m`$, else stop with `E-RES` (`INTERNAL`) before recording the block.
2. Compute $`b_m+B_s`$. Set `RESERVED`, clear the idle flag, emit `BLOCK_START`, write the timeline block and notify the evaluator. Charge the interval to reserved search and set the busy end.
3. Queue `RESERVED_BLOCK_END` at the full end time. Then compute $`b_m+P_s`$ and queue the start of block $`m+1`$ only if this sum precedes $`T_{end}`$.

<a id="alg-8-11"></a>
**Algorithm 8.11 ON_RESERVED_BLOCK_END**

Set `FREE`, set the busy end to $`t`$ and emit `BLOCK_END` for the block in `a`.

### 8.3.7 Parameters

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.beam_switch_us` | $`t_{sw}`$ | Time before the first dwell | µs | `int64` | 0 | [0, 10000] | Keep the default cost equal to the dwell total (ADR-0081) | [A] | `REFERENCE` |

**Record of MDL-RRM-TIMELINE-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `WORK-CONSERVING` (default) gives the next free interval to a pending hold or eligible job [A] to avoid deliberate idle time (ADR-0082). [8.3.5](#835-planned-explicit-plans-not-offered-in-this-version) covers explicit plans. |
| Domain and errors | [I1](#i1), [block start](#alg-8-10) and [completion](#alg-8-6) give the runtime consistency checks (`E-RES`, `INTERNAL`). |
| Deviations | PRM-606 places dwells consecutively. PRM-802 identifies the switch-time setting. |
| Code | [timeline.cpp](../../src/control/rrm/timeline.cpp), [dispatcher.cpp](../../src/control/rrm/dispatcher.cpp) |
| Tests | [TV-RRM-003](#tv-rrm-003), [TV-RRM-004](#tv-rrm-004), [TV-RRM-005](#tv-rrm-005), [TV-RRM-016](#tv-rrm-016), [TV-RRM-017](#tv-rrm-017), [TST-RRM-004](#tst-rrm-004), [TST-RRM-005](#tst-rrm-005) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 5-1. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-005"></a>REQ-RRM-005 | Look intervals, hold segments and reserved blocks shall not overlap. | Zero overlap in the four-look sequence and the split hold around a 1,000 µs block. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` checks look endpoints. [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` checks stop intervals, block starts and occupancy. |
| <a id="req-rrm-006"></a>REQ-RRM-006 | At a free dispatch with eligible work the host shall start one look unless it starts a pending decision hold. | Exact starts at 0, 5,000, 6,000 and 7,000 µs in [TV-RRM-003](#tv-rrm-003). With a 12,000 µs hold, the second job starts at 13,000 µs in [TV-RRM-005](#tv-rrm-005). | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) and [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="req-rrm-007"></a>REQ-RRM-007 | A look shall start only if it can finish by the next reserved block. | In the 17-track case of [TV-RRM-004](#tv-rrm-004), starts every 10,000 µs from 1,000 µs. In [TV-RRM-017](#tv-rrm-017), job 19 starts at 105,998 µs and finishes 998 µs late. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv][TST-RRM-005]` |

## 8.3a Pointing calculation (MDL-RRM-POINTING-v1)

<a id="mdl-rrm-pointing-v1"></a>
### MDL-RRM-POINTING-v1 Beam pointing and gate-center calculation

For `INIT`, `CONFIRM` and `TRACK`, the host points the beam at the predicted track position and centers the range gate there. It holds the direction, gate center and predicted range rate fixed across the look. `SEARCH` needs no pointing.

### 8.3a.1 Pointing prediction

The prediction time $`t_p`$ is the instant the command aims for. The variant determines both this instant and which estimate of the track is available. Call `predict_state(track, t_p)` on that estimate without updating it. Use [CH07 EQ-07-038](07_tracker_track_management.md#eq-07-038) during acquisition and the combined prediction of [CH07 EQ-07-027](07_tracker_track_management.md#eq-07-027) once the multiple-model filter is ready.

<a id="eq-08-008"></a>
**EQ-08-008 Prediction for the first dwell and conversion to a command** [D] for the conversion, [A] for the prediction time to account for waiting (ADR-0043)

```math
\begin{aligned}
t_p^{\mathrm{LOOK\text{-}START}} &= t_s=s_J+t_{sw},\\
(\hat r,B_p,E_p)&=g_{BE}\big(\mathbf p^-(t_p)\big),&
\hat{\dot r}&=\frac{\mathbf p^-(t_p)\cdot\mathbf v^-(t_p)}
{\lVert\mathbf p^-(t_p)\rVert}.
\end{aligned}
```

For either variant, $`\mathbf p^-`$ and $`\mathbf v^-`$ are predicted east, north and up components in m and m/s. At or above the near-site cutoff, `enu_to_rbe` implements $`g_{BE}`$ in [EQ-04-009](04_coordinates_earth.md#eq-04-009), giving slant range and the predicted bearing and elevation $`B_p,E_p`$. Then `range_rate` computes the radial component of velocity in [EQ-04-033](04_coordinates_earth.md#eq-04-033).

<a id="eq-08-010"></a>
**EQ-08-010 Prediction time for a stored command** [A] to avoid predicting back to a release in the past (ADR-0043)

```math
t_p^{\mathrm{REQUEST\text{-}TIME}}=\max(r_J,t_q).
```

`LOOK-START` uses the estimate available at dispatch. `REQUEST-TIME` computes and stores the command when the host accepts the job. Here $`t_q`$ is the time of acceptance or the latest revision. Recompute the stored command on a successful pending update. A delay at dispatch leaves it unchanged.

**Checks before conversion.** When computing an aim, check the prediction status first. If it differs from `OK`, stop with `E-RES` (`INTERNAL`) at the calculation time. Otherwise for position $`(x,y,z)`$ evaluate `sqrt((x*x + y*y) + z*z)`. A NaN range fails the less-than comparison below and reaches the transform, which raises `E-NUM` (`GEO_R_MIN`).

For range **strictly below 1 m**, bypass the transform and clipping. Use the face normal $`(\hat B,\hat E)=(0,e_b)`$, a 1 m gate center and zero range rate [A] so an estimate at the site still gives a valid command (ADR-0043). Record `W-POINTRMIN` with $`t_p`$ in `i1` after the final angle check. At exactly 1 m use [EQ-08-008](#eq-08-008).

### 8.3a.2 Clipping to the FOV

Limit each angle separately to the angular field of view (FOV). Let $`F(B,E)`$ be `fov_angle_inside` from [EQ-04-036](04_coordinates_earth.md#eq-04-036). Test each angle with the other on the face normal, so a failure on one axis cannot change the other.

<a id="eq-08-011"></a>
**EQ-08-011 Commanded angles** [D]

```math
\begin{aligned}
\hat B &=
\begin{cases}
 B_p & F(B_p,e_b),\\
 \mathrm{copysign}(B_{\max},B_p) & \text{otherwise},
\end{cases}\\
\hat E &=
\begin{cases}
 E_p & F(0,E_p),\\
 e_b+\mathrm{copysign}(\bar E_{\max},E_p-e_b) & \text{otherwise}.
\end{cases}
\end{aligned}
```

Both $`B_{\max}`$ and $`\bar E_{\max}`$ are 60°, converted to radians. Keep a passing angle, including one within the $`10^{-9}`$ rad tolerance. Leave range and range rate unchanged. For example, with $`e_b=15^\circ`$ a prediction of $`(-70^\circ,80^\circ)`$ gives $`(-60^\circ,75^\circ)`$ [D].

Before issuing either warning, test $`F(\hat B,\hat E)`$ on the final pair, including the near-site substitute. A failure stops the run with `E-RES` (`INTERNAL`). If either axis was clipped, record one `W-POINTFOV` with the **predicted** angles in `f1` and `f2`. Both warning types carry the calculation time, job ID, track ID and `MDL-RRM-POINTING-v1`. The look can proceed.

Clipping changes only the command. The sensor checks [coverage](04_coordinates_earth.md#eq-04-038) at the target's true position. The track manager checks the predicted position for deletion under [CH07 7.11](07_tracker_track_management.md#711-predicted-coverage-exit).

### 8.3a.3 Remaining dwell-command fields

[Algorithm 8.5](#alg-8-5) fills these [`DwellCommand`](../../src/core/messages.hpp) fields for zero-based dwell index $`h`$ ([I8](#i8)). [CH06 6.13.1](06_radar_sensor_model.md#6131-boundary-types) gives the sensor's checks.

| Field | Value |
|---|---|
| `key`, `look_start_us` | Pair $`(t_s+h t_{d,J},h)`$ with unsigned 8-bit index and common first dwell start $`t_s`$ |
| `dwell_us` | Dwell length $`t_{d,J}`$ in µs, common to every command in this look |
| `kind`, `job_id`, `track_id`, `look_k`, `waveform` | Job kind, job and track IDs, resolved count and waveform |
| `b_hat_rad`, `e_hat_rad`, `r_hat_m`, `rdot_hat_mps` | Final $`\hat B,\hat E,\hat r,\hat{\dot r}`$ |
| `gate_half_m` | [`radar.range.track_gate_half_m`](06_radar_sensor_model.md#mdl-rad-range-v1), default 775 m |
| `threshold_lin` | Linear threshold for this look from [EQ-08-028](#eq-08-028) |

For the evaluator call in [Algorithm 8.5](#alg-8-5), step 3, `LOOK-START` and `REQUEST-TIME` differ. For `LOOK-START` use the prediction that produced the command. For `REQUEST-TIME` predict again from the current estimate for the evaluator only. This second call does not pass through the aim computation or its status check.

**Record of MDL-RRM-POINTING-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `LOOK-START` (default) accounts for the actual wait. `REQUEST-TIME` (experimental) isolates the effect of holding an earlier command [A] (ADR-0043). |
| Deviations | PRM-803 uses the actual first dwell start as the default prediction time. |
| Code | [pointing.cpp](../../src/control/rrm/pointing.cpp), [dispatcher.cpp](../../src/control/rrm/dispatcher.cpp) |
| Tests | [TV-RRM-011](#tv-rrm-011), [TST-RRM-007](#tst-rrm-007) |
| Sources | One pointing command per dwell set [P], [Blair and Watson (1996)](C_references.md#blair1996tr), fig. 5.1, p. 5-2. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-009"></a>REQ-RRM-009 | With `LOOK-START`, all dwell commands in a look shall use one prediction for $`t_s`$. | Exact range, angles and range rate in three commands for $`t_s=500`$ µs. Bit agreement with recalculation in SCN-BLAIR-T1 and SCN-ARC-SINGLE. | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm][TST-RRM-007]` and [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2][TST-RRM-007]` |
| <a id="req-rrm-010"></a>REQ-RRM-010 | A valid prediction outside the angular FOV or below 1 m shall yield the corrected command and the corresponding warning. | Five angle pairs within $`10^{-12}`$ rad and one warning per clipped pair. At 0.5 m the substitute gives exactly 1 m and 0 m/s. Two near-site starts give two `W-POINTRMIN` and no `W-POINTFOV`. | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) and [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm][tv][TST-RRM-007]` |

## 8.4 Default dispatch (MDL-RRM-DISPATCH-v1)

<a id="mdl-rrm-dispatch-v1"></a>
### MDL-RRM-DISPATCH-v1 Default dispatch key

When [Algorithm 8.4](#alg-8-4) finds a nonempty eligible set $`\mathcal E(t)`$, the host chooses one job $`J^*`$ to start at $`t`$. Without an L2 dispatcher it uses non-preemptive earliest deadline first (NP-EDF). A job with an earlier deadline that arrives during a look waits for that look to finish.

<a id="eq-08-012"></a>
**EQ-08-012 Host dispatch order** [A] to resolve equal deadlines reproducibly (ADR-0082)

```math
J^*=\arg\min_{J\in\mathcal E(t)}(d_J,r_J,\mathrm{id}_J).
```

Break a deadline tie by the earlier release after clamping. If both times agree, take the smaller job ID $`\mathrm{id}_J`$. Unique IDs make the result unambiguous.

**With L2**, the host passes eligible job views in increasing ID order to the layer interface or `IPolicy`. The same rule covers all four job kinds. The dispatcher can distinguish them by `kind` even when the host masks the track ID ([8.6.4](#track-visibility)).

<a id="eq-08-013"></a>
**EQ-08-013 L2 key order** [A] to retain the host order on equal policy keys (ADR-0082)

```math
J^*=\arg\min_{J\in\mathcal E(t)}
\big(\kappa_0(J,t),\kappa_1(J,t),d_J,r_J,\mathrm{id}_J\big).
```

In `KEY` mode call `key` once per eligible job on each such dispatch. The two components $`\kappa_0,\kappa_1`$ are `DispatchKey.k0` and `k1`. Check both for finiteness before comparing the pair with the best so far. Smaller values win, and −0.0 and +0.0 compare equal.

In `SELECT` mode call `select_next` once with the whole list and the current time. Use its returned ID directly, subject to [REQ-RRM-021](#req-rrm-021). The default implementations in both [interfaces](../../include/pharos/plugin_api.hpp) return a zero pair for `key` and the winner of [EQ-08-012](#eq-08-012) for a nonempty `select_next` list.

For example, under host EDF take the four jobs below on separate tracks with an initially free antenna, no blocks or holds and $`T_{end}=20{,}000`$ µs. Request each job at its release with no previous look or expiry. Use a fixed $`t_d=1{,}000`$ µs and $`t_{sw}=0`$. Times are in µs [D].

| ID | $`r_J`$ | $`d_J`$ | $`k_J`$ | $`s_J`$ | $`f_J`$ |
|---|---|---|---|---|---|
| 1 | 0 | 10,000 | 5 | 0 | 5,000 |
| 2 | 0 | 10,000 | 1 | 7,000 | 8,000 |
| 3 | 1 | 6,000 | 1 | 5,000 | 6,000 |
| 4 | 6,000 | 7,000 | 1 | 6,000 | 7,000 |

Job 1 wins the tie at zero. Job 3 arrives just 1 µs later but has to wait 4,999 µs. Job 4 arrives as job 3 finishes, so it too precedes job 2. Both jobs 3 and 4 finish exactly on time.

**Record of MDL-RRM-DISPATCH-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `NP-EDF` (default). `KEY` and `SELECT` are L2 modes. |
| Domain and errors | A NaN or infinite component stops the run with `E-NUM` (`NONFINITE`). An ID from `select_next` outside the eligible set stops it with `E-PLG` (`PLUGIN_SELECT`) on every timeline. An empty result for a nonempty set does so under `WORK-CONSERVING`. |
| Numerical method | Compare binary64 key components, then integer times and IDs. |
| Code | [dispatch.hpp](../../src/control/rrm/dispatch.hpp), [dispatcher.cpp](../../src/control/rrm/dispatcher.cpp) |
| Tests | [TV-RRM-003](#tv-rrm-003), [TST-RRM-008](#tst-rrm-008) |
| Sources | Non-preemptive EDF [P], [Jeffay et al. (1991)](C_references.md#jeffay1991nonpreemptive), sec. 4, p. 5. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-011"></a>REQ-RRM-011 | Default dispatch shall start the eligible job with the smallest tuple in [EQ-08-012](#eq-08-012). | Exact start and end times above. Across 500 sets of 1–30 tracks over 2,000,000 µs, match the track, release, deadline and start of every started reference job by ID, with 0 µs time error. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` and `[rrm]` |
| <a id="req-rrm-012"></a>REQ-RRM-012 | L2 dispatch shall apply to host jobs on the same terms as tracking jobs. | The key callback sees `INIT`, `CONFIRM`, `TRACK` and `SEARCH`. With search ranked last, no search starts ahead of a released non-search job that starts in this run. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm]` |

## 8.5 Periodic releases and late jobs (MDL-RRM-OVERLOAD-v1)

<a id="mdl-rrm-overload-v1"></a>
### MDL-RRM-OVERLOAD-v1 Periodic tracking requests and scheduled search

L1 chooses when to request a look. With `PERIODIC` it supplies a period, and the host computes the requested release and deadline from the task's history. With `EXPLICIT` the policy sets both times itself. To keep deadlines on a fixed grid after a late look, for example, it uses the completed job's deadline as the next release and adds one period for the next deadline. In either mode L1 chooses the dwell count and can limit how late the job may start. [Scheduled search](#eq-08-024) has a separate recurrence for each cell.

### 8.5.1 Release rules

The *basis job* $`J_q`$ is the job with the largest ID among `RUNNING`, `DONE` and `DISCARDED` jobs of the same `TRACK` task. A job in either request mode can serve as the basis. Record its ID on start or discard if it is newer than the current basis. Completion preserves that choice. Canceling a waiting job leaves the basis unchanged. A tentative look contributes to $`s^{prev}_i`$ but belongs to a different task.

<a id="alg-8-2"></a>
**Algorithm 8.2 RELEASE_RULE**

At [step 11](#j3) of the request checks, use request time $`t`$ and the period $`T`$ in the **new** request. The period can change between jobs. After the [running-job check](#j6), use the first applicable case below, then resolve expiry and clamp the release.

<a id="eq-08-014"></a>
**EQ-08-014 No basis job** [A] to preserve a full period from release to deadline after a tentative look (ADR-0011)

```math
r^{req}_1=
\begin{cases}
t & \text{no previous look on this track},\\
\max(t,s^{prev}_i+T)&\text{otherwise},
\end{cases}
\qquad d_1=r^{req}_1+T.
```

Here the subscript 1 denotes the first job in the recurrence, even if an earlier request was canceled. Since $`T\ge T_{min}`$, the clamp leaves this release unchanged. For example, with $`s^{prev}_i=1{,}000{,}000`$, $`t=1{,}002{,}000`$, $`T=250{,}000`$ and $`T_{min}=100{,}000`$ µs, release is 1,250,000 µs and the deadline is 1,500,000 µs [D].

**Discarded basis.** A job that expired before it could start has neither start nor completion. Use its deadline as the requested release of the successor, $`r^{req}_{q+1}=d_q`$, and set $`d_{q+1}=d_q+T`$ [A] (ADR-0083).

**Completed basis.** Use the job's current deadline $`d_q`$, including any revision, its completion time and the earliest start allowed by the minimum revisit interval.

<a id="eq-08-015"></a>
**EQ-08-015 DEFER-MINREV** [A] to give the successor a full period even after a late look (ADR-0011)

```math
r^{req}_{q+1}=\max(d_q,f_q,s_q+T_{min}),\qquad
d_{q+1}=r^{req}_{q+1}+T.
```

<a id="eq-08-016"></a>
<a id="eq-08-017"></a>
<a id="eq-08-018"></a>
EQ-08-016 through EQ-08-018 are unused.

**Finish the request.** Apply the [minimum revisit clamp](#eq-08-002) and complete the [request checks](#822-creation-constraints). A job with no latest start may start after its deadline. To expire a waiting job at its deadline $`d_J`$, set `latest_start_us` to $`d_J-1`$ µs. A job that has started runs to completion.

**First explicit request.** The built-in L1 policies compute their first window by [EQ-09-001](09_scheduling_algorithms.md#eq-09-001) and submit it as `EXPLICIT`, so it need not coincide with [EQ-08-014](#eq-08-014).

**A late first look.** At time zero L1 requests a periodic job for an admitted track with no previous look. Set $`T=250{,}000`$ µs. Request another on each completion, always with one dwell and no latest start. Use a fixed $`t_d=1{,}000`$, $`t_{sw}=0`$, $`T_{min}=100{,}000`$ and $`T_{end}=1{,}500{,}000`$ µs. There are no other jobs or holds. A reserved block starts at zero, lasts 600,000 µs and repeats every 10,000,000 µs. The antenna first becomes free 350,000 µs after job 1's deadline. Assume default dispatch. The table follows the first three requests in µs [D].

| Rule | Job | Request | $`r^{req}_J`$ | $`r_J`$ | $`d_J`$ | $`s_J`$ | $`f_J`$ |
|---|---|---|---|---|---|---|---|
| `DEFER-MINREV` | 1 | 0 | 0 | 0 | 250,000 | 600,000 | 601,000 |
| `DEFER-MINREV` | 2 | 601,000 | 700,000 | 700,000 | 950,000 | 700,000 | 701,000 |
| `DEFER-MINREV` | 3 | 701,000 | 950,000 | 950,000 | 1,200,000 | 950,000 | 951,000 |

For job 2, the previous start plus the minimum spacing (700,000 µs) is later than both the previous deadline (250,000 µs) and completion (601,000 µs). Job 2 therefore gets a full period from 700,000 to 950,000 µs. For job 3 the previous deadline is the latest of the three times.

**Refusal at completion.** Suppose L1 requests job 2 at 601,000 µs with `latest_start_us = 699999`. The earliest possible release is 700,000 µs. The [latest start check in step 12](#822-creation-constraints) fails, so the host returns `ERR_OUT_OF_RANGE` without creating the job [D].

### 8.5.2 Late jobs and records

A completed job has signed lateness $`L_J=f_J-d_J`$. The host emits `DEADLINE_MISS` exactly when $`L_J>0`$. A job that never starts has no completion or lateness. [CH11 MDL-EVL-RT-v1](11_evaluation_metrics.md#mdl-evl-rt-v1) can still count such a job in a deadline statistic if the earlier of its reporting time and the evaluation cutoff is later than the deadline.

**Event rows.** In [`events.csv`](../../schemas/events.schema.toml), the time is the processing instant. Each row in the first table carries the job ID and, for a job associated with a track, the track ID. A dash denotes an empty field. Integer times are in µs.
`JOB_REQUEST`, `JOB_UPDATE` and `LOOK_START` also carry the duration per dwell in µs in `f1`. For requests and updates, `f2` holds the predicted range in meters when the host uses one to choose the duration. Otherwise it is empty. The [event table](12_logs_manifest.md#1232-event-table) gives the recording levels.

| Event | When written | `i1` | `i2` | `reason` or `tag` |
|---|---|---|---|---|
| `CLAMP_MIN_REVISIT` | Before the request or update row if $`r_J>r^{req}_J`$ | $`r^{req}_J`$ | $`r_J`$ | — |
| `JOB_REQUEST` | Job creation | $`r_J`$ | $`d_J`$ | `reason` = mode, `tag` = kind |
| `JOB_UPDATE` | Successful `update_pending` | New $`r_J`$ | New $`d_J`$ | — |
| `JOB_RELEASE` | Delivery that moves the job to `RELEASED`, possibly later than $`r_J`$ | $`d_J`$ | $`k_J`$ | `tag` = kind |
| `LOOK_START` | $`s_J`$ | $`k_J`$ | $`t_s`$ | `tag` = kind |
| `LOOK_END` | $`f_J`$, before the terminal job record | $`s_J`$ | $`L_J`$ | — |
| `DEADLINE_MISS` | $`f_J`$, after that record for a late completion | $`L_J`$ | $`d_J`$ | — |
| `JOB_DISCARD` | Expiry of a waiting job | $`d_J`$ | — | `reason` = `EXPIRY` |
| `JOB_CANCEL` | Cancellation | — | — | `reason` = `PLUGIN` or `TRACK_END` |
| `JOB_UNSERVED` | $`T_{end}`$, in increasing job ID order | — | — | `reason` = `PENDING` or `RELEASED` |

The following events have no job ID.

| Event | When written | `i1` | `i2` | `reason` or `tag` |
|---|---|---|---|---|
| `DECISION_REPORT` | Policy reports a decision | Plug-in index | Declared cost in µs | `reason` = overhead variant, `tag` = decision kind name |
| `STOP_START`, `STOP_END` | Start or end of a hold segment | End time at start only | — | `reason` = `DECISION` |
| `BLOCK_START`, `BLOCK_END` | Start or end of a reserved block | Block index | End time at start only | — |

[Section 8.6a.2](#admission-transitions) gives the records of admission, rejection and shedding.

**One row per job.** A job gets one row in [`looks.csv`](../../schemas/looks.schema.toml) when it completes, is discarded, is canceled or remains unserved at run end. Three rules explain how to read the timing and successor columns.

- Only a `DONE` job has a start, an end, a lateness $`L_J`$ and a start delay $`s_J-r_J`$. Every job records its final `dwell_us` and has a relative deadline $`d_J-r_J`$, which clamping can make negative.
- For a completed look on a track, `interval_us` measures the time between this job's start and the preceding start on the same track. It is empty for the first look and for search. On a track, `aim_t_us` is $`t_s`$ even for a stored command.
- `n_decisions` counts all decisions reported while the host processes the job's end, including its completion hooks. If the host creates jobs on the same track during that interval, `next_*` describes the first of them as it stands when the interval ends. These cells stay empty for search. A [discard hook](#alg-8-13) runs later, so a replacement it requests does not appear.

### 8.5.3 Properties

**Spacing under `DEFER-MINREV`.** Consider one track whose first periodic job uses [EQ-08-014](#eq-08-014) and whose successors use [EQ-08-015](#eq-08-015) after each completion. Suppose there is no intervening look on the track, no revision, cancellation or expiry. Let $`T_{i,q}`$ be the period used for job $`q`$ and let $`T_i>0`$ be a lower bound on these periods. Each period is at least $`T_{min}`$.

<a id="eq-08-019"></a>
**EQ-08-019 Minimum spacing of releases** [D]

```math
d_q=r_q+T_{i,q},\qquad
r_{q+1}\ge d_q=r_q+T_{i,q}\ge r_q+T_i.
```

Both release rules already respect the revisit floor, so the clamp changes neither release. The successor's release is at least the preceding deadline. This proves the bound even when the period changes. For an explicit first job use its effective relative deadline as $`T_{i,1}`$, provided it meets the same lower bounds and the remaining assumptions hold.

**When releases stay one period apart.** Now set every period to $`T`$. For $`C_q\le T_{min}`$, completion $`f_q=s_q+C_q`$ cannot exceed $`s_q+T_{min}`$. Hence the release reduces to $`\max(d_q,s_q+T_{min})`$. With the default maximum dwell length of 2,000 µs and minimum revisit interval, $`k_q\le5`$ and $`t_{sw}\le10{,}000`$ µs give $`C_q\le20{,}000`$ µs, below 100,000 µs [D]. For other settings check the cost before dropping the completion term.

<a id="eq-08-020"></a>
**EQ-08-020 Start delay that preserves the release period** [D]

```math
r_{q+1}=r_q+T
\quad\Longleftrightarrow\quad
s_q-r_q\le T-T_{min}
\qquad(C_q\le T_{min}).
```

The right side says that $`s_q+T_{min}`$ is no later than $`d_q`$. Without the cost bound also require $`s_q-r_q\le T-C_q`$. Thus a late completion always postpones release, but an on-time completion can do so too. Shorten the block in the [late first look example](#851-release-rules) to 200,000 µs. The first look finishes at 201,000 µs, within its deadline. Its start delay exceeds 150,000 µs, so the next release moves to 300,000 µs [D].

**A sufficient deadline bound.** The following bounds concern a fixed, nonempty set of tasks under `WORK-CONSERVING` and [EQ-08-012](#eq-08-012). They give a sufficient condition for every job due by $`T_{end}`$ to complete by its deadline [D]. They use the upper bounds on execution time and the assumptions below.

For jobs whose future range is unknown, bound execution with the longest dwell. Any one look can block the antenna for at most $`t_{sw}+\max(k_{max},k_{init})\,t_{\max}`$, or 10 ms with default settings. For scheduled search alone use $`t_{sw}+t_{\min}`$. Account separately for repeated arrivals, reserved blocks and decision holds.

- Time is discrete in µs. Assume no work carries in from before zero. Each task has a positive integer upper bound $`C_i`$ on execution time and a positive integer lower bound $`T_i`$ on **both** release spacing and relative deadline. Every job is available at its release.
- Include all job demand throughout the run. Use the union of tasks, including those that never coexist. [EQ-08-019](#eq-08-019) supplies the tracking bounds above. Under `DEFER-MINREV` each scheduled search cell uses $`T_i=T_f`$ because its next release is at least its deadline and its relative deadline is a frame.
- Dispatch whenever the antenna becomes free or a job becomes ready on a free antenna. Apart from the fit checks, no rule may delay or remove a ready job. There are no decision holds, cancellations, expiries or changes to released work. Exclude any run with unaccounted work, including initiation or confirmation. Assume successful time arithmetic and event processing.

<a id="eq-08-023"></a>
**EQ-08-023 Demand in an interval of length $`\Delta`$** [D]

```math
\mathrm{dbf}(\Delta)\le
\sum_i\left\lfloor\frac{\Delta}{T_i}\right\rfloor C_i
\le U \Delta,\qquad
U=\sum_i\frac{C_i}{T_i}.
```

Here $`\mathrm{dbf}(\Delta)`$ is the maximum, over intervals of length $`\Delta`$, of the work released within the interval and due by its end. For each task $`i`$, the first such deadline is at least $`T_i`$ after the left endpoint. Each additional release needs another $`T_i`$ of separation, giving the floor. Use the fixed sum $`U`$ for the proof. [Live nominal utilization](#eq-08-039) uses visible tracks and their latest contributions, so it can differ from this sum.

<a id="eq-08-021"></a>
**EQ-08-021 Sufficient condition without reserved blocks** [D]

```math
U+\frac{C_{\max}}{\underline{T}}\le1,\qquad
C_{\max}=\max_i C_i.
```
Here $`\underline{T}=\min_i T_i`$ is the smallest task period bound. The minimum revisit interval on a track is $`T_{min}`$.

**Proof.** Suppose some job is unfinished at its deadline $`d\le T_{end}`$. Call work with deadline at most $`d`$ due work. Take the final interval $`[t_0,d)`$ of continuously outstanding due work, counting both waiting and running jobs. Start it when a release finds no earlier due work left. All due work in this interval was released at or after $`t_0`$. The unfinished job gives $`\Delta=d-t_0\ge \underline{T}`$.

At most one later-deadline job can already be running at $`t_0`$. It has at most $`C_{\max}-1`$ µs left. After that, EDF serves due work while any fits. If it serves due work to $`d`$, an unfinished job implies demand greater than $`\Delta-(C_{\max}-1)`$. The same strict inequality holds if at some free instant $`u`$ no waiting due job fits before run end. One such job alone requires more than $`T_{end}-u\ge d-u`$ µs, enough to account for the entire remaining interval. This contradicts [EQ-08-023](#eq-08-023) because [EQ-08-021](#eq-08-021) gives $`U\Delta\le \Delta-C_{\max}`$.

**Count the host's jobs in the demand bound.** For example, use 1,000 µs dwells and zero switching time. Release 498 two-dwell tracking jobs at zero, one per task with $`C_i=2{,}000`$ µs and deadline and period 1,000,000 µs. Give each task only that job and set $`T_{end}=1{,}100{,}000`$ µs. Without blocks the left side is $`0.996+0.002=0.998`$. Add five one-dwell initiation jobs at zero, each costing 1,000 µs and due at 100,000 µs. With no further arrivals or holds, EDF runs all five first. The last tracking job now finishes at $`5{,}000+498\cdot2{,}000=1{,}001{,}000`$ µs [D]. Omitting the initiation jobs would predict that all deadlines are met.

**With reserved blocks.** A block has a fixed start. Even if it occupies little beam time, [the fit check](#eq-08-004) can leave a gap before every block. Keep the bounds over jobs alone and charge blocks separately, with $`0\lt B_s\lt P_s`$.

<a id="eq-08-022"></a>
**EQ-08-022 Sufficient condition with periodic reserved blocks** [D]

```math
U+\frac{B_s+C_{\max}-1}{P_s}
+\frac{\max(C_{\max},B_s)+B_s+C_{\max}-2}{\underline{T}}\le1.
```

Use the same interval. A job or block already running at $`t_0`$ can take at most $`\max(C_{\max},B_s)-1`$ µs of it. Each block starting in the interval costs at most $`B_s`$ plus the preceding gap. That gap begins when no waiting due job fits before the block. It is at most $`C_{\max}-1`$ µs even if a later-deadline job runs in it. At most $`\lceil \Delta/P_s\rceil\le \Delta/P_s+1`$ blocks start in the interval. If the next boundary is at or after $`d`$, the argument for $`u`$ above applies with that boundary in place of $`T_{end}`$.

An unfinished job therefore requires

```math
U\Delta>\Delta-\big(\max(C_{\max},B_s)-1\big)
-\left(\frac{\Delta}{P_s}+1\right)(B_s+C_{\max}-1).
```

Dividing by $`\Delta`$ and using $`\Delta\ge \underline{T}`$ contradicts [EQ-08-022](#eq-08-022) [D].

**A reserved block cannot be counted as one more task.** In [TV-RRM-017](#tv-rrm-017) all jobs cost 5,000 µs. One task releases at 9,999 µs with period 1,000,000 µs. Eighteen more release at 10,000 µs with period 100,000 µs. Give each a relative deadline equal to its period and use `DEFER-MINREV` with $`T_{min}=100{,}000`$ µs. Use NP-EDF, no holds, $`T_{end}=120{,}000`$ µs and a 1,000 µs block every 100,000 µs starting at 69,998 µs. Treating the block as a task in [EQ-08-021](#eq-08-021) would give $`0.905+0.01+0.05=0.965`$. Yet the first job runs to 14,999 µs. Ten more finish by 64,999 µs, leaving 4,999 µs unused before the block. The last of the remaining eight finishes at $`70{,}998+8\cdot5{,}000=110{,}998`$ µs, 998 µs past its deadline. [EQ-08-022](#eq-08-022) gives 1.07497 and makes no guarantee [D].

**Record of MDL-RRM-OVERLOAD-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `DEFER-MINREV` gives each periodic successor a full period from its requested release to its deadline. |
| Domain and errors | [Steps 8–12](#822-creation-constraints) give the period, running-job and expiry checks. |
| Numerical method | For the two sufficient bounds, sum binary64 cost-to-period ratios in input order. Compute the block numerators as signed 64-bit integers before division. Add the block-period term to $`U`$, then the minimum-period term. `edf_sufficient_lhs` and `edf_sufficient_lhs_blocks` return 0 for an empty set. The inequalities use exact arithmetic. |
| Code | [release_rule.cpp](../../src/control/rrm/release_rule.cpp), [accounting.cpp](../../src/control/rrm/accounting.cpp) |
| Tests | [TV-RRM-002](#tv-rrm-002), [TV-RRM-015](#tv-rrm-015), [TV-RRM-017](#tv-rrm-017), [TV-RRM-018](#tv-rrm-018), [TST-RRM-009](#tst-rrm-009), [TST-RRM-010](#tst-rrm-010) |
| Sources | Minimum revisit interval [P], [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1 and [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 191–192. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-013"></a>REQ-RRM-013 | The host shall apply [Algorithm 8.2](#alg-8-2) and [EQ-08-002](#eq-08-002) to periodic tracking requests. | Exact requested release, release, deadline, start, completion and state for both block lengths in [TV-RRM-002](#tv-rrm-002) and for the first three jobs of [TV-RRM-018](#tv-rrm-018). Zero clamps in the latter. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv][TST-RRM-009]` |
| <a id="req-rrm-014"></a>REQ-RRM-014 | Passing the deadline alone shall leave a waiting job eligible if it meets [EQ-08-004](#eq-08-004). | In case B of [TV-RRM-002](#tv-rrm-002) the first periodic job starts at 600,000 µs with lateness 351,000 µs. With explicit releases on a 250,000 µs grid and no latest start, jobs 2 and 3 finish 201,000 and 51,000 µs late. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv][TST-RRM-009]` |
| <a id="req-rrm-015"></a>REQ-RRM-015 | In either mode, a waiting job shall become `DISCARDED` one microsecond after its latest start. | In case B of [TV-RRM-002](#tv-rrm-002), latest starts of 249,999 and 499,999 µs give discards at 250,000 and 500,000 µs, two L1 discard callbacks and job 3 requested at 500,000 µs, due at 750,000 µs. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv][TST-RRM-009]` |
| <a id="req-rrm-016"></a>REQ-RRM-016 | The host shall emit the [job and timeline records](#852-late-jobs-and-records) at the stated instants with the specified fields. | Case A of [TV-RRM-002](#tv-rrm-002) has seven requests, six completions and one unserved job for each request sequence. The separate row test checks a completion at 201,500 µs with 700 µs lateness in both event and job rows. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv][TST-RRM-009]` and [test_rows.cpp](../../tests/unit/rrm/test_rows.cpp) `[rrm][rows]` |

## 8.6 Plugin API (INF-PLUGINAPI-v1)

<a id="inf-pluginapi-v1"></a>
<a id="inf-pluginapi-v1-scheduler-plugin-api-10"></a>
### INF-PLUGINAPI-v1 Scheduler plugin API 1.1

A plug-in sees the simulation through the interface in this section. Each hook receives a *context* that defines what it can read and which actions it can take.

[Section 8.6a](#86a-layer-hooks-and-actions) specifies the actions and the order of the hooks. [Section 8.6b](#86b-errors) separates returned statuses from run errors, and [8.7](#87-truth-barrier-and-the-oracle-exception) defines the boundary between estimates and truth. The [policy guide](../policy_guide.md#a-first-l2-policy) gives a first implementation.

### 8.6.1 Layers

The API calls [layers](#813-components-within-radar-control-software) *roles*. The host separates observation requests from dispatch [A] so that a comparison can hold one decision rule fixed while varying the other (ADR-0088).

| Role and bit | Decision | Layer interface | If unowned |
|---|---|---|---|
| L1 · 1 | Request a `TRACK` job for an admitted track, revise an unstarted job or cancel it. | `IRevisitPolicy` | Configuration error. |
| L2 · 2 | Rank eligible jobs by key or select one job from the eligible set. | `IDispatchPolicy` | Host [NP-EDF](#mdl-rrm-dispatch-v1). |
| L3 · 4 | Decide whether a confirmed track enters service and whether to end service for an admitted track (*shed* it). | `IAdmissionPolicy` | Admit every live confirmed track. |

**Interface selection.** For each object the host reads the layer bits in `PluginMeta::layers` and calls `IPlugin::policy()`. The result selects one of two forms for all its roles, and a run can mix the forms. All four interface accessors default to null.

- **Layer interfaces.** If `policy()` returns null, the host calls `l1()`, `l2()` and `l3()` for the owned layers only. Each must supply its interface. Each applicable layer gets its own hook and context, even when one object implements several layers. `PluginMeta::events` must be zero.
- **Policy interface.** A non-null result supplies one `IPolicy`. The host skips all three layer accessors. The `events` mask selects notifications, independently of the role bits. For each event delivered to it the object receives one call with a `PolicyContext` for all its roles. This form also supports explicit admission, deferral and zero-delay timers.

With either form, `l2_mode` selects `key` or `select_next` for the L2 owner. L2 dispatch requires no subscription and uses its own [contexts](#864-types-and-c-declarations).

### 8.6.2 Policy combinations and names

Select plug-ins by ALG ID in `policy.plugins`. Each takes every layer it declares in the [algorithm registry](../../registry/alg.toml). [Section 8.6.5](#865-determinism-registration-and-versions) gives the validation order.

The **plug-in index** starts at zero in increasing order of the lowest owned layer, L1 then L2 then L3. It identifies the object in records and timer events. An explicit `policy.order` changes [event delivery](#86a2-hooks-and-timing) without renumbering objects.

To form `run.policy_name` in the manifest, visit L1, L2 and L3 in order using the naming information saved at startup. Take each owner's `short_name`, substitute `EDF` for an empty L2 name and skip other empty names. Join the retained names with `+`. The [name function](../../src/control/policy_name.hpp) handles repeats as follows.

- With layer interfaces only, skip a name equal to the last name emitted.
- If any owner uses `IPolicy`, skip a nonempty ALG ID already visited, even across intervening layers. Different IDs can contribute identical names. For an empty ID, including host dispatch, still skip a name equal to the last one emitted.

For example, let one plug-in named `X` own L1 and L3 and another named `Y` own L2. The recorded name is `X+Y+X` with layer interfaces alone and `X+Y` if `X` uses `IPolicy` [D]. With the same roles and two distinct IDs both named `X`, the second case gives `X+X`.

[CH09 9.1.2](09_scheduling_algorithms.md#912-layers-and-combinations) gives the GUI and manifest names for the supplied combinations.

### 8.6.3 Prohibited actions and `policy_may_change`

A context limits which actions a plug-in can call. A `PolicyContext` also checks ownership of the requested role at run time. A subscription grants no additional role. The [action table](#86a1-actions) gives the argument, state and permission checks in order.

Configuration has three stages of validation. S1 checks the type and range of each value as written, S2 checks the complete configuration after defaults are filled in and S3 checks the scenario.

The [permissions](#825-parameters) in `radar_control.policy_may_change` apply to the whole policy. By default, the host allows all three actions below. An explicit list in a preset, scenario, campaign cell or command-line override replaces the entire list from lower layers. Omitting a token forbids that action. An empty list (`[]`) forbids all three.

S1 rejects a repeated token with `E-CFG` (`CFG_RANGE`) at the repeated element. The host combines the granted bits by bitwise OR and exposes the resulting `MayChangeMask` through `radar().may_change()`.

| Permission | Bit | When the host requires it |
|---|---|---|
| `K` | 4 | `request_look` or `update_pending` supplies a nonzero dwell count different from the track's declared `k_decl`. |
| `SHED` | 16 | `drop` ends an admitted track. |
| `REJECT` | 32 | `reject` refuses a track that is being [offered to L3 or that L3 has deferred](#track-visibility). Neither `admit` nor `defer_admission` needs this permission. |

Each plug-in declares the permissions its settings require through the static function `requires_may_change_of`. If the scenario withholds any of them, [S2](#865-determinism-registration-and-versions) reports `E-CFG` (`CFG_COMBINATION`). At run time, a call that reaches the check for a withheld permission returns `ERR_NOT_PERMITTED`.

Only the host can originate `INIT`, `CONFIRM` and `SEARCH` jobs. A plug-in cannot change a started look, bypass the [minimum revisit interval](#eq-08-002), change search settings, or interrupt antenna use.

Radar, tracker and evaluation settings remain outside the action set. In particular the policy cannot set the waveform, dwell length, false-alarm probability or detection threshold for a job. [Section 8.7](#87-truth-barrier-and-the-oracle-exception) covers restrictions on reads.

### 8.6.4 Types and C++ declarations

The public declarations are in [types.hpp](../../include/pharos/types.hpp) and [track_view.hpp](../../include/pharos/track_view.hpp) in `sim`, and [plugin_api.hpp](../../include/pharos/plugin_api.hpp) in `sim::plugin`. The host owns the contexts and views and lends them to the plug-in for the call. Copy values needed for later calls.

The headers fix the widths, defaults and codes. [Section 8.2.1](#821-fields) lists the job codes and [8.3.1](#831-beam-state-and-occupied-intervals) the antenna states. In a `PendingUpdate`, an omitted field keeps its present value.

`ApiStatus` is an unsigned byte. Its values identify the outcome of an action or an oracle query and appear in the `i2` field of [action warnings](#86b-errors). A prediction with a status uses `PlanStatus` instead.

| Value | `ApiStatus` | Meaning |
|---|---|---|
| 0 | `OK` | Success. |
| 1 | `ERR_NO_TRACK` | Track unavailable to this operation, or no oracle result for it. |
| 2 | `ERR_PENDING_EXISTS` | The track already has an unstarted job. |
| 3 | `ERR_ALREADY_STARTED` | The job or look has started. |
| 4 | `ERR_OUT_OF_RANGE` | Invalid argument or time bound. |
| 5 | `ERR_FORBIDDEN_FOR_LAYER` | Role or call does not allow this action. |
| 6 | `ERR_NOT_PERMITTED` | A required grant or facility is absent. |
| 7 | `ERR_NO_PENDING` | No unstarted job to edit or cancel. |
| 8 | `ERR_PLAN_CONFLICT` | Reserved for plan conflicts. The host offers no planned timeline. |
| 9 | `ERR_NOT_ADMITTED` | Admission still pending. |
| 10 | `ERR_ADMISSION_STATE` | Admission action incompatible with the current state. |
| 11 | `ERR_NOT_SUBSCRIBED` | Missing subscription for the requested notification. |

**Contexts.** Every hook has access to the read operations of `ReadContext`. The host supplies a layer context to a layer notification and a single `PolicyContext` to an `IPolicy` notification. In the latter, `roles()` returns the object's `LayerMask` and `admission_state(id)` returns the `AdmissionState` visible to that object. The [action table](#86a1-actions) specifies the operations available in each.

During initialization, `InitContext` provides the resolved `alg_variant()` and a timer action. Dispatch by key uses `ReadContext` alone, while direct selection uses `L2SelectContext` and finalization uses `FinalizeContext`. Each of the latter two adds only `count`. These four calls use the same contexts under both interface forms.

<a id="track-visibility"></a>
**Track visibility.** A live track has a current tracker view. The host tests liveness and admission at the time of the read. An offer is the track currently presented to L3 for a decision. A deferred track is one for which L3 has postponed the decision. The table shows which states each context can see. `NONE` means that reads by track ID hide the track. Only `PolicyContext` exposes the state code itself.

| Context | Current offer | Deferred | Admitted and live | Other or ended |
|---|---|---|---|---|
| `L3Context` or `PolicyContext` with L3 | `OFFERED` | `DEFERRED` | `ADMITTED` | `NONE` |
| `L1Context`, `L2Context` or `PolicyContext` without L3 | `NONE` | `NONE` | `ADMITTED` | `NONE` |
| `key` and `select_next`, including for an L3 owner | `NONE` | `NONE` | `ADMITTED` | `NONE` |
| `InitContext` and `FinalizeContext` | `NONE` | `NONE` | No live admitted tracks at either call | `NONE` |

Return `NONE` first for ID 0 or a missing tracker view. Otherwise admission takes precedence. For L3 only, test deferral next and the current offer last. Thus a rejection mark on a fresh offer leaves it visible until the host processes the mark. A successful `admit` makes it visible as admitted on the very next read.

- `visible_tracks()` lists visible IDs once each in ascending order. Repeated reads preserve earlier lists in the same call. `track(id)` returns null for a hidden track. For a visible track, it refreshes the `TrackView` for that ID, including `pending`. This field gives the release, deadline and dwell count of the unstarted tracking job with `started` false, or is empty. `pending_job(id)` returns the full job view or is empty for a hidden track or absent job.
- `job(id)` looks up a job in any state without checking track visibility. An unknown ID gives an empty result. In [job views](#821-fields) only `TRACK` exposes the track ID. The other three kinds carry 0. [Section 8.15.4](#8154-timelineview) covers the timeline functions.

The [track fields](../model_guide.md#what-a-policy-can-read) follow [CH07 7.13](07_tracker_track_management.md#713-trackview-and-planning-functions). In particular, `TrackView::t_last_look_us` is the first dwell start of the last look on this track, or −1 if none. In a `LookOutcome`, `t_start_us` is $`s_J`$, `t_first_dwell_us` is that look's first dwell start and `t_end_us` is $`f_J`$. A callback argument can describe a track that has already ended. A fresh `track` read then returns null.

**Prediction and planning.** The five queries below test [visibility](#track-visibility) first. For a hidden track they return quiet NaNs in all floating-point fields, `NO_TRACK` where a status exists and zero modes for `predict_state`. Otherwise the host passes the requested time to the tracker without imposing the [oracle](#87-truth-barrier-and-the-oracle-exception) time bound. [CH07 7.13.3](07_tracker_track_management.md#7133-planning-functions) defines the estimates.

The [call guard](#86b-errors) stops the run with `E-NUM` on failure of a [CH04 geometry check](04_coordinates_earth.md#445-domains-and-singularities), either the range check $`r\ge1`$ m (`GEO_R_MIN`) for `predict_pos_cov`, `expected_snr_db` and `plan_pd` or the horizontal distance check $`\rho\ge10^{-6}r`$ (`GEO_ZENITH`) for `predict_pos_cov` alone.

| Query | Rule for a visible track |
|---|---|
| `predict_state` | Return `OK` with the combined six-component state, covariance, number of modes and predicted mode probabilities. |
| `predict_pos_cov` | Use the position and position block of that prediction. Return `OK` with east, north and up coordinates in m, covariance in m², range in m, bearing and elevation in rad and the covariance projected through the measurement Jacobian. |
| `accel_estimate` | Return zero in all three components until the interacting multiple model filter is ready or if there is only one mode. Otherwise use the filter prediction. |
| `expected_snr_db` | Require the selected waveform and $`1\le k\le k_{max}`$, where $`k_{max}`$ is `max_dwells_per_look()`. Failure gives `BAD_ARGUMENT`. An invalid estimate or empty estimation window then gives `NO_ESTIMATE`. Both errors give two NaNs. Success gives `OK` and the expected single-dwell and $`k`$-dwell signal-to-noise ratios in dB. |
| `plan_pd` | Apply the same waveform and count bounds and require basis 0 (maximum likelihood) or 1 (lower bound). Return NaN on an invalid argument. Otherwise use predicted geometry, the run's combination rule and the threshold for $`k`$. Return the planned detection probability on success and NaN if the probability calculation fails. |

<a id="look-preview"></a>
**Previewing a look.** `L1Context` and `PolicyContext` offer two read-only queries. In `PolicyContext` a caller without the L1 role gets `ERR_FORBIDDEN_FOR_LAYER`.

- `preview(const LookRequest&)` applies the [creation checks](#822-creation-constraints) to the full request. A periodic request uses its period and predecessor. An explicit request uses the supplied times. Both include minimum-revisit clamping.
- `preview_update(JobId, const PendingUpdate&)` evaluates a proposed revision of the identified waiting job by [Algorithm 8.17](#alg-8-17). If the effective release stays the same, use the stored duration. Check the job first, in this order. An unknown job gives `ERR_NO_PENDING`, a job of another kind or on a hidden track `ERR_NO_TRACK`, a running job `ERR_ALREADY_STARTED` and one that has ended `ERR_NO_PENDING`.

Each returns a `LookPreview`. Its `status` is the one the action would receive now. With `OK` it also gives the effective release (`release_us`), resolved count (`k`), duration per dwell (`dwell_us`) and total execution time including one switch (`exec_us`). The host uses the same calculation for the action, so applying it with unchanged inputs and state gives the same values. A preview creates no job, changes no state, draws no random numbers and emits no warnings. It reserves no time. A status other than `OK` does not enter the [action error handler](#86b-errors).

**Radar and search.** `radar()` supplies the resolved timing, field of view, geometry, gate, radar constants and variant codes. `dwell_us()` and `dwell_max_us()` return the shortest and longest durations. `dwell_us_at(range_m)` applies the [radar rule](06_radar_sensor_model.md#eq-06-092) to a supplied slant range in meters, for example when building a table. `host_look_us()` returns $`k_{init}t_{\max}+t_{sw}`$, an upper bound for one `INIT` or `CONFIRM` look. All four times are in µs. For a job already in the timeline use `JobView::exec_us`.

`waveforms()` lists IDs 1 through 8 with dwell energies at the run's transmit power. `waveform_id()` selects the one used. [Section 8.10](#mdl-rrm-pfa-v1) gives the threshold queries.

`beamwidth_rad` reads the one-way or two-way [beamwidth table](06_radar_sensor_model.md#eq-06-027) selected by `two_way`. Axes 0 (bearing) and 1 (elevation) share the same tables. `scan_gain_db`, `scan_loss_amp_lin` and `stc_gain_lin` use [EQ-06-023](06_radar_sensor_model.md#eq-06-023), [EQ-06-028](06_radar_sensor_model.md#eq-06-028) and [EQ-06-002](06_radar_sensor_model.md#eq-06-002), respectively.

The following fixed byte codes identify the active rules. `search()` also returns the [nominal search share](#eq-08-025) in `rho_search_lin`. Initialize its times to `kNoTime` and dwell count to zero, then fill the applicable fields below.

| Read | Codes and fields |
|---|---|
| `look_combine()` | 0 `BLAIR-OR`, 1 `NCI`. |
| `timeline_variant()` | 0 `WORK-CONSERVING`. Code 1 is reserved for `PLANNED`. |
| `overload_variant()` | 0 (`DEFER-MINREV`). |
| `decision_overhead_variant()` | 0 `ZERO`, 1 `HOLD-DECLARED`, 2 `RESERVE-ONLY`. |
| `relook_variant()` | 0 (`NOMINAL`). |
| `search().variant` | 0 `NONE`. For 1 `SCHEDULED`, set frame duration, dwells per frame, period (integer frame duration divided by dwells per frame) and phase. For 2 `RESERVED`, set block duration, block period and phase. |

**Parameter declarations.** Use printable ASCII (`0x20` through `0x7E`) for the declaration strings. Each `PluginMeta::params` entry describes one registry parameter. Build the canonical `ParamDecl` sequence for the startup comparison as follows.

1. Form the configuration name `s` by stripping `ALG-` and the version suffix from the ID, lowercasing letters and replacing hyphens with underscores. This is independent of the display name `short_name`.
2. Require and strip `alg.<s>.` from each key. For a class parameter also strip the next segment through the first dot, which must exist, and set scope `CLASS`. All others get `PLUGIN`. Keep the rest of the key including any dots.
3. Copy `type` and `range` literally. Map unit `-` to the empty string and keep every other unit. Without an unconditional default, leave `default_value` empty. Otherwise serialize the converted value with the JSON Canonicalization Scheme (JCS). Integers become decimal strings, floating-point values become JSON numbers with both signs of zero mapped to positive zero, and strings and booleans keep their types. Apply the conversion recursively to array elements and table values. Thus integer 5 gives the three characters `"5"` and floating-point 5.0 gives `5`.
4. Sort by key bytes, then by scope, `PLUGIN` before `CLASS`. Compare all six fields in order, including list length.

**Parameter reads.** `ParamSet` addresses the resulting relative key, passing a class name separately for class parameters. `ResolvedConfigView`, available only to the static validation function, takes the full path within the [readable sections](#87-truth-barrier-and-the-oracle-exception). The two views are immutable and valid for the receiving call. `class_names()` lists the run's classes in ascending byte order. `ParamSet::class_dwells(cls)` reads the declared dwell count directly. An unknown class returns 0 and flags an access violation.

`has` tests for a readable leaf and can return false without a violation. Use the typed getter for the leaf's scalar or array type (signed 64-bit integer, `double`, Boolean or string, including enumeration tokens as strings). A getter on a missing leaf or with the wrong type flags a violation and returns zero, false or an empty string or span. Startup, S2 and `init` check for violations after the function returns.

<a id="plugin-text"></a>
**String limits.** Each validation message and the [admission release rule](#8154-timelineview) must consist of at most 200 printable ASCII bytes (`0x20` through `0x7E`).

**Validation result.** `PluginCheck` contains two ordered lists, `errors` and `warnings`. S2 checks the warnings first, then the errors. One invalid message suppresses both lists and gives `E-CFG` (`CFG_PLUGIN`). Otherwise issue each warning as `W-PLGRULE`, then each error as `E-CFG`, with rule `CFG_PLUGIN_RULE` and the ALG ID prefixed to the message.

### 8.6.5 Determinism, registration and versions

The same inputs and calls must give the same decisions. [CH03 3.7.3](03_execution_semantics.md#373-plugin-determinism-contract-and-violation-detection) gives the rules for a plug-in.

**Registration.** API version `SIM_PLUGIN_API_MAJOR`.`SIM_PLUGIN_API_MINOR` is **1.1**. A policy requiring 1.0 still registers. The preview and range queries have default implementations for source compatibility. `SIM_PLUGIN_HAS_POLICY_INTERFACE` is 1. The API includes the [geometry functions](04_coordinates_earth.md#446-function-declarations-c20).

`SIM_REGISTER_PLUGIN` takes a literal ALG ID and a zero-argument factory returning `std::unique_ptr<P>`, where `P` derives from `IPlugin` and supplies `static constexpr ApiVersion kApiRequired`. The macro checks the prefix `ALG-`, one or more nonempty uppercase ASCII letter or digit groups separated by hyphens, then `-v` and 1 to 18 decimal digits with a nonzero first digit. If `sim_add_plugin` defines `SIM_PLUGIN_ALG_ID`, the macro checks that the literal matches it. Registry membership is checked separately.

The build compiles every policy into the executable. For each [policy folder](../policy_guide.md#keep-a-policy-in-a-folder-of-its-own) passed with `-Policies`, it reads `policies.cmake` and resolves relative `SOURCES` under `<folder>/<name>/`. Each `sim_add_plugin` must match one ALG entry in that folder's `registry.toml` and vice versa. Names and ALG IDs must be unique across the build. The build appends those entries to a private copy of the algorithm registry and generates the configuration schema there. The [manifest](12_logs_manifest.md#1271-fields) identifies each folder.

The constant registration holds the ID, `P::kApiRequired`, the factory adapted to `IPlugin` ownership, `P::requires_may_change_of` and a validator. Compilation requires the declared major to equal the host major and the permission function to accept a constant `ParamSet` reference and return `MayChangeMask`. If `&P::validate_of` is a valid expression, it must supply the function returning `PluginCheck` from constant references to `ParamSet` and `ResolvedConfigView`. A missing, inaccessible or ambiguous member makes this expression invalid. In that case registration supplies `validate_none`, which returns two empty lists. The `--list plugins` field `validate_of` reports `no` for this fallback and `yes` for a distinct validator.

**Startup.** For each registered plug-in, the host creates a temporary object without calling `init`. It checks the ALG ID and required API version against the registration. The [algorithm registry](../../registry/alg.toml) must list the variant and agree with the [parameter declarations](#864-types-and-c-declarations) and nonempty layer mask. With the registry defaults and no classes, `requires_may_change_of` must read only valid parameters and return the mask declared in `meta()`. The host also checks `admission_release_rule` against the [string limits](#plugin-text).

After checking each plug-in, the host destroys any temporary object and restores the [floating-point control register](03_execution_semantics.md#eq-03-022). Any failure ends startup with `E-RES SELF_CHECK` before a run begins. If a plug-in function throws, the rest of the line reads `plug-in <ALG ID>: <function> threw: <text>`. The function is `factory`, `meta`, `policy` or `requires_may_change_of`. The text follows the [S2 message rules](10_scenarios.md#plugin-messages). If the exception supplies no text, the message ends at `threw`.

**Configuration stage S2.** The [configuration checks](../../src/core/config/plugin_views.cpp) collect diagnostics in the input order of `policy.plugins` before sorting the selection.

1. For each ID, report an absent registration or, if registered, a required minor above the host minor. For L1, L2 and L3 in turn, scan the IDs by registry layer and report each additional owner against the first. Then report a missing L1 if every ID is registered. If `policy.order` is supplied, require equal sorted ID lists with no repetition. All these failures are `E-CFG` (`CFG_PLUGIN`).
2. Visit each registered selection, even after list errors. Call `requires_may_change_of` on its resolved parameters. A failed call skips validation of this selection. On success, remove granted bits from the result. Report any remainder under `CFG_COMBINATION` in the order `K`, `SHED`, `REJECT`, followed by `mask` and the decimal value of any unnamed bits. Continue to validation even when bits were missing.
3. Call `validate_of` with the same parameters and the resolved view. On success, process its [validation result](#864-types-and-c-declarations). After the loop, stable-sort `policy.plugins` by lowest owned layer.

For **each** static call in S2, save MXCSR, the floating-point control and status register. After an exception restore the saved register and fail. On normal return compare the [control bits](03_execution_semantics.md#eq-03-022) (mask `0xFFC0`) with the saved bits. On a difference restore the saved register and fail. Finally fail on a forbidden read of parameters or configuration. Each failure produces `E-CFG` (`CFG_PLUGIN`) with a [message](10_scenarios.md#plugin-messages) that gives the reason.

**Run construction.** After S3 the host creates a fresh object for each selected plug-in. If a factory throws or returns no object, the run stops with `E-RES` (`PLUGIN_META`). This applies to every exception that escapes the factory, including a geometry domain error. The same rule covers an ALG ID or API version that differs from the registration and an empty layer mask.

The host orders the objects by [plug-in index](#862-policy-combinations-and-names) and selects the [interfaces](#861-layers). A missing layer interface, an invalid event mask or a nonempty `policy.order` that fails to list each selected ID exactly once also stops the run with `E-RES` (`PLUGIN_META`). Each declared counter starts at zero.

**Initialization.** At time 0 the host calls `init` in plug-in index order with the initialization context and resolved parameters. After the [call guard](#86b-errors) succeeds, a forbidden parameter read stops the run with `E-PLG` (`PARAM_ACCESS`) and a message that names the first such key.

Otherwise the host checks `meta()` against the selected variant, the permissions computed for the run, the allowed WCET range and the fields fixed at construction. The first failed check stops the run with `E-PLG` (`PLUGIN_META`) and a message that names the broken rule.

| Fields | Required after `init` |
|---|---|
| `variant`, `requires_may_change` | May change. Match `InitContext::alg_variant()` and the mask computed for this run, respectively. |
| `decision_kinds` | Keep the number, names and order. Each declared worst-case execution time (`wcet_us`) may change and must lie in [0, 10,000,000] µs, including when decision overhead is zero. |
| `alg_id`, `short_name`, `layers`, `api_required`, `l2_mode`, `events` | Equal to the construction copy, including the mode for objects without L2. |
| `uses_rng`, `reads_class_meta`, `admission_release_rule`, `citations` | Unchanged, including citation order. |
| `counters`, `params` | Unchanged lengths and order. Compare every counter name and integer flag, and all six fields of every parameter. |

**Author responsibilities.** The comparison checks that the usage flags and citation list stay unchanged. It cannot establish that the original declarations are correct. Declare use of random streams and class metadata. For `citations`, take the part before the first comma of each registry citation and keep each bibliography key once, in registry order. Copy the variant string during `init` if needed later. Keep metadata strings and spans valid until the host copies them.

**Initialized objects.** Once the checks pass, the host counts the object as initialized and uses its updated metadata for the rest of the run. The manifest records the host version in `plugin_api`. Its `plugins` array contains only initialized objects, in index order. Each entry gives the index, ALG ID, short name, variant, layers, required API, L2 mode where applicable and required permissions. It includes decision declarations with cost sources and bases, counters, usage flags and the admission release rule (null when empty). For `IPolicy` it adds `interface` equal to `POLICY` and event names in increasing bit order. An explicit order adds the zero-based position `order`.

**End of a run.** On normal completion, after ending the tracks at $`T_{end}`$, call `finalize` in initialization order. The default hook does nothing. Only after all calls succeed, emit `PLUGIN_COUNT` for every counter, including zeros, in plug-in index then declaration order. The event carries the index in `i1`, name in `tag` and sum in `f1`. The host hashes the same three values in a timeline `COUNT` record. An abort skips any remaining finalization calls.

### 8.6.6 Parameters

All five global keys enter the configuration hash. Each may come from a scenario, preset, campaign set or the command line.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `policy.plugins` | — | Selected ALG IDs | — | `array<string>` | `["ALG-EDF-v1"]` | — | Supply a complete baseline with one L1 owner | [A] | `EXPERIMENT` |
| `policy.order` | — | Optional permutation of the selected IDs | — | `array<string>` | None | — | Control which recipient sees a change first | [A] | `EXPERIMENT` |
| `policy.admission_defer_max_us` | — | Optional upper bound on a deferral | µs | `int64` | None | [1, 3600000000] | Bound the wait for an admission decision | [A] | `EXPERIMENT` |
| `plugins.error_mode` | — | Handling of action errors, with `LENIENT` experimental | — | `enum{STRICT, LENIENT}` | `STRICT` | — | Stop on a failed action by default | [A] | `EXPERIMENT` |
| `oracle.enabled` | — | Enable the experimental acceleration query | — | `bool` | `false` | — | Keep truth outside the standard interface | [A] | `EXPERIMENT · experimental` |

Omitted optional keys stay absent from the resolved configuration. If `policy.order` is absent, the [default recipient order](#86a2-hooks-and-timing) applies. If `policy.admission_defer_max_us` is absent, use the [default deferral limit](#admission-transitions). [CH09](09_scheduling_algorithms.md) gives the `alg.<s>` parameters and [8.13.2](#8132-wcet-provenance-keys) the sources of declared execution times.

**Record of INF-PLUGINAPI-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `STATIC` (default) links the registered plug-ins into the executable [A] so the build fixes the available factories (ADR-0046, ADR-0088). |
| Domain and errors | [Registration, configuration and metadata checks](#865-determinism-registration-and-versions), [action statuses](#86a1-actions) and [call failures](#86b-errors). |
| Random draws | `rng(index)` selects the [CH03](03_execution_semantics.md#inf-rng-v1) 3.6.1 stream for purpose 6 and the lowest owned layer. The plug-in chooses the unsigned 64-bit index and draw count. |
| Code | [Public API](../../include/pharos/plugin_api.hpp), [host](../../src/control/plugin_host/host.cpp), [contexts](../../src/control/plugin_host/contexts.cpp), [radar](../../src/control/plugin_host/radar_view.cpp), [timeline](../../src/control/plugin_host/timeline_view.cpp), [actions](../../src/control/plugin_host/actions.cpp), [accounting](../../src/control/plugin_host/accounting.cpp), [errors](../../src/control/plugin_host/errors.cpp). |
| Tests | [TV-RRM-014](#tv-rrm-014), [TV-RRM-025](#tv-rrm-025), [TV-RRM-026](#tv-rrm-026), [TV-RRM-027](#tv-rrm-027), [TV-RRM-028](#tv-rrm-028), [TV-RRM-030](#tv-rrm-030), [TV-RRM-031](#tv-rrm-031), [TST-RRM-025](#tst-rrm-025), [TST-RRM-026](#tst-rrm-026). |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 5-1 [P] for the tracking algorithm's choice of up to five dwells per revisit. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-024"></a>REQ-RRM-024 | Registration shall reject a different API major at compile time and S2 shall reject a selected plug-in requiring a higher minor. | With host 1.1, a 2.0 declaration fails the major assertion and selecting a 1.2 registration produces `CFG_PLUGIN` with both versions. | [bad_api_major.cpp](../../tests/unit/plugin_route/bad_api_major.cpp) CTest `pu_plugin_table_bad_api_major` and [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]` |
| <a id="req-rrm-025"></a>REQ-RRM-025 | The default L2 key and selection functions shall give the host NP-EDF order. | For six tracks over 1,000,000 µs, both defaults give exactly the host's sequence of (job ID, start time in µs) pairs in ID order. | [test_edf.cpp](../../tests/unit/rrm/test_edf.cpp) `[edf]` |

## 8.6a Layer hooks and actions

### 8.6a.1 Actions

An action takes effect in the call that makes it, so a later read in the same hook sees the change. The one exception is `reject` on the current offer, which ends the track only when the admission hook returns. The table lists the checks of each action. Apply them in order and stop at the first failure. The [call guard](#86b-errors) determines whether a returned error also stops the run.

In the table, *policy* means `PolicyContext` and *layer* means a separate layer context. For a role-specific policy action, check ownership first and return `ERR_FORBIDDEN_FOR_LAYER` if the object lacks the role. A layer context exposes only its own functions. A *current offer* is the nonzero track ID being handled by the *admission recipient*, which is the confirmation hook of the L3 owner ([8.6a.2](#86a2-hooks-and-timing)). It stays current through that call even if its [admission state](#admission-transitions) changes.

Here $`t`$ is `now()` and `id` is a track ID. A running look for a track is any running job for that ID other than search. “Visible” uses the [specified layer's read rule](#track-visibility) even for a policy with several roles. `request_look` returns a `RequestResult` containing the status and a job ID. Every other action returns `ApiStatus` directly. Success gives `OK`.

| Action and caller | Checks in order, with first failure | Effect on success |
|---|---|---|
| `request_look(request)` · L1 | Apply steps 2–12 of [8.2.2](#822-creation-constraints) after the ownership check. | Create a pending `TRACK` job and return its ID ([Algorithm 8.1](#alg-8-1)). |
| `update_pending(id, update)` · L1 | Apply steps 1–3 of [Algorithm 8.17](#alg-8-17). | Revise the same job without changing its mode or period. |
| `cancel_pending(id)` · L1 | Apply step 1 of [Algorithm 8.17](#alg-8-17). | Cancel the job with cause `PLUGIN` ([Algorithm 8.18](#alg-8-18)). The track remains admitted. |
| `submit_plan(entries)` · L2 | Timeline is not `PLANNED` → `ERR_FORBIDDEN_FOR_LAYER`. | [Unavailable in configured runs](#835-planned-explicit-plans-not-offered-in-this-version). |
| `defer_admission(id)` · policy L3 | 1. Outside this ID's offer → `ERR_ADMISSION_STATE` if deferred or live and admitted, otherwise `ERR_NO_TRACK`.<br>2. Admitted or marked for rejection → `ERR_ADMISSION_STATE`.<br>3. Already deferred → `OK` with no change. | Start one deferral and set its time limit. |
| `admit(id)` · policy L3 | 1. Neither the current offer nor deferred → `ERR_ADMISSION_STATE` if live and admitted, otherwise `ERR_NO_TRACK`.<br>2. Marked for rejection → `ERR_ADMISSION_STATE`.<br>3. No tracker view → `ERR_NO_TRACK`. | Remove any deferral and admit immediately. Outside this ID's offer, append the ID to the list awaiting confirmation callbacks. |
| `reject(id)` · layer L3 | 1. Outside this ID's offer → `ERR_FORBIDDEN_FOR_LAYER`.<br>2. Missing `REJECT` → `ERR_NOT_PERMITTED`. | Mark the offer for rejection. |
| `reject(id)` · policy L3 | 1. For the current offer, already admitted → `ERR_ADMISSION_STATE`. For any other ID, if not deferred → `ERR_ADMISSION_STATE` if live and admitted, otherwise `ERR_NO_TRACK`.<br>2. Missing `REJECT` → `ERR_NOT_PERMITTED`. | Remove any deferral. Mark the current offer for rejection or terminate a different deferred track immediately. |
| `drop(id)` · L3 | 1. In a policy context only, first test for deferral → `ERR_NOT_ADMITTED`. Then test membership in the list awaiting confirmation callbacks → `ERR_ADMISSION_STATE`.<br>2. Invisible to L3 → `ERR_NO_TRACK`.<br>3. Look running for the track → `ERR_ALREADY_STARTED`.<br>4. Missing `SHED` → `ERR_NOT_PERMITTED`.<br>5. Current offer → `ERR_FORBIDDEN_FOR_LAYER`. | Terminate immediately with `SHED`. |
| `set_timer(layer, delay, tag)` · `init`, or `set_timer(delay, tag)` · layer | 1. For an `IPolicy` object without `TIMER` → `ERR_NOT_SUBSCRIBED`.<br>2. Delay below 1 µs or at least $`2^{62}-t`$ → `ERR_OUT_OF_RANGE`.<br>3. In `init`, no overlap between the supplied layer bit and the object's layers → `ERR_FORBIDDEN_FOR_LAYER`. | Queue a [timer](#timer-delivery) for this object and the supplied or calling layer. |
| `set_timer(delay, tag)` · policy | 1. Missing `TIMER` → `ERR_NOT_SUBSCRIBED`.<br>2. Delay negative or at least $`2^{62}-t`$ → `ERR_OUT_OF_RANGE`.<br>3. Zero delay that would exceed the [chain limit](#timer-delivery) → abort with `E-PLG` (`PLUGIN_ZERO_TIMER_LIMIT`). | Queue a [timer](#timer-delivery) for the object. |
| `report_decision(kind)` · layer or policy | Index outside the object's decision list → `ERR_OUT_OF_RANGE`. | Pass plug-in index, kind, name, declared execution time and $`t`$ to [decision overhead](#mdl-rrm-decovh-v1). |
| `count(counter, value)` · layer, policy, `select_next` or `finalize` | 1. Zero-based index outside the object's counter list → `ERR_OUT_OF_RANGE`.<br>2. Nonfinite value → abort with `E-NUM` (`NONFINITE`).<br>3. Integer counter and value fractional or magnitude above $`2^{53}`$ → `ERR_OUT_OF_RANGE`. | Add the value to the run sum in binary64. These checks apply to the increment alone. |

A hook can edit several jobs or cancel one and request its replacement before the queue runs again.

### 8.6a.2 Hooks and timing

The event and interface determine **who receives a notification**. The [event queue](03_execution_semantics.md#inf-eventq-v1) and dispatch step determine **when it runs**. Within one item, the host calls the recipients in sequence. Each hook receives its [context](#864-types-and-c-declarations) by reference first. The table shows the remaining arguments in call order. For `IPolicy` the handler name is `on_` followed by the lowercase event name. Notification handlers return `void` and default to empty bodies. Views and outcomes are read-only, passed by reference unless a pointer or span is indicated.

| Event and subscription bit | When | Default role order and layer hooks | Arguments and exceptions |
|---|---|---|---|
| `init` | 0 µs before event processing | All objects in index order | `ParamSet`. No subscription. |
| `TRACK_CONFIRMED` · 1 | `HOOK_TRACK_CONFIRMED` at confirmation | L3, L1, L2. Layers L3 and L1 have `on_track_confirmed`. | `TrackView`. The L3 admission recipient goes first. Others wait for admission. |
| `LOOK_END` · 2 | `HOOK_LOOK_COMPLETE` at $`f_J`$ after look processing | L1, L3, L2. Layers L1 and L3 have `on_look_complete`. | For tracking outcomes the layer arguments are `LookOutcome` then `JobView`. For every job kind, policy `on_look_end` takes `JobView` then a `LookOutcome` pointer, null if no tracking outcome exists. |
| `JOB_DISCARDED` · 4 | `HOOK_JOB_DISCARDED` at unstarted job expiry | L1, L2, L3. Only layer L1 has `on_job_discarded`. | Discarded `JobView`. Only `TRACK` generates the item. Check that the track is still live and admitted before each call. |
| `TRACK_DELETED` · 8 | `HOOK_TRACK_DELETED` at termination | L1, L2, L3. All three layers have `on_track_deleted`. | `TrackId`, `EndReason` (1 through 7). Only the subscribed L3 owner hears of a track that ended while deferred. No item for rejection, failed initiation or scenario end. |
| `FRAME` · 16 | `FRAME_BOUNDARY` after the search manager handles it | L2, L3, L1. Layers L2 and L3 have `on_frame`. | Zero-based unsigned 64-bit frame number. Only scheduled search produces frame boundaries. |
| `TIMER` · 32 | `PLUGIN_TIMER` at the requested time | Only the object that set the timer, through `on_timer`. All three layers have that hook. | Unsigned 64-bit tag. Use the timer's layer for layer interfaces and `IPolicy` for a policy subscription, including timers from `init`. |
| `key` or `select_next` | Dispatch with a nonempty [eligible set](#eq-08-004) | Only the L2 owner, without subscription | `key` gets one `JobView` and the current time per job in ascending job ID order. `select_next` gets the whole span in that order and the current time once. Skip both for host dispatch. |
| `BEAM_IDLE` · 64 | After dispatch starts nothing while the antenna is free | L2, L1, L3. Only layer L2 has `on_beam_idle`. | Current time. |
| `finalize` | Normal [run end](#865-determinism-registration-and-versions) | All objects in index order | No additional arguments or subscription. |

**Building the recipient list.** For each event with a role order, visit those roles and their owners, skipping unowned roles. With `policy.order`, instead visit objects in that order and, within each object, its roles in the event's role order. Use the first two rules during the visits and the third on the completed list.

1. For layer interfaces append one recipient for each visited layer that has the named hook. An empty body still counts.
2. For `IPolicy` append a subscribed object only on the first of its roles, even if that layer lacks the corresponding layer hook. An unsubscribed object gets no call.
3. For confirmation move the L3 owner's admission recipient, if present, to the front without changing the relative order of the rest. This is the L3 layer call or the owner's one subscribed policy call. An L1 layer call on the same object stays a separate recipient.

With only layer interfaces and no explicit order, the host calls the applicable layers directly in the table's order. For example, if one object owns L1 and L3, a tracking outcome triggers its L1 call and then its L3 call. If that owner uses `IPolicy` and subscribes to `LOOK_END`, there is one call and the object chooses the order of its own actions.

**What a queued hook carries.** The four `HOOK_*` events are the class 4 items of the [event queue](03_execution_semantics.md#inf-eventq-v1). Such an item uses the time of its cause and version 0. Its entity is the track ID, or the job ID for a search completion. Payload word `a` identifies the saved arguments and [timer depth](#timer-delivery) until delivery. Words `b` and `c` default to zero. The hook record carries the actual track ID when nonzero, the job ID for completions and discards and the reason for deletions.

- On confirmation, copy the tracker's view and fill `pending` at creation. On completion with an outcome, copy that outcome with `view_after.pending` filled at creation, save the public view of the finished job and remember its ID. Later actions do not edit these arguments. A [context read](#track-visibility) gives the current state.
- A `TRACK` look always supplies an outcome item because its track [cannot end while it runs](#824-state-machine). For `INIT`, `CONFIRM` and `SEARCH`, queue `HOOK_LOOK_COMPLETE` only if at least one `IPolicy` subscribes to `LOOK_END`. Save the public job view, set `b` to 1 and `c` to the job ID.
- A deletion saves the ID and reason. For a track that ended while deferred, queue the item only if the L3 owner subscribes to `TRACK_DELETED` and set `b` to 1. A discard saves the track ID and discarded job view.

**Dispatch and idle.** The host calls neither `key` nor `select_next` on an empty set. A selection starts the job, so `select_next` runs at most once per microsecond. [Algorithm 8.4](#alg-8-4) gives the idle hook rule.

<a id="admission-transitions"></a>
**Admission.** The confirmation hook offers the track to L3. L3 can admit it, also by returning without a decision, reject it or, through `IPolicy`, defer the decision. The table gives the resulting state and the notifications that follow. A deferred track stays confirmed, so the tracker can still associate detections, make opportunistic updates where enabled and end the track under [CH07](07_tracker_track_management.md). The [read rules](#track-visibility) apply throughout.

| State before | Event or successful action | State and notification |
|---|---|---|
| Newly confirmed | Deliver the confirmation item. | Offer the track to the admission recipient if one exists. Without that recipient, admit a live track before any other call, including when the recipient list is empty. |
| `OFFERED` | Return without deciding. | Admit if still live. Continue with the remaining confirmation recipients and the original view. |
| Current offer | `admit` | Enter `ADMITTED` immediately. A combined L1 and L3 policy can request a look in this call. Repeated `admit` on this offer succeeds. The other recipients still get the original view, even if this call deferred and then admitted the track. |
| `OFFERED` | `defer_admission` | Enter `DEFERRED`. Repeating the action during this offer leaves the original time limit and queue item in place. If still deferred on return, stop confirmation delivery. |
| Current offer, including a deferral in this call | `reject` | Remove any deferral and leave a rejection mark. Repetition succeeds with one termination. On successful return from the guarded call terminate with `REJECT` and skip all remaining recipients. |
| `DEFERRED` after the offer | `admit` in a later policy hook | Enter `ADMITTED` at once. The remaining confirmation calls follow the admitting call's checks, before the next recipient of the surrounding event. |
| `DEFERRED` after the offer | `reject` in a later policy hook | Remove the deferral and terminate immediately with `REJECT`. Neither form of rejection produces a deletion callback or deletion history entry. |
| `DEFERRED` | Valid time limit reached | Remove the deferral. If the track still exists, admit it, record a warning and notify the remaining recipients as for a later `admit`. |
| `DEFERRED` | Tracker or scenario ends the track | Remove the deferral and count an undecided end. Omit deletion history. Apply the restricted deletion rule in the hook table. |
| `ADMITTED` | `drop` or another track end | Remove admission and update the [deletion history](#8154-timelineview). A successful `drop` ends service immediately with reason 7. |

**Deferred notifications.** A later admission never calls the admission recipient a second time, even when that policy also owns L1. Such an owner must arrange its own first tracking request. When a call admits several deferred tracks, notify recipients in admission order. Just before notifying each track's recipients, the host copies the track view and refreshes `pending`. An earlier recipient's changes are visible through the context while the remaining recipients receive the same copy. No second `HOOK_TRACK_CONFIRMED` item is created.

**Time limit.** Use [`policy.admission_defer_max_us`](#866-parameters) as the delay, or 1,000,000 µs if omitted. Each time a track is deferred, increment a host-wide unsigned 32-bit generation counter, initially zero. If the delay is strictly less than $`2^{62}-t`$, set the limit to $`t`$ plus the delay and queue `ADMISSION_TIMEOUT` there with the track ID as entity and the generation as version. Otherwise record `kNoTime` and queue nothing. A timeout is stale if the deferral is absent or its generation differs.

Under [CH03 queue order](03_execution_semantics.md#inf-eventq-v1), timers, job releases and expiries at the limit precede the timeout, which precedes scenario end. A decision at the limit can therefore make the timeout stale.

**Admission records.** An immediate decision without deferral produces no `TRACK_ADMISSION`. A deferral resolved in the same call still produces two rows. Report deferral and subsequent admission to the evaluator without advancing evaluation time. For rejection or shedding, notify the evaluator at termination and let it check the track before removal.

The following [`events.csv`](../../schemas/events.schema.toml) rows have no job ID. Each carries `track_id` except the timeout warning, which identifies the track in `tag`. A dash marks an empty field.

| Event | When written | `i1` | `i2` | `reason` or `tag` |
|---|---|---|---|---|
| `TRACK_ADMISSION` | A track is deferred, once per track | L3 owner index | Absolute limit or `kNoTime` | `reason` = `DEFER` |
| `TRACK_ADMISSION` | Decision on a deferred offer | L3 owner index | — | `reason` = `ADMIT`, `AUTO_ADMIT` or `REJECT` |
| `WARNING` (`W-PLG`) | After `AUTO_ADMIT` in either error mode | L3 owner index | 9 (`ERR_NOT_ADMITTED`) | `reason` = `ERR_NOT_ADMITTED`, `tag` = `admission_timeout:` followed by the decimal track ID |
| `TRACK_DELETE` | Termination by rejection or shedding | Consecutive missed detections | — | `reason` = `REJECT` or `SHED`, `tag` = L3 ALG ID if available |
| `TRACK_REJECT` | After `TRACK_DELETE` and the track end record on rejection | L3 index if configured | — | — |
| `TRACK_SHED` | After `TRACK_DELETE` and the track end record on a drop | L3 index if configured | — | — |

For `TRACK_DELETE`, `f1`, `f2` and `f3` give the existence probability, range standard deviation and angular standard deviation, respectively, when available. After `TRACK_REJECT` or `TRACK_SHED`, [cancel unstarted jobs](#alg-8-18) before any deletion hook. If one hook marks an offer for rejection and then sheds another track, the shed track's termination records come first.

Include `admission` in the manifest only if at least one deferral occurred. Count first deferrals in `deferred` and their outcomes in `admitted` (explicit), `auto_admitted`, `rejected` or `ended` (undecided at track end). These counts exclude decisions made without deferral.

<a id="timer-delivery"></a>
**Timers.** Each timer fires at most once. A successful request queues one `PLUGIN_TIMER` item at $`t`$ plus the delay with the plug-in index as entity and version 0. Word `a` holds the [tag](#86b-errors) and `c` the chain depth. Word `b` holds the layer bit for a layer or initialization call, or zero for a policy event call. [CH03](03_execution_semantics.md#inf-eventq-v1) orders simultaneous timers by plug-in index, then creation order.

A zero delay queues work for the same microsecond. The timer runs after the current delivery and before the next dispatch attempt. The following are fixed host limits and initial values, independent of configuration.

| Quantity | Rule |
|---|---|
| Initial depth | 0 for a positive-delay timer. Start each queue delivery and each idle notification at depth 0. A timer restores its payload depth and a class 4 hook restores the depth saved when its item was made. |
| Zero-delay depth | Store the current depth plus 1 in the new timer. Delivery carries that depth through the hooks it causes at the same time. Two zero-delay timers set in the same call have equal depth. |
| Maximum depth | 64. Attempting link 65 stops the run in either error mode before enqueue. Independent chains do not share this limit. The separate [CH03 step limit](03_execution_semantics.md#inf-eventq-v1) still applies. |

For example, suppose track 2 is offered at 500 µs and stays live beyond 25,500 µs. An L3 policy subscribes to confirmation and timers, and a separate L1 layer awaits admission. The L3 policy defers the track with `policy.admission_defer_max_us` set to 25,000 µs and sets a timer with delay 25,000 µs in the same hook. Both items fall at $`500+25{,}000=25{,}500`$ µs. If the timer admits track 2, the L1 confirmation follows the timer call and the timeout is stale. If the timer takes no action and nothing else intervenes, the timeout admits track 2 at the same time with a warning [D].

### 8.6a.3 Hook delivery and atomicity

A hook runs to return or failure without interruption by another hook, queue item or dispatch. The host keeps successful actions even if a later action fails. It delivers [deferred notifications](#admission-transitions) directly, so they can run between recipients of the current item.

<a id="algorithm-8-12"></a><a id="alg-8-12"></a>
**Algorithm 8.12 Hook delivery**

`CALL` invokes one recipient with the arguments in the [hook table](#86a2-hooks-and-timing) under the [guard](#86b-errors). On successful outermost return with admissions pending, the guard invokes `DRAIN`. `live(id)` below requires both admission and a current tracker view. Use the [recipient order](#86a2-hooks-and-timing) for each event.

```text
DELIVER(item)
    now ← item time, depth ← 0
    if item is a class 4 hook
        s ← saved arguments identified by a
        write the HOOK row, even with no recipients
        depth ← s.chain
        process the matching case below with id ← s.track
            HOOK_TRACK_CONFIRMED  → CONFIRM(id, s.view)
            HOOK_LOOK_COMPLETE    → COMPLETE(id, s, b ≠ 0)
            HOOK_TRACK_DELETED    → for each deletion recipient in order
                                        if b = 0 or recipient is the L3 policy object
                                            CALL it with id and s.reason
            HOOK_JOB_DISCARDED    → for each discard recipient in order
                                        if not live(id) then break
                                        CALL it with s.job
        reset depth to 0 and return
    if FRAME_BOUNDARY
        CALL each frame recipient in order with a and return after the list
    if ADMISSION_TIMEOUT
        id ← entity of item
        if absent from deferred or generation ≠ item version then return
        remove deferral
        if tracker has no view for id then return
        admit id, increment automatic count, record AUTO_ADMIT, warn
        append id to pending admissions, DRAIN and return
    if PLUGIN_TIMER
        p ← entity of item
        write PLUGIN_TIMER with i1 = p and i2 = signed interpretation of a
        depth ← c
        if p uses IPolicy
            if subscribed to TIMER then CALL its policy with a
        else CALL layer L1 for b = 1, L2 for b = 2, otherwise L3, with tag a
        reset depth to 0 and return

CONFIRM(id, view)
    if the list has an admission recipient
        current offer ← id
        try CALL that recipient with view
        finally clear current offer, propagating any exception
    if id has a rejection mark then
        remove the mark, terminate id with REJECT and return
    if id is deferred or the tracker has no view for id then return
    insert id in the admitted set
    NOTIFY(id, view)

NOTIFY(id, view)
    for each confirmation recipient except the admission recipient, in order
        CALL it with view

DRAIN
    if already draining then return
    mark draining, save current offer and clear it
    try
        for each id in the pending list in admission order, including new entries
            if not live(id) then continue
            copy the stored tracker view and refresh pending for id
            NOTIFY(id, copy)
    finally
        clear the list, unmark draining and restore the saved offer
        propagate any exception

COMPLETE(id, s, policy_only)
    copy outcome and job from s
    watch ← not policy_only and not outcome.deleted and live(id)
    for each look-end recipient in order
        if watch and not live(id) then break
        if policy recipient
            CALL it with job and (null if policy_only else pointer to outcome)
        else if not policy_only
            CALL the layer with outcome and job
```

The completion test distinguishes two endings. If the tracker deleted the track at look end, every applicable recipient still receives the outcome before the deletion item. If a recipient sheds the track of a live outcome, the host skips its remaining completion calls.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-017"></a>REQ-RRM-017 | The host shall deliver the applicable hooks at the times and in the recipient order of [8.6a.2](#86a2-hooks-and-timing). | [TV-RRM-014](#tv-rrm-014) checks layer order and zero L1 confirmation or deletion calls on rejection. Across two recipient orders and five admission cases, the admission recipient gets one offer at 500 µs. The others each get one call at 500, 1,000 or 25,500 µs on admission and zero on either rejection path. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv]` and [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` |
| <a id="req-rrm-018"></a>REQ-RRM-018 | The host shall complete each call without interleaving and expose its changes in the order of [Algorithm 8.12](#alg-8-12). | At 1,000 µs two edits precede the start of job 3 at that instant. Within a call, `pending_job` and `track` agree on the edited release, deadline and count. For three deferred admissions the observer receives IDs 8, 5, 3 in that order with the matching pending data in each view. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv][TST-RRM-025]` and [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy][admission]` |

## 8.6b Errors

A failed [action](#86a1-actions) that returns a status leaves the requested change unapplied. The plug-in receives the status in either mode. Read results such as a null track, an unavailable prediction or an [oracle status](#87-truth-barrier-and-the-oracle-exception) do not enter the action error handler. Exceptions and direct aborts follow the guard below.

**Returned errors.** A call is one invocation of one plug-in function, including `init`, `select_next` and `finalize`. Error handling starts afresh for each recipient, even within a single queue item.

| `plugins.error_mode` | At the failed action | On normal return from the function |
|---|---|---|
| `STRICT` | On the first failure in this call, write `PLUGIN_ERROR`. Mark the call failed. Return each status and process later actions as usual. | Abort at the call time with `E-PLG` (`PLUGIN_ERROR`) unless the fatal timer check takes precedence. The message names the first failed action and its status. |
| `LENIENT` | Write a `W-PLG` warning for each failed action. | Continue through the remaining checks. |

Selecting `LENIENT` sets `flags.plugin_lenient` and `flags.exploratory` in the manifest. The reasons include `PLUGIN_LENIENT` and `EXPERIMENTAL_VARIANT` even if no action fails.

**Call guard.** The host guards initialization, event hooks, dispatch functions and finalization. The [static checks](#865-determinism-registration-and-versions) have their own error path. A plug-in must let exceptions from context operations reach the host. The following steps give the order in both modes.

| Step | Operation and first stopping condition |
|---|---|
| 1. Before entry | Require MXCSR masked with `0xFFC0` to equal `0x1F80` ([EQ-03-022](03_execution_semantics.md#eq-03-022)). On mismatch skip the call and abort from `ENGINE` with `E-RES` (`MXCSR_ENGINE`). |
| 2. Invoke | Save the enclosing call. Record the plug-in index and hook name and clear both failure flags. Invoke the function. On any exception restore the enclosing call and take the exception path below, skipping steps 3–6. |
| 3. Normal return | Restore the enclosing call. |
| 4. Fatal and strict checks | If the fatal timer flag is set, abort with `E-PLG` (`PLUGIN_ZERO_TIMER_LIMIT`), even if the plug-in caught the original abort. Next apply the `STRICT` return rule. |
| 5. After return | Require the same MXCSR bits as at entry. A mismatch now aborts from `PLUGIN` with `E-PLG` (`MXCSR_PLUGIN`). |
| 6. Admissions | On outermost return with pending admissions, run `DRAIN` in [Algorithm 8.12](#alg-8-12). |

**Exception path.** Propagate `RunAbort` unchanged. Convert `geo::DomainError`, `rng::DomainError` and `records::EncodeError` to `E-NUM` with the exception's rule, the call time and source `PLUGIN`. All other exceptions escaping the guarded function, including `std::bad_alloc`, write `PLUGIN_ERROR` and abort with `E-PLG` (`PLUGIN_EXCEPTION`). A preceding failed action can therefore leave an action diagnostic even when a different rule stops the run.

For a converted error, `<ID> <hook>: ` precedes the required condition or, if a record could not be encoded, its location and index. For `PLUGIN_EXCEPTION` the message is `<ID> threw in <hook>: <text>`, with the text cut as in the [S2 messages](10_scenarios.md#plugin-messages). If the exception supplies no text, the message ends at the hook name. Each message has at most 200 bytes. An ID of more than 80 bytes and a text without enough room are cut and end with `...`, so that the rest of the message stays whole. The [manifest](12_logs_manifest.md) puts the rule in front of either message.

**Checks outside the guard.** After `init`, apply the [parameter and metadata checks](#865-determinism-registration-and-versions). After `key` or `select_next`, apply the [dispatch checks](#mdl-rrm-dispatch-v1) in either error mode.

**Event log.** In `events.csv`, the following diagnostics have source `PLUGIN` and `i1` equal to the plug-in index. The action tag joins hook and action names with a colon, for example `on_timer:request_look`.

| Cause | Event and code | Other fields |
|---|---|---|
| First strict action error | `PLUGIN_ERROR`, `E-PLG` | `reason` is the [status token](#864-types-and-c-declarations), `tag` the action tag. |
| Lenient action error | `WARNING`, `W-PLG` | `reason` is the status token, `i2` its number and `tag` the action tag. |
| Zero-delay limit | `PLUGIN_ERROR`, `E-PLG` | Set the fatal flag before writing. Write once per call for this cause with `reason` equal to `ZERO_TIMER_LIMIT` and the action tag for `set_timer`. |
| Other exception converted to `PLUGIN_EXCEPTION` | `PLUGIN_ERROR`, `E-PLG` | `reason` is `EXCEPTION` and `tag` is the hook name alone. |

With `logging.level` set to `L1` or higher, the log includes these diagnostics, [admission records](#admission-transitions) and `PLUGIN_COUNT`. Hook, frame and `PLUGIN_TIMER` rows require `logging.level` set to `L3`. Here `L1` and `L3` are log levels. The timer row preserves the tag's 64 bits in signed `i2`, so tags from $`2^{63}`$ through $`2^{64}-1`$ appear negative.

For a run abort with an error code, the log writes `ERROR` with that code and the stopping rule in `reason`, then `RUN_END` with the run status. `E-PLG`, `E-NUM` and `E-RES` map to `ABORT_PLUGIN`, `ABORT_NUMERIC` and `ABORT_RESOURCE`, respectively. `run.stop.t_us` uses the engine time. Before the first instant, including an initialization failure, this is −1 and the two final rows use 0 µs. During finalization it is $`T_{end}`$. A failed finalization prevents the [counter output](#865-determinism-registration-and-versions).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-019"></a>REQ-RRM-019 | The host shall enforce the role and call restrictions in [8.6a.1](#86a1-actions). | Under `LENIENT`, layer rejection at look completion and plan submission both return `ERR_FORBIDDEN_FOR_LAYER`. An L1-only policy gets that status and five warnings for five calls requiring other roles. Rejecting an already admitted track outside its offer gives `ERR_ADMISSION_STATE`. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][TST-RRM-002]` and [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` |
| <a id="req-rrm-020"></a>REQ-RRM-020 | The host shall apply the ordered guard above to returned action errors and exceptions. | A duplicate request at 1,500,000 µs gives one strict error and `E-PLG` at that time or one lenient warning and completion of job 1. A runtime exception at 1,000 µs gives `PLUGIN_EXCEPTION` in both modes. A geometry domain error gives `E-NUM` (`GEO_R_MIN`) with no `PLUGIN_ERROR` row. In both modes the timer chain stops at 5,000 µs after 64 timer calls, even if the hook catches the abort. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][TST-RRM-002]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` and [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` |
| <a id="req-rrm-021"></a>REQ-RRM-021 | The host shall stop the run when `select_next` returns an ID outside the eligible set, on every timeline, or chooses no job from a nonempty set under `WORK-CONSERVING`. | Under `WORK-CONSERVING`, an empty result and unlisted job 999 each produce `E-PLG` at 0 µs. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][TST-RRM-002]` |
| <a id="req-rrm-036"></a>REQ-RRM-036 | The host shall allow all three actions by default and return `ERR_NOT_PERMITTED` at the [permission check](#863-prohibited-actions-and-policy_may_change) for a withheld action. S2 shall reject a configuration that withholds a required permission. | With the defaults, a change of dwell count, a drop and a rejection return `OK`. With `[]`, two requests to change the dwell count, a drop and a rejection give four denials and four warnings. Policy calls also check rejection while deferred. Withholding `K` when Static requires it produces one `CFG_COMBINATION` diagnostic. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][TST-RRM-002]`, [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` and [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]` |

## 8.7 Truth barrier and the oracle exception

A policy schedules observations from estimates and recorded activity. The public interface gives it no target ID, cue-to-target mapping, true trajectory, true radar cross section, unassociated detection list or evaluation verdict. The one experimental truth query returns an acceleration vector for a visible track.

**Data available to a policy.** The tracker supplies observations and estimates through `TrackView`, `LookOutcome` and the [planning queries](#864-types-and-c-declarations). The evaluator receives the sensor's truth data separately, while the tracker receives the look return. The policy sees the resulting outcome as specified in the [hook table](#86a2-hooks-and-timing). Class ID, weight, acceleration bounds and speed bounds in `TrackView::cls` are scenario metadata. The manifest records the plug-in's declaration `reads_class_meta`.

The radar and timeline expose resolved radar settings, job views, antenna use and history. They supply no direct query for the run end or target count. Track IDs and [visibility](#track-visibility) apply to tracker reads, including the acceleration query.

**Configuration boundary.** S2 builds `ResolvedConfigView` for `validate_of` from resolved leaves only. The following table gives the complete set of readable paths. Class names remain available through [8.6.4](#864-types-and-c-declarations).

| Path | Inclusion rule |
|---|---|
| `site`, `geo`, `radar`, `radar_control`, `search`, `tracker`, `track_mgmt`, `track_class`, `policy`, `plugins`, `alg` | Include schema-matched leaves of the indicated top-level section with their schema type. Exclude `policy.name`. |
| `models` | Include string values only for paths whose part after `models.` begins with `MDL-RAD-`, `MDL-GEO-`, `MDL-RRM-`, `MDL-TRK-`, `MDL-PLN-` or `ALG-`. |

Thus validation can read other algorithms' resolved parameters but cannot read `run.end_us`, `oracle.enabled`, the target definitions or evaluation settings. A `has` probe on an excluded key returns false. A getter flags an access violation.

**Build boundary.** The [plug-in target](../../cmake/SimPlugins.cmake) compiles plug-ins with an include tree that omits host services. The [world interface](../../src/world/world_api.hpp) and [host oracle interface](../../src/core/oracle_access.hpp) stop compilation when included by a plug-in. These are build checks. The plug-in runs in the host process.

**Experimental acceleration.** `oracle.enabled` permits `oracle_accel(id, t)` in any read context. Configuration rejects enabling it with `meta.purpose` equal to `DEMO` (`E-CFG`, `CFG_COMBINATION`). The [host](../../src/control/plugin_host/contexts.cpp) and the [oracle adapter](../../src/app/oracle_access_impl.cpp) apply these checks in order. Each error returns the indicated `ApiStatus` and three quiet NaNs.

| Step | First matching condition | Result |
|---|---|---|
| 1 | The switch is off or the host has no oracle service. | `ERR_NOT_PERMITTED` |
| 2 | The requested time exceeds `now()`. | `ERR_OUT_OF_RANGE` |
| 3 | The calling context cannot see the track. | `ERR_NO_TRACK` |
| 4 | The evaluator has no live track record with a bound target for this ID. | `ERR_NO_TRACK` |
| 5 | The bound target is not alive at the requested time. Its lifetime includes spawn time and excludes stop time. | `ERR_NO_TRACK` |
| 6 | All checks pass. | `OK` and the [true acceleration](05_target_models.md#mdl-tgt-truthgrid-v1) in east, north and up order, in m/s². |

The evaluator supplies its **current binding** for the track. The host uses the requested time for the target query and tests only the upper time bound in step 2. A future query thus fails before a hidden track is looked up, while disabling the oracle takes precedence over both checks.

Enabling the oracle sets `flags.oracle` and `flags.exploratory` even if the policy never calls it. The manifest includes `oracle.enabled` in `flags.experimental_marks` and `ORACLE` and `EXPERIMENTAL_VARIANT` in `flags.exploratory_reasons`. An exploratory run can still finish and be scored.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-022"></a>REQ-RRM-022 | The plug-in build shall omit host services from its include roots and reject direct inclusion of the host oracle interface. | Two compiler diagnostics match the [CTest patterns](../../cmake/units/rrm.cmake), `C1083` for `core/services.hpp` and the plug-in boundary error for `src/core/oracle_access.hpp`. | [bad_host_include.cpp](../../tests/unit/plugin_route/bad_host_include.cpp) `pu_plugin_include_host` and [bad_oracle_include.cpp](../../tests/unit/plugin_route/bad_oracle_include.cpp) `pu_plugin_include_oracle` |
| <a id="req-rrm-023"></a>REQ-RRM-023 | The host shall return acceleration only when the oracle is enabled and the ordered checks succeed. | With a fixed oracle at 1,000 µs, all three disabled queries give `ERR_NOT_PERMITTED`. When enabled, the current visible query gives `OK` and exactly 3 m/s² up, a query at 1,001 µs gives `ERR_OUT_OF_RANGE` and a hidden ID gives `ERR_NO_TRACK`. | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |

## 8.8 Search-load model (MDL-RRM-SEARCH-v1)

<a id="mdl-rrm-search-v1"></a>
### MDL-RRM-SEARCH-v1 Search load

Search uses beam time but produces no detections. The [cue model](05_target_models.md#mdl-tgt-cue-v1) supplies the first position reports instead, even when search is disabled.

This separation lets a comparison vary the time available for tracking while keeping cue times fixed [A] (ADR-0012).

`models.MDL-RRM-SEARCH-v1` selects how search uses the antenna. The phase $`\phi_s`$ is an offset from run start. If $`\phi_s\ge T_{end}`$, neither a frame nor a block starts.

| | [`SCHEDULED`](#881-scheduled) | [`RESERVED`](#882-reserved) |
|---|---|---|
| Required inputs | Frame length $`T_f`$ and number of dwells $`n_s`$ | Block length $`B_s`$ and period $`P_s`$ |
| Unit of work | A `SEARCH` job for one cell competes with other jobs at dispatch. | A block excludes all jobs for a fixed interval. |
| First release or block | The first frame opens and cell 0 releases at $`\phi_s`$. | The first block starts at $`\phi_s`$. |
| Deadline | One frame after each release | No job or deadline |
| Run boundary | A look must fit in the time left. | A block can extend past run end. Only the part inside the run counts. |

`NONE` creates neither search jobs nor blocks. For the variant code and timing fields returned by `RadarView::search()`, see [8.6.4](#864-types-and-c-declarations).

### 8.8.1 `SCHEDULED`

A *cell* is a recurring search task indexed by $`c`$. The host spreads the first releases of these tasks evenly across one frame.

Each job then has a full frame to finish, even when the next cell releases much sooner.

<a id="eq-08-024"></a>
**EQ-08-024 Search jobs** [A] to give each cell a full frame for service (ADR-0089)

```math
\begin{aligned}
T_s&=T_f/n_s,\qquad C_s=t_{\min}+t_{sw},\qquad D_s=T_f,\\
r_{c,0}&=\phi_s+cT_s,\quad 0\le c\lt n_s,\qquad
d_{c,q}=r_{c,q}+D_s .
\end{aligned}
```

Here $`T_s`$ is the interval between adjacent first releases (`SearchInfo::period_us`), $`C_s`$ the cost of one shortest dwell plus a switch and $`D_s`$ its relative deadline. The job index $`q`$ starts at zero within each cell.

$`T_s`$ must be a whole number of µs strictly greater than $`C_s`$ ([8.16.3](#8163-e-cfg-combinations)).

**Frame events.** At $`\phi_s+mT_f`$, starting with frame $`m=0`$, process `FRAME_BOUNDARY` in this order.

1. Record `FRAME_BOUNDARY` with the frame index.
2. In frame 0 only, request the first job of **every** cell in increasing $`c`$, including cells whose first release falls at or beyond run end.
3. Compute $`\phi_s+(m+1)T_f`$ and enqueue the next boundary only if it precedes $`T_{end}`$.
4. Deliver `on_frame(m)` to the layer and subscribed policy recipients in [hook order](#86a2-hooks-and-timing). At the first boundary the requests already exist, while their `JOB_RELEASE` events have yet to run.

<a id="alg-8-7"></a>
**Algorithm 8.7 SEARCH_NEXT**

Create one successor when a cell's job [completes](#alg-8-6). Frame boundaries do not wait for jobs.

| Predecessor in cell $`c`$ | Release $`r_{c,q}`$ |
|---|---|
| None | $`r_{c,0}`$ from [EQ-08-024](#eq-08-024) |
| `DONE` | $`\max(d_{c,q-1}, f_{c,q-1})`$ |

Set $`r^{req}_J=r_J=r_{c,q}`$ and compute $`d_J`$ by [EQ-08-024](#eq-08-024). Search jobs have no expiry.

Use `EXPLICIT` mode with `period_us` and `latest_start_us` set to `kNoTime`, track ID 0, task ID and `search_cell` both equal to $`c`$, one dwell, `radar.waveform.id` and `search.weight`. [Algorithm 8.1](#alg-8-1) queues the release at $`\max(t,r_J)`$.

A dispatched search job produces `LOOK_START` and `LOOK_END` but no pointing calculation, dwell command, sensor call or tracker update. At completion, first request the successor, then queue the [completion notification](#86a2-hooks-and-timing) if a policy subscribes.

Even a search look that finishes exactly at $`T_{end}`$ creates a successor. It remains [unserved](#824-state-machine).

### 8.8.2 `RESERVED`

A [reserved block](#eq-08-005) occupies the antenna directly, without a frame hook or a dispatch key.

A look can finish exactly when the block starts. If it would finish later, the [fit test](#eq-08-004) excludes it from dispatch, while a [decision hold](#eq-08-031) can use the remaining time and resume after the block.

[Algorithms 8.10](#alg-8-10) and [8.11](#alg-8-11) give the events at its two ends.

### 8.8.3 Search occupancy

The *nominal share* $`\rho_s`$ is the fraction of a full frame or period requested for search. PHAROS calculates it from the declarations.

<a id="eq-08-025"></a>
**EQ-08-025 Nominal search occupancy** [D]

```math
\rho_s=
\begin{cases}
n_s C_s/T_f & \text{SCHEDULED},\\
B_s/P_s & \text{RESERVED},\\
0 & \text{NONE}.
\end{cases}
```

Form the numerator and denominator in integer µs, then convert each to binary64 and divide once. The [grid checks](#8163-e-cfg-combinations) ensure $`\rho_s\lt1`$.

For tracking tasks with a fixed cost $`C_i`$ and period $`T_i`$, the declared load is $`\hat U=\rho_s+\sum_i C_i/T_i`$. The sum excludes acquisition and confirmation. A value below 1 alone does not guarantee deadlines. For fixed reservations, use the [reserved-block bound](#eq-08-022). [Section 8.15.2](#8152-nominal-utilization) defines the demand from actual requests.
If the cost varies by range, use an upper bound for the deadline test. The [scenario load estimate](10_scenarios.md#eq-10-019) instead selects a duration from each target's true range at each grid time.

**Realized search occupancy** is the sum of `OCC_SEARCH_FRAC` and `OCC_RESERVED_FRAC` ([CH11 EQ-11-031](11_evaluation_metrics.md#eq-11-031)). It includes the full cost of each completed search look, including its switch, and the elapsed portions of reserved blocks. [Section 8.15.1](#8151-beam-time-accounting) explains how the timeline separates these times.

Even when every look meets its deadline, the phase and the final partial frame or block can make this fraction differ from $`\rho_s`$. Waiting under load can reduce service of scheduled search further.

For example, take a 12,000 µs run with no other work, $`t_{\min}=1{,}000`$ µs, $`t_{sw}=0`$ and $`\phi_s=6{,}000`$ µs. Both choices below request 40% of the antenna time [D].

| Choice | Service in the interval (µs) | Realized share |
|---|---|---|
| `SCHEDULED`, $`T_f=10{,}000`$ µs, $`n_s=4`$ | Jobs released at 6,000, 8,500 and 11,000 start immediately. The fourth job has release time 13,500. | $`3{,}000/12{,}000=25\%`$ |
| `RESERVED`, $`P_s=10{,}000`$ µs, $`B_s=4{,}000`$ µs | One block from 6,000 to 10,000 | $`4{,}000/12{,}000=33\frac{1}{3}\%`$ |

### 8.8.4 Parameters

The first two keys describe `SCHEDULED` and the next two `RESERVED`. Both use the phase. The schema accepts the weight for every variant, but only a search job uses it.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `search.frame_us` | $`T_f`$ | Search frame length | µs | `int64` | None; required if `MDL-RRM-SEARCH-v1 = SCHEDULED` | [1000, 600000000] | Set the cell revisit period (ADR-0012) | [A] | `EXPERIMENT` |
| `search.dwells_per_frame` | $`n_s`$ | Search cells per frame | — | `int64` | None; required if `MDL-RRM-SEARCH-v1 = SCHEDULED` | [1, 1000000] | Vary demand at a given frame length (ADR-0012) | [A] | `EXPERIMENT` |
| `search.block_us` | $`B_s`$ | Length of each block | µs | `int64` | None; required if `MDL-RRM-SEARCH-v1 = RESERVED` | (0, inf) | Set the uninterrupted reservation (ADR-0012) | [A] | `EXPERIMENT` |
| `search.block_period_us` | $`P_s`$ | Interval between block starts | µs | `int64` | None; required if `MDL-RRM-SEARCH-v1 = RESERVED` | [2000, 600000000] | Set how often capacity is reserved (ADR-0012) | [A] | `EXPERIMENT` |
| `search.phase_us` | $`\phi_s`$ | First frame or block start | µs | `int64` | 0 | [0, 600000000] | Start at the run origin by default (ADR-0012) | [A] | `EXPERIMENT` |
| `search.weight` | — | Search-job weight | — | `float64` | 1.0 | (0, 100] | Give a search job unit weight by default (ADR-0089) | [A] | `EXPERIMENT` |

**Record of MDL-RRM-SEARCH-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `SCHEDULED` (default) makes search compete at dispatch. `RESERVED` protects its share in fixed blocks and `NONE` removes the load. |
| Domain and errors | [Invalid grid](#8163-e-cfg-combinations) gives `E-CFG` (`CFG_SEARCH_GRID`). A missing or non-search predecessor ID at search completion, or a failed block start check, gives `E-RES` (`INTERNAL`). |
| Numerical method | [Checked time arithmetic](03_execution_semantics.md#inf-time-v1) applies before the run boundary check. An invalid product or time gives `E-RES` (`TIME_OVERFLOW`). |
| Deviations | PRM-801 exempts search from the minimum revisit clamp. PRM-804 represents multi-target search by its load. |
| Code | [search_manager.cpp](../../src/control/rrm/search_manager.cpp), [release_rule.cpp](../../src/control/rrm/release_rule.cpp), [dispatcher.cpp](../../src/control/rrm/dispatcher.cpp), [timeline.cpp](../../src/control/rrm/timeline.cpp) |
| Tests | [TV-RRM-006](#tv-rrm-006), [TST-RRM-015](#tst-rrm-015) |
| Sources | [Ghosh et al. (2004)](C_references.md#ghosh2004integrated), sec. 5.1, table 2, for one dwell per search beam per period [P]. [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 5-1, for dwell duration and the first report [P]. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-026"></a>REQ-RRM-026 | `SCHEDULED` search shall set releases and deadlines by [EQ-08-024](#eq-08-024) and [Algorithm 8.7](#alg-8-7). | Exact cell IDs and zero error in release, deadline, start and end times (µs) for 11 selected jobs in [TV-RRM-006](#tv-rrm-006). Five starts and zero dwell commands in the search-only case. A separate case holds the antenna for 5 ms. For both a late start and a late finish, the next job is released at completion, 6 ms, with no discard. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` |
| <a id="req-rrm-027"></a>REQ-RRM-027 | Each [reserved block](#eq-08-005) shall keep the antenna in `RESERVED` and exclude looks and decision holds throughout its interval in the run. | Zero overlap at the tested boundaries. The final partial block contributes 500 µs. | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[TST-RRM-005]` checks look timing, [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` checks split holds and [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` checks truncation. |

## 8.10 Threshold management (MDL-RRM-PFA-v1)

<a id="mdl-rrm-pfa-v1"></a>
### MDL-RRM-PFA-v1 $`P_{fa}`$: a control-software constant shared by all policies

To compare policies at the same detector setting [A], PHAROS fixes the design false-alarm probability $`P_{fa}`$ per range bin per decision for the run (ADR-0042). The policy chooses the number of dwells within the scenario's limits. The host selects the threshold for that count.

The [look rule](06_radar_sensor_model.md#eq-06-061) defines the decision interval. `BLAIR-OR` tests each dwell separately, while noncoherent integration (`NCI`) tests the sum once per look.

<a id="eq-08-028"></a>
**EQ-08-028 Commanded threshold** [D]

```math
\eta_J=
\begin{cases}
-\ln P_{fa} & \text{BLAIR-OR},\\
Q^{-1}(k_J,P_{fa}) & \text{NCI}.
\end{cases}
```

Here $`\eta_J`$ is the linear threshold for job $`J`$. The first branch is the [single-dwell threshold](06_radar_sensor_model.md#eq-06-043). The second solves $`Q(k_J,\eta_J)=P_{fa}`$ for $`\eta_J`$ using the [unit-scale gamma upper tail](06_radar_sensor_model.md#eq-06-044) with shape $`k_J`$.

At initialization, fill the table in increasing dwell count from 1 through `radar.max_dwells_per_look` ($`k_{max}`$). At the start of a `TRACK`, `INIT` or `CONFIRM` look, use the job's current $`k_J`$ and copy the same entry into every `DwellCommand.threshold_lin`, even with false alarms `OFF`. A `SEARCH` look skips the lookup.

A plug-in reads the configured probability with `RadarView::pfa()` and the table with `threshold_lin(k)`. The latter returns a quiet NaN for $`k`$ outside $`[1,k_{max}]`$.

For example, these are the entries at $`P_{fa}=10^{-6}`$ and $`k_{max}=5`$ (both defaults), rounded to six decimal places [D]. The [table in 6.7](06_radar_sensor_model.md#mdl-rad-detect-v1) gives examples for other probabilities. The run manifest preserves the binary64 values in `tables.eta_k[].eta_hex`.

| Look rule | $`k_J=1`$ | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|
| `BLAIR-OR` | 13.815511 | 13.815511 | 13.815511 | 13.815511 | 13.815511 |
| `NCI` | 13.815511 | 16.688421 | 19.129168 | 21.350457 | 23.431523 |

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar_control.pfa_lin` | $`P_{fa}`$ | Design false-alarm probability per bin decision | — | `float64` | 1.0e-6 | [1.0e-12, 1.0e-2] | [MathWorks (2026)](C_references.md#mw-mpar-sat-example), search and track example, and [MathWorks (2026)](C_references.md#mw-multibeam-example), multibeam example | [P] | `REFERENCE` |

**Record of MDL-RRM-PFA-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `DECLARED` (default, only variant) uses the experiment's probability. |
| Domain and errors | An out-of-range setting gives `E-CFG` (`CFG_RANGE`). S2 rejects the dwell count of a used class, an active EDF band or an initialization look above $`k_{max}`$ with `E-CFG` (`CFG_CROSS_KEY`). A count outside $`[1,k_{max}]`$ at dispatch gives `E-RES` (`INTERNAL`). |
| Numerical method | `NCI` uses [N4](03_execution_semantics.md#eq-03-034) with `q_inverse`. [Inversion errors](06_radar_sensor_model.md#mdl-rad-detect-v1) stop table construction with `E-NUM`. |
| Deviations | PRM-619 removes the choice of threshold for each dwell set available in [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-7 and 5-1 [P]. |
| Code | [threshold.cpp](../../src/control/rrm/threshold.cpp), [dispatcher.cpp](../../src/control/rrm/dispatcher.cpp) |
| Tests | [TST-RRM-016](#tst-rrm-016) for the host table and [TV-RAD-015](06_radar_sensor_model.md#tv-rad-015) for the sensor calculation. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-029"></a>REQ-RRM-029 | The host shall set every dwell-command threshold by [EQ-08-028](#eq-08-028), independently of policy. | For five probabilities and counts 1 through 5, `NCI` agrees with the full-precision CH03 TV-EXE-008 values to relative `1e-12` and `BLAIR-OR` equals `-std::log(pfa)` exactly. | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm]` checks the table. [test_rows.cpp](../../tests/unit/rrm/test_rows.cpp) `[rrm][rows]` checks selected recorded thresholds. |

## 8.11 Missed detections (MDL-RRM-RELOOK-v1)

<a id="mdl-rrm-relook-v1"></a>
### MDL-RRM-RELOOK-v1 Policy response to a missed detection

The tracker reports `LookOutcome.detected = false` to the [completion hook](#86a2-hooks-and-timing) when it assigns no detection to the observed track. For a track still in service, L1 decides whether to look again. The host creates, moves or removes no job in response to the missed detection.

For example, suppose a look starts at $`s_q=2{,}000{,}000`$ µs and finishes at 2,001,000 µs with no detection. With $`T_{min}=100{,}000`$ µs and no pending job, L1 can request one dwell in `EXPLICIT` mode with release $`s_q+T_{min}=2{,}100{,}000`$ µs and a deadline of its choice, say 2,200,000 µs. This is the earliest release allowed by the [spacing rule](#eq-08-002). [Dispatch](#eq-08-004) determines the actual start.

**Record of MDL-RRM-RELOOK-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `NOMINAL` leaves the next request to the policy [A]. |
| Domain and errors | A missed detection on a `TRACK` look. Any new request is subject to the [usual checks](#822-creation-constraints). |
| Code | [host.cpp](../../src/control/plugin_host/host.cpp) |
| Tests | [TST-RRM-025](#tst-rrm-025) |
| Sources | [Kirubarajan et al. (1998)](C_references.md#kirubarajan1998immpdaf), sec. II-E, p. 1122, give a 0.1 s revisit after a scan without a measurement [P]. This matches the default $`T_{min}`$. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-030"></a>REQ-RRM-030 | If the track stays in service after a missed detection on a `TRACK` look, the queue shall contain exactly the jobs left by the policy. | With no request the queue is empty. With one pending request its ID, release, deadline, dwell count and optional expiry agree with the policy actions. | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) and [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[TST-RRM-025]` |

## 8.12 Host jobs and track management (MDL-RRM-HOSTJOB-v1)

<a id="mdl-rrm-hostjob-v1"></a>
### MDL-RRM-HOSTJOB-v1 Release, deadline and dwell count for host acquisition/initialization/confirmation looks

The host supplies `INIT` and `CONFIRM` jobs until confirmation, so a track consumes beam time before admission. Each [cue](05_target_models.md#mdl-tgt-cue-v1) starts a track and queues `TRACK_INIT` in the same microsecond.

On `TRACK_INIT`, record initiation and request the first `INIT` job.

<a id="eq-08-030"></a>
**EQ-08-030 Host jobs** [A] to space successive looks from actual service and give both kinds the same deadline window (ADR-0087)

```math
r^{req}_1=t_c,\qquad r^{req}_{n+1}=s_n+T_{min},\qquad
d_n=r^{req}_n+D_{acq},\qquad k_n=k_{init}.
```

Here $`t_c`$ is the processing time of `TRACK_INIT` and $`n`$ counts host jobs for this track across both kinds. The next request uses the preceding job's start $`s_n`$. The relative deadline $`D_{acq}`$ and dwell count $`k_{init}`$ are fixed for the run.

Use `EXPLICIT` with the [minimum revisit clamp](#eq-08-002) and no expiry. A host job can start after its deadline if it still passes the [fit test](#eq-08-004). Set both track and task ID to the track ID, inherit its class weight and use `radar.waveform.id`.

Host jobs compete under the [same dispatch rule](#mdl-rrm-dispatch-v1) as policy jobs, with the [track ID masked](#track-visibility).

**At each host `LOOK_END`**, the track manager decides whether to request another job before the [completion hooks](#86a2-hooks-and-timing) run. [CH07 7.7](07_tracker_track_management.md#77-initiation-and-confirmation) defines acquisition and confirmation.

1. **Acquire.** Count one `INIT` look and take at most one position fix, from the first assigned detection without `domain_warn`. The cue does not count toward `track_mgmt.n_init`. Reaching this many fixes completes acquisition, even on the last allowed look. Otherwise end the track with `INIT_FAIL` at `track_mgmt.init_max_looks` or request another `INIT`.
2. **After acquisition**, `models.MDL-TRK-CONFIRM-v1` decides what follows. `IMMEDIATE` (default) confirms the track at once. The experimental rules `M-OF-N` and `EXISTENCE` request a `CONFIRM` job.
3. **On each `CONFIRM` look**, count a hit if the track receives at least one detection. Apply the confirmation test before the failure test below. On failure end the track with `INIT_FAIL`. If neither test passes, request another `CONFIRM`.

| Rule | Confirm | Fail |
|---|---|---|
| `M-OF-N` with $`M`$ and $`N`$ from `track_mgmt.confirm.m` and `track_mgmt.confirm.n` | At least $`M`$ hits in confirmation looks | More than $`N-M`$ confirmation looks without a hit |
| `EXISTENCE` | A hit and updated probability $`p`$ at least `track_mgmt.confirm.p_confirm` | $`p`$ below `track_mgmt.exist.tau_del` |

**On confirmation**, set the track status and confirmation time, then enqueue `TRACK_CONFIRM` for the same µs. If the track is still live, that event refreshes its view, records the confirmation and enqueues `HOOK_TRACK_CONFIRMED`. [Admission](#admission-transitions) follows.

**On termination**, record the track end and [cancel the track's unstarted jobs](#alg-8-18) before any deletion hook. At `SCENARIO_END` those jobs remain and are [recorded as unserved](#824-state-machine).

For example, let the cue arrive at 1,000,000 µs with $`D_{acq}=200{,}000`$ µs, $`T_{min}=100{,}000`$ µs and $`k_{init}=2`$. The first job is due at 1,200,000 µs. Choose `M-OF-N` and set `track_mgmt.n_init` to 1. Suppose the first job starts 2,000 µs after release and provides one fix. The `CONFIRM` job then releases at 1,102,000 µs and is due at 1,302,000 µs [D].

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_mgmt.acq_deadline_us` | $`D_{acq}`$ | Relative deadline for both kinds | µs | `int64` | 100000 | [1000, 10000000] | Allow one default minimum revisit interval for service (ADR-0802) | [A] | `REFERENCE` |
| `track_mgmt.init_dwells` | $`k_{init}`$ | Dwells per host look | — | `int64` | 1 | [1, 5] | Use one pulse per look for the default acquisition sequence ([CH07 7.7.4](07_tracker_track_management.md#774-acquisition-look-outcome)) | [A] | `REFERENCE` |

**Record of MDL-RRM-HOSTJOB-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) applies [EQ-08-030](#eq-08-030). |
| Domain and errors | A parameter outside its range gives `E-CFG` (`CFG_RANGE`). For every confirmation variant, `track_mgmt.init_dwells` above `radar.max_dwells_per_look` gives `E-CFG` (`CFG_CROSS_KEY`, X27). See [8.10](#mdl-rrm-pfa-v1) for the count check at dispatch. |
| Deviations | PRM-517 supplies the initial observation by cue. |
| Code | [host_jobs.cpp](../../src/control/rrm/host_jobs.cpp), [release_rule.cpp](../../src/control/rrm/release_rule.cpp), [track_manager.cpp](../../src/control/trackmgmt/track_manager.cpp), [confirmation.cpp](../../src/control/trackmgmt/confirmation.cpp) |
| Tests | [TST-RRM-018](#tst-rrm-018) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 5-1, for the first detection and initialization, and p. 6-1 for including initialization cost [P]. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-031"></a>REQ-RRM-031 | The host shall set both job kinds' releases, deadlines and dwell counts by [EQ-08-030](#eq-08-030). | In the example, the `CONFIRM` release and deadline agree to 0 µs. With an immediate first start, `INIT` has two dwells and `CONFIRM` releases at 1,100,000 µs with deadline 1,300,000 µs. Neither case clamps. | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[TST-RRM-018]` |

## 8.13 Decision overhead (MDL-RRM-DECOVH-v1)

<a id="mdl-rrm-decovh-v1"></a>
### MDL-RRM-DECOVH-v1 Decision overhead with the same declared-WCET rules for every policy

This model determines how much antenna time the policy's decisions cost. The host considers only decisions that a policy reports with a successful `report_decision(kind)`, each at the declared worst-case execution time (WCET) of its kind. By default it counts the reports and leaves the antenna available for jobs.

### 8.13.1 Rules

In `L1Context`, `L2Context`, `L3Context` or `PolicyContext`, `kind` is a zero-based `uint16_t` index into the reporting plug-in's `PluginMeta::decision_kinds`. The host uses the name and integer cost $`c`$ in µs from its copy after `init`. Unreported work, including L2 `key` and `select_next`, costs zero.

[CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) lists the decisions reported by the supplied policies.

For each accepted report, increment the report count, apply the selected variant and emit [`DECISION_REPORT`](#852-late-jobs-and-records). Then notify the evaluator with the plug-in index, kind index and current time.

The declared total $`O^{decl}`$ and the time waiting to be served $`W`$ both start at zero.

| Variant | Change at report time | Effect at dispatch |
|---|---|---|
| `ZERO` | Neither total changes | None |
| `HOLD-DECLARED` | Add $`c`$ to $`O^{decl}`$, then to $`W`$ | Serve pending time before jobs |
| `RESERVE-ONLY` | Add $`c`$ to $`O^{decl}`$ only | None |

Reports accumulate even within one µs. A report during a look, block or hold leaves that interval intact. When dispatch finds the antenna `FREE` at time $`t`$ with $`W>0`$, start one hold segment of length $`w`$.

<a id="eq-08-031"></a>
**EQ-08-031 Decision hold** [A] to charge all waiting work while preserving reserved search time (ADR-0031)

```math
w=\min(W,\beta(t)-t),\qquad W\gets W-w,\qquad [t,t+w).
```

Here $`\beta(t)`$ is the [next block start](#eq-08-006) within the run. If there is none, take $`w=W`$, even if the segment ends after $`T_{end}`$. Deduct $`w`$ at the **start** of the segment. Any remainder waits through the block and takes precedence at the next free dispatch.

[Algorithms 8.8](#alg-8-8) and [8.9](#alg-8-9) give the events at the two ends of the hold.

<a id="eq-08-032"></a>
**EQ-08-032 Declared and occupied decision time** [D]

```math
O^{decl}(t)=\sum_{j:\,t_j\lt t}c_j,\qquad
O^{stop}(t)=\sum_{[a,b)\,\in\,\mathcal H}\lvert[a,b)\cap[0,t)\rvert .
```

The first sum gives the declared cost in either experimental variant just before processing the events at $`t`$. Report $`j`$ at time $`t_j`$ costs $`c_j`$. During processing include reports already accepted at $`t`$. For `ZERO`, $`O^{decl}`$ stays zero. In the second sum $`\mathcal H`$ contains the hold segments and the bars denote duration in µs. This elapsed hold time is $`O_{stop,dec}`$ in [EQ-08-038](#eq-08-038).

For example, under `HOLD-DECLARED`, take a run ending at 14,000 µs with an initially free antenna, no jobs and one report for 12,000 µs at time 1,000 µs. There is a block at $`[5{,}000,6{,}000)`$ and no other block. The first segment consumes 4,000 µs and leaves 8,000 µs pending. The second runs from 6,000 to 14,000 µs. At 7,000 µs the declared total is 12,000 µs, the occupied time is 5,000 µs and $`W=0`$ [D].

### 8.13.2 WCET provenance keys

[CH09 9.1.6](09_scheduling_algorithms.md#916-decision-kinds-and-decision-overhead) lists the `alg.<s>.wcet_revisit_us`, `alg.<s>.wcet_source` and `alg.<s>.wcet_basis` keys for `vkb`, `wb` and `mwmr`. Each selected reporter requires a cost under either charging variant. Under `ZERO` an omitted cost defaults to 0 µs.

The source and basis arrays follow `decision_kinds` order. They document how each cost was chosen without changing its value.

For each used algorithm, S2 checks each nonempty basis against the source at the same index, including under `ZERO`. By convention, a source that is missing or empty after the defaults are filled counts as `DESIGN`. Match the whole string against the indicated regular expression. The space before the final field is literal.

| Source | Basis | Pattern |
|---|---|---|
| `MEASURED` | Measurement file SHA-256 and machine name | `[0-9a-f]{64} \S.*` |
| `PUBLISHED` | Citation key, comma and locator | `[A-Za-z0-9_-]+, \S.*` |
| `DESIGN` | Chapter and location, for example `CH09 9.1.6` | `CH[0-9]{2} \S.*` |
| `DESIGN` | Extension ID and location in its definition | `ALG-EXT(-[A-Z0-9]+)+-v(0\|[1-9][0-9]*) \S.*` |

The manifest records `name`, `wcet_us`, `source` and `basis` for each decision kind in order, with the same convention for the source. Missing basis entries default to the empty string. An empty basis supplies no evidence.

**Record of MDL-RRM-DECOVH-v1** ([registry](../../registry/rrm.toml))

| Field | Specification |
|---|---|
| Variants | `ZERO` (default) isolates scheduling from decision time [A]. `HOLD-DECLARED` and `RESERVE-ONLY` (both `EXPERIMENTAL`) model exclusive and background computation, respectively. |
| Domain and errors | The signed 64-bit WCET must be in [0, 10,000,000] µs. An out-of-range cost gives `E-CFG` (`CFG_RANGE`) in S1 or `E-PLG` (`PLUGIN_META`) for post-`init` metadata in any variant. An invalid kind gives `ERR_OUT_OF_RANGE` ([8.6a.1](#86a1-actions)). [8.16.3](#8163-e-cfg-combinations) covers provenance errors. |
| Numerical method | Checked integer addition for both accumulators and segment end (`E-RES`, `TIME_OVERFLOW`). |
| Code | [accounting.cpp](../../src/control/plugin_host/accounting.cpp), [decision_overhead.cpp](../../src/control/rrm/decision_overhead.cpp), [dispatcher.cpp](../../src/control/rrm/dispatcher.cpp) |
| Tests | [TV-RRM-005](#tv-rrm-005), [TV-RRM-016](#tv-rrm-016), [TV-RRM-026](#tv-rrm-026) |
| Sources | [Ghosh et al. (2004)](C_references.md#ghosh2004integrated), sec. 2.3, for background work at each reconfiguration period [P]. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-032"></a>REQ-RRM-032 | For every policy the host shall charge reported decisions by [EQ-08-031](#eq-08-031) and [EQ-08-032](#eq-08-032). | Four job starts and declared time agree to 0 µs in all three variants. The split and combined holds match the expected intervals exactly. | [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="req-rrm-033"></a>REQ-RRM-033 | The host shall exclude wall-clock measurements of decisions from simulation time and result hashes. | Zero µs change and identical result hashes when only the wall time of the same decisions changes. | [test_rows.cpp](../../tests/unit/rrm/test_rows.cpp) `[TST-RRM-019]` compares timeline bytes with delays inside the L2 key. [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-RRM-019]` compares all five digests and the result hash with delays after dispatch. |

## 8.15 Resource accounting and TimelineView

### 8.15.1 Beam-time accounting

The timeline partitions elapsed time from run start to the observation time $`t`$. Each component $`O`$ is a duration in integer µs. A read during a look, decision hold or reserved block includes the part already elapsed.

<a id="eq-08-038"></a>
**EQ-08-038 Beam-time identity** [D]

```math
O_{track}+O_{init}+O_{confirm}+O_{search}+O_{sw}
+O_{stop,dec}+O_{reserved}+O_{idle}=t .
```

Register the following half-open intervals at the start of each activity, in time order.

| Activity | Interval | Field of `OccupancyUs` |
|---|---|---|
| Switch for job $`J`$ | $`[s_J,s_J+t_{sw})`$ | `sw_us` |
| Dwells of $`J`$ | $`[s_J+t_{sw},f_J)`$ | `track_us`, `init_us`, `confirm_us` or `search_us` according to job kind |
| [Decision hold](#eq-08-031) | Full segment | `stop_decision_us` |
| [Reserved search](#eq-08-005) | Full block | `reserved_us` |

Apply the [nonoverlap check](#i1) when registering each interval $`[a,b)`$. At a read, for each interval with $`a\lt t`$, add $`\min(b,t)-a`$ to its field using checked time addition. Subtract the sum of those fields from $`t`$ to obtain `idle_us`.

Thus at $`T_{end}`$ the eight fields sum to the run length even if no end event has run for the final block or hold.

**Evaluator fractions.** [CH11 EQ-11-031](11_evaluation_metrics.md#eq-11-031) groups a completed look's switch with its dwells and combines `INIT` and `CONFIRM`. Clip these intervals, holds and blocks to the evaluation interval and sum by category. Compute idle time by integer subtraction before dividing each total by the interval length. To recover [realized search occupancy](#883-search-occupancy) from timeline intervals, add search dwell time, the switch time of `SEARCH` jobs and reserved time, then divide by elapsed time.

### 8.15.2 Nominal utilization

The live value estimates the load implied by current requests. A track's requested deadline window serves as its period, with a lower bound of one execution time so a single track contributes at most 1 [A] (ADR-0082).

<a id="eq-08-039"></a>
**EQ-08-039 Live nominal utilization** [D]

```math
U_{nom}(t)=\rho_s+
\sum_{i\in\mathcal V(t)}
\frac{C_{J_i}}{\max(d_{J_i}-r^{req}_{J_i},\, C_{J_i})}.
```

Use the following order for `TimelineView::nominal_utilization()`.

1. Start with the [nominal search share](#eq-08-025), even before the first frame or block.
2. Visit $`\mathcal V(t)`$, the live tracks admitted to L1, in increasing `TrackId` order. This set is the same for every caller. It excludes offers and deferred tracks visible only to L3.
3. For track $`i`$, choose the `TRACK` job $`J_i`$ with greatest `JobId` among all states except `CANCELLED`. A pending, completed or discarded job can therefore supply the term. Skip the track if none qualifies.
4. Use the current fields, including the current dwell count and duration after `update_pending`. Subtract the **requested** release from the current deadline, since clamping can leave a nonpositive effective window. Take the maximum in integer µs, convert numerator and denominator separately to binary64, divide and add to the running sum.

**Reconstruction by the evaluator.** [CH11 EQ-11-032](11_evaluation_metrics.md#eq-11-032) uses the same fraction but reconstructs a step function from job records. A job's record carries its final fields and its original request time. An update does not introduce a step of its own.

1. Start with confirmed tracks. Exclude tracks rejected at confirmation, tracks that ended while deferred and tracks still deferred at the cutoff. Form the sorted, unique set of times in $`[0,t_{cut})`$ consisting of zero, their confirmation and end times, and their `TRACK` request and cancellation times. Here $`t_{cut}`$ is the evaluation cutoff.
2. Rebuild the sum at each time in the order of [EQ-08-039](#eq-08-039). Include a track from confirmation up to its end, exclusive. Choose the highest-ID `TRACK` job requested at or before that time and not canceled at or before it. Skip a track with no such job. Use the final recorded count and duration per dwell to compute $`C_J`$. Admission itself adds no step.
3. Merge neighboring intervals with exactly equal sums. Multiply each retained value by its duration in µs, ending the last interval at $`t_{cut}`$. Add the binary64 products in time order and divide once by $`t_{cut}`$ for `U_NOM_MEAN_FRAC`. The last retained value gives `U_NOM_END_FRAC`.

For example, use `NONE` for search, a fixed dwell length $`t_d=1{,}000`$ µs and $`t_{sw}=0`$. A single track is confirmed and admitted at 100,000 µs. Its only request, made then in `EXPLICIT` mode, specifies one dwell, release at 300,000 µs and deadline at 400,000 µs. At 200,000 µs an `update_pending` call with `K` permission changes only the count to two. The track remains live to the cutoff at 500,000 µs.

The live contribution changes from 0.01 to 0.02 on update. Reconstruction uses 0.02 from the original request, so the reported mean is $`0.02\times400{,}000/500{,}000=0.016`$ and the end value is 0.02 [D].

### 8.15.4 TimelineView

The [plug-in header](../../include/pharos/plugin_api.hpp) defines `TimelineView`. Each call reads the state reached so far in the current µs.

| Function | Result |
|---|---|
| `now()` | Current simulation time |
| `beam_state()`, `busy_until_us()` | State and end time of the current look, block or hold. When `FREE`, the time is `now()`. |
| `running()` | Optional `JobView` of the running look, empty even during a block or hold |
| `unstarted_jobs()` | Snapshot of all `PENDING` and `RELEASED` jobs in increasing `JobId` order. Repeated reads in a plug-in call preserve earlier spans from this function. Both job accessors apply the [host track mask](#track-visibility). |
| `last_deadline_us(track)` | Deadline of the highest-ID `TRACK` job **including** canceled jobs. Return `kNoTime` if no such job exists or the track is outside the [live admitted set](#eq-08-039). |
| `deleted_tracks()` | Snapshot of the previously admitted tracks in termination order, each with ID, time and `EndReason` (1–7 or 10). Repeated reads in a plug-in call preserve earlier spans from this function. In `finalize` this includes `SCENARIO_END` despite the absence of a deletion hook. A track ending during deferral is absent. |
| `occupancy()` | Eight cumulative durations from [EQ-08-038](#eq-08-038) |
| `stops()` | History of `DECISION` segments in start order, with full start and end times, including a segment in progress. Empty outside `HOLD-DECLARED`. |
| `nominal_utilization()` | Live [EQ-08-039](#eq-08-039) |
| `next_block_start_us()` | [Next nominal block start](#eq-08-006), without the run-end test |
| `pending_overhead_us()` | $`W`$ from [EQ-08-031](#eq-08-031), zero outside `HOLD-DECLARED` |

An L3 admission test specifies when it releases a deleted task's utilization in [`PluginMeta::admission_release_rule`](#plugin-text). Leave the string empty without such a test.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-035"></a>REQ-RRM-035 | The sum in [EQ-08-038](#eq-08-038) shall equal elapsed time exactly. | Difference 0 µs at the tested run boundaries and at 3,000 µs during a hold. | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]`, [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |

## 8.16 Tests

### 8.16.1 Test harness

The [timeline harness](../../tests/unit/rrm/harness.hpp) runs the event engine, resource manager and plug-in host with scripted tracks. It retains dwell commands, supplies look outcomes without computing sensor returns and combines events and hook calls in one ordered trace. Unless a case overrides the [defaults](../../tests/unit/rrm/harness.cpp), L1 requests periodic jobs with the specified period and count at confirmation, after a `TRACK` look if the track survives, and on discard.

### 8.16.2 Test vectors

The linked tests give inputs and expected values. Unless the tolerance column says otherwise, compare the named quantities exactly.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-rrm-001"></a>TV-RRM-001 | Explicit releases at the minimum revisit boundary and on either side, clamp flags and event timing | Exact | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` |
| <a id="tv-rrm-002"></a>TV-RRM-002 | Two initial block lengths with periodic requests and policy-set releases and latest starts. Selected job times and states, case A token counts and occupancy sums, case B lateness, discards and clamps | Exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` |
| <a id="tv-rrm-003"></a>TV-RRM-003 | NP-EDF ties and nonpreemption through job order, dwell counts, request and service times and deadline miss count | Exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` |
| <a id="tv-rrm-004"></a>TV-RRM-004 | Reserved-block fit, start patterns, look and deadline miss counts, maximum lateness, total occupancy and sufficient conditions | Relative `1e-12` for utilization, `1e-9` for the bounds | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` |
| <a id="tv-rrm-005"></a>TV-RRM-005 | Start times, report count, declared cost, hold intervals and occupancy sum under all decision variants | Exact | [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="tv-rrm-006"></a>TV-RRM-006 | Cell releases and service with tracking, unstarted jobs, nominal share and time by kind. Search alone issues no dwell commands. The layer fixture checks first-frame request order and L2 and L3 frame calls. | Relative `1e-15` for $`\rho_s`$ | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tv-rrm-010"></a>TV-RRM-010 | Plan checker verdict and, on failure, job ID and condition. This unit test uses a timeline mode unavailable in public runs. | Exact | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` |
| <a id="tv-rrm-011"></a>TV-RRM-011 | Field-of-view clipping, near-site aim, warning counts and angles in the dwell commands | Absolute `1e-12` rad for clipped angles and near-site elevation, exact near-site azimuth | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm][tv]` |
| <a id="tv-rrm-012"></a>TV-RRM-012 | NP-EDF sufficient-condition expression for four task sets and live utilization for the first | Relative `1e-12` | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` |
| <a id="tv-rrm-014"></a>TV-RRM-014 | Order of confirmation, possible rejection, termination, deletion, timer and the final L2 key call. On deletion at completion, completion hooks precede deletion hooks and L2 idle, with no pending job. | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv]` |
| <a id="tv-rrm-015"></a>TV-RRM-015 | Per-track start intervals, looks, deadline misses, discards and maximum lateness under common overload | Exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` |
| <a id="tv-rrm-016"></a>TV-RRM-016 | Hold intervals split around reserved search, block starts, selected job starts and total occupancy | Exact | [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="tv-rrm-017"></a>TV-RRM-017 | A deadline miss despite the bound obtained by treating a block as a task. Checks starts, lateness, block timing and idle and reserved time. | Relative `1e-12` for utilization and bounds | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` |
| <a id="tv-rrm-018"></a>TV-RRM-018 | First periodic window after confirmation with a preceding host start, successor times, total jobs and clamp count | Exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]` |
| <a id="tv-rrm-019"></a>TV-RRM-019 | Execution cost by count and switch duration, then `TRACK` dwell timing, indices, waveform and completion | Exact | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` |
| <a id="tv-rrm-025"></a>TV-RRM-025 | One L1 hook updates two tracks and requests another look. Checks update order, old and new deadlines, releases and starts. | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv]` |
| <a id="tv-rrm-026"></a>TV-RRM-026 | Two reported kinds per call under `HOLD-DECLARED` and `RESERVE-ONLY`, merged stops, report counts, total cost and job starts | Exact | [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="tv-rrm-027"></a>TV-RRM-027 | Layer L3 drop and reject effects, repeated rejection, termination order, and cancellation of the pending job | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv]` |
| <a id="tv-rrm-028"></a>TV-RRM-028 | Completion times, normal finalization, counter order, totals, records and warnings for a fractional integer count and an unknown counter | Exact | [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="tv-rrm-030"></a>TV-RRM-030 | S2 messages for success, warning, error, exception, excessive length, invalid access and absent registration | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv]` |
| <a id="tv-rrm-031"></a>TV-RRM-031 | EDF parameter order, exact `k` and `period_us` declaration fields and correspondence of EDF metadata with the registry conversion | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv]`, [test_meta.cpp](../../tests/unit/plugins_l2/test_meta.cpp) `[policies_l2][meta]` |

### 8.16.3 E-CFG combinations

In configuration stage S2 ([8.6.3](#863-prohibited-actions-and-policy_may_change)), a missing required [search input](#884-parameters) or [revisit cost](#8132-wcet-provenance-keys) for an active variant gives `CFG_REQUIRED`. Check the search grid in integer µs only when both radar timing fields are integers and $`t_{\min}>0`$.

| Context | Invalid combination or declaration | Error token |
|---|---|---|
| `SCHEDULED` | With integer $`n_s>0`$ and integer $`T_f`$, check that $`n_s`$ divides $`T_f`$, then that $`T_s>C_s`$. Report the first failure on `search.frame_us`. Together these conditions imply $`\rho_s\lt1`$. | `CFG_SEARCH_GRID` |
| `RESERVED` | Check that integer $`B_s`$ is a multiple of $`t_{\min}`$. If it passes and $`P_s`$ is an integer, require $`B_s\lt P_s`$. Independently check that integer $`P_s`$ is a multiple of $`t_{\min}`$. | `CFG_SEARCH_GRID` |
| Timeline | `PLANNED` is unavailable. Selecting it fails before any combination check on that mode. | `CFG_MODEL_ID` |
| `policy.plugins` | An unregistered ID or required API minor above the host's, multiple owners of a layer, or no L1 owner | `CFG_PLUGIN` |
| `policy.order` | If supplied, the list omits, adds or repeats a plug-in. | `CFG_PLUGIN` |
| Static plug-in calls | Exception, changed MXCSR control bits, forbidden parameter or configuration access, or a message outside the [string limits](#plugin-text) | `CFG_PLUGIN` |
| Permissions | `requires_may_change_of` declares a permission withheld by `radar_control.policy_may_change` | `CFG_COMBINATION` |
| Validation result | Each error returned by `validate_of` with a valid message list | `CFG_PLUGIN_RULE` |
| [WCET provenance](#8132-wcet-provenance-keys) in S1 | Wrong type | `CFG_TYPE` |
| WCET provenance in S1 | Source outside the three allowed values | `CFG_ENUM` |
| WCET provenance in S1 | Wrong array length or a character outside ASCII `0x20`–`0x7E` | `CFG_RANGE` |
| WCET basis | In S2, a nonempty basis that fails the form for its source | `CFG_CROSS_KEY` |

[Section 8.6.5](#865-determinism-registration-and-versions) gives the order of the plug-in checks. A warning alone does not reject the configuration.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rrm-037"></a>REQ-RRM-037 | Configuration resolution shall reject the invalid combinations above with `E-CFG`. | One `CFG_SEARCH_GRID` per invalid grid case. Tested ownership, registration, permission and basis errors have the listed tokens. | [test_model_rules.cpp](../../tests/unit/config/test_model_rules.cpp) `[config][rules]`, [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]`, [test_rule_inputs.cpp](../../tests/unit/config/test_rule_inputs.cpp) `[config][rules][cross]` |
| <a id="req-rrm-040"></a>REQ-RRM-040 | The host shall apply successful job actions and drops in call order before dispatch. It shall terminate a rejected offer once after the admission callback returns, and a deferred track rejected in a later call immediately ([8.6a.2](#admission-transitions)). | Two ordered updates and four starts match to 0 µs. Repeated rejection of one offer gives one termination. Later rejection removes the deferred track within the call. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[TST-RRM-025]`, [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` |
| <a id="req-rrm-041"></a>REQ-RRM-041 | S2 shall call `validate_of` for each registered entry whose permission call succeeds and reject the configuration on a call failure, invalid message or returned error. | Exact diagnostics in [TV-RRM-030](#tv-rrm-030), including `CFG_PLUGIN` for a 201-byte warning. Valid warnings precede the returned error. | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[TST-RRM-026]`, [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]` |
| <a id="req-rrm-042"></a>REQ-RRM-042 | The host shall select the dwell length of a tracking job from the predicted range when it creates the job, and select it again only when an accepted update changes the effective release ([8.1.1](#eq-08-001)). | Durations and costs equal to the rule for the predicted range at $`\max(r_J,t)`$ on both sides of a transition. No change after a new count, deadline or latest start, a clamped release, a wait or a new estimate. | [test_dwell_length.cpp](../../tests/unit/rrm/test_dwell_length.cpp) `[dwell_length]` |

### 8.16.4 Required tests

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-rrm-001"></a>TST-RRM-001 | Adjacent same-track start gaps and minimum gap in `SCN-BLAIR-T1` and `SCN-ARC-SINGLE`, plus the separate [clamp cases](#tv-rrm-001) | Exact | [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]`, [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` |
| <a id="tst-rrm-002"></a>TST-RRM-002 | Duplicate requests, cancellation, invalid dwell counts and first error returned for simultaneous violations | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[TST-RRM-002]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[TST-RRM-002]` |
| <a id="tst-rrm-003"></a>TST-RRM-003 | Return to `PENDING`, version changes, stale release suppression, actions during a look, randomized updates and cancellations, and requests at and just before expiry by latest start | Exact | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tst-rrm-004"></a>TST-RRM-004 | Selected nonpreemptive starts and look ends, plus [decision segments](#tv-rrm-016) around a reservation | Exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]`, [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="tst-rrm-005"></a>TST-RRM-005 | [Fit cases](#tv-rrm-004) and [block counterexample](#tv-rrm-017) | See [TV-RRM-004](#tv-rrm-004) and [TV-RRM-017](#tv-rrm-017) | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[TST-RRM-005]` |
| <a id="tst-rrm-006"></a>TST-RRM-006 | Unit checks for [plan validation](#tv-rrm-010), conflicts, replacement and fixed starts outside the public run modes | Exact | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]`, [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tst-rrm-007"></a>TST-RRM-007 | Both pointing times, [clipping and near-site aim](#tv-rrm-011), and recomputed pointing in the two application scenarios of TST-RRM-001 | Bit equality in the application checks, [TV-RRM-011](#tv-rrm-011) for angles | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[TST-RRM-007]`, [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[TST-RRM-007]`, [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[TST-RRM-007]` |
| <a id="tst-rrm-008"></a>TST-RRM-008 | Track, release, deadline and start for jobs started by an independent NP-EDF simulation over 500 task sets. L2 key calls for `SEARCH`, `INIT`, `CONFIRM` and `TRACK`. | Exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm]`, [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm]` |
| <a id="tst-rrm-009"></a>TST-RRM-009 | [Initial blocks](#tv-rrm-002), [sustained overload](#tv-rrm-015) and [first periodic release](#tv-rrm-018) | Exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[TST-RRM-009]` |
| <a id="tst-rrm-010"></a>TST-RRM-010 | Selected look, deadline miss, discard, stop, frame and block records and fields of unserved jobs | Exact | [test_rows.cpp](../../tests/unit/rrm/test_rows.cpp) `[rrm][rows]` |
| <a id="tst-rrm-011"></a>TST-RRM-011 | [Layer order](#tv-rrm-014), look-end delivery by kind, explicit recipient order, timed and batched admissions, deferred deletion, zero-delay timers before dispatch and the report of a tracking job that expired while the antenna was busy | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[rrm][tv]`, [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` and `[rrm][policy][admission]`, [test_policy_extension.cpp](../../tests/unit/rrm/test_policy_extension.cpp) `[rrm][policy]` |
| <a id="tst-rrm-012"></a>TST-RRM-012 | Layer permissions, error modes, invalid selection, missing policy roles, admission statuses, subscription checks, fatal chain limit in both modes and sibling timers | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[TST-RRM-002]`, [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` and `[rrm][policy][admission]` |
| <a id="tst-rrm-013"></a>TST-RRM-013 | Compile diagnostics for including host services or guarded oracle access. Stub oracle disabled, enabled, future time and invisible track. | Diagnostic pattern and exact status or checked component | [rrm.cmake](../../cmake/units/rrm.cmake) `pu_plugin_include_host`, [rrm.cmake](../../cmake/units/rrm.cmake) `pu_plugin_include_oracle`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tst-rrm-014"></a>TST-RRM-014 | Incompatible API major at compilation, newer minor in S2 and job ID and start traces with default L2 key or selector versus host NP-EDF | Diagnostic pattern and exact messages and traces | [rrm.cmake](../../cmake/units/rrm.cmake) `pu_plugin_table_bad_api_major`, [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]`, [test_edf.cpp](../../tests/unit/rrm/test_edf.cpp) `[edf]` |
| <a id="tst-rrm-015"></a>TST-RRM-015 | [Scheduled search](#tv-rrm-006), [reserved blocks](#tv-rrm-004) and a partial block at run end | As in the linked vectors, partial time exact | [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tst-rrm-016"></a>TST-RRM-016 | [Execution and waveform](#tv-rrm-019), [duration and cost of each job](#eq-08-001), [previews](#look-preview), [choice of the duration](#req-rrm-042), [threshold table](#req-rrm-029) and recorded `BLAIR-OR` decisions | Relative `1e-12` for `NCI` thresholds, otherwise exact | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm]`, [test_dwell_length.cpp](../../tests/unit/rrm/test_dwell_length.cpp) `[dwell_length]`, [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]` |
| <a id="tst-rrm-018"></a>TST-RRM-018 | [Host timing](#req-rrm-031) with an immediate or delayed first start | Exact | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[TST-RRM-018]` |
| <a id="tst-rrm-019"></a>TST-RRM-019 | [Variant costs](#tv-rrm-005), [split holds](#tv-rrm-016), [merged reports](#tv-rrm-026) and invariance under wall-clock delays | Exact | [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]`, [test_rows.cpp](../../tests/unit/rrm/test_rows.cpp) `[TST-RRM-019]`, [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-RRM-019]` |
| <a id="tst-rrm-021"></a>TST-RRM-021 | Elapsed sums at selected horizons, partial holds and blocks, pending time, cancellation in live utilization and deletion history | Exact | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]`, [test_timeline.cpp](../../tests/unit/rrm/test_timeline.cpp) `[rrm][tv]`, [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[rrm][tv]` |
| <a id="tst-rrm-022"></a>TST-RRM-022 | Resource-manager preconditions, resolver grid, layer and permission diagnostics and a separate host check of invalid `policy.order` | Exact | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm]`, [test_model_rules.cpp](../../tests/unit/config/test_model_rules.cpp) `[config][rules]`, [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]`, [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` |
| <a id="tst-rrm-025"></a>TST-RRM-025 | Scripted layer actions, reports, counters and views in [TV-RRM-025](#tv-rrm-025) through [TV-RRM-028](#tv-rrm-028), pending views, dwell changes, `RadarView` values and the queue after a missed detection | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[TST-RRM-025]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[TST-RRM-025]` and [test_overhead.cpp](../../tests/unit/rrm/test_overhead.cpp) `[TST-RRM-025]` |
| <a id="tst-rrm-026"></a>TST-RRM-026 | [Static validation](#tv-rrm-030) and independent checks of access, floating-point controls and message order | Exact | [test_plugin_api.cpp](../../tests/unit/rrm/test_plugin_api.cpp) `[TST-RRM-026]`, [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]` |
