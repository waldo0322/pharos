<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# Writing a PHAROS scheduling policy

Describes PHAROS v1.1.0.

This guide shows how to write a plug-in that requests observations, dispatches jobs or controls admission. In the first trial you change one C++ function to compare two dispatch rules.

1. [The model in scheduling terms](#the-model-in-scheduling-terms)
2. [A first L2 policy](#a-first-l2-policy)
3. [The public API](#the-public-api)
4. [Three complete examples](#three-complete-examples)
5. [The policies in the tree](#the-policies-in-the-tree)
6. [Registering and configuring a policy](#registering-and-configuring-a-policy)
7. [Testing and fair evaluation](#testing-and-fair-evaluation)
8. [Limits of the API](#limits-of-the-api)
9. [Checklist before publishing results obtained with a policy](#checklist-before-publishing-results-obtained-with-a-policy)

## The model in scheduling terms

PHAROS models one antenna that points its beam in one direction at a time. Jobs share the antenna as they would a single processor. Scheduling is *non-preemptive*, so once a job starts, no other job can interrupt it.

A policy consists of one or more plug-ins. Each owns one or more layers, called *roles* in the API. The simulator, or *host*, maintains the job queue and calls the plug-ins.

| Layer | What the plug-in decides | Without a plug-in |
|---|---|---|
| L1 · Observation requests | When to observe a track in service and how many dwells to request. | Exactly one plug-in must own L1. |
| L2 · Job dispatch | Which eligible job to start next. | The host uses earliest deadline first (EDF). |
| L3 · Admission and resources | Whether to start service for a confirmed track (*admission*) or end it for an admitted track (*shedding*). | The host admits every live confirmed track. |

Each layer has at most one owner. L1 requests `TRACK` jobs, while the host creates `INIT` and `CONFIRM` jobs for track initiation and confirmation. [Scheduled search](user_guide.md#what-pharos-simulates) adds `SEARCH` jobs, while reserved search occupies fixed blocks.

*Execution time.* An observation job, or *look*, takes one switch plus `k` dwells, each a transmit-and-receive interval. The [radar](model_guide.md#why-dwell-length-depends-on-range) sets one length for those dwells from the predicted range, because a distant echo takes longer to return. A policy sets the release, deadline and dwell count for a tracking job. It can decide the dispatch order and whether to retry or end service. It cannot set dwell length, waveform, search, sensor or tracker behavior. Read `JobView::exec_us` for the full job cost in microseconds.

*Timing.* The requested release is when the policy wants a job to become eligible, and the effective deadline is when it should finish. The minimum revisit interval between look starts can push a tracking job's *effective release* past its deadline.

*Eligibility.* When the antenna is free at time $t$, a `RELEASED` job can start if its effective release is at or before $t$, it has not expired and it can finish no later than run end or the start of the next reserved block, whichever comes first. A job can remain eligible past its deadline, but at expiry the host discards it if still unstarted.

Because the tracker predicts motion between looks, dispatch can change where the beam points and what L1 learns before its next request. [One observation, step by step](model_guide.md#one-observation-step-by-step) · [Glossary](user_guide.md#glossary)

## A first L2 policy

You will compare two alternatives, or *arms*. Both use `ALG-EDF-v1` for L1 to read periods and dwell counts from the static revisit table. The baseline leaves L2 to host EDF, and the candidate adds your dispatcher.

1. *Prepare the checkout.* Open an x64 developer PowerShell at the repository root. Follow [Toolchain](../tools/build/README.md#toolchain) and [Catch2 (once per clone)](../tools/build/README.md#catch2-once-per-clone) to set up the compiler, CMake, Ninja, Python 3.11 or later and Release Catch2. To try the supplied class-weight dispatcher first, run

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name ext_classfp -Tag x_pub
   ```

2. *Generate the plug-in.* Use an unused name.

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name demo -Layers L2
   ```

   The generator writes `ext_demo.cpp`, `README.md` and `test_registration.cpp` in `src/plugins/ext_demo/`. It also updates `registry/alg.toml`, checks the registry and schema and registers the build. Look for ID `ALG-EXT-DEMO-v1`, short name `DEMO` and parameter prefix `alg.ext_demo.` in the output.

3. *Change the dispatch key.* In `src/plugins/ext_demo/ext_demo.cpp`, `key` negates the weight. The smallest key wins, so the job with the largest weight runs first. For shortest execution time first, replace the return statement with this line.

   ```cpp
   return DispatchKey{static_cast<double>(job.exec_us), 0.0};
   ```

   The host breaks ties by effective deadline, effective release and job ID, all ascending. Update `EXT:rule` in the generated README and the entry's `title` and `domain` in `registry/alg.toml`.

4. *Build and compare.* The trial script builds `win-release`, checks the compiled plug-ins with `--list plugins` and runs both arms after checking them with `--validate`. It skips the test suite.

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name demo -Tag x_pub
   ```

   The default scenario, `scenarios/scn_load_w2.toml`, has scheduled search and two groups of 50 targets with class weights 1 and 10.

   On success a direct trial (the default) prints each arm, run index, `OK` and result hash. `Full output:` gives the folder under `out/try/ext_demo/`.

5. *Read the difference.* The script prints `Baseline`, `Candidate` and `Candidate - baseline`. Differences between percentages are in percentage points. A single pair describes one scenario at one run index.

   | Printed column | Metric in the GUI | What to check |
   |---|---|---|
   | `Missed track deadlines (%)` | **Tracking deadline-miss ratio** | Share of counted tracking jobs that miss. Ranking requires comparable deadline rules. [Check comparability](#read-the-denominators-with-the-metrics). |
   | `Mean nominal load (%)` | **Mean requested utilization** | Demand can exceed 100%. Interpret it as requested beam time only when deadlines fall one revisit interval after release. |
   | `Targets failed, all causes (%)` | **Target failure fraction** | Failed targets among evaluated targets, including those never confirmed (F0). |
   | `Tracks lost (%)` | **Position-error loss** | Share of evaluated targets whose first failure is position-error loss (F1). |
   | `Grid position RMS error (m)` | **Grid position RMSE** | Root mean square error at grid times, by default over targets evaluated without failure in both arms. |

   For each metric, a direct trial averages pairs with values on both sides and reports any reduction in the pair count. `N/A` means undefined. [Read the comparison](user_guide.md#read-the-comparison)

### Trial options

| Option | Meaning |
|---|---|
| `-Name` | Required plug-in name, with or without `ext_`. |
| `-Policies` | [Policy folders outside the PHAROS checkout](#keep-a-policy-in-a-folder-of-its-own), separated by semicolons. |
| `-Scenario` | Path to another scenario. |
| `-Baseline` | One ID (default `ALG-EDF-v1`) or a comma-separated list such as `ALG-EDF-v1,ALG-WMDD-v1`. |
| `-Runs` | Runs per arm, 1 to 100,000 (default 1). |
| `-Jobs` | Parallel build jobs, a positive integer (default 3). |
| `-Tag` | Build name under `out/build/_units/<tag>/` (default `x_try_policy`). |

For the candidate, the script removes each baseline plug-in that owns any of your layers, even if it owns others too. It keeps the remaining owners and adds `ALG-EDF-v1` if L1 is missing.

With 10 or more runs per arm, the script runs a [campaign](user_guide.md#campaigns) if the scenario file sets `run.master_seed` and shares a drive with the output. It writes `comparison.toml` and saves results under `TRY-POLICY/`. Otherwise a direct trial saves results under `baseline/<index>/` and `candidate/<index>/`, starting at index 0.

Direct trials and campaigns apply the same ranking rules across all runs in each arm. If either arm delivers less than 99% of its nominal search share on average, the script marks every difference ineligible for ranking and reports only the search shortfall. Otherwise it lists the violations for each metric and reports a missing value only if no known violation blocks that metric.

To compare requested utilization, both arms need zero `DEADLINE_POSTPONED_FRAC` and zero `DEADLINE_NONIMPLICIT_FRAC` after pooling tracking jobs. The first is the [share of tracking jobs](user_guide.md#what-a-pair-of-runs-must-share) whose effective deadline is later than requested, the second the share whose explicitly requested relative deadline differs from the requested revisit interval. Otherwise compare `OCC_TRACK_FRAC`. To rank effective deadline-miss ratios (`DEADLINE_MISS_FRAC`), every run in both arms must also record the same L1 owner, its settings and the dwell count of each track class. Both arms need zero `CANCEL_BEFORE_DEADLINE_FRAC` (tracking jobs canceled by the policy at or before their effective deadline), zero `FAIL_F3_FRAC` and zero `N_JOBS_DISCARDED` for `KIND_TRACK`. A rejected or dropped track has no further jobs, and expiry can remove a late look from the ratio. Compare `FAIL_FRAC` when this happens. [Trial script](../tools/plugin/try_policy.py)

### See it in the GUI

Launch the executable that contains `demo`.

```powershell
$exe = ".\out\build\_units\x_pub\win-release\bin\pharos.exe"
& $exe
```

Open `scenarios/scn_load_w2.toml` via **File** → **Open scenario...**. Run **Static+EDF**, then [run it again with another dispatch rule](user_guide.md#run-it-again-with-another-dispatch-rule) by selecting your plug-in's registry `title` under **Job dispatch (L2)**.

### Remove the policy

Keep `demo` through [Testing and fair evaluation](#testing-and-fair-evaluation). The command below deletes the generated files, including your edits, and removes the registry and build entries. Files you added to the folder stay.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Remove demo
```

### When something fails

| Message fragment | Cause | Next action |
|---|---|---|
| `Invalid policy name` | Invalid spelling or reserved device name. | Check the [name rules](#registering-and-configuring-a-policy). |
| `is in use. Choose an unused name.` | Another policy has the same short name, which omits underscores. | Choose a name that still differs without underscores. |
| `Invalid extension ID` | Malformed ID. | Omit `-Id` or give a valid, unused ID. |
| `Registry verify.py failed` or a registry field error | The staged registry failed a check. | Fix the first diagnostic. |
| `Python 3.11 or later` | No suitable interpreter. | Make that Python version available to the shell. |
| `policy folder does not exist`, `outside the checkout` or `required policy file is missing` | Invalid `-Policies` path or incomplete folder. | Point to the [folder](#keep-a-policy-in-a-folder-of-its-own) containing both `policies.cmake` and `registry.toml` outside PHAROS. |
| `duplicate policy name` or `duplicate ALG ID` | A policy conflicts with another registration. | List each folder once and use distinct names and IDs across PHAROS and all folders. |
| `has no sim_add_plugin`, `has no entry` or `must be ALG` | The folder's two files disagree. | Match each `sim_add_plugin` to one `[[entry]]` with the same ID and `area = "ALG"` in that folder. |
| `use only [[entry]] blocks` or `requires an ALG ID` | Invalid folder registry. | Copy the complete algorithm entry, including its ID and variants, without other top-level keys. |
| `requires the rrm unit` | A partial build omits policy registration. | Build with the default unit list. |
| `Catch2 is missing` or `Build failed` | Dependency or build failure. | Check setup and the first build diagnostic. |
| `differs from sim_add_plugin(ALG_ID` | C++ and CMake IDs differ. | Match the source to `cmake/ExtensionPolicies.cmake` or the folder's `policies.cmake`. |
| Missing header, `plug-in boundary` or `truth firewall` | The source includes a host header. | Include `<pharos/plugin_api.hpp>` and read state through the context. |
| `is absent from --list plugins` | Missing compiled registration. | Check the build entry and rebuild this tag. |
| `is taken by` or `no plugin takes layer L1` | Conflicting or missing owner. | Select one L1 and at most one owner per layer. |
| `Validation failed for` | Invalid arm settings. | Check the preceding parameter or permission diagnostic. |
| `did not finish OK` or `Campaign --campaign failed` | A trial run failed. | Read the stop rule, time and message or, for a rejected run, the validation error. For a campaign, the script identifies the arm and run index of the first failure it finds in the manifests. If the trial wrote files, the script prints their folder on standard error, normally `out/try/<policy>/<date>-failed-<suffix>`. Check `run.stop` or `validation` in the run's `manifest.json`. |

[Section 2.7a.1](spec/02_system_architecture.md#27a1-static-registration) lists further messages about policy folders and registration. A plug-in that fails the startup check produces `E-RES SELF_CHECK`. PHAROS exits before it creates a run. If a run starts and then stops, look up the rule under its [reported status](user_guide.md#messages-and-troubleshooting).

- `ABORT_PLUGIN` can indicate a refused action (`PLUGIN_ERROR`), an exception (`PLUGIN_EXCEPTION`), an invalid dispatch choice (`PLUGIN_SELECT`), an invalid parameter read (`PARAM_ACCESS`), invalid metadata after initialization (`PLUGIN_META`), changed floating-point controls (`MXCSR_PLUGIN`) or a timer chain (`PLUGIN_ZERO_TIMER_LIMIT`).
- `ABORT_NUMERIC` includes a nonfinite key or counter increment (`NONFINITE`) and domain errors in geometry or random draws that escape a guarded call.
- `ABORT_RESOURCE` with `PLUGIN_META` can occur when the run creates its plug-in objects. A factory may have thrown or returned no object, or an object's metadata may disagree with its registration.

## The public API

Consult this reference as you read the [examples](#three-complete-examples). Include [`<pharos/plugin_api.hpp>`](../include/pharos/plugin_api.hpp) for the whole API. Plug-in API 1.1 uses `sim::plugin` for interfaces, `sim` for track and numeric types and `sim::geo` for geometry.

### Construction, validation and lifetime

Each callback, or *hook*, receives a *context* for reading state and taking permitted actions.

1. *Check settings.* The factory returns `std::unique_ptr<P>` for a concrete `IPlugin` subclass `P`. Supply `static constexpr ApiVersion kApiRequired`. The major version must match the host's and the required minor must not exceed it.
   A policy requiring 1.0 can register on a 1.1 host. Declare `kApiRequired{1, 1}` if the policy needs the look previews or range queries.

   Implement `static MayChangeMask requires_may_change_of(const ParamSet&)` to compute the permissions the settings need. Optionally check relationships between settings with `static PluginCheck validate_of(const ParamSet&, const ResolvedConfigView&)`. Both functions depend only on their arguments. Limit each diagnostic to 200 printable ASCII bytes.

2. *Expose the layers.* Implement `const PluginMeta& meta() const` and `void init(InitContext&, const ParamSet&)`. Return separate interfaces from `l1()`, `l2()` and `l3()` or one `IPolicy` from `policy()`. Unused accessors default to null.

3. *Initialize.* At time zero the host initializes fresh objects in order of lowest owned layer. During `init` only `variant`, `requires_may_change` and decision costs (`wcet_us`) may change in `PluginMeta`. Match the resolved variant and permissions, and keep strings and spans valid until the host copies metadata after `init`. Copy the `std::string_view alg_variant() const` result for later use.

4. *Read during a hook.* Arguments describe the event. For state after an action, read the context. Each `visible_tracks()`, `unstarted_jobs()` or `deleted_tracks()` call gets a separate buffer within the hook, but a second `track` call for the same ID can overwrite its view. Copy data needed later into the run's plug-in object.

5. *Finalize.* Normal completion calls `void finalize(FinalizeContext&)` in initialization order. The hook allows reads and counter increments and defaults to an empty body.

Use host random streams and a repeatable iteration order. Avoid wall clocks, I/O, environment variables, address ordering, threads and locale changes. Hooks can allocate memory, as the [time-balance dispatcher](../src/plugins/tb/tb.cpp) does for its map.

*Permissions.* Layer bits are `L1 = 1`, `L2 = 2` and `L3 = 4`. By default, `radar_control.policy_may_change = ["K", "SHED", "REJECT"]`. The permission bits are `K = 4` to request a dwell count different from the class count, `SHED = 16` to drop an admitted track and `REJECT = 32` to refuse admission. An explicit list replaces the default. For example, `["K"]` forbids dropping and refusing tracks. An empty list (`[]`) forbids all three actions.

Before `init`, `PluginMeta::requires_may_change` must match `requires_may_change_of` for the registry defaults. PHAROS checks every registered plug-in at startup, even if the run uses another policy. This check supplies only unconditional plug-in defaults and no track classes. In `init`, set the mask for the run's resolved parameters.

*Action results.* `RequestResult` gives `status` and `job` (zero on failure). Other actions return `ApiStatus`. Errors cover missing objects (`ERR_NO_TRACK`, `ERR_NO_PENDING`), conflicts (`ERR_PENDING_EXISTS`, `ERR_ALREADY_STARTED`, `ERR_PLAN_CONFLICT`), values (`ERR_OUT_OF_RANGE`), access (`ERR_FORBIDDEN_FOR_LAYER`, `ERR_NOT_PERMITTED`), admission (`ERR_NOT_ADMITTED`, `ERR_ADMISSION_STATE`) and events (`ERR_NOT_SUBSCRIBED`).

With `plugins.error_mode` set to `STRICT` (default), a refused action stops the run when the hook returns, so later valid actions in that hook can take effect. Experimental `LENIENT` skips the refused action and logs `W-PLG`.

An invalid dispatch choice or an exception escaping a hook stops the run in either mode. Let context exceptions propagate. Limit your exception messages to 120 printable ASCII characters. PHAROS cuts a longer text to 120 characters, the last three of them `...`, and replaces each byte outside printable ASCII with `?`. An algorithm ID of more than 50 characters can leave less room for the text.

*Timers.* In `init`, `ApiStatus set_timer(Layer layer, Time delay_us, std::uint64_t tag)` takes an owned layer. In `L1Context`, `L2Context` and `L3Context` use `ApiStatus set_timer(Time delay_us, std::uint64_t tag)`. Both forms require a positive delay and delivery before `kTimeEnd`. The tag returns to `on_timer`. For `IPolicy` subscribe to `TIMER`, including for timers set in `init`.

*Decisions and counters.* The three layer contexts also offer `ApiStatus report_decision(DecisionKindId)` and `ApiStatus count(CounterId, double value)`. IDs index the corresponding declarations in `PluginMeta` from zero.

Each decision kind declares a name and worst-case execution time `wcet_us` (0 to 10,000,000 µs). The [overhead model](../src/control/rrm/decision_overhead.cpp) (`MDL-RRM-DECOVH-v1`) counts each report and determines how to charge the declared cost.

| Model | Effect of a report |
|---|---|
| `ZERO` (default) | No time charge. |
| `RESERVE-ONLY` (experimental) | Accumulate the cost without holding the antenna. |
| `HOLD-DECLARED` (experimental) | Also queue a hold on the antenna. Queued holds take precedence over job dispatch and can split at a reserved search block. |

To document each cost, [register](#registering-and-configuring-a-policy) `alg.<name>.wcet_source` and `alg.<name>.wcet_basis` as [arrays in decision kind order](spec/08_resource_management.md#8132-wcet-provenance-keys). By convention, a missing or empty source counts as `DESIGN`, even for a declared cost of zero. PHAROS checks each nonempty basis against the form for its source and records both in the manifest, with an empty string for a missing basis.

Integer counters require integral increments of magnitude at most $2^{53}$. Nonfinite increments stop either mode. After normal finalization the host writes `COUNT` records to the hashed timeline and, at recording level `L1` or higher, `PLUGIN_COUNT` totals to `events.csv`. Counters can therefore change the result hash even with identical job starts.

### Jobs, estimates and shared reads

`Time` is a signed 64-bit count of microseconds since run start in $[0,2^{62})$. `kTimeEnd` is the exclusive upper limit and `kNoTime` is −1. `double to_seconds(Time t_us)` divides by 1,000,000. `TimeConv to_us(double x_s)` rounds to the nearest microsecond or returns `{false, -1}` on failure. Job, track and detection IDs each start at 1. All job kinds share one ID sequence. [Basic types](../include/pharos/types.hpp)

| `JobView` fields | Meaning |
|---|---|
| `id`, `kind`, `track`, `state`, `mode` | Only `TRACK` exposes a track ID. `INIT`, `CONFIRM` and `SEARCH` expose zero. States are `PENDING`, `RELEASED`, `RUNNING`, `DONE`, `DISCARDED` and `CANCELLED`. Modes are `PERIODIC` and `EXPLICIT`. |
| `request_us`, `release_req_us`, `release_us`, `deadline_us`, `clamped` | Creation time, requested release, effective release, effective deadline and whether the minimum revisit interval delayed release. |
| `period_us`, `latest_start_us`, `expiry_us`, `fixed_start_us` | Original period, inclusive latest start, exclusive expiry and fixed start. Absent times are `kNoTime`. The only selectable timeline, `WORK-CONSERVING`, leaves fixed start unset. |
| `start_us`, `end_us` | Actual start and end. Both are `kNoTime` while the job waits. |
| `k`, `waveform`, `exec_us` | Dwell count, scenario waveform and current execution time including one switch. All three are available while the job waits. |
| `weight`, `search_cell` | The weight in $(0,100]$ comes from the track class for `TRACK`, `INIT` and `CONFIRM`, and from `search.weight` for `SEARCH`. The search cell index starts at zero and is −1 for other jobs. |
| `version` | Starts at zero. Each accepted `update_pending` call increases it by one, even if no value changes. |

`TrackView` describes a track and `LookOutcome` a completed look. An *own look* is scheduled for this track, while an *opportunistic update* uses a detection from a look scheduled for another. [Track and outcome definitions](../include/pharos/track_view.hpp)

| Estimate or outcome | Fields and meaning | Explained in |
|---|---|---|
| State estimate | `x_upd` gives east, north and up position in meters followed by velocity in m/s. `p_upd` is its covariance at `t_last_update_us`. `range_upd_m`, `b_upd_rad` and `e_upd_rad` give range, bearing and elevation. | [State estimate and covariance](model_guide.md#state-estimate-and-covariance) |
| Existence probability | `p_exist` estimates whether the track still follows a target. `p_exist_after` gives its value after this look, or `NaN` if unavailable. | [Existence probability](model_guide.md#existence-probability) |
| Detection probability | `pd_hat` is the estimate at the last event that changed the track. `pd_hat_used` is the value used for this look. Missing estimates are `NaN`. | [Detection probability estimate](model_guide.md#detection-probability-estimate) |
| Normalized innovation | `nis_last` is the last update's three-component gate statistic, `nis_dim` its dimension and `nis` the gate statistic for this look. Before the first interacting multiple model (IMM) update the first two are `NaN` and zero. | [Normalized innovation](model_guide.md#normalized-innovation) |
| Signal-to-noise ratio (SNR) history | The first `n_snr_hist` entries of `snr_hist` cover up to 20 own looks, oldest first. In each entry `y` holds statistics of assigned detections, with `NaN` for missing or unused values. Noncoherent integration (`NCI`) puts the sum in `y[0]`. | [SNR history](model_guide.md#snr-history) |
| IMM mode probabilities | `mode_names` and `mu` identify and weight the `n_modes` models. `mode_x` and `mode_p` are their states and covariances. `mu_pred` gives predicted weights. Unused slots hold `NONE` or `NaN`. | [IMM mode probabilities](model_guide.md#imm-mode-probabilities) |
| Look outcome | `t_start_us`, `t_first_dwell_us` and `t_end_us` mark the start, first dwell and end. `detected` indicates an assignment to this track, while `n_opp_updates` counts other tracks this look updated. Read `eta`, `y_dwell` and `comb` for the threshold, statistics and look rule, and `view_after`, `deleted` and `delete_reason` for the result. | [Look outcome](model_guide.md#look-outcome) |
| Track history and class | `consecutive_misses` counts own looks without an assigned detection since the last own hit or opportunistic update. `n_looks` and `n_hits` count own looks and own hits, and `n_opp` counts looks for other tracks that updated this track. `k_decl` gives the class dwell count. Declare `reads_class_meta` when using `cls` for class data. | [Counters, class data and declared settings](model_guide.md#counters-class-data-and-declared-settings) |

`t_last_look_us` is the first-dwell start of the latest own look, or −1 before any own look. `pending` describes an unstarted tracking job and `meas_last` the last 3-D measurement used by an own look.

| `ReadContext` signature | Result or domain |
|---|---|
| `Time now() const` · `const RadarView& radar() const` · `const TimelineView& timeline() const` | Simulation time, radar constants and antenna activity. |
| `const TrackView* track(TrackId) const` · `std::span<const TrackId> visible_tracks() const` | Null for a hidden or ended track. IDs in ascending order. Admission controls visibility. |
| `std::optional<JobView> pending_job(TrackId) const` · `std::optional<JobView> job(JobId) const` | Unstarted tracking job, if any. Job ID lookup also covers completed, discarded and canceled jobs of this run. |
| `PredictResult predict_state(TrackId, Time) const` · `PosCovResult predict_pos_cov(TrackId, Time) const` | State, covariance and mode probabilities, or position with covariance in Cartesian and range/bearing/elevation coordinates. Check `status` for `OK` or `NO_TRACK`. |
| `Vec<3> accel_estimate(TrackId, Time) const` | East/north/up acceleration in m/s². Missing tracks yield `NaN` values. A visible track with no IMM or a single mode yields zero. |
| `SnrPlan expected_snr_db(TrackId, std::int8_t waveform, std::int8_t k, Time) const` | Mean SNR in dB for one dwell (`snr1_db`) and for the sum over `k` dwells (`snrk_db` adds $10\log_{10} k$ dB). Check `status` for `OK`, `NO_TRACK`, `NO_ESTIMATE` or `BAD_ARGUMENT`. |
| `double plan_pd(TrackId, std::int8_t waveform, std::int8_t k, Time, std::uint8_t basis) const` | Detection probability for a proposed look in `[0,1]`. Basis 0 uses the maximum-likelihood SNR estimate and 1 its lower bound. The result is `NaN` for a hidden or ended track, a wrong argument, a missing estimate or a failed calculation. |
| `RngStream rng(std::uint64_t index) const` | Policy random stream. |
| `OracleResult oracle_accel(TrackId, Time) const` | Experimental true acceleration. Requires `oracle.enabled`, a visible track bound to a live target and time at or before `now()`. Errors are `ERR_NOT_PERMITTED`, `ERR_OUT_OF_RANGE` or `ERR_NO_TRACK`. Disabled by default. |

For both planning calls use `radar().waveform_id()` and a dwell count from 1 through `max_dwells_per_look()`.

`predict_pos_cov`, `expected_snr_db` and `plan_pd` convert the predicted position to range and angles. The run ends with `ABORT_NUMERIC` if this position is less than 1 m from the radar. `predict_pos_cov` also ends it for a position almost straight above or below the radar, where the horizontal distance is less than one millionth of the range. `expected_snr_db` checks first that the track has an SNR estimate, whereas `plan_pd` converts the position even without one. `predict_state` has no such limit. A policy that predicts far ahead can therefore first test the position in the first three elements of its `x_pred`.

### L1: requesting tracking jobs

| `IRevisitPolicy` hook or `L1Context` action | Contract |
|---|---|
| `void on_track_confirmed(L1Context&, const TrackView&)` | The track has been admitted. Make the first request here. |
| `void on_look_complete(L1Context&, const LookOutcome&, const JobView&)` | The tracker has processed a tracking look. Check `deleted` before making another request. |
| `void on_job_discarded(L1Context&, const JobView&)` | A live track's job expired unstarted. Make a replacement request here if service should continue. Explicit cancellation has no discard callback. |
| `void on_track_deleted(L1Context&, TrackId, EndReason)` · `on_timer` | Clear per-track state on deletion. Use a timer to act between observations. |
| `RequestResult request_look(const LookRequest&)` | Create one tracking job. Each track can have at most one unstarted job. |
| `ApiStatus update_pending(TrackId, const PendingUpdate&)` · `ApiStatus cancel_pending(TrackId)` | Edit or cancel that job. An update preserves its ID, mode, original period and omitted fields. A negative latest start returns `ERR_OUT_OF_RANGE`, so an update cannot clear an existing bound. |
| `LookPreview preview(const LookRequest&) const` · `LookPreview preview_update(JobId, const PendingUpdate&) const` | Read-only queries for a [proposed request or edit](#checking-a-look-before-requesting-it). They return its status, effective release, resolved count, dwell length and total cost. |

Set `track` in `LookRequest` to an admitted ID. Leave `k = 0` to use the class count `k_decl` from `track_class.<class>.dwells`. By default you can also request 1 through `max_dwells_per_look()` dwells. If the scenario withholds `K`, supply zero or `k_decl`.

Choose one release mode. Unused times must stay at `kNoTime`.

- *Explicit* (`EXPLICIT`). Set `0 <= release_us <= deadline_us < kTimeEnd`. Leave `period_us` unset. You can request an explicit successor while a look runs.
- *Periodic* (`PERIODIC`, the default). Set `period_us` from the minimum revisit interval through 3,600,000,000 µs. Leave `release_us` and `deadline_us` unset. Each request creates just one job.

For a periodic request the host looks up the track's newest `TRACK` job in `RUNNING`, `DONE` or `DISCARDED` state. This predecessor determines the requested release.

| Predecessor | Requested release |
|---|---|
| None | The later of the current time and the last look start plus the period. With no previous look, use the current time. |
| `RUNNING` | The host refuses the request with `ERR_ALREADY_STARTED`. |
| `DONE` | The latest of the previous job's deadline, its finish time and its start time plus the minimum revisit interval. |
| `DISCARDED` | The discarded job's deadline. |

For a periodic request the host sets the deadline to the requested release plus the new period. In either mode it raises the release if necessary to the last look start plus the minimum revisit interval, leaving the deadline fixed. The last start is measured before switching and can come from `INIT` or `CONFIRM`.

The period alone does not bound the realized revisit interval. Even in adjacent windows of length $T$, two on-time looks can start up to $2T-C$ apart if the second costs $C$.

*Expiry.* In either mode, an optional `latest_start_us` ranges from the later of effective release and current time through `kTimeEnd - 2`. An unstarted job expires one microsecond after that limit. To give up a job at its deadline, set the limit to one microsecond before the deadline. The host computes the deadline of a `PERIODIC` job, so read `deadline_us` from `ctx.pending_job(track)` after the request and set the limit with `update_pending`. Without a limit a job may start late.

*Deadlines on a fixed grid.* When a look finishes late, the next periodic release waits for that finish and the later deadlines move with it. To keep the original grid, request the next job as `EXPLICIT` in `on_look_complete`. Use the completed job's `deadline_us` as the release and add one period for the deadline. The host raises the release if necessary and leaves the deadline fixed. Such a job enters the numerator of [`DEADLINE_NONIMPLICIT_FRAC`](user_guide.md#what-a-pair-of-runs-must-share) unless the completed look or its first dwell began exactly one period before the completed job's deadline. Even one such departure from the implicit-deadline rule prevents ranking by tracking deadline misses or requested utilization. Compare `FAIL_FRAC` and `OCC_TRACK_FRAC` instead.

*Missed detections.* The completion hook reports `detected = false` when the tracker assigns no detection to the observed track. L1 decides whether to retry. The host leaves the queue as the policy set it. For the earliest retry on a live track, request an `EXPLICIT` job with `release_us = look.t_start_us + ctx.radar().min_revisit_us()`, your own deadline and the desired dwell count. Quick retries can [hasten track deletion](#comparing-policies-with-different-revisit-intervals). [Release rule](../src/control/rrm/release_rule.cpp) · [Action checks](../src/control/plugin_host/actions.cpp) · [A complete L1 policy](#a-complete-l1-policy)

#### Checking a look before requesting it

Call `ctx.preview(req)` with the same `LookRequest` you would pass to `ctx.request_look(req)`. Check `status` in the returned `LookPreview` first. With `OK` you get the effective release (`release_us`), resolved count (`k`, including the class default for a requested 0), dwell length (`dwell_us`) and execution time including one switch (`exec_us`). Any other status leaves these fields unset. Unlike a refused action, it does not stop a `STRICT` run. The host uses the same calculation for the action. A preview has no side effects and reserves no time. Its answer holds while the inputs and simulation state stay the same.

**A simple admission test for one request.** Suppose L1 has an admitted track and an explicit request for two dwells. The antenna is free for a known interval ending at the earlier of the requested deadline and the next reserved block. Assume the interval ends before run end and the request has no expiry. No other job or decision hold competes for that time. Submit the request only if it fits.

```cpp
const LookPreview p = ctx.preview(req);
if (p.status == ApiStatus::OK) {
  const Time start = std::max(ctx.now(), p.release_us);
  if (start <= interval_end && p.exec_us <= interval_end - start) ctx.request_look(req);
}
```

With 2,500 µs left at `start` and no switch delay, a prediction of 100 km needs 2,000 µs and fits. At 150 km the same count needs 3,000 µs. This test checks one interval. It gives no guarantee against later interference.

For a waiting job, use `ctx.preview_update(job.id, edit)` before `ctx.update_pending(job.track, edit)`. Only an effective release change triggers a new range prediction. A count change alone uses the stored length. A deadline, latest start or identically clamped release leaves it in place. The prediction time is the later of the effective release and the current time. Dispatch never changes it. So a policy that moves the release of a waiting job away and back, or cancels the job and requests it again, gets the length for the range at that moment, as a first request then would.

To build a table in advance, `ctx.radar().dwell_us_at(150000.0)` returns 1,500 µs with default radar settings. Supply slant range in meters. This query has no track or release information. Use the preview for a particular job, especially for periodic requests whose release depends on the preceding job.

### L2: dispatching eligible jobs

Set `PluginMeta::l2_mode` to `KEY` to rank jobs individually or `SELECT` to choose from the entire eligible set. Both modes see jobs in increasing ID order.

| `IDispatchPolicy` hook or context action | Contract |
|---|---|
| `DispatchKey key(const ReadContext&, const JobView&, Time /*now*/) const` | At each dispatch the host recomputes every eligible job's key and minimizes `(k0, k1)` in lexicographic order. Both key values must be finite. Two zeros give EDF order through the [tie rule](#a-first-l2-policy). |
| `std::optional<JobId> select_next(L2SelectContext&, std::span<const JobView> eligible, Time /*now*/)` | Return one ID from the nonempty eligible set. An empty or ineligible choice stops the run. The default uses EDF order. |
| `on_beam_idle` · `on_frame` | The idle hook fires once per idle episode when no job can start. A frame hook fires at a scheduled-search frame boundary. |
| `on_timer` · `void on_track_deleted(L2Context&, TrackId, EndReason)` | Receive a layer timer or clean up per-track dispatch state. |
| `ApiStatus count(CounterId, double value)` | This is the only action in `L2SelectContext`. A key gets read services only. In the event hooks `L2Context` also offers timers and decision reports. |
| `ApiStatus submit_plan(std::span<const PlanEntry>)` | Each entry pairs a job with an absolute start time. On `WORK-CONSERVING` the call returns `ERR_FORBIDDEN_FOR_LAYER`. |

Handle jobs with track ID zero separately when using estimates. [Dispatcher](../src/control/rrm/dispatcher.cpp)

### L3: admission and shedding

| `IAdmissionPolicy` hook or `L3Context` action | Contract |
|---|---|
| `void on_track_confirmed(L3Context&, const TrackView&)` | The host offers a confirmed track. Returning without rejecting it admits the live track. |
| `void on_look_complete(L3Context&, const LookOutcome&, const JobView&)` · `on_frame` | Reconsider service after a tracking look or at a scheduled-search frame boundary. |
| `on_timer` · `void on_track_deleted(L3Context&, TrackId, EndReason)` | Reassess capacity on a timer and release a track's share when it ends. Describe when you return capacity in `admission_release_rule` (up to 200 printable ASCII bytes). |
| `ApiStatus reject(TrackId)` | Reject the current offer unless the scenario withholds `REJECT`. Termination takes effect on return. Other owners receive no confirmation for it. |
| `ApiStatus drop(TrackId)` | Drop an admitted track immediately and cancel its unstarted job unless the scenario withholds `SHED`. You cannot shed the current offer or a track with a running tracking look. A deletion hook follows. |

Each target supplies at most one cue, so a rejected or dropped target gets no new track in this run. Either action can cause failure F3. Read `FAIL_F3_FRAC` alongside the results for admitted tracks.

To record why you rejected or dropped a track, declare one decision kind per reason in `PluginMeta::decision_kinds`. Call `ctx.report_decision(kind)` immediately before `ctx.reject(id)` or `ctx.drop(id)`. At recording level `L2` or higher, `events.csv` gives the kind name in the `tag` of `DECISION_REPORT` and the track ID in the subsequent `TRACK_REJECT` or `TRACK_SHED` row. [Target loss and accuracy](user_guide.md#target-loss-and-accuracy) · [A minimal L3 admission policy](#a-minimal-l3-admission-policy)

### One object for several roles

With `IPolicy`, one object shares state across layers. Its layers determine which actions it may take, and `PluginMeta::events` selects which hooks it receives, from none (the default) to all seven (`kAllPolicyEvents`, `0x7f`). For the L2 owner, `l2_mode` selects dispatch independently of these subscriptions.

| Event and bit | `IPolicy` hook | Default layer order and delivery |
|---|---|---|
| `TRACK_CONFIRMED` (1) | `on_track_confirmed` | L3, L1, L2. The L3 owner with an admission hook gets the first offer. Other recipients get the confirmation after admission. |
| `LOOK_END` (2) | `on_look_end` | L1, L3, L2. The outcome pointer is null for `INIT`, `CONFIRM` and `SEARCH`. A `TRACK` look always has an outcome, because its track cannot end while the look runs. A tracker deletion while processing the look end appears in the outcome. |
| `JOB_DISCARDED` (4) | `on_job_discarded` | L1, L2, L3. A tracking job expired while the track was live. |
| `TRACK_DELETED` (8) | `on_track_deleted` | L1, L2, L3. Reasons are `EXISTENCE`, `COUNT_K`, `SCORE`, `NO_UPDATE`, `COVARIANCE`, `COVERAGE_EXIT` or `SHED`. [How a track starts and ends](model_guide.md#how-a-track-starts-and-ends) |
| `FRAME` (16) | `on_frame` | L2, L3, L1. Scheduled search only. |
| `TIMER` (32) | `on_timer` | The object that set the timer. |
| `BEAM_IDLE` (64) | `on_beam_idle` | L2, L1, L3. Once per idle episode. |

Each subscribed `IPolicy` object runs once, at its first layer in this order. Override the order by listing all selected IDs once in `policy.order`. L3 still decides admission first. Shedding the subject of a look or discard skips later recipients for that event.

The tracker removes all tracks that end in the same 50 ms check before the first deletion hook runs. If you redistribute capacity in that hook, skip any ID in your own list for which `ctx.track(id)` returns `nullptr`.

At one timestamp, the relative order is look completion hooks, deletions, confirmations, discards, frames, timers, releases, expiries and admission timeouts. The engine rechecks the queue after each event. [Event order](../src/core/event_queue.hpp) · [Time, order and common random numbers](model_guide.md#time-order-and-common-random-numbers)

In `PolicyContext`, `LayerMask roles() const` and `AdmissionState admission_state(TrackId) const` report ownership and admission. Acting for a layer the plug-in does not own returns `ERR_FORBIDDEN_FOR_LAYER`. L3 gains `ApiStatus admit(TrackId)` and `ApiStatus defer_admission(TrackId)`. `key` and `select_next` receive the same contexts as in `IDispatchPolicy`.

| Admission state | What the L3 owner can do |
|---|---|
| `NONE` | The ID is unknown or the track is invisible to the caller. |
| `OFFERED` | During confirmation, admit, reject or defer the offer. Taking no action admits the live track on return. An L1/L3 object can admit and request the first job in this hook. |
| `DEFERRED` | Only the L3 owner sees the track. It can still receive opportunistic updates when enabled under [`SUPERPOSE-ALL`](model_guide.md#own-echo). Decide later with `admit` or `reject`. |
| `ADMITTED` | L1 can request jobs immediately. After deferral, other confirmation recipients run when the admitting hook returns. That hook cannot also shed the track. |

If a live track remains undecided for `policy.admission_defer_max_us` after deferral, the host admits it and warns. The default is 1,000,000 µs and the range is 1 to 3,600,000,000 µs. Because the L3 owner receives no second confirmation, a combined L1/L3 owner must arrange the first request itself. Only a subscribed L3 owner hears of deletion during deferral. Rejection and scenario end have no deletion hook.

In `PolicyContext`, `set_timer` also accepts a zero delay, which delivers the timer later in the same microsecond before dispatch. More than 64 causally linked zero-delay timers stop even a `LENIENT` run. Independent timers do not share the limit. [Host delivery](../src/control/plugin_host/host.cpp)

### Radar, timeline and numeric services

`RadarView` exposes the settings and planning services shared by all plug-ins in the run. [Radar constants and planning services](model_guide.md#radar-constants-and-planning-services)

| `RadarView` members | What the rule can read |
|---|---|
| `dwell_us()`, `dwell_max_us()`, `dwell_us_at(range_m)` | Shortest dwell, longest dwell and dwell length for a supplied slant range in meters, all in µs. Under `BLAIR` all three give the fixed length. |
| `beam_switch_us`, `min_revisit_us`, `max_dwells_per_look` | Switching time, minimum revisit interval (default 100,000 µs) and maximum dwell count (1 to 5, default 5). |
| `host_look_us()` | Upper bound on one `INIT` or `CONFIRM` look, `track_mgmt.init_dwells` times the longest dwell plus one switch. |
| `waveforms`, `waveform_id` | Waveform table and selected ID. |
| `pfa`, `look_combine`, `threshold_lin` | False-alarm probability (default $10^{-6}$), look rule and detection threshold. An invalid dwell count yields `NaN` for the threshold. |
| `beamwidth_rad`, `scan_gain_db`, `scan_loss_amp_lin`, `stc_gain_lin` | Beamwidth, two-way scan gain in dB, linear scan amplitude factor and range-dependent sensitivity time control (STC) gain. Beyond 60° off broadside the beamwidth stays at its 60° value. |
| `monopulse_slope0_lin`, `wavelength_m`, `k0_jpk`, `t0_k` | Monopulse slope at the beam center, wavelength, Boltzmann constant and reference temperature. |
| `face_tilt_rad`, `fov_b_max_rad`, `fov_eb_max_rad`, `geo`, `track_gate_half_m` | Tilt, scan limits, site geometry and gate half-length. |
| `search` | Declared share and phase, scheduled-search frame and cell timing, or reserved-block duration and period. |
| `timeline_variant`, `decision_overhead_variant`, `may_change` | Timeline, decision overhead and permissions. |
| `overload_variant`, `relook_variant` | Both return 0, for `DEFER-MINREV` and `NOMINAL` respectively. |

| `TimelineView` members | What the antenna has done or can do next |
|---|---|
| `now`, `beam_state`, `busy_until_us`, `running` | Current time, antenna state, end of the busy interval and running look. A free antenna reports the current time as the end. |
| `unstarted_jobs`, `last_deadline_us` | Unstarted jobs in ID order. The last deadline comes from the track's highest-ID tracking job in any state. The result is −1 if there is no such job or the track is outside the live, admitted set. |
| `deleted_tracks`, `stops` | Snapshot of the admitted tracks that ended, in termination order, and intervals when decision overhead held the antenna (`HOLD-DECLARED` only). |
| `occupancy`, `nominal_utilization` | Accumulated time by activity and current [requested utilization](user_guide.md#deadlines-revisit-timing-and-beam-demand). Only admitted live tracks contribute tracking demand. |
| `next_block_start_us`, `pending_overhead_us` | Next nominal reserved block start, or −1, and the duration of queued decision holds. |

Geometry uses meters and radians and the site in `ctx.radar().geo().site`. A checked domain violation stops the run with a numeric error. `wrap_pi` returns `NaN` for nonfinite input. `rbe_to_uvw`, `uv_to_be` and `jac_be_wrt_uv` are experimental. [Geometry types](../include/pharos/geo_types.hpp) · [Functions](../include/pharos/geo.hpp)

When using a random stream, set `uses_rng` in `PluginMeta`. The manifest and the model card also mark a policy that calls `ctx.rng` without this declaration. `ctx.rng(index)` selects a stream by seed, run index, policy purpose, lowest owned layer and stream index. Reusing the index restarts the stream, so keep the returned object for successive draws. `complex_normal`, `phase`, `binomial` and `choose_sorted` are experimental. [Random streams](../include/pharos/rng.hpp)

### Parameters and configuration

Read `ParamSet` using a key relative to the plug-in's parameter prefix. Pass the class name separately for class parameters. `class_names` lists classes in byte order and `class_dwells` gives the declared dwell count. Check optional keys with `has` before reading them.

A getter for a missing value, unknown class or wrong type returns zero or an empty value and records a violation. The settings check then fails on return from `requires_may_change_of` or `validate_of`. In `init` the violation stops the run with `PARAM_ACCESS` on return.

In `validate_of`, check `has("policy.admission_defer_max_us")` on the `ResolvedConfigView` before reading the limit. If you omit this optional key, the host uses 1,000,000 µs at runtime but the key is absent from the view.

Use full paths in this view for `site`, `geo`, `radar`, `radar_control`, `search`, `tracker`, `track_mgmt`, `track_class`, `policy` (except `policy.name`), `plugins` and `alg`. Readable `models` prefixes are `MDL-RAD-`, `MDL-GEO-`, `MDL-RRM-`, `MDL-TRK-`, `MDL-PLN-` and `ALG-`. Seeds, run end time, trajectories and evaluation settings are hidden. [Configuration views](../src/core/config/plugin_views.cpp)

## Three complete examples

The L2 example ships in the executable. The L1 and L3 examples are part of the resource manager tests. Use the commands below their listings to add them to your checkout.

### A complete L2 policy

The [class-weight dispatcher](../src/plugins/ext_classfp/ext_classfp.cpp) ranks every job kind by weight.

```cpp
// SPDX-License-Identifier: MIT
// src/plugins/ext_classfp/ext_classfp.cpp -- example L2 policy that dispatches by class weight
// Fixed priority by class weight: among the eligible jobs the host starts the one with the largest
// JobView::weight; jobs of equal weight keep the host tie rule (d, r, JobId), that is NP-EDF order.
#include <memory>
#include <string>
#include <string_view>
#include "pharos/plugin_api.hpp"

namespace ext_classfp {

using sim::Time;
using sim::plugin::ApiVersion;
using sim::plugin::DispatchKey;
using sim::plugin::IDispatchPolicy;
using sim::plugin::InitContext;
using sim::plugin::IPlugin;
using sim::plugin::JobView;
using sim::plugin::L2Mode;
using sim::plugin::Layer;
using sim::plugin::LayerMask;
using sim::plugin::MayChangeMask;
using sim::plugin::ParamSet;
using sim::plugin::PluginMeta;
using sim::plugin::ReadContext;

class ClassFixedPriority final : public IPlugin, public IDispatchPolicy {
 public:
  static constexpr ApiVersion kApiRequired{1, 0};  // key() exists since API 1.0 (CH08 8.6.5)

  // Pure function of the resolved parameters (CH08 8.6.3):
  // the plugin needs no K, SHED or REJECT permission.
  static MayChangeMask requires_may_change_of(const ParamSet&) { return 0; }

  const PluginMeta& meta() const override { return meta_; }

  void init(InitContext& ctx, const ParamSet&) override {
    variant_ = std::string(ctx.alg_variant());  // the view is valid only during init: keep a copy
    meta_.variant = variant_;                    // (init) field, copied by the host after init (CH08 8.6.5)
  }

// @begin dispatch
  IDispatchPolicy* l2() override { return this; }

  // Smaller key first (CH08 EQ-08-013). The host appends (d, r, JobId) to (k0, k1).
  DispatchKey key(const ReadContext&, const JobView& job, Time) const override {
    return DispatchKey{-job.weight, 0.0};  // weight in (0, 100]: higher class weight first
  }
// @end

 private:
  std::string variant_;
  PluginMeta meta_{
      .alg_id = "ALG-EXT-CLASSFP-v1",
      .variant = "STANDARD",  // registry default variant until init() (CH08 8.6.5)
      .short_name = "CLASSFP",
      .layers = static_cast<LayerMask>(Layer::L2),
      .api_required = kApiRequired,
      .l2_mode = L2Mode::KEY,
      .requires_may_change = 0,
      .decision_kinds = {},  // no decision kinds: nothing to report to MDL-RRM-DECOVH-v1
      .counters = {},
      .params = {},          // no alg.ext_classfp.* keys
      .citations = {},
      .uses_rng = false,
      .reads_class_meta = false,  // reads JobView::weight only, as the weighted keys of CH09 9.3
      .admission_release_rule = "",
  };
};

std::unique_ptr<ClassFixedPriority> make() { return std::make_unique<ClassFixedPriority>(); }

}  // namespace ext_classfp

SIM_REGISTER_PLUGIN("ALG-EXT-CLASSFP-v1", ext_classfp::make);  // global namespace scope (CH02 2.7a.1)
```

1. `IPlugin` supplies the lifecycle and `IDispatchPolicy` the dispatch rule. `SIM_REGISTER_PLUGIN` registers the factory `make` at global scope and checks the API major version. Each call to `make` returns a fresh object.
2. `meta()` exposes `meta_` before `init` copies the selected variant. Both permission masks are zero because weight-based dispatch needs no permission.
3. `l2()` returns this object. Because dispatch reads `JobView::weight` directly, `reads_class_meta` stays false.

At equal weights the dispatcher gives EDF order. The [equivalence test](../tests/plugin/test_workflow.py) `plugin_example_equal_weights` checks for the same result hash with and without it on `scenarios/scn_load_base.toml` at run index 0.

### A schedule you can check by hand

The [dispatch test](../tests/plugin/test_dispatch.cpp) `plugin_example_dispatch` releases three jobs at 0 µs. The [test configuration](../src/control/rrm/rrm_config.hpp) uses a fixed 1 ms per dwell, as in [Blair and Watson (1996)](user_guide.md#sources). PHAROS assumes zero beam switching time by default.

| Job ID | Kind | Dwells | Weight | Deadline (µs) | EDF start (µs) | Class-weight start (µs) |
|---|---|---:|---:|---:|---:|---:|
| 1 | `TRACK` | 2 | 1 | 300,000 | 1,000 | 3,000 |
| 2 | `TRACK` | 2 | 10 | 900,000 | 3,000 | 0 |
| 3 | `SEARCH` | 1 | 1 | 200,000 | 0 | 2,000 |

EDF starts job 3 first because its deadline is earliest. Class-weight dispatch starts job 2, which holds the antenna for 2,000 µs. Jobs 1 and 3 tie on weight, so job 3's earlier deadline puts it next. Both schedules meet every deadline.

### A complete L1 policy

The [two-rate policy](../tests/plugin/examples/two_rate.cpp) starts with a 1 s period. It switches to a 0.25 s period after a look without an assigned detection and returns to 1 s on a hit. The shorter period advances the next deadline without advancing the release.

```cpp
// SPDX-License-Identifier: MIT
#include <algorithm>
#include <map>
#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace demo_l1 {
namespace pl = sim::plugin;

class TwoRate final : public pl::IPlugin, public pl::IRevisitPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return 0; }

  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext& ctx, const pl::ParamSet&) override {
    variant_ = ctx.alg_variant();
    meta_.variant = variant_;
  }
  pl::IRevisitPolicy* l1() override { return this; }

  void on_track_confirmed(pl::L1Context& ctx, const sim::TrackView& track) override {
    period_[track.id] = kSlowUs;
    request(ctx, track.id, kSlowUs);
  }

  void on_look_complete(pl::L1Context& ctx, const sim::LookOutcome& look, const pl::JobView&) override {
    if (look.deleted) return;
    auto it = period_.find(look.track_id);
    if (it == period_.end()) return;
    it->second = look.detected ? kSlowUs : kFastUs;
    request(ctx, look.track_id, it->second);
  }

  void on_track_deleted(pl::L1Context&, sim::TrackId id, sim::EndReason) override { period_.erase(id); }

 private:
  static constexpr sim::Time kSlowUs = 1'000'000;
  static constexpr sim::Time kFastUs = 250'000;

  static void request(pl::L1Context& ctx, sim::TrackId id, sim::Time period) {
    if (ctx.pending_job(id)) return;
    pl::LookRequest req;
    req.track = id;
    req.mode = pl::ReleaseMode::PERIODIC;
    req.period_us = std::max(period, ctx.radar().min_revisit_us());
    (void)ctx.request_look(req);  // The host computes release and deadline and uses the declared dwell count.
  }

  std::map<sim::TrackId, sim::Time> period_;
  std::string variant_;
  pl::PluginMeta meta_{.alg_id = "ALG-EXT-DEMO-L1-v1", .variant = "STANDARD", .short_name = "DEMOL1",
                       .layers = static_cast<pl::LayerMask>(pl::Layer::L1), .api_required = kApiRequired,
                       .requires_may_change = 0, .decision_kinds = {}, .counters = {}, .params = {},
                       .citations = {}, .uses_rng = false, .reads_class_meta = false, .admission_release_rule = ""};
};

std::unique_ptr<TwoRate> make() { return std::make_unique<TwoRate>(); }
}  // namespace demo_l1

SIM_REGISTER_PLUGIN("ALG-EXT-DEMO-L1-v1", demo_l1::make);
```

- *Confirmation.* Create the track's map entry and request one job using the [periodic release rule](#l1-requesting-tracking-jobs).
- *Completion.* For a live track, `detected` selects the next period. To bring the release itself forward, an L1 policy can instead request an explicit time relative to `t_start_us`.
- *Deletion.* Erase the map entry. The `deleted` check at completion avoids a final request for an ended track.

The request helper skips tracks with an unstarted job, enforces the minimum revisit interval and leaves `k` at zero for the class dwell count.

The [test](../tests/plugin/examples/test_examples.cpp) checks the shorter period after a missed detection, a start delayed past the deadline by a reserved block and the return to 1 s after a hit. To give up a look that has not started in time, set `latest_start_us` and handle `on_job_discarded`.

Generate an L1 entry and copy the implementation. The command renames its namespace to `ext_demo_l1` because the [test executable](../cmake/units/rrm.cmake) also links `demo_l1::make`. The ID `ALG-EXT-DEMO-L1-v1` and short name `DEMOL1` match the generated entry.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name demo_l1 -From template -Layers L1
if ($LASTEXITCODE -ne 0) { throw 'L1 generation failed.' }
$source = Get-Content -Raw -Encoding UTF8 tests/plugin/examples/two_rate.cpp
[IO.File]::WriteAllText((Resolve-Path src/plugins/ext_demo_l1/ext_demo_l1.cpp).Path, $source.Replace('demo_l1', 'ext_demo_l1'))
```

Update `EXT:rule` in the generated README and the registry entry's `title` and `domain`, then try the plug-in.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name demo_l1 -Tag x_pub
```

Changing L1 changes how jobs and deadlines are set, so the deadline column cannot rank these arms. Compare failures, position-error loss and accuracy in the printed table. For mean realized revisit intervals on primary tracks, read `INTERVAL_MEAN_US` in each run's `summary.csv` under `Full output:`.

### A minimal L3 admission policy

The [admission cap](../tests/plugin/examples/track_cap.cpp) limits service to 60 tracks. The context already lists the live tracks, so the plug-in needs no private count.

```cpp
// SPDX-License-Identifier: MIT
#include <cstddef>
#include <memory>
#include <string>

#include <pharos/plugin_api.hpp>

namespace demo_l3 {
namespace pl = sim::plugin;

class TrackCap final : public pl::IPlugin, public pl::IAdmissionPolicy {
 public:
  static constexpr pl::ApiVersion kApiRequired{SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR};
  static constexpr auto kReject = static_cast<pl::MayChangeMask>(pl::MayChange::REJECT);
  static pl::MayChangeMask requires_may_change_of(const pl::ParamSet&) { return kReject; }

  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext& ctx, const pl::ParamSet&) override {
    variant_ = ctx.alg_variant();
    meta_.variant = variant_;
  }
  pl::IAdmissionPolicy* l3() override { return this; }

  void on_track_confirmed(pl::L3Context& ctx, const sim::TrackView& track) override {
    // The list includes the offer. Returning without an action admits it.
    if (ctx.visible_tracks().size() > kMaxTracks) (void)ctx.reject(track.id);
  }

 private:
  static constexpr std::size_t kMaxTracks = 60;
  std::string variant_;
  pl::PluginMeta meta_{.alg_id = "ALG-EXT-DEMO-L3-v1", .variant = "STANDARD", .short_name = "DEMOL3",
                       .layers = static_cast<pl::LayerMask>(pl::Layer::L3), .api_required = kApiRequired,
                       .requires_may_change = kReject, .decision_kinds = {}, .counters = {}, .params = {},
                       .citations = {}, .uses_rng = false, .reads_class_meta = false,
                       .admission_release_rule = "A track leaves the count when it ends."};
};

std::unique_ptr<TrackCap> make() { return std::make_unique<TrackCap>(); }
}  // namespace demo_l3

SIM_REGISTER_PLUGIN("ALG-EXT-DEMO-L3-v1", demo_l3::make);
```

The list includes the offer, so with 60 tracks in service the count reaches 61. The hook then rejects the offer and L1 receives no confirmation. When a track ends, the next offer takes its place, as the [admission test](../tests/plugin/examples/test_examples.cpp) checks.

Generate the L3 entry and copy the implementation as for L1.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name demo_l3 -From template -Layers L3
if ($LASTEXITCODE -ne 0) { throw 'L3 generation failed.' }
$source = Get-Content -Raw -Encoding UTF8 tests/plugin/examples/track_cap.cpp
[IO.File]::WriteAllText((Resolve-Path src/plugins/ext_demo_l3/ext_demo_l3.cpp).Path, $source.Replace('demo_l3', 'ext_demo_l3'))
```

Describe the cap in the README and registry entry. The example declares `REJECT` in `requires_may_change_of` and its metadata. The supplied scenario allows it by default, so you can run the trial directly.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name demo_l3 -Tag x_pub -Scenario scenarios/scn_load_w2.toml
```

## The policies in the tree

The table covers host EDF and all ten selectable components. Bold names appear in combinations such as **Static+WMDD**. For selector labels, see [Select a policy](user_guide.md#select-a-policy). Identifiers such as [PRM-918] mark deviations from the source listed in the [registry](../registry/alg.toml).

*Dispatch.* At time $t$, let $C$ be the job's `exec_us`, $w$ weight, $r_{\rm req}$ requested release, $r$ effective release and $d$ effective deadline.

*Requests.* For the first job, each supplied L1 policy measures the interval $T$ from $s$, the first dwell start of the last own look (`t_last_look_us`). It requests release at $s+T$ and a deadline at $s+2T$. If deferred admission reaches that deadline or later, the window starts at admission. VKB, WB and MWMR repeat this explicit rule using the completed job's start (`t_start_us`) as $s$, with no latest start. VKB's covariance rule and WB predict at $s+T$, though the look can start later.

VKB (`COVARIANCE`) and WB bisect in whole microseconds for the last interval that meets the limit. This assumes that once an interval violates the limit, every longer interval does too. Otherwise the search can miss a longer interval that meets the limit. Both choose `t_min_us` (100,000 µs) if it already violates the limit or `t_max_us` (4,000,000 µs) if it still meets it. Values in parentheses are defaults.

| Component and name | Layer and mode | Rule | Source | Differences and scope | Variant and status |
|---|---|---|---|---|---|
| Host **EDF** | L2 default | Minimize $(d,r,\mathrm{id})$. [Code](../src/control/rrm/dispatcher.cpp) | Jeffay, Stanat and Martel (1991), section 4. | Apply non-preemptive EDF to all four job kinds. | Host default |
| `ALG-EDF-v1` **Static** | L1 | Choose the last band whose lower edge is at or below the estimated range. Request its period and dwell count. After completion, reselect the band and request a periodic successor. [Code](../src/plugins/edf/edf.cpp) | PHAROS calibrated presets. | The [static revisit table](user_guide.md#track-classes-and-the-static-revisit-table) supplies `band_edges_m`, `period_us` and `k` per class. If the scenario withholds `K`, every band must use the class count. | `STATIC`, standard |
| `ALG-VKB-v1` **VKB** | L1 | Normalize bearing and elevation by half their respective one-way beamwidths. Limit the predicted standard deviation along the major axis of the normalized error ellipse to `v0` (0.3). [Code](../src/plugins/vkb/vkb.cpp) | van Keuk and Blackman (1993), equations (1), (10), (19), (21). | Use angular coordinates in place of direction cosines and bound the interval [PRM-918, PRM-919]. The analytic variant requires `analytic.sigma_mps2` and `analytic.theta_s`. It uses planned SNR for the class dwell count, falling back to `sn0_db` [PRM-920]. | `COVARIANCE`, standard and default. `ANALYTIC`, experimental. |
| `ALG-WB-v1` **WB** | L1 | Limit the predicted position covariance trace to $\lambda[\sigma_R^2+R^2(\sigma_B^2+\sigma_E^2)]$. The last own-look measurement used in an update supplies range $R$ and range, bearing and elevation standard deviations. The default `lambda_rule` (`CONSTANT`) uses `lambda` (1). `CV-ADJUSTED` substitutes `lambda_adj` (0.5) when the constant-velocity probability falls below `cv_prob_threshold` (0.5). [Code](../src/plugins/wb/wb.cpp) | Watson and Blair (1994), sections 4 and 7.2, equations (4.1)–(4.11). | [PRM-008, PRM-921] Direct IMM prediction uses predicted mode probabilities in place of the polynomial approximation's current probabilities. The retained bearing approximation raises the threshold at high elevation. | `IMM-TRACE`, standard |
| `ALG-DM-v1` **DM** | L2 `KEY` | Minimize $d-r_{\rm req}$ for every job kind. [Code](../src/plugins/dm/dm.cpp) | Leung and Whitehead (1982), theorem 2.4. | The source's optimality result does not apply to non-preemptive dispatch [PRM-928]. Each job has its own relative deadline [PRM-929]. | `INVERSE-DEADLINE`, standard |
| `ALG-WEDD-v1` **WEDD** | L2 `KEY` | Let $x=d-t$. With `alg.wedd.negative` at its default `SIGN-AWARE`, minimize $x/w$ for $x\geq 0$ and $xw$ for $x<0$. Experimental `PLAIN` always uses $x/w$. [Code](../src/plugins/wedd/wedd.cpp) | Kanet and Li (2004), section 4. | Weight the time remaining [PRM-901]. Among jobs equally far past their deadlines, `SIGN-AWARE` favors the larger weight [PRM-902]. | `PERIODIC`, standard |
| `ALG-WMDD-v1` **WMDD** | L2 `KEY` | Minimize $\max(C,d-t)/w$. [Code](../src/plugins/wmdd/wmdd.cpp) | Kanet and Li (2004), section 3. Jeong et al. (2023), III-B, equation (9). | No registered change to the key. The scenario supplies weights and look costs. | `PERIODIC`, standard |
| `ALG-TB-v1` **TB** | L2 `SELECT` | Minimize $(-\ell,\tau,r,\mathrm{id})$. Priority level $\ell$ defaults to 2 for `INIT` and `CONFIRM`, 1 for `TRACK` and 0 for `SEARCH`. Set due time $\tau=r$ for a track's first eligible job and for every other job kind. After a look of the track has started, its next job is due at the due time of that look plus a relative deadline $d-r_{\rm req}$: that of the look before a `PERIODIC` job, that of the next job if it is `EXPLICIT`. This stands for the revisit interval, so place TB behind a policy whose deadlines lie one interval after the release. Erase the entry on deletion. [Code](../src/plugins/tb/tb.cpp) | Çayır and Candan (2018), sections I and II-A. | The balance $t-\tau$ grows with elapsed time. Each started look charges the interval planned until the next one [PRM-922]. TB compares the balances of overdue jobs, which the source serves first-come, first-served [PRM-933]. Under a lasting overload of tracking alone, a new track therefore waits until its delay has reached that of the older tracks. Continuous higher-level demand can starve lower levels. | `CAYIR2018`, standard |
| `ALG-HPEDF-v1` **HPEDF** | L2 `SELECT` | Number eligible jobs in reverse EDF order from $m=1$. Rank them again by ascending $(\text{type priority},m)$ from $n=1$. Maximize $\chi m+(1000-\chi)n$, then $m$, with `k_permille` $\chi=800$ by default. Priorities default to 4 for `INIT` and `CONFIRM`, 2 for `TRACK` and 1 for `SEARCH`. Raise 2 to 3 while `consecutive_misses` is positive and more than `miss_stable_looks` (3) tracking looks have started for that track. [Code](../src/plugins/hpedf/hpedf.cpp) | Li et al. (2020), sections 2, 3.2 and 5.1. | Rank at each dispatch [PRM-930] using host timing [PRM-931] and EDF order within the eligible set [PRM-932]. | `CONTINUOUS`, standard |
| `ALG-MWMR-v1` **MWMR** | L1 and L2 `SELECT` | A coordinated-turn probability above `maneuver_prob_th` (0.6) selects `revisit_man_us` (250,000 µs), otherwise `revisit_non_us` (1,250,000 µs). Maximize priority, then minimize $(r,\mathrm{id})$. Defaults are 3,000 for `INIT` and `CONFIRM`, 2,500 for maneuvering tracks, 1,500 for other tracks and 1,000 plus 100 per full 50,000 µs waited for search. With `search_select` set to `TRACK-FIRST` (default), search competes only when no other kind is eligible. With `PRIORITY` it competes directly. [Code](../src/plugins/mwmr/mwmr.cpp) | MathWorks managed radar example. | The policy replaces the source's 20 Hz slots with a choice at each dispatch and ages search by actual wait. The host handles confirmation [PRM-923]. Setting `maneuver_mode` to `NON-CV` uses one minus the constant-velocity probability [PRM-924]. | `DOC`, experimental |
| `ALG-EXT-CLASSFP-v1` **CLASSFP** | L2 `KEY` | Minimize $-w$. [Code](../src/plugins/ext_classfp/ext_classfp.cpp) | PHAROS class-weight example. | Equal weights give EDF order. | `STANDARD`, standard |

For VKB, the experimental `alg.vkb.snr_control` value `K-SELECT` is available unless the scenario withholds `K`. It chooses the smallest dwell count meeting the SNR target `sn0_db` (18 dB), or the maximum if none suffices. Without a usable SNR plan it keeps the class count.

VKB, WB and MWMR report `VKB-REVISIT`, `WB-REVISIT` and `MWMR-REVISIT`, respectively. For each of these three policies, every overhead model except `ZERO` requires a declared cost in `wcet_revisit_us`.

No supplied component owns L3. The registry lists `ALG-QRAM-v1` as `DEFERRED` with no selectable variant.

### Comparing policies with different revisit intervals

*Process noise.* The [default model](spec/07_tracker_track_management.md#eq-07-007) (`DWNA`) adds velocity variance in proportion to the square of the update interval. At intervals of about 0.25 s or less, the filter can lose targets in hard reversing turns. If either policy uses such intervals or intervals longer than about 2 s, repeat the comparison with `models.MDL-TRK-MOTION-v1 = "CWNA"` in both arms. This makes the added variance proportional to the interval in both modes of the default `CV-CT` model. Unless the scenario purpose is `VALIDATION` or `TEST`, this choice marks the runs as exploratory (`VALIDATION_VARIANT`).

*Quick retries.* Under the default [deletion rule](model_guide.md#existence-probability) (`EXISTENCE`), each missed detection lowers the track's existence probability, however little time has passed. At a high estimated detection probability, three or four consecutive missed detections can end a track. With retries every 0.1 s, only 0.2 s separates the first from the third. This can happen even in straight flight with the target still in the beam. If two echoes merge in one range bin, a neighboring track can take the only detection.

If either policy retries quickly, report [`FAIL_F2A_FRAC`](user_guide.md#target-loss-and-accuracy) alongside `FAIL_FRAC` and repeat both arms with `models.MDL-TRK-DELETE-v1 = "NO-UPDATE"`. This rule ends a track when the time since its last update exceeds `track_mgmt.delete.no_update_s` (100 s by default). The coverage check and covariance guard still apply. This choice marks the runs as exploratory (`EXPERIMENTAL_VARIANT`).

*Example.* In the [paper's load scenario](../campaigns/exp_alg_ladder_paper.toml) with 100 targets, fixed 1 ms dwells and no search, each check paired ten archived 180 s runs with PHAROS v1.0.1 reruns. Changing only `DWNA` to `CWNA` reduced VKB+EDF failures from 108 to 76 of 1,000 targets. Changing only `EXISTENCE` to `NO-UPDATE` reduced WB+EDF failures from 64 to 13 of 1,000. See also the [overload comparison with Static+EDF](validation.md#what-is-not-validated).

### Sources of the rules

- K. Jeffay, D. F. Stanat and C. U. Martel (1991). *On Non-Preemptive Scheduling of Periodic and Sporadic Tasks*.
- J. Y.-T. Leung and J. Whitehead (1982). *On the Complexity of Fixed-Priority Scheduling of Periodic, Real-Time Tasks*.
- G. van Keuk and S. S. Blackman (1993). *On Phased-Array Radar Tracking and Parameter Control*.
- G. A. Watson and W. D. Blair (1994). *Tracking Performance of a Phased Array Radar with Revisit Time Controlled Using the IMM Algorithm*.
- J. J. Kanet and X. Li (2004). *A Weighted Modified Due Date Rule for Sequencing to Minimize Weighted Tardiness*.
- N.-H. Jeong, M. Kim, J.-H. Choi and K.-T. Kim (2023). *Beam Scheduling of Maritime Multifunctional Radar Based on Binary Integration*.
- Ö. Çayır and Ç. Candan (2018). *Performance Improvement of Time-Balance Radar Schedulers Through Decision Policies*.
- B. Li, L. Tian, D. Chen and Y. Han (2020). *A Task Scheduling Algorithm for Phased-Array Radar Based on Dynamic Three-Way Decision*.
- MathWorks (n.d.). *Adaptive Tracking of Maneuvering Targets with Managed Radar*.

## Registering and configuring a policy

`new_policy.ps1` registers a plug-in and refreshes the schema. Follow these steps to choose its name and interface, describe its rule and add parameters.

1. *Choose a name.* After an optional `ext_`, use 1 to 32 lowercase ASCII letters, digits and single internal underscores. Start with a letter. Avoid a second `ext_` and Windows device names. `my_rule` gives folder `ext_my_rule`, short name `MYRULE`, ID `ALG-EXT-MY-RULE-v1` and prefix `alg.ext_my_rule.`. An explicit `-Id` uses `ALG-EXT-<UPPERCASE-NAME>-v1` with uppercase alphanumeric segments and determines the prefix. [Name rules](../tools/plugin/policy_name.py)
2. *Choose an interface.* Use `-Layers` for separate interfaces (`template.cpp`, default) or `-Roles` for `IPolicy` (`policy.cpp.in`). List one or more layers, each once. `-From example` (default) selects only L2 unless you list layers and supplies class-weight dispatch for L2. `-From template` supplies empty hooks and defaults to all layers. Keep `PluginMeta::events` and the registration test in sync. [Template](../src/plugins/_template/README.md)
3. *Check registration.* Match the `SIM_REGISTER_PLUGIN` ID to the registry and to `sim_add_plugin` in [ExtensionPolicies.cmake](../cmake/ExtensionPolicies.cmake). Duplicate or mismatched IDs fail the build. [Build rules](../cmake/SimPlugins.cmake)
4. *Describe the rule.* The [generator](../tools/plugin/new_policy.py) adds an `[[entry]]` in [registry/alg.toml](../registry/alg.toml) with one variant, `STANDARD`. Update its `title` and `domain`. In the plug-in's README, describe the rule, ties and handling of each job kind under `EXT:rule`.
5. *Register parameters.* Copy a complete `[[entry.param]]` block such as the one for `alg.tb.level_host` into your entry. Replace the ID in `item` and adjust the key, scope, type, unit, range, any default, variants and allowed locations. Update `meaning_en` (shown in the settings editor), `symbol` and `doc` for your parameter.

   Use `alg.<name>.<key>` or `alg.<name>.<class>.<key>` with literal `<class>`. The `inherit` setting does not pass on `alg` values. A class without its own table gets each parameter's default. Supply a value for every class parameter that has no default. [Schema](../schemas/config.schema.toml)
6. *Match the C++ declarations.* At startup PHAROS checks `ParamDecl` entries against the embedded registry. Sort by relative key in byte order with `PLUGIN` before `CLASS` for ties. Preserve type and range, convert unit `"-"` and absent defaults to empty strings and use the canonical JSON representation for defaults.

   For example, set `level_host = 2` under `[alg.tb]`. The [TB declaration](../src/plugins/tb/tb.cpp) for `alg.tb.level_host` is `{"level_host", "int64", "", "\"2\"", "[0, 9]", ParamScope::PLUGIN}`. The escaped quotes are part of the canonical integer default.

7. *Refresh the schema.* Run these checks after manual registry edits. Rebuild after code or registry changes.

   ```powershell
   python -I -B tools/registry/gen.py --tree . --only schema
   if ($LASTEXITCODE -ne 0) { throw 'Schema generation failed.' }
   python -I -B tools/registry/verify.py --tree . --only owners
   ```

### Keep a policy in a folder of its own

For a paper, you may want to show that you used a published PHAROS commit unchanged. You may also want readers to build your policy directly from its own repository. In either case, choose a folder outside the PHAROS checkout. Use Python 3.11 or later and only build folders you trust, since CMake executes their build instructions.

Run these commands from the PHAROS root. The first creates the folder and its files. The second compares the policy with the baseline. The third builds all units, including the registration test.

```powershell
$folder = 'C:\research\my policies'
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/new_policy.ps1 -Name outside -Policies $folder
powershell -NoProfile -ExecutionPolicy Bypass -File tools/plugin/try_policy.ps1 -Name outside -Policies $folder -Tag paper
powershell -NoProfile -ExecutionPolicy Bypass -File tools/build/build.ps1 -Tag paper -Policies $folder -TestRegex plugin_ext_outside
```

```text
my policies/
  policies.cmake
  registry.toml
  ext_outside/
    ext_outside.cpp
    README.md
    test_registration.cpp
```

Keep run results and other changing files elsewhere. The manifest identifies the folder by a checksum over its files, except files and folders whose names begin with a dot.

Use `-Remove outside -Policies $folder` with `new_policy.ps1` to remove the generated policy. For `try_policy.ps1` and `build.ps1`, list all folders on each invocation, for example `-Policies "C:\research\one;D:\two"`. Omitting the option drops all folders, even with `-Incremental`. The build regenerates the joined schema in the build directory.

To move a policy out of the tree, move its directory from `src/plugins/` and its marked blocks from `registry/alg.toml` and `cmake/ExtensionPolicies.cmake` into `registry.toml` and `policies.cmake`, respectively. Keep the C++ source and the registry's `src/plugins/...` code path unchanged. If an older test line starts its path with `src/plugins/`, use `"${SIM_PLUGIN_ROOT}/ext_outside/test_registration.cpp"` with your folder name. Refresh the checkout schema as in step 7.

In a clean Git checkout, the [run and campaign manifests](spec/12_logs_manifest.md#1271-fields) identify PHAROS separately from every compiled folder. For example, a folder outside Git gives the following fields, with hashes shortened here.

```json
{
  "tool": {
    "code": {"tag": null, "commit": "01234567…", "dirty": false},
    "policy_folders": [
      {"name": "my policies", "alg_ids": ["ALG-EXT-OUTSIDE-v1"], "sha256": "f0a1…", "commit": null, "dirty": null}
    ]
  }
}
```

### Selecting a policy and identifying a run

To add `demo` to a scenario with a static revisit table, set `plugins` in `[policy]`, adding the table if needed.

```toml
[policy]
plugins = ["ALG-EDF-v1", "ALG-EXT-DEMO-v1"]
```

`ALG-EXT-DEMO-v1` uses its only variant, `STANDARD`, so you can omit it from `[models]`.

The host sorts `policy.plugins` by lowest owned layer. In the manifest, `run.policy_name` joins short names in L1, L2, L3 order with `+`. An unowned L2 contributes `EDF` and an unowned L3 adds nothing. With separate layer interfaces, adjacent equal names appear once. When any plug-in uses `IPolicy`, each owner ID contributes its name only once.

| Selected components | Recorded name | Composed name in the GUI |
|---|---|---|
| `ALG-EDF-v1` alone | `EDF` | **Static+EDF** |
| `ALG-EDF-v1` and `ALG-WMDD-v1` | `EDF+WMDD` | **Static+WMDD** |
| `ALG-VKB-v1` alone | `VKB+EDF` | **VKB+EDF** |
| `ALG-EDF-v1` and `ALG-EXT-DEMO-v1` | `EDF+DEMO` | **Static+DEMO** |

In `EDF+WMDD`, `EDF` names the static L1 plug-in. In `VKB+EDF` it names host dispatch. To identify the actual components, check [the run manifest](../src/app/run_manifest.cpp).

| Field in `manifest.json` | What it identifies |
|---|---|
| `plugins[]` | One record per initialized object, with `index`, ID, short name, variant, layers, API requirement, dispatch mode, permissions, decision costs, counter declarations, feature flags and any admission release rule. |
| `plugins[].interface`, `plugins[].events`, `plugins[].order` | `IPolicy` records `POLICY` and its subscriptions. An explicit callback order gives each plug-in a zero-based position. |
| `admission` | When deferral occurs, counts of deferred tracks, later admissions, automatic admissions, rejections and tracks that ended while deferred. |
| `tool.code.dirty`, `plugin_api` | Local modification flag and plug-in API version. Preserve local source changes because edits to policy C++ alone can leave `registry.hash` unchanged. |

For resolved settings and build and result hashes, see [Determinism and reproducibility](user_guide.md#determinism-and-reproducibility).

## Testing and fair evaluation

### Test the rule before comparing outcomes

1. *Check registration.* After the `demo` trial, build the tests for the same tag. `test_registration.cpp` checks the factory, ID, short name, layers, accessors and subscriptions.

   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File tools/build/build.ps1 -Tag x_pub -Target pu_rrm_tests -NoTest
   if ($LASTEXITCODE -ne 0) { throw 'Test build failed.' }
   ctest --test-dir out/build/_units/x_pub/win-release -R '^plugin_ext_demo$' --output-on-failure
   ```

2. *Check known starts.* Add cases to the generated `test_registration.cpp` and keep its `[ext_<name>]` tag. The generated build entry compiles only this test file for your plug-in. For example, after installing the [two-rate L1 policy](#a-complete-l1-policy), append this case to `src/plugins/ext_demo_l1/test_registration.cpp`. The file already declares `sim_reg_ext_demo_l1`.

   ```cpp
   #include "unit/rrm/harness.hpp"

   TEST_CASE("A miss shortens the next period", "[ext_demo_l1]") {
     using namespace rrmtest;
     RunSpec s = default_spec(1'500'000);
     s.plugins = {"ALG-EXT-DEMO-L1-v1"};
     s.tracks = {{.id = 1}};
     s.miss_jobs = {1};
     const pl::detail::Registration* table[] = {&sim_reg_ext_demo_l1};
     Harness h(s, table);
     h.run();
     REQUIRE(h.count("LOOK_START") == 3);
     CHECK(h.job(1).start_us == 0);
     CHECK(h.job(2).start_us == 1'000'000);
     CHECK(h.job(2).deadline_us == 1'250'000);
     CHECK(h.job(3).start_us == 1'250'000);
   }
   ```

   With no previous look or competing work, job 1 starts at 0 and has a 1 s deadline. The look lasts 1 ms and the minimum revisit interval is 0.1 s, so the [periodic rule](#l1-requesting-tracking-jobs) releases job 2 at the deadline, 1 s. It starts immediately. The missed detection sets job 2's period to 0.25 s, so its deadline and job 3's start are at 1 + 0.25 = 1.25 s. Rebuild as in step 1 and run CTest with `-R '^plugin_ext_demo_l1$'`.

   The [test harness](../tests/unit/rrm/harness.hpp) runs the scheduler with scripted tracks and no sensor returns. Tracking looks count as hits unless you list their job IDs in `miss_jobs`. Supply plug-in settings in `s.params` under the algorithm ID because the harness loads no registry defaults. Without an antenna model, `beamwidth_rad` returns `NaN`. Valid `plan_pd` calls always return 0.9. The trace records admission as a `CALL` row tagged `EVAL policy_action ADMIT` and omits `TRACK_ADMISSION`.

   For L2 test ties, search, releases during a look and reserved blocks. Verify IDs and start times. For L1 check first release, minimum revisit interval, completion, expiry, deletion and late admission. For L3 test a full cap, reuse after deletion, deferral visibility and timeout. [Job rules](../tests/unit/rrm/test_job_rules.cpp) · [Requests](../tests/unit/rrm/test_edf.cpp) · [Delayed requests](../tests/unit/rrm/test_l1_deferred.cpp) · [Callbacks](../tests/unit/rrm/test_policy_api.cpp)
3. *Test errors and equivalence.* Exercise missing L1, layer conflicts, invalid settings and missing permissions. Test nonfinite keys, a single eligible job and tied choices. Where rules should agree, compare starts. Repeat the same executable, settings, seed and run index to compare result hashes. [Composition](../tests/unit/config/test_plugins.cpp) · [Dispatch keys](../tests/unit/rrm/test_manager.cpp) · [Selection](../tests/unit/plugins_l1/test_tb.cpp)

### Pair the runs

Use one executable and `STRICT`. Give both arms the same permissions and check `results.streams.truth.digest` within each pair. [What a pair of runs must share](user_guide.md#what-a-pair-of-runs-must-share). [Fairness rules for a campaign](spec/15_experiment_protocol.md#1521-fairness-rules)

With `arm_role = "POLICY"`, [campaign checks](../src/app/campaign.cpp) compare resolved settings across arms at the same position on every axis. The policy settings `policy.*`, `alg.*`, `track_class.<class>.dwells`, `models.ALG-*` and `models.MDL-RRM-DECOVH-v1` may differ. All other class settings and `radar_control.policy_may_change` must match. A setting removed as inactive on one side is allowed. To isolate L2, keep the L1 rule, class dwell counts, static revisit table and overhead model fixed.

Check `flags.exploratory_reasons` for settings to disclose with the result. [What a change does to the standing of a run](user_guide.md#what-a-change-does-to-the-standing-of-a-run)

### Vary target count and seed

Save `campaigns/demo_compare.toml` in the checkout containing `demo`. The base scenario supplies scheduled search, the static revisit table and group `ac`. Each combination of arm and target count is a *cell*. Both arms use the same seed and run indices 0 through 29.

`metrics` lists `summary.csv` metric numbers (`e`) for failure, position-error loss, misses, revisits, update gaps, search occupancy, requested utilization, confirmation delay and grid position error. [Where Results gets its numbers](user_guide.md#where-results-gets-its-numbers)

```toml
[meta]
kind = "CAMPAIGN"
format_version = "1.0"
title = "Shortest execution time versus EDF dispatch"

[campaign]
id = "DEMO-COMPARE"
arm_role = "POLICY"
base = "../scenarios/scn_load_base.toml"
master_seed = 20270601
run_index_base = 0
cell_kind = "LOOK"
set = [{ key = "evaluation.stat.runs_look_metric", value = 30 }]

[[arm]]
name = "Static-EDF"
set = [{ key = "policy.plugins", value = ["ALG-EDF-v1"] }]

[[arm]]
name = "Static-DEMO"
set = [{ key = "policy.plugins", value = ["ALG-EDF-v1", "ALG-EXT-DEMO-v1"] }]

[[axis]]
name = "n"
key = "target_group[ac].count"
values = [100, 300, 500]

[[pair]]
hypothesis = "DEMO-PAIR"
base = "Static-EDF"
arms = ["Static-DEMO"]
metrics = [1, 3, 27, 32, 35, 38, 42, 45, 64]
```

Check and run the campaign from the repository root.

```powershell
$exe = ".\out\build\_units\x_pub\win-release\bin\pharos.exe"
& $exe --validate campaigns/demo_compare.toml
if ($LASTEXITCODE -ne 0) { throw 'Campaign validation failed.' }
& $exe --campaign campaigns/demo_compare.toml --out out/demo-comparison --threads 4
```

`LOOK` cells give descriptive estimates. For capacity, use `DECISION` cells and report decisions by load. To try another seed, change `master_seed` in a copy with a distinct `campaign.id` and output directory, pairing runs within each seed. [Campaigns](user_guide.md#campaigns)

### Read the denominators with the metrics

Start with the `ALL` group in each run's `summary.csv`. [Reading results](user_guide.md#reading-results)

| Question | What to check |
|---|---|
| Did tracking jobs meet deadlines? | Read `DEADLINE_MISS_FRAC` alongside `N_JOBS_DISCARDED` for `KIND_TRACK`. A job expiring at or before its effective deadline disappears from the ratio. L1 controls expiry through `latest_start_us`. |
| Did search receive its share? | Compare `OCC_SEARCH_FRAC` plus `OCC_RESERVED_FRAC` with the declared search share. |
| Which targets contribute to accuracy? | Paired `RMSE_GRID_POS_M` uses only targets in both arms' [sample sets](user_guide.md#target-loss-and-accuracy). By default these had no scored failure in either arm, so read the error alongside `FAIL_FRAC`. |

Match `batch_runs.csv` rows by cell and run index. In `batch_cells.csv` use `row_kind` = `DESC` and `group` = `ALL`. Inspect the estimate, the interval with its `ci_method`, `n_ok`, `n_abort`, `n_rejected` and `exploratory`. [Read or resume a campaign](user_guide.md#read-or-resume-a-campaign)

In `batch_pairs.csv`, read `diff`, `ci_lo` and `ci_hi` alongside `n_common`, `n_abort`, `comparable` and `ci_method`. For accuracy also check `n_surv`.

- Mean metrics use paired t intervals. Ratio, RMS and quantile metrics use a paired bootstrap where applicable. For single-target cells, the all-cause failure comparison uses an exact McNemar test with at least two usable pairs.
- If either run in a matched pair stops deterministically, `FAIL_FRAC` counts every target in the stopped run as failed. Other paired metrics are then undefined. Leave missing values blank. [Paired statistics](../src/eval/stats/paired.cpp)

To rank effective deadline-miss ratios, [check both arms](user_guide.md#what-a-pair-of-runs-must-share). PHAROS compares the L1 owner's ID, variant, layers, plug-in parameters and any recorded interface and subscriptions. The L1 check also covers `track_class.<class>.dwells` for every class because these counts can change the workload. For older tables, check `FAIL_F3_FRAC` and `N_JOBS_DISCARDED` for `KIND_TRACK` even if `comparable` is true. [Deadline scoring](../src/eval/realtime.cpp) · [Metric names](../src/core/records/log_codes.hpp) · [Comparison rules](../src/app/aggregate.cpp)

## Limits of the API

- *Execution.* `dwell_us()` gives the shortest dwell. For future looks of unknown range use `dwell_max_us()` for a conservative time bound. The maximum blocking time from one look is $t_{sw}+t_{\max}\max(k_{max},k_{init})$. Here $k_{max}$ is `radar.max_dwells_per_look`, $k_{init}$ is `track_mgmt.init_dwells`, $t_{\max}$ is the longest dwell and $t_{sw}$ is one switch. Account separately for repeated work, blocks and decision holds. [Execution time](spec/08_resource_management.md#eq-08-001)
- *Dispatch.* L2 cannot idle deliberately or reserve slots. Released jobs may wait if none fits before a reserved block or run end. The [timeline registry](../registry/rrm.toml) marks `PLANNED` as unimplemented.
- *Control.* L1 controls tracking requests for admitted tracks. It cannot change the search schedule's parameters, create detections or replace the sensor or tracker.
- *Information.* A plug-in has no motion or raw detection callbacks, truth mapping, future trajectories or run end time. The [experimental oracle](#jobs-estimates-and-shared-reads) exposes only acceleration.
- *Interpretation.* Decision reports neither measure callback latency nor prove a worst-case cost. Miss counts and requested utilization alone cannot prove schedulability. [What is modeled, simplified and not modeled](model_guide.md#what-is-modeled-simplified-and-not-modeled)
- *Deployment.* PHAROS links plug-ins at build time and has no runtime policy DLL loader.

## Checklist before publishing results obtained with a policy

- [ ] Preserve the policy source revision, local changes, README, registry entry, schema, build settings and executable SHA-256.
- [ ] Report the GUI name, recorded component IDs and variants. Give the layers, subscriptions, ties, handling of each job kind, admission rule, permissions, random stream indices and declared decision costs.
- [ ] Check registration, a schedule with known starts and [repeated-run determinism](validation.md#repeatability-and-paper-results). State when the policy should agree with a reference rule.
- [ ] Verify matching truth digests. Record the error mode, warnings, exploratory reasons and counts of completed, rejected and stopped runs per cell.
- [ ] Report [the comparison details](user_guide.md#what-to-report-with-a-comparison) and run end time. Include realized revisit intervals, update gaps and confirmation delay. Keep the campaign, scenario, presets, manifests and aggregate tables.
