<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 03 Execution semantics

Describes PHAROS v1.0.1.

## 3.0 Overview

A tracking job requests one observation, or *look*, of a target. When the antenna is free, the dispatcher can choose this job from the eligible ones. The radar points its beam using a prediction of the target's position and samples the simulated world at the start of each *dwell*, one transmit-and-receive interval. The antenna stays with that job until the look ends.

At the end of the look, the sensor delivers all its detections together. The tracker uses them to update its *tracks*, or estimates of target position and motion. The scheduling policy can then request another look. The order matters when several events share a timestamp. If an evaluation falls at the same time, it sees the tracker's update before the policy's completion callback runs. The next dispatch can already take account of the policy's request.

[Section 3.3](#inf-eventq-v1) specifies which operation runs next. [Section 3.4](#34-one-closed-loop-cycle) follows the same look across the scheduler, sensor, tracker and evaluator. To compare two policies whose observations fall at different times, use the [random inputs they share](#363-what-crn-does-and-does-not-guarantee).

### 3.0.1 Definition of a run

Fix the executable, platform and floating-point environment, with plug-ins that obey the determinism rules in [3.7](#37-determinism-rules). For a run that finishes with status `OK`, define the result by the five ordered streams of binary records that enter the [result hash](#inf-hash-v2).

<a id="eq-03-001"></a>
**EQ-03-001 Completed run** [A] to make repeated policy comparisons reproducible

```math
\mathcal O=F(\mathcal C,M,r).
```

Here $`\mathcal C`$ is the resolved configuration, including the scenario and policy settings, $`M`$ is the master seed and $`r`$ is the run index. The streams in $`\mathcal O`$ are `truth`, `timeline`, `meas`, `track` and `eval`. The last includes the run metrics. The recording level determines which files are written, but has no effect on which records enter the hash.

Validation can reject an input before the first event, while a stop during execution can leave a partial sequence. [Section 3.8](#inf-hash-v2) defines what is hashed in each case and [3.9](#39-execution-control-and-threading) explains how to stop a run.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-001"></a>REQ-EXE-001 | Under the conditions of [EQ-03-001](#eq-03-001), repeating a completed run shall reproduce its result hash. | All five stream digests and the result hash match bit for bit. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][determinism]` repeats `SCN-BLAIR-T1`. [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-005]` compares `logging.level` values `L0` through `L3` on three scenarios. [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` compares the result hash across processes. |

### 3.0.2 Model entries in this chapter

| [Registry entry](../../registry/exe.toml) | What it defines | Section |
|---|---|---|
| [INF-TIME-v1](#inf-time-v1) | Integer time, arithmetic and conversions | 3.1 |
| [INF-EVENTQ-v1](#inf-eventq-v1) | Events, order within a microsecond and the look cycle | 3.2–3.4 |
| [INF-RNG-v1](#inf-rng-v1) | Random streams, distribution transforms and keys | 3.5–3.6 |
| [INF-HASH-v2](#inf-hash-v2) | Encoding and hashing the result | 3.8 |
| [INF-NUM-v1](#inf-num-v1) | Numerical methods N1 through N12 | 3.10 |

[Section 3.11](#311-test-vector-and-test-summaries) indexes the test vectors and tests. [CH00 0.10](00_document_guide.md#010-evidence-tags-and-evidence-types) defines the evidence tags.

### 3.0.3 Symbols

Times and durations are integer microseconds (µs) unless a unit is given. The same job notation applies in CH08 and CH09.

| Symbol | Meaning |
|---|---|
| $`t,T_{end}`$ | Time since run start and run end time (`run.end_us`) |
| $`\mathrm{sec}(t),\mathrm{fl}(\cdot)`$ | Time in seconds and rounding to binary64 (nearest, ties to even) |
| $`J,r_J^{req},r_J,d_J`$ | Job, requested release, release after clamping and absolute deadline |
| $`s_J,f_J,C_J`$ | Job start, completion and execution time |
| $`t_d,t_{sw},k_J`$ | Dwell duration (`radar.dwell_time_us`, [default 1,000 µs](06_radar_sensor_model.md#mdl-rad-dwell-v1) [P]), beam switching time (`radar.beam_switch_us`) and dwells in job $`J`$. Write $`k`$ for a single look. |
| $`t_s,T,T_{min}`$ | First dwell start, period and minimum revisit interval |
| $`\xi,\kappa(\xi)`$ | Queued event and its [queue key](#eq-03-008) |
| $`c(\xi),\rho(\xi),\iota(\xi),q(\xi)`$ | Class, rank within the class, entity number and enqueue sequence number |
| $`M,r,p,e,j`$ | Master seed, run index, purpose code, entity and index of a [random stream](#eq-03-012) |
| $`K,\gamma,s_n,u`$ | Derived key, generator increment, state after $`n`$ draws and one `uniform01` sample |
| $`N,L,L_\Sigma`$ | Number of streams, common bound on their lengths and total number of raw draws |
| $`H_x`$ | SHA-256 digest of record stream $`x`$ (32 bytes, [EQ-03-024](#eq-03-024)) |
| $`P_{fa},\eta_k`$ | False-alarm probability per decision and detection threshold for a sum over $`k`$ dwells |
| $`Q(m,x),P(m,x)`$ | Regularized upper and lower incomplete gamma functions of integer order $`m`$ |

## 3.1 Time representation (INF-TIME-v1)

<a id="inf-time-v1"></a>
### INF-TIME-v1 Integer µs time

The queue, scheduler and sensor share an integer clock. Use it to decide whether two events coincide, whether a job fits and whether it meets its deadline. Convert a duration to seconds when a physical model needs it.

### 3.1.1 Type and range

<a id="eq-03-002"></a>
**EQ-03-002 Timeline domain** [A] to leave room for a sum of two times in a signed 64-bit integer (ADR-0035)

```math
t\in\mathbb Z,\qquad 0\le t\lt 2^{62}\ \mu\mathrm{s}.
```

`sim::Time` is `int64_t`. Its [public helpers](#312-conversions) convert between µs and seconds. The following limits and sentinels are internal constants, with no configuration keys.

| Constant | Value (µs) | Use |
|---|---|---|
| `kTimeEnd` | $`2^{62}`$ | Exclusive upper bound for a timestamp or duration |
| `kPhysTimeMax` | $`2^{51}-1`$ | Inclusive upper bound for the scenario end time, from [EQ-03-007](#eq-03-007) |
| `kNoTime` | −1 | An unset time in a job, such as its start before dispatch |
| `kTimeOverflow` | −1 | Invalid operand or result of checked time arithmetic |
| `kGridInvalid` | $`-2^{63}`$ | Invalid grid arguments or nonpositive divisor |

**Checked arithmetic.** In `sim::core`, `time_in_range` tests [EQ-03-002](#eq-03-002). For `time_add(a,b)` check both operands before adding, then check the sum against the same domain. For `time_mul(n,len)` require *each* factor in $`[0,2^{31})`$, even for multiplication by zero. The product then fits without a further test. Both helpers return `kTimeOverflow` on failure.

The wrappers `time_add_or_abort` and `time_mul_or_abort` take a third argument, the timestamp to report on failure. They turn the sentinel into `RunAbort` at that time, with `E-RES` and rule `TIME_OVERFLOW`. A plug-in action can reject a time before arithmetic, as in the [timer checks in CH08 8.6a.1](08_resource_management.md#86a1-actions).

### 3.1.2 Conversions

Use the public helpers in [types.hpp](../../include/pharos/types.hpp) at the boundary between the timeline and a model or policy calculation.

<a id="eq-03-003"></a>
**EQ-03-003 Microseconds to seconds** [A] to fix the rounding of the scale change (ADR-0035)

```math
\mathrm{sec}(t)=\mathrm{fl}\!\left(\frac{\mathrm{fl}(t)}{10^6}\right).
```

`sim::to_seconds` converts the integer to `double` and divides once by `1e6`. It makes no range check. The integer conversion is exact through $`2^{53}`$. Multiplying by `1e-6` rounds the reciprocal before the multiplication and can change the result, for example at 50,000 µs [D].

<a id="eq-03-004"></a>
**EQ-03-004 Seconds to microseconds** [A] to assign a whole microsecond to a calculated duration (ADR-0035)

```math
y=\mathrm{fl}(x\,10^6),\qquad
\mathrm{us}(x)=\mathrm{llround}(y)\quad\text{if }-0.5\lt y\lt 2^{62}.
```

For binary64 seconds $`x`$, `sim::to_us` tests the **rounded product** before calling `std::llround`. On success it returns `TimeConv{true, us(x)}`, rounding halfway cases away from zero. On failure, including NaN or infinity, it returns `{false, -1}`. Thus a product of −0.49 rounds to zero, while −0.5 fails.

A plug-in may use this conversion to form an integer request. The target model also uses it when generating [random maneuvers](05_target_models.md#mdl-tgt-airrand-v1) and reconstructing [benchmark turns](05_target_models.md#mdl-tgt-blair6-v1). A failed conversion in `MARKOV-CT` gives `E-RES` (`TIME_OVERFLOW`) at the current generator time. A failed `RECON-TEXT` turn conversion gives `E-RES` (`INTERNAL`) at turn onset. Keep timeline arithmetic in µs throughout scheduling.

<a id="eq-03-005"></a>
**EQ-03-005 Elapsed seconds** [D]

```math
\Delta(t_2,t_1)=\mathrm{sec}(t_2-t_1).
```

Subtract the two integer timestamps before converting. This retains the full interval even when the timestamps have nearly equal values in seconds. For example, the tracker uses the difference between prediction time and the time of the last posterior estimate.

<a id="eq-03-006"></a>
**EQ-03-006 Integer grid** [D]

```math
\begin{aligned}
\lceil t\rceil_{t_0,h}
 &=t_0+h\left\lceil\frac{t-t_0}{h}\right\rceil
 =t+((t_0-t)\bmod h),\\
\lfloor t\rfloor_{t_0,h}
 &=t_0+h\left\lfloor\frac{t-t_0}{h}\right\rfloor
 =t-((t-t_0)\bmod h).
\end{aligned}
```

The grid has origin $`t_0`$ and spacing $`h`$. The two results are the first grid point at or after $`t`$ and the last one at or before it. `grid_ceil` and `grid_floor` take signed 64-bit arguments in the order `(t,t0,h)`. Require $`-2^{62}\lt t,t_0\lt 2^{62}`$ and $`1\le h\lt 2^{62}`$, returning `kGridInvalid` otherwise.

Evaluate the rightmost forms with the remainder in $`[0,h)`$ to avoid an overflowing product. A grid point can still lie outside the timeline, so check `time_in_range` before using it as a time.

For example, with origin 3,000 µs and spacing 50,000 µs, the neighbors of 2,999 µs are −47,000 and 3,000 µs. Only the latter is a valid event time [D].

### 3.1.3 Round-trip property and domain

<a id="eq-03-007"></a>
**EQ-03-007 Guaranteed round trip** [D]

```math
0\le t\le 2^{51}-1\quad\Longrightarrow\quad
\mathrm{us}(\mathrm{sec}(t))=t.
```

For positive $`t`$ in this range, the initial integer conversion is exact. The division in [EQ-03-003](#eq-03-003) and multiplication in [EQ-03-004](#eq-03-004) give a product $`y=t(1+\delta_1)(1+\delta_2)`$, where each relative error has magnitude at most the binary64 unit roundoff $`u_{\mathrm{rnd}}=2^{-53}`$. Thus

```math
\lvert y-t\rvert\le t(2u_{\mathrm{rnd}}+u_{\mathrm{rnd}}^2)\lt 0.5.
```

Rounding to an integer therefore returns $`t`$, and zero converts exactly. The [configuration schema](../../schemas/config.schema.toml) requires $`1\le T_{end}\le 2^{51}-1`$ µs. The helpers themselves accept larger times. For example, 4,424,135,411,133,143 µs comes back one microsecond later [D].

### 3.1.4 TV-EXE-007 Time conversions

[TV-EXE-007](#tv-exe-007) fixes the binary64 results, rounded integer times and both neighbors on the [integer grid](#eq-03-006), including negative grid points.

**Record of INF-TIME-v1** ([registry](../../registry/exe.toml))

| Field | Specification |
|---|---|
| Variants | `INT64-US` (default, only variant) |
| Numerical method | [Seconds](#eq-03-003), [microseconds](#eq-03-004) and [grid rounding](#eq-03-006) |
| Code | [types.hpp](../../include/pharos/types.hpp), [time.hpp](../../src/core/time.hpp), [aborting wrappers](../../src/core/errors.hpp) |
| Tests | [TV-EXE-007](#tv-exe-007) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-002"></a>REQ-EXE-002 | The timeline shall use signed 64-bit µs. The checked engine wrappers shall abort on invalid operands or overflow. | Adding 1 µs to $`2^{62}-1`$ µs gives `E-RES` (`TIME_OVERFLOW`) at the supplied time. | [test_time.cpp](../../tests/unit/base/test_time.cpp) `[base][time]` checks the sentinel. [test_errors.cpp](../../tests/unit/kernel/test_errors.cpp) `[kernel][errors]` checks the exception at 50,000 µs and throws for a factor of $`2^{31}`$. |
| <a id="req-exe-003"></a>REQ-EXE-003 | Conversion to seconds shall use the single division in [EQ-03-003](#eq-03-003). | Exact binary64 bits for all µs inputs of [TV-EXE-007](#tv-exe-007). | [test_time.cpp](../../tests/unit/base/test_time.cpp) `[TV-EXE-007]` |
| <a id="req-exe-004"></a>REQ-EXE-004 | Physical time differences in the simulation shall use integer subtraction before conversion by [EQ-03-005](#eq-03-005). | One conversion of the difference. | Not tested in v1.0.1. |
| <a id="req-exe-005"></a>REQ-EXE-005 | Pre-run validation shall reject a `run.end_us` above `kPhysTimeMax`. | For $`2^{51}`$ µs, `E-CFG` (`CFG_RANGE`). | [test_schema.cpp](../../tests/unit/config/test_schema.cpp) `[config][schema]` checks the range endpoints and one integer beyond each. Validation of this key at the upper limit is not tested in v1.0.1. |

## 3.2 Event kinds

### 3.2.1 Queued and record events

A **queued event** asks the engine to run a handler at a given time. A **record event** describes what happened. A callback into a policy plug-in, called a *hook*, can run inside a handler or have its own queue item. In either case the handler finishes all its calls before the engine takes another item.

For example, the `LOOK_END` item completes a job. Its handler emits a `LOOK_END` row, sends a `JOB` record to the `timeline` stream, notifies the evaluator of the job and can enqueue `HOOK_LOOK_COMPLETE` for later in the same microsecond. Only the two queue items participate in event ordering.

Rows of `events.csv` appear in processing order and carry the time of processing, even when a row refers to another time. A frame row precedes the jobs it creates, and a hook row precedes its callbacks.

Records also arise during initialization, dispatch and finalization. The [event table](../../src/core/records/log_codes.hpp) gives the minimum `logging.level` for each `events.csv` token. For instance, `TRACK_CONFIRM` appears from `L1`, `DEADLINE_MISS` from `L2` and `LOOK_END` at `L3`. [CH12](12_logs_manifest.md) defines the columns and binary records.

### 3.2.2 Queued events

The simulator, or *host*, maintains the job queue and antenna timeline and calls the plug-ins. Each plug-in owns one or more layers. L1 requests tracking looks, L2 selects jobs and L3 controls which confirmed tracks enter or leave service. Number the plug-ins from zero in order of their lowest layer.

A *cue* is the initial simulated search report for a target. The host uses `INIT` jobs for acquisition and `CONFIRM` jobs for confirmation. A `TRACK` job observes a track in service. In [scheduled search](08_resource_management.md#mdl-rrm-search-v1), a *frame* is one search period and `SEARCH` jobs use beam time for individual cells. A *reserved block* sets aside a fixed interval for search. A [decision hold](08_resource_management.md#mdl-rrm-decovh-v1) occupies the antenna for time charged to a policy decision.

When several events fall in the same microsecond, the engine takes the lowest **class** among the items now waiting. Target lifetimes begin or end first (1). A finished look updates the tracks (2), so the evaluator can score them (3) before the policy hears the result (4). New cues, track initiations and confirmations follow (5), then changes in antenna availability, search frames, track checks and timers (6). Jobs can then be released or expire, and admission decisions can time out (7). Newly released jobs can compete at the next dispatch. Dwell starts follow (8). The run ends last (9), before any dispatch at that time.

Within a class, lower rank comes first, then smaller **entity number** $`\iota`$, then earlier insertion ([3.3.1](#331-queue-key)). The entity identifies the subject of the event, such as a job or track. The [kind code](../../src/core/event_queue.hpp) selects the handler.

The **payload** column gives the unsigned 64-bit words `a`, `b`, `c` in order and the separate unsigned 32-bit version `v`. Unspecified values are zero. A dash means no payload words. For a class 4 hook, `a` identifies a saved copy of the arguments.

| Class | Rank | Code and kind | Enqueued by | Entity | Payload and version | Handler action |
|---|---|---|---|---|---|---|
| 1 | 0 | 1 `TRUTH_SPAWN` | Run setup | Target ID | — | Record the initial state, notify the evaluator and increment the live target count. Schedule the [end and cue](#332-initial-enqueue-order). |
| 1 | 2 | 3 `TRUTH_END` | Spawn handler | Target ID | `DECLARED_END` (1) | Record the end, notify the evaluator and decrement the count. |
| 2 | 0 | 4 `LOOK_END` | Dispatcher at job start | Track ID, or job ID for `SEARCH` | Job ID, $`t_s`$ | Complete the job, process the return or advance search and queue `HOOK_LOOK_COMPLETE` where applicable ([Algorithm 3.4](#34-one-closed-loop-cycle), step 7). |
| 3 | 0 | 5 `EVAL_TICK` | Setup, then preceding tick | 0 | — | Record truth samples of live targets in increasing target ID order, call the evaluator and schedule the next tick. |
| 4 | 0 | 6 `HOOK_LOOK_COMPLETE` | Host during `LOOK_END` | As for `LOOK_END` | Saved arguments. For policy-only delivery, also `b=1`, `c` = job ID | Deliver the finished job and, when present, the tracking outcome to the `LOOK_END` recipients. |
| 4 | 1 | 7 `HOOK_TRACK_DELETED` | Host at track termination | Track ID | Saved arguments, `b=1` only for a deferred track | Report the deletion to the applicable `TRACK_DELETED` recipients. |
| 4 | 2 | 8 `HOOK_TRACK_CONFIRMED` | Host during `TRACK_CONFIRM` | Track ID | Saved arguments | Offer the track for admission and deliver the confirmed track view under the [admission rules](08_resource_management.md#admission-transitions). |
| 4 | 3 | 9 `HOOK_JOB_DISCARDED` | Host on expiry of a `TRACK` job | Track ID | Saved arguments | Deliver the discarded job to `JOB_DISCARDED` recipients while the track remains in service. |
| 5 | 0 | 10 `CUE` | Spawn handler | Target ID | — | Look up the cue, assign its ID and record it. Give the evaluator the cue with target identity and the tracker the cue alone. |
| 5 | 1 | 11 `TRACK_INIT` | Tracker during `CUE` | Track ID | — | Record initiation and notify the evaluator before the host requests the first `INIT` job. |
| 5 | 2 | 12 `TRACK_CONFIRM` | Tracker at the confirmation decision in `LOOK_END` | Track ID | — | If still live, refresh the view, record confirmation and queue `HOOK_TRACK_CONFIRMED`. |
| 6 | 0 | 13 `RESERVED_BLOCK_END` | Reserved block start | 0 | Block number | Free the antenna and record `BLOCK_END`. |
| 6 | 1 | 14 `OVERHEAD_END` | Dispatcher at the start of a decision hold | 0 | `DECISION` (1) | Free the antenna and record `STOP_END`. |
| 6 | 2 | 15 `RESERVED_BLOCK_START` | Setup, then preceding block start | 0 | Block number | Reserve the antenna, record `BLOCK_START`, notify the evaluator and account for beam time. Queue the end before the next start. |
| 6 | 3 | 16 `FRAME_BOUNDARY` | Setup, then preceding scheduled-search frame | 0 | Frame number | Record the boundary. In frame 0 create the first job of each search cell in cell order. Schedule the next boundary, then call `FRAME` recipients. |
| 6 | 4 | 17 `TM_TICK` | Setup, then preceding track management tick | 0 | Check number from 1 | Test live tracks in increasing ID order, skipping the track of a running look. Terminate each track that fails, then schedule the next tick with the number incremented. |
| 6 | 5 | 18 `PLUGIN_TIMER` | Host on `set_timer` | Plug-in index | Tag, layer or 0, chain depth | Record the timer and call `on_timer` on the originating object or layer. |
| 7 | 0 | 19 `JOB_RELEASE` | Host on job creation or revision | Job ID | Job ID, `v` = job version | Set `RELEASED`, add the job to the ready set and record the release. |
| 7 | 1 | 20 `JOB_EXPIRE` | Host for a job with an expiry | Job ID | Job ID, `v` = job version | Discard the unstarted job, emit `JOB_DISCARD` and report the job. Advance a search task or queue the discard hook for a tracking job. |
| 7 | 2 | 23 `ADMISSION_TIMEOUT` | Host on first deferral | Track ID | —, `v` = deferral generation | Remove the deferral. If the track is live, admit it, warn and finish confirmation delivery. |
| 8 | 0 | 21 `DWELL_START` | Dispatcher at a non-search job start | Dwell index from 0 | Same index | Record the indexed command and have the sensor execute that dwell. |
| 9 | 0 | 22 `SCENARIO_END` | Run setup | 0 | — | Record the endpoint, finish decisions in the evaluator, end tracks and account for unserved jobs. [Stop the loop](#333-processing-loop). |

**Hooks.** Class 4 items, `FRAME_BOUNDARY` and `PLUGIN_TIMER` notify plug-ins. An `ADMISSION_TIMEOUT` can also trigger confirmation calls. A class 4 item preserves its arguments at enqueue time, so a callback can see newer state through its context. [CH08 8.6a.2](08_resource_management.md#86a2-hooks-and-timing) gives the recipients, their order and the arguments.

**Confirmation.** The tracker decides confirmation inside `LOOK_END` and tells the evaluator at once, so an `EVAL_TICK` at that time sees the decision. The host begins notifying the policy later in the same microsecond. CH08 8.6a.2 covers [admission and deferral](08_resource_management.md#admission-transitions) and [timer delivery](08_resource_management.md#timer-delivery).

### 3.2.3 Record events defined here

These [event rows](../../schemas/events.schema.toml) require no separate queue item. The table gives the fields supplied by the operation in addition to its time. [CH12 12.3.2](12_logs_manifest.md#1232-event-table) defines their encoding.

| Token | When emitted | Fields |
|---|---|---|
| `LOOK_START` | Dispatch after preparing any commands | Job ID, track ID if applicable, dwell count, first dwell start and job kind |
| `CLAMP_MIN_REVISIT` | A job request or update raises the requested release to respect the minimum revisit interval | Job and track IDs, requested release and release |
| `TRACK_DELETE` | Termination for any reason except a predicted coverage exit | Track ID, reason, consecutive missed detections, existence probability and range and angular standard deviations when available. |
| `COVERAGE_EXIT` | Termination for a predicted coverage exit | Track ID, [coverage reason](04_coordinates_earth.md#453-coverage-test-and-callers) and predicted range, bearing and elevation when available |

[CH08 8.6a.2](08_resource_management.md#admission-transitions) defines the records for admission, rejection and shedding.

### 3.2.4 Truth lifetime

A target is alive on $`[t_{spawn},t_{stop})`$, where $`t_{stop}`$ is the earlier of $`T_{end}`$ and the declared end of its lifetime ([EQ-05-059](05_target_models.md#eq-05-059)). Outside this interval a truth query returns the nearer endpoint state with `alive=false`. A dwell starting at the stop time therefore gets no echo from that target.

Only an earlier stop produces `TRUTH_END`. Consequently, the target count recorded at `SCENARIO_END` counts spawns without a corresponding end event, even though no target is alive at that instant under the query rule.

## 3.3 Event queue and ordering within one µs (INF-EVENTQ-v1)

<a id="inf-eventq-v1"></a>
### INF-EVENTQ-v1 Queue key and instant-processing loop

An **instant** comprises all processing at one timestamp. Take the least pending key after each handler. When the queue has no more work at that time, the dispatcher may start a job, which can put its first dwell back into the same instant.

### 3.3.1 Queue key

<a id="eq-03-008"></a>
**EQ-03-008 Event key** [A] to order simultaneous work by function, entity and insertion (ADR-0051)

```math
\kappa(\xi)=\left(t(\xi),c(\xi),2^{48}\rho(\xi)+\iota(\xi),q(\xi)\right).
```

For event $`\xi`$, use the time $`t`$ and the [class, rank and entity](#322-queued-events) $`c,\rho,\iota`$. The caller supplies $`0\le\iota\lt 2^{48}`$. Pack the third component by shifting the unsigned rank left 48 bits and adding the entity. Extract the entity from the low 48 bits. The run-wide sequence $`q`$ starts at 1 for the first successful enqueue.

<a id="eq-03-009"></a>
**EQ-03-009 Lexicographic order** [D]

```math
\kappa(\xi_a)\lt\kappa(\xi_b)
\ \Longleftrightarrow\
\exists i\in\{1,2,3,4\}:
\left(\forall l\lt i,\ \kappa_l(\xi_a)=\kappa_l(\xi_b)\right)
\land\kappa_i(\xi_a)\lt\kappa_i(\xi_b).
```

Compare the four key components from left to right, stopping at the first difference. Only pending items compete. For example, when `TRACK_CONFIRM` in class 5 queues `HOOK_TRACK_CONFIRMED` in class 4, the hook runs ahead of any remaining class 5 items.

**Enqueue.** Check in this order and abort on the first failure with `E-RES` (`ABORT_RESOURCE`) at the current engine time, −1 before the first instant.

1. Require a known kind with the class and rank in [3.2.2](#322-queued-events), otherwise `INTERNAL`.
2. Reject a time below `max(now,0)` with `INTERNAL`. **At the current time any class may enter**, even with a smaller key than the item being handled.
3. Reject a time at or above `kTimeEnd` with `TIME_OVERFLOW`.
4. If the queue already holds [the limit](#333-processing-loop) of $`N_Q`$ items, stop with `QUEUE_LIMIT`. Count every resident item, including those awaiting cancellation checks.
5. Increment the unsigned 64-bit sequence counter, overwrite the item's sequence and insert it in the minimum-priority queue.

**Lazy cancellation.** A revision or cancellation can invalidate a queued event. Keep it in the queue until extraction and count the step before testing whether the item is stale. Only the following three kinds can be stale.

| Item | Treat as stale if |
|---|---|
| `JOB_RELEASE` | Job `a` is absent, its version differs or its state is not `PENDING`. |
| `JOB_EXPIRE` | Job `a` is absent, its version differs or its state is neither `PENDING` nor `RELEASED`. |
| `ADMISSION_TIMEOUT` | No deferral exists for the track in the key or its generation differs from the item version. |

An optional observer can inspect execution and request a stop. A stale item has no handler call, no control wake-up and no observer call for that step. An instant containing only stale items can still reach the step limit, and the observer still sees the instant boundaries if it completes normally.

### 3.3.2 Initial enqueue order

During setup, construct the target world and cache at most one [cue](05_target_models.md#mdl-tgt-cue-v1) per target. The [host](../../src/app/run_context.cpp) assigns the initial sequence numbers in the following order after the run-start records. Skip an excluded occurrence without consuming a number.

1. `SCENARIO_END` at $`T_{end}`$.
2. One `TRUTH_SPAWN` per target, in increasing target ID order, at its spawn time.
3. `EVAL_TICK` at 0.
4. `TM_TICK` number 1 after one check period if that time is at or before $`T_{end}`$.
5. At `search.phase_us` strictly before $`T_{end}`$, enqueue `FRAME_BOUNDARY` for frame 0 under `SCHEDULED` or `RESERVED_BLOCK_START` for block 0 under `RESERVED`. Skip this step under `NONE`.
6. With the engine clock still at −1, call `init` at time zero in increasing plug-in index order. Enqueue timers as the calls request them.

At spawn, enqueue `TRUTH_END` if required by [3.2.4](#324-truth-lifetime), then `CUE` if one was generated. A cue at spawn time is eligible immediately. On delivery, assign `cue_id` from a run-wide unsigned 32-bit counter starting at zero, then increment it. Even if the tracker warns of a possible duplicate (`W-CUEDUP`), it creates a tentative track and queues `TRACK_INIT` at the cue time.

The following periods are internal constants, with no configuration keys. Each tick adds its period **after** its work and queues the next tick through $`T_{end}`$ inclusive.

| Constant | Value (µs) | Use |
|---|---|---|
| `evaluation.grid_us` | 50,000 | Interval between `EVAL_TICK` items |
| `track_mgmt.check_period_us` | 50,000 | Interval between `TM_TICK` items |

When an `EVAL_TICK` falls at $`T_{end}`$, the evaluator enters the tick, flushes pending updates and applies earlier pointing checks, then returns before grid scoring. The endpoint decision belongs to `SCENARIO_END`. A `TM_TICK` at the endpoint still performs its check.

Search frames and [reserved blocks](08_resource_management.md#alg-8-10) can start only **before** $`T_{end}`$. The queue can still hold later block ends, job events, hold ends and timers when the run ends.

### 3.3.3 Processing loop

The [engine](../../src/core/engine.cpp) advances the clock to the next queued time. At that time it alternates between processing events and asking the host to dispatch. The following fixed limits bound queue growth and work at one instant [A]. They have no configuration keys.

| Limit | Value | What counts |
|---|---|---|
| `engine.event_queue_max` ($`N_Q`$) | 4,194,304 | Queued items, including stale ones (256 MiB at capacity [D]) |
| `engine.instant_step_max` ($`N_I`$) | 1,000,000 | Steps at one timestamp, counted below |

**Algorithm 3.3a. Run loop.** Start with `now = -1`, `started = false` and the [initial queue](#332-initial-enqueue-order). If an observer is present, pass the current read view as the last argument of each observer call in both algorithms. Otherwise skip the calls and continue.

```text
run()
    if started then abort E-RES INTERNAL at now
    started = true
    first = true
    loop
        if queue.empty() then abort E-RES INTERNAL at now
        t = queue.minimum().time
        if before_instant(t) == STOP_USER
            stop_point = (now, -1)
            return STOPPED_BY_OBSERVER
        now = t
        result = process_instant(t, first)
        first = false
        if result == END then return SCENARIO_END
        if result == STOPPED then return STOPPED_BY_OBSERVER
        next = -1 if queue.empty() else queue.minimum().time
        after_instant(t, next)
```

**Algorithm 3.3b. One instant.** A step increments a signed 64-bit count. Abort with `E-RES` (`STEP_LIMIT`) as soon as the increment gives a value above $`N_I`$. At each `poll` call `at_step(kind,t,steps)`. If it returns `STOP_USER`, save `(t,steps)` and return `STOPPED` from `process_instant` immediately.

```text
process_instant(t, first)
    steps = 0
    ctrl = first
    loop
        (a) while !queue.empty() and queue.minimum().time == t
                item = queue.pop_min()
                count_step()
                if stale(item) then continue the while loop
                handle(item)
                if item.class in {2, 4, 5, 6, 7} then ctrl = true
                if item.class == 9 then return END
                poll(QUEUE_ITEM)

        (b) if !ctrl then return DONE
            result = dispatch(t)
            if result == BEAM_BUSY then return DONE
            count_step()
            poll(DISPATCH)
            if result == STARTED then continue the outer loop

        (c) if !idle_hook_due(t) then return DONE
            count_step()
            call_idle_hook(t)
            poll(IDLE_HOOK)
            continue the outer loop
```

**(a) Drain the current time.** Start with `ctrl` set only at the first instant. Handling any item of class 2, 4, 5, 6 or 7 sets it for the rest of the instant, including retries. Class 9 ends the loop immediately after its handler.

**(b) Try dispatch.** With `ctrl` set, call the [dispatcher](08_resource_management.md#alg-8-4) even if the antenna is busy. For the `WORK-CONSERVING` timeline its return value determines the next step.

- `BEAM_BUSY` ends the instant without a step or poll.
- `STARTED` counts one step for starting a look or a decision hold. Return to (a), where the first dwell can run in the same microsecond.
- `NOT_STARTED` means no job was eligible. Count one step and continue to (c).

**(c) Report an idle antenna.** The host considers `on_beam_idle` once per uninterrupted idle interval ([Algorithm 8.4](08_resource_management.md#alg-8-4)). If the host has already considered the call or there are no recipients, the instant ends. Otherwise count one step for all recipients together, call them and return to (a). A recipient may have requested work, so dispatch runs again even if the queue is empty at this time.

**Timers at this instant.** Among pending timers at the same time, take the lowest plug-in index first and break ties by insertion order. Only a callback on the combined interface `IPolicy` can set a zero-delay timer, which runs later in the same microsecond before the next dispatch. Attempting a 65th zero-delay timer in one chain stops the run with `E-PLG` (`PLUGIN_ZERO_TIMER_LIMIT`), even in `LENIENT` mode. CH08 8.6a defines the [chain and its limit](08_resource_management.md#timer-delivery).

<a id="example-instant"></a>
**Example of one instant [D].** A look on track 1 starts at 1,198,000 µs and ends at 1,200,000 µs. Job 8 on track 2 has waited since its release at 1,199,000 µs and is due at 1,250,000 µs. At 1,200,000 µs only the look end, evaluation tick and track management tick are pending. Both tracks stay in service.

Each look uses two dwells. Set $`t_d=1{,}000`$, $`t_{sw}=0`$, $`T_{min}=100{,}000`$ and $`T_{end}=2{,}000{,}000`$ µs. Assume no search, decision hold, expiry or unrelated events through the end of job 8. Job 8 is the only waiting job. With a plug-in for L1 only, the host uses [earliest deadline first](08_resource_management.md#eq-08-012). Track 1 receives a detection, so L1 requests its next job with an explicit release at 1,300,000 µs, a deadline at 1,550,000 µs and no latest start. The minimum revisit interval permits a start from 1,298,000 µs, so the release stands.

| Step | Operation (class, rank) | Effect |
|---|---|---|
| 1 | `LOOK_END` (2, 0) | Free the antenna, update track 1 and queue `HOOK_LOOK_COMPLETE`. |
| 2 | `EVAL_TICK` (3, 0) | Score the updated track. |
| 3 | `HOOK_LOOK_COMPLETE` (4, 0) | Accept L1's request and queue `JOB_RELEASE` for 1,300,000 µs. |
| 4 | `TM_TICK` (6, 4) | Check both tracks. |
| 5 | Dispatch | Start job 8. Queue dwell starts at 1,200,000 and 1,201,000 µs and `LOOK_END` at 1,202,000 µs. |
| 6 | `DWELL_START` (8, 0) | Execute dwell 0. |

Dispatch now returns `BEAM_BUSY`, so there is no seventh step. The evaluator saw the update before L1 reacted, and the new request was already in the queue when job 8 started.

**Ending a run.** When `SCENARIO_END` reaches the head of the queue, do the following within its counted step.

1. Record the [target count](#324-truth-lifetime) and the number of live tracks. Call `on_scenario_end` on the evaluator for final decisions and closure of scoring intervals ([CH11](11_evaluation_metrics.md)).
2. End the remaining tracks in track ID order without individual termination checks in the evaluator, job cancellations or deletion callbacks.
3. Emit `JOB_UNSERVED` and a `JOB` record for each unstarted job in job ID order, leaving its state unchanged. Return without draining later events.

The [run driver](../../src/app/run.cpp) then checks the floating-point controls ([3.7.2](#372-floating-point-environment-and-build-msvc-x64)). Failure gives `ABORT_RESOURCE` (`MXCSR_END`) and skips `on_run_ending` and `finish_run`. An exception escaping the loop also bypasses both. For a successful end check or an observer stop, call `on_run_ending` if present, with `OK` or `ABORT_USER` respectively.

Only `OK` proceeds to `finish_run`. Call all plug-in finalizers in index order, then emit the counter rows and binary `COUNT` records. Finish evaluation, close `tracks.csv` rows by increasing track ID, emit run metrics through the record bus and finally emit quantiles. Output finalization follows separately, including for stopped runs ([CH12](12_logs_manifest.md)).

### 3.3.4 Look timing and eligibility

A job occupies the antenna on $`[s_J,f_J)`$, so a look that ends exactly when the next reserved block starts leaves the antenna free for that block.

<a id="eq-03-010"></a>
**EQ-03-010 Dwell starts, completion and run-end test** [D]

```math
\begin{aligned}
C_J &= k_J t_d+t_{sw}, & f_J &=s_J+C_J\le T_{end},\\
t_s &=s_J+t_{sw}, & t^{dw}_{J,h}&=t_s+h\,t_d,\quad 0\le h\lt k_J .
\end{aligned}
```

Here $`h`$ counts dwells from zero as in [EQ-08-003](08_resource_management.md#eq-08-003). [EQ-06-013](06_radar_sensor_model.md#eq-06-013) uses $`i`$ for the same index. Each `INIT`, `CONFIRM` or `TRACK` dwell has a `DWELL_START` at $`t^{dw}_{J,h}`$. For `SEARCH` the host still computes $`t_s`$ and $`f_J`$ but queues only the look end. PHAROS assumes zero beam switching time by default.

The [eligibility test](08_resource_management.md#eq-08-004) allows completion at run end. A job can pass this test and still finish after its deadline $`d_J`$.

### 3.3.5 Return delivery and other rules

The sensor samples truth at [each dwell start](06_radar_sensor_model.md#eq-06-013) and delivers one complete return at `LOOK_END`. With `BLAIR-OR`, which tests each dwell separately, the tracker receives detections in dwell order and then bin order. With noncoherent integration (`NCI`) it receives a single list in bin order. The [measurement time](06_radar_sensor_model.md#eq-06-014) can therefore precede the time at which the tracker acts on it.

Each nonempty list groups detections with the same measurement time. Within a group the tracker associates detections before updating tracks in increasing ID order. An observation of one track can also update another, an *opportunistic update*. Each group sees the results of earlier groups. Unassigned detections are recorded, while new tracks start with a [cue](#322-queued-events).

**Record of INF-EVENTQ-v1** ([registry](../../registry/exe.toml))

| Field | Specification |
|---|---|
| Variants | `LEX-KEY` (default, only variant) |
| Domain and errors | [Enqueue checks](#331-queue-key) and [step limits](#333-processing-loop). An empty queue before `SCENARIO_END` or a second call to `run` gives `E-RES` (`INTERNAL`). |
| Code | [event_queue.hpp](../../src/core/event_queue.hpp), [engine.hpp](../../src/core/engine.hpp), [engine.cpp](../../src/core/engine.cpp), [run_context.cpp](../../src/app/run_context.cpp) |
| Tests | [TV-EXE-004](#tv-exe-004), [TV-EXE-005](#tv-exe-005), [TST-EXE-005](#tst-exe-005), [TST-EXE-006](#tst-exe-006) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-006"></a>REQ-EXE-006 | Each extraction shall take the least key then pending under [EQ-03-008](#eq-03-008) and [EQ-03-009](#eq-03-009). | Exact static order, including a separate tie by sequence. For 1,000 shuffled insertion orders, zero differences after omitting sequence numbers. A newly inserted smaller key runs first. | [test_event_queue.cpp](../../tests/unit/kernel/test_event_queue.cpp) `[TST-EXE-005]` and `[kernel][eventq]`. [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[kernel][enqueue]` |
| <a id="req-exe-007"></a>REQ-EXE-007 | The engine shall follow (a), (b) and (c) of [Algorithm 3.3b](#333-processing-loop), including retries. | All 28 rows of [TV-EXE-005](#tv-exe-005) match exactly. The idle instant has four steps. | [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[TST-EXE-006]` |
| <a id="req-exe-008"></a>REQ-EXE-008 | The host shall make at most one pass over idle recipients per uninterrupted idle period. | One idle step at 1,006,000 µs and none at the timer at 1,011,000 µs in [TV-EXE-005](#tv-exe-005). | [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[TST-EXE-006]` |
| <a id="req-exe-035"></a>REQ-EXE-035 | After the first instant, the engine shall skip dispatch and idle delivery unless it handled an item of class 2, 4, 5, 6 or 7 at that time. | Zero calls at later truth-only, evaluation-only, dwell-only and stale-only instants. | [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[kernel][loop][ctrl]` |
| <a id="req-exe-009"></a>REQ-EXE-009 | Handlers shall scan live targets, live tracks and ready jobs in increasing ID order. | Strictly increasing IDs within each scan. | [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` checks rejection of descending or duplicate target IDs at sensor construction. The three scans together are not tested in v1.0.1. |
| <a id="req-exe-010"></a>REQ-EXE-010 | Truth events and `EVAL_TICK` shall not be delivered to radar control or plug-ins. | Zero control calls counted by the host during those items. No target field in `Cue`. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` on the six benchmark scenarios and `SCN-ARC-SINGLE`. [test_cue_sim.cpp](../../tests/unit/targets/test_cue_sim.cpp) `[targets][cue]` checks the type. |
| <a id="req-exe-011"></a>REQ-EXE-011 | A look shall not start if completion would exceed $`T_{end}`$. | An otherwise eligible job alone at $`T_{end}-C_J`$ completes. Released 1 µs later it remains unserved. | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="req-exe-012"></a>REQ-EXE-012 | Exceeding either engine limit shall stop the run with `E-RES`. | With limits reduced separately, item 1,025 gives `QUEUE_LIMIT` before the first instant. Step 1,001 gives `STEP_LIMIT` at 1 µs after 1,000 handlers. | [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[kernel][limits]` |

### 3.3.6 TV-EXE-004 Static extraction order

[TV-EXE-004](#tv-exe-004) fixes extraction from a queue populated in advance, including each item's creation sequence.

### 3.3.7 TV-EXE-005 Instant loop and idle hook

[TV-EXE-005](#tv-exe-005) fixes the sequence of handlers, dispatches and idle delivery with scripted handler effects. The [loop test](#tst-exe-006) continues past the vector to check the next two ticks and the step counts. The [policy tests](../../tests/unit/rrm/test_policy_api.cpp) exercise deferred admission and same-time timers with the plug-in host.

## 3.4 One closed-loop cycle

The queue represents a look by its dwell starts, its end and any hooks that report the outcome. **Algorithm 3.4** follows job $`J`$ from selection to the next dispatch opportunity. Steps 1–5 run inside one [dispatch](#333-processing-loop), step 6 at each dwell start and steps 7–10 at $`f_J`$. Other events can run between dwells.

1. **Select** one eligible job by the [dispatch rule](08_resource_management.md#mdl-rrm-dispatch-v1).

2. **Start the job.** Set `RUNNING`, take $`s_J`$ as the current time and compute $`f_J`$ and $`t_s`$ by [EQ-03-010](#eq-03-010) ([Algorithm 8.5](08_resource_management.md#alg-8-5)).

3. **Prepare the beam commands.** For `SEARCH`, go to step 5. For `INIT`, `CONFIRM` and `TRACK`, choose the [threshold](08_resource_management.md#eq-08-028) and prepare one command per dwell. Predict the track to $`t_s`$ and set the [pointing and range gate](08_resource_management.md#mdl-rrm-pointing-v1) under the chosen pointing rule.

4. **Check the aim.** Before any dwell runs, give the evaluator the track ID, $`s_J`$, the prediction for $`t_s`$ and the first command's aim. It uses $`t_s`$ for the pointing error ([CH11](11_evaluation_metrics.md)).

5. **Queue the look.** Record `LOOK_START`, queue `DWELL_START` in command order and then `LOOK_END` at $`f_J`$. The antenna stays busy until then. For a look with commands, call [`begin_look`](06_radar_sensor_model.md#6133-execution-procedure) with $`t_s`$ and $`k_J`$ before the engine resumes.

6. **Execute each dwell.** Record `DWELL` in `timeline`. At that dwell's start the [sensor](06_radar_sensor_model.md#6133-execution-procedure) samples the targets and keeps the echo contributions until the look ends.

7. **Complete the look.** The `LOOK_END` handler finishes the following operations before the engine takes another item.

   **(a)** Free the antenna, set the job to `DONE` and record its completion, including `DEADLINE_MISS` if $`f_J>d_J`$ ([Algorithm 8.6](08_resource_management.md#alg-8-6)).

   **(b)** For a look with commands, compute the [detections](#335-return-delivery-and-other-rules). Record them before the truth rows. Send the true origins to the evaluator, then give the tracker the detections without those identities.

   **(c)** For `SEARCH`, skip (b), [advance the search cell](08_resource_management.md#alg-8-7) and go to (g).

   **(d)** Associate detections, update the tracks and then add the look to the scheduled track's history. For a tentative track, request another host job, confirm the track or end it. For a confirmed track, test for deletion (CH07 [7.6](07_tracker_track_management.md#76-gating-and-association), [7.7](07_tracker_track_management.md#77-initiation-and-confirmation) and [7.10](07_tracker_track_management.md#710-operational-deletion)).

   **(e)** Save the outcome, including whether the scheduled track received a detection and whether it will end. For `TRACK`, queue `HOOK_LOOK_COMPLETE` now.

   **(f)** If the track ends, let the evaluator check it one last time. Record the termination, [cancel unstarted jobs](08_resource_management.md#alg-8-18) and queue `HOOK_TRACK_DELETED` for a confirmed track by the [hook rules](08_resource_management.md#86a2-hooks-and-timing). Then remove the track ([CH07 7.10.3](07_tracker_track_management.md#7103-decision-order-and-effects)).

   **(g)** For `INIT`, `CONFIRM` and `SEARCH`, queue a completion without a tracking outcome if a policy subscribes to `LOOK_END`.

8. **Evaluate.** A coincident `EVAL_TICK` sees the result of step 7 before any completion callback. At $`T_{end}`$ the [endpoint rule](#332-initial-enqueue-order) applies.

9. **Report to the policy.** Deliver any queued completion in [recipient order](08_resource_management.md#algorithm-8-12). If L1 requests a new job $`J'`$ here, the host [queues `JOB_RELEASE`](08_resource_management.md#alg-8-1) at $`\max(r_{J'},t)`$, where $`t`$ is the current time. For a missed detection on a `TRACK` look, apply the [relook rule](08_resource_management.md#mdl-rrm-relook-v1) after the callbacks if the track remains in service. A deletion hook from (f) follows the completion, whose saved outcome remains available even after removal.

10. **Try dispatch again.** Drain the remaining events at $`f_J`$, including any releases due now. Unless the run ends, return to [step (b)](#333-processing-loop) and take the idle path on `NOT_STARTED`.

**Example of one look [D].** Follow job 8 from [step 5 of the example in 3.3.3](#example-instant). Its dwells start at 1,200,000 and 1,201,000 µs. The look ends at 1,202,000 µs, before its deadline of 1,250,000 µs. Track 2 receives a detection and stays in service. In step 9, L1 requests two more dwells in `PERIODIC` mode with period 250,000 µs and no latest start.

Under the default `DEFER-MINREV` rule, [EQ-08-015](08_resource_management.md#eq-08-015) gives a release of $`\max(1{,}250{,}000,1{,}202{,}000,1{,}200{,}000+100{,}000)=1{,}300{,}000`$ µs and a deadline of 1,550,000 µs. The antenna is free at 1,202,000 µs, but neither track's next job is released yet.

## 3.5 Random numbers (INF-RNG-v1)

<a id="inf-rng-v1"></a>
### INF-RNG-v1 Keyed random streams

A stream supplies the random values for one purpose, such as the echo phase of one target at a given dwell start. Opening the stream again starts the same sequence from its first word. A draw from one stream leaves the positions of all other streams unchanged.

### 3.5.1 Generator

Derive a 64-bit key $`K`$ from the master seed $`M`$, run field $`r`$, purpose code $`p`$, entity $`e`$ and index $`j`$. [Section 3.6](#361-purpose-codes) assigns the fields. Treat all five as unsigned 64-bit integers. Use logical right shift $`\gg`$, bitwise exclusive OR $`\oplus`$ and arithmetic modulo $`2^{64}`$, including in multiples of the increment.

The generator uses the following fixed constants. The transforms also use `TWO_PI` and `INV_SQRT2` from the [shared constants](#shared-constants).

| Constant | Value | Use |
|---|---|---|
| $`\gamma`$ | `0x9E3779B97F4A7C15` | Increment |
| $`A,B`$ | `0xBF58476D1CE4E5B9`, `0x94D049BB133111EB` | Multipliers in `mix64` |

<a id="eq-03-011"></a>
**EQ-03-011 Mixing one word** [P] [Vigna (2015)](C_references.md#vigna-splitmix64), `splitmix.c`, `next()`

```math
\begin{aligned}
z_1&=(z\oplus(z\gg30))A,\\
z_2&=(z_1\oplus(z_1\gg27))B,\\
\mathrm{mix64}(z)&=z_2\oplus(z_2\gg31).
\end{aligned}
```

<a id="eq-03-012"></a>
**EQ-03-012 Key derivation** [A] to give each purpose a reproducible sequence of its own (ADR-0014)

```math
\begin{aligned}
h_0&=\mathrm{mix64}(M+\gamma),\\
h_1&=\mathrm{mix64}(h_0\oplus(r+\gamma)),\\
h_2&=\mathrm{mix64}(h_1\oplus(p+2\gamma)),\\
h_3&=\mathrm{mix64}(h_2\oplus(e+3\gamma)),\\
K&=\mathrm{mix64}(h_3\oplus(j+4\gamma)).
\end{aligned}
```

Each $`h_i`$ is the result after incorporating one more field. For fixed $`M,r,p,e`$, distinct indices give distinct $`K`$ [D]. Each combined shift and XOR step is invertible from the high bits down, and multiplication by an odd word is invertible modulo $`2^{64}`$.

<a id="eq-03-013"></a>
**EQ-03-013 State and raw word** [P] Vigna, `next()`

```math
s_n=s_{n-1}+\gamma,\qquad x_n=\mathrm{mix64}(s_n),\qquad n=1,2,\ldots
```

Initialize $`s_0=K`$ except for plug-ins. Each `next()` advances the state first and returns $`x_n`$. For example, from state zero it returns `0xe220a8397b1dcdaf` first [D]. The odd increment visits every state once per $`2^{64}`$ draws, so all streams traverse the same cycle [D].

For a plug-in, `ctx.rng(index)` returns a fresh `RngStream` by value. To obtain its initial state, append the eight bytes of $`K`$ in little-endian order to the ASCII bytes of `PHAROS-PLUGIN-RNG` without a terminator. Compute SHA-256 of that sequence and read digest bytes 0 through 7 as a little-endian unsigned integer (CH02 EQ-02-011).

The `draws()` count of a [`Stream`](../../include/pharos/rng.hpp) includes every raw word taken from it, even a word rejected by a transform.

### 3.5.2 Uniform transform

<a id="eq-03-014"></a>
**EQ-03-014 Uniform sample** [D]

```math
m=x_n\gg11,\qquad u=\mathrm{fl}(m\,2^{-53}),\qquad 0\le u\lt 1.
```

`uniform01()` keeps the high 53 bits of one raw word. Both the integer $`m`$ and its power-of-two scaling are exact in binary64. Where a logarithm or power needs a positive input, use $`1-u`$. This is also exact because its numerator on the same grid is $`2^{53}-m`$.

### 3.5.3 Distribution transforms

Each occurrence of $`U`$ below consumes a fresh `uniform01()`. Draw in the stated order, with one stream call per statement, so the order is independent of argument evaluation. Evaluate the expressions in binary64 as in [3.7.2](#372-floating-point-environment-and-build-msvc-x64), including the intermediate roundings. The integer bounds, trial counts, sizes and indices used by these transforms are signed 64-bit values. The public interface marks `complex_normal`, `phase`, `binomial` and `choose_sorted` experimental.

**Real-valued samples.** `uniform(a,b)` requires finite endpoints with $`a\le b`$ and finite $`\mathrm{fl}(b-a)`$. Return `a + (b - a) * U`, consuming one word even when the endpoints coincide. Rounding can give the upper endpoint. For example, with $`a=1`$, $`b=2`$ and $`U=1-2^{-53}`$, the result is 2 [D]. `phase()` returns `TWO_PI * U` in radians.

<a id="eq-03-015"></a>
**EQ-03-015 Standard normal** [B] Box–Muller method, [Box and Muller (1958)](C_references.md#box1958normal)

```math
u_1=1-U_1,\qquad u_2=U_2,\qquad z=\sqrt{-2\ln u_1}\cos(2\pi u_2).
```

`normal()` draws $`U_1`$ first, then $`U_2`$, and returns only the cosine component $`z`$. It saves no second sample.

<a id="eq-03-045"></a>
**EQ-03-045 Complex normal** [D]

```math
(w_r,w_i)=(z_1/\sqrt{2},z_2/\sqrt{2}).
```

`complex_normal()` calls `normal()` twice, first for the real component, then for the imaginary component. Multiply each result by `INV_SQRT2`. The pair uses four words.

<a id="eq-03-016"></a>
**EQ-03-016 Unit-rate exponential** [D]

```math
X=-\ln(1-U).
```

`exponential()` takes one word and evaluates `-log(1.0 - U)`.

**Gamma samples.** `gamma(α)` requires a finite shape $`\alpha>0`$ and returns a unit-scale sample. For $`\alpha\lt 1`$, complete `gamma(α + 1.0)` first, obtaining $`g`$. Then draw $`u=1-U`$ and return `g * pow(u, 1.0 / α)`.

<a id="eq-03-017"></a>
**EQ-03-017 Gamma rejection for $`\alpha\ge1`$** [B] Marsaglia–Tsang method, [Marsaglia and Tsang (2000)](C_references.md#marsaglia2000gamma)

```math
\begin{aligned}
d_{MT}&=\alpha-1/3,& c_{MT}&=1/\sqrt{9d_{MT}},\\
y&=1+c_{MT}x,& v&=y^3,\\
u&\lt 1-0.0331x^4
\quad\text{or}\quad
\ln u\lt \tfrac12 x^2+d_{MT}(1-v+\ln v).
\end{aligned}
```

Compute $`d_{MT}`$ and $`c_{MT}`$ once, using `1.0 / 3.0` and `1.0 / sqrt(9.0 * d_MT)`. Draw $`x`$ with `normal()` until $`y>0`$. Only then form `v = y * y * y` and draw $`u=1-U`$. Test `u < 1.0 - 0.0331 * x * x * x * x` first, then, only if that fails, `log(u) < 0.5 * x * x + d_MT * (1.0 - v + log(v))`. Evaluate successive multiplications and additions from the left. If either test succeeds, return $`d_{MT}v`$. Otherwise start again with a new normal. The shortest accepted path uses three words.

**Integer samples.** `uniform_int(lo,hi)` includes both endpoints and requires $`lo\le hi`$. Compute the width $`R`$ in unsigned 64-bit arithmetic. A zero width denotes the full signed range. In that case return the next word interpreted as signed.

<a id="eq-03-018"></a>
**EQ-03-018 Rejection threshold for a nonzero width** [D]

```math
R=(hi-lo+1)\bmod 2^{64},\qquad \theta_{rej}=(2^{64}-R)\bmod R.
```

Draw raw words until $`x\ge\theta_{rej}`$. Add $`x\bmod R`$ to the unsigned representation of $`lo`$ modulo $`2^{64}`$, then interpret the result as signed. Removing the initial $`\theta_{rej}`$ words from the range leaves a multiple of $`R`$, with equally many representatives of every residue. An interval with equal endpoints still consumes one word.

**Discrete choices.** For these calls $`p`$ denotes a probability. The bound $`2^{24}`$ for trials and selection is fixed.

| Call | Domain | Procedure and consumption |
|---|---|---|
| `bernoulli(p)` | $`0\le p\le1`$ | Return $`U\lt p`$. Draw once even for 0 or 1. |
| `binomial(n,p)` | $`0\le n\le2^{24}`$, $`0\le p\le1`$ | Count the successes in $`n`$ consecutive tests $`U\lt p`$. Use exactly $`n`$ words. |
| `choose_sorted(n,m,out)` | $`0\le m\le n\le2^{24}`$. Provide $`m`$ writable entries when $`m>0`$. | Select $`m`$ distinct integers from $`[0,n)`$ by the swaps below. Each swap takes at least one word. |
| `categorical(w,count)` | Non-null array of `count` finite nonnegative weights, `count` at least 1. Their binary64 sum $`W`$ must be finite and strictly greater than $`2^{-1022}`$. | Sum in index order, draw $`U`$ once and form $`UW`$. Accumulate the same weights from zero in the same order. Return the first zero-based index whose cumulative sum exceeds $`UW`$, or `count - 1` if none does. |

For `choose_sorted`, return immediately when $`m=0`$, even with a null output. Otherwise the following swaps define both the answer and the stream position.

```text
a = [0, 1, ..., n - 1]
for i = 0 through m - 1
    j = uniform_int(i, n - 1)
    swap(a[i], a[j])
write the first m entries to out in ascending order
```

How the other entries are stored does not affect the result.

**Parameters.** [Section 3.6.2](#362-run-indices-and-cells) gives the selection order.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `run.master_seed` | $`M`$ | Master seed | - | `int64` | None | [0, 9223372036854775807] | Fit a signed TOML integer ([Preston-Werner et al. (2021)](C_references.md#toml-v1), Integer) | [A] | `EXPERIMENT` |
| `run.index` | $`r`$ | Run index | - | `int64` | 0 | [0, 4294967295] | Fit the 32-bit run index (ADR-0014) | [A] | `EXPERIMENT` |

### 3.5.4 TV-EXE-001 Key derivation and raw output

[TV-EXE-001](#tv-exe-001) fixes the mixer, derived keys, first raw words and first `uniform01` values.

### 3.5.5 TV-EXE-002 Purpose keys

[TV-EXE-002](#tv-exe-002) fixes sample purpose tuples and their first two outputs, including examples for global scenario and within-run evaluation keys. Its plug-in row starts at $`K`$, before the CH02 transformation.

### 3.5.6 TV-EXE-003 Distribution transforms

[TV-EXE-003](#tv-exe-003) fixes transform results, word counts and rejection boundaries. Additional unit cases cover Bernoulli and categorical draws.

### 3.5.7 TV-EXE-016 Distribution moments and goodness of fit

[TV-EXE-016](#tv-exe-016) gives moment and distribution checks for 11 samples, counting the two complex components separately. The unit test adds Bernoulli and categorical samples.

**Record of INF-RNG-v1** ([registry](../../registry/exe.toml))

| Field | Specification |
|---|---|
| Variants | `SPLITMIX64` (default, only variant) [A] for reproducible streams from one word of state (ADR-0014). Generator family [B] [Steele et al. (2014)](C_references.md#steele2014splitmix). |
| Domain and errors | A failed argument check in [3.5.3](#353-distribution-transforms), including a NaN argument, throws `rng::DomainError` (`RNG_DOMAIN`) before any draw. If it reaches the plug-in host or run boundary, the error is `E-NUM` at the current time. |
| Code | [rng.hpp](../../include/pharos/rng.hpp), [key.hpp](../../src/core/rng/key.hpp), [key.cpp](../../src/core/rng/key.cpp), [plugin_key.cpp](../../src/core/rng/plugin_key.cpp), [stream.cpp](../../src/core/rng/stream.cpp) |
| Tests | [TV-EXE-001](#tv-exe-001), [TV-EXE-002](#tv-exe-002), [TV-EXE-003](#tv-exe-003), [TV-EXE-016](#tv-exe-016) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-013"></a>REQ-EXE-013 | Random values affecting results shall come from INF-RNG-v1. | Zero occurrences of `<random>` or `rand(` in the eight pairs of plug-in source and header files checked. | [test_sources.cpp](../../tests/unit/plugins_l1/test_sources.cpp) `[sources]` and [test_meta.cpp](../../tests/unit/plugins_l2/test_meta.cpp) `[policies_l2][meta]` check these strings. |
| <a id="req-exe-014"></a>REQ-EXE-014 | Key derivation and raw draws shall follow [EQ-03-011](#eq-03-011) through [EQ-03-014](#eq-03-014). | Zero bit differences in the keys, words and specified uniform samples. | [test_rng_keys.cpp](../../tests/unit/base/test_rng_keys.cpp) `[TV-EXE-001]` and `[TV-EXE-002]` |
| <a id="req-exe-015"></a>REQ-EXE-015 | Transforms shall use the draw and operation order of [3.5.3](#353-distribution-transforms). | Exact integers and word counts, relative tolerance $`10^{-14}`$ for the approximate real results. For 13 samples, absolute z statistics for the mean and variance at most 3.2905 and scaled Kolmogorov–Smirnov statistics where tested at most 1.9495. The minimum of 35 p-values times 35 must exceed 0.01. | [test_rng_dist.cpp](../../tests/unit/base/test_rng_dist.cpp) `[TV-EXE-003]`, [test_rng_edges.cpp](../../tests/unit/base/test_rng_edges.cpp) and [test_rng_choose.cpp](../../tests/unit/base/test_rng_choose.cpp) `[base][rng]`, [test_rng_moments.cpp](../../tests/unit/base/test_rng_moments.cpp) `[TV-EXE-016]` |
| <a id="req-exe-016"></a>REQ-EXE-016 | Each full expression shall make at most one draw call on a given stream. | Zero expressions with two such calls. | Not tested in v1.0.1. |

## 3.6 Purpose codes and CRN keys

Common random numbers (CRN) let two policies see the same random input for a shared observation. The key specifies what counts as shared. For example, receiver noise belongs to a bin in a dwell, so two targets in that bin encounter one noise sample together.

### 3.6.1 Purpose codes

Use these fixed purpose codes in [EQ-03-012](#eq-03-012). The run field is $`r`$ except where indicated. As in [CH06](06_radar_sensor_model.md#eq-06-013), use $`t_i^{dw}`$ for the start in µs of dwell $`i`$ in the look, counting from zero. A target field holds its `TargetId`.

| Code | Purpose | Entity $`e`$ | Index $`j`$ | Stream use |
|---|---|---|---|---|
| 1 | `SCENARIO` | Generated target | Parameter ordinal | One uniform per draw of that parameter ([CH10](10_scenarios.md)). |
| 2 | `TRAJECTORY` | Target | 0 | One sequence per [random trajectory](05_target_models.md#mdl-tgt-airrand-v1). |
| 3 | `RCS` | Target | Illumination count for `INDEPENDENT`, grid index for `OU-GRID` | [Radar cross section](05_target_models.md#mdl-tgt-rcsfluct-v1) fluctuations. |
| 4 | `RX-NOISE` | $`t_i^{dw}`$ | [EQ-03-019](#eq-03-019) | Receiver noise per computed bin. |
| 5 | `PHASE` | Target | $`t_i^{dw}`$ | One `uniform01` multiplied by `TWO_PI` per qualifying target and dwell. |
| 6 | `PLUGIN` | Lowest layer owned, L1 = 0, L2 = 1, L3 = 2 | Plug-in argument to `ctx.rng` | Plug-in draw order. Apply the [initial-state transformation](#351-generator). |
| 7 | Unused | — | — | The run ledger reserves the name `ORACLE`. |
| 8 | `FALSE-ALARM` | $`t_i^{dw}`$ for `BLAIR-OR`, $`t_s`$ for `NCI` | $`i`$ for `BLAIR-OR`, 0 for `NCI` | Experimental [false alarms](06_radar_sensor_model.md#mdl-rad-fa-v1) set to `ON`. One stream per decision unit. |
| 9 | `CUE` | Target | 0 | One stream if a [cue](05_target_models.md#mdl-tgt-cue-v1) is generated. |
| 10 | `EVAL` | Metric ordinal | Bootstrap replicate, starting at 1 | Campaign resampling ([CH11](11_evaluation_metrics.md)). Use $`2^{64}-1`$ in the run field. |
| 99 | `TEST` | Set by test | Set by test | The test also sets the run field. |

**World inputs.** For each generated member, draw spawn time (0), range (1), bearing (2), altitude (3), speed (4) and course offset (5), then type (6) if choosing from a set of RCS values. Each ordinal has its own stream. A failed spawn coverage or minimum elevation check advances only 1, 2 and 3 for the redraw. A minimum-separation conflict under `REDRAW` advances 1, 2, 3 and 5, in that order.

`MARKOV-CT` draws an exponential for straight duration and three uniforms for turn duration, acceleration and direction, in order. It consumes all four even in the last cycle when the turn would start at or after the stop time. `SINGER-LAT` instead takes one normal at each grid index from zero through the ceiling of lifetime divided by the 50,000 µs truth step, inclusive.

When a target qualifies for a cue, draw bearing and then elevation offsets from two uniforms. If the pointing fails the field-of-view or line-of-sight check, repeat the pair on the same stream, up to 64 pairs in all. If every pair fails, keep the rounded range and use the true angles.

**Illumination and phase.** At each dwell start, a target qualifies if it is alive, in sensor coverage and in the range gate. The first qualifying dwell of the look triggers sampling for all $`k`$ dwells using mean RCS at $`t_s`$. Each qualifying dwell then takes its own phase draw, even if the signal amplitude is zero.

For each target, count earlier looks in which it qualified at least once, including looks for other tracks. Start at zero and increment once at `LOOK_END`. Search bypasses sensing. With [independent fluctuations](05_target_models.md#mdl-tgt-rcscorr-v1), use the count before the increment for the entire look.

- `SW0` uses no stream. For `INDEPENDENT` use one gamma sample for `SW1` or `SW3` and $`k`$ samples in dwell order for `SW2` or `SW4`. The shape is 1 for `SW1` and `SW2`, 2 for `SW3` and `SW4`.

- Experimental `OU-GRID` with `SW1` or `SW3` uses the floor of $`(t_s-t_{\mathrm{spawn}})/10{,}000`$, clamped to zero, where $`t_{\mathrm{spawn}}`$ is the target's spawn time in µs. Advance through each needed grid index from zero, drawing one complex normal per index for `SW1` and two in component order for `SW3`.

**Receiver noise.** Use the bin's position $`b`$ in the full [gate](06_radar_sensor_model.md#eq-06-038), in increasing range. Subtract the lowest bin number from the bin number, retaining the positions of bins that require no computation.

<a id="eq-03-019"></a>
**EQ-03-019 Receiver-noise index** [A] to keep each bin's position independent of which targets contribute

```math
j_{\mathrm{RX}}=2^{16}i+b,\qquad 0\le i\lt 2^8,\qquad 0\le b\lt 2^{16}.
```

The eight-bit dwell field accommodates 256 indices, enough for the [five-dwell limit](06_radar_sensor_model.md#mdl-rad-dwell-v1). For tracking gate half-width $`h_g`$ and bin spacing $`\Delta r`$ in meters, validation reports `E-CFG` (`CFG_BIN_COUNT`) when $`2h_g/\Delta r\ge65{,}535`$ for `ABS-GRID` or $`h_g/\Delta r\ge32{,}767.5`$ otherwise.

For `BLAIR-OR` take noise for each bin containing a contribution in that dwell. For noncoherent integration (`NCI`) form the sorted union of those bins across the look. For each bin draw noise in dwell order, even for dwells with no contribution there.

Take six `normal()` samples in order, real then imaginary for the sum channel, the elevation difference channel and the azimuth difference channel. With `SNR-GAUSS` take a seventh normal for range noise. This uses 12 or 14 words per bin and dwell. `NCI` with `SNR-GAUSS` draws range noise for every dwell but uses the first dwell's value for the combined measurement.

**False alarms.** For each decision unit draw a binomial count over eligible bins. Stop for zero. Otherwise call `choose_sorted` once and visit the selected bins in increasing order. For each bin use `1 - uniform01()` for total power. If combining more than one dwell, next draw one exponential per dwell for the power split. Finally, for each dwell in order draw one phase, two normals for elevation and two for azimuth. [CH06](06_radar_sensor_model.md#mdl-rad-fa-v1) defines eligibility and the mapping to measurements.

**Plug-ins and resampling.** Every callback on a plug-in uses the same entity, even when the callback belongs to a different layer. Changing the policy combination can change the plug-in index used for timers while leaving this entity unchanged.

Start a separate stream for each bootstrap replicate, numbering them from 1. For $`R`$ runs, sample with replacement by making $`R`$ consecutive calls to `uniform_int(0,R - 1)` on that stream.

### 3.6.2 Run indices and cells

A **cell** specifies one combination of campaign settings. The seed and run field enter [EQ-03-012](#eq-03-012) directly. Cell number, arm and policy name are absent, so the same run index can pair observations across cells.

| Operation | Master seed | Run index |
|---|---|---|
| Single run | `--seed` if supplied, otherwise `run.master_seed` | `--run-index` if supplied, otherwise `run.index` with default 0 |
| Scenario validation | Same seed rule | 0 |
| Campaign validation | `campaign.master_seed` | `campaign.run_index_base` |
| Campaign run | `campaign.master_seed` | Start each included cell at `campaign.run_index_base`. Use consecutive indices, continuing from the next unused index if the cell enters [stage two](#392-campaign-threading-model). |

An effective seed is required. Without one the resolver reports `CFG_REQUIRED`. Campaign validation rejects a final index above $`2^{32}-1`$ (`CFG_CAMPAIGN`). This keeps all ordinary run indices distinct from the campaign resampling sentinel.

Increasing only the size of the last generated group leaves its existing members' draws and earlier separation checks unchanged. Increasing an earlier group can change later members because the additional targets participate in the conflict checks.

### 3.6.3 What CRN does and does not guarantee

Compare completed runs under the same conditions as [EQ-03-001](#eq-03-001) with identical world inputs, seed and run index, changing only the policy. Truth and the generated cues agree. Once the schedules diverge, use the following distinctions to interpret later observations.

- Equal target and illumination count select the same `INDEPENDENT` fluctuation draws even at different times. For a common target with the same fluctuation variant, the declared mean RCS also matches. Pulse samples pair by dwell index within the look. `OU-GRID` pairs the innovations by target and grid index.

- Equal dwell start and target align phase. Receiver noise depends on dwell start, position within the look and position within the gate, so the same physical range can receive different noise. The resulting detections also depend on pointing, signal and threshold.

- Matching false-alarm keys give identical raw words. To obtain the same sampled alarms the two decisions also need matching inputs, including the ordered eligible bins, threshold and number of dwells. Matching plug-in keys likewise leave the choice and order of transforms to the plug-in.

- Campaign bootstrap arrays match for a common seed, metric, replicate and run count. Pairing the resulting samples requires the same runs in the same order.

For example, take $`M=1`$, $`r=0`$ and target 3 in coverage and in the gate in both runs at a common dwell start of 12,345,000 µs. In one run this is dwell 2, in the other dwell 0. Let the bin position be 9 in both. Both runs draw phase from $`(1,0,5,3,12{,}345{,}000)`$. For noise the common prefix is $`(1,0,4,12{,}345{,}000)`$, but [EQ-03-019](#eq-03-019) gives indices 131,081 and 9. The runs share a phase draw but use different receiver-noise streams [D].

For paired outputs $`X,Y`$, the variance of $`X-Y`$ is the sum of their variances minus twice their covariance [D]. Sharing inputs reduces that variance relative to independent runs only with positive covariance. The key layout alone gives no sign for it.

### 3.6.4 Collision and overlap bounds

All streams advance along the [same cycle](#eq-03-013) of $`2^{64}`$ states, so two streams can repeat each other's values. A **collision** means equal initial states. An **overlap** occurs when two streams draw from at least one common state.

To estimate how often this happens, exclude deliberate repetitions of a key and assume $`N`$ independent uniform initial states and fixed positive lengths $`L_i`$ bounded by $`L\le2^{64}`$. Shared keys or rejection sampling can violate these assumptions.

<a id="eq-03-020"></a>
**EQ-03-020 Expected number of colliding pairs** [D]

```math
\mathbb E[\text{pairs with equal starts}]=\binom{N}{2}2^{-64}.
```

Each unordered pair has one matching offset among $`2^{64}`$ offsets.

<a id="eq-03-021"></a>
**EQ-03-021 Expected number of overlapping pairs** [D]

```math
\mathbb E[\text{pairs sharing a drawn state}]
\le \binom{N}{2}\frac{2L-1}{2^{64}}.
```

Number positions along the cycle of [EQ-03-013](#eq-03-013). Two intervals of lengths $`L_i,L_j`$ can intersect for at most $`L_i+L_j-1`$ relative starting positions, giving the bound.

<a id="eq-03-046"></a>
**EQ-03-046 Expected fraction of draws sharing a state** [D]

```math
L_\Sigma=\sum_{i=1}^{N}L_i,\qquad
\mathbb E\!\left[\frac{\text{draws sharing a state with another stream}}{L_\Sigma}\right]
\le \frac{L_\Sigma}{2^{64}}.
```

For a fixed draw in stream $`i`$, the chance that stream $`j`$ covers its state is $`L_j/2^{64}`$. Sum over $`j\ne i`$ to bound the chance of any overlap, then average over draws. For $`L_\Sigma=2\times10^9`$ the bound is about $`1.0842\times10^{-10}`$ [D].

The run manifest's `rng.draws` lists the number of streams opened and raw words drawn for each purpose used during execution. It excludes scenario construction, generated turns and campaign resampling.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-017"></a>REQ-EXE-017 | Each draw shall use the [purpose and fields](#361-purpose-codes) for its quantity. | All ten assigned code values match. The tested tuples give exact keys and first two words. The first $`2^{20}`$ indices with the other fields fixed give zero duplicate derived keys. | [test_rng_keys.cpp](../../tests/unit/base/test_rng_keys.cpp) `[base][rng]`, `[TV-EXE-002]` and `[record]`. These checks cover key derivation. |
| <a id="req-exe-018"></a>REQ-EXE-018 | Completed runs differing only in policy shall produce the same truth digest and generated cues under the conditions of [3.6.3](#363-what-crn-does-and-does-not-guarantee). | Zero differing truth digest bytes and zero differing cue fields. | Not tested in v1.0.1. |

## 3.7 Determinism rules

For a run to repeat its result under [EQ-03-001](#eq-03-001), each calculation must depend only on the specified inputs. [Section 3.7.1](#371-prohibited-practices) lists practices that can introduce other dependencies, [3.7.2](#372-floating-point-environment-and-build-msvc-x64) fixes the arithmetic and build, and [3.7.3](#373-plugin-determinism-contract-and-violation-detection) gives the rules for plug-in authors.

### 3.7.1 Prohibited practices

Apply these source rules to result-affecting code to keep the calculation independent of its execution environment [A] (ADR-0037). For example, a clock may pace the display, but it cannot break a dispatch tie. The [build and run checks](#372-floating-point-environment-and-build-msvc-x64) cover only specific violations.

| No. | Prohibited practice | What can change |
|---|---|---|
| 1 | Random devices, `std::rand` and library generators or distributions in place of the streams in 3.5 | A draw can depend on the machine or on which other jobs ran first. |
| 2 | Iteration order of unordered containers as an input to a decision, sum or record sequence | Insertion history can change the first candidate, rounding or record order. |
| 3 | Unresolved ties between distinguishable elements in an unstable sort or selection | Either element can win. Apply the specified last key, such as job ID. Equal, interchangeable values need no further key. |
| 4 | Addresses or `std::hash` values as identities, order keys or outputs | The mapping can change between executions. |
| 5 | Wall time in a decision or hashed field | A pause can change the next job or the digest. |
| 6 | Uninitialized storage or object padding in a byte sequence | Equal field values can yield different bytes. Encode the [individual fields](#382-canonical-encoding). |
| 7 | Data races, shared mutable model state or caches whose answers depend on call order | Another run can change the answer for the same inputs. |
| 8 | Two draws from one stream in one full expression | Argument or operand evaluation order can swap the draws. Store each result separately. |
| 9 | Locale-dependent number conversion | A separator can change the parsed value or printed record. Use the [shared number conversions](../../src/core/serial/number.hpp). |
| 10 | Directory enumeration order as a processing order | The file system can supply a different first file. Order inputs explicitly. |
| 11 | Implicit inputs from the environment, registry or working directory | Two runs with identical resolved settings can read different values. |
| 12 | Substitution of `float`, extended precision, x87 arithmetic, fused multiply-add or local floating-point pragmas for the specified operations | Changing the precision or eliminating an intermediate rounding can move a result across a threshold. |
| 13 | Signed integer overflow | Overflow makes the result undefined. Check the range before arithmetic. Use [checked time addition](../../src/core/time.hpp) or establish a bound before adding. |
| 14 | Worker count or processor count in a run's inputs | Moving the run to another worker pool can change its records. |
| 15 | `std::reduce`, `std::transform_reduce` or parallel operations with unspecified grouping of a sum | Changing the grouping can change the last bits. Accumulate in the specified order. |
| 16 | NaN or infinity where a finite value is required | NaN can defeat an ordering comparison. A nonfinite dispatch key or present binary64 record field stops the run. |
| 17 | Selecting a numerical algorithm by CPU features | The same binary can take different arithmetic paths. |
| 18 | Changing floating-point controls inside a calculation, even temporarily | Rounding or subnormal handling can change between two successful checks. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-019"></a>REQ-EXE-019 | Result-affecting engine and plug-in code shall follow the source rules in 3.7.1. | No dependence on any of the 18 prohibited practices. | Not tested in v1.0.1. |

### 3.7.2 Floating-point environment and build (MSVC x64)

Use binary64 for the real arithmetic specified here. $`\mathrm{fl}(x)`$ rounds to nearest with ties to even. Round each operation before the next, preserving parentheses and evaluating operations of equal precedence from left to right. In particular, a product followed by an addition has two roundings. Use a correctly rounded square root. For library functions such as `log` and `exp`, keep the named function and argument order. [TV-EXE-015](#tv-exe-015) checks six square roots.

**Build.** The [Windows presets](../../CMakePresets.json) use Ninja and `cl.exe` with `x64` and `v143,host=x64,version=14.44` marked for external selection. The [build command](../../tools/build/build.ps1) finds the latest Visual Studio installation with the x86/x64 C++ tools and starts its amd64 developer shell. The [flag definitions](../../cmake/SimCompileOptions.cmake) and static C runtime (CRT) selection give the following options.

| Applies to | Options |
|---|---|
| All three presets | `/DWIN32 /D_WINDOWS /std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus`. No explicit `/arch:` option. |
| `win-release`, `win-ci` | `/O2 /Ob2 /DNDEBUG`, CRT `/MT`, executable linker `/INCREMENTAL:NO` |
| `win-debug` | `/Od /Zi /RTC1`, CRT `/MTd` |
| `SIM_WERROR` enabled, as in `win-ci` | Append `/WX` to the common flags. |

[CMake configuration](../../cmake/BuildInfo.cmake) fails if the option list lacks a common option from `/std:c++20` through `/Zc:__cplusplus` in the table, or if `Release` lacks `/O2` or `/MT`. It also fails on `/fp:fast`, `/fp:contract`, `/fp:strict`, `/fp:except`, `/Qpar`, `/Qfast_transcendentals`, `/openmp`, `/openmp:llvm`, `/openmp:experimental`, `/GL`, `/MD`, `/MDd` or a token starting with `/arch:` or `/favor:`.

The manifest records the compiler, SDK, build options and executable hash under `build`. [Smoke verification](../../src/app/verify.cpp) checks the executable's recorded options.

**Startup.** Both the [command line](../../src/app/main.cpp) and the [GUI](../../src/gui/app/main.cpp) first call `_set_FMA3_enable(0)` to disable the CRT's FMA3 path. A nonzero return writes `E-RES FMA3_DISABLE` and a newline to standard error and exits with code 1 before any run. The manifest records `env.fma3_enable_ret` for a run that reaches output.

**Run-time checks.** The x64 floating-point control and status register MXCSR belongs to the calling thread. Read it with `_mm_getcsr`.

<a id="eq-03-022"></a>
**EQ-03-022 Standard MXCSR controls** [D]

```math
\mathrm{MXCSR}\ \mathbin{\mathrm{AND}}\ \mathtt{0xFFC0}=\mathtt{0x1F80}.
```

The bitwise AND ignores status flags 0–5. The six exception masks are set, rounding is nearest even, and both denormals-are-zero and flush-to-zero are off. A run-level `E-RES` gives `ABORT_RESOURCE` and `E-PLG` gives `ABORT_PLUGIN`.

After loading the inputs, PHAROS checks the configuration in three stages. S1 checks the type and range of each value as written, S2 the complete configuration after defaults are filled in and S3 the scenario.

| Check site | Comparison and first failure |
|---|---|
| Campaign main thread | Require [EQ-03-022](#eq-03-022) on entry to campaign execution, before each resume pass and before each aggregation. On failure report `E-RES MXCSR_MAIN` and stop the campaign with a process error. Earlier output remains. |
| Static plug-in checks (S2) | On normal return the masked control bits must match their entry value. A change gives `E-CFG` (`CFG_PLUGIN`). [CH08 8.6.5](08_resource_management.md#865-determinism-registration-and-versions) gives the procedure. |
| [Run start](../../src/app/run.cpp) | After opening the working folder and setting validation data, require [EQ-03-022](#eq-03-022) before acting on a configuration rejection or building the run tables. On failure stop at −1 µs with `E-RES MXCSR_START` before processing any event. |
| [Guarded plug-in calls](../../src/control/plugin_host/host.cpp) | Require [EQ-03-022](#eq-03-022) before entry (`E-RES`, `MXCSR_ENGINE`) and after normal return (`E-PLG`, `MXCSR_PLUGIN`). [CH08 8.6b](08_resource_management.md#86b-errors) gives the order of checks. |
| `SCENARIO_END` | Require [EQ-03-022](#eq-03-022) before the observer's `on_run_ending` and the run-end stage, including plug-in finalization. Failure skips both and stops at $`T_{end}`$ with `E-RES MXCSR_END`. |

The guard covers `init`, event hooks, dispatch calls and `finalize`. It cannot detect a change restored before return. Construction and metadata reads occur outside the guard.

<a id="shared-constants"></a>
**Constants.** Use the binary64 literals in [constants.hpp](../../src/core/constants.hpp) so that a run need not evaluate a library function to obtain a shared constant. These are internal constants, with no configuration keys.

| Name | Hexadecimal literal | Decimal value |
|---|---|---|
| `PI` | `0x1.921fb54442d18p+1` | `3.141592653589793` |
| `TWO_PI` | `0x1.921fb54442d18p+2` | `6.283185307179586` |
| `INV_SQRT2` | `0x1.6a09e667f3bcdp-1` | `0.7071067811865476` |
| `LN_2PI` | `0x1.d67f1c864beb5p+0` | `1.8378770664093456` |
| `TWO_M53` | `0x1p-53` | `1.1102230246251565e-16` |
| `GOLDEN_C` | `0x1.8722191a02d60p-2` | `0.3819660112501051` |
| `SQRT_EPS` | `0x1p-26` | `1.4901161193847656e-08` |
| `THETA13` | `0x1.57cd8b04397b4p+2` | `5.371920351148152` |
| `PDEST_DELTA_L` | `0x1.a472a650db07dp-1` | `0.8211872075749082` |
| `PDEST_LN_MIX_TAIL` | `-0x1.4b927f32bffb8p+5` | `-41.44653167389282` |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-020"></a>REQ-EXE-020 | A Windows Release build shall pass the configuration option check above. | No required option missing and no forbidden option present. | [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[TV-ARC-008]` checks the option rule and the executable's recorded list. |
| <a id="req-exe-021"></a>REQ-EXE-021 | Both Windows entry points shall apply the startup rule before creating engine threads. | First call disables FMA3 or the process exits with code 1 and the stated diagnostic. | [test_pharos_exe.cpp](../../tests/unit/cli/test_pharos_exe.cpp) `[cli][exe]` checks the command-line source. [test_env.cpp](../../tests/unit/platform/test_env.cpp) `[platform][fp]` checks successful disabling. The failure path is untested. |
| <a id="req-exe-022"></a>REQ-EXE-022 | Each thread shall apply the MXCSR checks at the boundaries in the table. | Exactly the listed failure rule and cutoff for each mismatch. | [test_plugins.cpp](../../tests/unit/config/test_plugins.cpp) `[config][plugins]` checks S2 rejection, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` checks start and end failures, and [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` checks both sides of a confirmation hook. The campaign main-thread check is untested. |
| <a id="req-exe-023"></a>REQ-EXE-023 | The shared constants above shall use the specified hexadecimal binary64 literals. | Exact bits for each value. | [test_constants.cpp](../../tests/unit/base/test_constants.cpp) `[base][const]` checks the first nine against the decimal column. [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[MDL-TRK-PDEST-v1]` compares the literal of the tenth with `log(1e-18)`. |

### 3.7.3 Plugin determinism contract and violation detection

A plug-in must make the same decisions for the same inputs and sequence of calls. In addition to the [general rules](#371-prohibited-practices), keep mutable state in the object the host creates for this run. The static permission and validation checks must depend only on their arguments. Keep I/O, worker threads and locale changes out of callbacks.

For random choices use `ctx.rng(index)`. Each call restarts the [purpose 6 stream](#361-purpose-codes), so keep the returned object for successive draws. To pair choices across policies, use the same key and draw position for corresponding requests.

The host checks [floating-point controls](#eq-03-022) at call boundaries. The other [author obligations](../policy_guide.md#construction-validation-and-lifetime) still apply where the host cannot detect a violation.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-024"></a>REQ-EXE-024 | Runs shall not share mutable state that affects model or policy results. | With the same inputs, worker assignment and earlier runs on a worker have no effect on the five stream digests. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][determinism]` compares two T1 runs. [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` counts EDF objects. [TST-EXE-022](#tst-exe-022) compares campaign outputs. |

## 3.8 Result hashes and reproducibility grades (INF-HASH-v2)

<a id="inf-hash-v2"></a>
### INF-HASH-v2 SHA-256 result hashes of canonical binary records

To compare two runs, check the status first, then the result hash if present. If the hashes differ, compare the five stream digests to locate the difference. For example, identical target motion can give the same truth digest while a change in observation times changes the measurement digest.

### 3.8.1 Streams

Feed each stream its binary records in **emission order**, even at equal timestamps. Interleaving between streams is immaterial because each stream has its own digest. The table gives the combination order, with `StreamId` starting at zero.

| Header | Records |
|---|---|
| [`truth/1`](../../src/core/records/truth_records.cpp) | Target samples, spawns and ends |
| [`timeline/1`](../../src/core/records/timeline_records.cpp) | Dwells, jobs, decision holds, reserved blocks and plug-in counters |
| [`meas/1`](../../src/core/records/meas_records.cpp) | Detections and contributing truth rows |
| [`track/1`](../../src/core/records/track_records.cpp) | Track initiation, updates, missed detections, confirmation, termination and initial state |
| [`eval/1`](../../src/core/records/eval_records.cpp) | Evaluation events, per-target results, metrics and quantile samples |

**What you can check from the outputs.** The CSV files omit some hashed fields, and v1.0.1 has no option to save the binary records. You can repeat the final step, [EQ-03-025](#eq-03-025), from a manifest that includes the five stream digests. To compute those digests independently, use the exact record layouts below.

Only values in the binary records contribute to the result. These include plug-in counters and warning counts. File formatting, paths, wall times, worker identity, build and environment fields, status and stop diagnostics are outside the hash.

### 3.8.2 Canonical encoding

Write consecutive fields without padding. The suffixes `u8`, `u16`, `u32`, `u64`, `i32` and `i64` specify unsigned or signed integers and their widths in bits. Write least significant byte first, using two's complement for signed values. A `boolean` is one byte, 0 or 1. A `code` is the `u16` value in [codes.hpp](../../src/core/records/codes.hpp). For `str`, write a `u32` byte count followed by exactly those UTF-8 bytes, without a terminator. A count above $`2^{32}-1`$ throws `std::length_error`.

<a id="eq-03-023"></a>
**EQ-03-023 Binary64 field** [D]

```math
\mathrm{enc}(x)=
\begin{cases}
\mathrm{u64le}(0) & x=0,\\
\mathrm{u64le}(\mathrm{bits}_{64}(x)) & x\ne0\ \text{and finite},\\
\text{encoding error} & \text{otherwise}.
\end{cases}
```

For an `f64` field, interpret the bit pattern of $`x`$ as an unsigned 64-bit integer and write its eight bytes in little-endian order. Test for zero by ignoring just the sign bit, so both zeros map to positive zero and subnormals retain their bits. An absent optional field consumes the same eight bytes, all zero, without a finiteness test. The zero-based real-field index includes absent fields.

**Record layouts.** Start each payload with the indicated `u16` kind. Read fields left to right. Brackets specify the number of array elements. A type applies to every name following it up to the next type. Arrays have no implicit count. Use the record's actual integer sentinels, including −1 for an unset time, zero for no track, job or detection and `0xFFFFFFFF` for no target.

| `truth` kind | Fields in byte order |
|---|---|
| 1 `SAMPLE` | `u32 target_id` · `i64 t_us` · `f64 p_enu_m[3], v_enu_mps[3], a_enu_mps2[3]` |
| 2 `SPAWN` | `u32 target_id` · `i64 t_us` · `code cls` · `f64 rcs_mean_m2, p_enu_m[3], v_enu_mps[3]` |
| 4 `END` | `u32 target_id` · `i64 t_us` · `code reason` |

| `timeline` kind | Fields in byte order |
|---|---|
| 1 `DWELL` | `i64 start_us, end_us` · `code task_kind` · `u32 track_id` · `u64 job_id` · `u8 idx, k, waveform` · `code combine` · `f64 b_hat_rad, e_hat_rad, r_hat_m, gate_half_m, threshold_lin` |
| 2 `JOB` | `i64 t_us` · `u64 job_id` · `code task_kind` · `u32 track_id` · `code state, end_cause` · `i64 release_us, deadline_us, start_us, end_us` · `u8 k` · `boolean clamped` |
| 3 `STOP` | `i64 start_us, end_us` · `code stop_kind` |
| 4 `RESERVED` | `i64 start_us, end_us` · `u64 block_no` |
| 5 `COUNT` | `u32 plugin_index` · `str counter` · `f64 value` |

| `meas` kind | Fields in byte order |
|---|---|
| 1 `DET` | `u64 det_id` · `i64 start_us` · `u8 idx, k_int` · `i32 bin` · `f64 snr_lin, range_m, b_rad, e_rad, r_b_lin, r_e_lin, sigma_r_m, sigma_b_rad, sigma_e_rad, rho_be` · `i64 t_meas_us` · `code angle_src` · `boolean domain_warn` · `u32 provenance` · `boolean merged, false_alarm` · `u8 n_contrib` |
| 2 `TRUTH_ROW` | `i64 start_us` · `u8 idx` · `u32 target_id` · `i64 t_truth_us` · `f64 range_m, b_rad, e_rad, vr_mps` · `i32 bin` · `f64 rcs_m2, snr_mean_lin, snr_inst_lin, sigma_lin, pointing_loss_db, scan_gain_db, doppler_loss_db` · `u32 illum` · `boolean has_obs` · `f64 obs_snr_lin` |

| `track` kind | Fields in byte order |
|---|---|
| 1 `INIT` | `u32 track_id` · `i64 t_us` · `code cause` · `u64 source_id` |
| 2 `UPDATE` | `u32 track_id` · `i64 t_post_us` · `u64 det_id` · `boolean opportunistic` · `f64 x[6], p_ut[21]` · `u8 n_modes` · `f64 mu[n_modes]` · `boolean has_p` · `f64 p_exist, nis` |
| 3 `MISS` | `u32 track_id` · `i64 t_us` · `u64 job_id` · `boolean has_p` · `f64 p_exist, pd_hat_used` · `i32 cons_miss` |
| 4 `CONFIRM` | `u32 track_id` · `i64 t_us` · `f64 p_exist` |
| 5 `END` | `u32 track_id` · `i64 t_us` · `code reason` |
| 6 `INIT_STATE` | `u32 track_id` · `i64 t_post_us` · `f64 x[6], p_ut[21]` |

| `eval` kind | Fields in byte order |
|---|---|
| 1 `EVENT` | `i64 t_us, t_evt_us` · `code kind` · `u32 target_id, track_id` · `code cause, sub, sub_cov` · `u8 axes` · `boolean has_err` · `f64 dr_m, db_rad, de_rad, thb_rad, the_rad, dn` · `u32 swap_to` |
| 2 `TARGET` | `u32 target_id` · `code cls` · `str class_id` · `f64 weight` · `u8 decl_waveform` · `f64 rcs_mean_m2` · `i64 t_spawn_us, t_end_us` · `code end_reason` · `i64 t_cue_us, t_in_us, t_out_g_us` · `code out_reason, state, cause, sub, sub_cov` · `i64 t_evt_us` · `u32 primary_track_id` · `i64 t_conf_us, t_mis_us` · `i32 n_swap` · `i64 t_f1_us, t_del_us` · `code del_reason` · `i64 lambda_del_us, lambda_vis_us, waste_time_us` · `f64 waste_energy_j, tc` · `i64 n_acc` · `f64 sse_pos_m2, sse_vel_m2ps2` · `u8 n_man` · `f64 sse_pos_man_m2[n_man]` · `i64 n_acc_man[n_man], n_pt` · `f64 sse_ptr_m2, sse_ptx_m2, sum_nu, sum_ploss_db, sum_nees3, sum_nees6` · `i64 n_nees` · `f64 sum_nis` · `i64 n_nis, n_looks` · `f64 energy_j, radar_time_s` · `boolean has_cost` · `f64 e_bar_jps, t_bar, c1, c2, t_samp_s` · `i32 n_dl_miss, n_pl` · `f64 sse_vel_man_m2ps2[n_man]` · `i64 t_ref_us, covexit_residual_us` · `f64 tc_any` · `i64 n_grid_cov, n_lowelev` · `f64 sse_acc_m2ps4` · `i64 n_grid` · `f64 sse_pos_grid_m2, sse_vel_grid_m2ps2, sse_acc_grid_m2ps4` · `i32 n_man_on, n_man_undet` · `i64 sum_lambda_man_us` · `i32 n_norow` |
| 3 `METRIC` | `u32 e` · `str metric, group` · `code form` · `boolean defined` · `f64 a, b, y` · `i64 n` |
| 4 `QUANT` | `u32 e, n_pairs` · repeat `n_pairs` times (`f64 value`, `u64 count`) |

For `track`, write `x` in state order and `p_ut` in upper-triangle order, row by row starting at the diagonal. Write the mode probabilities `mu` in tracker mode order. For `UPDATE` and `MISS`, `has_p` controls `p_exist` and, on `MISS`, also `pd_hat_used`. For `meas/TRUTH_ROW`, `has_obs` controls `obs_snr_lin`.

For `eval/EVENT`, `has_err` controls all six reals. For `eval/TARGET`, `has_cost` controls `e_bar_jps`, `t_bar`, `c1` and `c2`. Write the value of `t_samp_s` only when `has_cost` and `n_looks > 0`. Use the absent-field encoding whenever a condition fails. Check that the three maneuver arrays have the same length before checking that length against 255. Unequal lengths throw `std::invalid_argument`. A maneuver or mode count above 255 throws `std::length_error`.

**Metrics.** After closing all rows, check the evaluator's metrics in the fixed summary order. Require `a` and `b` for `RATIO` and `RMS`, and `y` for a defined `MEAN` or `QUANT`. Missing required values give `E-RES INTERNAL`. Append one row per warning count with `e = 0`, form `COUNT`, `defined = true` and the warning count in `n`. Use the metric and group strings from the fixed row set. Validate every summary cell before hashing the `METRIC` rows in order.

The encoder writes supplied `a` and `b` only for `RATIO` or `RMS` and supplied `y` only for `MEAN`. All remaining real fields are zero, regardless of the separate `defined` byte.

For example, a defined quantile has a displayed value but zero in the `y` field of `METRIC`. After the metrics, each `QUANT` record supplies the ordered pairs of value and multiplicity for its metric. Reject a count above $`2^{32}-1`$ with `std::length_error`, then check adjacent finite values for strict increase before encoding any pair. A failed order check throws `std::invalid_argument`.

### 3.8.3 Framing and combination

<a id="eq-03-024"></a>
**EQ-03-024 Stream framing** [A] to distinguish the stream, version and record boundaries (ADR-0036)

```math
\begin{aligned}
\mathrm{frame}(b)&=\mathrm{u32le}(\lvert b\rvert)\Vert b,\\
H_x&=\mathrm{SHA256}\bigl(\mathrm{frame}(h_x)\Vert
\mathrm{frame}(b_{x,1})\Vert\cdots\Vert\mathrm{frame}(b_{x,n_x})\bigr).
\end{aligned}
```

Here $`\Vert`$ concatenates bytes, $`\lvert b\rvert`$ is a byte length and $`\mathrm{u32le}`$ writes it as four little-endian bytes. For stream $`x`$, feed the ASCII header $`h_x`$ from [3.8.1](#381-streams) once, then its $`n_x`$ payloads $`b_{x,i}`$, framing each separately. Count all framed bytes, including the header, but count only payloads as records. A payload over $`2^{32}-1`$ bytes throws `std::length_error`. Finalize a copy of each incremental SHA-256 state to obtain the 32-byte $`H_x`$.

For example, an empty `timeline` has zero records and 14 bytes. Its entire input in hex is `0a00000074696d656c696e652f31` [D].

<a id="eq-03-025"></a>
**EQ-03-025 Result hash** [D]

```math
H=\mathrm{SHA256}(H_{\mathrm{truth}}\Vert H_{\mathrm{timeline}}\Vert
H_{\mathrm{meas}}\Vert H_{\mathrm{track}}\Vert H_{\mathrm{eval}}).
```

To recompute the result from the manifest, decode each pair of hexadecimal digits to one byte. Concatenate the raw digests without framing. The input is exactly 160 bytes. Display $`H`$ and the stream digests as 64 lowercase hexadecimal digits. In the manifest, `results.streams` gives each stream's `major`, `records` and `digest`. `results.result_hash16` is the first 16 digits of `results.result_hash`.

**Status at publication.** For `OK` use all records. For `ABORT_*` use the records already fed to the hasher, including any run-end records reached before the stop. A stop before the first record thus hashes five framed headers. The sink takes this snapshot before writing final summary and end rows.

For `REJECTED` the manifest has `results: null` and `DONE` has an empty `result_hash`.

### 3.8.4 TV-EXE-006 SHA-256 and framing

[TV-EXE-006](#tv-exe-006) checks framing with a shorter `truth` payload. It omits the `u16` kind and contains only `u32 target_id` · `i64 t_us` · `f64 p_m[3], v_mps[3]`, in that order. The other four streams are empty. The [record tests](../../tests/unit/records/test_record_layouts.cpp) `[records][layout]` check the full layouts.

### 3.8.5 Reproducibility grades

For both grades fix the resolved inputs, $`M`$ and $`r`$. A *golden* is a saved reference for a run. The [binary package](../user_guide.md) omits golden fixtures. Use both grades as acceptance criteria [A] to distinguish machine changes from rebuilds (ADR-0037). [Repeatability on the same platform and build](../user_guide.md#determinism-and-reproducibility) does not establish either grade.

| Grade | What stays the same | What must match | Public check |
|---|---|---|---|
| R0 | Executable (equal `build.exe_sha256`) on two native x64 Windows machines | All five stream digests and the result hash per case | [Repeated launches](../../tests/unit/cli/test_pharos_exe.cpp) compare one environment. No two-machine check. |
| R1 | Source tag, `msc_full_ver`, Windows SDK, CMake version and compiler options for a clean rebuild | All five stream digests and the result hash against each golden | [Golden comparison](../../tests/unit/cli/test_verify.cpp) exercises matching and altered fixtures. The [paper checks](../validation.md#repeatability-and-paper-results) compare sampled result hashes. Neither runs a controlled rebuild. |

**Record of INF-HASH-v2** ([registry](../../registry/exe.toml))

| Field | Specification |
|---|---|
| Variants | `SHA256-RECORDS` (default, only variant). |
| Domain and errors | A nonfinite present real throws `EncodeError` with record name and real-field index, translated to `E-NUM NONFINITE`. |
| Code | [sha256.cpp](../../src/core/hash/sha256.cpp), [record_hasher.cpp](../../src/core/hash/record_hasher.cpp), [record_writer.cpp](../../src/core/records/record_writer.cpp) |
| Tests | [TV-EXE-006](#tv-exe-006), [TST-EXE-001](#tst-exe-001), [TST-EXE-017](#tst-exe-017) |
| Sources | [NIST (2015)](C_references.md#nist-fips180-4), SHA-256 [B]. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-025"></a>REQ-EXE-025 | PHAROS shall hash the binary records by [EQ-03-023](#eq-03-023) through [EQ-03-025](#eq-03-025) independently of recording level and number formatting. | Exact digests for the framing vector and equal result hashes across levels for the same completed run. | [test_record_hasher.cpp](../../tests/unit/records/test_record_hasher.cpp) `[TV-EXE-006]`, [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-005]` for `logging.level` values `L0` through `L3`. |
| <a id="req-exe-026"></a>REQ-EXE-026 | An R0 comparison shall use the same executable on both machines. | R0 requires six exact matches per case. | Not tested in v1.0.1. |
| <a id="req-exe-027"></a>REQ-EXE-027 | An R1 comparison shall check the rebuilt executable against the reference hashes. | R1 requires six exact matches per golden. | Not tested in v1.0.1. |

## 3.9 Execution control and threading

### 3.9.1 GUI execution control

The [GUI launcher](../../src/app/run_launcher.cpp) runs the same simulation as the command line. The [engine](../../src/core/engine.cpp) takes the next time from the queue **before** asking the observer to wait. Waiting therefore leaves event times and random keys unchanged.

The [observer](../../src/gui/model/observer_core.cpp) processes commands in order before an instant, at the `at_step` boundaries in [Algorithm 3.3b](#333-processing-loop) and during waits.

| [Control](../user_guide.md#controls-worth-knowing) | Effect |
|---|---|
| Pause | Hold before the next instant. If received inside an instant during normal execution, let the instant finish. A pause during stepping interrupts the step request. |
| Resume | From pause, run with the held display time and current wall time as anchors. |
| Next engine event | From pause, wait again at the next `at_step` boundary, even within the same instant. |
| Next observation | From pause, match any `LOOK_END`, including `SEARCH`. Finish the instant and pause before the next instant if one exists. |
| Next tracking observation | Use the same look step, matching only `TRACK`. |
| Next observation for selected track | Match `INIT`, `CONFIRM` or `TRACK` with that track ID. |
| Stop run | Stop on observing the request, including during a wait. Before an instant use the engine's previous time and step −1. At a step use its time and step number. Return `ABORT_USER` with `STOP_USER`, notify `on_run_ending` and skip the normal run-end stage. |

**Pacing.** At a chosen multiple of real time, the observer waits before each instant until the scaled wall time reaches that instant's simulation time (CH13 EQ-13-008 and EQ-13-009). If the wall-clock lag exceeds `gui.pacing.max_lag_us`, the GUI discards the accumulated display lag and continues with the same instant. At maximum speed or while stepping, the observer skips the pacing wait.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-029"></a>REQ-EXE-029 | GUI pause, pacing and stepping shall preserve the result of a completed run with the same inputs and build on the same platform. | Equal result hash and five stream digests. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[REQ-GUI-009]` compares T1 after pause, event and tracking steps and resume. `[TST-GUI-008]` checks pacing boundaries separately. |

### 3.9.2 Campaign threading model

A campaign assigns whole runs to workers. Each run has its own simulation state, and the main thread combines results in a fixed order. The number of workers therefore affects neither the run calculations nor the order of the statistical calculations.

**Algorithm 3.9 CAMPAIGN** ([driver](../../src/app/campaign.cpp))

1. **Prepare.** Apply the [main-thread checks](#eq-03-022) at the boundaries in 3.7.2. Read the campaign and reject more than 1,000,000 cells. Resolve cells in increasing order from zero, including excluded cells, then resolve the baseline tables and apply the campaign rules ([CH10 10.8](10_scenarios.md#108-campaign-files-inf-campaign-v1)). Check the [run index limit](#362-run-indices-and-cells) including a possible extension. Either limit violation gives `E-CFG` (`CFG_CAMPAIGN`). Create the campaign directory only after successful preparation.
2. **Plan stage one.** Visit included cells in increasing order. For each cell, plan consecutive [run indices](#362-run-indices-and-cells), using `evaluation.stat.runs_look_metric` runs for `LOOK` or `evaluation.stat.runs_stage1` for `DECISION`. Execute and aggregate this plan as described below.
3. **Decide on extension.** After publishing stage one, extend only `UNDECIDED` cells of a `DECISION` campaign with `evaluation.stat.two_stage` set to `ON`. In increasing cell order, add enough runs to reach `evaluation.stat.runs_total_stage2` per selected cell. If none are needed, finish. If interrupted before the extension, report the unstarted runs and finish. Otherwise execute the added runs and aggregate both stages together, replacing the stage-one outputs.

**Resume.** Before starting workers for either stage, compare each planned run with its folder. If `DONE` is valid and `manifest.json` parses as JSON, require the same cell configuration (`config.hash_cell`), seed, run index, executable and registry. A mismatch stops the campaign with `E-CFG` (`RESUME_MISMATCH`) before any folder is removed in that pass.

Remove a folder if `DONE` is missing or invalid or if the manifest cannot be read as JSON. With `--verify-done`, also remove folders that fail the manifest check against `DONE` or the hash checks on listed logs and run-local configuration files. Schedule every run without a valid folder.

Keep valid runs with status `OK` or `REJECTED`. Automatically repeat runs with status `ABORT_IO` or `ABORT_USER`. For `ABORT_RESOURCE` repeat automatically only when the rule is `MEMORY`, `INTERNAL`, `MXCSR_START`, `MXCSR_ENGINE` or `MXCSR_END`. These are *environment stops*. Repeat other stopped runs only with `--rerun-aborted`.

**Workers.** Use `--threads` (1–256) or the hardware thread count limited to that range. The worker count is the smaller of this limit and the number of runs to execute, with a minimum of one. Workers take runs in plan order and publish each result in its run folder. A worker failure or an interrupt that leaves runs unstarted ends the pass without aggregation.

**Aggregation.** Once the workers finish, the main thread checks the run folders in plan order. An unresolved environment stop prevents publication. For the statistics, process the runs by cell and then by run index, regardless of which worker finished first. Write the five `batch_*.csv` tables and `campaign_manifest.json` ([CH12](12_logs_manifest.md)).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-030"></a>REQ-EXE-030 | With the same build, platform, inputs and run outcomes, worker count and resumption shall preserve completed run results and batch tables. | Identical five batch CSVs and matching result hashes for corresponding completed runs. | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` compares the tables and two campaign digests across worker counts and after resume, and the first ten run hashes per cell after resume. |

### 3.9.3 Threads in GUI mode

For a live run, one [engine thread](../../src/gui/model/engine_session.cpp) owns simulation and recording. The render thread sends commands and reads copies of the state. The engine never waits for a copy to be read.

## 3.10 Numerical methods (INF-NUM-v1)

<a id="inf-num-v1"></a>
### INF-NUM-v1 Numerical methods that affect results

Use the [binary64 rules](#372-floating-point-environment-and-build-msvc-x64) throughout. N1–N3 supply tracker matrix operations, N4–N6 relate thresholds, detection probabilities and signal estimates, and N7 locates a revisit time. N8–N12 cover coordinates, target integration, assignment and a test reference. The statistical methods [N13 `BINOM-BOUND` and N14 `T-QUANT`](../../src/core/num/stat_bounds.hpp) belong to CH11 [EQ-11-042](11_evaluation_metrics.md#eq-11-042) and [EQ-11-047](11_evaluation_metrics.md#eq-11-047).

A numerical routine can report a [status](../../src/core/num/status.hpp) to its caller. When the caller applies [`require_ok`](../../src/core/failure.hpp), a failure stops the run at the supplied time. For example, the [track manager](../../src/control/trackmgmt/track_manager.cpp) checks the status after a measurement covariance factorization. The [accuracy calculation](../../src/eval/accuracy.cpp) handles a failed Cholesky factorization locally by returning an invalid sample.

| Status | Rule | Error class |
|---|---|---|
| `NotPositiveDefinite` | `NUM_CHOL_PIVOT` | `E-NUM` |
| `ZeroPivot` | `NUM_LU_PIVOT` | `E-NUM` |
| `NoBracket` | `NUM_ETA_BRACKET` | `E-NUM` |
| `NoConvergence` | `NUM_ETA_ITER` | `E-NUM` |
| `TooManyTerms` | `NUM_SERIES_TERMS` | `E-NUM` |
| `OutOfDomain` | `NUM_DOMAIN` | `E-NUM` |
| `TimeOverflow` | `TIME_OVERFLOW` | `E-RES` |

The following [internal constants](../../src/core/num/params.hpp) are fixed to give every caller the same numerical limits [A] (ADR-0053). Their labels are not configuration keys.

| Constant or label | Value | Use |
|---|---|---|
| `num.expm.theta13` | `THETA13` in 3.7.2 | N3 scaling threshold |
| `num.eta.rel_tol` | `1e-14` | N4 relative step tolerance |
| `num.eta.max_iter` | 100 | N4 root iterations |
| `kEtaMaxBracketSteps` | 1,000 | N4 upper-bound increments |
| `num.series.tail_tol` | `1e-17` | N4 relative term test and N5 absolute cutoff |
| `num.series.max_terms` | 100,000 | N5 mixture terms |
| `kExpArgMax` | 700 | N4 lower-tail argument limit and N5 threshold and SW0 limits |
| `kDTableP1Tol` | `1e-20` | N5 initial table length |
| `num.fmin.max_iter` | 500 | N6 objective evaluations |
| `num.bisect.max_iter` | 200 | N6 real bisection iterations |

### 3.10.1 N1 `LINALG` Basic linear algebra

The [gate](../../src/control/tracker/gate.cpp) and [tracker update](../../src/control/tracker/imm.cpp) compare a measurement with its prediction. The difference is the *innovation*. N1 factors its covariance and uses the factor to measure the discrepancy and compute its likelihood.

[Fixed-size](../../src/core/linalg/linalg.hpp) and [run-time sized](../../src/core/linalg/linalg_var.hpp) operations use the same accumulation order. `VarVec` and `VarMat` have capacity 10 per dimension. Supply conformable operands. The checked variable-size Cholesky and innovation routines return `OutOfDomain` for a nonsquare matrix, a size outside 0–10 or an incompatible innovation length. Indices below start at zero.

For assignment costs, [`DynMat`](../../src/core/linalg/dynmat.hpp) is a dense matrix stored row by row.

<a id="eq-03-026"></a>
**EQ-03-026 Matrix product** [D]

```math
C_{il}=\bigl(\cdots((0+A_{i0}B_{0l})+A_{i1}B_{1l})+\cdots\bigr)+A_{i,n-1}B_{n-1,l}.
```

For $`C=AB`$ with inner dimension $`n`$, visit rows $`i`$ then columns $`l`$ in increasing order. Start each sum at positive zero and add one product at a time in increasing inner index. Use the same rule for matrix–vector and vector dot products in N1. Elementwise linear combinations add the scaled entries from left to right.

<a id="eq-03-027"></a>
**EQ-03-027 Cholesky factorization** [D]

```math
L_{jj}=\sqrt{S_{jj}-\sum_{l\lt j} L_{jl}L_{jl}},\qquad
L_{ij}=\left(S_{ij}-\sum_{l\lt j} L_{il}L_{jl}\right)/L_{jj}\quad(i>j).
```

Given a symmetric positive definite matrix $`\mathbf S`$, clear the lower-factor output $`\mathbf L`$ and read only the lower triangle of $`\mathbf S`$. For each column $`j`$ in increasing order, start with $`S_{jj}`$ and **subtract each product separately** in increasing $`l`$. If the remainder fails `s > 0`, return `NotPositiveDefinite` before taking the square root. This catches zero, negative and NaN pivots. Then compute the entries below the diagonal in increasing row order using the same subtraction rule.

<a id="eq-03-028"></a>
**EQ-03-028 Triangular solves** [D]

```math
y_i=\left(b_i-\sum_{l\lt i}L_{il}y_l\right)/L_{ii},\qquad
x_i=\left(y_i-\sum_{l>i}L_{li}x_l\right)/L_{ii}.
```

To solve $`\mathbf S\mathbf x=\mathbf b`$, solve first for $`\mathbf y`$ with rows ascending, then for $`\mathbf x`$ with rows descending. In both passes start from the right-hand side, subtract one product at a time in **increasing** $`l`$ and divide last. The solves assume a valid factor.

<a id="eq-03-029"></a>
**EQ-03-029 Innovation statistics** [D]

```math
\mathbf y=\mathbf L^{-1}\boldsymbol\nu,\quad
\mathrm{NIS}=\sum_i y_i^2,\quad
\ln\det\mathbf S=2\sum_i\ln L_{ii},\quad
\ell=(-0.5\,\mathrm{NIS}-0.5\ln\det\mathbf S)-(0.5m)\,\mathtt{LN\_2PI}.
```

For an innovation $`\boldsymbol\nu`$ of dimension $`m`$, use the forward solve alone. Compute the normalized innovation squared (NIS), then the log determinant, then the Gaussian log likelihood $`\ell`$. Each sum starts at zero and advances by index. Multiply the log sum by two only at the end. A failed factorization returns its status before these calculations. On success, the gate checks the covariance, innovation, factor, NIS and log determinant for finiteness in that order. A failure here sets `nonfinite` and returns `OutOfDomain`.

### 3.10.2 N2 `JOSEPH` Covariance update

The tracker uses [`joseph_update`](../../src/core/num/joseph.hpp) for a mode update and for individual measurement hypotheses in [probabilistic association](../../src/control/tracker/association.cpp). Supply predicted state $`\mathbf x^-`$ of length $`n`$, covariance $`\mathbf P^-`$ of size $`n\times n`$, measurement Jacobian $`\mathbf H`$ of size $`m\times n`$, measurement covariance $`\mathbf R`$ of size $`m\times m`$ and innovation $`\boldsymbol\nu`$ of length $`m`$. Require both dimensions in 1–10 and matching shapes, else return `OutOfDomain`.

<a id="eq-03-030"></a>
**EQ-03-030 Joseph update** [D]

```math
\begin{aligned}
\mathbf U&=\mathbf P^-\mathbf H^\top,\qquad
\mathbf S=\mathbf H\mathbf U+\mathbf R,\qquad \mathbf K=\mathbf U\mathbf S^{-1},\\
\mathbf x^+&=\mathbf x^-+\mathbf K\boldsymbol\nu,\qquad
\mathbf A=\mathbf I-\mathbf K\mathbf H,\\
\mathbf P^+&=(\mathbf A\mathbf P^-)\mathbf A^\top+(\mathbf K\mathbf R)\mathbf K^\top .
\end{aligned}
```

Form $`\mathbf U`$ then $`\mathbf S`$ as written. Factor $`\mathbf S`$ without symmetrizing it and return on failure. Obtain each row of the gain $`\mathbf K`$ in order by [solving](#eq-03-028) with the corresponding row of $`\mathbf U`$ as a column. Compute the updated state, then $`\mathbf A`$ using the identity $`\mathbf I`$, then the two covariance terms separately and add them. For each $`i\lt j`$ replace both off-diagonal entries by $`0.5(P^+_{ij}+P^+_{ji})`$, leaving the diagonal unchanged. Return the updated state and covariance together with $`\mathbf S,\mathbf L,\mathbf K`$.

### 3.10.3 N3 `EXPM` Matrix exponential

For a prediction interval $`\Delta`$ in seconds, the [interacting multiple model tracker](../../src/control/tracker/imm.cpp) needs a mode transition matrix $`\boldsymbol\Pi=\exp(\mathbf Q\Delta)`$, where $`\mathbf Q`$ is a continuous-time Markov chain generator in s⁻¹. With one mode set the sole active entry to 1. With two, set the two exit rates $`q_{12},q_{21}`$ to the reciprocals of the respective mean sojourn times.

<a id="eq-03-031"></a>
**EQ-03-031 Two-mode transition** [D]

```math
q_\Sigma=q_{12}+q_{21},\qquad g=-\mathrm{expm1}(-q_\Sigma\Delta),\qquad
a_{12}=(q_{12}/q_\Sigma)g,\quad a_{21}=(q_{21}/q_\Sigma)g,\qquad
\boldsymbol\Pi=\begin{pmatrix}1-a_{12}&a_{12}\\a_{21}&1-a_{21}\end{pmatrix}.
```

If $`q_\Sigma=0`$, return the identity before computing $`g`$. Supply finite rates and interval to the tracker's direct call to `ctmc2`, which has no status check. For two modes the `ctmc_transition` wrapper first checks every entry of $`\mathbf Q\Delta`$ for finiteness and returns `OutOfDomain` on failure. On success it calls `ctmc2` with the off-diagonal rates and reports scaling exponent zero.

For three modes, row $`i`$ with sojourn time $`\tau_i`$ has diagonal $`-1/\tau_i`$ and both off-diagonals $`1/(2\tau_i)`$. Use [scaling and squaring](../../src/core/num/expm.hpp) with a degree-13 Padé approximation, attributed to [Higham (2005)](C_references.md#higham2005scaling) [B]. The [Van Loan reference](../../src/control/tracker/motion.hpp) in the tracker tests calls the same routine on a block matrix.

1. Form $`\mathbf Q\Delta`$ entry by entry and return `OutOfDomain` for any nonfinite product. Its 1-norm is the largest absolute column sum, each accumulated from zero down the rows. Starting at $`s=0`$, increment $`s`$ while the norm exceeds `THETA13 * ldexp(1.0, s)`. Multiply each entry by `ldexp(1.0, -s)` to obtain $`A`$.
2. Form $`A_2=AA`$, $`A_4=A_2A_2`$, $`A_6=A_4A_2`$. The [fixed coefficients](../../src/core/num/expm.hpp) are the exact integers $`b_j=(26-j)!/(j!(13-j)!)`$ for $`j=0,\ldots,13`$ [D]. Use these as binary64 constants.

<a id="eq-03-032"></a>
**EQ-03-032 Padé numerator and denominator** [D]

```math
\begin{aligned}
U&=A\left[A_6((b_{13}A_6+b_{11}A_4)+b_9A_2)+b_7A_6+b_5A_4+b_3A_2+b_1I\right],\\
V&=A_6((b_{12}A_6+b_{10}A_4)+b_8A_2)+b_6A_6+b_4A_4+b_2A_2+b_0I,\\
(V-U)X&=V+U .
\end{aligned}
```

Compute $`U`$ then $`V`$ with left-to-right additions, including multiplication by the entries of the identity $`I`$. Solve for $`X`$ by the following elimination. On success square the result $`s`$ times and return the final matrix and $`s`$.

**`lu_solve`.** Let $`A'=V-U`$ and $`B'=V+U`$. For each column in order, select the row at or below the diagonal with largest absolute entry, keeping the first on ties. Return `ZeroPivot` for an exactly zero pivot. Swap the entire selected and current rows in both matrices. For each lower row, divide its column entry by the pivot. Subtract that multiplier times the pivot row first in the remaining columns of $`A'`$, then in all columns of $`B'`$, in increasing order. Solve each right-hand column in turn, rows descending, subtracting the known products one by one in increasing column order before dividing by the diagonal.

### 3.10.4 N4 `ETA` Detection threshold

The [threshold table](../../src/control/rrm/threshold.cpp) inverts a noise-only tail probability for noncoherent integration (`NCI`). [False-alarm sampling](../../src/world/radar/false_alarm.cpp) uses the same inverse for multiple dwells, and [cue generation](../../src/world/scenario/cue_level.cpp) uses its one-dwell case. N5 needs the complementary, lower tail.

<a id="eq-03-033"></a>
**EQ-03-033 Integer-shape gamma tails** [D]

```math
Q(m,x)=\exp(-x)\sum_{i=0}^{m-1}\frac{x^i}{i!},\qquad
P(m,x)=1-Q(m,x)=\frac{\exp(-x)x^m}{m!}
\sum_{l=0}^{\infty}\prod_{i=1}^{l}\frac{x}{m+i}.
```

Here $`m`$ is a positive integer and $`x`$ the nonnegative argument. Use separate calculations for the two tails to avoid subtracting a number near one. All loop counts in [the gamma routines](../../src/core/num/gammainv.cpp) are signed 64-bit integers.

- For `ln_q_parts(m,x)`, initialize the term and sum to 1. For $`i=1,\ldots,m-1`$, multiply the term by $`x`$, divide by $`i`$, then add to the sum. Return `-x + log(sum)`, the last term and the sum.
- For `p_lower(m,x)`, return `OutOfDomain` unless $`m\ge1`$ and $`0\le x\le700`$. Start the prefactor at `exp(-x)` and update by multiplication by $`x`$ then division by $`i`$ for $`i=1,\ldots,m`$. Start term and sum at 1. For $`l=1,2,\ldots`$, set `term = (term*x)/(m+l)`. If `term < 1e-17*sum`, stop **before** adding this term. Otherwise add it and continue. Return prefactor times sum. There is no iteration cap here.

<a id="eq-03-034"></a>
**EQ-03-034 Inverse tail and Newton step** [D]

```math
Q(k,\eta_k)=P_{fa},\qquad
g(x)=\ln Q(k,x)-\ln y,\qquad
g'(x)=-\frac{x^{k-1}/(k-1)!}{\sum_{i=0}^{k-1}x^i/i!},\qquad
x_{\rm new}=x-g(x)/g'(x).
```

For $`k`$ dwells the threshold $`\eta_k`$ uses $`y=P_{fa}`$, the false-alarm probability per decision. For a sampled multi-dwell false alarm use `y = (1 - uniform01()) * p0`, with `p0` the noise tail at the threshold. The sampler applies `require_ok` to the result. The function `q_inverse(k,y)` follows this order.

1. Require $`k\ge1`$, $`0\lt y\lt1`$ and, for $`k\ge2`$, $`y\le0.01`$, else return `OutOfDomain`. Compute `log(y)` once. Set `lo` to the negative of this value. Evaluate $`g`$ with `ln_q_parts`. If `g(lo) == 0`, return `lo` with zero iterations. This includes $`k=1`$.
2. Set `hi = lo + k`. While `g(hi) >= 0`, add $`k`$ again, returning `NoBracket` if another addition would exceed 1,000 increments after initialization. Start `x = 0.5*(lo+hi)`.
3. For iterations 1 through 100, evaluate `g(x)`. Return `x` for exact zero. For `g(x) > 0` set `lo = x`, and for `g(x) < 0` set `hi = x`. Calculate the derivative as the negative last term divided by the sum and take the Newton step.
4. **Test convergence before testing the bracket.** Return `xn` if `abs(xn-x) <= 1e-14*xn`. Otherwise use `xn` if strictly inside the updated bracket and `0.5*(lo+hi)` if it is outside or on either endpoint. After the last unsuccessful iteration return `NoConvergence`. Failures return threshold zero and iteration count zero except for `NoConvergence`, which reports 100.

**Table construction.** Take `radar_control.pfa_lin` in $`[10^{-12},10^{-2}]`$ and `radar.max_dwells_per_look` in 1–5. For each count from 1 through that maximum, initialize the threshold to `-log(pfa)`. Keep it for `BLAIR-OR`. For `NCI` call [EQ-03-034](#eq-03-034), apply `require_ok` and use the returned threshold.

[EQ-08-028](08_resource_management.md#eq-08-028) selects the entry for a job. The manifest lists the table under `tables.eta_k`. Each `eta_hex` gives the threshold's binary64 bits as `0x` followed by 16 lowercase hexadecimal digits.

### 3.10.5 N5 `PD-MIXTURE-SERIES` Detection probability

N5 computes the probability $`P_d`$ of a detection and its complement, the probability of a missed detection. [CH06 6.10](06_radar_sensor_model.md#mdl-rad-pdcalc-v1) defines the observation models and the independent test calculation. The [planner](../../src/control/plan/plan_pd.cpp) and [cue calculation](../../src/world/scenario/cue_level.cpp) use the following series. In the detection sums, $`i`$ counts dwells from zero as in [CH06](06_radar_sensor_model.md#eq-06-013).

**Choose the path first.** `PlanPd::pd` clamps the single-dwell mean signal-to-noise ratio (SNR) on the linear scale to $`[0.01,10^6]`$ by lower then upper comparison. It uses one fluctuation shared across the look, with shape $`m=2`$ for `SW3` or $`m=1`$ for `SW1`. Reject a dwell count outside 1–5 as `OutOfDomain`.

| Planner case | Calculation |
|---|---|
| $`k=1`$, either rule | Call `pd_nci` with the clamped value. |
| $`k>1`$, `NCI` | Pass $`k`$ copies of the clamped value to `pd_nci_dwells`. Sum in dwell order starting from zero. |
| $`k>1`$, `BLAIR-OR` | Use the [scan table](#eq-03-039) keyed by $`k`$ and the exact threshold bits. Build it on first use, returning `OutOfDomain` if construction reports failure. Use one multiplication by $`k`$ for the total mean. |

The [track estimator](../../src/control/trackmgmt/pd_estimator.cpp) calls the planner for predicted detection probabilities. Its history likelihood is a separate calculation ([CH07 7.9](07_tracker_track_management.md#79-estimating-detection-probability)). The `PD-LEVEL` cue rule calls `pd_nci` directly at each trial SNR in [N6](#eq-03-040).

**Numerical inputs.** The [series routines](../../src/core/num/pd_series.cpp) also support a constant signal (`SW0`), and independent pulse fluctuations (`SW2` with $`m=1`$, `SW4` with $`m=2`$). Require at least one dwell, finite nonnegative signal ratios, a threshold in $`[0,700]`$ and, for fluctuations, shape 1 or 2. Failed probability input checks give `OutOfDomain` with zero probabilities and count. The one-dwell cue calculation has no planner clamp.

<a id="eq-03-035"></a>
**EQ-03-035 NCI with a constant signal** [D]

```math
\bar X=\sum_{i=0}^{k-1}\bar\Re_i,\qquad
P_d=1-\sum_{j=0}^{\infty}w_jP(k+j,\eta_k),\qquad
w_j=\frac{\exp(-\bar X)\bar X^j}{j!}.
```

Here $`\bar\Re_i`$ is the mean SNR on a linear scale for dwell $`i`$, $`\bar X`$ its total over the look, $`j`$ the local mixture index and $`P(k+j,\eta_k)`$ the lower tail in [EQ-03-033](#eq-03-033). For `SW0` only, if $`\bar X>700`$ return detection probability 1, complement 0 and zero terms before evaluating the exponential. Otherwise start with `w = exp(-Xbar)`.

<a id="eq-03-036"></a>
**EQ-03-036 NCI with fluctuations** [D]

```math
w_j=\frac{\Gamma(j+a)}{j!\,\Gamma(a)}(1-\varpi)^a\varpi^j,\qquad
(a,x)=
\begin{cases}
(m,\bar X)&\text{scan},\\
(km,\bar\Re)&\text{pulse with equal dwell means},
\end{cases}
\qquad \varpi=\frac{x}{m+x}.
```

Use these weights in [EQ-03-035](#eq-03-035). For scan fluctuations `pd_nci` takes the total $`x`$, while for pulse fluctuations it takes the common dwell mean $`\bar\Re`$. The vector interface `pd_nci_dwells` first rejects an empty array. For pulse fluctuations compare each later mean with the first by exact equality, reject any difference and pass the first mean to `pd_nci`. For the other cases validate each mean before adding it to the total, then pass the total.

Here $`a`$ is the shape of the negative-binomial weights and $`\varpi`$ their recurrence parameter. Compute `den = m + x`, then `w = pow(m/den, a)`, then `varpi = x/den`. This avoids evaluating the gamma function $`\Gamma`$.

**Mixture loop.** Starting with sum zero and $`j=0`$, compute $`P(k+j,\eta_k)`$ by the N4 lower-tail recurrence and add the product of the weight and that probability. If the lower tail is below `1e-17`, return one minus the sum, the sum itself and $`j+1`$. Thus this first small term **is included**. If the count has reached 100,000 instead, return `TooManyTerms` with both probability fields zero and the count. Otherwise update `w` as follows and increment $`j`$.

```math
w\gets
\begin{cases}
(w\bar X)/(j+1)&\text{constant signal},\\
((w\varpi)(j+a))/(j+1)&\text{fluctuating signal}.
\end{cases}
```

For example, take two `NCI` dwells, each with mean linear SNR 10, and $`P_{fa}=10^{-6}`$. N4 gives $`\eta_2\approx16.688421`$. For `SW3` use $`m=2,x=20`$ and for `SW2` use $`m=1,x=10`$. Both give $`a=2`$ and $`\varpi=10/11`$, hence the same weights. Using the unrounded threshold, both yield $`P_d\approx0.552109`$ [D].

<a id="eq-03-037"></a>
**EQ-03-037 Independent dwell decisions under `BLAIR-OR`** [D]

```math
P_d=1-\prod_{i=0}^{k-1}\mu_m(\bar\Re_i).
```

For the common per-dwell threshold $`\eta`$, $`\mu_m(s)`$ is the one-dwell probability of a missed detection at mean SNR $`s`$. Use the mixture **sum itself**, with $`k=1`$ and threshold $`\eta`$. Use the constant-signal branch for $`m=0`$, including its cutoff, and $`a=m`$ otherwise. The product routine `pd_blairor_product` rejects an empty array or scan fluctuations. Multiply from 1 in dwell order, adding the term counts, and return immediately on the first failed dwell.

<a id="eq-03-038"></a>
**EQ-03-038 Shared scan fluctuation under `BLAIR-OR`** [D]

```math
P_d=1-\sum_{n=0}^{N_{tr}-1}D_n^{(k)}w_n,\qquad
x=k\bar\Re,\qquad a=m,\qquad \varpi=x/(m+x).
```

With a common dwell mean, the shared fluctuation couples the decisions. Condition on a total of $`n`$ mixture counts across the look. The coefficient $`D_n^{(k)}`$ gives the conditional probability that every dwell fails to detect. Use the negative-binomial weights of [EQ-03-036](#eq-03-036) with the parameters above. The table procedure below determines how many coefficients $`N_{tr}`$ to retain.

<a id="eq-03-039"></a>
**EQ-03-039 Conditional probability table** [D]

```math
D_n^{(1)}=P(1+n,\eta),\qquad
D_n^{(\ell)}=\sum_{h=0}^n
\binom nh(1/\ell)^h(1-1/\ell)^{n-h}
P(1+h,\eta)\,D_{n-h}^{(\ell-1)}.
```

The binomial factor allocates $`h`$ of the $`n`$ counts to one of $`\ell`$ equal dwells. Before building the table, require positive $`k`$ and $`0\le\eta\le700`$ or return `OutOfDomain`.

1. Start at $`n=\lfloor\eta\rfloor+1`$. Increment until $`P(1+n,\eta)\lt10^{-20}`$ and set $`N_1=1+n`$. Compute and retain $`D_n^{(1)}`$ for every $`n=0,\ldots,kN_1-1`$.
2. For $`\ell=2,\ldots,k`$ compute `q = 1/ell` and `rho = q/(1-q)`. For each $`n`$ in the same range start `beta = pow(1-q,n)` and `sum = 0`. For $`h=0,\ldots,n`$ add `(beta * D1[h]) * previous[n-h]`. If $`h\lt n`$, update `beta = ((beta*(n-h))/(h+1))*rho`. Store the sum in a separate array. Swap arrays only after the entire row is complete.
3. In the final row take $`N_{tr}`$ as the first index with $`D_n^{(k)}\lt10^{-17}`$, or $`kN_1`$ if none. Keep only indices strictly below $`N_{tr}`$. This time the first small coefficient **is omitted**.
4. For a supplied table check positive $`k`$, shape and mean. Form $`x`$ by one product, then initialize the weights as in [EQ-03-036](#eq-03-036). Accumulate [EQ-03-038](#eq-03-038) from zero in increasing $`n`$, advancing the weight after each addition. Return one minus the sum, the sum and $`N_{tr}`$.

### 3.10.6 N3·N1·N2 Test vectors

[TV-EXE-011](#tv-exe-011) covers N3 and [TV-EXE-012](#tv-exe-012) covers N1. For N2 the [Joseph tests](../../tests/unit/num/test_joseph.cpp) `[num][N2]` check the posterior, symmetry, unchanged diagonal during symmetrization and factorization failure.

### 3.10.7 N6 `FMIN-PROFILE` Bounded minimization and profile lower bound

The [detection probability estimator](../../src/control/trackmgmt/pd_estimator.cpp) fits a reference SNR $`\theta`$ in dB using the log likelihood $`\ell(\theta)`$ of its observation history ([CH07 7.9](07_tracker_track_management.md#79-estimating-detection-probability)). It seeks a maximum and a lower value consistent with the data.

<a id="eq-03-040"></a>
**EQ-03-040 Profile likelihood targets** [D]

```math
\hat\theta=\arg\max_{\theta\in[\theta_{lo},\theta_{hi}]}\ell(\theta),\qquad
\theta_L=\min\{\theta\in[\theta_{lo},\hat\theta]:\ell(\theta)\ge\ell(\hat\theta)-\delta\}.
```

The estimator uses the following internal constants, with no configuration keys.

| Quantity | Value |
|---|---|
| Search interval $`[\theta_{lo},\theta_{hi}]`$ | [−10, 50] dB |
| Tolerance for both searches | `1e-4` dB |
| Allowed log likelihood drop $`\delta`$ | `PDEST_DELTA_L` in 3.7.2 |

**Bounded minimization.** [`fmin`](../../src/core/num/fmin.hpp) combines parabolic interpolation with golden-section steps, attributed to [Brent (1973)](C_references.md#brent1973algorithms) [B]. Supply finite bounds `a < b`, positive `tol` and the objective `f` to minimize. The best point `x` and two auxiliary points `w`, `v` carry saved function values. Assignments to tuples below are simultaneous. `copysign` copies the sign of the second argument, including a signed zero.

```text
c = GOLDEN_C
v = a + c*(b-a)
w = x = v
e = d = 0
fx = f(x)
fv = fw = fx
nf = 1
repeat
    xm = 0.5*(a+b)
    tol1 = SQRT_EPS*abs(x) + tol/3
    tol2 = 2*tol1
    if abs(x-xm) <= tol2 - 0.5*(b-a) return (x,fx,nf,false)
    golden = true
    if abs(e) > tol1
        r = (x-w)*(fx-fv)
        q = (x-v)*(fx-fw)
        p = (x-v)*q - (x-w)*r
        q = 2*(q-r)
        if q > 0 then p = -p
        q = abs(q)
        r = e
        e = d
        if not (abs(p) >= abs(0.5*q*r) or p <= q*(a-x) or p >= q*(b-x))
            d = p/q
            u = x+d
            if u-a < tol2 or b-u < tol2 then d = copysign(tol1,xm-x)
            golden = false
    if golden
        e = a-x if x >= xm else b-x
        d = c*e
    u = x+d if abs(d) >= tol1 else x+copysign(tol1,d)
    if nf == max_eval return (x,fx,nf,true)
    fu = f(u)
    nf = nf+1
    if fu <= fx
        if u >= x then a = x else b = x
        (v,fv,w,fw,x,fx) = (w,fw,x,fx,u,fu)
    else
        if u < x then a = u else b = u
        if fu <= fw or w == x
            (v,fv,w,fw) = (w,fw,u,fu)
        else if fu <= fv or v == x or v == w
            (v,fv) = (u,fu)
```

The return values are the best point, its saved objective, evaluation count and `numbound` flag. The default `max_eval` is 500. The convergence test can succeed on the last evaluation without setting the flag.

**Real bisection.** For a monotone predicate with a false lower endpoint and a true upper endpoint, `bisect_real` checks `hi-lo <= tol` first. If true return `hi` with the midpoint count and a clear flag. Otherwise if the count has reached 200 return `hi` with the flag set. Evaluate at `lo + 0.5*(hi-lo)`, replace `hi` on true or `lo` on false, increment the count and repeat. The caller establishes the bracket.

**Estimator procedure.**

1. Minimize $`-\ell`$. Start with `x` and `-fx`. Also evaluate the likelihood at the lower and upper endpoints, in that order, replacing the current maximum only on strict improvement. Count only `nf` and subsequent bisection midpoints.
2. If any likelihood so far was nonfinite, report `W-PDEST` and use both previous values if valid, otherwise the lower endpoint for both. Return without a computed fit. If minimization hit its limit, mark `W-NUMBOUND` and keep both previous values when valid, returning immediately in that case. Otherwise continue with the selected maximum.
3. Subtract $`\delta`$ from the selected log likelihood to form `level`. If `ell(lo)-level >= 0`, return the low endpoint as the bound with zero iterations and `numbound` set. Otherwise bisect up to the selected maximum using the same comparison.
4. If the bound search encountered a nonfinite likelihood, retain the new maximum but use the previous bound if valid, otherwise the low endpoint (`W-PDEST`). Otherwise a set flag gives `W-NUMBOUND`. At a positive-iteration limit with a valid previous bound keep that bound. In all other finite cases use the returned endpoint.

**Cue calculation.** For [`PD-LEVEL`](05_target_models.md#mdl-tgt-cue-v1), [`cue_snr_required`](../../src/world/scenario/cue_level.cpp) obtains the one-dwell threshold by N4. At a trial $`x`$ in dB evaluate N5 at `pow(10,x/10)` and subtract the requested probability. Require a negative difference at −30 dB and a nonnegative one at 80 dB, checking low first. Bisect on a nonnegative difference with tolerance `1e-9` dB. Return the high endpoint in dB and linear units, the midpoint count and flag. A failed threshold, probability calculation or bracket gives no result.

### 3.10.8 N7 `INT-BISECT` Integer µs bisection

The [VKB](../../src/plugins/vkb/vkb.cpp) and [WB](../../src/plugins/wb/wb.cpp) policies search for the first revisit interval that violates a limit. [`int_bisect`](../../src/core/num/int_bisect.hpp) assumes a predicate $`g`$ that stays true once true. It does not test monotonicity.

<a id="eq-03-041"></a>
**EQ-03-041 First true integer time** [D]

```math
T^*=\min\{T\in\mathbb Z\cap[T_{lo},T_{hi}]:g(T)\},\qquad
\mathrm{mid}=lo+\left\lfloor(hi-lo)/2\right\rfloor .
```

1. If either endpoint is outside $`[0,2^{62})`$ µs, return `TimeOverflow`. Then reject reversed bounds with `OutOfDomain`. Both errors set the result fields to the supplied high endpoint and false, without evaluating the predicate.
2. Test the low endpoint first. If true return it with `found = true`. Then test the high endpoint, even for equal bounds. If false return it with `found = false`.
3. While the width exceeds 1 µs, form the midpoint by checked addition. Replace the high endpoint on true and the low on false. Return the high endpoint with `found = true`. For a positive initial width $`W`$ in µs, there are at most $`\lceil\log_2 W\rceil`$ midpoint calls because each step leaves at most half the width rounded up [D].

Both policies throw `std::logic_error` on a status failure. A false `found` selects the upper clamp, without issuing `W-NUMBOUND`. A first violation at the upper endpoint sets `found` and leaves the policy to apply its revisit rule ([EQ-09-046](09_scheduling_algorithms.md#eq-09-046)).

For example, with bounds 4 and 9 µs and $`g(T)=[T\ge9]`$, the midpoints are 6, 7 and 8 µs. The search returns 9 µs with `found = true`. Changing the test to $`T>9`$ returns 9 µs with `found = false` after the endpoint checks [D].

### 3.10.9 N8 `ECEF2LLA` Geodetic conversion

<a id="eq-03-042"></a>
**EQ-03-042 Geodetic conversion** [B] [Vermeille (2002)](C_references.md#vermeille2002direct)

Use [EQ-04-004](04_coordinates_earth.md#eq-04-004) for the full evaluation order of `ecef_to_lla`. The [frame checks](../../tests/unit/geo/test_frames.cpp) call it with Earth-centered, Earth-fixed Cartesian coordinates in meters and obtain geodetic latitude and longitude in radians and height in meters. The function raises `DomainError` (`GEO_ECEF_CORE`) if the intermediate `rv` fails `rv > 0`. [TV-GEO-002](04_coordinates_earth.md#tv-geo-002) checks this direction of conversion.

### 3.10.10 N9 `RK4` Fixed-step integration

The [truth grid](../../src/world/target/truth_grid.cpp) advances position and velocity using the segment's velocity and acceleration as the derivative $`F`$. Restart the [grid](05_target_models.md#eq-05-002) at each segment boundary and shorten the step to the remaining segment duration if smaller.

For segment-relative time and step in integer µs, [`rk4_step`](../../src/core/num/rk4.hpp) checks their sum before evaluating $`F`$. Failure returns `TimeOverflow` with the state unchanged. Convert the time, step and checked sum separately to seconds $`\tau_n,h_s,\tau_{n+1}`$. Let $`b_h=0.5h_s`$ and form $`\tau_h=\tau_n+b_h`$ once.

<a id="eq-03-043"></a>
**EQ-03-043 Fourth-order Runge–Kutta step** [D]

```math
\begin{aligned}
K_1&=F(\tau_n,Y_n),& K_2&=F(\tau_h,Y_n+b_hK_1),\\
K_3&=F(\tau_h,Y_n+b_hK_2),& K_4&=F(\tau_{n+1},Y_n+h_sK_3),\\
Y_{n+1}&=Y_n+(h_s/6)(((K_1+2K_2)+2K_3)+K_4).
\end{aligned}
```

Evaluate the four derivative vectors in subscript order, forming each trial state from the original $`Y_n`$. After the last derivative, divide the step by six once and apply the final expression componentwise. The grid applies `require_ok` before advancing integer time by the step. [EQ-05-004](05_target_models.md#eq-05-004) gives the interpolation between nodes.

### 3.10.11 N10 `MUNKRES` Assignment

[Tracker association](../../src/control/tracker/association.cpp) and [evaluation](../../src/eval/assignment.cpp) use [`munkres`](../../src/core/num/munkres.cpp) to assign one column per row at minimum total cost. The method is attributed to [Munkres (1957)](C_references.md#munkres1957algorithms) [B]. A star marks a current assignment and a prime marks a candidate for changing it.

Reject a nonsquare `DynMat` first, then any nonfinite cost, with `OutOfDomain`. Initialize one signed 32-bit column index per row to −1. An empty square succeeds immediately. Otherwise copy the costs, clear stars, primes and covers, and use increasing zero-based indices. Scan in row-major order unless a column scan is specified. Test zeros exactly.

1. Subtract each row's minimum from that row. Scan the zeros and star each whose row and column are both uncovered, covering both immediately. Clear all covers after the scan.
2. Cover each column containing a star. If all columns are covered, return the first starred column in each row.
3. Find the first uncovered zero. If none exists, take the smallest uncovered cost, add it to every doubly covered entry and subtract it from every uncovered entry. Leave singly covered entries unchanged. Repeat step 3.
4. Prime the zero. If its row contains a star, cover the row, uncover the first starred column of that row and repeat step 3.
5. Otherwise start a path at the prime. Find the first star down its column. If found, append that star and the first prime across its row, then continue down the new column. When no star is found, toggle the star at every path entry, clear all primes and covers and return to step 2.

### 3.10.12 N11 `DOPRI-ORACLE`

[TV-TGT-003](05_target_models.md#tv-tgt-003) uses [`FlatOracle`](../../tests/unit/targets/targets_test_util.hpp) as its independent reference for flat-Earth motion. The solver applies the embedded fifth- and fourth-order method of [Dormand and Prince (1980)](C_references.md#dormand1980family) [B].

For each component $`y`$ (position in meters, speed in m/s or angle in radians), divide its error estimate by $`10^{-10}+10^{-13}\max(\lvert y_{\rm old}\rvert,\lvert y_{\rm new}\rvert)`$ and accept the step if the root mean square of the six scaled errors is at most 1.

### 3.10.13 N12 `WRAP-PI` Angle wrapping

<a id="eq-03-044"></a>
**EQ-03-044 Angle wrapping** (defined by [EQ-04-011](04_coordinates_earth.md#eq-04-011))

For an angle in radians, `wrap_pi` takes `std::remainder(x,TWO_PI)` and maps only `-PI` to `PI`. It retains the sign of a zero remainder and returns NaN for infinity or NaN without a local error. The [tracker](../../src/control/tracker/measurement.cpp) wraps the bearing innovation this way. [TV-GEO-017](04_coordinates_earth.md#tv-geo-017) checks the wrap.

**Record of INF-NUM-v1** ([registry](../../registry/exe.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` (default, only variant) fixes the evaluation order for repeatable calculations [A] + [D] (ADR-0053). |
| Code | [Numerical routines](../../src/core/num/), [linear algebra](../../src/core/linalg/), [frame conversions](../../src/core/geo/frames.cpp) |
| Tests | [TV-EXE-008](#tv-exe-008), [TV-EXE-009](#tv-exe-009), [TV-EXE-010](#tv-exe-010), [TV-EXE-011](#tv-exe-011), [TV-EXE-012](#tv-exe-012), [TV-EXE-013](#tv-exe-013), [TV-EXE-014](#tv-exe-014), [TV-EXE-015](#tv-exe-015) and the [method checks](#tst-exe-024). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-exe-031"></a>REQ-EXE-031 | Calls to the shared numerical methods shall use the order and stopping rules specified per method. | Match each applicable [vector tolerance](#3111-test-vectors) and the specified branch outcomes. | [test_linalg.cpp](../../tests/unit/num/test_linalg.cpp) `[num][N1]` and [test_eta.cpp](../../tests/unit/num/test_eta.cpp) `[num][N4]` check selected ordering cases. No test inspects all callers. |
| <a id="req-exe-032"></a>REQ-EXE-032 | For resolved threshold inputs, manifest and run control shall use the [N4 table rule](#eq-03-034). | One manifest row per permitted dwell count with the configured probability and exact threshold bits. | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` checks table probabilities and `BLAIR-OR` bits, including an S3 rejection. [test_eta.cpp](../../tests/unit/num/test_eta.cpp) `[TV-EXE-008]` checks the inverse separately. |
| <a id="req-exe-033"></a>REQ-EXE-033 | The planning model shall compute detection probability using N5. | On the [TV-RAD-031](06_radar_sensor_model.md#tv-rad-031) grid, absolute differences between N5 and the radar reference at most `1e-12` for `NCI` and `1e-10` for `BLAIR-OR`. Absolute error at most `1e-6` against the TV-TRK-014 table. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-031]` checks the series directly. [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-014]` checks the planner. |
| <a id="req-exe-034"></a>REQ-EXE-034 | Cholesky shall return `NotPositiveDefinite` on a zero, negative or NaN pivot. | Exact status, and `E-NUM NUM_CHOL_PIVOT` when passed to `require_ok`. | [test_linalg.cpp](../../tests/unit/num/test_linalg.cpp) `[num][N1]`, [test_failure.cpp](../../tests/unit/kernel/test_failure.cpp) `[kernel][failure]` and [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[MDL-TRK-GATE-v1]` for a nonpositive mode pivot. These are separate checks. |

## 3.11 Test-vector and test summaries

### 3.11.1 Test vectors

Each vector links to the inputs, expected outputs and generator metadata. The [test runner](../../tests/unit/tv/test_tv_vectors.cpp) registers each vector by name under the tags below. `--verify vectors` runs the 15 engine vectors and reports `NOT-RUN` for TV-EXE-005, which needs the test handlers.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-exe-001"></a>[TV-EXE-001](../../tests/vectors/TV-EXE-001.toml) | Mixing, derived key, first three words and first unit uniform | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-002"></a>[TV-EXE-002](../../tests/vectors/TV-EXE-002.toml) | Purpose keys and first two words | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-003"></a>[TV-EXE-003](../../tests/vectors/TV-EXE-003.toml) | Distribution transforms, integer boundaries and draw counts | Relative `1e-14` for normal, complex normal, exponential and gamma values. All other values and counts exact. | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-004"></a>[TV-EXE-004](../../tests/vectors/TV-EXE-004.toml) | Pop order, including all key fields and event kinds | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-005"></a>[TV-EXE-005](../../tests/vectors/TV-EXE-005.toml) | Times, actions and keys through the trace cutoff with stub handlers, including dispatch and the idle hook | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][tests]` |
| <a id="tv-exe-006"></a>[TV-EXE-006](../../tests/vectors/TV-EXE-006.toml) | SHA-256 examples, zero normalization, framed truth bytes and length, five stream digests, result and short form | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-007"></a>[TV-EXE-007](../../tests/vectors/TV-EXE-007.toml) | Seconds, product, rounding, acceptance and grid boundaries | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-008"></a>[TV-EXE-008](../../tests/vectors/TV-EXE-008.toml) | N4 inverse thresholds | Relative `4e-16` | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-009"></a>[TV-EXE-009](../../tests/vectors/TV-EXE-009.toml) | N5 `NCI` probabilities for constant-signal, scan and pulse cases, with `snr_db` the mean SNR of each dwell in dB | Absolute `1e-13` | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-010"></a>[TV-EXE-010](../../tests/vectors/TV-EXE-010.toml) | N5 scan-type `BLAIR-OR` probabilities and truncation index | Absolute `1e-13` for probabilities, exact index | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-011"></a>[TV-EXE-011](../../tests/vectors/TV-EXE-011.toml) | N3 first transition row for two and three modes, scaling exponent for three | Absolute `1e-15` for entries, exact exponent | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-012"></a>[TV-EXE-012](../../tests/vectors/TV-EXE-012.toml) | N1 lower factor, solve, normalized innovation squared and log determinant | Relative `1e-15` for the log determinant, exact otherwise | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-013"></a>[TV-EXE-013](../../tests/vectors/TV-EXE-013.toml) | N6 minimizers and evaluation counts for `(x-2)*(x-2)*((x+1)*(x+1))+x` on [0, 4] and `cos(x)+0.1*x` on [2, 5] | Absolute `1e-12` for the argument, exact counts | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-014"></a>[TV-EXE-014](../../tests/vectors/TV-EXE-014.toml) | N10 row-to-column assignments | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-015"></a>[TV-EXE-015](../../tests/vectors/TV-EXE-015.toml) | Square roots evaluated at run time | Exact | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |
| <a id="tv-exe-016"></a>[TV-EXE-016](../../tests/vectors/TV-EXE-016.toml) | Standardized mean and variance errors, scaled Kolmogorov–Smirnov distance where requested, and pass flags | Absolute `1e-6` for statistics, exact flags | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]` |

### 3.11.2 Required tests (defined in CH14)

The table pairs each objective with the part checked in v1.0.1. Select cases by the tags in the last column.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-exe-001"></a>TST-EXE-001 | Repeated T1, then a change of run index or master seed | Exact digest equality on repetition. Both changes preserve truth and change measurements. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][determinism]` |
| <a id="tst-exe-002"></a>TST-EXE-002 | Overflow sentinel and aborting addition with the supplied time 50,000 µs | Exact sentinel, `TIME_OVERFLOW` and error time | [test_time.cpp](../../tests/unit/base/test_time.cpp) `[base][time]`, [test_errors.cpp](../../tests/unit/kernel/test_errors.cpp) `[kernel][errors]` |
| <a id="tst-exe-003"></a>TST-EXE-003 | Time conversions, grid rounding and selected round trips | Exact integers and binary64 bits | [test_time.cpp](../../tests/unit/base/test_time.cpp) `[base][time]` |
| <a id="tst-exe-004"></a>TST-EXE-004 | Range parser at both scenario end-time bounds and one unit beyond each | Exact membership at the parser only | [test_schema.cpp](../../tests/unit/config/test_schema.cpp) `[config][schema]` |
| <a id="tst-exe-005"></a>TST-EXE-005 | Initial 14-item queue and 1,000 shuffles of its insertion order | Exact trace for the original order. Ignore `seq` in the shuffle comparison. | [test_event_queue.cpp](../../tests/unit/kernel/test_event_queue.cpp) `[TST-EXE-005]` |
| <a id="tst-exe-006"></a>TST-EXE-006 | Stub trace, step counts, idle call and observer independence. A policy test orders zero-delay timers across plug-ins and after an idle call. | Exact | [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[TST-EXE-006]`, [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy]` |
| <a id="tst-exe-008"></a>TST-EXE-008 | Absence of target identity on the control cue and control calls during truth and evaluation handling | Compile-time field check and zero calls on T1 through T6 and `SCN-ARC-SINGLE` | [test_cue_sim.cpp](../../tests/unit/targets/test_cue_sim.cpp) `[targets][cue]`, [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` |
| <a id="tst-exe-009"></a>TST-EXE-009 | A look that fits exactly at the end and one released 1 µs too late | Exact completion or no start | [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tst-exe-010"></a>TST-EXE-010 | Queue and instant limits, including stale entries and the step before an idle call | Exact rule, time and counts | [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[kernel][limits]` |
| <a id="tst-exe-012"></a>TST-EXE-012 | [Key and transform vectors](#tv-exe-001) through TV-EXE-003 and a separate 13-sample distribution test | Vector tolerances above. Unit statistics differ by less than `1e-6` and the adjusted minimum of 35 p-values exceeds 0.01. | [bind_exe.cpp](../../tests/harness/bindings/bind_exe.cpp) `[TV][EXE][engine]`, [test_rng_moments.cpp](../../tests/unit/base/test_rng_moments.cpp) `[TV-EXE-016]` |
| <a id="tst-exe-013"></a>TST-EXE-013 | Distinct keys as only the index varies from zero through $`2^{20}-1`$ | Zero duplicates in this set | [test_rng_keys.cpp](../../tests/unit/base/test_rng_keys.cpp) `[base][rng][record]` |
| <a id="tst-exe-015"></a>TST-EXE-015 | Canonical build options and selected constant values | Exact strings and bits | [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[TV-ARC-008]`, [test_constants.cpp](../../tests/unit/base/test_constants.cpp) `[base][const]` |
| <a id="tst-exe-016"></a>TST-EXE-016 | CRT FMA3 disable, main and new thread controls, MXCSR restoration | Exact return code, control bits and restoration checks | [test_env.cpp](../../tests/unit/platform/test_env.cpp) `[platform][fp]` |
| <a id="tst-exe-017"></a>TST-EXE-017 | T1, ARC-SINGLE and VV-OVERLOAD across `logging.level` values `L0` through `L3` | All five stream digests, result and `hash_result_keys` identical | [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[TST-LOG-005]` |
| <a id="tst-exe-021"></a>TST-EXE-021 | T1 pause, event step, tracking observation step and resume against a headless run. Separate scripted pacing cases check the earliest start. | Identical result, stream digests, draw counts and compared log and resolved file bytes. Zero early starts. | [test_live_run.cpp](../../tests/unit/gui_engine/test_live_run.cpp) `[REQ-GUI-009]`, `[TST-GUI-008]` |
| <a id="tst-exe-022"></a>TST-EXE-022 | Two cells with one and four workers, then three workers interrupted and two resuming with a torn `DONE` and a temporary folder | Identical five aggregate CSVs and campaign digests. Matching run hash lines for the first ten runs per cell after resume. | [test_campaign_run.cpp](../../tests/unit/campaign/test_campaign_run.cpp) `[campaign][run]` |
| <a id="tst-exe-023"></a>TST-EXE-023 | EDF construction on successive runs, including the first lookup of policy names and an S3 rejection. No concurrent state inspection. | Two objects on first use including naming, one on the next run, zero on rejection | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` |
| <a id="tst-exe-024"></a>TST-EXE-024 | [Numerical vectors](#tv-exe-008) through TV-EXE-015, N2 symmetry, N7 bounds and flags, N9 stage times and summation order | Vector tolerances above. Exact symmetry, integer results, flags, stage times and cancellation example. | [test_joseph.cpp](../../tests/unit/num/test_joseph.cpp) `[num][N2]`, [test_int_bisect_rk4.cpp](../../tests/unit/num/test_int_bisect_rk4.cpp) `[num][N7]` and `[num][N9]` |
| <a id="tst-exe-025"></a>TST-EXE-025 | Both track threshold rules and manifest entries including a rejected run | Relative `1e-12` for tabulated `NCI`. Exact `BLAIR-OR` thresholds and checked probabilities. | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm]`, [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app]` |
| <a id="tst-exe-026"></a>TST-EXE-026 | N5 against the radar reference, SW1 and SW3 planning calls against tabulated values, and selected `NCI` closed forms | Absolute `1e-12` for `NCI` and `1e-10` for `BLAIR-OR` on the radar grid, `1e-6` on the planning table and `1e-15` for the closed forms | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-031]`, [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-014]`, [test_pd_series.cpp](../../tests/unit/num/test_pd_series.cpp) `[num][N5]` |
| <a id="tst-exe-027"></a>TST-EXE-027 | Failed pivots, translation to a numerical error and a mode covariance failure in the tracker | Exact status or error and rule | [test_linalg.cpp](../../tests/unit/num/test_linalg.cpp) `[num][N1]`, [test_failure.cpp](../../tests/unit/kernel/test_failure.cpp) `[kernel][failure]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[MDL-TRK-GATE-v1]` |
| <a id="tst-exe-028"></a>TST-EXE-028 | Dispatch at the first instant and suppression of dispatch and the idle hook at later truth-only, evaluation-only, sensor-only and stale-only instants | Exact call times | [test_engine_loop.cpp](../../tests/unit/kernel/test_engine_loop.cpp) `[kernel][loop][ctrl]` |

No dedicated public test covers <a id="tst-exe-007"></a>TST-EXE-007 (container order), <a id="tst-exe-011"></a>TST-EXE-011 (source inspection), <a id="tst-exe-014"></a>TST-EXE-014 (truth and cues across policies), <a id="tst-exe-018"></a>TST-EXE-018 (R0) or <a id="tst-exe-019"></a>TST-EXE-019 (R1).
