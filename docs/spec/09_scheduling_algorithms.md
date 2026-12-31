<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 09 Built-in scheduling algorithms

Describes PHAROS v1.1.0.

This chapter specifies the nine scheduling policies built into PHAROS. For each one it gives the rule, its source and where PHAROS departs from that source.

A *track* is the radar's estimate of a target's position and motion. One observation, or *look*, takes one job on the shared antenna and consists of one or more [dwells](06_radar_sensor_model.md#mdl-rad-dwelltiming-v1).

A scheduling policy has two main layers. **L1** requests the next look for each track in service, while **L2** chooses which [eligible](08_resource_management.md#eq-08-004) job starts next. An optional third layer, **L3**, decides which confirmed tracks enter or leave service. The default **Static+EDF** pairs a fixed revisit table at L1 with the host's earliest-deadline-first (EDF) dispatch rule.

The nine built-in plug-ins use the [layer interfaces](../../include/pharos/plugin_api.hpp). An L2 plug-in returns a comparison key for each job (`KEY`) or selects a job directly (`SELECT`). At their [default settings](00_document_guide.md#07-parameter-tables), all are standard except the experimental `ALG-MWMR-v1`. [Section 9.11](#911-extension-plug-ins) covers the example extension.

| Plug-in | Layer | Decision | Rule from | Section |
|---|---|---|---|---|
| [ALG-EDF-v1](#alg-edf-v1) (Static) | L1 | Choose the period and dwell count by track class and estimated range. | PHAROS revisit table | [9.2](#92-default-policy) |
| [ALG-WMDD-v1](#alg-wmdd-v1) | L2 `KEY` | Weight the larger of execution time and time to the deadline. | [Kanet and Li (2004)](C_references.md#kanet2004weighted), [Jeong et al. (2023)](C_references.md#jeong2023beam) | [9.3](#93-weighted-key-policies) |
| [ALG-WEDD-v1](#alg-wedd-v1) | L2 `KEY` | Weight the time to the deadline. | [Kanet and Li (2004)](C_references.md#kanet2004weighted) | [9.3](#93-weighted-key-policies) |
| [ALG-DM-v1](#alg-dm-v1) | L2 `KEY` | Prefer the shortest relative deadline. | [Leung and Whitehead (1982)](C_references.md#leung1982complexity) | [9.3a](#93a-fixed-priority-by-relative-deadline) |
| [ALG-VKB-v1](#alg-vkb-v1) | L1 | Set the interval from angular uncertainty relative to beamwidth. | [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased) | [9.6](#96-revisit-timing-from-the-predicted-error-ellipse) |
| [ALG-WB-v1](#alg-wb-v1) | L1 | Compare predicted position uncertainty with measurement uncertainty. | [Watson and Blair (1994)](C_references.md#watson1994tracking) | [9.7](#97-revisit-timing-from-predicted-covariance-trace) |
| [ALG-TB-v1](#alg-tb-v1) | L2 `SELECT` | Choose the earliest due time at the highest priority level. | [Çayır and Candan (2018)](C_references.md#cayir2018performance) | [9.8](#98-time-balance-scheduler) |
| [ALG-MWMR-v1](#alg-mwmr-v1) | L1 and L2 `SELECT` | Set the interval and tracking priority from maneuver probability. | [MathWorks (2026)](C_references.md#mw-managed-radar-example) | [9.9](#99-managed-radar-example-rules) |
| [ALG-HPEDF-v1](#alg-hpedf-v1) | L2 `SELECT` | Combine deadline and job type ranks. | [Li et al. (2020)](C_references.md#li2020task) | [9.9a](#99a-combining-task-type-priority-and-deadline-ranks) |

## 9.0 Notation

### 9.0.1 Common conventions

Times are signed 64-bit integer microseconds (µs) unless stated otherwise. Follow [CH03](03_execution_semantics.md#inf-time-v1) for time arithmetic, using `time_add` for sums and `kNoTime` (−1) for unset times. Use binary64 for floating-point calculations in the order shown. Compare tuples from left to right until two components differ. PHAROS assumes zero beam switching time by default.

### 9.0.2 Main symbols

| Symbol | Meaning | Field or rule |
|---|---|---|
| $`i,q,J`$ | Track or task index, job index within a sequence and a job | A `JobId` is a run-wide unsigned 64-bit ID starting at 1. |
| $`t`$ | Current time | `now()` or the time supplied at dispatch |
| $`s_{ref},T`$ | Reference start and chosen period or revisit interval for a request | [9.1.4](#914-l1-request-rules) |
| $`r^{req}_J,r_J`$ | Requested release and release after the minimum-revisit clamp | `release_req_us`, `release_us` in `JobView` |
| $`d_J,s_J,f_J`$ | Absolute deadline, job start and completion | `deadline_us`, `start_us`, `end_us` |
| $`D_J=d_J-r^{req}_J`$ | Relative deadline used by DM and TB | [EQ-09-060](#eq-09-060), [EQ-09-054](#eq-09-054) |
| $`d_J-r_J`$ | Interval from release to deadline, which clamping can shorten or make negative | [EQ-08-002](08_resource_management.md#eq-08-002) |
| $`k_J,k^{decl},k_{max}`$ | Dwells in the job, the track class declaration and the radar limit | `k`, `k_decl`, `max_dwells_per_look()` |
| $`t_{d,J},t_{sw},T_{min}`$ | Duration of each dwell in job $`J`$, beam-switch time and minimum interval between starts for one track | [Dwell settings](06_radar_sensor_model.md#mdl-rad-dwell-v1), [EQ-08-002](08_resource_management.md#eq-08-002) |
| $`C_J=k_J t_{d,J}+t_{sw}`$ | Execution time on the antenna | `exec_us`, [EQ-08-001](08_resource_management.md#eq-08-001) |
| $`T_{end},\mathcal E(t)`$ | Run end and the set of eligible jobs at dispatch | [EQ-08-004](08_resource_management.md#eq-08-004) |
| $`w_J,\kappa_0,\kappa_1`$ | Job weight and the two components of a dispatch key | [EQ-09-009](#eq-09-009), [EQ-09-003](#eq-09-003) |

Other symbols are local to the section that defines them. In [9.8](#98-time-balance-scheduler), $`\tau`$ denotes a due time and $`\ell`$ a priority level. CH08 8.0.2 uses these letters for a task and a latest start.

## 9.1 Common format and combinations

### 9.1.1 Algorithm entry format

This section covered the algorithm entry format and has no public text.

### 9.1.2 Layers and combinations

Choose plug-ins by ID in `policy.plugins`. Each takes all its listed layers, so select exactly one owner for L1 and at most one each for L2 and L3. Counting each pair once regardless of list order gives **19 built-in combinations** [D].

- Pair Static, VKB or WB at L1 with host EDF or one of WMDD, WEDD, DM, TB and HPEDF at L2.
- Choose MWMR alone for both layers.

An extension can fill an unowned layer. Without L3, the host admits every live confirmed track.

In the [recorded name](08_resource_management.md#862-policy-combinations-and-names) `run.policy_name` (CH08 8.6.2), `EDF` means Static when it comes first and host dispatch when it follows another name. Thus the GUI's **Static+EDF**, **Static+WMDD** and **VKB+EDF** appear as `EDF`, `EDF+WMDD` and `VKB+EDF`, respectively.

### 9.1.3 Shared world rules

The host creates [`INIT` and `CONFIRM` jobs](08_resource_management.md#mdl-rrm-hostjob-v1) to establish a track. Once the host admits it, L1 requests `TRACK` jobs using the tracker's estimates. None of the nine plug-ins reads the simulated target state (truth), calls the acceleration oracle or draws random numbers.

**Dwell count.** A request with `k = 0` uses `track_class.<class>.dwells`. By default, a policy can request a different count for any tracking look. If the scenario withholds `K` in `radar_control.policy_may_change`, validation reports `E-CFG` (`CFG_COMBINATION`) for the following settings of the supplied policies.

- Static checks each class with a `k` array. It requires `K` if **any** element differs from `class_dwells(cls)`, even if the run never reaches that band. Only Static declares `reads_class_meta` to read `TrackView.cls.id`.
- VKB requires `K` exactly when `snr_control` is `K-SELECT`, even if it ultimately chooses the declared count.

With [scheduled search](08_resource_management.md#mdl-rrm-search-v1), L2 can see `SEARCH` alongside `INIT`, `CONFIRM` and `TRACK`. The [eligible set](08_resource_management.md#eq-08-004) $`\mathcal E(t)`$ can include jobs past their deadlines.

### 9.1.4 L1 request rules

Each built-in L1 requests one `TRACK` job at a time. It chooses a revisit interval $`T`$ and dwell count $`k`$, asks for release one interval after the last look and sets the deadline one interval later. After the first request, Static leaves the timing to the host.

**First request.** Let $`s_{ref}`$ be the **first dwell start** of the last look on this track (`t_last_look_us`). If deferred admission comes at or after the original deadline, a fresh window starts at admission.

<a id="eq-09-001"></a>
**EQ-09-001 First request** [A] to preserve the observation window while it is open and give a late admission one full interval (ADR-0092)

```math
\begin{aligned}
r_0&=s_{ref}+T,\qquad d_0=r_0+T,\\
(r^{req}_1,d_1)&=
\begin{cases}
(a,a+T) & c\ge0,\ a>c,\ 0\le d_0\le a,\\
(r_0,d_0) & \text{otherwise}.
\end{cases}
\end{aligned}
```

Here $`c`$ is the confirmation time (`t_confirmed_us`) and $`a`$ is the time the host calls `on_track_confirmed` at [admission](08_resource_management.md#admission-transitions) (CH08 8.6a.2). L3 can defer admission, but any admission before $`d_0`$ preserves the original window.

Choose $`T`$ and $`k`$ from the admission view before computing the window. If `t_last_look_us` is negative, Static alone substitutes $`a`$. Send $`r^{req}_1`$ and $`d_1`$ in `LookRequest.release_us` and `deadline_us` with mode `EXPLICIT` and `period_us` unset. An invalid $`d_0`$ (−1) prevents a shift and fails the [request checks](08_resource_management.md#822-creation-constraints) (`ERR_OUT_OF_RANGE`).

For example, let the previous job and its first dwell start at 0, with $`c=2{,}000`$, $`T=250{,}000`$ and $`T_{min}=100{,}000`$ µs. Admission at 400,000 µs keeps the release at 250,000 µs and the deadline at 500,000 µs. The host processes the release at admission. Admission exactly at 500,000 µs moves the release to 500,000 µs and the deadline to 750,000 µs [D].

**After a tracking look.** In `on_look_complete`, return immediately if `deleted` is true. Otherwise choose the next interval and count from `view_after`, even after a deadline miss or a missed detection. Static requests a [periodic successor](#922-procedure), while the [*adaptive* policies](#916-decision-kinds-and-decision-overhead) VKB, WB and MWMR send another explicit request using the completed job's **start** $`s_q`$ (`t_start_us`) as $`s_{ref}`$.

<a id="eq-09-002"></a>
**EQ-09-002 Next request for adaptive L1** [A] to measure each revisit from the actual start and allow one interval for completion (ADR-0092)

```math
r^{req}_{q+1}=s_q+T,\qquad d_{q+1}=r^{req}_{q+1}+T.
```

Adaptive policies leave `latest_start_us` unset on every request, so these explicit jobs have no expiry. The host can [clamp the release](08_resource_management.md#eq-08-002) without moving the deadline.

**Submitting the request.** Set `k = 0` for the declared count $`k^{decl}`$ and otherwise send the desired number of dwells. Each built-in calls `request_look` once and leaves refusals to the [host](08_resource_management.md#86b-errors) (CH08 8.6b).

### 9.1.5 L2 key rules

[CH08 8.4](08_resource_management.md#mdl-rrm-dispatch-v1) defines how the host calls L2, checks its answer and dispatches without an L2 plug-in. The built-in `KEY` policies return $`(\kappa_0,0)`$ for each job. The host starts the job with the smallest tuple.

<a id="eq-09-003"></a>
**EQ-09-003 Dispatch-key comparison, [EQ-08-013](08_resource_management.md#eq-08-013)** [A] to retain EDF order for equal keys (ADR-0093)

```math
J^*=\underset{J\in\mathcal E(t)}{\arg\min}\,
(\kappa_0(J,t),\kappa_1(J,t),d_J,r_J,\mathrm{id}_J).
```

Here $`\mathrm{id}_J`$ is the job ID. The `SELECT` policies receive the eligible set in `select_next`, break ties themselves and return one job ID. In both modes `JobView.track` is zero for `INIT`, `CONFIRM` and `SEARCH`, so only `TRACK` jobs identify a track.

**Accounting for a start.** TB keeps a [due time](#eq-09-054) per track and HPEDF a [count of starts](#eq-09-064). Because `select_next` returns before the job starts, each call first accounts for the previous choice.

1. If a choice is saved, look up its job with `ctx.job`. Apply the policy's update only if the job exists, `start_us != kNoTime`, its kind is `TRACK` and its track entry still exists. Clear the saved choice whether or not an update occurred.
2. Initialize an entry for each eligible `TRACK` job whose track has none. Preserve existing entries. TB then sets the due time of each eligible job whose track already had a look by [EQ-09-054](#eq-09-054).
3. Choose a job, save its ID and track ID (zero for other kinds), then return the job ID.

In `on_track_deleted`, erase the track's entry and clear any choice saved for that track.

**Job weight.** The host sets `JobView.weight` at creation, so dispatchers can read it without access to track class metadata.

<a id="eq-09-009"></a>
**EQ-09-009 Job weight** [A] to let search compete with a weight independent of track class (ADR-0087, ADR-0089, ADR-0093)

```math
w_J=
\begin{cases}
w_s & \text{SEARCH},\\
w_i & \text{INIT, CONFIRM or TRACK}.
\end{cases}
```

Here $`w_s`$ is `search.weight` and $`w_i`$ is `track_class.<class>.weight` for track $`i`$. See the [job fields](08_resource_management.md#mdl-rrm-job-v1) for their common range and default.

### 9.1.6 Decision kinds and decision overhead

Each adaptive L1 calls `report_decision(0)` once per revisit calculation, after choosing the interval and dwell count and before requesting the job. The host therefore counts the decision even if it refuses the request. No other built-in reports a decision, and none reports dispatch work.

| Plug-in | Decision kind | `<s>` in the keys below |
|---|---|---|
| [ALG-VKB-v1](#alg-vkb-v1) | `VKB-REVISIT` | `vkb` |
| [ALG-WB-v1](#alg-wb-v1) | `WB-REVISIT` | `wb` |
| [ALG-MWMR-v1](#alg-mwmr-v1) | `MWMR-REVISIT` | `mwmr` |

The cost of a decision is its declared worst-case execution time (WCET). [MDL-RRM-DECOVH-v1](08_resource_management.md#mdl-rrm-decovh-v1) defines when the host charges this cost and the required format of `wcet_basis`. By default (`ZERO`), the host charges no time and records an omitted cost as 0 µs.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.<s>.wcet_revisit_us` | — | Cost per decision | µs | `int64` | None; required if `MDL-RRM-DECOVH-v1 = HOLD-DECLARED` or `MDL-RRM-DECOVH-v1 = RESERVE-ONLY` | [0, 10000000] | Supply the duration to charge (ADR-0031) | [A] | `EXPERIMENT · experimental` |
| `alg.<s>.wcet_source` | — | Origin of the cost | — | `array<enum{MEASURED, PUBLISHED, DESIGN}>` | [MEASURED] | Length 1 | Distinguish a measurement from a published or design value (ADR-0031) | [A] | `EXPERIMENT · experimental` |
| `alg.<s>.wcet_basis` | — | Supporting detail | — | `array<string>` | [""] | Length 1 | Identify the basis for the declared duration (ADR-0031) | [A] | `EXPERIMENT · experimental` |

**Work per dispatch.** For $`N`$ eligible jobs and $`M`$ stored track entries, selection takes $`O(N)`$ time for host EDF and the built-in `KEY` policies, $`O(N\log(M+2))`$ for TB and MWMR, and $`O(N\log(N+1)+N\log(M+2))`$ for HPEDF, excluding host view lookups [D].

### 9.1.8 Common requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-001"></a>REQ-ALG-001 | Built-ins shall not read truth types or `TruthSidecar`. | Zero prohibited matches in the files scanned. | [test_sources.cpp](../../tests/unit/plugins_l1/test_sources.cpp) `[sources]` and [test_meta.cpp](../../tests/unit/plugins_l2/test_meta.cpp) `[policies_l2][meta]` cover eight plug-ins. |
| <a id="req-alg-002"></a>REQ-ALG-002 | Built-in decisions shall depend only on the input event sequence, resolved configuration and plug-in state. | Identical sequences of start times and job IDs on repeat. | [test_closed_loop.cpp](../../tests/unit/plugins_l2/test_closed_loop.cpp) `[policies_l2][loop]` checks four dispatchers. [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration]` compares result hashes in seven scenarios. |
| <a id="req-alg-003"></a>REQ-ALG-003 | Each built-in shall declare its [listed layers](#912-layers-and-combinations). Validation shall reject a missing L1 owner or conflicting owners. | Of 81 lists, accept 4 singletons and 30 ordered pairs. Reject 47 with `E-CFG` (`CFG_PLUGIN`). | [test_matrix.cpp](../../tests/unit/plugins_l2/test_matrix.cpp) `[policies_l2][tst][matrix]` uses four stand-ins. [test_s2.cpp](../../tests/unit/plugins_l1/test_s2.cpp) `[s2]` covers selected lists with their registrations. |
| <a id="req-alg-004"></a>REQ-ALG-004 | In `KEY` mode the host shall choose the minimum in [EQ-09-003](#eq-09-003). | For five jobs tied through release, the lowest ID wins. Both signs of zero tie. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[policies_l2][dm][wmdd][wedd][hpedf]` checks the ID order for the three keys. [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` checks signed zero. |
| <a id="req-alg-005"></a>REQ-ALG-005 | The run manifest shall identify initialized plug-ins, layers, variants, required permissions, decision costs and any admission release rule, with resolved model parameters in `models[].params`. | The sample record has one decision kind and no admission rule. Both decision arrays match the fixtures. | [test_models.cpp](../../tests/unit/manifest/test_models.cpp) `[manifest][models]` checks sample metadata. [test_tv_log_006.cpp](../../tests/unit/manifest/test_tv_log_006.cpp) `[manifest][TV-LOG-006]` compares two decision arrays and a nonempty admission rule. |

## 9.2 Default policy

<a id="alg-edf-v1"></a>
### ALG-EDF-v1 Static-period NP-EDF (plain EDF)

For each request, Static reads the period and dwell count from a fixed revisit table that the configuration supplies for each track class. As the estimated range changes, a track can move between bands in its class table.

In **Static+EDF**, the host pairs this request rule with the [non-preemptive EDF (NP-EDF) order](08_resource_management.md#eq-08-012) of [Jeffay et al. (1991)](C_references.md#jeffay1991nonpreemptive), sec. 4, p. 5 [P]. Changing L2 leaves the table lookup unchanged.

#### 9.2.1 Class and range-band tables

For each class, let $`m`$ be its number of bands. Band $`j`$ has lower edge $`e_j`$ in meters, period $`T_j`$ in µs and dwell count $`k_j`$. Use $`R`$ from `range_upd_m`, the slant range of the latest position estimate in the supplied track view.

<a id="eq-09-004"></a>
**EQ-09-004 Band selection** [A] to use the estimate available when requesting the job (ADR-0092)

```math
j(R)=\max\bigl(\{0\}\cup\{j:0\le j\lt m,\ e_j\le R\}\bigr),\qquad
T=T_{j(R)},\quad k=k_{j(R)}.
```

Scan the edges in array order, starting with band 0. Each edge at or below $`R`$ replaces the selection, so equality selects the band beginning at that edge. The last band has no upper limit. A negative range or NaN leaves band 0 selected.

**Calibration range.** Each [calibrated table](10_scenarios.md#1062-standard-presets) uses the far edge of the shortest dwell's [receive window](04_coordinates_earth.md#eq-04-037) as its last design point (about 135.9 km at 1 ms). Farther estimates still select the last band. Its period and count have no separate calibration at those ranges.

The table uses the last updated range. Independently, the host uses the [prediction at the later of the effective release and current time](08_resource_management.md#eq-08-001) to choose the dwell length. A job can therefore change cost without changing table bands.

#### 9.2.2 Procedure

1. At initialization, copy the arrays of edges, periods and counts for every class with `band_edges_m`. At admission, use `cls.id` to select the table and [EQ-09-004](#eq-09-004) to select the band. Save the class name and `k_decl` by track ID.
2. Request the first job by [EQ-09-001](#eq-09-001). Leave `latest_start_us` unset.
3. After a tracking look on a surviving track, use `view_after.range_upd_m`.
4. Reselect the band in the saved class table and request a `PERIODIC` job with `period_us = T`. Leave release, deadline and latest start unset. Encode the count against the saved declaration. Erase the entry on track deletion.

**Effect of changing bands.** The [periodic release rule](08_resource_management.md#mdl-rrm-overload-v1) determines the successor's requested release. The new band's period sets the time from that release to the deadline.

For example, take a class that declares two dwells. Use the following table with the default permissions, $`T_{min}=100{,}000`$ µs and the [`DEFER-MINREV` rule](08_resource_management.md#eq-08-015).

| Lower edge (m) | Period (µs) | Dwells |
|---|---|---|
| 0 | 400,000 | 1 |
| 60,000 | 200,000 | 2 |

Suppose the host admits the track immediately at 1,002,000 µs with $`s_{ref}=1{,}000{,}000`$ µs and $`R=60{,}000`$ m. Static requests two dwells (`k = 0`), a release at 1,200,000 µs and a deadline at 1,400,000 µs. The job starts at 1,350,000 µs. With two 1,000 µs dwells and zero switching time it finishes at 1,352,000 µs. If the updated range is then $`R=59{,}900`$ m, the next request uses one dwell (`k = 1`). Minimum spacing sets the release at 1,450,000 µs, so the new period gives a deadline of 1,850,000 µs [D].

#### 9.2.3 Parameters

Supply a table for each used class, including any class that inherits its track settings. The arrays must have equal lengths, with edges starting at zero and increasing strictly. The class declaration and every band count must fit $`k_{max}`$. Every band period must be at least 100,000 µs and at least `radar.min_set_interval_us`, even if no target reaches the band.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.edf.<class>.band_edges_m` | $`e_j`$ | Lower range edges | m | `array<float64>` | None; required | [0, inf); Length 1 to 16 | Partition the estimated range at request time (ADR-0092) | [A] | `EXPERIMENT` |
| `alg.edf.<class>.period_us` | $`T_j`$ | Period by band | µs | `array<int64>` | None; required | [100000, 10000000]; Length 1 to 16 | Hold request settings fixed when comparing dispatchers (ADR-9010) | [A] | `EXPERIMENT` |
| `alg.edf.<class>.k` | $`k_j`$ | Dwells by band | — | `array<int64>` | None; required | [1, 5]; Length 1 to 16 | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1 | [P] | `EXPERIMENT` |

**Record of ALG-EDF-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `STATIC` (default, only variant) uses [EQ-09-004](#eq-09-004). |
| Domain and errors | Configuration reports `E-CFG` for a band period below 100,000 µs (`CFG_REVISIT_MIN`), other out-of-range values or lengths (`CFG_RANGE`), a missing table (`CFG_REQUIRED`) or inconsistent [table settings](#923-parameters), including a period below the configured spacing (`CFG_CROSS_KEY`, X28). The [host](08_resource_management.md#822-creation-constraints) returns `ERR_OUT_OF_RANGE` for a periodic request below $`T_{min}`$. |
| Code | [edf.cpp](../../src/plugins/edf/edf.cpp) |
| Tests | [TV-ALG-001](#tv-alg-001), [TST-ALG-006](#tst-alg-006) |
| Sources | [Jeffay et al. (1991)](C_references.md#jeffay1991nonpreemptive), sec. 4, pp. 5–6, theorem 4.3, for host dispatch. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-006"></a>REQ-ALG-006 | [ALG-EDF-v1](#alg-edf-v1) shall use [EQ-09-004](#eq-09-004) for period and dwell count, [EQ-09-001](#eq-09-001) for the first window and [the periodic release rule](08_resource_management.md#mdl-rrm-overload-v1) for periodic successors. | Six band choices and five sets of release, deadline, start, end (µs) and dwell count agree exactly. When blocked until 600,000 µs, the first look starts 100,000 µs after its deadline and the successor is released at 700,000 µs. | [test_edf.cpp](../../tests/unit/rrm/test_edf.cpp) `[TST-ALG-006]` and `[edf]` |

## 9.3 Weighted-key policies

Both dispatchers start the job with the smallest key. **Weighted modified due date (WMDD)** divides the larger of execution time and time remaining by the job's weight. **Weighted earliest due date (WEDD)** divides the remaining time by weight until the deadline. Its default rule for overdue jobs multiplies the negative time by weight, favoring the heavier of two equally overdue jobs. At the default weights of 1.0, WEDD gives EDF order.

### 9.3.1 Source definitions and adaptations

[Kanet and Li (2004)](C_references.md#kanet2004weighted), sec. 3, pp. 263–264, divide the larger of processing time and remaining time by weight and choose the smallest result for WMDD [P]. In sec. 4, pp. 264–265, their WEDD divides the absolute due date by weight. They call the version using remaining time *weighted remaining allowance* (WRA) [P].

[Jeong et al. (2023)](C_references.md#jeong2023beam), sec. III-B, eq. (9), use WMDD for radar beams with threat as weight. Their eqs. (10) and (17) relate the next deadline to completion [P].

PHAROS uses each job's [weight](#eq-09-009) and deadline, so either dispatcher can serve the same L1 requests. Its WEDD uses WRA with [sign-aware weighting](#eq-09-008) for overdue jobs.

### 9.3.2 Keys

<a id="eq-09-005"></a>
**EQ-09-005 WMDD key, [Kanet and Li (2004)](C_references.md#kanet2004weighted), p. 264, and [Jeong et al. (2023)](C_references.md#jeong2023beam), eq. (9)** [P] + [A] to count all beam time as processing time (ADR-0094)

```math
\kappa_0(J,t)=\frac{\max(C_J,d_J-t)}{w_J}.
```

When the job can no longer finish by its deadline, its key stays at $`C_J/w_J`$. A late job therefore still has a positive key.

<a id="eq-09-006"></a>
**EQ-09-006 WEDD key, WRA form from [Kanet and Li (2004)](C_references.md#kanet2004weighted), p. 265** [P] + [A] to make the order independent of the time origin (ADR-0094)

```math
x=d_J-t,\qquad \kappa_0(J,t)=g(x,w_J).
```

<a id="eq-09-008"></a>
**EQ-09-008 Sign-aware weighting** [A] to favor the heavier of two equally overdue jobs (ADR-0094)

```math
g(x,w)=
\begin{cases}
xw & \text{SIGN-AWARE and }x\lt 0,\\
x/w & \text{otherwise}.
\end{cases}
```

With the default `SIGN-AWARE`, increasing the weight lowers the key for any fixed nonzero $`x`$ in real arithmetic. Experimental `PLAIN` divides for either sign, so the same increase raises a negative key toward zero. At $`x=0`$ both give zero. Rounding can tie distinct real values, in which case [EQ-09-003](#eq-09-003) decides [D].

For example, at $`t=500{,}000`$ µs take the following three eligible jobs, all released at 300,000 µs. Times and keys are in µs [D].

| ID | $`d_J`$ | $`C_J`$ | $`w_J`$ | WMDD | WEDD, `SIGN-AWARE` | WEDD, `PLAIN` |
|---|---|---|---|---|---|---|
| 1 | 496,000 | 1,000 | 1 | 1,000 | −4,000 | −4,000 |
| 2 | 498,000 | 4,000 | 4 | 1,000 | −8,000 | −500 |
| 3 | 502,000 | 1,000 | 4 | 500 | 500 | 500 |

WMDD chooses job 3, default WEDD chooses job 2 and `PLAIN` chooses job 1. If only jobs 1 and 2 compete under WMDD, job 1 wins on deadline.

### 9.3.3 Combining with L1

The tracking jobs that L1 requests affect the order through their deadlines and, for WMDD, their execution times. For equal counts, the [radar's choice of dwell length](06_radar_sensor_model.md#eq-06-092) can still give different costs. Dispatchers read `exec_us` from the job. The following comparisons with EDF assume finite keys. Each condition on weights or execution times must hold for **every eligible job**, including scheduled search.

- With equal weights, either WEDD key is nondecreasing in deadline. Equal keys fall back to EDF, so the complete order is EDF [D].
- With equal weights and equal execution times the same argument applies to WMDD. If only the weights agree, WMDD can reverse the EDF order of $`A`$ then $`B`$ when $`C_A>\max(C_B,d_B-t)`$ and the computed keys remain distinct. This holds even at equal deadlines [D].

### 9.3.4 Variants

The registry name `PERIODIC` covers both release modes. WMDD and WEDD rank `EXPLICIT` jobs, including requests from VKB and WB, by the same keys.

### 9.3.5 Procedure and complexity

For the weighted key (`WKEY`), subtract $`t`$ from $`d_J`$ in signed 64-bit µs. For WMDD take the maximum in integers, then convert it to binary64 and divide once. For WEDD convert the difference to binary64 and multiply or divide once according to [EQ-09-008](#eq-09-008). Return the result in µs as the first key component.

### 9.3.6 Parameters

Only WEDD takes a parameter, which selects the rule for negative values.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.wedd.negative` | — | Weighting after the deadline | — | `enum{SIGN-AWARE, PLAIN}` | SIGN-AWARE | — | Preserve weight preference past the deadline (ADR-0094) | [A] | `EXPERIMENT` |

<a id="alg-wmdd-v1"></a>
### ALG-WMDD-v1 Weighted modified due-date key

WMDD starts the job with the smallest $`\max(C_J,d_J-t)/w_J`$ ([EQ-09-005](#eq-09-005)). It applies the rule of [Kanet and Li (2004)](C_references.md#kanet2004weighted), sec. 3, p. 264, to beam time and scenario weights. [Section 9.3.2](#932-keys) compares the two weighted rules on three jobs.

**Record of ALG-WMDD-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `PERIODIC` (default, only variant) uses [EQ-09-005](#eq-09-005). |
| Domain and errors | Positive weight. A nonfinite quotient gives `E-NUM` (`NONFINITE`). |
| Code | [wmdd.cpp](../../src/plugins/wmdd/wmdd.cpp) |
| Tests | [TV-ALG-002](#tv-alg-002), [TST-ALG-007](#tst-alg-007) |
| Sources | [Kanet and Li (2004)](C_references.md#kanet2004weighted), sec. 3, pp. 263–264. [Jeong et al. (2023)](C_references.md#jeong2023beam), sec. III-B, eq. (9). |

<a id="alg-wedd-v1"></a>
### ALG-WEDD-v1 Weighted due-date key

WEDD starts the job with the smallest weighted time to its deadline ([EQ-09-006](#eq-09-006)). It follows the remaining-allowance rule of [Kanet and Li (2004)](C_references.md#kanet2004weighted), sec. 4, p. 265, with a [PHAROS rule for overdue jobs](#eq-09-008).

**Record of ALG-WEDD-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `PERIODIC` (default, only variant) uses [EQ-09-006](#eq-09-006) and [EQ-09-008](#eq-09-008). |
| Domain and errors | Positive weight. A nonfinite key gives `E-NUM` (`NONFINITE`). |
| Deviations | PRM-901 uses the remaining allowance. PRM-902 introduces the sign rule for overdue jobs. |
| Code | [wedd.cpp](../../src/plugins/wedd/wedd.cpp) |
| Tests | [TV-ALG-002](#tv-alg-002), [TST-ALG-007](#tst-alg-007) |
| Sources | [Kanet and Li (2004)](C_references.md#kanet2004weighted), sec. 4, pp. 264–265. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-007"></a>REQ-ALG-007 | [ALG-WMDD-v1](#alg-wmdd-v1) and [ALG-WEDD-v1](#alg-wedd-v1) shall order jobs using [EQ-09-005](#eq-09-005), [EQ-09-006](#eq-09-006) and [EQ-09-008](#eq-09-008). | Four primary keys per rule and mode within relative `1e-15`, second components zero and all three orders exact. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[TST-ALG-007]` |

## 9.3a Fixed priority by relative deadline

<a id="alg-dm-v1"></a>
### ALG-DM-v1 Non-preemptive deadline-monotonic fixed-priority key

Deadline-monotonic dispatch (DM) applies the priority rule of [Leung and Whitehead (1982)](C_references.md#leung1982complexity), p. 240, to the time from **requested release** to deadline. It prefers shorter intervals, which clamping leaves unchanged.

### 9.3a.1 Mapping from the source

[Leung and Whitehead (1982)](C_references.md#leung1982complexity), pp. 237–238 and 240, assign each periodic task a fixed priority, with shorter relative deadlines taking precedence. Their tasks permit preemption and equal deadlines permit arbitrary ties. When each relative deadline equals its period, the assignment is rate monotonic [P].

PHAROS runs each look to completion and assigns priority per job [A] because the interval can change between looks (ADR-9021). For example, crossing a band boundary can change the next Static job's priority. The source's optimality result for synchronous tasks on one processor (p. 241, theorem 2.4) assumes preemption (p. 238) [P], so it gives no optimality guarantee here.

### 9.3a.2 Key

<a id="eq-09-060"></a>
**EQ-09-060 Relative-deadline key, inverse-deadline assignment from [Leung and Whitehead (1982)](C_references.md#leung1982complexity), p. 240** [P] + [A] to preserve the requested allowance through clamping (ADR-9021)

```math
D_J=d_J-r^{req}_J,\qquad
(\kappa_0,\kappa_1)=(\mathrm{binary64}(D_J),0).
```

Subtract in signed 64-bit µs and convert once. The conversion is exact for integer magnitudes through $`2^{53}`$ µs. The key is independent of dispatch time, and [EQ-09-003](#eq-09-003) breaks ties in EDF order.

### 9.3a.3 Properties

A periodic job initially has $`D_J=T`$. An [edit to a pending job](08_resource_management.md#alg-8-17) can change $`D_J`$ while leaving `period_us` unchanged. For `INIT` and `CONFIRM`, DM sees the host's acquisition allowance ([EQ-08-030](08_resource_management.md#eq-08-030)). For `SEARCH` it sees the search relative deadline ([EQ-08-024](08_resource_management.md#eq-08-024)).

For example, at 900,000 µs consider two eligible jobs with $`(r^{req},r,d)`$ in µs. Job 1 has (500,000, 500,000, 950,000) and job 2 has (600,000, 750,000, 1,000,000). EDF selects job 1. DM compares 450,000 with 400,000 and selects job 2. The 150,000 µs clamp on job 2 does not enter its key [D].

When all eligible jobs have the same $`D_J`$, the EDF tie rule alone decides [D].

### 9.3a.4 Procedure and parameters

Read `deadline_us` and `release_req_us` from each eligible job and return [EQ-09-060](#eq-09-060). DM has no parameters and keeps no scheduling state.

**Record of ALG-DM-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `INVERSE-DEADLINE` (default, only variant) uses [EQ-09-060](#eq-09-060). |
| Deviations | PRM-928 uses non-preemptive execution. PRM-929 assigns priority per job. |
| Code | [dm.cpp](../../src/plugins/dm/dm.cpp) |
| Tests | [TV-ALG-020](#tv-alg-020), [TST-ALG-020](#tst-alg-020) |
| Sources | [Leung and Whitehead (1982)](C_references.md#leung1982complexity), pp. 237–238 and 240–241, theorem 2.4. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-026"></a>REQ-ALG-026 | [ALG-DM-v1](#alg-dm-v1) shall order eligible jobs by [EQ-09-060](#eq-09-060). | Exact keys for eight jobs at both test times, exact order and exact choice in the two-job case. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[TST-ALG-020]` |

## 9.4 Overview of built-in comparisons

The campaign [`EXP-ALG-LADDER-PAPER`](../../campaigns/exp_alg_ladder_paper.toml) compares six [combinations](#912-layers-and-combinations) as the number of targets grows. Static+EDF, Static+WMDD, Static+TB and Static+HPEDF use the same revisit table in the campaign file, so only dispatch differs. VKB+EDF and WB+EDF change the request rule, so the deadlines themselves can differ. The [policy guide](../policy_guide.md#read-the-denominators-with-the-metrics) explains which results can be compared.

## 9.5 QoS-based resource allocation

<a id="alg-qram-v1"></a>
### 9.5.3 Operating points, error, and utility

This section covered Q-RAM (`ALG-QRAM-v1`, EQ-09-030–EQ-09-038 and EQ-09-040–EQ-09-044) and has no public text.

## 9.6 Revisit timing from the predicted error ellipse

<a id="alg-vkb-v1"></a>
### ALG-VKB-v1 van Keuk–Blackman revisit rule and SNR control

Following [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), p. 188, VKB chooses when to look again by predicting how much of the beam the track's angular uncertainty will occupy. It can also choose a dwell count to reach a target signal-to-noise ratio (SNR).

### 9.6.1 Recorded source facts

In source eq. (10), p. 188, the major axis of the predicted error ellipse in [array-face direction cosines](04_coordinates_earth.md#eq-04-014) $`u,v`$ equals $`V_0 B`$. Here $`B`$ is a half-beamwidth (p. 187, below eq. (1)) and $`V_0`$ is the desired track sharpness. If the error already exceeds this limit, the shortest interval applies [P].

The source considers revisit time, sharpness, energy and detection threshold jointly (pp. 186 and 191). It gives a minimum delay of 100 ms (p. 191) and recommends $`V_0=0.3`$ and about 18 dB for simulation (pp. 192–193) [P].

PHAROS takes sharpness as a parameter and chooses only the interval and, optionally, the dwell count. It measures the ellipse in bearing and elevation and bounds the interval by two configured limits. The [analytical variant](#963-analytic-variant) uses a planned SNR with a fallback value.

### 9.6.2 `COVARIANCE` variant

The default variant expresses predicted angular uncertainty in half-beamwidths and compares it with $`V_0`$. At a trial time $`t`$, take the bearing and elevation block of `predict_pos_cov(id, t).s_rbe` in rad², without measurement noise ([CH07 7.13.3](07_tracker_track_management.md#7133-planning-functions)). Index the range, bearing and elevation rows from zero.

<a id="eq-09-045"></a>
**EQ-09-045 Normalized major axis** [D] from source eq. (10) with a one-standard-deviation radius [A] to measure uncertainty in units of the local beam

```math
\begin{aligned}
a&=\frac{S_{11}}{B_b B_b},\quad
c=\frac{S_{22}}{B_e B_e},\quad b=\frac{S_{12}}{B_b B_e},\\
\zeta(t)&=\sqrt{0.5\left(a+c+\sqrt{(a-c)(a-c)+4b\,b}\right)} .
\end{aligned}
```

Here $`S`$ is `s_rbe`. The outer square root converts the larger eigenvalue to a standard deviation. To obtain $`B_b`$ and $`B_e`$, halve the one-way [full widths](06_radar_sensor_model.md#eq-06-027) that `beamwidth_rad(axis, false, angle)` returns in radians. Use axis 0 with the predicted `b_rad` for bearing and axis 1 with `e_rad` minus `face_tilt_rad()` for elevation. Clip each angle to ±60° in radians before the call. If either half-width is not greater than zero, $`\zeta`$ is NaN.

**Interval search shared with WB.** Both policies seek the longest interval within the uncertainty limit. Let $`L,H`$ be the policy's `t_min_us` and `t_max_us`. The predicate $`g(x)`$ is true if an interval of $`x`$ µs violates the limit.

Compute $`t=s_{ref}+x`$ with `time_add`. For a valid time, ask the tracker for the position covariance at $`t`$. The interacting multiple model (IMM) prediction starts from the latest posterior estimate and uses zero elapsed time if $`t`$ precedes it. VKB tests $`\zeta(t)>V_0`$ and WB tests [EQ-09-051](#eq-09-051). Count an invalid time, a status other than `OK` or a nonfinite error measure as a violation [A] because the limit cannot be checked. Exceptions propagate to the host.

<a id="eq-09-046"></a>
**EQ-09-046 Revisit interval** [D] from [EQ-03-041](03_execution_semantics.md#eq-03-041) with endpoint limits [A] to keep every request within the configured interval range

```math
T=\begin{cases}
L & g(L),\\
H & \neg g(L)\ \text{and}\ \neg g(H),\\
h-1 & \text{otherwise}.
\end{cases}
```

Call `int_bisect` once on $`[L,H]`$ ([EQ-03-041](03_execution_semantics.md#eq-03-041)). In the third case it returns a violating interval $`h`$. If violations persist once they begin, $`h-1`$ is the longest passing interval. Otherwise the search still terminates but can skip later passing intervals [D].

For example, suppose both one-way full widths at broadside are 0.04 rad, with bearing 0°, elevation 15° and face tilt 15°. Let the angular block have diagonal entries 0.000016 and off-diagonal entries 0.000012 rad². Then $`a=c=0.04`$, $`b=0.03`$ and $`\zeta=\sqrt{0.07}\approx0.265`$, which passes at $`V_0=0.3`$ [D].

Take $`s_{ref}=0`$ and search from 100,000 to 100,004 µs. Let every prediction succeed with those angles and widths. Keep that covariance through 100,002 µs, then raise both diagonal entries to 0.000032 rad². Now $`\zeta=\sqrt{0.11}`$ fails. After the endpoints, the search tests 100,002 and 100,003 and returns 100,002 µs [D].

### 9.6.3 `ANALYTIC` variant

The experimental `ANALYTIC` variant estimates the interval in seconds from the track's estimated range and angular measurement error. Because the next release is still unknown, call `expected_snr_db` at $`s_{ref}`$ with the track ID, `waveform_decl` and `k_decl` [A]. Use `snrk_db` for an `OK` plan with a finite value and `alg.vkb.sn0_db` otherwise, including `NO_ESTIMATE`.

Convert this value $`y`$ in dB to $`SN_0=10^{y/10}`$. Take $`B`$ as half the one-way bearing width at zero angle, in radians. Require the updated range $`R`$ (`range_upd_m`, m) to satisfy $`R>0`$.

<a id="eq-09-048"></a>
**EQ-09-048 Angular measurement error, [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), p. 191, eq. (21)** [P]

```math
\widehat{SNRT}=\frac{SN_0-\ln P_F}{1+2V_0^2},
\qquad \sigma=\frac{B}{\sqrt{\widehat{SNRT}}}.
```

Here $`P_F`$ is the radar's false-alarm probability, $`\widehat{SNRT}`$ the estimated post-detection SNR and $`\sigma`$ the angular standard deviation in radians.

<a id="eq-09-047"></a>
**EQ-09-047 Analytical interval, source eq. (19), p. 191** [P]

```math
U=\frac{BV_0}{\sigma},\qquad
T_A=\frac{0.4\,(R\sigma\sqrt{\Theta}/\Sigma)^{0.4}\,U^{2.4}}{1+0.5\,U^2}.
```

Here $`U`$ expresses the permitted radius in standard deviations. The acceleration process has standard deviation $`\Sigma`$ and correlation time $`\Theta`$ (source eq. (9)).

Evaluate the two powers in the numerator with `pow` and set $`x=10^6 T_A`$. Reject NaN, then return $`H`$ if $`x\ge H`$ or $`L`$ if $`x\le L`$. For an interior value use `llround` (nearest integer, ties away from zero) and clamp to $`[L,H]`$.

For example, let the plan return `OK` and 14 dB, with $`R=40{,}000`$ m, $`B=0.02`$ rad, $`P_F=10^{-6}`$, $`V_0=0.2`$, $`\Sigma=8`$ m/s² and $`\Theta=20`$ s. Then $`\widehat{SNRT}\approx36.05035`$, $`\sigma\approx0.003331`$ rad and $`U\approx1.20084`$. With the default limits, $`T_A\approx2.02238953`$ s gives 2,022,390 µs [D].

### 9.6.4 SNR control, `K-SELECT`

With `OFF`, keep $`k^{decl}`$. With experimental [`K-SELECT`](#913-shared-world-rules), first choose $`T`$, then call `expected_snr_db` for the declared waveform and **one** dwell at $`s_{ref}+T`$, before any admission adjustment. Keep $`k^{decl}`$ unless the status is `OK` and `snr1_db` is finite.

<a id="eq-09-049"></a>
**EQ-09-049 Dwell count** [A] to control energy in whole dwells at the target SNR [P] of [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 192–193

```math
k^*=\min\left(\{k_{max}\}\cup
 \{k\in\{1,\ldots,k_{max}\}\mid y_1+10\log_{10}k\ge y_0\}\right).
```

Scan upward from one, stopping at the first success. Here $`y_1`$ is `snr1_db`, $`y_0`$ is `alg.vkb.sn0_db` and $`k_{max}`$ is `max_dwells_per_look()`. If no count reaches the target, use that maximum. For example, with a valid 14 dB plan, an 18 dB target and a maximum of five, two dwells give 17.0103 dB and three give 18.7712 dB, so the selected count is three [D].

### 9.6.5 Procedure and parameters

Using the [L1 reference time](#914-l1-request-rules), choose the interval, then the dwell count. [Report the decision](#916-decision-kinds-and-decision-overhead) and submit the request without repeating either calculation if the first window shifts.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.vkb.v0` | $`V_0`$ | Track sharpness | — | `float64` | 0.3 | (0, 2] | [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 191–193 | [P] | `EXPERIMENT` |
| `alg.vkb.t_min_us` | $`L`$ | Minimum interval | µs | `int64` | 100000 | [100000, 10000000] | [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), p. 191 | [P] | `EXPERIMENT` |
| `alg.vkb.t_max_us` | $`H`$ | Maximum interval | µs | `int64` | 4000000 | [100000, 60000000] | Bound the prediction horizon (ADR-0098) | [A] | `EXPERIMENT` |
| `alg.vkb.snr_control` | — | Count rule | — | `enum{OFF, K-SELECT}` | OFF | — | Keep the declared energy by default (ADR-0098) | [A] | `EXPERIMENT` |
| `alg.vkb.sn0_db` | $`y_0`$ | Target and analytical fallback | dB | `float64` | 18.0 | [0, 40] | [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 192–193 | [P] | `EXPERIMENT · experimental` |
| `alg.vkb.analytic.sigma_mps2` | $`\Sigma`$ | Acceleration standard deviation | m/s² | `float64` | None; required if `ALG-VKB-v1 = ANALYTIC` | (0, 1000] | Use one user-supplied value for all tracks | [A] | `EXPERIMENT · experimental` |
| `alg.vkb.analytic.theta_s` | $`\Theta`$ | Acceleration correlation time | s | `float64` | None; required if `ALG-VKB-v1 = ANALYTIC` | (0, 1000] | Use one user-supplied value for all tracks | [A] | `EXPERIMENT · experimental` |

**Record of ALG-VKB-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `COVARIANCE` (default) uses [EQ-09-045](#eq-09-045). `ANALYTIC` (experimental) uses [EQ-09-047](#eq-09-047). |
| Domain and errors | Reversed limits give `E-CFG` (`CFG_CROSS_KEY`) and missing analytical inputs give `E-CFG` (`CFG_REQUIRED`). In `ANALYTIC`, an estimated range that fails $`R>0`$ or a NaN interval throws `domain_error`, giving `E-PLG` (`PLUGIN_EXCEPTION`). |
| Numerical method | N7 for `COVARIANCE`, as in [EQ-09-046](#eq-09-046). |
| Deviations | PRM-918 uses bearing and elevation in place of direction cosines. PRM-919 caps the interval. PRM-920 uses a planned or fallback SNR. |
| Code | [vkb.cpp](../../src/plugins/vkb/vkb.cpp) |
| Tests | [TV-ALG-008](#tv-alg-008), [TV-ALG-009](#tv-alg-009), [TV-ALG-018](#tv-alg-018), [TST-ALG-013](#tst-alg-013) |
| Sources | [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 186–193, eqs. (1), (9), (10), (19) and (21). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-018"></a>REQ-ALG-018 | [ALG-VKB-v1](#alg-vkb-v1) shall choose the interval by [EQ-09-045](#eq-09-045) and [EQ-09-046](#eq-09-046) or by [EQ-09-048](#eq-09-048) and [EQ-09-047](#eq-09-047), and apply [EQ-09-049](#eq-09-049) for a usable one-dwell plan under `K-SELECT`. | Exact µs for the three [TV-ALG-009](#tv-alg-009) cases and four [TV-ALG-008](#tv-alg-008) rows, with the numerical tolerances in [9.12.1](#9121-test-vectors). Exact counts for six [TV-ALG-018](#tv-alg-018) cases. | [test_vkb.cpp](../../tests/unit/plugins_l1/test_vkb.cpp) `[vkb][tv]` |

## 9.7 Revisit timing from predicted covariance trace

<a id="alg-wb-v1"></a>
### ALG-WB-v1 Watson–Blair IMM revisit rule

Following [Watson and Blair (1994)](C_references.md#watson1994tracking), sec. 4, WB compares predicted position uncertainty with a limit set by the last measurement. Its measure is the trace of the position covariance, the sum of the three position variances, so uncertainty along the line of sight also affects the interval.

### 9.7.1 Criterion

Source eqs. (4.1)–(4.7) seek a sampling interval at which the predicted position trace equals a multiple of the measurement trace, subject to interval limits [P]. WB fixes that threshold before the [interval search](#eq-09-046). See [9.7.3](#973-differences-from-the-source) for how the prediction differs.

<a id="eq-09-052"></a>
**EQ-09-052 Variance reduction factor** [P] source sec. 7.2, p. 164, with equality assigned to the base case [A] to adjust only below the threshold

```math
\lambda=\begin{cases}
\lambda_{adj}&\text{CV-ADJUSTED and }\mu_{CV}\lt\pi_{CV},\\
\lambda_0&\text{otherwise}.
\end{cases}
```

`CONSTANT` returns the base factor $`\lambda_0`$ immediately. For `CV-ADJUSTED`, use $`\lambda_{adj}`$ only when the posterior probability $`\mu_{CV}`$ of the constant-velocity mode falls below $`\pi_{CV}`$. Read `mu` at the last `CV` match among the first $`\min(\texttt{n\_modes},3)`$ entries of `mode_names`. With no match, $`\mu_{CV}`$ is NaN and the base factor applies.

<a id="eq-09-050"></a>
**EQ-09-050 Threshold in m²** [D] from source eqs. (4.5)–(4.7), p. 162

```math
H_P=\lambda\,\mathrm{Tr}(\mathbf R_q)
   =\lambda\left(\sigma_R^2+R^2(\sigma_B^2+\sigma_E^2)\right).
```

Here $`\mathbf R_q`$ is the approximate Cartesian measurement covariance. $`R`$ is measured range in meters, $`\sigma_R`$ its standard deviation in meters and $`\sigma_B,\sigma_E`$ the reported bearing and elevation standard deviations in radians. Apply $`\lambda`$ once, on the threshold side as in source eq. (4.5), even though eq. (4.7) also prints it in the measurement trace.

<a id="eq-09-051"></a>
**EQ-09-051 Interval violation** [D] from source eqs. (4.1)–(4.3)

```math
g(x)=\left[\mathrm{Tr}\left(\mathbf P_{pos}(s_{ref}+x)\right)>H_P\right].
```

For a successful prediction, add the diagonal entries of `p_cov_m2`, the combined position covariance $`\mathbf P_{pos}`$ in m², in east, north, up order. The [shared search](#eq-09-046) handles invalid times, failed predictions and nonfinite traces. A finite trace equal to the threshold passes.

### 9.7.2 Measurement covariance $`\mathbf R_q`$

WB uses `TrackView.meas_last` ([CH07 7.13.5](07_tracker_track_management.md#7135-track_viewhpp-declarations)), the last measurement of range, bearing and elevation that a look on this track supplied to the tracker. Its fields `range_m`, `sigma_r_m`, `sigma_b_rad` and `sigma_e_rad` supply $`R,\sigma_R,\sigma_B,\sigma_E`$ in [EQ-09-050](#eq-09-050). The record can come from an `INIT` or `CONFIRM` look. A missed detection or an [opportunistic update](../model_guide.md#37-association-and-update) from another track's look leaves it unchanged.

During acquisition or an ordinary IMM update, the tracker records the first detection it uses for all three coordinates in that look. A detection with a [monopulse warning](06_radar_sensor_model.md#eq-06-052) (`domain_warn`) can supply at most a range in an ordinary update. For `IPDA-PDA`, the representative is the gated detection with the smallest [gate statistic](../model_guide.md#37-association-and-update) `d2_g`, first in bin order on a tie. It replaces the record only if it carries no warning.

### 9.7.3 Differences from the source

PHAROS keeps the approximation in [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 162, eq. (4.6) [P]. For local horizontal bearing the [inverse Jacobian](04_coordinates_earth.md#eq-04-032) would multiply $`\sigma_B^2`$ by $`\cos^2 E`$ at elevation $`E`$. Omitting that factor raises the threshold away from the horizon when bearing uncertainty contributes. For equal angular standard deviations, as the angular terms dominate, the ratio of the retained trace to the local geometric trace approaches $`2/(1+\cos^2 E)`$, or 1.6 at 60° [D].

The source uses current mode probabilities in eq. (4.4), an eighth-degree polynomial and Newton's method in eqs. (4.8)–(4.11), and a 40 Hz grid in sec. 7.2 [P]. WB searches at 1 µs resolution using the tracker's predicted mode probabilities and combined covariance at each trial time ([CH07 EQ-07-027](07_tracker_track_management.md#eq-07-027)).

### 9.7.4 Procedure and parameters

Check that the supplied view has a measurement record before choosing the factor by [EQ-09-052](#eq-09-052) and computing the threshold by [EQ-09-050](#eq-09-050). Run [EQ-09-046](#eq-09-046) with [EQ-09-051](#eq-09-051), keep the declared dwell count and follow the [adaptive request rule](#914-l1-request-rules).

For example, let $`R=10{,}000`$ m, $`\sigma_R=10`$ m and $`\sigma_B=\sigma_E=0.001`$ rad. Choose `CV-ADJUSTED` with $`\mu_{CV}=0.3`$ and otherwise default parameters. The trace is 300 m², so $`\lambda=0.5`$ gives a threshold of 150 m². Let $`s_{ref}=0`$ and suppose every prediction succeeds and the diagonal in m² at interval $`x`$ µs is $`(50,50,x/20{,}000)`$. Equality at 1,000,000 µs passes and the next microsecond fails, giving $`T=1{,}000{,}000`$ µs [D].

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.wb.lambda` | $`\lambda_0`$ | Base factor | — | `float64` | 1.0 | (0, 100] | [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 164 | [P] | `EXPERIMENT` |
| `alg.wb.lambda_rule` | — | Factor rule | — | `enum{CONSTANT, CV-ADJUSTED}` | CONSTANT | — | [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 164 | [P] | `EXPERIMENT` |
| `alg.wb.lambda_adj` | $`\lambda_{adj}`$ | Adjusted factor | — | `float64` | 0.5 | (0, 100] | [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 164 | [P] | `EXPERIMENT` |
| `alg.wb.cv_prob_threshold` | $`\pi_{CV}`$ | CV probability threshold | — | `float64` | 0.5 | (0, 1) | [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 164 | [P] | `EXPERIMENT` |
| `alg.wb.t_min_us` | $`L`$ | Minimum interval | µs | `int64` | 100000 | [100000, 10000000] | [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 164 | [P] | `EXPERIMENT` |
| `alg.wb.t_max_us` | $`H`$ | Maximum interval | µs | `int64` | 4000000 | [100000, 60000000] | [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 164 | [P] | `EXPERIMENT` |

**Record of ALG-WB-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `IMM-TRACE` (default, only variant) uses [EQ-09-051](#eq-09-051). |
| Domain and errors | Reversed bounds give `E-CFG` (`CFG_CROSS_KEY`). An absent `meas_last` throws `logic_error` before a decision is reported, giving `E-PLG` (`PLUGIN_EXCEPTION`). |
| Numerical method | N7, [EQ-09-046](#eq-09-046). |
| Deviations | PRM-008 resolves the placement of the factor. PRM-921 uses the tracker's measurement record and prediction. |
| Code | [wb.cpp](../../src/plugins/wb/wb.cpp) |
| Tests | [TV-ALG-010](#tv-alg-010), [TST-ALG-014](#tst-alg-014) |
| Sources | [Watson and Blair (1994)](C_references.md#watson1994tracking), sec. 4, eqs. (4.1)–(4.11), and sec. 7.2, p. 164. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-019"></a>REQ-ALG-019 | [ALG-WB-v1](#alg-wb-v1) shall compute [EQ-09-050](#eq-09-050)–[EQ-09-052](#eq-09-052) and select the interval by [EQ-09-046](#eq-09-046). | [TV-ALG-010](#tv-alg-010) thresholds within $`10^{-12}`$ relative and exact intervals in µs for factors 1 and 0.5, including the probability boundary. | [test_wb.cpp](../../tests/unit/plugins_l1/test_wb.cpp) `[wb][tv]` |

## 9.8 Time-balance scheduler

<a id="alg-tb-v1"></a>
### ALG-TB-v1 Time-balance selection rule

TB follows the time-balance rule of [Çayır and Candan (2018)](C_references.md#cayir2018performance), sec. II-A. Within the highest eligible priority level it starts the job furthest past its due time or, if none is past due, the one due soonest.

### 9.8.1 Source rules

A job's *time balance* measures how far it is past due. In the source, the balance starts negative, grows by a chosen increment for waiting tasks and falls by the revisit interval for the scheduled task. If several tasks at the highest level are overdue, the source uses first-come, first-served [P].

In PHAROS the balance grows with elapsed time. TB compares balances even for overdue jobs, using release order only for equal due times within a level. A track carries its due time from job to job, so a delayed start need not shift its future due times.

### 9.8.2 Definition

<a id="eq-09-053"></a>
**EQ-09-053 Time balance** [A] to measure waiting directly in elapsed time (ADR-0099)

```math
t_{TB}(J,t)=t-\tau(J).
```

Here $`t`$ is the dispatch time. For a `TRACK` job, $`\tau(J)`$ is its track's stored due time $`\tau_i`$. Every other job uses its own release $`r_J`$.

<a id="eq-09-054"></a>
**EQ-09-054 Due-time sequence** [A] to retain the accumulated delay across jobs (ADR-0099)

```math
\begin{aligned}
\tau_i&\gets r_J &&\text{on first sight of track }i,\\
\tau_i&\gets \tau_q+\Delta_J &&\text{for a job }J\text{ after look }q\text{ has started,}\\
\Delta_J&=\begin{cases}
d_q-r^{req}_q & \text{if }J\text{ is }\mathtt{PERIODIC},\\
d_J-r^{req}_J & \text{if }J\text{ is }\mathtt{EXPLICIT}.
\end{cases}
\end{aligned}
```

In this section a look of a track means a started `TRACK` job. `INIT` and `CONFIRM` looks do not count. Look $`q`$ is the last such look of the track and $`\tau_q`$ its due time. The increment $`\Delta_J`$ is the revisit interval from that look to $`J`$, for which TB takes a relative deadline. Without delays a `PERIODIC` successor is released at the deadline of look $`q`$, so the interval is that of look $`q`$. An [adaptive policy](#eq-09-002) chooses the interval after look $`q`$ and requests the next look for the start of that look plus the interval, with a deadline one interval later. The interval is then that of $`J`$. Behind VKB or WB the due time therefore advances by the interval chosen after look $`q`$, not by the one chosen before it.

TB knows the interval of an explicit request only from its deadline, so place it behind a policy whose deadlines lie one interval after the release. With earlier deadlines, the due times of a track fall further behind its releases with every look, which puts older tracks first. With later deadlines they run ahead, which puts newer tracks first.

Follow the [start accounting procedure](#915-l2-key-rules), including initialization for tracks whose jobs lose the first selection. Until a look of the track has started, its due time stays the release at first sight. On the call after a start, save $`\tau_q`$ and $`d_q-r^{req}_q`$. Compute the due time with `time_add` at every selection in which the track has an eligible job, so that it follows an explicit job that the policy moves or replaces. Keep $`\tau_q`$ if the sum leaves the [time range](03_execution_semantics.md#inf-time-v1). A clamp that delays the effective release leaves the increment unchanged, even when the job is released after its deadline.

<a id="eq-09-055"></a>
**EQ-09-055 Selection key** [D] from [EQ-09-053](#eq-09-053) with release and ID [A] to break ties consistently

```math
J^*=\underset{J\in\mathcal E(t)}{\arg\min}\,
(-\ell(J),\tau(J),r_J,\mathrm{id}_J).
```

Scan once for the smallest tuple, using the configured level $`\ell(J)`$ for the job's kind. The current time cancels because it is common to all jobs. At the default levels even a `TRACK` job with a negative balance precedes search, so a continuous supply of higher-level jobs can starve search [D].

Under a lasting overload of tracking alone, TB also makes new tracks wait. If tracks with constant intervals ask for $`U>1`$ times the antenna time over a duration $`L`$, the due times of the older tracks fall behind by about $`(1-1/U)L`$. A new track starts with its release as due time and gets no look until its own delay has reached theirs, about $`(U-1)L`$ later. After 60 s at 1.2 times the antenna time this is 12 s [D]. First-come, first-served among overdue jobs, as in the source, would let it wait only for the jobs already released.

For example, consider two eligible `TRACK` jobs at 550,000 µs, with default levels and no clamped release. Job 7 has release 400,000 µs, deadline 700,000 µs and stored due time 500,000 µs. Job 8 has release 450,000 µs, deadline 750,000 µs and due time 420,000 µs. With no saved choice, the balances are 50,000 and 130,000 µs, so job 8 wins despite its later release. If it starts and the track remains, a periodic successor is due 300,000 µs later, at 720,000 µs. If the policy instead asks for an explicit look with a relative deadline of 100,000 µs, the next job is due at 520,000 µs [D].

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.tb.level_host` | $`\ell_h`$ | `INIT` and `CONFIRM` level | — | `int64` | 2 | [0, 9] | Serve host jobs first (ADR-0099) | [A] | `EXPERIMENT` |
| `alg.tb.level_track` | $`\ell_t`$ | `TRACK` level | — | `int64` | 1 | [0, 9] | Favor tracking over search (ADR-0099) | [A] | `EXPERIMENT` |
| `alg.tb.level_search` | $`\ell_s`$ | `SEARCH` level | — | `int64` | 0 | [0, 9] | Use gaps between higher levels (ADR-0099) | [A] | `EXPERIMENT` |

**Record of ALG-TB-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `CAYIR2018` (default, only variant) uses [EQ-09-055](#eq-09-055). |
| Deviations | PRM-922 replaces the chosen increment with elapsed time. PRM-933 compares the balances of overdue jobs, which the source serves first-come, first-served. |
| Code | [tb.cpp](../../src/plugins/tb/tb.cpp) |
| Tests | [TV-ALG-016](#tv-alg-016), [TST-ALG-015](#tst-alg-015) |
| Sources | [Çayır and Candan (2018)](C_references.md#cayir2018performance), sec. II-A. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-020"></a>REQ-ALG-020 | [ALG-TB-v1](#alg-tb-v1) shall select by [EQ-09-053](#eq-09-053)–[EQ-09-055](#eq-09-055) and, after a look of a track has started, set the due time of its next job by [EQ-09-054](#eq-09-054) while the entry exists. | Exact job IDs and due times in µs at the checks in [TV-ALG-016](#tv-alg-016). | [test_tb.cpp](../../tests/unit/plugins_l1/test_tb.cpp) `[tb][tv]` |

## 9.9 Managed-radar example rules

<a id="alg-mwmr-v1"></a>
### ALG-MWMR-v1 Maneuver-dependent revisits and priority dispatch

MWMR follows the resource manager in the managed-radar example of [MathWorks (2026)](C_references.md#mw-managed-radar-example), R2026b. It uses one maneuver decision for both the revisit interval and the dispatch priority, so L1 and L2 come as one plug-in.

### 9.9.1 Recorded documentation rules

The example requests tracking at 4 Hz when the probability of the turn mode (`CT`) exceeds 0.6 and at 0.8 Hz otherwise. The manager assigns priority 3,000 to confirmation, 2,500 to maneuvering tracks, 1,500 to nonmaneuvering tracks and 1,000 to search [P].

At each 20 Hz update, the manager selects the highest-priority due confirmation or tracking request before considering search. Displacing search adds 100 to its priority. A tracking update schedules the next request one period ahead even after a missed detection [P].

PHAROS ages search by elapsed waiting time at each dispatch, with a default step of one 20 Hz update interval. The host sets [confirmation timing](08_resource_management.md#mdl-rrm-hostjob-v1) and creates [search jobs](08_resource_management.md#mdl-rrm-search-v1). By default (`TRACK-FIRST`), search competes only when no other kind of job is eligible, as in the example. PHAROS adds two options [A] (ADR-0100). `PRIORITY` lets waiting search jobs compete directly with other kinds, and `NON-CV` classifies a track by its constant-velocity probability when the tracker has no turn mode.

### 9.9.2 Definition

**1. Classify the track.** Use the posterior probabilities in the admission view or `view_after`. Find the first matching mode among the first $`\min(\texttt{n\_modes},3)`$ entries of `mode_names` and read its probability from `mu`. A missing match gives NaN.

<a id="eq-09-056"></a>
**EQ-09-056 Revisit interval** [P] for `CT`, with `NON-CV` [A] to support trackers without a turn mode (ADR-0100)

```math
p_M=\begin{cases}
\mu_{CT}&\text{CT},\\
1-\mu_{CV}&\text{NON-CV},
\end{cases}
\qquad T=\begin{cases}
T_M & p_M>p_0,\\
T_N & \text{otherwise}.
\end{cases}
```

Here $`\mu_{CT}`$ and $`\mu_{CV}`$ are the tracker's probabilities of the [coordinated-turn (`CT`) and constant-velocity (`CV`) modes](../model_guide.md#imm-mode-probabilities). Use the maneuvering interval $`T_M`$ only when the maneuver probability $`p_M`$ exceeds $`p_0`$. Equality and NaN give the nonmaneuvering interval $`T_N`$.

**2. Request and remember.** Follow the [adaptive request rule](#914-l1-request-rules) with the declared dwell count. After `request_look` returns, save the new classification for this track whether or not the request succeeded. Erase it on track deletion.

**3. Form the candidate set at dispatch.** Scan the eligible set for a job other than `SEARCH`. With `TRACK-FIRST`, exclude search if there is such a job. In every other case retain all eligible jobs. Call the resulting set $`A`$.

**4. Score each candidate.** For a `TRACK` job, use the classification that L1 saved for its track. With no entry, use nonmaneuvering.

<a id="eq-09-057"></a>
**EQ-09-057 Dispatch priority** [P] for the manager settings, with one host priority [A] to include initialization

```math
P(J,t)=\begin{cases}
P_M & \text{maneuvering TRACK},\\
P_N & \text{nonmaneuvering TRACK},\\
P_C & \text{INIT or CONFIRM},\\
P_S+\Delta P\,n(J,t)& \text{SEARCH}.
\end{cases}
```

The [manager settings](#993-differences-from-the-documentation) supply the four base priorities. Search gains $`\Delta P`$ for each complete waiting interval of length $`D`$ µs.

<a id="eq-09-058"></a>
**EQ-09-058 Aging and selection** [A] to measure delay independently of how often the antenna becomes free (ADR-0100)

```math
n(J,t)=\left\lfloor\frac{t-r_J}{D}\right\rfloor,\qquad
J^*=\underset{J\in A}{\arg\min}\,(-P(J,t),r_J,\mathrm{id}_J).
```

**5. Return the winner.** Compute the number $`n(J,t)`$ of complete intervals by signed 64-bit floor division. Convert it once to binary64 before multiplying by the increment and adding the base. Choose the largest priority, breaking exact ties by earlier release and then smaller ID. Selection ignores deadlines and changes no state.

For example, let a surviving track's look start at 1,000,000 µs and end with $`\mu_{CT}=0.65`$. With default MWMR settings and no clamping, L1 requests job 9 for 1,250,000 µs with deadline 1,500,000 µs. Suppose the only other eligible job at 1,250,000 µs is search job 7, released at 500,000 µs. `TRACK-FIRST` selects job 9. With `PRIORITY`, search has waited 15 steps, reaching $`1{,}000+100\times15=2{,}500`$. It ties job 9 and wins by earlier release [D].

### 9.9.3 Differences from the documentation

[Section 9.9.1](#991-recorded-documentation-rules) compares PHAROS with the documented manager. The citations for `maneuver_mode` and `search_select` apply to their defaults. PHAROS adds `NON-CV` (PRM-924) and `PRIORITY` (PRM-923) as alternatives.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.mwmr.revisit_man_us` | $`T_M`$ | Maneuvering interval | µs | `int64` | 250000 | [100000, 10000000] | [MathWorks (2026)](C_references.md#mw-managed-radar-example), manager settings | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.revisit_non_us` | $`T_N`$ | Nonmaneuvering interval | µs | `int64` | 1250000 | [100000, 10000000] | [MathWorks (2026)](C_references.md#mw-managed-radar-example), manager settings | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.maneuver_prob_th` | $`p_0`$ | Maneuver threshold | — | `float64` | 0.6 | (0, 1) | [MathWorks (2026)](C_references.md#mw-managed-radar-example), classification rule | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.maneuver_mode` | — | Probability rule | — | `enum{CT, NON-CV}` | CT | — | [MathWorks (2026)](C_references.md#mw-managed-radar-example), classification rule | [P] + [A] | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_search` | $`P_S`$ | Search base | — | `float64` | 1000.0 | [0, 1e6] | [MathWorks (2026)](C_references.md#mw-managed-radar-example), manager settings | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_confirm` | $`P_C`$ | Host priority | — | `float64` | 3000.0 | [0, 1e6] | [MathWorks (2026)](C_references.md#mw-managed-radar-example), manager settings | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_track_man` | $`P_M`$ | Maneuvering priority | — | `float64` | 2500.0 | [0, 1e6] | [MathWorks (2026)](C_references.md#mw-managed-radar-example), manager settings | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_track_non` | $`P_N`$ | Nonmaneuvering priority | — | `float64` | 1500.0 | [0, 1e6] | [MathWorks (2026)](C_references.md#mw-managed-radar-example), manager settings | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.prio_search_step` | $`\Delta{}P`$ | Increment | — | `float64` | 100.0 | [0, 1e6] | [MathWorks (2026)](C_references.md#mw-managed-radar-example), search update | [P] | `EXPERIMENT · experimental` |
| `alg.mwmr.search_select` | — | Candidate rule | — | `enum{TRACK-FIRST, PRIORITY}` | TRACK-FIRST | — | [MathWorks (2026)](C_references.md#mw-managed-radar-example), selection rule | [P] + [A] | `EXPERIMENT · experimental` |
| `alg.mwmr.age_step_us` | $`D`$ | Waiting interval | µs | `int64` | 50000 | [1000, 1000000] | Match the update period (ADR-0100) | [A] | `EXPERIMENT · experimental` |

**Record of ALG-MWMR-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `DOC` (default, experimental) combines [EQ-09-056](#eq-09-056)–[EQ-09-058](#eq-09-058). |
| Domain and errors | `CT` requires a coordinated-turn mode and `NON-CV` requires a constant-velocity mode. A missing required mode gives `E-CFG` (`CFG_COMBINATION`). |
| Deviations | PRM-923 adapts selection and aging to continuous time. PRM-924 adds the complement of CV probability. |
| Code | [mwmr.cpp](../../src/plugins/mwmr/mwmr.cpp) |
| Tests | [TV-ALG-017](#tv-alg-017), [TST-ALG-016](#tst-alg-016) |
| Sources | [MathWorks (2026)](C_references.md#mw-managed-radar-example), R2026b managed-radar example, manager settings and selection code. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-021"></a>REQ-ALG-021 | [ALG-MWMR-v1](#alg-mwmr-v1) shall choose intervals by [EQ-09-056](#eq-09-056) and select jobs by [EQ-09-057](#eq-09-057) and [EQ-09-058](#eq-09-058). | Exact µs for four CT probabilities, exact search priorities for six waits and exact IDs under both candidate rules in [TV-ALG-017](#tv-alg-017). | [test_mwmr.cpp](../../tests/unit/plugins_l1/test_mwmr.cpp) `[mwmr][tv]` |

## 9.9a Combining task-type priority and deadline ranks

<a id="alg-hpedf-v1"></a>
### ALG-HPEDF-v1 HiPrEDF combined-rank selection

HPEDF follows HiPrEDF, the rule of [Li et al. (2020)](C_references.md#li2020task), sec. 2, eq. (6). It ranks jobs by deadline and by observation type, then starts the job with the largest weighted sum of ranks. With at most five eligible jobs, the default weights always give the [EDF choice](#99a4-properties).

### 9.9a.1 Recorded source rules

Source eqs. (1)–(4) and (6) define a request time from the preceding execution and sampling interval, a deadline from the request time and window, and a primary priority. HiPrEDF gives threat zero weight, leaving type as the primary priority. The simulation assigns the deadline rank a weight of 0.8 (sec. 5.1) [P].

In sec. 3.2, table 1, a tracking count above three denotes stable tracking. A missed detection on such a track changes the next request to the higher-priority tracking type. A second missed detection in that type leads to search. Steps 1–7 and sec. 5.1 describe filling an execution queue in 50 ms intervals and delaying or deleting requests that cannot be served [P].

### 9.9a.2 Mapping to PHAROS

PHAROS omits the 50 ms execution queue, so HPEDF ranks eligible jobs at each dispatch using the times from L1 and the host. An overdue job can still [qualify for dispatch](08_resource_management.md#eq-08-004). A missed detection on a stable track gives the next tracking job priority `alg.hpedf.prio_miss`. A surviving track keeps that priority through consecutive missed detections without returning to search.

Read the number $`u_i`$ of consecutive missed detections from `TrackView.consecutive_misses`. A detection assigned to the track in its own look or an [opportunistic update](../model_guide.md#37-association-and-update) from another track's look clears the count. To measure stability during tracking [A], HPEDF counts only started `TRACK` jobs in $`N_i`$ (ADR-9022). If the view or counter is missing, use zero for the corresponding input.

### 9.9a.3 Definition

<a id="eq-09-064"></a>
**EQ-09-064 Started tracking looks** [A] to count actual starts before computing priorities (ADR-9022)

```math
N_i\gets 0\quad\text{on first sight},\qquad
N_i\gets N_i+1\quad\text{when accounting for a start}.
```

Use the [start accounting procedure](#915-l2-key-rules) before computing type priorities.

<a id="eq-09-061"></a>
**EQ-09-061 Type priority** [P] [Li et al. (2020)](C_references.md#li2020task), sec. 2, eq. (4), sec. 5.1, table 2, adapted [A] to include both host jobs

```math
p(J)=\begin{cases}
p_C & \text{INIT or CONFIRM},\\
p_M & \text{TRACK with }u_i\ge 1\text{ and }N_i>N_{st},\\
p_T & \text{other TRACK},\\
p_S & \text{SEARCH}.
\end{cases}
```

The [parameters](#99a5-procedure-and-parameters) set $`p_C,p_M,p_T,p_S`$. At the default stability threshold $`N_{st}=3`$, three starts still give $`p_T`$ because the comparison is strict.

<a id="eq-09-062"></a>
**EQ-09-062 Rank positions** [P] source eq. (6) with distinct positions [A] to resolve equal deadlines and priorities

```math
m(J)=N-q_d(J),\qquad n(J)=1+q_p(J).
```

For $`N`$ eligible jobs, let $`q_d`$ and $`q_p`$ be zero-based positions in two successive orderings. Sort first by increasing $`(d_J,r_J,\mathrm{id}_J)`$ to get $`q_d`$, then by increasing $`(p,m)`$ to get $`q_p`$. Both ranks run from 1 to $`N`$, with larger values preferred. Among jobs of equal type priority, the earlier EDF job gets the larger $`n`$ [D].

<a id="eq-09-063"></a>
**EQ-09-063 Combined priority and selection** [P] source eq. (6) scaled by 1,000 [A] to preserve exact ties

```math
\pi(J)=\chi\,m(J)+(1{,}000-\chi)\,n(J),\qquad
J^*=\underset{J\in\mathcal E(t)}{\arg\max}\,(\pi(J),m(J)).
```

Use signed 64-bit integers for ranks, priorities, the start count and the coefficient $`\chi`$ in thousandths. The score is at most $`1{,}000N`$. Equal scores go to the job earlier in EDF order.

### 9.9a.4 Properties

If all priorities coincide, $`n=m`$ and EDF wins. At $`\chi=1{,}000`$ only EDF order matters, while at zero the first EDF job among those with greatest priority wins. Both endpoints extend the source's open coefficient interval (sec. 2, eq. (6)).

For a job in one-based EDF position $`j>1`$ to beat the first job $`F`$, it must gain more in type rank than it loses in deadline rank [D].

```math
(1{,}000-\chi)(n(J)-n(F))>\chi(j-1).
```

The gain is at most $`(1{,}000-\chi)(N-1)`$. At the default $`\chi=800`$ this cannot exceed 800 for $`N\le5`$. A tie favors the first EDF job, so no other job can win [D].

### 9.9a.5 Procedure and parameters

After [EQ-09-064](#eq-09-064), visit eligible jobs in ID order and compute their [type priorities](#eq-09-061) from the [current view and start count](#99a2-mapping-to-pharos). Form the [two ranks](#eq-09-062), then scan in the original order for the maximum in [EQ-09-063](#eq-09-063). Save and return the choice.

For example, let six jobs have release 0 and deadlines $`100{,}000`$ µs times their IDs 1 through 6. All are eligible at time 0. Use default parameters, no saved choice and four distinct tracks with zero starts and no missed detections. Job 2 wins because it gains five places over job 1 by type and loses only one by deadline [D].

| ID | Kind | $`p`$ | $`m`$ | $`n`$ | $`\pi`$ |
|---|---|---|---|---|---|
| 1 | `SEARCH` | 1 | 6 | 1 | 5,000 |
| 2 | `INIT` | 4 | 5 | 6 | **5,200** |
| 3 | `TRACK` | 2 | 4 | 5 | 4,200 |
| 4 | `TRACK` | 2 | 3 | 4 | 3,200 |
| 5 | `TRACK` | 2 | 2 | 3 | 2,200 |
| 6 | `TRACK` | 2 | 1 | 2 | 1,200 |

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `alg.hpedf.k_permille` | $`\chi`$ | Deadline weight in thousandths | — | `int64` | 800 | [0, 1000] | [Li et al. (2020)](C_references.md#li2020task), sec. 2, eq. (6), sec. 5.1, scaled for exact comparison | [P] + [A] | `EXPERIMENT` |
| `alg.hpedf.prio_confirm` | $`p_C`$ | Host priority | — | `int64` | 4 | [0, 100] | [Li et al. (2020)](C_references.md#li2020task), sec. 5.1, table 2 | [P] | `EXPERIMENT` |
| `alg.hpedf.prio_miss` | $`p_M`$ | Stable track after a missed detection | — | `int64` | 3 | [0, 100] | [Li et al. (2020)](C_references.md#li2020task), sec. 5.1, table 2 | [P] | `EXPERIMENT` |
| `alg.hpedf.prio_track` | $`p_T`$ | Other tracking priority | — | `int64` | 2 | [0, 100] | [Li et al. (2020)](C_references.md#li2020task), sec. 5.1, table 2 | [P] | `EXPERIMENT` |
| `alg.hpedf.prio_search` | $`p_S`$ | Search priority | — | `int64` | 1 | [0, 100] | [Li et al. (2020)](C_references.md#li2020task), sec. 5.1, table 2 | [P] | `EXPERIMENT` |
| `alg.hpedf.miss_stable_looks` | $`N_{st}`$ | Stability threshold | — | `int64` | 3 | [0, 1000] | [Li et al. (2020)](C_references.md#li2020task), sec. 3.2, table 1 | [P] | `EXPERIMENT` |

**Record of ALG-HPEDF-v1** ([registry](../../registry/alg.toml))

| Field | Specification |
|---|---|
| Variants | `CONTINUOUS` (default, only variant) applies [EQ-09-063](#eq-09-063) at dispatch. |
| Deviations | PRM-930 omits the interval queues. PRM-931 uses PHAROS job times. PRM-932 defines the type mapping, eligible set and ties. |
| Code | [hpedf.cpp](../../src/plugins/hpedf/hpedf.cpp) |
| Tests | [TV-ALG-019](#tv-alg-019), [TST-ALG-019](#tst-alg-019) |
| Sources | [Li et al. (2020)](C_references.md#li2020task), sec. 2, eqs. (1)–(4) and (6), sec. 3.2, table 1, sec. 5.1, table 2. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-alg-025"></a>REQ-ALG-025 | [ALG-HPEDF-v1](#alg-hpedf-v1) shall apply [EQ-09-064](#eq-09-064) and rank every eligible job by [EQ-09-061](#eq-09-061)–[EQ-09-063](#eq-09-063). | Exact type priorities, ranks, scores and choices for A1, A2 and both A3 cases in [TV-ALG-019](#tv-alg-019). Exact selections in five parameter cases and exact counts at seven calls. | [test_hpedf.cpp](../../tests/unit/plugins_l2/test_hpedf.cpp) `[TST-ALG-019]` |

## 9.11 Extension plug-ins

An extension is a plug-in whose ID starts with `ALG-EXT-`. The [policy guide](../policy_guide.md#registering-and-configuring-a-policy) covers its name, parameter prefix and registration.

<a id="alg-ext-classfp-v1"></a>
The [example L2 policy](../policy_guide.md#a-complete-l2-policy) is [`ALG-EXT-CLASSFP-v1`](../../src/plugins/ext_classfp/ext_classfp.cpp) (`CLASSFP`, variant `STANDARD`). It has no parameters and returns $`(-w_J,0)`$ using [EQ-09-009](#eq-09-009), so larger weights run first and [EQ-09-003](#eq-09-003) gives EDF order within each weight. See [TST-SYS-011](#tst-sys-011).

## 9.12 Tests

### 9.12.1 Test vectors

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-alg-001"></a>TV-ALG-001 | Static band selection at six ranges, then five jobs under `DEFER-MINREV`, including a late completion. | Exact band indices, counts and µs. | [test_edf.cpp](../../tests/unit/rrm/test_edf.cpp) `[TST-ALG-006]` |
| <a id="tv-alg-002"></a>TV-ALG-002 | Four jobs under WMDD, both WEDD modes and host EDF. | Primary keys relative `1e-15`, zero second components and exact orders. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[TST-ALG-007]`, [test_edf.cpp](../../tests/unit/rrm/test_edf.cpp) `[edf][tv]` |
| <a id="tv-alg-008"></a>TV-ALG-008 | Four analytical cases, the plan time and declared count, and a fallback release. | $`\sigma`$ relative `1e-9`, $`\widehat{SNRT},U,T_A`$ absolute `5e-7` ($`T_A`$ in s), exact µs and count. | [test_vkb.cpp](../../tests/unit/plugins_l1/test_vkb.cpp) `[vkb][tv]` |
| <a id="tv-alg-009"></a>TV-ALG-009 | VKB crossing with at most 24 predictions, lower violation and upper clamp. The upper-clamp fixture passes $`V_0=5`$ directly to the plug-in outside the configuration range. | Exact µs, absolute `5e-10` for $`\zeta`$ and `5e-10` rad for the half-width. | [test_vkb.cpp](../../tests/unit/plugins_l1/test_vkb.cpp) `[vkb][tv]` |
| <a id="tv-alg-010"></a>TV-ALG-010 | WB trace thresholds, intervals, CV adjustment and equality at the cutoff. | Threshold relative `1e-12`, exact µs. | [test_wb.cpp](../../tests/unit/plugins_l1/test_wb.cpp) `[wb][tv]` |
| <a id="tv-alg-016"></a>TV-ALG-016 | Five-job TB order, balances and due times after a started and an unstarted choice. | Exact IDs and µs. | [test_tb.cpp](../../tests/unit/plugins_l1/test_tb.cpp) `[tb][tv]` |
| <a id="tv-alg-017"></a>TV-ALG-017 | Four CT probabilities, including equality, six search waits, all job kinds and repeated selection under both rules. | Exact priorities, µs and IDs. | [test_mwmr.cpp](../../tests/unit/plugins_l1/test_mwmr.cpp) `[mwmr][tv]` |
| <a id="tv-alg-018"></a>TV-ALG-018 | Six dwell decisions, including an unavailable estimate, with request encoding and plan arguments. | Exact counts and µs. | [test_vkb.cpp](../../tests/unit/plugins_l1/test_vkb.cpp) `[vkb][tv]` |
| <a id="tv-alg-019"></a>TV-ALG-019 | HPEDF ranks and choices in A1–A3, coefficient endpoints, stability threshold, exhaustive sequences and the start counter. | Exact integer results. | [test_hpedf.cpp](../../tests/unit/plugins_l2/test_hpedf.cpp) `[TST-ALG-019]` |
| <a id="tv-alg-020"></a>TV-ALG-020 | DM at two times for eight jobs, requested versus effective release, and a two-job disagreement with EDF. | Exact keys and orders. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[TST-ALG-020]`, [test_edf.cpp](../../tests/unit/rrm/test_edf.cpp) `[edf][tv]` |

### 9.12.2 Test index

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-alg-001"></a>TST-ALG-001 | Source scans for prohibited strings and include paths in the headers and implementations of eight built-ins, excluding Static. | No matches for prohibited strings, all inspected paths allowed. | [test_sources.cpp](../../tests/unit/plugins_l1/test_sources.cpp) `[sources]`, [test_meta.cpp](../../tests/unit/plugins_l2/test_meta.cpp) `[policies_l2][meta]` |
| <a id="tst-alg-002"></a>TST-ALG-002 | Repeat dispatch with fresh WMDD, WEDD, DM and HPEDF instances. Separate end-to-end repeats in seven single-target scenarios. | Exact start sequences in the dispatch tests and identical result hashes in the integration test. | [test_closed_loop.cpp](../../tests/unit/plugins_l2/test_closed_loop.cpp) `[policies_l2][loop]`, [test_integration.cpp](../../tests/unit/app/test_integration.cpp) `[app][integration]` |
| <a id="tst-alg-003"></a>TST-ALG-003 | Layer validation for 81 ordered lists, parameter delivery, Static with four L2 owners in both orders and separate checks of permissions and layer ownership during configuration validation. | Exact counts in [REQ-ALG-003](#req-alg-003). | [test_matrix.cpp](../../tests/unit/plugins_l2/test_matrix.cpp) `[policies_l2][tst][matrix]`, [test_s2.cpp](../../tests/unit/plugins_l1/test_s2.cpp) `[s2]` |
| <a id="tst-alg-004"></a>TST-ALG-004 | Final ID tie for the three keys and HPEDF, and host comparison of signed zeros. | Exact order or winning ID. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[policies_l2][dm][wmdd][wedd][hpedf]`, [test_manager.cpp](../../tests/unit/rrm/test_manager.cpp) `[rrm]` |
| <a id="tst-alg-005"></a>TST-ALG-005 | Plug-in record with sample permissions, decision metadata and counters. Two decision arrays and the admission rule in TV-LOG-006. | Exact fields and array contents. | [test_models.cpp](../../tests/unit/manifest/test_models.cpp) `[manifest][models]`, [test_tv_log_006.cpp](../../tests/unit/manifest/test_tv_log_006.cpp) `[manifest][TV-LOG-006]` |
| <a id="tst-alg-006"></a>TST-ALG-006 | [TV-ALG-001](#tv-alg-001), host EDF and both API defaults, Static with host EDF, late starts and deferred admission, including admission at the old deadline. TV-SCN-012 also checks the period floor. | Exact times in µs and job fields checked. | [test_edf.cpp](../../tests/unit/rrm/test_edf.cpp) `[TST-ALG-006]` and `[edf]`, [test_policy_api.cpp](../../tests/unit/rrm/test_policy_api.cpp) `[rrm][policy][edf]` and `[rrm][policy][admission]`, [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[config][validate][TV-SCN-012]` |
| <a id="tst-alg-007"></a>TST-ALG-007 | Weighted rows of [TV-ALG-002](#tv-alg-002), equal-weight properties and closed-loop choices with both WEDD modes. | Vector tolerances and exact orders or IDs. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[TST-ALG-007]` and `[policies_l2][wmdd][wedd][dm]`, [test_closed_loop.cpp](../../tests/unit/plugins_l2/test_closed_loop.cpp) `[policies_l2][loop]` |
| <a id="tst-alg-013"></a>TST-ALG-013 | [TV-ALG-008](#tv-alg-008), [TV-ALG-009](#tv-alg-009) and [TV-ALG-018](#tv-alg-018). With growing covariance the harness checks both clamps, crossings and nonincreasing intervals. Other cases check angle clipping and retained or shifted admission windows. | Vector tolerances, clipped elevation within `1e-15` rad, normalized radius relative `1e-14` and exact request times in µs. | [test_vkb.cpp](../../tests/unit/plugins_l1/test_vkb.cpp) `[vkb][tv]` and `[vkb]`, [test_harness_runs.cpp](../../tests/unit/plugins_l1/test_harness_runs.cpp) `[vkb][harness]`, [test_l1_deferred.cpp](../../tests/unit/rrm/test_l1_deferred.cpp) `[vkb][admission]` |
| <a id="tst-alg-014"></a>TST-ALG-014 | [TV-ALG-010](#tv-alg-010), endpoint cases, an exception on a missing measurement, four reduced-factor decisions with shorter intervals in the harness and deferred admission. | Vector tolerances and exact request times in µs. | [test_wb.cpp](../../tests/unit/plugins_l1/test_wb.cpp) `[wb]`, [test_harness_runs.cpp](../../tests/unit/plugins_l1/test_harness_runs.cpp) `[wb][harness]`, [test_l1_deferred.cpp](../../tests/unit/rrm/test_l1_deferred.cpp) `[wb][admission]` |
| <a id="tst-alg-015"></a>TST-ALG-015 | [TV-ALG-016](#tv-alg-016), intervals that change from look to look, jobs moved or replaced before they start, track deletion and accumulated due times by track over repeated dispatches with periodic and explicit requests. | Exact IDs and µs. | [test_tb.cpp](../../tests/unit/plugins_l1/test_tb.cpp) `[tb][tv]` and `[tb]`, [test_harness_runs.cpp](../../tests/unit/plugins_l1/test_harness_runs.cpp) `[tb][harness]` |
| <a id="tst-alg-016"></a>TST-ALG-016 | [TV-ALG-017](#tv-alg-017), track priority before and after deletion, `NON-CV`, changes of interval through a maneuver, two competing starts and deferred admission. | Exact priorities, IDs and µs. | [test_mwmr.cpp](../../tests/unit/plugins_l1/test_mwmr.cpp) `[mwmr][tv]` and `[mwmr]`, [test_harness_runs.cpp](../../tests/unit/plugins_l1/test_harness_runs.cpp) `[mwmr][harness]`, [test_l1_deferred.cpp](../../tests/unit/rrm/test_l1_deferred.cpp) `[mwmr][admission]` |
| <a id="tst-alg-019"></a>TST-ALG-019 | [TV-ALG-019](#tv-alg-019) includes all 5,460 type sequences of lengths one to six. At default weight 116 choices differ from EDF, all at length six. Other cases check deletion and choices with host jobs and missed detections. | Exact counts and selections. | [test_hpedf.cpp](../../tests/unit/plugins_l2/test_hpedf.cpp) `[TST-ALG-019]` and `[policies_l2][hpedf]`, [test_closed_loop.cpp](../../tests/unit/plugins_l2/test_closed_loop.cpp) `[policies_l2][loop][hpedf]` |
| <a id="tst-alg-020"></a>TST-ALG-020 | DM rows of [TV-ALG-020](#tv-alg-020), equal relative deadlines and dispatch with clamped requests. | Exact keys and orders. | [test_keys.cpp](../../tests/unit/plugins_l2/test_keys.cpp) `[TST-ALG-020]` and `[policies_l2][wmdd][wedd][dm]`, [test_closed_loop.cpp](../../tests/unit/plugins_l2/test_closed_loop.cpp) `[policies_l2][loop][dm]` |
| <a id="tst-sys-011"></a>TST-SYS-011 | CLASSFP and EDF start orders for three jobs and result-hash equivalence in `scn_load_base`. | Exact IDs, start times in µs and hash equality for that scenario. | [test_dispatch.cpp](../../tests/plugin/test_dispatch.cpp) `[extension-order][TST-SYS-011]`, [test_workflow.py](../../tests/plugin/test_workflow.py) `equivalence` |

TST-ALG-012 and TST-ALG-018 have no public test.

## 9.13 Open items

This section covered open design questions and has no public text.
