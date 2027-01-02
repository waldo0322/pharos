<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 07 Tracking and track management

Describes PHAROS v1.1.0.

A [cue](05_target_models.md#mdl-tgt-cue-v1) announces a target and gives its approximate position. The tracker [starts a *track*](#772-cue-handling-cue-ls), an estimate of that target's position and motion.

Each job on a track requests one observation, or *look*. A look consists of one or more transmit-and-receive intervals called *dwells* and can return several detections or none. The tracker decides which detection belongs to which track, uses the measurements to improve its estimates and predicts where to point the beam for the next look.

The tracker's *track manager* decides when to confirm a track and when to end it. Every scheduling policy uses the same tracker, which sees neither *truth* (the simulated target states) nor the identities of the targets that produced each detection. The [evaluator](11_evaluation_metrics.md#mdl-evl-lost-v1) uses truth to judge the result.

Start with [7.1](#71-scope-and-boundaries) to follow a track from its cue to its end. A policy author can go straight to what a missed detection changes ([7.12](#712-coasting-and-missed-detections)) and to what a policy reads ([7.13](#713-trackview-and-planning-functions)). The table lists the models of the [tracking](../../registry/trk.toml) and [planning](../../registry/pln.toml) registries in the order of the chapter.

| Model | What it determines | Default variant | Section |
|---|---|---|---|
| [MDL-TRK-MEAS-v1](#mdl-trk-meas-v1) | Which measured coordinates and uncertainties enter an update | `SPHERICAL-EKF` | 7.2 |
| [MDL-TRK-MOTION-v1](#mdl-trk-motion-v1) | How motion and its uncertainty evolve between measurements | `DWNA` | 7.3 |
| [MDL-TRK-IMM-v1](#mdl-trk-imm-v1) | How the interacting multiple model (IMM) filter combines estimates from different motion models, called modes | `CV-CT` | 7.4 |
| [MDL-TRK-GATE-v1](#mdl-trk-gate-v1) | Which detections pass the *gate*, a test of consistency with a track prediction | `MODE-UNION` | 7.6 |
| [MDL-TRK-ASSOC-v1](#mdl-trk-assoc-v1) | Which of the passing detections to assign to each track | `GNN` | 7.6 |
| [MDL-TRK-INIT-v1](#mdl-trk-init-v1) | How to estimate position and velocity from the first observations | `CUE-LS` | 7.7 |
| [MDL-TRK-CONFIRM-v1](#mdl-trk-confirm-v1) | Whether to confirm, continue observing or end a tentative track | `IMMEDIATE` | 7.7 |
| [MDL-TRK-EXIST-v1](#mdl-trk-exist-v1) | How to revise the *existence probability*, the estimated probability that the track still follows a target | `IPDA` | 7.8 |
| [MDL-TRK-PDEST-v1](#mdl-trk-pdest-v1) | What probability of detection to use for that revision | `CMLE-LB` | 7.9 |
| [MDL-TRK-DELETE-v1](#mdl-trk-delete-v1) | When to delete a confirmed track | `EXISTENCE` | 7.10 |
| [MDL-TRK-COVEXIT-v1](#mdl-trk-covexit-v1) | Whether a predicted position lies outside radar coverage | `PREDICTED` | 7.11 |
| [MDL-PLN-SNR-v1](#mdl-pln-snr-v1) | What signal-to-noise ratio (SNR) to expect for a proposed look | `LINK-R4` | 7.13.3 |
| [MDL-PLN-PD-v1](#mdl-pln-pd-v1) | How likely that look is to detect the target | `EXACT` | 7.13.3 |

## 7.0 Notation

### 7.0.1 Common conventions

Use integer microseconds (µs) for event and measurement times. For an interval $`\Delta`$ in seconds, subtract the integer times first and convert the difference by [EQ-03-003](03_execution_semantics.md#eq-03-003). Use [binary64 arithmetic](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64) in the order shown.

Positions, velocities and accelerations use the radar site's east, north and up axes (ENU), in that order. Measurements use slant range $`r`$, bearing $`B`$ and elevation $`E`$. Bearing is azimuth relative to the face normal, positive in the direction from north toward east. Elevation is measured above the site horizontal ([CH04](04_coordinates_earth.md#eq-04-009)).

For a [beamwidth](06_radar_sensor_model.md#eq-06-027) lookup, use bearing on axis 0 and elevation minus face tilt $`e_b`$ on axis 1.

Vectors are columns. A superscript $`-`$ denotes a prediction and $`+`$ the posterior, the estimate after an update. The identity matrix of order $`n`$ is $`\mathbf I_n`$, $`\mathbf 0`$ has all entries zero and $`\otimes`$ is the Kronecker product. Index vector components and matrix rows and columns from zero. For covariance solves, use the [Cholesky factor and triangular solves](03_execution_semantics.md#eq-03-027) even where a formula shows an inverse.

### 7.0.2 Main symbols

The **innovation** is a measurement minus its prediction. The **normalized innovation squared** (NIS) is the squared distance $`\boldsymbol\nu^\top\mathbf S^{-1}\boldsymbol\nu`$ for innovation $`\boldsymbol\nu`$ and its covariance $`\mathbf S`$.

| Symbol | Meaning | Unit |
|---|---|---|
| $`J,\ s_J,\ t_s,\ f_J`$ | Job, dispatch time, first dwell start and completion ([EQ-08-003](08_resource_management.md#eq-08-003)) | —, µs, µs, µs |
| $`k,\ t_{meas}`$ | Dwell count and [measurement time tag](06_radar_sensor_model.md#eq-06-014) | —, µs |
| $`t_{post},\ t_{ref},\ t_p`$ | Time of the filter posterior, reference time of the acquisition fit and time of the latest existence evidence | µs |
| $`\mathbf p,\mathbf v,\mathbf a,\omega`$ | Position, velocity, acceleration and horizontal turn rate | m, m/s, m/s², rad/s |
| $`\mathbf x,\mathbf P,\mathbf Q`$ | State, state error covariance and process noise covariance | State units and their pairwise products |
| $`\mathbf s,\ n_M,\ \mu_j`$ | [Common mode coordinates](#eq-07-018), mode count and probability of mode $`j`$ | Mixed, —, — |
| $`T^s_j,\ \mathbf G,\ \Pi_{ij}`$ | Mean time in mode $`j`$, mode transition generator and probability of going from mode $`i`$ to $`j`$ | s, s⁻¹, — |
| $`a_M,\ \sigma_v,\sigma_a,\sigma_\omega`$ | Class acceleration scale and [noise scales](#eq-07-016) for acceleration, acceleration increment and turn acceleration | m/s², m/s², m/s², rad/s² |
| $`\mathbf z=(r,B,E)^\top,\ \mathbf R`$ | Measured range and angles, and their [noise covariance](#eq-07-002) | m, rad, rad and pairwise products |
| $`\hat\sigma_r,\hat\sigma_B,\hat\sigma_E`$ | Standard deviations reported with the measurement | m, rad, rad |
| $`\sigma^-_r,\sigma^-_B,\sigma^-_E`$ | Standard deviations from the [projected position covariance](#eq-07-058) $`\mathbf S_p`$, before adding measurement noise | m, rad, rad |
| $`d_c^2`$, $`d_j^2`$ | [Gate NIS](#eq-07-032) for the combined prediction and for mode $`j`$ | — |
| $`d_g^2,\ j_g,\ \gamma_3`$ | [Statistic used for the decision](#eq-07-064), deciding mode if any and gate threshold | — |
| $`P_\gamma,\ P_G`$ | Nominal probability inside the gate threshold under a three-dimensional Gaussian model and the [existence model's](#eq-07-042) assumed probability of assignment given a target detection | — |
| $`\bar N,\ \rho_{FA}`$ | [Mode mixture density](#eq-07-044) and [false-alarm density](#eq-07-036) in measurement coordinates | m⁻¹ rad⁻² |
| $`p,\lambda,\tau_{del}`$ | Existence probability, probability of disappearance in one second and deletion threshold | — |
| $`\hat r,\hat B,\hat E,\Delta r`$ | Commanded range, bearing and elevation, and range-bin spacing | m, rad, rad, m |
| $`\theta_{2w}^B,\theta_{2w}^E,\ h_g`$ | Two-way half-power beamwidths and half-length of the tracking range gate | rad, rad, m |
| $`\Re,Z,\eta,\eta_k`$ | [Observed SNR, sum over the dwells and corresponding thresholds](06_radar_sensor_model.md#mdl-rad-lookcomb-v1) | — |
| $`y,\ \bar\Re_{ref},\ g_\ell,\ \hat P_D`$ | Detection statistic, mean single-dwell SNR at the reference range and waveform, [scale factor](#eq-07-048) for look $`\ell`$ and [estimated detection probability](#eq-07-053) | — |

## 7.1 Scope and boundaries

A track passes through the stages below from top to bottom and can end at any of them. It is *tentative* (`INIT`) until the tracker confirms it (`CONFIRMED`). The [host](08_resource_management.md#813-components-within-radar-control-software), the part of PHAROS that maintains the tracks, jobs and antenna timeline, then offers it to the policy for [admission](08_resource_management.md#admission-transitions) to regular service.

| Track status and stage | What the track waits for | What ends the stage | Who decides |
|---|---|---|---|
| `INIT`, `ACQUIRE` | Enough position measurements (*fixes*) from `INIT` looks to fit position and velocity | Success starts the IMM. `IMMEDIATE` confirms the track then, while the other rules move it to `CONFIRMING`. Failure ends the track with `INIT_FAIL`. | [Initiation](#mdl-trk-init-v1) |
| `INIT`, `CONFIRMING` | Evidence from `CONFIRM` looks while the IMM is running | Success changes status to `CONFIRMED`. Failure gives `INIT_FAIL`. | [Confirmation](#mdl-trk-confirm-v1) by `M-OF-N` or `EXISTENCE` |
| `CONFIRMED`, `OFFERED` or `DEFERRED` | A decision on admission | Admission starts service. Rejection ends the track with `REJECT`. The tracker can still delete a deferred track. | The admission layer (L3) or the host |
| `CONFIRMED`, `ADMITTED` | `TRACK` looks requested by the policy | [Operational deletion](#mdl-trk-delete-v1) or withdrawal of service (`SHED`) | Tracker or L3, respectively |

A *management tick* is a periodic check for [deletion](#7103-decision-order-and-effects). A predicted [coverage exit](#mdl-trk-covexit-v1) can end a track at any stage.

### 7.1.1 Inputs and outputs

The *scheduled track* is the track named by the job. For this track the job supplies an *own look*. The [host protects the track](08_resource_management.md#824-state-machine) from removal while the look runs. A **hit** means at least one detection was assigned to it during that look. An own look with no assignment to it counts as a **missed detection**, even if the sensor returned detections for other tracks.

At `LOOK_END` the tracker receives the [executed job data](../../src/control/control_api.hpp) (`LookExec`), the [sensor return](../../src/core/messages.hpp) (`LookReturn`) and the completion time. `SEARCH` consumes beam time without a sensor return, so it skips this call ([CH03 3.4](03_execution_semantics.md#34-one-closed-loop-cycle)).

| Group | Data for one completed look |
|---|---|
| Identity | `job`, `kind` (`INIT`, `CONFIRM` or `TRACK`) and `track` identify the job and scheduled track. Each detection has its own `id`. |
| Times | `t0_us` is $`s_J`$, `ts_us` is $`t_s`$ and the processing time is $`f_J`$. The corresponding outcome fields are `t_start_us`, `t_first_dwell_us` and `t_end_us`. Predict for a detection at its `t_meas_us`, which precedes delivery. |
| Look rule | `k` gives the number of dwells. The look rule is `BLAIR-OR` (one decision per dwell in each [range bin](06_radar_sensor_model.md#mdl-rad-detect-v1)) or `NCI` (noncoherent integration, one decision per bin from the sum). `threshold_lin` is its [linear threshold](08_resource_management.md#eq-08-028) $`\eta`$ or $`\eta_k`$, respectively. |
| Per dwell | Read `waveform` and the commanded `r_hat_m`, `b_hat_rad`, `e_hat_rad` over the first $`k`$ entries, identical across the look. Each `DwellReturn` gives `energy_j` in joules. |
| Detections | Use each dwell's `det` list for `BLAIR-OR` or the single `look_det` list for `NCI`, each in increasing bin order. Read the [measurement and uncertainties](#eq-07-002), `domain_warn` and `snr_lin` ($`\Re`$ or $`Z`$). |
| Outputs | The tracker reports assignments and updates, requests any further [host looks](08_resource_management.md#mdl-rrm-hostjob-v1), and supplies a [`LookOutcome` with a `TrackView`](../../include/pharos/track_view.hpp). |

### 7.1.2 Track state variables

Each live track carries the state below. Counts and totals start at zero. A prediction query starts from the latest fit or posterior and leaves it unchanged.

| State | What to retain |
|---|---|
| Identity and service settings | Track and cue IDs, creation time, status, tentative stage and confirmation time (−1 until confirmed). Retain the resolved class parameters, [noise scales](#eq-07-016), declared waveform and class dwell count `k_decl`. A different count on one job leaves the declaration unchanged. |
| Acquisition and confirmation | The fixes with their times and covariances, the [least-squares solution](#eq-07-037) and reference time, and counts of acquisition looks and fixes excluding the cue. For `M-OF-N` retain the confirmation look and hit counts. |
| Motion after acquisition | Posterior time $`t_{post}`$ and each mode's state, covariance and probability. Combine the modes for the six position and velocity components in the view. |
| Last update | The [gate statistic](#722-measurements-per-look) of the last update and the optional [`meas_last`](#7135-track_viewhpp-declarations) (measurement time, range and three standard deviations). |
| Existence and deletion | $`p`$ and its evidence time $`t_p`$ for confirmed tracks and during `CONFIRMING` under `EXISTENCE`. Save $`p`$ at confirmation. Retain the score drop for [score-based deletion](#eq-07-056). |
| Detection history | Own looks and hits, consecutive missed detections, updates from other tracks' looks, and first dwell start of the latest own look (`t_last_look_us`, initially −1). [SNR history](#7131-trackview) of own looks. |
| Detection probability | The estimator's sample window, waiting samples from consecutive missed detections, the fitted reference SNR and its lower bound ([7.9](#mdl-trk-pdest-v1)). |
| Lifetime totals | First and latest dispatch times, longest interval between successive starts (−1 until the second), maximum number of consecutive missed detections, beam time in µs, energy in joules and counts of canceled and discarded jobs. |

### 7.1.3 Event processing order

At the end of each look on a track (step 7 of [CH03 3.4](03_execution_semantics.md#34-one-closed-loop-cycle)), the tracker processes the whole return and then makes **one decision on the scheduled track**.

1. **Check** the reported angular uncertainty of every detection ([7.2.5](#725-variants-and-parameters)) and, under the experimental probabilistic association (`IPDA-PDA`), the type of look ([7.6.7](#767-experimental-ipda-pda)).
2. **Group** the detections by measurement time and complete steps 3 and 4 for each group in turn ([7.6.1](#761-principles)).
3. **Assign** the detections of the group by [global nearest neighbor](#764-association-for-one-dwell) (`GNN`) or [probabilistic association](#767-experimental-ipda-pda).
4. **Process assignments** in increasing track ID order, correcting each track with the measurements it can use ([7.6.5](#765-dwell-groups-and-updates)).
5. **Count the look** as a [hit or a missed detection](#711-inputs-and-outputs) of the scheduled track, once, even if the sensor returned nothing.
6. **Decide.** A tentative track follows the rules of [acquisition](#774-acquisition-look-outcome) or [confirmation](#mdl-trk-confirm-v1), which can request another look. A track that was confirmed before this look goes through the [deletion checks](#7101-primary-rules).
7. **Report.** Refresh the view of the track and form its [`LookOutcome`](#7132-lookoutcome). Emit the outcome and, for a missed detection, the hashed [`MISS` record](#7134-records-supplied-by-this-chapter). Queue the [completion hook](08_resource_management.md#86a2-hooks-and-timing) `HOOK_LOOK_COMPLETE` with that outcome for `TRACK` only, then carry out any [termination](#7103-decision-order-and-effects). Finally report the [associations](#7134-records-supplied-by-this-chapter).

**Counting the look (step 5).** The existence update must use the detection probability estimated before this look, so the current sample enters the estimator afterward. The order is the same for `INIT`, `CONFIRM` and `TRACK`.

1. Add one to `n_looks` and, for a hit, to `n_hits`. Set `t_last_look_us` to $`t_s`$ and append the look to `snr_hist`. Prepare the [sample](#792-look-samples) for the estimator.
2. If the track has an existence probability, take `pd_hat_used` from the current estimate and [update the probability](#782-update-timing) at $`t_s`$. For a confirmed track update the [score drop](#eq-07-056) as well.
3. Insert the sample into the estimator. Then set `consecutive_misses` to zero on a hit or add one on a missed detection.
4. Add the look to the [totals of the track](#7134-records-supplied-by-this-chapter).

A canceled or discarded job contributes only to the corresponding count on the live track.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-001"></a>REQ-TRK-001 | Tracking and track management shall not read truth types or `TruthSidecar`. | Zero matches for either world-header include prefix or the identifiers `TruthSidecar`, `TruthState` and `TargetId` in the scanned control sources and `track_view.hpp`. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]` [TST-TRK-001](#tst-trk-001) |
| <a id="req-trk-002"></a>REQ-TRK-002 | Tracking and track-management outputs shall depend only on the input event sequence and resolved configuration. | Two identical `SCN-BLAIR-T1` runs give equal [track stream digests](03_execution_semantics.md#382-canonical-encoding) and result hashes. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][determinism]` |
| <a id="req-trk-003"></a>REQ-TRK-003 | Track prediction queries shall leave track state unchanged. | With and without 100 calls to each of five planning functions before each of seven looks, final combined state, covariance and mode probabilities agree byte for byte. Existence probability and update time agree exactly. A separate check finds zero changed bytes in the IMM state after 101 predictions. | [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[tracker][manager]` and [test_imm.cpp](../../tests/unit/tracker/test_imm.cpp) `[tracker][TV-TRK-006]` |

## 7.2 Measurement model

<a id="mdl-trk-meas-v1"></a>
### MDL-TRK-MEAS-v1 Measurement model and covariance

The tracker predicts what the sensor would measure from a Cartesian state. The gate compares that prediction with the complete detection. After assignment, the extended Kalman filter (EKF) uses a local linear approximation to correct each mode with the selected coordinates.

#### 7.2.1 Measurement function

<a id="eq-07-001"></a>
**EQ-07-001 Predicted measurement and Jacobian** [D]

```math
\mathbf z_{\rm pred}=h(\mathbf x)=g_{BE}(\mathbf p),\qquad
\mathbf H=\frac{\partial h}{\partial\mathbf x}
=\begin{bmatrix}\mathbf H_p&\mathbf 0\end{bmatrix},\qquad
\mathbf H_p=\frac{\partial g_{BE}}{\partial\mathbf p}.
```

The [forward transform](04_coordinates_earth.md#eq-04-009) $`g_{BE}`$ uses only the position $`\mathbf p`$ in $`\mathbf x`$. Evaluate its [Jacobian](04_coordinates_earth.md#eq-04-031) at that position and append zero columns for every other state component. A detection gives $`\mathbf z`$ in the same order through `range_m`, `b_rad` and `e_rad`. There is no range-rate component.

The linear approximation omits the curvature of the range function. For example, take a small, zero-mean transverse position error on one axis at range $`r`$. If its standard deviation is $`r\theta`$, the omitted second-order contribution to mean range is about $`r\theta^2/2`$. At 100 km with $`\theta=10`$ mrad this term is 5 m [D].

<a id="eq-07-002"></a>
**EQ-07-002 Measurement covariance** [D]

```math
c_{BE}=(\rho_{BE}\hat\sigma_B)\hat\sigma_E,\qquad
\mathbf R=\begin{bmatrix}
\hat\sigma_r^2&0&0\\
0&\hat\sigma_B^2&c_{BE}\\
0&c_{BE}&\hat\sigma_E^2
\end{bmatrix}.
```

Square `sigma_r_m`, `sigma_b_rad` and `sigma_e_rad` for the diagonal. Use the reported angular correlation `rho_be` for $`\rho_{BE}`$ and copy the same product to both off-diagonal entries. The sensor supplies the [angular uncertainties](06_radar_sensor_model.md#eq-06-084) and any [correlation from coordinate conversion](06_radar_sensor_model.md#eq-06-053).

With the [range model](06_radar_sensor_model.md#mdl-rad-range-v1) variants `GATE-RELATIVE` (default) and `ABS-GRID` the sensor reports the center of a bin with the [uniform within-bin standard deviation](06_radar_sensor_model.md#eq-06-011) $`\Delta r/\sqrt{12}`$. With `SNR-GAUSS` it reports the deviation of [EQ-06-083](06_radar_sensor_model.md#eq-06-083), which depends on the observed SNR.

With the [relative grid](06_radar_sensor_model.md#eq-06-035), a return in the center bin has exactly the commanded range $`\hat r`$. A return in a different bin adds a signed multiple of $`\Delta r`$. Thus the error on the relative grid depends on the command. The filter treats the reported errors as independent across updates, including angular errors from successive dwells with the same pointing.

On the relative grid the filter can therefore state a smaller range error than it has. In a run with 60 aircraft on straight courses and one look per second, the RMS range error after an update was 22 m on the relative grid and 14 m on the fixed grid (`ABS-GRID`). The filter stated 16 m in both cases [D]. Every policy uses the same grid. The size of the effect also depends on the revisit interval and dwell count that the policy chooses.

<a id="eq-07-003"></a>
**EQ-07-003 Innovation** [A] to use the shortest bearing difference across the azimuth boundary

```math
\boldsymbol\nu=
\begin{bmatrix}
r-r_{\rm pred}\\
\mathrm{wrap}(B-B_{\rm pred})\\
E-E_{\rm pred}
\end{bmatrix}.
```

The subscript $`{\rm pred}`$ denotes a component of [EQ-07-001](#eq-07-001) for the prediction under consideration. Only the bearing difference wraps to $`(-\pi,\pi]`$ by [EQ-04-011](04_coordinates_earth.md#eq-04-011).

#### 7.2.2 Measurements per look

A single assignment can supply **three, two, one or no components**. For an ordinary [`GNN`](#mdl-trk-assoc-v1) update of a track with an IMM, first decide by [`tracker.meas.range_per_look`](#725-variants-and-parameters) whether to take range, then select the components below. Apply the rule separately to each track, including one updated from another track's look (an *opportunistic update*). Reset range use at the start of each look.

- `FIRST-DWELL` (default) takes range on the first assignment to that track, even if earlier dwells had no assignment. With common pointing, repeated detections in the same bin can give identical quantized ranges. Using the range once avoids counting those copies as independent [A] (ADR-0023). It also drops later ranges when the bin changes or `SNR-GAUSS` supplies separate noisy ranges.
- `ALL-DWELLS` takes range on every assignment. Under `NCI` the distinction disappears for `GNN`, which assigns at most one detection to a track in the single integrated group.

The sensor sets [`domain_warn`](06_radar_sensor_model.md#eq-06-052) when an angle estimate requires extrapolation or rescaling. The ordinary update omits both flagged angles [A] to avoid correcting direction with an unreliable measurement (ADR-0041).

| Take range? | `domain_warn` | Coordinates used | Effect |
|---|---|---|---|
| Yes | False | $`r,B,E`$ | Update with all three rows and mark range used. |
| Yes | True | $`r`$ | Update with the range row and mark range used. |
| No | False | $`B,E`$ | Update with both angular rows. |
| No | True | None | Leave the posterior and its time unchanged. |

Form the full [innovation](#eq-07-003) at the mode prediction, then select the indicated rows of $`\boldsymbol\nu`$ and $`\mathbf H`$ and the corresponding rows **and columns** of $`\mathbf R`$. [Section 7.13.5](#7135-track_viewhpp-declarations) specifies which measurement `meas_last` keeps.

Two paths have their own rules.

- **Acquisition.** Take the first unflagged own assignment as a complete fix. Skip flagged assignments and add no second fix, regardless of range use in the table.
- **Probabilistic association.** For the scheduled track, [EQ-07-035](#eq-07-035) uses all gated detections. A flagged hypothesis contributes its three-coordinate likelihood but keeps the predicted mode state and covariance. For reporting, [7.6.7](#767-experimental-ipda-pda) selects one *representative* detection.

**Which detection does a result describe?** The reported `nis` is the [combined gate statistic](#eq-07-032) $`d_c^2`$ for range, bearing and elevation. Its dimension `nis_dim` is 3 after every filter update. The [evaluator](11_evaluation_metrics.md#eq-11-021) receives the statistic over the components used in that update and divides it by their number (`m_dim`). For a full update the two statistics agree for the same detection. With probabilistic association, the evaluator uses all three coordinates of the representative, which can differ from the first gated detection.

| Result | Ordinary assignment | Probabilistic assignment to the scheduled track |
|---|---|---|
| `LookOutcome.nis` and the measurement in `looks.csv` | First own assignment in dwell order | Representative |
| `TrackView.nis_last` | Detection of the latest IMM correction | Representative |
| NIS sent to the evaluator for an IMM update | Detection of that update | Representative |
| `updates.csv` (detection ID, innovation and `nis`) and the hashed `UPDATE` record (detection ID and `nis`) | Detection of that update | First gated detection in bin order |

For example, **one look can give a hit and two updates without any complete measurement**. Take a three-dwell `BLAIR-OR` look on a confirmed track with `GNN` and `FIRST-DWELL`. Each dwell assigns one detection to it, with `domain_warn` true, false and true, respectively. The first supplies range, the second supplies both angles and the third supplies nothing. That gives one hit, two updates with `m_dim` 1 and 2, and no complete measurement. The outcome uses the first detection's NIS and the track retains the second's. With `SNR-GAUSS` and `ALL-DWELLS`, the second detection would also supply range and replace `meas_last` [D].

#### 7.2.3 First measurement

The cue supplies the first fix at `Cue.t_us`. Its range, bearing and elevation describe a search cell. Use a nominal covariance for the whole cell [A] because the tracker receives only the reported measurement.

<a id="eq-07-004"></a>
**EQ-07-004 Cue covariance for a uniform cell** [D]

```math
\mathbf R_0=\mathrm{diag}\left(
\frac{\Delta r_s^2}{12},\frac{s_B^2}{12},\frac{s_E^2}{12}\right).
```

Use the bin spacing $`\Delta r_s`$ of `Cue.search_waveform`. For `cue.beam_spacing_mode` = `DECLARED`, both angular widths $`s_B,s_E`$ equal `cue.beam_spacing_rad`. For `BEAMWIDTH`, look up the one-way widths at the **reported** angles using [7.0.1](#701-common-conventions). The generator uses the true angles, so the widths can differ. Square each spacing before dividing by 12.

#### 7.2.4 Converted measurement

[Least-squares initiation](#eq-07-037) fits Cartesian fixes. Convert each complete measurement, including the cue, and propagate its covariance to first order at the measured coordinates.

<a id="eq-07-005"></a>
**EQ-07-005 Cartesian converted measurement** [D]

```math
\mathbf y=g_{BE}^{-1}(\mathbf z),\qquad
\mathbf J=\left.\frac{\partial g_{BE}^{-1}}{\partial\mathbf z}\right|_{\mathbf z},
\qquad \mathbf R_y=(\mathbf J\mathbf R)\mathbf J^\top .
```

Use [EQ-04-010](04_coordinates_earth.md#eq-04-010) for position $`\mathbf y`$ in meters and [EQ-04-032](04_coordinates_earth.md#eq-04-032) for $`\mathbf J`$. Multiply $`\mathbf J\mathbf R`$ first, substituting $`\mathbf R_0`$ for the cue. Keep the resulting covariance $`\mathbf R_y`$ in m² without a symmetry or bias correction.

#### 7.2.5 Variants and parameters

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `tracker.meas.range_per_look` | — | Range use per track and look. `ALL-DWELLS` is experimental. | — | `enum{FIRST-DWELL, ALL-DWELLS}` | FIRST-DWELL | — | [Avoid counting repeated ranges](#722-measurements-per-look) (ADR-0023) | [A] | `REFERENCE` |

**Record of MDL-TRK-MEAS-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `SPHERICAL-EKF` (default, only variant) uses spherical measurements for each mode [D] + [P]. |
| Domain and errors | `ALL-DWELLS` requires `SNR-GAUSS` or configuration fails with `E-CFG` (`CFG_COMBINATION`). Before association require both reported angular standard deviations to be positive and finite, else `E-NUM` (`TRK_MEAS_SIGMA`). For the forward transform and its Jacobian require range at least 1 m (`E-NUM`, `GEO_R_MIN`). The Jacobian then requires horizontal range at least $`10^{-6}`$ times slant range (`E-NUM`, `GEO_ZENITH`). |
| Deviations | PRM-615 uses a uniform quantization model. PRM-625 permits SNR-dependent range uncertainty. |
| Code | [measurement.cpp](../../src/control/tracker/measurement.cpp) |
| Tests | [TV-TRK-005](#tv-trk-005), [TST-TRK-005](#tst-trk-005), [TST-TRK-006](#tst-trk-006) |
| Sources | Monopulse angular errors [P], [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.49)–(2.50), p. 2-12. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-004"></a>REQ-TRK-004 | With `FIRST-DWELL` the tracker shall use at most one range per track per look in ordinary filter updates. | Three assigned dwells give update dimensions 3, 2, 2, with one range. A separate flagged detection gives dimension 1 and gate dimension 3. | [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) and [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[tracker][manager]` |
| <a id="req-trk-005"></a>REQ-TRK-005 | The tracker shall construct the detection covariance from the reported standard deviations and angular correlation by [EQ-07-002](#eq-07-002). | For one input, three diagonal entries and the upper angular covariance match bit for bit. The angular pair is equal and the other two upper entries are zero. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]` |
| <a id="req-trk-006"></a>REQ-TRK-006 | Each cue angular variance shall equal the squared beam spacing on that axis divided by 12. | All three diagonal entries within $`10^{-15}`$ relative error in the covariance test. Exact equality for a cue with clipped bearing in the spacing test. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) and [test_init.cpp](../../tests/unit/tracker/test_init.cpp) `[tracker]` |

## 7.3 Filter motion models and process noise

<a id="mdl-trk-motion-v1"></a>
### MDL-TRK-MOTION-v1 Filter motion models and process noise

Each mode predicts motion over one interval. Its transition $`f_j`$ advances the mean, its Jacobian $`\mathbf F_j`$ propagates existing uncertainty and its process noise covariance $`\mathbf Q_j`$ adds uncertainty for motion the mode does not explain. The tracker adds the covariance without drawing a random acceleration.

#### 7.3.1 Mode states

The modes share position and velocity. Each keeps only the components below in its local state $`\mathbf x`$. The last column maps them into the [common state](#eq-07-018) used to compare modes.

| Mode | Local state in order | Dimension | Common indices |
|---|---|---|---|
| Constant velocity (`CV`) | $`\mathbf p,\mathbf v`$ | 6 | 0–5 |
| Constant turn (`CT`) | $`\mathbf p,\mathbf v,\omega`$ | 7 | 0–5, 9 |
| Constant acceleration (`CA`, experimental) | $`\mathbf p,\mathbf v,\mathbf a`$ | 9 | 0–8 |

Predict directly to the requested time $`t`$ from the latest fit time $`t_{ref}`$ during acquisition or $`t_{post}`$ thereafter. Use the elapsed seconds $`\Delta`$, or $`\Delta=0`$ for the same or an [earlier time](#7122-predicting-a-past-time).

#### 7.3.2 CV

`CV` advances position along a straight line. Under discrete white noise acceleration (`DWNA`), a single acceleration error acts throughout the interval. Use the same standard deviation $`\sigma_v`$ and independent errors on the three axes [A] so no direction is preferred. Successive intervals have independent errors.

<a id="eq-07-006"></a>
**EQ-07-006 CV transition** [D]

```math
\mathbf F_{CV}=
\begin{bmatrix}\mathbf I_3&\Delta\mathbf I_3\\\mathbf 0&\mathbf I_3\end{bmatrix},
\qquad \mathbf x^-=\mathbf F_{CV}\mathbf x .
```

<a id="eq-07-007"></a>
**EQ-07-007 CV process noise under `DWNA`** [P] + [D] for the per-axis input in [Kirubarajan and Bar-Shalom (2003)](C_references.md#kirubarajan2003kalman), eqs. (3)–(4), p. 1453

```math
\boldsymbol\Gamma=\begin{bmatrix}\Delta^2/2\\\Delta\end{bmatrix},
\qquad
\mathbf Q_{CV}=\sigma_v^2(\boldsymbol\Gamma\boldsymbol\Gamma^\top)\otimes\mathbf I_3 .
```

The two entries of $`\boldsymbol\Gamma`$ map an acceleration error into position and velocity. Compute the first as $`(\Delta\Delta)/2`$. For each pair of entries multiply them first, then multiply by $`\sigma_v\sigma_v`$. Copy the position–velocity term to both triangles.

**Revisit timing affects the assumed uncertainty.** The added velocity variance per second is $`\sigma_v^2\Delta`$ [D]. For example, start with zero covariance on one axis and use $`\sigma_v=1`$ m/s². One 2 s step gives 4 m² of position variance. Two successive 1 s steps without correction give only 2.5 m². The first step gives 0.25 m² of position variance, 0.5 m²/s of position–velocity covariance and 1 m²/s² of velocity variance. The second propagates these to $`0.25+2(0.5)+1`$ m² and adds another 0.25 m² [D]. A prediction query at 1 s does not split a 2 s step.

Continuous white noise acceleration (`CWNA`) integrates an intensity $`\tilde q`$ in m²/s³ over the interval. Its added velocity variance per second stays constant.

<a id="eq-07-008"></a>
**EQ-07-008 CV process noise under `CWNA`** [D]

```math
\mathbf Q_{CV}=\tilde q
\begin{bmatrix}
(\Delta^3/3)\mathbf I_3&(\Delta^2/2)\mathbf I_3\\
(\Delta^2/2)\mathbf I_3&\Delta\mathbf I_3
\end{bmatrix}.
```

In all `CWNA` blocks, build powers by successive multiplication by $`\Delta`$, divide by the indicated denominator, then multiply by the [intensity](#eq-07-017). Copy the upper triangle to the lower one.

#### 7.3.3 CT

`CT` rotates the horizontal velocity at a constant rate while keeping vertical velocity fixed. A positive $`\omega`$ turns from east toward north about the site's up axis. The turn plane stays parallel to the [site horizontal](04_coordinates_earth.md#425-rationale-and-approximation-error) even on a curved earth.

<a id="eq-07-009"></a>
**EQ-07-009 CT transition** [D]

```math
\begin{aligned}
p_E^-&=(p_E+s v_E)-c v_N, & v_E^-&=C_x v_E-S_x v_N,\\
p_N^-&=(p_N+c v_E)+s v_N, & v_N^-&=S_x v_E+C_x v_N,\\
p_U^-&=p_U+\Delta v_U, & v_U^-&=v_U,\qquad \omega^-=\omega .
\end{aligned}
```

Subscripts $`E,N,U`$ here denote axes. Put $`x=\omega\Delta`$, $`C_x=\cos x`$ and $`S_x=\sin x`$. Use these trigonometric functions for velocity at every angle. The position coefficients $`s,c`$ and their derivatives $`s',c'`$ with respect to $`\omega`$ need a separate calculation near zero to avoid cancellation.

<a id="eq-07-010"></a>
**EQ-07-010 CT coefficients and derivatives for $`\lvert x\rvert\ge 10^{-2}`$** [D]

```math
\begin{aligned}
h_x&=\sin(x/2), & b_x&=(2h_x)h_x,\\
s&=S_x/\omega, & c&=b_x/\omega,\\
s'&=(\Delta C_x)/\omega-S_x/(\omega\omega), &
c'&=(\Delta S_x)/\omega-b_x/(\omega\omega).
\end{aligned}
```

For $`\lvert x\rvert\lt 10^{-2}`$ use the following series in the same equation. Set $`x_2=xx`$, $`x_4=x_2x_2`$ and evaluate each parenthesis in the order shown.

```math
\begin{aligned}
s&=\Delta\big((1-x_2/6)+x_4/120\big),\\
c&=((x\Delta)/2)\big((1-x_2/12)+x_4/360\big),\\
s'&=\big(-((x\Delta)\Delta)/3\big)\big((1-x_2/10)+x_4/280\big),\\
c'&=((\Delta\Delta)/2)\big((1-x_2/4)+x_4/72\big).
\end{aligned}
```

To propagate covariance, start with $`\mathbf I_7`$ and replace only the entries below.

<a id="eq-07-011"></a>
**EQ-07-011 CT Jacobian at the input state** [D]

```math
\begin{aligned}
F_{0,3}&=s,& F_{0,4}&=-c,& F_{0,6}&=s'v_E-c'v_N,\\
F_{1,3}&=c,& F_{1,4}&=s,& F_{1,6}&=c'v_E+s'v_N,\\
F_{2,5}&=\Delta,\\
F_{3,3}&=C_x,& F_{3,4}&=-S_x,& F_{3,6}&=-\Delta(S_x v_E+C_x v_N),\\
F_{4,3}&=S_x,& F_{4,4}&=C_x,& F_{4,6}&=\Delta(C_x v_E-S_x v_N).
\end{aligned}
```

<a id="eq-07-012"></a>
**EQ-07-012 CT process noise** [A] to model errors in translation and turn rate independently

```math
\mathbf Q_{CT}=
\begin{bmatrix}\mathbf Q_{CV}(\Delta,\sigma_{v,CT})&\mathbf 0\\
\mathbf 0&q_{\omega\omega}\end{bmatrix},\qquad
q_{\omega\omega}=
\begin{cases}
(\sigma_\omega\sigma_\omega)(\Delta\Delta)&\mathrm{DWNA},\\
\tilde q_\omega\Delta&\mathrm{CWNA}.
\end{cases}
```

Take the position and velocity block from [EQ-07-007](#eq-07-007) or [EQ-07-008](#eq-07-008) with the `CT` acceleration scale, without rotating the noise input during the turn. Use the turn acceleration standard deviation $`\sigma_\omega`$ for the last component.

#### 7.3.4 CA (experimental)

`CA` advances position and velocity with constant acceleration on each axis. Its acceleration uncertainty can grow even when the estimated acceleration stays fixed.

<a id="eq-07-013"></a>
**EQ-07-013 CA transition** [D]

```math
\mathbf F_{CA}=
\begin{bmatrix}
\mathbf I_3&\Delta\mathbf I_3&(\Delta^2/2)\mathbf I_3\\
\mathbf 0&\mathbf I_3&\Delta\mathbf I_3\\
\mathbf 0&\mathbf 0&\mathbf I_3
\end{bmatrix},\qquad
\mathbf x^-=\mathbf F_{CA}\mathbf x .
```

<a id="eq-07-014"></a>
**EQ-07-014 CA process noise** [A] + [D] to allow for changes in acceleration

```math
\begin{aligned}
\boldsymbol\Gamma_3&=\begin{bmatrix}\Delta^2/2\\\Delta\\1\end{bmatrix},\\
\mathbf Q_{CA}^{\mathrm{DWNA}}&=\sigma_a^2(\boldsymbol\Gamma_3\boldsymbol\Gamma_3^\top)\otimes\mathbf I_3,\\
\mathbf Q_{CA}^{\mathrm{CWNA}}&=\tilde q_a
\begin{bmatrix}
\Delta^5/20&\Delta^4/8&\Delta^3/6\\
\Delta^4/8&\Delta^3/3&\Delta^2/2\\
\Delta^3/6&\Delta^2/2&\Delta
\end{bmatrix}\otimes\mathbf I_3 .
\end{aligned}
```

Use the product order of [EQ-07-007](#eq-07-007) with the acceleration increment standard deviation $`\sigma_a`$. Under `CWNA` the white jerk intensity $`\tilde q_a`$ in m²/s⁵ gives variance proportional to elapsed time.

#### 7.3.6 Process-noise magnitudes

At track creation derive the noise scales from the declared class. Its lateral and longitudinal acceleration limits $`a_{lat},a_{lon}`$ can act together, so the magnitude scale $`a_M`$ uses both. Only lateral acceleration sets the turn-rate scale $`\omega_M`$ at the class minimum speed $`v_{min}`$.

<a id="eq-07-016"></a>
**EQ-07-016 Class noise scales** [A] to give straight motion a smaller acceleration allowance than maneuvers in the default filter

```math
\begin{aligned}
a_M&=\sqrt{a_{lat}^2+a_{lon}^2},&
a_{CT}&=\begin{cases}a_M&\mathrm{TOTAL},\\a_{lon}&\mathrm{LON},\end{cases}\\
\sigma_{v,CV}&=\kappa_{CV}a_M,&
\sigma_{v,CT}&=\kappa_M a_{CT},\\
\sigma_a&=\kappa_M a_M,&
\omega_M&=a_{lat}/v_{min},\qquad \sigma_\omega=\omega_M/T_\omega .
\end{aligned}
```

The fractions $`\kappa_{CV}`$ and $`\kappa_M`$ scale the noise for straight motion and maneuvers, respectively, while $`T_\omega`$ sets the time scale for changes in turn rate. The experimental `LON` setting leaves lateral acceleration to the turn model and changes only the translational noise of `CT`. For `CV`, [acquisition](#eq-07-038) uses $`a_M`$ in place of $`\sigma_v`$, while the [single-mode filter](#747-parameters) uses its own setting.

<a id="eq-07-017"></a>
**EQ-07-017 Continuous noise intensities** [A] to match the discrete velocity, turn-rate and acceleration variances at a reference interval

```math
\tilde q=(\sigma_v\sigma_v)\Delta_{ref},\qquad
\tilde q_\omega=(\sigma_\omega\sigma_\omega)\Delta_{ref},\qquad
\tilde q_a=(\sigma_a\sigma_a)/\Delta_{ref}.
```

For example, the `aircraft` defaults below give $`a_M=\sqrt{68.64655^2+19.6133^2}\approx71.39349`$ m/s² to five decimal places. With fractions 0.02 and 0.5 the `CV` and `CT` acceleration scales are 1.42787 and 35.69674 m/s². The `CA` increment has the latter scale. Dividing 68.64655 m/s² by 251 m/s gives 0.27349 rad/s and dividing again by 2 s gives 0.13675 rad/s². Selecting `LON` changes the `CT` acceleration scale to 9.80665 m/s² [D]. Use unrounded values throughout.

#### 7.3.7 Parameters

Replace `<class>` with the class name. Where a cell has two lines, the second applies to `aircraft`. For another class, [inherit or supply](00_document_guide.md#07-parameter-tables) every value with no default. A class inheriting from `aircraft` must also satisfy its ranges. The acceleration defaults use $`g_0=9.80665`$ m/s².

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_class.<class>.a_lat_max_mps2` | $`a_{lat}`$ | Maximum lateral acceleration | m/s² | `float64` | None<br>68.64655 | (0, 1000]<br>(0, 200] | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1, $`7g_0`$ | [P] | `REFERENCE` |
| `track_class.<class>.a_lon_max_mps2` | $`a_{lon}`$ | Maximum longitudinal acceleration | m/s² | `float64` | None<br>19.6133 | (0, 1000]<br>(0, 200] | Blair and Watson, p. 4-1, $`2g_0`$ | [P] | `REFERENCE` |
| `track_class.<class>.v_min_mps` | $`v_{min}`$ | Minimum speed | m/s | `float64` | None<br>251.0 | (0, 8000]<br>(0, 2000] | Match the lower initial speed in the [target group](10_scenarios.md#1037-target-group-schema) | [A] | `REFERENCE` |
| `track_class.<class>.v_max_mps` | $`v_{max}`$ | Maximum speed | m/s | `float64` | None<br>457.0 | (0, 8000]<br>(0, 3000] | Use target 3's initial speed as the upper limit, Blair and Watson, p. 4-2 | [A] | `REFERENCE` |
| `track_class.<class>.cv_sigma_frac` | $`\kappa_{CV}`$ | `CV` fraction | — | `float64` | None<br>0.02 | (0, 1] | Keep noise small in straight flight (ADR-0022) | [A] | `REFERENCE` |
| `track_class.<class>.man_sigma_frac` | $`\kappa_M`$ | `CT` and `CA` fraction | — | `float64` | None<br>0.5 | (0, 2]<br>[0.5, 1] | Allow larger deviations during maneuvers (ADR-0022) | [A] | `REFERENCE` |
| `track_class.<class>.omega_tau_s` | $`T_\omega`$ | Turn-rate change time | s | `float64` | None<br>2.0 | (0, 60] | Allow a change of order $`\omega_M`$ over this time (ADR-0022) | [A] | `REFERENCE` |
| `track_class.<class>.ct_sigma_basis` | — | `CT` acceleration basis, `LON` experimental | — | `enum{TOTAL, LON}` | TOTAL | — | Allow both acceleration components in the translational error (ADR-0022) | [A] | `REFERENCE` |

The following internal constant has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Reference interval $`\Delta_{ref}`$ | 1.0 s | Match the two noise models at one second by [EQ-07-017](#eq-07-017) [A]. |

**Record of MDL-TRK-MOTION-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `DWNA` (default) applies a discrete disturbance per step. `CWNA` (validation only) integrates continuous noise. |
| Domain and errors | Missing required class values give `E-CFG` (`CFG_REQUIRED`). A minimum speed above the maximum gives `E-CFG` (`CFG_CROSS_KEY`). |
| Deviations | PRM-701 supplies class limits to the tracker for each cue. |
| Code | [motion.cpp](../../src/control/tracker/motion.cpp) |
| Tests | [TV-TRK-003](#tv-trk-003), [TV-TRK-004](#tv-trk-004), [TV-TRK-022](#tv-trk-022), [TST-TRK-007](#tst-trk-007), [TST-TRK-008](#tst-trk-008) |
| Sources | Horizontal coordinated turn [B], [Li and Jilkov (2003)](C_references.md#li2003survey1). An example of a low-noise `CV` mode [P] is [Watson and Blair (1994)](C_references.md#watson1994tracking), p. 164. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-007"></a>REQ-TRK-007 | At track creation the tracker shall derive the class noise scales from the class parameters by [EQ-07-016](#eq-07-016). | Exact equality for six values with the `aircraft` defaults and for the `CT` and `CA` acceleration scales with `LON`. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]` |
| <a id="req-trk-008"></a>REQ-TRK-008 | The `CT` transition shall use the series of [EQ-07-010](#eq-07-010) when $`\lvert\omega\Delta\rvert\lt 10^{-2}`$. | Relative error at most $`10^{-10}`$ for all four coefficients at four nonzero points. At zero turn rate and 1 s all values agree exactly, including the negative zero of $`s'`$. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker][TV-TRK-004]` |

## 7.4 IMM

<a id="mdl-trk-imm-v1"></a>
### MDL-TRK-IMM-v1 IMM filter

The IMM keeps a separate estimate for each possible motion mode. Before prediction each mode takes a weighted mixture of the previous estimates, allowing for a change of motion since the last update. A measurement then corrects each prediction and changes the weights according to how well the modes predicted it. The tracker combines the results into one position and velocity estimate.

#### 7.4.1 Mode sets

The variant name lists the active modes in calculation order. The choices are `CV-CT` (default), `CV-CA`, `CV-CT-CA` or `CV`. For `CV-CT`, $`n_M=2`$ with `CV` first and `CT` second. Throughout this section number modes from 1 to $`n_M`$ and accumulate each sum over modes from zero in that order. Component indices still start at 0.

<a id="eq-07-018"></a>
**EQ-07-018 Union state and selection matrices** [A] to identify like components across modes of different dimensions

```math
\mathbf s=(\mathbf p^\top,\mathbf v^\top,\mathbf a^\top,\omega)^\top\in\mathbb R^{10},
\qquad \mathbf x_j=\mathbf E_j\mathbf s,\qquad
\mathbf P_j=\mathbf E_j\mathbf P_s\mathbf E_j^\top .
```

For each mode, $`\mathbf E_j`$ selects the rows of $`\mathbf I_{10}`$ given by the ordered index set $`\mathcal I_j`$ in [7.3.1](#731-mode-states). Apply the selection to both axes of a common covariance $`\mathbf P_s`$.

**Initialization.** When acquisition succeeds, [EQ-07-039](#eq-07-039) fills the common state, and each mode takes its part of it.

#### 7.4.2 Mode transitions

The transition probability $`\Pi_{ij}`$ gives the chance of ending the interval in mode $`j`$ given a start in mode $`i`$. For two or more modes, a continuous-time Markov chain (CTMC) makes this probability depend on elapsed time. The mean time spent in mode $`i`$ before leaving it is the sojourn time $`T_i^s`$.

<a id="eq-07-019"></a>
**EQ-07-019 Mode transition matrix** [D] + [A] to give all other modes equal chances at a switch

```math
G_{ii}=-1/T_i^s,\qquad G_{ij}=1/\big((n_M-1)T_i^s\big)\quad(i\ne j),
\qquad \boldsymbol\Pi(\Delta)=\exp(\mathbf G\Delta).
```

For three modes, form each off-diagonal rate as $`1/(2T_i^s)`$ and use [EQ-03-032](03_execution_semantics.md#eq-03-032) with generator $`\mathbf G`$. With two modes use the following closed form.

<a id="eq-07-020"></a>
**EQ-07-020 Two-mode transition** [D]

```math
\begin{aligned}
G_\Sigma&=G_{12}+G_{21},\qquad \varphi=-\mathrm{expm1}(-G_\Sigma\Delta),\\
b_{12}&=(G_{12}/G_\Sigma)\varphi,\qquad b_{21}=(G_{21}/G_\Sigma)\varphi,\\
\boldsymbol\Pi&=\begin{bmatrix}1-b_{12}&b_{12}\\ b_{21}&1-b_{21}\end{bmatrix}.
\end{aligned}
```

Here $`G_{12},G_{21}`$ are the two exit rates. [EQ-03-031](03_execution_semantics.md#eq-03-031) gives the order of operations.

<a id="eq-07-022"></a>
**EQ-07-022 Initial mode probabilities** [D]

```math
\mu_j^{(0)}=T_j^s\bigg/\sum_i T_i^s .
```

This stationary distribution gives the default `CV-CT` probabilities $`(0.75,0.25)`$ from sojourn times of 30 s and 10 s. A transition alone leaves that distribution unchanged in exact arithmetic [D].

#### 7.4.3 Mixing

Mixing supplies the starting state for each destination mode. First predict the probability of every destination. Then, for one destination at a time, find how much each previous mode contributes, mix the estimates and predict that mode. Use the same previous posterior for all destinations.

<a id="eq-07-023"></a>
**EQ-07-023 Mixing probabilities** [D]

```math
\bar c_j=\sum_i\Pi_{ij}\mu_i,\qquad
\mu^-_j=\bar c_j,\qquad
\mu_{i\mid j}=(\Pi_{ij}\mu_i)/\bar c_j .
```

Here $`\mu_i`$ is the previous mode probability, $`\bar c_j`$ the predicted probability and $`\mu_{i\mid j}`$ the conditional weight of source $`i`$ given destination $`j`$. Use the predicted probabilities as computed, without renormalizing.

For each pair of modes identify the shared components $`\mathcal C=\mathcal I_i\cap\mathcal I_j`$ and the components missing from the source $`\mathcal U=\mathcal I_j\setminus\mathcal I_i`$. Use common indices to identify entries in the local states. Drop any component outside the destination.

<a id="eq-07-024"></a>
**EQ-07-024 Conversion from source to destination** [A] to keep the source estimate on shared components without inventing cross-covariances

```math
\begin{aligned}
\tilde{\mathbf x}_{i\to j}[\mathcal C]&=\mathbf x_i[\mathcal C],&
\tilde{\mathbf P}_{i\to j}[\mathcal C,\mathcal C]&=\mathbf P_i[\mathcal C,\mathcal C],\\
\tilde{\mathbf P}_{i\to j}[\mathcal C,\mathcal U]&=\mathbf 0,&
\tilde{\mathbf P}_{i\to j}[\mathcal U,\mathcal C]&=\mathbf 0 .
\end{aligned}
```

Complete the converted state and covariance with the following blocks. When source and destination are the same, retain the entire posterior including its cross-covariances.

| Mixing rule | $`\tilde{\mathbf x}_{i\to j}[\mathcal U]`$ | $`\tilde{\mathbf P}_{i\to j}[\mathcal U,\mathcal U]`$ |
|---|---|---|
| `AUGMENT-OWN` | Destination's previous $`\mathbf x_j[\mathcal U]`$ | Destination's entire previous $`\mathbf P_j[\mathcal U,\mathcal U]`$ |
| `ZERO-FILL` | $`\mathbf 0`$ | Diagonal, with $`\varsigma_a`$ for each acceleration or $`\varsigma_\omega`$ for turn rate, from [7.4.7](#747-parameters) |

<a id="eq-07-025"></a>
**EQ-07-025 Mixed initial conditions** [D]

```math
\begin{aligned}
\mathbf x^0_j&=\sum_i\mu_{i\mid j}\tilde{\mathbf x}_{i\to j},\qquad
\mathbf d_{i\to j}=\tilde{\mathbf x}_{i\to j}-\mathbf x^0_j,\\
\mathbf P^0_j&=\sum_i\mu_{i\mid j}
\left(\tilde{\mathbf P}_{i\to j}+\mathbf d_{i\to j}\mathbf d_{i\to j}^\top\right).
\end{aligned}
```

Finish the mean before computing differences $`\mathbf d_{i\to j}`$. Each covariance entry includes the spread of the source means. Add the product of the two differences to the source covariance entry before multiplying by the weight. Use this same order for the two combinations below.

For example, **mixing can increase uncertainty even if both modes have the same variance**. Use the default sojourn times, probabilities 0.75 and 0.25, and $`\Delta=1`$ s. For destination `CT`, [EQ-07-020](#eq-07-020) gives $`\Pi_{12}\approx0.03120667`$ and $`\Pi_{22}\approx0.90637999`$. The `CV` weight is $`w=0.75\Pi_{12}/0.25\approx0.09362001`$. With east positions 100 and 120 m and both variances 4 m², the mixed mean is $`100w+120(1-w)\approx118.13`$ m. The variance is $`4+w(1-w)(120-100)^2\approx37.94`$ m² [D].

#### 7.4.4 Prediction

Each mode now advances its own mixed state by the [motion model](#mdl-trk-motion-v1). Use the combined prediction for [pointing](08_resource_management.md#mdl-rrm-pointing-v1) and for the [combined gate statistic](#eq-07-032).

<a id="eq-07-026"></a>
**EQ-07-026 Per-mode prediction** [D]

```math
\mathbf x^-_j=f_j(\mathbf x^0_j,\Delta),\qquad
\mathbf P^-_j=\mathrm{sym}\left((\mathbf F_j\mathbf P^0_j)\mathbf F_j^\top+\mathbf Q_j\right).
```

Evaluate the Jacobian $`\mathbf F_j`$ at $`\mathbf x^0_j`$. After adding process noise, $`\mathrm{sym}`$ replaces each off-diagonal pair by $`0.5(P_{ab}+P_{ba})`$ and leaves the diagonal unchanged.

<a id="eq-07-027"></a>
**EQ-07-027 Combined prediction** [D]

```math
\begin{aligned}
\hat{\mathbf x}^-&=\sum_j\mu^-_j\mathbf x^-_{j,6},\qquad
\boldsymbol\delta_j^-=\mathbf x^-_{j,6}-\hat{\mathbf x}^-,\\
\mathbf P^-&=\sum_j\mu^-_j
\left(\mathbf P^-_{j,6}+\boldsymbol\delta_j^-(\boldsymbol\delta_j^-)^\top\right).
\end{aligned}
```

The subscript $`j,6`$ denotes the first six components (indices 0–5) of mode $`j`$ and their covariance block. Combine only those components. Neither combination applies a further symmetry correction.

#### 7.4.5 Update

For an ordinary assignment with at least one [selected component](#722-measurements-per-look), correct every mode using those components. Evaluate [EQ-07-001](#eq-07-001) and [EQ-07-003](#eq-07-003) at each mode's prediction. Let $`m_{dim}`$ count the selected components. The subscript $`{\rm sel}`$ restricts the innovation, Jacobian and noise covariance to those components.

<a id="eq-07-028"></a>
**EQ-07-028 Per-mode EKF update** [D]

```math
\begin{aligned}
\mathbf U_j&=\mathbf P^-_j\mathbf H_{j,\rm sel}^\top,\qquad
\mathbf S_{j,\rm sel}=\mathbf H_{j,\rm sel}\mathbf U_j+\mathbf R_{\rm sel},\qquad
\mathbf K_j=\mathbf U_j\mathbf S_{j,\rm sel}^{-1},\\
\mathbf x_j^+&=\mathbf x^-_j+\mathbf K_j\boldsymbol\nu_{j,\rm sel},\qquad
\mathbf A_j=\mathbf I-\mathbf K_j\mathbf H_{j,\rm sel},\\
\mathbf P_j^+&=\mathrm{sym}\left((\mathbf A_j\mathbf P^-_j)\mathbf A_j^\top+
(\mathbf K_j\mathbf R_{\rm sel})\mathbf K_j^\top\right).
\end{aligned}
```

The [Joseph update](03_execution_semantics.md#eq-03-030) gives the order of these operations. Retain the lower Cholesky factor $`\mathbf L_j`$ of $`\mathbf S_{j,\rm sel}`$ for the likelihood.

<a id="eq-07-029"></a>
**EQ-07-029 Mode log likelihood** [D]

```math
\begin{aligned}
\mathbf y_{j,\rm sel}&=\mathbf L_j^{-1}\boldsymbol\nu_{j,\rm sel},\qquad
d_{j,\rm sel}^2=\sum_a y_{j,{\rm sel},a}^2,\qquad
\ln\det\mathbf S_{j,\rm sel}=2\sum_a\ln L_{j,aa},\\
\ln\Lambda_j&=(-0.5d_{j,\rm sel}^2-0.5\ln\det\mathbf S_{j,\rm sel})-(0.5m_{dim})\,\mathtt{LN\_2PI}.
\end{aligned}
```

Use [EQ-03-029](03_execution_semantics.md#eq-03-029) with the retained factor to obtain the whitened innovation $`\mathbf y_{j,\rm sel}`$. Here $`d_{j,\rm sel}^2`$ measures the fit on the update components and `LN_2PI` represents $`\ln(2\pi)`$. For [probabilistic association](#eq-07-035), use that rule's mode posterior and substitute $`\ln D_j`$ for $`\ln\Lambda_j`$ below.

<a id="eq-07-030"></a>
**EQ-07-030 Mode probability update** [D] + [A] to keep a mode available after an unlikely observation

```math
\begin{aligned}
w_j&=\ln\bar c_j+\ln\Lambda_j,\qquad e_j=\exp(w_j-\max_i w_i),\\
\tilde\mu_j&=e_j\bigg/\sum_i e_i,\qquad
\check\mu_j=\max(\tilde\mu_j,\mu_{floor}),\qquad
\mu_j^+=\check\mu_j\bigg/\sum_i \check\mu_i .
\end{aligned}
```

Subtract the largest log weight before exponentiating. Normalize once, apply the [floor](#747-parameters), then normalize again. The floor applies before the second division, so a final weight can be slightly below it.

<a id="eq-07-031"></a>
**EQ-07-031 Combined posterior** [D]

```math
\begin{aligned}
\hat{\mathbf x}^+&=\sum_j\mu_j^+\mathbf x^+_{j,6},\qquad
\boldsymbol\delta_j^+=\mathbf x^+_{j,6}-\hat{\mathbf x}^+,\\
\mathbf P^+&=\sum_j\mu_j^+
\left(\mathbf P^+_{j,6}+\boldsymbol\delta_j^+(\boldsymbol\delta_j^+)^\top\right).
\end{aligned}
```

Report this six-component estimate with the update. Keep the individual posteriors and weights for the next cycle.

#### 7.4.6 Procedure

A prediction query and a filter correction share the first two steps. Only a correction changes the posterior.

1. For a correction, check $`t_{meas}\ge t_{post}`$ before predicting. Form the interval by [7.3.1](#731-mode-states) using the measurement time for a correction or the requested time for a query.
2. Compute the transition matrix, stopping on failure, and all $`\bar c_j`$. For each destination, convert each source and compute its conditional weight, then mix and predict before moving to the next destination. With a single mode, predict directly from its posterior and keep its probability equal to 1 in step 4. Combine the predictions. A query ends here.
3. For a correction, update each mode and calculate its log likelihood before advancing to the next. Stop at the first numerical failure. For [probabilistic association](#767-experimental-ipda-pda), use the corresponding hypothesis update instead.
4. Compute the posterior probabilities and set the posterior time to $`t_{meas}`$. Require every mode probability, state component and covariance entry to be finite.
5. On success replace the posterior and form [EQ-07-031](#eq-07-031) for the record.

#### 7.4.7 Parameters

Only the sojourn times of active modes enter the transition matrix. For `ZERO-FILL` use the specified variances, including the rounded decimal for turn rate. The default converts 100 (deg/s)² to rad²/s² as $`100(\pi/180)^2`$ to 12 significant digits [D].

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `tracker.imm.sojourn_cv_s` | $`T_{CV}^s`$ | Mean time in `CV` | s | `float64` | 30.0 | [1, 3600] | Give straight motion the longest duration (ADR-0022) | [A] | `REFERENCE` |
| `tracker.imm.sojourn_ct_s` | $`T_{CT}^s`$ | Mean time in `CT` | s | `float64` | 10.0 | [1, 3600] | Model turns as shorter than straight segments (ADR-0022) | [A] | `REFERENCE` |
| `tracker.imm.sojourn_ca_s` | $`T_{CA}^s`$ | Mean time in `CA` for `CV-CA` and `CV-CT-CA` | s | `float64` | 10.0 | [1, 3600] | Give both maneuver modes the same duration (ADR-0022) | [A] | `REFERENCE · experimental` |
| `tracker.imm.mixing` | — | Conversion rule, `ZERO-FILL` for validation only | — | `enum{AUGMENT-OWN, ZERO-FILL}` | AUGMENT-OWN | — | Preserve the destination's estimate of missing components (ADR-0701) | [A] | `REFERENCE` |
| `tracker.imm.zero_fill_var_omega_rad2ps2` | $`\varsigma_\omega`$ | `ZERO-FILL` turn-rate variance | rad²/s² | `float64` | 0.0304617419787 | (0, 10] | [MathWorks (2026)](C_references.md#mw-switchimm), `switchimm` variance and [MathWorks (2026)](C_references.md#mw-constturn), `constturn` units | [P] + [D] | `REFERENCE` |
| `tracker.imm.zero_fill_var_acc_m2ps4` | $`\varsigma_a`$ | `ZERO-FILL` acceleration variance | m²/s⁴ | `float64` | 100.0 | (0, 1e6] | [MathWorks (2026)](C_references.md#mw-switchimm), `switchimm` | [P] | `REFERENCE` |
| `tracker.imm.single_cv_sigma_mps2` | $`\sigma_v`$ | Single-mode acceleration noise standard deviation | m/s² | `float64` | None; required if `MDL-TRK-IMM-v1 = CV` | (0, 500] | Set noise independently in single-mode validation (ADR-0701) | [A] | `REFERENCE` |

The following internal constant has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Mode probability floor $`\mu_{floor}`$ | 1.0e-9 | Keep mixing denominators positive in [EQ-07-023](#eq-07-023) [A]. |

**Record of MDL-TRK-IMM-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `CV-CT` (default) combines straight motion and turns. `CV-CA` (experimental) pairs straight motion with acceleration. `CV-CT-CA` (experimental) includes both maneuvers. `CV` (validation only) runs one EKF. |
| Domain and errors | A correction earlier than the posterior gives `E-NUM` (`TRK_OOSM`). Failed numerical routines use the [CH03 status mapping](03_execution_semantics.md#inf-num-v1), including `NUM_CHOL_PIVOT`, `NUM_LU_PIVOT` and `NUM_DOMAIN` (`E-NUM`). A nonfinite value in the final check gives `E-NUM` (`NONFINITE`). |
| Numerical method | [INF-NUM-v1](03_execution_semantics.md#inf-num-v1) N1 for solves and innovation statistics, N2 for the Joseph update and N3 for transitions. |
| Deviations | PRM-009 uses the actual prediction interval for mode transitions. PRM-010 uses the destination's posterior for missing components by default. |
| Code | [imm.cpp](../../src/control/tracker/imm.cpp) |
| Tests | [TV-TRK-002](#tv-trk-002), [TV-TRK-006](#tv-trk-006), [TV-TRK-007](#tv-trk-007), [TST-TRK-009](#tst-trk-009), [TST-TRK-010](#tst-trk-010) |
| Sources | IMM algorithm [B], [Blom and Bar-Shalom (1988)](C_references.md#blom1988interacting). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-009"></a>REQ-TRK-009 | The filter shall compute the mode transition matrix for the prediction interval by [EQ-07-019](#eq-07-019). | Each entry within $`10^{-10}`$ absolute error at six intervals for two modes and at 1 s for three modes. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker][TV-TRK-002][TST-TRK-009]` |
| <a id="req-trk-010"></a>REQ-TRK-010 | With `ZERO-FILL` and CTMC transitions the filter shall reproduce the [TV-TRK-006](#tv-trk-006) reference sequence. | Six updates with unrounded turn-rate fill variance. Tolerance $`10^{-9}`$, absolute for predicted and posterior mode probabilities, relative for standard deviations, turn rate and combined NIS on the selected components. Each combined state error is at most $`10^{-9}\max(1,\lvert x_{ref}\rvert)`$ for reference component $`x_{ref}`$. | [test_imm.cpp](../../tests/unit/tracker/test_imm.cpp) `[tracker][TV-TRK-006][TV-TRK-007]` |

## 7.6 Gating and association

At the end of an `INIT`, `CONFIRM` or `TRACK` look, the tracker decides which track, if any, gets each detection. The **gate** tests each track and detection pair for consistency. The default rule, *global nearest neighbor* (`GNN`), chooses among the pairs that pass, so a track can pass the gate and receive nothing.

### 7.6.1 Principles

The [echo model](06_radar_sensor_model.md#mdl-rad-multitgt-v1) determines which tracks enter association for each group, including groups with false alarms.

- With `SUPERPOSE-ALL` (default), consider every live track in increasing ID order, including tentative tracks, confirmed tracks awaiting admission and tracks that cannot use what they win. Under `GNN` the [scheduled track](#711-inputs-and-outputs) has no priority.
- With `OWN-ECHO`, consider only the scheduled track.

The sensor returns detections in increasing [bin order](06_radar_sensor_model.md#mdl-rad-lookcomb-v1) for each measurement time. The look rule determines how to group them for assignment.

| Look rule | One assignment problem for each nonempty group | Prediction time |
|---|---|---|
| `NCI` | All integrated detections together | The group's [measurement time](06_radar_sensor_model.md#eq-06-014) |
| `BLAIR-OR` | One dwell's detections, in dwell order | That dwell's measurement time |

Complete the corrections for one group before gating the next so that each dwell uses the latest estimates. A look without detections has no group.

<a id="mdl-trk-gate-v1"></a>
### MDL-TRK-GATE-v1 $`\chi^2`$ gate

The gate compares a detection with the measurement predicted for a track. It uses range, bearing and elevation even when fewer components can enter the update. The *gate form* selects the prediction for this comparison. It can use each mode's prediction (`MODE-UNION`, default), the combined prediction (`COMBINED`) or the combined prediction with the mode innovation covariance of largest determinant (`COMMON-MAX`).

Predict each track at the group's `t_meas_us`. During acquisition use [EQ-07-038](#eq-07-038). After initialization the IMM supplies the combined prediction of [EQ-07-027](#eq-07-027) and, where needed, the individual mode predictions of [EQ-07-026](#eq-07-026). Evaluate the [measurement function and Jacobian](#eq-07-001) at the combined prediction first, then at each required mode prediction in mode order. For a past time see [7.12.2](#7122-predicting-a-past-time).

**Exact gate.** Test each track against every detection in the group. Compute the combined statistic first for each pair so the records use the same definition of NIS across gate forms.

<a id="eq-07-032"></a>
**EQ-07-032 Combined-prediction statistic and threshold** [D]

```math
\begin{aligned}
\boldsymbol\nu_c &= \mathbf z-h(\hat{\mathbf x}^-),&
\mathbf S_c &= \mathbf H(\mathbf P^-\mathbf H^\top)+\mathbf R,\\
d_c^2 &=\boldsymbol\nu_c^\top\mathbf S_c^{-1}\boldsymbol\nu_c,&
P_\gamma &=F_{\chi^2_3}(\gamma_3).
\end{aligned}
```

Here $`\mathbf z=(r,B,E)^\top`$ and $`\mathbf R`$ belong to the detection. Use the predicted state $`\hat{\mathbf x}^-`$, its covariance $`\mathbf P^-`$ and the Jacobian $`\mathbf H`$ there. Wrap the bearing difference by [EQ-07-003](#eq-07-003). For both the exact test and the [coarse range test](#eq-07-033), form $`\mathbf P^-\mathbf H^\top`$ first and multiply on the left by $`\mathbf H`$. This gives the projected covariance whose range entry the coarse gate uses. Add $`\mathbf R`$ for the exact test and factor the lower triangle of the sum without symmetrizing it.

The threshold $`\gamma_3`$ is the value of `tracker.gate.gamma`. At the default threshold of 16, the nominal mass $`P_\gamma`$ under a chi-square distribution with three degrees of freedom is about 0.998866 [D]. The probability of assigning a detection also depends on the gate form and competing tracks. The [existence calculation](#eq-07-042) has its own probability $`P_G`$.

<a id="eq-07-064"></a>
**EQ-07-064 Per-mode and per-variant gate statistics** [D] + [A] to admit a measurement consistent with any one mode under the default `MODE-UNION` rule (ADR-0704)

```math
\begin{aligned}
\boldsymbol\nu_j &= \mathbf z-h(\mathbf x^-_j),&
\mathbf S_j &=\mathbf H_j(\mathbf P^-_j\mathbf H_j^\top)+\mathbf R,\\
d_j^2 &=\boldsymbol\nu_j^\top\mathbf S_j^{-1}\boldsymbol\nu_j,&
j_{\min}&=\arg\min_j d_j^2,\qquad j_{\max}=\arg\max_j\ln\det\mathbf S_j .
\end{aligned}
```

```math
d_g^2=
\begin{cases}
d^2_{j_{\min}} & \text{MODE-UNION},\\
d^2_c & \text{COMBINED},\\
\boldsymbol\nu_c^\top\mathbf S_{j_{\max}}^{-1}\boldsymbol\nu_c
  & \text{COMMON-MAX}.
\end{cases}
\qquad \text{Pass if and only if } d_g^2\le\gamma_3 .
```

For `COMBINED` or a track with only one prediction, skip the mode calculations and use $`d_g^2=d_c^2`$ and $`\mathbf S_g=\mathbf S_c`$. The deciding mode is `NONE`, so the update event omits the mode and the separate gate statistic. This includes every track still in acquisition.

Otherwise repeat [EQ-07-032](#eq-07-032) in increasing mode order with each mode's state $`\mathbf x^-_j`$, covariance $`\mathbf P^-_j`$ and Jacobian $`\mathbf H_j`$. Break either tie by choosing the lower mode index. The deciding mode $`j_g`$ is $`j_{\min}`$ for `MODE-UNION` and $`j_{\max}`$ for `COMMON-MAX`. Use its covariance $`\mathbf S_g=\mathbf S_{j_g}`$ in the cost. For `COMMON-MAX`, solve again with this factor and the **combined** innovation.

For both mode-based forms also accumulate the mixture density $`\bar N`$ of [EQ-07-044](#eq-07-044), even for pairs that fail.

A wide mode gate can admit a neighbor's detection even when $`d_c^2>\gamma_3`$. In [tests with one target initially 200 to 760 m behind the other](../validation.md#what-is-not-validated), the default gate was compared with `COMBINED` at $`\gamma_3\approx11.34`$. Some upper confidence bounds on the increases in failure probability and track swaps per run exceeded their limits.

**Coarse gate.** Before the exact test, a range test drops only tracks that cannot pass with any detection of the group. It saves time and leaves the assignment unchanged ([REQ-TRK-013](#req-trk-013)).

Take the smallest and largest *measured* ranges $`r_{\min},r_{\max}`$ and the largest range variance $`R^{\max}_{rr}`$ from the detections' [measurement covariances](#eq-07-002). For each prediction let $`\hat r_l`$ be its predicted range and $`S^p_{l,rr}`$ the range variance before adding measurement noise. Subscript $`l`$ denotes the combined prediction $`c`$ or a mode $`j`$.

<a id="eq-07-033"></a>
**EQ-07-033 Range-interval candidate condition** [D]

```math
\boldsymbol\nu^\top\mathbf S^{-1}\boldsymbol\nu
\ \ge\ \frac{\nu_r^2}{S_{rr}},
\qquad
\lvert r_{\rm det}-\hat r_l\rvert>\sqrt{\gamma_3 S_{rr}}
\ \Longrightarrow\
\boldsymbol\nu^\top\mathbf S^{-1}\boldsymbol\nu>\gamma_3 .
```

Here $`\boldsymbol\nu`$ is the innovation, $`\nu_r=r_{\rm det}-\hat r_l`$ its range component, $`\mathbf S`$ its positive definite covariance and $`\gamma_3`$ the three-coordinate gate threshold. The range term is the first square in the [Cholesky calculation](03_execution_semantics.md#eq-03-029). The other two squares are nonnegative.

In real arithmetic a center $`\hat r_l`$ passes the range test exactly when the interval $`[r_{\min},r_{\max}]`$ comes within $`\sqrt{\gamma_3(V+R^{\max}_{rr})}`$ of it, with the variance $`V`$ from the table below. The steps compare the first square with $`\gamma_3`$ instead, because comparing rounded interval endpoints in binary64 can discard a passing pair.

1. A center $`\hat r_l`$ in the closed interval $`[r_{\min},r_{\max}]`$ passes this test. Otherwise take the nearer endpoint $`r_{\rm near}`$.
2. For the prediction variance $`V`$ in the table, form $`V+R^{\max}_{rr}`$, take the square root, then divide $`r_{\rm near}-\hat r_l`$ by that root. Multiply the quotient by itself.
3. Reject this center only if the square is finite and **strictly greater** than $`\gamma_3`$. The nearest range and largest variance give a lower bound on the first square for any detection in the group [D].

| Gate form | Center and $`V`$ to test | Drop the track when |
|---|---|---|
| `MODE-UNION` with two or more modes | $`\hat r_j,S^p_{j,rr}`$ for each mode $`j`$ | Every mode fails |
| `COMBINED`, or just one prediction under any form | $`\hat r_c,S^p_{c,rr}`$ | The combined prediction fails |
| `COMMON-MAX` with two or more modes | $`\hat r_c,\max_j S^p_{j,rr}`$ | Even the largest mode variance fails |

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `tracker.gate.gamma` | $`\gamma_3`$ | Maximum passing statistic | — | `float64` | 16.0 | [6.25, 21.11] | Use the benchmark's three-coordinate threshold across forms for comparison (ADR-0704), [Kirubarajan et al. (1998)](C_references.md#kirubarajan1998immpdaf), p. 1118, eq. (16) | [P] + [A] | `REFERENCE` |

**Record of MDL-TRK-GATE-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `MODE-UNION` (default) tests each mode separately. `COMBINED` (validation) uses the combined prediction [A] as a reference for comparison. `COMMON-MAX` (experimental) centers a mode-sized gate on the combined prediction [A] to test a common gate. |
| Domain and errors | A nonpositive or NaN Cholesky pivot stops the run with `E-NUM` (`NUM_CHOL_PIVOT`). After factorization, a nonfinite covariance, innovation, factor, statistic or log determinant gives `E-NUM` (`NONFINITE`), as does a nonfinite mixture density or second-solve statistic. The source is `TRACKER` for association and `TRACK_MGMT` for the [cue check](#772-cue-handling-cue-ls). |
| Numerical method | [N1](03_execution_semantics.md#3101-n1-linalg-basic-linear-algebra) for the factor, squared distance and log determinant. |
| Deviations | PRM-011 keeps the log determinant out of the distance threshold. PRM-703 allows separate mode gates in place of one common gate. |
| Code | [gate.cpp](../../src/control/tracker/gate.cpp), [track_manager.cpp](../../src/control/trackmgmt/track_manager.cpp) |
| Tests | [TV-TRK-001](#tv-trk-001), [TV-TRK-029](#tv-trk-029), [TV-TRK-030](#tv-trk-030), [TV-TRK-031](#tv-trk-031), [TV-TRK-032](#tv-trk-032), [TV-TRK-033](#tv-trk-033), [TST-TRK-011](#tst-trk-011), [TST-TRK-013](#tst-trk-013) |
| Sources | Common gate sized by the highest-noise model [P], [Kirubarajan et al. (1998)](C_references.md#kirubarajan1998immpdaf), pp. 1120–1121. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-011"></a>REQ-TRK-011 | The tracker shall compare $`d_g^2`$ with $`\gamma_3`$ and retain $`d_c^2`$ independently of gate form. | At 16, equality passes and the next larger binary64 statistic fails. Exact gate decisions in [TV-TRK-029](#tv-trk-029) through [TV-TRK-032](#tv-trk-032) and exact pairs in [TV-TRK-033](#tv-trk-033). Bitwise equality of the two statistics for the tested `COMBINED` update. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp), [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) and [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TST-TRK-011]` |
| <a id="req-trk-013"></a>REQ-TRK-013 | Range screening shall preserve the assignment obtained by gating all [candidate tracks](#761-principles). | Zero groups with differing assignments in the 300-target case for `MODE-UNION` and `COMBINED`. Both boundary pairs retained and assigned, and zero passing pairs lost on random dwells, for all three forms. | [test_candidate_reduction.cpp](../../tests/unit/tracker/test_candidate_reduction.cpp) and [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TST-TRK-013]` |

<a id="mdl-trk-assoc-v1"></a>
### MDL-TRK-ASSOC-v1 Measurement-to-track association

`GNN` assigns at most one detection per group to each track and at most one track to each detection. It minimizes the total cost of the matches and of leaving tracks or detections unmatched. The [probabilistic variant](#767-experimental-ipda-pda) changes how the scheduled track takes detections.

#### 7.6.2 `GNN` cost matrix

Construct a square matrix $`\mathbf C`$ of order $`n_T+n_D`$, where $`n_T`$ counts tracks left by the coarse gate and $`n_D`$ counts detections in the group. Each track gets a column of its own for taking no detection. Each detection gets a row of its own for going to no track.

| Indices from zero | First block | Second block |
|---|---|---|
| Rows | Tracks in increasing track ID order | One row per detection in increasing bin order |
| Columns | Detections in increasing bin order | One column per track in increasing track ID order |

<a id="eq-07-034"></a>
**EQ-07-034 Padded assignment problem** [D] + [A] to charge separately for each unmatched track and detection (ADR-0029)

```math
\begin{aligned}
C_{ij}&=
\begin{cases}
d^2_{g,ij}+\ell_{ij} & d^2_{g,ij}\le\gamma_3,\\
C_{\rm big} & \text{otherwise},
\end{cases}\\
C_{i,n_D+i}&=c_0,\qquad C_{n_T+j,j}=c_0,\qquad
C_{n_T+j,n_D+i}=0 .
\end{aligned}
```

Here $`0\le i\lt n_T`$ indexes tracks and $`0\le j\lt n_D`$ indexes detections. Set every unspecified entry to $`C_{\rm big}`$.

The following internal constant has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| $`C_{\rm big}`$ | $`10^{300}`$ | Exclude a failed pair or any other unspecified assignment. |

Use $`d^2_{g,ij}`$ and the deciding covariance $`\mathbf S_{g,ij}`$ from [EQ-07-064](#eq-07-064). The cost setting determines the added term $`\ell_{ij}`$ and the charge $`c_0`$ for one unmatched object.

| `tracker.assoc.cost` | $`\ell_{ij}`$ | $`c_0`$ |
|---|---|---|
| `MAHAL` (default) | $`0`$ | $`f_c\gamma_3`$ |
| `MAHAL-LOGDET` (experimental) | $`\ln(\det\mathbf S_{g,ij}/\det\mathbf R_j)`$ | $`(\gamma_3+L_{\max})/2`$ |

For `MAHAL`, $`f_c`$ is the configured fraction. Its default makes the largest passing cost equal to the cost of leaving both objects unmatched. For `MAHAL-LOGDET`, set $`L_{\max}`$ to the largest added term among **passing pairs only**. Dividing by the detection covariance determinant makes the ratio dimensionless.

For each determinant start at 1 and multiply by the square of each Cholesky diagonal entry in increasing index order. Divide the completed products before taking the logarithm. If either product or the quotient is zero or nonfinite, use $`\ln\det\mathbf S_{g,ij}-\ln\det\mathbf R_j`$ instead, doubling each sum of diagonal logarithms separately.

#### 7.6.3 Assignment algorithm

Pass $`\mathbf C`$ to [CH03 N10](03_execution_semantics.md#31011-n10-munkres-assignment). Use its scan order and exact zero tests to resolve ties. In the first $`n_T`$ rows, return only pairs whose selected column is below $`n_D`$ and whose statistic passes the gate.

**A boundary pair can pass and remain unmatched.** One track and one detection at $`d_g^2=\gamma_3=16`$ with the default `MAHAL` fraction $`f_c=0.5`$ give rows $`(16,8)`$ and $`(8,0)`$. Both permutations cost 16. After row reduction N10 first marks the second column of the first row. N10 leaves both objects unmatched [D].

#### 7.6.4 Association for one dwell

Start with the [candidate tracks](#761-principles) and detections of this group, after any [PDA reservation](#767-experimental-ipda-pda). The following order determines which pairs reach the solver and which predictions to keep.

1. Return no pairs if either input list is empty. Otherwise apply the [coarse gate](#eq-07-033) in track order. Return no pairs if no track survives.
2. For `MAHAL-LOGDET`, factor **every** detection covariance in bin order before testing any pair.
3. For each remaining track, scan detections in bin order. Compute the [exact gate](#eq-07-064) and, for `MAHAL-LOGDET`, the added term. After testing all pairs, return no pairs if none passed.
4. Build [EQ-07-034](#eq-07-034) with **all** surviving rows and all detection columns, including those with no passing pair. Solve once by [7.6.3](#763-assignment-algorithm).

For each assigned pair keep the following values from **before** the update. When later calculations need the first assignment of the look, keep the first such pair in group order for that track.

| Values at association | Where they enter |
|---|---|
| Detection ID, $`\mathbf z`$, $`d_c^2`$, $`d_g^2`$ and deciding mode if any | Update and association records, including the two statistics when a mode decides |
| $`\boldsymbol\nu_c,\mathbf S_c`$ and its log determinant, and $`\bar N`$ when a mode decides | Innovation records and target density in [EQ-07-044](#eq-07-044) |
| Combined predicted position, commanded bearing and elevation, waveform, threshold and dwell count | Signal estimate for another track's look and [false-alarm density](#eq-07-036) |

**Example. A less precise prediction can win.** With the inputs of [TV-TRK-027](#tv-trk-027), both tracks pass. The default cost favors the wider prediction because it scales the residuals by the uncertainty. The log determinant changes the winner [D].

Take one group with one detection $`(100{,}010,0.3036,0.0505)`$ and standard deviations $`(26,0.0015,0.0015)`$. Tuples give range in m, then bearing and elevation in rad. Use one prediction per track at the measurement time, A before B in ID order, diagonal prediction and measurement covariances in these coordinates, $`\gamma_3=11.3448667301`$ and $`f_c=0.5`$.

| Track | Predicted measurement | Predicted standard deviations before measurement noise | Range term | $`d_g^2`$ | Log term |
|---|---|---|---|---|---|
| A | $`(100{,}000,0.300,0.050)`$ | $`(20,0.001,0.001)`$ | 0.092937 | 4.157552 | 1.200262 |
| B | $`(100{,}060,0.305,0.050)`$ | $`(300,0.010,0.010)`$ | 0.027571 | 0.049184 | 12.531836 |

For A the first term is $`10^2/(20^2+26^2)`$. Both range terms pass the coarse test. Adding the two analogous angle terms gives the full statistic. With just one detection, a match costs the pair cost plus $`c_0`$ for the other track. Leaving all three objects unmatched costs $`3c_0`$.

| Cost | $`c_0`$ | Match A | Match B | No match |
|---|---|---|---|---|
| `MAHAL` | 5.672433 | 9.829986 | **5.721618** | 17.017300 |
| `MAHAL-LOGDET` | 11.938351 | **17.296166** | 24.519372 | 35.815054 |

#### 7.6.5 Dwell groups and updates

After the assignment of a group, first record, in bin order, the [detections that no track received](#766-opportunistic-updates-and-unassociated-detections). Then visit the tracks that received one in increasing ID order. A detection keeps the use in the table even if none of its components can enter the update.

| Recipient | Use in `detections.csv` | Action |
|---|---|---|
| Scheduled track in `ACQUIRE` | `OWN` | Apply the [one-fix rule](#774-acquisition-look-outcome). |
| Scheduled track with a filter | `OWN` | Correct the filter with the [components of 7.2.2](#722-measurements-per-look). |
| Another track with a filter, if opportunistic updates are enabled | `OPPORTUNISTIC` | Use the ordinary update, then apply [7.6.6](#766-opportunistic-updates-and-unassociated-detections). |
| Any other recipient | `CONSUMED` | Leave the track unchanged. No other track can take the detection. |

Under `OWN-ECHO` only the first two rows apply. Detections the scheduled track does not receive remain unassigned (`NONE`).

Each correction follows [7.4.6](#746-procedure) at the measurement time of the group. Report each [update](#7134-records-supplied-by-this-chapter) before proceeding to the next track. For a later group in the same look, predict from the latest posterior. Its gate supplies a new innovation and covariance even when the two groups have the same measurement time.

#### 7.6.6 Opportunistic updates and unassociated detections

An opportunistic update changes a track's estimate without adding an own look. With `OWN-ECHO`, `n_opp` and `n_opp_updates` stay zero regardless of `tracker.assoc.opportunistic`.

With `SUPERPOSE-ALL` and `tracker.assoc.opportunistic` set to `ON` (the defaults), correct the track with the [selected components](#722-measurements-per-look) of every detection it receives. After the first group of the look in which it receives one, do the following once.

1. If the track maintains [existence probability](#782-update-timing), apply the hit rule at this group's measurement time.
2. Reset `consecutive_misses` and the [score drop](#eq-07-056) to zero. Apply the [refit rule](#792-look-samples) without adding a sample for this look.
3. Increment `n_opp` for the recipient and `n_opp_updates` for the look. Leave the recipient's own look count, hit count, last own look time and confirmation counts unchanged.

Refresh the recipient's view after each group in which it receives a detection. Only an own look triggers a [confirmation decision](#mdl-trk-confirm-v1).

An **unassigned detection** starts no track. [7.13.4](#7134-records-supplied-by-this-chapter) gives the record.

#### 7.6.7 Experimental `IPDA-PDA`

Once the scheduled track has a filter, probabilistic data association (PDA) combines **all** its gated detections into one update. Each detection represents a separate hypothesis about which return came from the target. One further hypothesis allows for none of them to be the target measurement.

1. At configuration, require false alarms `ON`, opportunistic updates `OFF` and a compatible maximum dwell count under the [CH06 association constraints](06_radar_sensor_model.md#mdl-rad-fa-v1). At look end, after checking the angular standard deviations, stop with `E-NUM` (`TRK_PDA_LOOK`) for a `BLAIR-OR` look of two or more dwells if the scheduled track is `CONFIRMING` or `CONFIRMED`.
2. Use ordinary `GNN` for an acquisition look. Only with `SUPERPOSE-ALL` can another track consume a detection.
3. For the scheduled track in `CONFIRMING` or `CONFIRMED`, test every detection directly by [EQ-07-064](#eq-07-064) with its own covariance. Reserve all passing detections in bin order for that track. This **gate set** is the same for every mode.
4. Remove the scheduled track even if its gate set is empty, along with any detections in that set. Run [7.6.4](#764-association-for-one-dwell) on the remaining candidates and detections, preserving order. With `OWN-ECHO` no candidates remain, so every detection outside the gate set is unassigned. Follow [7.6.5](#765-dwell-groups-and-updates) for unassigned detections and recipient order. At the scheduled track's turn, replace component selection with steps 5–7. An empty gate set gives a missed detection and no filter update.
5. For a nonempty gate set, check the posterior time as in [7.4.6](#746-procedure). Predict to measurement time, obtain [the detection probability](#eq-07-053) for the commanded look, then compute [EQ-07-036](#eq-07-036) in bin order. Apply [EQ-07-035](#eq-07-035) per mode and use $`\ln D_j`$ as the mode log likelihood in [EQ-07-030](#eq-07-030).
6. Set the posterior time to measurement time and check the posterior for finiteness before accepting it. Accumulate the factor $`\bar D`$ for [EQ-07-044](#eq-07-044) in mode order using the **predicted** probabilities and the same $`D_j`$. The set counts as one hit.
7. Choose the detection of smallest $`d_g^2`$ as the **representative**, keeping the first bin on a tie. Its signal statistic enters `y_dwell[0]`, the [SNR history](#7131-trackview) and the estimator sample. [7.2.2](#722-measurements-per-look) says where its `nis` appears and [7.13.5](#7135-track_viewhpp-declarations) when it replaces `meas_last`.

The evaluator receives one update with `m_dim` equal to 3. [Section 7.13.4](#7134-records-supplied-by-this-chapter) gives the events and records for the set.

<a id="eq-07-035"></a>
**EQ-07-035 Per-mode PDA probabilities and update with detection-specific covariance**, [Bar-Shalom et al. (2005)](C_references.md#barshalom2005pda), secs. 2 and 4.3.2 [P] for the hypothesis mixture, [D] for separate covariances

```math
\begin{aligned}
\boldsymbol\nu_{ij}&=\mathbf z_i-h(\mathbf x^-_j),&
\mathbf S_{ij}&=\mathbf H_j(\mathbf P^-_j\mathbf H_j^\top)+\mathbf R_i,\\
N_{ij}&=\mathcal N(\boldsymbol\nu_{ij};\mathbf 0,\mathbf S_{ij}),&
a_0&=1-\hat P_D P_G,\\
a_{ij}&=\frac{\hat P_D N_{ij}}{\rho_{FA,i}},&
D_j&=a_0+\sum_{i=1}^{n_g} a_{ij},\\
\beta_{0j}&=\frac{a_0}{D_j},&
\beta_{ij}&=\frac{a_{ij}}{D_j}.
\end{aligned}
```

Here $`n_g`$ is the number of detections in the gate set, $`i=1,\ldots,n_g`$ indexes them and $`j`$ indexes modes. The detection probability estimate for the look $`\hat P_D`$ and the [assumed association probability](#eq-07-042) $`P_G`$ are common to all modes. The false-alarm density $`\rho_{FA,i}`$ depends on detection $`i`$. Use the mode Jacobian at $`\mathbf x^-_j`$ and wrap the bearing innovation. Evaluate $`N_{ij}`$ by exponentiating the three-coordinate [Gaussian log likelihood](03_execution_semantics.md#eq-03-029).

The weights compare each target hypothesis with the hypothesis that every return is a false alarm. Assume a Poisson process of false alarms [A] to express this comparison in terms of the local density. Canceling the common false-alarm likelihood leaves the factor $`D_j`$ [D]. The target likelihood uses the reported covariance. There is no separate likelihood term for observed signal strength.

For each mode in increasing order, compute the unnormalized weight $`a_{ij}`$ and the corresponding state and covariance $`(\mathbf x_{ij},\mathbf P_{ij})`$ in bin order. The hypotheses are alternatives, so all start from the **same prediction**.

| Hypothesis | State and covariance |
|---|---|
| $`i=0`$, no target measurement | $`(\mathbf x^-_j,\mathbf P^-_j)`$ |
| Detection $`i`$, `domain_warn` clear | [EQ-07-028](#eq-07-028) with this detection's $`\mathbf R_i`$ and all three components |
| Detection $`i`$, `domain_warn` set | Keep $`(\mathbf x^-_j,\mathbf P^-_j)`$, including no range correction. Keep the three-coordinate likelihood [A] so the hypotheses use the same measurement space. |

Starting at $`a_0`$, add the detection weights to obtain $`D_j`$. Check that it is finite and positive before dividing to obtain the probabilities $`\beta_{ij}`$. Then match the mean and covariance of the hypotheses, starting with hypothesis zero and adding terms in bin order.

```math
\begin{aligned}
\mathbf x_j &=\sum_{i=0}^{n_g}\beta_{ij}\mathbf x_{ij},\qquad
\mathbf d_{ij}=\mathbf x_{ij}-\mathbf x_j,\\
\mathbf P_j&=\mathrm{sym}\left(\sum_{i=0}^{n_g}\beta_{ij}
(\mathbf P_{ij}+\mathbf d_{ij}\mathbf d_{ij}^{\top})\right),
\qquad \ln\Lambda_j=\ln D_j .
\end{aligned}
```

Finish the mean before computing offsets $`\mathbf d_{ij}`$. The second term inside the parentheses accounts for the spread of the hypothesis means. Symmetrize only after the sum.

**False-alarm density.** Both `GNN` existence updates with false alarms `ON` and the PDA weights need a density per meter and per radian squared. Approximate range as uniform over one bin [A] to convert the probability of a noise detection in a bin into a density. The [sensor](06_radar_sensor_model.md#mdl-rad-fa-v1) reports the bin center.

For a look of $`k`$ dwells, $`k^{st}`$ counts the dwells in one detection statistic, $`\eta^{st}`$ is its [actual threshold](08_resource_management.md#eq-08-028) and $`n_t`$ counts decisions per bin.

| Rule | $`k^{st}`$ | $`\eta^{st}`$ | $`n_t`$ |
|---|---|---|---|
| `NCI` | $`k`$ | $`\eta_k`$ | 1 |
| `BLAIR-OR` | 1 | $`\eta`$ | $`k`$ |

<a id="eq-07-036"></a>
**EQ-07-036 Measurement-space false-alarm density** [D] + [A] to approximate the angular spread at a single representative noise power (PRM-702)

```math
\begin{aligned}
\bar\Re_{FA}&= k^{st}+\frac{\eta^{st} t_{\rm last}}{S_{\rm sum}},&
\sigma_{FA,a}&=\frac{1+k^{st}/(2\bar\Re_{FA})}{k_m^a\sqrt{2\bar\Re_{FA}}},\\
\delta_B&=\mathrm{wrap}(B-\hat B),&
\delta_E&=E-\hat E,\\
k_m^B&=k_{m0}\cos\hat B,&
k_m^E&=k_{m0}\cos(\hat E-e_b).
\end{aligned}
```

```math
\begin{aligned}
\phi(x,\sigma)&=\frac{\exp(-0.5((x/\sigma)(x/\sigma)))}{\sigma\sqrt{2\pi}},\\
\rho_{FA}(\mathbf z)&=
\left(\frac{Q(k^{st},\eta^{st})}{\Delta r}\,\phi(\delta_B,\sigma_{FA,B})\right)
\phi(\delta_E,\sigma_{FA,E}).
\end{aligned}
```

Use [CH03 N4](03_execution_semantics.md#eq-03-033) at $`(k^{st},\eta^{st})`$. Its finite series gives the last term $`t_{\rm last}`$ and sum $`S_{\rm sum}`$. Compute the gamma upper tail $`Q`$ as the exponential of the returned log tail, using $`\exp(-\eta^{st})`$ directly for one dwell. The conditional mean noise power above threshold is $`\bar\Re_{FA}`$, which reduces to $`1+\eta^{st}`$ for one dwell.

Use the commanded angles $`(\hat B,\hat E)`$, face tilt $`e_b`$ and [broadside slope](06_radar_sensor_model.md#eq-06-050) $`k_{m0}`$. Wrap only bearing by [EQ-07-003](#eq-07-003). For each axis $`a`$ the density uses the linear slope even with a nonlinear sensor conversion. Divide the tail probability by the waveform bin width $`\Delta r`$, multiply by the bearing density and then by the elevation density.

**Test-only gate bypass.** `TrackerHooks::gate_bypass` exists only in the [hook build](14_verification_validation.md#1412-test-levels). [CH14 14.5.1](14_verification_validation.md#1451-truth-guided-harness) gives its rule.

#### 7.6.8 Parameters

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `tracker.assoc.opportunistic` | — | Allow updates from other tracks' looks. No effect on association with `OWN-ECHO`. `OFF` is experimental and required for `IPDA-PDA`. | — | `enum{ON, OFF}` | ON | — | Use available neighbor observations (ADR-0029) | [A] | `REFERENCE` |
| `tracker.assoc.nonassign_cost_frac` | $`f_c`$ | Unmatched charge as a fraction of the gate threshold for `MAHAL` | — | `float64` | 0.5 | (0, 1] | Balance a boundary match against two unmatched objects ([EQ-07-034](#eq-07-034)) | [A] | `REFERENCE` |
| `tracker.assoc.cost` | — | Pair cost in `GNN`. `MAHAL-LOGDET` is experimental. | — | `enum{MAHAL, MAHAL-LOGDET}` | MAHAL | — | Rank pairs by the statistic already used for gating (ADR-0029) | [A] | `REFERENCE` |

**Record of MDL-TRK-ASSOC-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `GNN` (default) resolves competition jointly [A] to keep assignments exclusive. `IPDA-PDA` (experimental) reserves the scheduled track's gate set [A] to allow for uncertain association (ADR-0029). |
| Domain and errors | A false-alarm density that cannot be calculated or is not positive stops either method with `E-NUM` (`TRK_PDA_RHO`). A failed $`D_j`$ check gives `E-NUM` (`TRK_PDA_D`) and a nonfinite PDA posterior gives `E-NUM` (`NONFINITE`). The [pivot rule](#mdl-trk-gate-v1) also applies to measurement and hypothesis covariances. |
| Numerical method | [N2](03_execution_semantics.md#3102-n2-joseph-covariance-update) for each corrected hypothesis. |
| Deviations | PRM-702 concentrates the false-alarm angle density around the pointing direction. |
| Code | [association.cpp](../../src/control/tracker/association.cpp), [track_manager.cpp](../../src/control/trackmgmt/track_manager.cpp) |
| Tests | [TV-TRK-008](#tv-trk-008), [TV-TRK-021](#tv-trk-021), [TV-TRK-023](#tv-trk-023), [TV-TRK-027](#tv-trk-027), [TV-TRK-028](#tv-trk-028), [TV-TRK-033](#tv-trk-033), [TST-TRK-012](#tst-trk-012), [TST-TRK-013](#tst-trk-013), [TST-TRK-014](#tst-trk-014), [TST-TRK-017](#tst-trk-017) |
| Sources | Assignment [B], [Munkres (1957)](C_references.md#munkres1957algorithms). Shared gate [P], [Bar-Shalom et al. (2005)](C_references.md#barshalom2005pda), sec. 4.3.1. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-012"></a>REQ-TRK-012 | When any pair passes, `GNN` shall minimize the total cost of [EQ-07-034](#eq-07-034). | Absolute cost error at most $`10^{-9}`$ against exhaustive search for 2,000 `MAHAL` matrices with 1–6 tracks and 1–6 detections. Exact pairs in [TV-TRK-008](#tv-trk-008) and exact winners for both costs in [TV-TRK-027](#tv-trk-027). | [test_assoc.cpp](../../tests/unit/tracker/test_assoc.cpp) `[tracker]`, `[TV-TRK-008]`, `[TV-TRK-027]` |
| <a id="req-trk-014"></a>REQ-TRK-014 | The tracker shall count a missed detection only for the scheduled track of an executed look. | After two acquisition looks per track and three alternating pairs of tracking looks, both tracks have five own looks and their consecutive missed detection counts are 3 and 0. An opportunistic update resets 3 to 0 with the look count still 5. | [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[tracker][manager]` |
| <a id="req-trk-026"></a>REQ-TRK-026 | `IPDA-PDA` shall use each detection's covariance in its likelihood, correct only unflagged hypotheses and combine the posteriors by [EQ-07-035](#eq-07-035). | In the three [TV-TRK-028](#tv-trk-028) cases, posterior components and standard deviations agree to the largest of $`10^{-9}`$ relative, $`10^{-6}`$ absolute in component units and 1.0000001 times half the last printed unit. In [TV-TRK-023](#tv-trk-023) the two mode probabilities and $`\bar D`$ agree to $`10^{-9}`$ relative. | [test_pda.cpp](../../tests/unit/tracker/test_pda.cpp) `[TV-TRK-028]`, `[TV-TRK-023]` |

## 7.7 Initiation and confirmation

### 7.7.1 Track lifetime

This section specifies the two tentative stages of a track, acquisition (`ACQUIRE`) and confirmation (`CONFIRMING`). [7.1](#71-scope-and-boundaries) gives all stages, their jobs and how each stage ends. The host supplies the [`INIT` and `CONFIRM` jobs](08_resource_management.md#mdl-rrm-hostjob-v1).

<a id="mdl-trk-init-v1"></a>
### MDL-TRK-INIT-v1 Track initiation and initial state

Initiation fits position and velocity to a sequence of position reports and gives each filter mode its initial state and covariance. A **fix** is one measurement included in the fit.

#### 7.7.2 Cue handling (`CUE-LS`)

The tracker receives a [cue](05_target_models.md#mdl-tgt-cue-v1) with a measurement time, range, bearing, elevation, search waveform and track class, but no target identity. Its `cue_id` counts from zero in processing order.

1. Form the cue measurement and its covariance $`\mathbf R_0`$ by [EQ-07-004](#eq-07-004), using the **reported** angles for beamwidth-based spacing.
2. To check for a possible duplicate, compare the cue against **every** live track in increasing ID order at cue time. Use [EQ-07-032](#eq-07-032) with $`\mathbf R_0`$ and the combined prediction, including [EQ-07-038](#eq-07-038) for tracks still in acquisition. In every gate form, a match for this check means $`d_c^2\le\gamma_3`$.
3. Create a track even when the check finds a match. Assign the next track ID starting at 1, take the cue's class and set the creation time to the current time. Fit the cue alone by [EQ-07-037](#eq-07-037) and store `cue_id` as `source_id`.
4. If at least one track matched, issue one `W-CUEDUP` with the **new** track ID. Retain the new track and all existing tracks [A] because nearby targets can each supply a cue (ADR-0033). In every case, queue `TRACK_INIT` for the current microsecond and refresh the view.

On [`TRACK_INIT`](03_execution_semantics.md#322-queued-events), record initiation with cause `CUE` and notify the evaluator before requesting the first `INIT` look. Thereafter, refit as soon as a look adds a [qualifying fix](#774-acquisition-look-outcome), so the result can affect the next dwell of the same look.

#### 7.7.3 Least-squares initiation

Fit a straight line through the fixes by weighted least squares. Each fix's converted covariance sets its weight. Use the latest fix time $`t_{ref}=t_{n_f}`$ as the origin. Index the cue by 0 and the $`n_f`$ acquisition fixes by 1 through $`n_f`$.

<a id="eq-07-037"></a>
**EQ-07-037 Fixes and normal equations** [D] + [A] for a velocity prior that keeps the fit defined with only one observation

```math
\begin{aligned}
\mathbf y_i&=g_{BE}^{-1}(\mathbf z_i),&
\mathbf R_{y,i}&=(\mathbf J_i\mathbf R_i)\mathbf J_i^\top,\\
\Delta_i&=(t_i-t_{ref})/10^6,&
\mathbf M_i&=[\,\mathbf I_3\quad\Delta_i\mathbf I_3\,].
\end{aligned}
```

```math
\begin{aligned}
\mathbf Y &=
\sum_{i=0}^{n_f}\mathbf M_i^\top\mathbf R_{y,i}^{-1}\mathbf M_i+
\begin{bmatrix}
\mathbf 0&\mathbf 0\\
\mathbf 0&(f_v v_{\max})^{-2}\mathbf I_3
\end{bmatrix},\\
\mathbf Y\hat{\mathbf x}_{LS}&=
\sum_{i=0}^{n_f}\mathbf M_i^\top\mathbf R_{y,i}^{-1}\mathbf y_i,\qquad
\mathbf P_{LS}=\mathbf Y^{-1}.
\end{aligned}
```

Convert each measurement $`\mathbf z_i`$ and covariance $`\mathbf R_i`$ by [EQ-07-005](#eq-07-005). The design matrix $`\mathbf M_i`$ maps the fitted position and velocity $`\hat{\mathbf x}_{LS}=[\mathbf p;\mathbf v]`$ at $`t_{ref}`$ to position at $`t_i`$. Convert each signed time difference from µs to seconds.

The velocity prior has mean zero and standard deviation $`f_v v_{\max}`$ on each axis. The fraction $`f_v`$ scales the class maximum speed $`v_{\max}`$. With only the cue, the position is $`\mathbf y_0`$, the velocity is zero and the two diagonal covariance blocks are $`\mathbf R_{y,0}`$ and $`(f_v v_{\max})^2\mathbf I_3`$ with zero cross-covariance [D]. The fit adds no process noise.

The straight-line model omits acceleration. For example, at a constant acceleration of magnitude $`a_M\approx71.39349`$ m/s² (the `aircraft` class default), displacement from the initial constant-velocity trajectory is $`a_M\Delta^2/2`$. For observations 0.1 s apart, this gives 17.5 m from the first look to the eighth (0.7 s) and 43.2 m from the first to the twelfth (1.1 s) [D].

For each fit, start the normal matrix $`\mathbf Y`$ and right-hand side at zero. Use [Cholesky solves](03_execution_semantics.md#eq-03-028) in the following order.

1. In increasing fix order, factor $`\mathbf R_{y,i}`$. Solve for the six columns of $`\mathbf M_i`$ from left to right and multiply the solution on the left by $`\mathbf M_i^\top`$. Add that product to $`\mathbf Y`$.
2. With the same factor solve for $`\mathbf y_i`$. Multiply on the left by $`\mathbf M_i^\top`$ and add to the right-hand side before processing the next fix.
3. After all fixes, square the product $`f_v v_{\max}`$ and add the reciprocal of that square to each of the three velocity diagonal entries. Factor $`\mathbf Y`$ and solve for the state.
4. Solve with that factor for the six unit columns in order to get $`\mathbf P_{LS}`$. Replace each off-diagonal pair by half its sum, once.

<a id="eq-07-038"></a>
**EQ-07-038 ACQUIRE prediction** [A] to allow for motion away from the fitted line before the next measurement

```math
\begin{aligned}
\Delta &= \max(0,t-t_{ref})/10^6,\\
\hat{\mathbf x}^-(t)&=\mathbf F_{CV}(\Delta)\hat{\mathbf x}_{LS},\\
\mathbf P^-(t)&=(\mathbf F_{CV}(\Delta)\mathbf P_{LS})\mathbf F_{CV}(\Delta)^\top
+\mathbf Q_{CV}(\Delta;\sigma_v=a_M).
\end{aligned}
```

Use this prediction for [pointing](08_resource_management.md#eq-08-008) and gating until the filter starts. At prediction time $`t`$, apply the constant-velocity transition of [EQ-07-006](#eq-07-006) with the class maneuver magnitude $`a_M`$ from [EQ-07-016](#eq-07-016) as the noise scale. Use [EQ-07-007](#eq-07-007) for `DWNA` or [EQ-07-008](#eq-07-008) with [EQ-07-017](#eq-07-017) for `CWNA`. Multiply in the indicated order and leave the covariance unsymmetrized. For $`t\lt t_{ref}`$ apply [7.12.2](#7122-predicting-a-past-time).

#### 7.7.4 Acquisition-look outcome

**Count fixes separately from hits.** A look adds at most one fix, its [first assignment without `domain_warn`](#722-measurements-per-look). A look with only flagged assignments counts as a hit but adds no fix.

Report each [acquisition fix](#7134-records-supplied-by-this-chapter) with its time and refitted estimate. Without a fix the previous fit remains in use. An inaccurate early fit can therefore keep later detections outside the gate until acquisition ends.

The acquisition look count and fix count start at zero. At `LOOK_END` count the completed look and, if present, its fix. The cue contributes to the fit but to neither count. Apply the first matching row.

| Condition | Action |
|---|---|
| Fix count reaches $`n_{init}`$ | Complete acquisition, even on the last allowed look. |
| Look count reaches `track_mgmt.init_max_looks` | End the track with `INIT_FAIL`. |
| Otherwise | Request another `INIT` look. |

**Start the filter.** On success initialize each mode from the final fit at the last fix time. No second correction with that detection follows.

<a id="eq-07-039"></a>
**EQ-07-039 Initial IMM state** [A] to share the fitted motion across modes while allowing uncertainty in unobserved components

```math
\begin{aligned}
\mathbf x_j&=\mathbf E_j
\begin{bmatrix}\hat{\mathbf x}_{LS}\\\mathbf 0_3\\0\end{bmatrix},&
\mathbf P_j&=\mathbf E_j\,\mathrm{blkdiag}
(\mathbf P_{LS},a_M^2\mathbf I_3,\omega_M^2)\mathbf E_j^\top,\\
\mu_j&=\mu_j^{(0)},& t_{post}&=t_{ref}.
\end{aligned}
```

The selector $`\mathbf E_j`$ from [EQ-07-018](#eq-07-018) takes the mode's coordinates from the union state and from both axes of its covariance. Acceleration and turn rate start at zero with standard deviations $`a_M`$ and $`\omega_M`$ from [EQ-07-016](#eq-07-016). Use the stationary mode probabilities of [EQ-07-022](#eq-07-022).

Record the [initial state](#7134-records-supplied-by-this-chapter) and apply [track confirmation](#mdl-trk-confirm-v1) in this same `LOOK_END`. For any further looks the pointing prediction comes from [EQ-07-027](#eq-07-027).

[CH08 8.12](08_resource_management.md#mdl-rrm-hostjob-v1) defines `track_mgmt.init_dwells` for both `INIT` and `CONFIRM` jobs.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_mgmt.n_init` | $`n_{init}`$ | Acquisition fixes required beyond the cue | — | `int64` | 8 | [1, 10] | Match the length of the initial rapid scan sequence (ADR-0705). [Kirubarajan et al. (1998)](C_references.md#kirubarajan1998immpdaf), p. 1122, use a 0.1 s interval for the first eight scans. | [A] | `REFERENCE` |
| `track_mgmt.init_max_looks` | — | Maximum completed acquisition looks | — | `int64` | 12 | [1, 50] | Allow four looks without a fix at the default count (ADR-0705) | [A] | `REFERENCE` |
| `track_mgmt.init.vel_prior_sigma_frac` | $`f_v`$ | Velocity prior standard deviation as a fraction of maximum speed | — | `float64` | 1.0 | (0, 10] | Use the class speed scale before velocity is observed (ADR-0703) | [A] | `REFERENCE` |

**Record of MDL-TRK-INIT-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `CUE-LS` (default, only variant) estimates velocity from successive positions [A] because the cue supplies no velocity. |
| Domain and errors | A look limit below $`n_{init}`$ gives `E-CFG` (`CFG_CROSS_KEY`). A nonpositive or NaN pivot in a fix covariance or the normal matrix gives `E-NUM` (`NUM_CHOL_PIVOT`). |
| Deviations | PRM-517 represents the search report by a cue. |
| Code | [initiation.cpp](../../src/control/trackmgmt/initiation.cpp), [confirmation.cpp](../../src/control/trackmgmt/confirmation.cpp), [track_manager.cpp](../../src/control/trackmgmt/track_manager.cpp) |
| Tests | [TV-TRK-018](#tv-trk-018), [TV-TRK-024](#tv-trk-024), [TST-TRK-015](#tst-trk-015) |
| Sources | First report of range and search beam pointing [P], [Blair and Watson (1996)](C_references.md#blair1996tr), p. 5-1. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-015"></a>REQ-TRK-015 | Acquisition shall succeed on the required fix and fail with `INIT_FAIL` if the look limit is reached first. | Across all 4,096 patterns of 12 looks at the defaults, 794 complete acquisition and 3,302 fail on look 12. The track manager accepts the eighth fix on look 12 and ends a track with only seven. | [test_init.cpp](../../tests/unit/tracker/test_init.cpp) and [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[TST-TRK-015]` |

<a id="mdl-trk-confirm-v1"></a>
### MDL-TRK-CONFIRM-v1 Track confirmation

Confirmation decides whether the newly initialized track becomes `CONFIRMED`. **`IMMEDIATE` (default)** confirms at the end of the successful acquisition look [A] because even a one-fix acquisition uses both the cue and a subsequent observation (ADR-0033).

Under either experimental rule, enter `CONFIRMING` and request a `CONFIRM` look. Decide only at the end of each **own** confirmation look. If neither confirmation nor failure applies, request another `CONFIRM` look.

**`M-OF-N`** counts hits over at most $`N`$ confirmation looks. The look count $`n`$ and hit count $`h_n`$ start at zero on entry. Each own confirmation look adds one to $`n`$ and a hit adds one to $`h_n`$. Confirm when the hit count reaches $`M`$. Otherwise fail as soon as the remaining looks cannot supply the required hits.

<a id="eq-07-040"></a>
**EQ-07-040 M-of-N decision (experimental)** [D]

```math
\mathrm{confirm}\iff h_n\ge M,\qquad
\mathrm{fail}\iff n-h_n>N-M,\qquad n\le N.
```

**`EXISTENCE`** tests the [existence probability](#78-existence-probability) $`p`$. Before requesting the first `CONFIRM` look, set $`p`$ to `track_mgmt.confirm.p_init` with evidence time $`t_p`$ equal to the first dwell start $`t_s`$ of the final acquisition look. Apply the [existence update](#mdl-trk-exist-v1) before testing the result.

1. Confirm on a hit if $`p`$ reaches or exceeds `track_mgmt.confirm.p_confirm`. Requiring a hit on this look [A] prevents confirmation on evidence from another track's look alone (ADR-0033).
2. Fail if $`p\lt\tau_{del}`$, the deletion threshold of [7.8.4](#784-parameters). Equality leaves the track tentative.

The confirmation threshold cannot exceed the upper limit in [EQ-07-045](#eq-07-045). With false alarms `OFF`, the first hit on the track's own confirmation look reaches that limit and suffices for confirmation.

#### 7.7.5 Existence probability at confirmation

The confirmation decision sets the status to `CONFIRMED` and the confirmation time to the current `LOOK_END` time. Save the following probability for the confirmation record. Here $`\epsilon_p`$ is the margin in [EQ-07-045](#eq-07-045).

| Rule | False alarms | Probability at confirmation | $`t_p`$ |
|---|---|---|---|
| `IMMEDIATE` or `M-OF-N` | `OFF` | $`1-\epsilon_p`$ | Deciding look's $`t_s`$ |
| `IMMEDIATE` or `M-OF-N` | `ON` | `track_mgmt.p0` if supplied, otherwise $`1-\epsilon_p`$ | Deciding look's $`t_s`$ |
| `EXISTENCE` | Either | Retain the updated $`p`$ | Retain its evidence time |

The evaluator learns of confirmation immediately. In the same microsecond, [`TRACK_CONFIRM`](03_execution_semantics.md#322-queued-events) refreshes the view of a still-live track, records the saved probability and queues the [admission hook](08_resource_management.md#admission-transitions).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_mgmt.p0` | $`p_0`$ | Initial probability for `IMMEDIATE` or `M-OF-N` with false alarms `ON` | — | `float64` | None | [0.5, 1] | Start at the upper limit to use the same initial odds as in [EQ-07-046](#eq-07-046) (ADR-0033) | [A] | `REFERENCE · experimental` |
| `track_mgmt.confirm.m` | $`M`$ | Hits required by `M-OF-N` | — | `int64` | 2 | [1, 20] | [MathWorks (2026)](C_references.md#mw-trackhistorylogic), confirmation threshold | [P] | `REFERENCE · experimental` |
| `track_mgmt.confirm.n` | $`N`$ | Look limit for `M-OF-N` | — | `int64` | 3 | [1, 20] | [MathWorks (2026)](C_references.md#mw-trackhistorylogic), confirmation threshold | [P] | `REFERENCE · experimental` |
| `track_mgmt.confirm.p_confirm` | $`p_{confirm}`$ | Confirmation threshold for `EXISTENCE` | — | `float64` | 0.95 | (0.5, 1) | [MathWorks (2026)](C_references.md#mw-trackerjpda), integrated logic thresholds | [P] | `REFERENCE · experimental` |
| `track_mgmt.confirm.p_init` | $`p_{init}`$ | Probability on entry to `CONFIRMING` under `EXISTENCE` | — | `float64` | None; required if `MDL-TRK-CONFIRM-v1 = EXISTENCE` | (0, 1) | Let the scenario set the confidence in acquisition (ADR-0033) | [A] | `REFERENCE · experimental` |

**Record of MDL-TRK-CONFIRM-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `IMMEDIATE` (default) confirms when acquisition succeeds. `M-OF-N` (experimental) counts the hits of further looks. `EXISTENCE` (experimental) tests the existence probability. |
| Domain and errors | Missing required `track_mgmt.confirm.p_init` gives `E-CFG` (`CFG_REQUIRED`). For active keys require $`\epsilon_p\lt\tau_{del}\lt p_{init}\lt p_{confirm}\le 1-\epsilon_p`$, $`M\le N`$ and $`p_0\le 1-\epsilon_p`$. A failed check gives `E-CFG` (`CFG_CROSS_KEY`). |
| Code | [confirmation.cpp](../../src/control/trackmgmt/confirmation.cpp), [track_manager.cpp](../../src/control/trackmgmt/track_manager.cpp), [track_management.cpp](../../src/control/trackmgmt/track_management.cpp) |
| Tests | [TV-TRK-024](#tv-trk-024), [TST-TRK-016](#tst-trk-016) |
| Sources | Initialization from the first detection [P], [Blair and Watson (1996)](C_references.md#blair1996tr), p. 5-1. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-016"></a>REQ-TRK-016 | `IMMEDIATE` shall decide confirmation at acquisition completion and record it in the same µs for a track still live at `TRACK_CONFIRM`. The experimental rules shall decide on the first qualifying own look. | Queuing time equals the end of look 12 in the last-fix case. `SCN-BLAIR-T1` records `IMMEDIATE` at 701,000 µs. All six 2-of-3 patterns give the specified outcome and look number. The four `EXISTENCE` sequences give the specified decisions and selected probabilities within relative $`10^{-12}`$. | [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]`, [test_init.cpp](../../tests/unit/tracker/test_init.cpp), [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) and [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TST-TRK-016]` |

## 7.8 Existence probability

<a id="mdl-trk-exist-v1"></a>
### MDL-TRK-EXIST-v1 Track-existence updates

The existence probability $`p`$ is the estimated probability that the track still follows a target. The [confirmation rule](#mdl-trk-confirm-v1) sets its initial value for every confirmed track, including one awaiting admission. Under `EXISTENCE` confirmation, the tracker begins maintaining it during `CONFIRMING`. The default [deletion rule](#mdl-trk-delete-v1) uses the updated value.

#### 7.8.1 Recursion

At each observation, first predict survival from the last evidence time $`t_p`$ to the observation time $`t`$ in [7.8.2](#782-update-timing). Then use exactly one of the three observation updates below. Apply [EQ-07-045](#eq-07-045) after prediction and again after the update.

<a id="eq-07-041"></a>
**EQ-07-041 Time propagation**, [MathWorks (2026)](C_references.md#mw-trackerjpda), `DeathRate` [P] for disappearance per second, [D] for elapsed time

```math
\Delta=(t-t_p)/10^6,\qquad p^-=(1-\lambda)^\Delta p .
```

Here $`\lambda`$ is the probability of disappearance in one second. Evaluate the power with `std::pow` and set $`t_p=t`$. If $`t\lt t_p`$, use $`p^-=p`$ and keep the old evidence time [A] to avoid increasing survival by running time backward. Still apply the observation update.

<a id="eq-07-042"></a>
**EQ-07-042 Missed detection update** [D]

```math
q=\hat P_D P_G,\qquad p\leftarrow\frac{p^-(1-q)}{1-q\,p^-}.
```

For an own look without an assignment, $`q`$ is the assumed probability of a hit given that the target exists. Multiply the [whole-look detection estimate](#eq-07-053) $`\hat P_D`$ by $`P_G`$, the assumed probability of association given detection. Before limiting, the update multiplies the odds $`p^-/(1-p^-)`$ by $`1-q`$ [D]. Keep $`P_G`$ independent of the [gate threshold](#eq-07-032) [A] so that widening the gate alone does not increase the penalty for a missed detection (ADR-0704).

<a id="eq-07-043"></a>
**EQ-07-043 Hit update, false alarms `OFF`** [D]

```math
p\leftarrow 1 .
```

Without false alarms, a detection comes from a target. The upper limit in [EQ-07-045](#eq-07-045) applies even to this result.

<a id="eq-07-044"></a>
**EQ-07-044 Hit update, experimental false alarms `ON`** [D]

```math
\begin{aligned}
\bar D &=
\begin{cases}
(1-\hat P_D P_G)+
  \dfrac{\hat P_D N_z}{n_t\,\rho_{FA}(\mathbf z)} & \text{GNN},\\
\displaystyle\sum_j\mu^-_j D_j & \text{IPDA-PDA},
\end{cases}\\
p&\leftarrow\left(\frac{\bar D}{1-(1-\bar D)p^-}\right)p^- .
\end{aligned}
```

Before limiting, the factor $`\bar D`$ multiplies the odds. In the probability expression, divide first and multiply by $`p^-`$ last. For `GNN`, use the **first** assignment to the track in dwell order [A] to take one observation per look (ADR-0029). Compute the false-alarm density at this detection $`\mathbf z`$ by [EQ-07-036](#eq-07-036) with that dwell's pointing. Multiplying the density by the decision count $`n_t`$ allows any decision to supply the first false alarm [A], an approximation for rare false alarms.

The target density $`N_z`$ uses the prediction that gated this detection. With no deciding mode, evaluate $`\mathcal N(\boldsymbol\nu_c;\mathbf 0,\mathbf S_c)`$ from [EQ-07-032](#eq-07-032). With a deciding mode in [EQ-07-064](#eq-07-064), use the mixture below even for `COMMON-MAX` [A] because the combined density can be small for a detection near one of two separated modes (ADR-0704).

```math
N_z=\bar N=\sum_j \mu_j^-\,\mathcal N(\boldsymbol\nu_j;\mathbf 0,\mathbf S_j).
```

Exponentiate each [Gaussian log likelihood](03_execution_semantics.md#eq-03-029) before weighting. For `IPDA-PDA` use the $`D_j`$ already computed for the full gate set by [EQ-07-035](#eq-07-035). Both sums start at zero and use the predicted mode probabilities $`\mu_j^-`$ from [EQ-07-023](#eq-07-023) in increasing mode order.

<a id="eq-07-045"></a>
**EQ-07-045 Numerical bounds** [A] to keep both odds and inverse odds finite

```math
p\leftarrow\min\big(\max(p,\epsilon_p),1-\epsilon_p\big),\qquad
\epsilon_p=10^{-12}.
```

#### 7.8.2 Update timing

A look gives each track that maintains $`p`$ at most one update, even when several dwells correct its motion estimate.

| Observation | When to update | Time $`t`$ and inputs |
|---|---|---|
| Own look | After all groups, before inserting the estimator sample or deciding confirmation or deletion | Use $`t_s`$. Evaluate [EQ-07-053](#eq-07-053) even on a hit, with the first dwell's commanded range, angles and waveform, the dwell count $`k`$, look rule and threshold. |
| Opportunistic hit | After the first group that updates this track, before processing [waiting samples](#792-look-samples) | Use that measurement time. Only false alarms `ON` need [EQ-07-053](#eq-07-053) here. Use the assigned dwell's waveform and the look's $`k`$, look rule and threshold. Substitute the track's predicted range and angles before correction for the commanded position [A] to approximate detection on a beam pointed elsewhere (ADR-0029). |
| No assignment on another track's look, `TM_TICK` or view query | No prediction or update of $`p`$ | Keep the last probability and evidence time. |

**Example [D].** An opportunistic hit can raise the probability above the confirmation threshold without confirming the track. In [TV-TRK-024](#tv-trk-024) use times relative to the final acquisition look's $`t_s`$. Start `EXISTENCE` confirmation at $`t_p=0`$ with $`p=0.8`$. Use false alarms `OFF`, $`\lambda=0.0005`$, $`\hat P_D=0.9`$, $`P_G=0.99`$, $`\tau_{del}=0.1`$, confirmation threshold 0.95 and $`\epsilon_p=10^{-12}`$. The first dwells of the two own looks start at 100,000 and 200,000 µs.

- With two own missed detections and no other observations, $`q=0.891`$. The first prediction gives $`0.8(0.9995)^{0.1}\approx0.799960`$ and [EQ-07-042](#eq-07-042) gives $`p\approx0.303568`$. Repeating the two steps from the unrounded probability gives $`p\approx0.045354`$, below 0.1, so the track ends with `INIT_FAIL`.
- Now take an opportunistic hit at 50,000 µs, a missed detection on the first own look and a hit on the second. The opportunistic hit sets $`p=1-\epsilon_p`$. The missed detection follows just 0.05 s later and leaves $`p\approx0.999771`$. This exceeds 0.95 but the look had no hit, so the tracker requests another look. The second own look restores $`p=1-\epsilon_p`$ and confirms the track.

#### 7.8.3 Disappearance probability and deletion threshold

At the end of a confirmed track's own look, [`EXISTENCE`](#7101-primary-rules) calls for deletion when $`p\lt\tau_{del}`$. To choose $`\lambda`$, estimate how often a real target would meet this deletion condition through consecutive missed detections alone.

Assume independent looks at intervals of $`\Delta`$ seconds, a constant hit probability equal to $`q`$ in [EQ-07-042](#eq-07-042) and a reset to $`1-\epsilon_p`$ at confirmation and after each hit. The approximation can fail for a lower $`p_0`$, correlated returns or pointing errors.

Let $`\varrho=(1-p)/p`$ be the inverse odds and $`a=(1-\lambda)^\Delta`$. Prediction gives $`(\varrho+1-a)/a`$ and a missed detection divides this result by $`1-q`$. For small $`\lambda\Delta`$, take $`1-a\approx\lambda\Delta`$, approximate the denominator $`a`$ by 1 and neglect the initial inverse odds. After $`K`$ consecutive missed detections [D],

```math
\varrho_K\approx\lambda\Delta\,\frac{(1-q)^{-K}-1}{q}.
```

Deletion requires $`\varrho_K>(1-\tau_{del})/\tau_{del}`$. For an observation time $`T_{\rm obs}`$ in seconds, approximate the probability $`P_{fd}`$ of false deletion by the expected number of hits followed by at least $`K`$ missed detections, $`(T_{\rm obs}/\Delta)q(1-q)^K`$. Substituting the deletion condition gives the following estimate and the choice of $`\lambda`$ for a design probability $`\alpha_{life}`$ over $`T_{\rm des}`$ seconds.

<a id="eq-07-046"></a>
**EQ-07-046 Disappearance-probability derivation and false-deletion bound** [D]

```math
P_{fd}\lesssim\lambda T_{\rm obs}\,\frac{\tau_{del}}{1-\tau_{del}},\qquad
\lambda=\frac{\alpha_{life}(1-\tau_{del})}{T_{\rm des}\tau_{del}} .
```

[Blair and Watson (1996)](C_references.md#blair1996tr), pp. 6-1 and 6-2, table 6.1, give a 4% loss limit and trajectories of 145–188 s [P]. Allocate one quarter of that limit to false deletion and use 180 s to represent those durations [A]. With $`\alpha_{life}=0.01`$ and $`\tau_{del}=0.1`$ this gives $`\lambda=0.0005`$ [D].

If the run length differs from 180 s by more than 20%, the configuration check warns with `W-LAMBDA` (`CFG_LAMBDA`) and reports the bound of [EQ-07-046](#eq-07-046) for that length.

<a id="eq-07-047"></a>
**EQ-07-047 Approximate number of consecutive missed detections** [D]

```math
K\approx\left\lceil
\frac{\ln\!\left(1+q(1-\tau_{del})/(\tau_{del}\lambda\Delta)\right)}
{-\ln(1-q)}
\right\rceil .
```

This estimate solves the inverse-odds approximation for $`K`$. Determine the actual count by iterating [EQ-07-041](#eq-07-041), [EQ-07-042](#eq-07-042) and [EQ-07-045](#eq-07-045) to the first strict threshold crossing. The estimate matches the count in all 35 independent-look cases in [TV-TRK-009](#tv-trk-009). In these cases, dynamic programming over the count of consecutive missed detections gives a maximum 180 s false-deletion probability of 0.977% at $`\hat P_D=0.9`$, $`P_G=0.99`$ and $`\Delta=0.25`$ s [D].

#### 7.8.4 Parameters

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_mgmt.exist.lambda_per_s` | $`\lambda`$ | Probability of disappearance in one second | — | `float64` | 0.0005 | [1e-6, 1e-1] | [EQ-07-046](#eq-07-046) | [D] | `REFERENCE` |
| `track_mgmt.exist.tau_del` | $`\tau_{del}`$ | Deletion threshold | — | `float64` | 0.1 | (0, 0.5] | [MathWorks (2026)](C_references.md#mw-trackerjpda), integrated logic thresholds | [P] | `REFERENCE` |
| `track_mgmt.exist.pg` | $`P_G`$ | Assumed association probability given detection | — | `float64` | 0.99 | [0.9, 1.0] | Keep the penalty independent of gate width ([EQ-07-042](#eq-07-042)) | [A] | `REFERENCE` |

The following internal constant has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Probability margin $`\epsilon_p`$ | 1.0e-12 | Keep the odds finite in [EQ-07-045](#eq-07-045) [A] (ADR-0703). |

**Record of MDL-TRK-EXIST-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `IPDA` (default, only variant) separates existence from state estimation [A] so the same recursion serves both association methods. |
| Domain and errors | $`0\lt q\lt1`$. When its key is active, the deletion threshold must exceed $`\epsilon_p`$ (`E-CFG CFG_CROSS_KEY`). The [density check](#mdl-trk-assoc-v1) applies to `GNN` hits with false alarms `ON`. |
| Deviations | PRM-012 sets the disappearance probability by [EQ-07-046](#eq-07-046). PRM-702 uses the approximate density in [EQ-07-036](#eq-07-036). PRM-703 replaces the gate probability of 1 in [Kirubarajan et al. (1998)](C_references.md#kirubarajan1998immpdaf), p. 1119 [P], with a configurable value. |
| Code | [existence.cpp](../../src/control/trackmgmt/existence.cpp), [track_manager.cpp](../../src/control/trackmgmt/track_manager.cpp), [rules.cpp](../../src/core/config/rules.cpp) |
| Tests | [TV-TRK-009](#tv-trk-009), [TV-TRK-010](#tv-trk-010), [TV-TRK-011](#tv-trk-011), [TV-TRK-021](#tv-trk-021), [TV-TRK-023](#tv-trk-023), [TST-TRK-017](#tst-trk-017) |
| Sources | Integrated probabilistic data association [B], [Mušicki et al. (1994)](C_references.md#musicki1994ipda). |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-017"></a>REQ-TRK-017 | On each executed own look for a track already maintaining $`p`$, the tracker shall apply [EQ-07-041](#eq-07-041) once and one observation update, with [EQ-07-045](#eq-07-045) after each computation. | Exact deletion counts in 35 cases. Eight prediction and update pairs within relative $`10^{-10}`$. The track manager gives seven bit-identical updates at gate thresholds 6.25, 16 and 21.11. With false alarms `ON`, the tested `GNN` and PDA probabilities match their reference values within relative $`10^{-9}`$ and their computed complements within relative $`10^{-7}`$. | [test_exist.cpp](../../tests/unit/tracker/test_exist.cpp) `[TV-TRK-009]`, `[TV-TRK-010]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TV-TRK-010]`, [test_pda.cpp](../../tests/unit/tracker/test_pda.cpp) `[TV-TRK-021]` |

## 7.9 Estimating detection probability

<a id="mdl-trk-pdest-v1"></a>
### MDL-TRK-PDEST-v1 Estimating $`\hat P_D`$ for existence updates

A track's recent hit fraction mixes looks at different ranges, directions and dwell counts. To estimate detection probability for a particular look, the tracker fits a **mean single-dwell SNR** at a common reference range and direction. It scales that mean to the look, then applies the look's detection rule.

The [existence update](#eq-07-042) uses the estimate **before** the current sample enters the fit. The [track view](#7131-trackview) gives a fresh estimate for the declared dwell count when the tracker refreshes a confirmed track. The [SNR and detection probability queries](#7133-planning-functions) use the [`CMLE-LB` fit](#794-cmle-lb) under every estimator variant.

#### 7.9.1 Why use a lower bound?

A high estimate $`\hat P_D`$ makes a missed detection stronger evidence against the track. To limit the resulting drop in existence probability when the fitted signal is uncertain, `CMLE-LB` uses a nominal one-sided 90% lower bound on mean SNR [A] (ADR-0024). The fit uses *censored maximum likelihood*. An observed sample contributes its power statistic, while a sample without an observation contributes the probability of a return at or below threshold. This accounts for weak returns that an average over detections alone would omit.

#### 7.9.2 Look samples

Each completed own look $`\ell`$, including `INIT` and `CONFIRM`, supplies one sample. Use the first command's waveform $`w_\ell`$, gate center $`\hat r_\ell`$, bearing $`\hat B_\ell`$ and elevation $`\hat E_\ell`$. The look rule determines the number of dwells in the statistic $`k^{st}_\ell`$, its threshold $`\eta^{st}_\ell`$ and the observed value $`y_\ell`$.

| Look rule | $`k^{st}_\ell`$ | $`\eta^{st}_\ell`$ | Statistic from an assignment to this track |
|---|---|---|---|
| `NCI` | $`k`$ | $`\eta_k`$ | Integrated observed power $`Z`$ in noise units (`snr_lin`). |
| `BLAIR-OR` | 1 | $`\eta`$ | Observed power in noise units (`snr_lin`) from **dwell 0 only**. |

Use the [representative detection](#767-experimental-ipda-pda) for an own `IPDA-PDA` update. Set $`\mathrm{det}_\ell=1`$ if the indicated statistic exists. Otherwise set $`\mathrm{det}_\ell=0`$ and $`y_\ell=\mathrm{NaN}`$. This treats an unassigned return as censored even if another track received a detection.

**When to refit.** Start with an empty fitting window $`\mathcal W`$ and no waiting samples. Hold the samples from consecutive own looks without a hit separately so they cannot lower the fit during a deletion decision [A].

| Result | Action on samples | Action on the fit |
|---|---|---|
| Own missed detection | Append this sample to the waiting list. | Leave the fit unchanged. |
| Own hit | Move the waiting samples into $`\mathcal W`$ in time order, then append this look's sample. | Refit. |
| Opportunistic update | Move the waiting samples in the same order. Add no sample for the other track's look. | Refit even if none were waiting. |

Each move empties the waiting list. Retain only the most recent $`N_w`$ samples in $`\mathcal W`$.

**A hit can add a censored sample.** For example, let $`N_w=3`$ with looks 1–3 in the window and no samples waiting. Looks 4 and 5 each use two `BLAIR-OR` dwells. Look 4 has no assignment. In look 5 only dwell 1 supplies an assignment. This hit resets `consecutive_misses` to zero and causes a refit on looks 3–5. Both 4 and 5 contribute cumulative probabilities at the threshold because neither supplied a dwell 0 detection [D].

**Scaling the mean.** Store the factor $`g_\ell`$ with the sample. Scaling the model mean leaves receiver noise on its original scale. The tracker accounts for steering but omits pointing loss because the actual pointing error is unknown [A].

<a id="eq-07-048"></a>
**EQ-07-048 SNR normalization factor, [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.2) and (2.8), table 2.2** [P] for the radar inputs, [D] for the ratio

```math
\begin{aligned}
g_\ell &=
\frac{\tau_e(w_\ell)}{\tau_e(w_{ref})}
\left(\frac{R_{ref}}{\hat r_\ell}\right)^4
\frac{G_{stc}(\hat r_\ell)}{G_{stc}(R_{ref})}
10^{G_{sc}(\hat B_\ell,\hat E_\ell)/10}
c_s^2(\hat B_\ell,\hat E_\ell),\\
\bar\Re_\ell&=\mathrm{clip}(\bar\Re_{ref}\,g_\ell,10^{-2},10^6).
\end{aligned}
```

Here $`\bar\Re_{ref}`$ is the linear mean at broadside for reference range $`R_{ref}`$ and waveform $`w_{ref}`$ ([7.9.7](#797-parameters)). Use the pulse duration $`\tau_e`$, [sensitivity time control gain](06_radar_sensor_model.md#eq-06-002) $`G_{stc}`$, [two-way steering gain](06_radar_sensor_model.md#eq-06-023) $`G_{sc}`$ in dB and [scan amplitude factor](06_radar_sensor_model.md#eq-06-028) $`c_s`$. Multiply the factors from left to right. Square the range ratio twice, use `pow` for the power of 10 and multiply $`c_s`$ by itself. Clip the product with the reference mean to the indicated interval for the likelihood and detection probability.

#### 7.9.3 Distribution of the detection statistic

For a trial mean $`\bar\Re=\bar\Re_\ell`$, a detected sample needs the log density $`\ln f(y)`$ at its observed value. A censored sample needs the cumulative probability $`F(\eta)=\Pr(y\le\eta)`$ at its threshold. Use the estimator's assumed [Swerling fluctuation law](05_target_models.md#mdl-tgt-rcsfluct-v1) (`SW3` or `SW1`) throughout, with the observed power scale of [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.35). Compute $`P(i,x)`$, the regularized lower incomplete gamma function, by the lower-tail series in [EQ-03-033](03_execution_semantics.md#eq-03-033).

<a id="eq-07-049"></a>
**EQ-07-049 Single-dwell statistic for $`k^{st}_\ell=1`$** [D]

```math
\begin{aligned}
\mathrm{SW3}:\quad &\vartheta=1+\bar\Re/2,\qquad a=1/\vartheta,\\
&\ln f(y)=-ay+\ln\big(a^2+((a-a^2)a)y\big),\\
&F(\eta)=P(2,a\eta)+(a^2\eta)\exp(-a\eta),\\[3pt]
\mathrm{SW1}:\quad &\vartheta=1+\bar\Re,\\
&\ln f(y)=-y/\vartheta-\ln\vartheta,\qquad
F(\eta)=-\mathrm{expm1}(-\eta/\vartheta).
\end{aligned}
```

For multiple dwells the model uses one fluctuation for the whole look. Write $`z`$ for the argument of the requested function, $`y_\ell`$ for density or $`\eta^{st}_\ell`$ for cumulative probability.

<a id="eq-07-050"></a>
**EQ-07-050 Integrated statistic for $`k^{st}_\ell=k\ge2`$** [D]

```math
(n,m,\vartheta)=
\begin{cases}
(k-2,2,1+k\bar\Re/2)&\mathrm{SW3},\\
(k-1,1,1+k\bar\Re)&\mathrm{SW1},
\end{cases}
\qquad \zeta=1-1/\vartheta.
```

Here $`m`$ and $`\vartheta`$ are the shape and scale of the fluctuating term, and $`n=k-m`$ counts the remaining unit-scale terms. With transform variable $`s`$, the sum $`Z`$ has Laplace transform $`(1+s)^{-n}(1+\vartheta s)^{-m}`$ [D]. Use the following cases in order, with `lgamma` for $`\ln\Gamma`$.

**1. Gamma distribution.** If $`n=0`$, use shape $`m`$ and scale $`\vartheta`$ directly.

```math
\ln f(z)=((m-1)\ln z-z/\vartheta)-\ln\Gamma(m)-m\ln\vartheta,\qquad
F(z)=P(m,z/\vartheta).
```

**2. Positive mixture.** If $`\zeta\le0.5`$ and $`\zeta z\le50`$, use gamma terms with positive weights to avoid cancellation between partial fractions. For $`j=0,1,\ldots`$ let $`h_j=n+m+j`$.

```math
\begin{aligned}
b_j&=\ln\left[(1-\zeta)^m\binom{m+j-1}{j}\zeta^j\right],\\
f(z)&=\sum_{j\ge0}e^{b_j}\frac{z^{h_j-1}e^{-z}}{\Gamma(h_j)},\qquad
F(z)=\sum_{j\ge0}e^{b_j}P(h_j,z).
\end{aligned}
```

For each sum start with $`b_0=m\,\mathrm{log1p}(-\zeta)`$. Include the current term before testing for convergence. If another term is needed, use

```math
b_{j+1}=b_j+\ln\zeta+\ln\big((m+j)/(j+1)\big),\qquad
j_{\rm pk}=\zeta z/(1-\zeta)+m.
```

**Log density.** Let $`a_j=b_j+(h_j-1)\ln z-z-\ln\Gamma(h_j)`$. Start with maximum $`a_*=-\infty`$ and scaled sum $`S_*=0`$. If $`a_j>a_*`$, set $`S_*=S_*\exp(a_*-a_j)+1`$ before replacing $`a_*`$ by $`a_j`$. Otherwise add $`\exp(a_j-a_*)`$ to $`S_*`$.

Stop when $`j>j_{\rm pk}`$ and $`a_j\lt a_*+\ln S_*+b_{\rm tail}`$, where $`b_{\rm tail}`$ is `PDEST_LN_MIX_TAIL`, the [constant](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64) for $`\ln(10^{-18})`$. With the final maximum, sum again from zero in increasing $`j`$ and return $`a_*+\ln\sum_j\exp(a_j-a_*)`$.

**Cumulative probability.** Start at zero and add $`\exp(b_j)P(h_j,z)`$ in increasing $`j`$ on the linear scale. Stop when $`j>j_{\rm pk}`$ and the term just added is strictly below $`10^{-18}`$ times the updated sum. Return that sum.

**3. Partial fractions.** In all remaining cases form the coefficients below, using `pow` for the powers of $`\zeta`$ and $`-\zeta`$.

```math
\begin{aligned}
A_{n-l}&=(-\zeta)^{-m}\binom{m+l-1}{l}\zeta^{-l}
&& (l=0,\ldots,n-1),\\
B_{m-l}&=\zeta^{-n}\binom{n+l-1}{l}(-1)^l\zeta^{-l}
&& (l=0,\ldots,m-1).
\end{aligned}
```

For log density, add the $`B`$ terms first and then the $`A`$ terms to the same sum, each in ascending index order. Set $`\psi_i=(i-1)\ln z-\ln\Gamma(i)`$.

```math
\ln f(z)=-z/\vartheta-m\ln\vartheta+
\ln\left(\sum_{j=1}^{m}B_j\exp(\psi_j)+
\sum_{i=1}^{n}A_i\exp(\psi_i-z\zeta)\right).
```

For cumulative probability, add the $`A`$ terms first and then the $`B`$ terms in ascending order, using `pow` for powers of $`\vartheta`$. Divide once at the end.

```math
F(z)=\left(\sum_{i=1}^{n}A_iP(i,z)+
\sum_{j=1}^{m}B_j\vartheta^j P(j,z/\vartheta)\right)/\vartheta^m.
```

#### 7.9.4 `CMLE-LB`

For the [retained samples](#792-look-samples), vary the reference mean $`u`$ in dB between the [search limits](#797-parameters) $`u_{lo}`$ and $`u_{hi}`$ to maximize the log likelihood $`\mathcal L(u)`$. At each trial compute `pow(10.0, u / 10.0)` for $`\bar\Re_{ref}`$, then use [EQ-07-048](#eq-07-048) for each sample. Accumulate the following terms from zero, oldest first, evaluating only the applicable branch of [7.9.3](#793-distribution-of-the-detection-statistic).

<a id="eq-07-051"></a>
**EQ-07-051 Censored log likelihood** [D]

```math
\mathcal L(u)=\sum_{i\in\mathcal W}
\begin{cases}
\ln f(y_i;\bar\Re_i)&\mathrm{det}_i=1,\\
\ln F(\eta^{st}_i;\bar\Re_i)&\mathrm{det}_i=0.
\end{cases}
```

<a id="eq-07-052"></a>
**EQ-07-052 Maximum-likelihood estimate and one-sided lower bound** [D]

```math
\begin{aligned}
\hat u&=\arg\max_{u\in[u_{lo},u_{hi}]}\mathcal L(u),\\
u_{LB}&=\min\{u\in[u_{lo},\hat u]:\mathcal L(u)\ge\mathcal L(\hat u)-\delta\},\\
\delta&=\tfrac12\chi^2_{1,0.80}\approx0.8211872075749082.
\end{aligned}
```

For the nominal one-sided 90% bound, use the lower end of the two-sided 80% interval. The allowed drop $`\delta`$ is therefore half the 80th percentile of the chi-square distribution with one degree of freedom [D]. Use the binary64 constant [`PDEST_DELTA_L`](03_execution_semantics.md#372-floating-point-environment-and-build-msvc-x64).

Follow the [estimator procedure of N6](03_execution_semantics.md#3107-n6-fmin-profile-bounded-minimization-and-profile-lower-bound) with $`\theta=u`$ and $`\ell=\mathcal L`$. It gives $`\hat u`$ and $`u_{LB}`$, their fallback values if the likelihood is nonfinite or a search reaches its limit, and the warnings `W-PDEST` and `W-NUMBOUND`.

A failed gamma evaluation, a nonpositive partial-fraction density sum or failure to converge in 5,000 mixture terms makes the likelihood nonfinite. Previous values are those stored before this refit. Store both returned values as a valid fit even after a fallback. A window of entirely censored samples is valid. Its likelihood reaches a maximum at $`u_{lo}`$, possibly tied because of clipping, so the bound is $`u_{lo}`$ with `W-NUMBOUND`.

Emit any `W-NUMBOUND` before `W-PDEST`, then report `PDEST_UPDATE` with the window size, both estimates in dB and the evaluation count of N6.

**From the fit to a look.** Scale the lower bound with $`g_{next}`$ from the look's range, direction and waveform. The [planning probability](#mdl-pln-pd-v1) $`P_D^{plan}`$ uses the **whole look**, even for `BLAIR-OR`. Let $`k_{next}`$ and $`\eta_{next}`$ be its dwell count and [threshold](08_resource_management.md#eq-08-028).

<a id="eq-07-053"></a>
**EQ-07-053 Detection probability estimate** [A] to limit the effect of an overestimate on deletion (ADR-0024)

```math
\hat P_D=\min\left(
P_D^{plan}\big(10^{u_{LB}/10}g_{next};k_{next},\eta_{next},
\mathrm{comb},\mathrm{fluct}\big),P_{cap}\right).
```

Here $`\mathrm{comb}`$ selects the look rule, $`\mathrm{fluct}`$ the assumed fluctuation law and $`P_{cap}`$ the probability cap. Even with the fit held fixed, the probability can change with range, pointing, waveform or dwell count. `CMLE-LB` requires a valid fit and a nonempty window. Without an available estimate, `TrackView.pd_hat` is `NaN`. The [model record](#797-parameters) gives the error for a required update.

#### 7.9.5 `MEDIAN5` (experimental)

The median rule includes the waiting samples, so a missed detection can change the next estimate immediately. Take the last $`N_m`$ samples from the sequence formed by joining the waiting list to the end of the fitting window, or all available if fewer. Either list alone suffices. With neither, there is no estimate.

<a id="eq-07-054"></a>
**EQ-07-054 Median rule** [A] to compare the fit with a short history that substitutes a value for each censored observation (ADR-0024)

```math
\begin{aligned}
\tilde y_\ell&=
\begin{cases}
y_\ell/k^{st}_\ell&\mathrm{det}_\ell=1,\\
(10^{-\delta_m/10}\eta^{st}_\ell)/k^{st}_\ell&\mathrm{det}_\ell=0,
\end{cases}\\
v_\ell&=(\tilde y_\ell-1)/g_\ell,\qquad
\bar\Re_{ref}=\max(\mathrm{median}(v_\ell),10^{-2}).
\end{aligned}
```

The offset $`\delta_m`$ is in dB below threshold. Subtract the mean noise power of 1 before normalizing. For an even count take the smaller middle value. Substitute $`\bar\Re_{ref}`$ for $`10^{u_{LB}/10}`$ in [EQ-07-053](#eq-07-053).

#### 7.9.6 `DESIGN` (validation)

To hold the detection input fixed during validation, `DESIGN` always returns `track_mgmt.pd_design` directly [A]. Neither the sample history nor $`P_{cap}`$ affects that value.

#### 7.9.7 Parameters

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_mgmt.pdest.window` | $`N_w`$ | Fitting window capacity | — | `int64` | 20 | [3, 200] | Limit the history to recent looks (ADR-0024) | [A] | `REFERENCE` |
| `track_mgmt.pdest.pd_cap` | $`P_{cap}`$ | Cap for `CMLE-LB` and `MEDIAN5` | — | `float64` | 0.99 | (0.5, 1) | Limit the penalty for a missed detection (ADR-0024) | [A] | `REFERENCE` |
| `track_mgmt.pdest.fluct` | — | Assumed fluctuation law (`SW1` is experimental) | — | `enum{SW3, SW1}` | SW3 | — | [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.9), pp. 2-3 and 4-1 | [P] | `REFERENCE` |
| `track_mgmt.pd_design` | — | Fixed probability | — | `float64` | None; required if `MDL-TRK-PDEST-v1 = DESIGN` | (0, 0.99] | Isolate the existence calculation (ADR-0024) | [A] | `REFERENCE` |
| `track_mgmt.pdest.median_window` | $`N_m`$ | Maximum sample count for `MEDIAN5` | — | `int64` | 5 | [3, 20] | [Glass et al. (2014)](C_references.md#glass2014optimizing) | [P] | `REFERENCE · experimental` |
| `track_mgmt.pdest.median_miss_offset_db` | $`\delta_m`$ | Offset for censored samples in `MEDIAN5` | dB | `float64` | 3.0 | [0, 10] | [Glass et al. (2014)](C_references.md#glass2014optimizing) | [P] | `REFERENCE · experimental` |

The following internal constants have no configuration keys.

| Quantity | Value | Purpose |
|---|---|---|
| $`R_{ref},w_{ref}`$ | 100,000 m, waveform 8 | Express every look on one scale [A] (ADR-0703). |
| $`[u_{lo},u_{hi}]`$, tolerance | [−10, 50] dB, `1e-4` dB | Search interval and tolerance of both searches [A] (ADR-0703). |
| Linear mean limits | 0.01 and 1,000,000 | Keep the likelihood and probability calculations in the same finite range [A]. |
| Nominal one-sided level | 0.90 | Set the likelihood drop in [EQ-07-052](#eq-07-052) [A]. |

**Record of MDL-TRK-PDEST-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | [`CMLE-LB`](#794-cmle-lb) (default) uses the lower bound, [`MEDIAN5`](#795-median5-experimental) (experimental) the lower median and [`DESIGN`](#796-design-validation) (validation) a given probability. |
| Domain and errors | Require $`\hat r_\ell>0`$ before scaling (`TRK_PDEST_RANGE`), then $`y_\ell\ge\eta^{st}_\ell`$ for an observed sample (`TRK_PDEST_Y`). A required update without an estimate gives `TRK_PDEST_EMPTY`. These stop the run with `E-NUM`. A failed probability calculation in that update uses the [numerical status rule](03_execution_semantics.md#inf-num-v1). |
| Numerical method | [N4](03_execution_semantics.md#eq-03-033) for gamma tails, [N6](03_execution_semantics.md#eq-03-040) for the fit and [N5](03_execution_semantics.md#eq-03-036) for detection. |
| Code | [pd_estimator.cpp](../../src/control/trackmgmt/pd_estimator.cpp) |
| Tests | [TV-TRK-012](#tv-trk-012), [TV-TRK-013](#tv-trk-013), [TV-TRK-015](#tv-trk-015), [TV-TRK-016](#tv-trk-016), [TV-TRK-017](#tv-trk-017), [TV-TRK-025](#tv-trk-025), [TST-TRK-020](#tst-trk-020), [TST-TRK-021](#tst-trk-021) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.35) for observed power. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-018"></a>REQ-TRK-018 | The fitting window shall retain the last $`N_w`$ own samples before the current consecutive missed detections, or all such samples if fewer. | For $`N_w=20`$, exact sample order in both lists at each checkpoint and bit-identical bounds across the two checked intervals without a hit. | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TST-TRK-020]` |
| <a id="req-trk-019"></a>REQ-TRK-019 | `CMLE-LB` shall reproduce the fit and probability in [TV-TRK-015](#tv-trk-015). | All five cases within `2e-4` dB for both estimates and absolute `1e-5` for $`\hat P_D`$. | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TST-TRK-021]` |
| <a id="req-trk-020"></a>REQ-TRK-020 | The [TST-TRK-018](#tst-trk-018) comparison shall bound, for each of its 64 settings of range, revisit period and dwell count, the probability that the target has a [failure of type `F2A`](11_evaluation_metrics.md#mdl-evl-fail-v1) due to `EXISTENCE` deletion (`FAILED/F2A/EXISTENCE`). | One-sided 95% Clopper–Pearson upper bound at most 1% in every setting, from 3,000 runs of 180 s each. Runs without confirmation count in the denominator. | [test_gate_confirm.py](../../tools/exp/test_gate_confirm.py) `test_cp_upper_tst_trk_018_threshold` and `test_item4_partial_cells` check the boundary and outcome selection with fixtures. |
| <a id="req-trk-021"></a>REQ-TRK-021 | The forced-loss comparison ([CH14 14.5.8](14_verification_validation.md#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay)) shall bound, for each of its settings with one dwell per look, the median number of consecutive missed detections from the end of the signal to the deletion by `EXISTENCE`. | At most twice the count from [TV-TRK-009](#tv-trk-009) at the single-dwell `SW3` [detection probability](06_radar_sensor_model.md#eq-06-066) for the [mean link SNR](06_radar_sensor_model.md#eq-06-007) with unit pattern gain. | Not tested in the public suite. |

## 7.10 Operational deletion

<a id="mdl-trk-delete-v1"></a>
### MDL-TRK-DELETE-v1 Operational deletion rules

The track manager decides whether to keep a track using its estimate and observation history. The evaluator uses truth to decide separately whether the target is [lost](11_evaluation_metrics.md#mdl-evl-lost-v1).

#### 7.10.1 Primary rules

At each [check time](#7103-decision-order-and-effects) (own look end or management tick), apply the table from top to bottom, testing only the selected primary rule at step 2. The first true condition gives the end reason. If none holds, keep the track.

| Step | Condition | When checked | Default | End reason |
|---|---|---|---|---|
| 1 | [Predicted position outside coverage](#eq-07-059) | Both. For tentative tracks, only this step and only at ticks. | `PREDICTED`, 0 m margin | `COVERAGE_EXIT` |
| 2 · `EXISTENCE` | Updated [existence probability](#mdl-trk-exist-v1) $`p\lt\tau_{del}`$ | Own look end | Selected, $`\tau_{del}=0.1`$ | `EXISTENCE` |
| 2 · `COUNT-K` | [Consecutive missed detections](#eq-07-055) reach $`K`$ | Own look end | 6 | `COUNT_K` |
| 2 · `SCORE` | [Score drop](#eq-07-056) exceeds $`\Delta L`$ | Own look end | 5 | `SCORE` |
| 2 · `NO-UPDATE` | [Time since update](#eq-07-057) exceeds $`T_{nu}`$ | Both | 100 s | `NO_UPDATE` |
| 3 | [Covariance safeguard](#eq-07-058) exceeded | Both, if enabled | `ON`, $`c_g=1`$ | `COVARIANCE` |

The three alternatives to `EXISTENCE` measure a gap in observations by count, accumulated evidence or elapsed time.

<a id="eq-07-055"></a>
**EQ-07-055 `COUNT-K`** [A] to count unsuccessful own looks independently of their spacing

```math
\mathrm{delete}\iff\mathtt{consecutive\_misses}\ge K.
```

<a id="eq-07-056"></a>
**EQ-07-056 `SCORE`** [A] to weight each missed detection by the same probability used for existence

```math
\Delta L_{run}=\sum_{\ell\in\mathcal M}
-\ln(1-\hat P_{D,\ell}P_G),\qquad
\mathrm{delete}\iff\Delta L_{run}>\Delta L.
```

The set $`\mathcal M`$ contains the confirmed track's consecutive own missed detections since confirmation, the last own hit or the last opportunistic update, whichever came last. Start the score drop at zero. For each missed detection subtract $`\ln(1-\hat P_DP_G)`$ from the running value, forming the product first. Use the [probability](#mdl-trk-pdest-v1) $`\hat P_D`$ estimated before this look enters the fit. An own hit or opportunistic update resets the drop.

<a id="eq-07-057"></a>
**EQ-07-057 `NO-UPDATE`** [A] to limit elapsed time even without another look

```math
\mathrm{delete}\iff (t-t_{post})/10^6>T_{nu}.
```

Subtract the latest filter time $`t_{post}`$ from the check time $`t`$ in µs before converting to seconds. Equality keeps the track under this rule.

#### 7.10.2 Covariance safeguard

The safeguard measures how far the predicted position could spread while a track waits for service. It compares range uncertainty with the gate length and angular uncertainty with the widths of the beam, even if no look has occurred since the last check.

<a id="eq-07-058"></a>
**EQ-07-058 Covariance safeguard** [A] to apply the error scales of [Blair and Watson (1996)](C_references.md#blair1996tr), p. 6-1, to predicted uncertainty (ADR-0039)

```math
\begin{aligned}
\mathbf S_p&=\mathbf H_p(\mathbf P^-_{pp}\mathbf H_p^\top),&
\sigma^-_r&=\sqrt{S_{p,rr}},\\
\mathbf D&=\mathrm{diag}(1/\theta_{2w}^B,1/\theta_{2w}^E),&
\mathbf N&=(\mathbf D\mathbf S_{p,BE})\mathbf D,\\
\sigma_{ang}&=\sqrt{\mathrm{eigmax}(\mathbf N)}.
\end{aligned}
```

```math
\mathrm{delete}\iff
\sigma_{ang}>c_g\quad\mathrm{or}\quad \sigma_r^->(c_g\cdot1.5)(2h_g).
```

1. Take the position block $`\mathbf P^-_{pp}`$ of the [combined prediction](#eq-07-027) at $`t`$. Evaluate the [position Jacobian](04_coordinates_earth.md#eq-04-031) $`\mathbf H_p`$ at its mean. Project in the indicated order without measurement noise. The diagonal square roots of $`\mathbf S_p`$ give $`\sigma^-_r,\sigma^-_B,\sigma^-_E`$.
2. Scale the bearing and elevation block $`\mathbf S_{p,BE}`$ by the respective [two-way beamwidths](06_radar_sensor_model.md#eq-06-027) in radians. Use the predicted bearing and predicted elevation minus face tilt as in [7.0.1](#701-common-conventions).
3. The widest axis of the scaled ellipse gives $`\sigma_{ang}`$ in beamwidth units. Number the two angular axes 1 and 2 here. With entries $`s_{ij}`$ of $`\mathbf N`$, use the upper off-diagonal $`s_{12}`$ directly.

```math
\mathrm{eigmax}(\mathbf N)=
0.5\left(s_{11}+s_{22}+\sqrt{(s_{11}-s_{22})^2+(4s_{12})s_{12}}\right).
```

For example, with the default [gate half-length](06_radar_sensor_model.md#mdl-rad-range-v1) $`h_g=775`$ m and multiplier $`c_g=1`$, the full length is 1,550 m. The track passes this check if the range standard deviation is exactly 2,325 m and the angular standard deviation is exactly one beamwidth. Exceeding **either** limit triggers deletion [D].

#### 7.10.3 Decision order and effects

The tracker applies the [deletion checks](#7101-primary-rules) at the end of a look on an already confirmed track and at every management tick ([`TM_TICK`](03_execution_semantics.md#322-queued-events)). Ticks occur at each positive multiple of the [check period](#7104-parameters) through $`T_{end}`$. A tick visits the live tracks in increasing ID order and skips the track of a running look. A look that confirms a track skips the deletion checks, while a tentative track can end with `INIT_FAIL` after its own look ([acquisition](#774-acquisition-look-outcome), [confirmation](#mdl-trk-confirm-v1)).

A policy ends a track by [rejecting or shedding it](08_resource_management.md#admission-transitions) (`REJECT` or `SHED`), and [`SCENARIO_END`](03_execution_semantics.md#333-processing-loop) ends all remaining tracks in increasing ID order.

A termination follows the steps below. The tracker completes them for one track before it turns to the next. At look end they come after the [outcome and any queued `TRACK` completion](#713-event-processing-order).

1. For a policy action, notify the evaluator of the action.
2. Unless the reason is `SCENARIO_END`, let the evaluator check the track before its removal.
3. Write the end event below and the `END` record with track ID, time and reason. A rejection or shedding adds [`TRACK_REJECT` or `TRACK_SHED`](08_resource_management.md#admission-transitions).
4. Unless the reason is `SCENARIO_END`, [cancel the track's unstarted jobs](08_resource_management.md#alg-8-18).
5. For a confirmed track ended by a deletion check or by `SHED`, request [delivery of the deletion hook](08_resource_management.md#86a2-hooks-and-timing).
6. Close the track's totals, which include the jobs just canceled, and remove the track. Its ID is not used again.

The end event uses the prediction for the time of termination.

| Event | Reported values and geometric limits |
|---|---|
| `COVERAGE_EXIT` | The prediction failed [EQ-07-059](#eq-07-059). Report the coverage reason (`FOV_ANGLE`, `RANGE_WINDOW` or `EARTH_BLOCK`). Include predicted range, bearing and elevation only for slant range $`r\ge1`$ m. Below 1 m the reason is `RANGE_WINDOW`. |
| `TRACK_DELETE` | For every other end, report the end reason, consecutive missed detections and existence probability if maintained. Include $`\sigma^-_r`$ and $`\sigma_{ang}`$ from [EQ-07-058](#eq-07-058) only for $`r\ge1`$ m and horizontal distance at least $`10^{-6}r`$, even when the safeguard is disabled. |

#### 7.10.4 Parameters

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `track_mgmt.delete.count_k` | $`K`$ | `COUNT-K` threshold | — | `int64` | 6 | [1, 50] | [MathWorks (2026)](C_references.md#mw-trackhistorylogic) | [P] | `REFERENCE · experimental` |
| `track_mgmt.delete.score_dl` | $`\Delta L`$ | `SCORE` threshold | — | `float64` | 5.0 | (0, 50] | [MathWorks (2026)](C_references.md#mw-trackscorelogic) | [P] | `REFERENCE · experimental` |
| `track_mgmt.delete.no_update_s` | $`T_{nu}`$ | `NO-UPDATE` timeout | s | `float64` | 100.0 | (0, 3600] | [Bar-Shalom et al. (2005)](C_references.md#barshalom2005pda) | [P] | `REFERENCE · experimental` |
| `track_mgmt.covguard` | — | Enable the safeguard (`OFF` is experimental) | — | `enum{ON, OFF}` | ON | — | Limit uncertainty between looks (ADR-0039) | [A] | `REFERENCE` |
| `track_mgmt.covguard_factor` | $`c_g`$ | Safeguard multiplier | — | `float64` | 1.0 | [0.1, 10] | Scale both limits together (ADR-0039) | [A] | `REFERENCE` |

The following internal constant has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| `TM_TICK` period | 50,000 µs | Check between looks on a fixed time grid [A] (ADR-0702). |

**Record of MDL-TRK-DELETE-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | [Step 2](#7101-primary-rules) selects `EXISTENCE` (default) or one experimental rule, `COUNT-K`, `SCORE` or `NO-UPDATE`. |
| Code | [deletion.cpp](../../src/control/trackmgmt/deletion.cpp), [deletion.hpp](../../src/control/trackmgmt/deletion.hpp) |
| Tests | [TV-TRK-009](#tv-trk-009) for the fixed-count comparison, [TV-TRK-019](#tv-trk-019), [TV-TRK-026](#tv-trk-026), [TST-TRK-022](#tst-trk-022) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-022"></a>REQ-TRK-022 | The track manager shall check deletion only at the [specified times and in priority order](#7101-primary-rules). | Exact reason and sequence of tests in 12 cases. With a 5 s timeout, keep the track 5,000,000 µs after its last update and delete it 1 µs later. Skip a running look's track. | [test_delete.cpp](../../tests/unit/tracker/test_delete.cpp), [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) and [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[TST-TRK-022]` |
| <a id="req-trk-023"></a>REQ-TRK-023 | When reached and enabled, the safeguard shall delete the track if either limit in [EQ-07-058](#eq-07-058) is exceeded. | Exact decisions, including each limit alone, and four standard deviations within relative `1e-6` at each of four times. | [test_delete.cpp](../../tests/unit/tracker/test_delete.cpp) `[TV-TRK-019]` |

## 7.11 Predicted coverage exit

<a id="mdl-trk-covexit-v1"></a>
### MDL-TRK-COVEXIT-v1 Coverage exit from predicted position

This model ends a track whose predicted position has left the region that the radar can observe. It tests the mean position predicted for the [check time](#7101-primary-rules) $`t`$, from the [acquisition prediction](#eq-07-038) until the filter starts and from the [combined IMM prediction](#eq-07-027) afterward.

<a id="eq-07-059"></a>
**EQ-07-059 Predicted coverage condition** [A] to apply the radar's coverage limits using only the track estimate (ADR-0021)

```math
\mathrm{inside}\iff C\big(\hat{\mathbf p}^-(t);\tau_e(w),m_r\big).
```

Apply [EQ-04-038](04_coordinates_earth.md#eq-04-038) to the predicted ENU position $`\hat{\mathbf p}^-`$ with the configured waveform's pulse duration $`\tau_e(w)`$.
Use the [longest dwell](06_radar_sensor_model.md#mdl-rad-dwell-v1) for this test at both look end and the management tick. A target outside a short look's window can still be within tracking coverage.

The following internal constant has no configuration key.

| Quantity | Value | Purpose |
|---|---|---|
| Range margin $`m_r`$ | 0 m | Use the whole potential receive window [A]. |

[Section 7.10.3](#7103-decision-order-and-effects) gives the event for a coverage exit.

**Record of MDL-TRK-COVEXIT-v1** ([registry](../../registry/trk.toml))

| Field | Specification |
|---|---|
| Variants | `PREDICTED` (default, only variant) uses the mean without its uncertainty. |
| Code | [coverage_exit.cpp](../../src/control/trackmgmt/coverage_exit.cpp) |
| Tests | [TV-TRK-020](#tv-trk-020), [TST-TRK-023](#tst-trk-023) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-trk-024"></a>REQ-TRK-024 | The tracker shall apply the configured [coverage test](04_coordinates_earth.md#eq-04-038) to the predicted position. | Exact decision and reason in nine angle and range cases. Receive-window endpoints within `5e-7` m. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-020]` |

## 7.12 Coasting and missed detections

### 7.12.1 Coasting

A missed detection gives the filter nothing to correct, so the track *coasts*. Until the next update, predictions start from the same estimate. As the prediction interval grows, the predicted uncertainty can grow with it.

The [look still counts](#713-event-processing-order). The table shows what changes after an own missed detection.

| Quantity | Change |
|---|---|
| State, covariance, mode probabilities, `t_last_update_us`, `nis_last`, `nis_dim` and `meas_last` | None |
| `n_looks`, `t_last_look_us` and `snr_hist` | The look is counted, dated and added to the history with `NaN` statistics. |
| `consecutive_misses` | Increases by one. The next own hit or opportunistic update sets it to zero. |
| `p_exist`, if the track has one | [EQ-07-042](#eq-07-042) reduces the probability, subject to the [floor](#eq-07-045). A higher detection estimate gives a larger reduction before limiting. The [model guide](../model_guide.md#existence-probability) shows how many missed detections bring it below the deletion threshold. |
| `pd_hat` | The default estimator keeps its fit until the next own hit or opportunistic update ([7.9.2](#792-look-samples)). The value can still change with the predicted position. |
| Score drop | On a confirmed track, increases by the term in [EQ-07-056](#eq-07-056). |
| Status | Decided as after any own look, by the rules for [acquisition](#774-acquisition-look-outcome), [confirmation](#mdl-trk-confirm-v1) or [deletion](#7101-primary-rules). |
| Next job | The host requests it if the track remains tentative. For a track still in service the policy chooses the next job, including [after a missed detection](08_resource_management.md#mdl-rrm-relook-v1). |

### 7.12.2 Predicting a past time

A request at or before the estimate time uses $`\Delta=0`$ because the noise model needs a nonnegative interval [A]. The [prediction](#731-mode-states) still runs. In particular, the `CA` mode with `DWNA` adds acceleration variance even at zero duration. The stored estimate is unchanged.

A backward prediction for the association gate produces `W-BACKPRED` at processing time. Queries and pointing give no warning. A correction whose measurement precedes the posterior stops the run ([7.4.6](#746-procedure)).

## 7.13 TrackView and planning functions

A policy reads a `TrackView` for the latest estimate of a track, a `LookOutcome` for the result of one look and the planning functions for a prediction at a time of its choice. The [model guide](../model_guide.md#what-a-policy-can-read) introduces them. [CH08](08_resource_management.md#track-visibility) specifies which tracks a policy can see.

### 7.13.1 `TrackView`

The tracker refreshes a track's view when it processes the cue, after each group of an [opportunistic update](#766-opportunistic-updates-and-unassociated-detections), after the decision at the end of its own look and at `TRACK_CONFIRM`. The estimate holds for `t_last_update_us`, while `pd_hat` refers to the last refresh time. Both stay fixed between refreshes. For any other time use the [planning functions](#7133-planning-functions).

The host adds `pending` when it copies the view for the policy. `track(id)` copies it at the read, and [CH08](08_resource_management.md#86a2-hooks-and-timing) gives the time of the copy that a hook receives.

Times are in µs. A dash in the unit column marks a code, count, probability or other dimensionless value. Unless a row names an initial value, a field is set from the first view on.

| Field | Unit | Value |
|---|---|---|
| `id`, `status` | — | Track ID from 1 in creation order. `INIT` during acquisition and confirmation, then `CONFIRMED`, including any wait for admission. |
| `t_created_us`, `t_confirmed_us` | µs | Cue processing time and confirmation decision time. The latter is −1 while tentative. |
| `p_exist` | — | Existence probability after the last own look or opportunistic update ([7.8.2](#782-update-timing)). It stays fixed between them. `NaN` until the track has one. |
| `pd_hat` | — | For a confirmed track, the [detection probability estimate](#mdl-trk-pdest-v1) at the position predicted for the refresh time with `waveform_decl`, `k_decl`, the run's look rule and its threshold for that count. `NaN` while tentative, for predicted range below 1 m or on an unavailable or failed estimate. |
| `n_looks`, `n_hits` | — | Completed own looks and those with a hit, including initiation and confirmation. Both start at zero. |
| `n_opp` | — | Other tracks' looks that updated this track, counted once per look, initially zero. |
| `consecutive_misses` | — | Own missed detections since the latest own hit or opportunistic update, initially zero. |
| `t_last_look_us` | µs | First dwell start $`t_s`$ of the last completed own look, −1 before any. |
| `t_last_update_us` | µs | [Least-squares reference time](#eq-07-037) in acquisition, then the IMM posterior time $`t_{post}`$. Initialization uses that same reference time. |
| `x_upd`, `p_upd` | m, m/s and products | At `t_last_update_us`, ENU position then ENU velocity and their $`6\times6`$ covariance. Use the fit during acquisition, then the [combined posterior](#eq-07-031). |
| `n_modes`, `mode_names`, `mu` | — | Active count, mode IDs and weights at the estimate time, in filter order. Acquisition gives one `CV` mode of weight 1. Inactive entries up to capacity 3 are `NONE` and `NaN`. |
| `mode_x`, `mode_p` | m, m/s, m/s², rad/s and products | Each mode's posterior and covariance in the [ten-component union state](#eq-07-018), with the acquisition fit in components 0–5 before initialization. Absent components, their covariance rows and columns, and unused modes contain `NaN`. |
| `nis_last`, `nis_dim` | — | [Gate statistic and dimension](#722-measurements-per-look) of the last IMM correction, `NaN` and 0 before the first. |
| `range_upd_m`, `b_upd_rad`, `e_upd_rad` | m, rad, rad | [Slant range, bearing and elevation](04_coordinates_earth.md#eq-04-009) of the position in `x_upd`. These and both broadside angles are `NaN` below 1 m. |
| `b_bs_upd_rad`, `e_bs_upd_rad` | rad | Bearing unchanged and elevation minus face tilt, both at the estimate time. |
| `n_snr_hist`, `snr_hist` | — | Count and history of the last 20 completed own looks, oldest first. The count starts at zero. Read only the first `n_snr_hist` entries. |
| `waveform_decl`, `k_decl` | — | Configured waveform ID (8) and class dwell count, independent of the count requested for a particular job. |
| `cls` | Mixed | Scenario class `id`, dimensionless `weight`, lateral and longitudinal acceleration bounds `a_lat_max_mps2` and `a_lon_max_mps2` in m/s² and speed bounds `v_min_mps` and `v_max_mps` in m/s. |
| `pending` | Mixed | The unstarted `TRACK` job of the track when the host copies the view. It gives `release_us` ($`r_J`$) and `deadline_us` ($`d_J`$) in µs, resolved dwell count `k` and `started` false. Empty if there is none. For the job's actual cost read `pending_job(id)` and use [`JobView::exec_us`](08_resource_management.md#eq-08-001). |
| `meas_last` | Mixed | Latest qualifying own measurement, empty until one qualifies. [7.13.5](#7135-track_viewhpp-declarations) gives its fields and replacement rules. |

Each `SnrSample` in `snr_hist` holds `t_start_us` ($`t_s`$, µs), `k` (actual count), `waveform` (first waveform ID), `comb` (`BLAIR_OR` or `NCI`) and six linear power statistics `y` in noise units. The [outcome](#7132-lookoutcome) uses the same convention for `y_dwell`. Entries without a value are `NaN`. For `NCI`, entry 0 holds the assigned sum. For `BLAIR-OR`, each dwell's first assigned value goes at its zero-based index. A probabilistic update supplies only the [representative's](#767-experimental-ipda-pda) value in entry 0.

### 7.13.2 `LookOutcome`

A `LookOutcome` describes what one look did to its scheduled track. The tracker forms it at the end of every `INIT`, `CONFIRM` and `TRACK` look, including when the look ends the track. A policy receives it only for `TRACK` looks, through its [completion hook](08_resource_management.md#86a2-hooks-and-timing).

| Field | Unit | Value for this look |
|---|---|---|
| `job_id`, `track_id`, `kind` | — | Job and scheduled track IDs and `LookKind` (`TRACK`, `INIT` or `CONFIRM`). |
| `t_start_us`, `t_first_dwell_us`, `t_end_us` | µs | Dispatch $`s_J`$, first dwell start $`t_s`$ and completion $`f_J`$, respectively. |
| `k`, `waveform` | — | Actual dwell count and waveform IDs in dwell order. Unused entries through the sixth are zero. |
| `comb`, `eta` | — | Look rule and its linear [threshold](08_resource_management.md#eq-08-028). |
| `aim_range_m`, `aim_b_rad`, `aim_e_rad` | m, rad, rad | Gate center and commanded bearing and elevation of the first dwell. |
| `detected`, `y_dwell` | — | True for a [hit](#711-inputs-and-outputs). The statistics follow [`SnrSample.y`](#7131-trackview), including `NaN` for missing values. |
| `nis` | — | [Gate statistic for this look](#722-measurements-per-look), `NaN` without an assignment. |
| `pd_hat_used` | — | [Detection probability](#mdl-trk-pdest-v1) for the actual command and count before incorporating this sample, including on a hit. `NaN` if the track entered the look without an existence probability. |
| `p_exist_after` | — | Existence probability after the decision, `NaN` if still absent. A look that initializes existence can therefore supply this field with `pd_hat_used` still `NaN`. |
| `consecutive_misses_after` | — | Count after this look, zero on a hit. |
| `n_opp_updates` | — | Distinct other tracks updated by this look, zero if none. It can be positive when `detected` is false. |
| `deleted`, `delete_reason` | — | Whether this look ends the track and why. The reason is one of the [deletion reasons](#7101-primary-rules) or `INIT_FAIL`, and `NONE` if the track survives. |
| `view_after` | — | Refreshed [track view](#7131-trackview) after that decision, before termination. A later policy action does not revise the outcome. |

### 7.13.3 Planning functions

The five [`ReadContext` queries](../../include/pharos/plugin_api.hpp) take a track ID `id` and an absolute time $`t`$ in µs, which may lie beyond the current time. [CH08 8.6.4](08_resource_management.md#864-types-and-c-declarations) gives the results for hidden tracks and invalid arguments and the errors near the site. No query changes the stored estimate. A time before the estimate follows [7.12.2](#7122-predicting-a-past-time).

Position and velocity come from the [combined prediction](#eq-07-027) at $`t`$. Before the filter starts, the host can use the [acquisition predictor](#eq-07-038) with one mode of weight 1. A failed combined IMM prediction follows the [numerical status rule](03_execution_semantics.md#inf-num-v1).

| Query | Successful result |
|---|---|
| `predict_state(id, t)` | `PredictResult` with `status = OK`. `x_pred` and `p_pred` give the predicted ENU state and covariance in the order and units of `x_upd` and `p_upd`. `n_modes` counts the predicted weights `mu_pred` in mode order. Unused weights are `NaN`. |
| `predict_pos_cov(id, t)` | `PosCovResult` with `status = OK`. `p_enu_m` and `p_cov_m2` give the position in m and its $`3\times3`$ covariance in m². `r_m`, `b_rad` and `e_rad` give range in m and angles in rad. `s_rbe` is $`\mathbf S_p`$ of [EQ-07-058](#eq-07-058) in m², m·rad and rad². |
| `accel_estimate(id, t)` | Three ENU acceleration components in m/s². Return zeros before IMM initialization or for a single mode. Otherwise use the predicted mode states below. |

<a id="eq-07-062"></a>
**EQ-07-062 Mode-implied acceleration** [D]

```math
\hat{\mathbf a}=\sum_j\mu^-_j\mathbf a_j,\quad
\mathbf a_{CV}=\mathbf 0,\quad
\mathbf a_{CT}=(-\omega v_N,\omega v_E,0)^\top,\quad
\mathbf a_{CA}=\mathbf a.
```

For each axis, sum from zero in mode order, using predicted weight $`\mu^-_j`$. The turn mode uses its predicted turn rate $`\omega`$ and north and east velocities $`v_N,v_E`$. The acceleration mode supplies its predicted acceleration directly.

`expected_snr_db` and `plan_pd` scale the fitted reference SNR by [EQ-07-048](#eq-07-048) at the range, bearing and elevation predicted for $`t`$. They do not clip the direction to a command.

<a id="mdl-pln-snr-v1"></a>
### MDL-PLN-SNR-v1 Expected SNR for planning

`expected_snr_db(id, waveform, k, t)` estimates mean signal strength for one dwell and for the sum over the proposed look. It uses the maximum-likelihood estimate $`\hat u`$ from [EQ-07-052](#eq-07-052) and the scale factor $`g`$ for the predicted geometry.

<a id="eq-07-060"></a>
**EQ-07-060 Expected SNR, [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.2) and (2.8) for range scaling** [D]

```math
\mathrm{SNR}_1=\hat u+10\log_{10}g,\qquad
\mathrm{SNR}_k=\mathrm{SNR}_1+10\log_{10}k.
```

On success return `SnrPlan` with `status = OK` and these two values as `snr1_db` and `snrk_db` in dB. Use the unclipped scale in dB. Both look rules use the same sum.

**Record of MDL-PLN-SNR-v1** ([registry](../../registry/pln.toml))

| Field | Specification |
|---|---|
| Variants | `LINK-R4` (default, only variant) uses fourth-power range scaling with the [radar factors](#eq-07-048). |
| Domain and errors | Check arguments first, then require a valid fit and a nonempty fitting window. Either failure returns the [corresponding status](08_resource_management.md#track-visibility) before prediction. |
| Code | [expected_snr.cpp](../../src/control/plan/expected_snr.cpp) |
| Tests | [TV-TRK-017](#tv-trk-017), [TST-PLN-001](#tst-pln-001) |

<a id="mdl-pln-pd-v1"></a>
### MDL-PLN-PD-v1 Detection probability for planning

`plan_pd(id, waveform, k, t, basis)` returns the probability of detection in the proposed look. Select $`\hat u`$ with `basis = 0` or $`u_{LB}`$ with `basis = 1`. Convert the selected dB value to linear SNR, scale and clip by [EQ-07-048](#eq-07-048), then use the configured look rule and [threshold](08_resource_management.md#eq-08-028). Return the probability without $`P_{cap}`$.

Use the scan fluctuation selected by `track_mgmt.pdest.fluct`, with the same mean $`\bar\Re`$ in every dwell. [N5](03_execution_semantics.md#3105-n5-pd-mixture-series-detection-probability) gives the calculation for each look rule and dwell count.

For `BLAIR-OR` the dwells share a fluctuating signal. Equivalently, condition on its single-dwell linear SNR $`x`$, take the probability of at least one detection and average over $`x`$ as in [EQ-06-067](06_radar_sensor_model.md#eq-06-067).

<a id="eq-07-061"></a>
**EQ-07-061 Integral representation of scan-type `BLAIR-OR` look detection probability** [D]

```math
P_D^{plan}=\int_0^\infty
\left[1-\left(1-Q_1(\sqrt{2x},\sqrt{2\eta})\right)^k\right]
\gamma(x;m,\bar\Re/m)\,dx.
```

Here $`Q_1`$ is the first-order Marcum Q function and $`\gamma(x;m,\bar\Re/m)`$ is the gamma density with shape $`m`$ (2 for `SW3`, 1 for `SW1`) and scale $`\bar\Re/m`$.

**Record of MDL-PLN-PD-v1** ([registry](../../registry/pln.toml))

| Field | Specification |
|---|---|
| Variants | `EXACT` (default, only variant) averages over the assumed fluctuation. |
| Domain and errors | [Invalid arguments](08_resource_management.md#track-visibility) give `NaN` before prediction. A missing fit, an empty window or a failed probability calculation gives `NaN` after prediction and scaling. |
| Code | [plan_pd.cpp](../../src/control/plan/plan_pd.cpp) |
| Tests | [TV-TRK-014](#tv-trk-014), [TST-PLN-001](#tst-pln-001) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-pln-001"></a>REQ-PLN-001 | `EXACT` shall reproduce [TV-TRK-014](#tv-trk-014). | Absolute error at most `1e-6` for 20 probabilities, both look rules and both fluctuation laws. | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-014]` |
| <a id="req-trk-025"></a>REQ-TRK-025 | `TrackView`, `LookOutcome` and the planning queries shall exclude truth data types. | Zero occurrences of the two checked world-include prefixes or of `TruthSidecar`, `TruthState` and `TargetId` in the scanned files. | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]` [TST-TRK-001](#tst-trk-001) |

### 7.13.4 Records supplied by this chapter

The tracker writes the events below to `events.csv` and supplies its columns of `looks.csv`, `updates.csv`, `detections.csv` and `tracks.csv` ([user guide](../user_guide.md#record-files-and-main-columns)). The `README.txt` of a run folder explains the columns of each event. An event at the end of a look carries the time $`f_J`$, while the time of an estimate comes from its measurement.

| Event | Written when |
|---|---|
| `TRACK_INIT` | A cue starts a track. |
| `TRACK_UPDATE` | A detection adds an acquisition fix or corrects a track. An `IPDA-PDA` update writes one event per gated detection in bin order. |
| `UNASSOCIATED_DETECTION` | No track receives a detection (`NONE` and no track ID in `detections.csv`). |
| `PDEST_UPDATE` | The [detection probability estimator](#794-cmle-lb) refits. |
| `TRACK_CONFIRM` | A track is [confirmed](#775-existence-probability-at-confirmation). |
| `COVERAGE_EXIT` or `TRACK_DELETE` | A track [ends](#7103-decision-order-and-effects). |

`TRACK_UPDATE` reports $`d_c^2`$ and, if a mode decided the gate, also $`d_g^2`$ with the name of that mode. `TRACK_UPDATE`, `UNASSOCIATED_DETECTION` and `PDEST_UPDATE` need `logging.level` = `L3`. A missed detection and the start of the filter have no separate event. The hashed [`track/1` stream](12_logs_manifest.md#track1) records them as `MISS` and `INIT_STATE`.

After [look processing](#713-event-processing-order), report [assignments](#765-dwell-groups-and-updates) with their track IDs in `detections.csv` in sensor return order, dwell lists first and the integrated list last.

For each filter correction, write the events first, then the tracker fields of `updates.csv` and the hashed `UPDATE`. Both carry the posterior state, covariance and mode weights, with the existence probability as it stood at correction time, before [counting the look](#713-event-processing-order). [Section 7.2.2](#722-measurements-per-look) identifies the detection each result describes. An acquisition fix produces neither an `updates.csv` row nor an `UPDATE`.

Notify the evaluator after each own or opportunistic correction and each acquisition fix. For `IPDA-PDA` send one notification for the entire gate set. [CH11 11.0.3](11_evaluation_metrics.md#1103-inputs-and-call-sites) describes what the evaluator receives.

**Totals of a track.** `tracks.csv` sums the beam time as $`f_J-s_J`$ over the own looks and the energy one dwell at a time in execution order. Update the maximum count of consecutive missed detections after counting each own look. The maximum and mean intervals between successive job starts stay blank for fewer than two own looks. The mean is the time from the first to the last start divided by `n_looks - 1`. Both intervals include `INIT` and `CONFIRM` looks. The [revisit metrics](11_evaluation_metrics.md#eq-11-030) use `TRACK` looks only.

### 7.13.5 `track_view.hpp` declarations

[track_view.hpp](../../include/pharos/track_view.hpp) declares the view, outcome, enumerations and planning results. Its `MeasLast` value supplies the [Watson–Blair revisit rule](09_scheduling_algorithms.md#eq-09-050) with the measurement time `t_meas_us` in µs, `range_m` and `sigma_r_m` in m, and `sigma_b_rad` and `sigma_e_rad` in rad. The three sigmas are the reported standard deviations.

**Replacing `meas_last`.** Consider only own looks. If no row below supplies a replacement, keep the previous value. An opportunistic update never replaces it.

| Stage or update | Measurement to retain |
|---|---|
| Acquisition | First assigned detection of the look without `domain_warn`, the one used for the least-squares fix. |
| Ordinary IMM | First update in the look using range, bearing and elevation together. With `FIRST-DWELL`, a range-only update due to `domain_warn` uses up the range, so later angle-only updates cannot qualify. With `ALL-DWELLS` a later unflagged detection can qualify. |
| Own `IPDA-PDA` during confirmation or tracking | The [representative](#767-experimental-ipda-pda) detection, only if it has no `domain_warn`. |

## 7.14 Test vectors and tests

### 7.14.1 Test vectors

The files below give the inputs and expected values. A scaled tolerance multiplies the stated limit by the larger of one and the absolute reference value. For rounded entries, `near_printed` also accepts half a unit of the last printed place times 1.0000001. The gate tests apply this allowance only to entries with at least ten significant digits.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-trk-001"></a>TV-TRK-001 | Gate defaults and threshold transfer, chi-square probabilities and quantiles, detector thresholds and $`\delta`$ | Exact settings and decisions, relative `1e-10` for tables and `1e-12` for selected quantiles | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-001]` |
| <a id="tv-trk-002"></a>TV-TRK-002 | Two- and three-mode transition probabilities and two-mode stationarity | Absolute `1e-10` for matrices and `1e-15` for stationary mass | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-002]` |
| <a id="tv-trk-003"></a>TV-TRK-003 | Coordinated turn, two Jacobian rows, central differences and speed conservation | Relative `1e-10` for full-precision values (absolute at zero), scaled `3e-7` for differences and relative `1e-15` for speed | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-003]` |
| <a id="tv-trk-004"></a>TV-TRK-004 | Turn coefficients and derivatives on either side of the series boundary and at zero | Relative `1e-10` or tighter, exact at zero including the sign of the first derivative of the sinc function | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-004]` |
| <a id="tv-trk-005"></a>TV-TRK-005 | Measurement, position Jacobian and coordinate round trip | Relative `1e-10` (absolute at zero), absolute `1e-11` m on return | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-005]` |
| <a id="tv-trk-006"></a>TV-TRK-006 | `ZERO-FILL` IMM predictions and six updates, including mode probabilities, combined NIS on the selected components, combined state, deviations, turn rate and final prediction | Scaled `1e-9` for combined state, absolute `1e-9` for probabilities and relative `1e-9` otherwise | [test_imm.cpp](../../tests/unit/tracker/test_imm.cpp) `[TV-TRK-006]` |
| <a id="tv-trk-007"></a>TV-TRK-007 | `AUGMENT-OWN` on the same sequence and quantities as [TV-TRK-006](#tv-trk-006) | As in [TV-TRK-006](#tv-trk-006) | [test_imm.cpp](../../tests/unit/tracker/test_imm.cpp) `[TV-TRK-007]` |
| <a id="tv-trk-008"></a>TV-TRK-008 | `MAHAL` assignment pairs in order and total cost | Exact pairs, absolute `5e-7` for cost | [test_assoc.cpp](../../tests/unit/tracker/test_assoc.cpp) `[TV-TRK-008]` |
| <a id="tv-trk-009"></a>TV-TRK-009 | Count to deletion by recurrence and approximation, and probability of false deletion by dynamic programming, including a fixed count of six | Exact counts, absolute `1e-5` for probabilities and 0.05 or 0.005 percentage points for fixed counts | [test_exist.cpp](../../tests/unit/tracker/test_exist.cpp) `[TV-TRK-009]` |
| <a id="tv-trk-010"></a>TV-TRK-010 | Existence before and after updates, deletion step and independence from the gate threshold at fixed $`P_G`$ | Relative `1e-10`, exact step and identical bits across gate thresholds | [test_exist.cpp](../../tests/unit/tracker/test_exist.cpp) `[TV-TRK-010]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TV-TRK-010]` |
| <a id="tv-trk-011"></a>TV-TRK-011 | Probability of disappearance, bound and largest probability in the comparison grid | Relative `1e-12` for probability and bound, absolute `5e-4` percentage points for maximum | [test_exist.cpp](../../tests/unit/tracker/test_exist.cpp) `[TV-TRK-011]` |
| <a id="tv-trk-012"></a>TV-TRK-012 | Single-dwell `SW3` mean SNR, density, log density, survival and log cumulative probability | Relative `1e-12` for SNR and `1e-10` otherwise | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-012]` |
| <a id="tv-trk-013"></a>TV-TRK-013 | Eight `SW1` and `SW3` log densities and cumulative probabilities | Absolute `1e-9` for logs, relative `1e-9` for probabilities | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-013]` |
| <a id="tv-trk-014"></a>TV-TRK-014 | Planning probabilities for both look rules, both fluctuation laws and five dwell counts, `SW3` `NCI` against the cumulative distribution and two invalid counts | Absolute `1e-6` for tables and `1e-9` for distribution agreement, exact status | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-014]` |
| <a id="tv-trk-015"></a>TV-TRK-015 | Five `CMLE-LB` fits, capped existence inputs and planning probabilities | Absolute `2e-4` dB and `1e-5` in probability | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-015]` |
| <a id="tv-trk-016"></a>TV-TRK-016 | `MEDIAN5` reference power and probability, including the lower middle value for even counts | Absolute `5e-7` dB and `1e-7` in probability, relative `1e-12` for the even-count linear value | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-016]` |
| <a id="tv-trk-017"></a>TV-TRK-017 | SNR scaling with range, waveform and pointing, and expected SNR per dwell and per look | Relative `1e-10` for full broadside values and `1e-12` for scan factors, exact three-dwell increment | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-017]`, [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-017]` |
| <a id="tv-trk-018"></a>TV-TRK-018 | Least-squares state and standard deviations for cue only, three fixes and eight fixes with different spacings | Relative `1e-8`, absolute `1e-9` m/s for zero velocity, exact reference times where checked | [test_init.cpp](../../tests/unit/tracker/test_init.cpp) `[TV-TRK-018]` |
| <a id="tv-trk-019"></a>TV-TRK-019 | Predicted deviations and safeguard decisions at four times, including separate range and angle triggers | Relative `1e-6` and exact decisions | [test_delete.cpp](../../tests/unit/tracker/test_delete.cpp) `[TV-TRK-019]` |
| <a id="tv-trk-020"></a>TV-TRK-020 | Receive-window endpoints and nine direct coverage decisions with reasons | Absolute `5e-7` m and exact decisions and reasons | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-020]` |
| <a id="tv-trk-021"></a>TV-TRK-021 | False-alarm densities, squared distances, likelihoods and existence with false alarms enabled, including `NCI` density cases | Relative `1e-9`, relative `1e-7` for $`1-p`$ | [test_pda.cpp](../../tests/unit/tracker/test_pda.cpp) `[TV-TRK-021]` |
| <a id="tv-trk-022"></a>TV-TRK-022 | Process noise entries for all three motion models and selected continuous-noise results against matrix exponentials | Relative `1e-10` for entries, `1e-13` and `1e-12` for the two exponential comparisons | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-022]` |
| <a id="tv-trk-023"></a>TV-TRK-023 | Association weights, likelihoods, mode probabilities and mixed existence | Relative `1e-9`, relative `1e-7` for $`1-p`$ and absolute `1e-15` for the first weight sum | [test_pda.cpp](../../tests/unit/tracker/test_pda.cpp) `[TV-TRK-023]` |
| <a id="tv-trk-024"></a>TV-TRK-024 | Acquisition and confirmation decisions, including all 4,096 default acquisition patterns and two-dwell fix selection | Exact steps, counts and decisions, relative `1e-12` for sampled existence probabilities | [test_init.cpp](../../tests/unit/tracker/test_init.cpp) `[TV-TRK-024]`, [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[TV-TRK-024]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TV-TRK-024]` |
| <a id="tv-trk-025"></a>TV-TRK-025 | Window and waiting samples over 30 own looks and an opportunistic update | Exact indices at checkpoints and bit-identical lower bounds across two sequences of missed detections | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-025]` |
| <a id="tv-trk-026"></a>TV-TRK-026 | Deletion priority, conditions reached and track manager decisions including timeout equality | Exact sequence and reasons | [test_delete.cpp](../../tests/unit/tracker/test_delete.cpp) `[TV-TRK-026]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TV-TRK-026]` |
| <a id="tv-trk-027"></a>TV-TRK-027 | How the log determinant changes the winning pair and costs | Exact pair and relative `1e-9` for statistics and costs | [test_assoc.cpp](../../tests/unit/tracker/test_assoc.cpp) `[TV-TRK-027]` |
| <a id="tv-trk-028"></a>TV-TRK-028 | Probabilistic update with separate measurement covariances, including hypothesis states, mixture, uncertainty and weights | Relative `1e-9` or tighter, absolute `1e-6` also allowed for states and deviations, relative `1e-7` for $`1-p`$ | [test_pda.cpp](../../tests/unit/tracker/test_pda.cpp) `[TV-TRK-028]` |
| <a id="tv-trk-029"></a>TV-TRK-029 | Predictions, range intervals and all three gates for detection a, accepted by all three | Relative `1e-9`, absolute `1e-9` for log determinants and posterior mode probabilities, exact decisions | [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TV-TRK-029]` |
| <a id="tv-trk-030"></a>TV-TRK-030 | Rejection of b only by `COMBINED` at 16 and resulting records. `COMBINED` accepts b6 at 16 and rejects it at the 99th percentile of the chi-square distribution with three degrees of freedom (about 11.345). | As in [TV-TRK-029](#tv-trk-029), absolute `1e-9` m and `1e-12` rad for recorded range and bearing innovations | [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TV-TRK-030]`, [test_rows.cpp](../../tests/unit/tracker/test_rows.cpp) `[TV-TRK-030]` |
| <a id="tv-trk-031"></a>TV-TRK-031 | Statistics and densities for c, rejected by all three gates | Relative `1e-9` and exact decisions | [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TV-TRK-031]` |
| <a id="tv-trk-032"></a>TV-TRK-032 | Ties, equality at 16, the next higher range input and a three-mode decision | Exact modes and decisions, relative `1e-9` with absolute `1e-9` also allowed for log determinants | [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TV-TRK-032]` |
| <a id="tv-trk-033"></a>TV-TRK-033 | Winning pairs and costs under `COMBINED` and `MODE-UNION` for each cost rule | Exact pairs and relative `1e-9` for statistics and costs | [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TV-TRK-033]` |

### 7.14.2 Tests

The public suite has no dedicated test for <a id="tst-trk-002"></a>TST-TRK-002 (event replay), <a id="tst-trk-004"></a>TST-TRK-004 (field types and units), <a id="tst-trk-019"></a>TST-TRK-019 (forced loss) or <a id="tst-trk-024"></a>TST-TRK-024 (filter consistency).

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-trk-001"></a>TST-TRK-001 | Scan `src/control` C++ sources and headers and `track_view.hpp` for five include or truth strings | Zero matches | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]` |
| <a id="tst-trk-003"></a>TST-TRK-003 | Compare final state, covariance, mode probabilities, existence and update time with and without calls to all five prediction queries | Identical bytes for the first three, exact values for the rest | [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[manager]` |
| <a id="tst-trk-005"></a>TST-TRK-005 | Range use under both range rules, including a warning case, and measurement geometry and covariance | Exact dimensions and covariance checks, [TV-TRK-005](#tv-trk-005) for geometry | [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[manager]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[manager]`, [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]` |
| <a id="tst-trk-006"></a>TST-TRK-006 | Cue covariance diagonal and beam spacing | Relative `1e-15` for diagonal and exact spacing cases | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]`, [test_init.cpp](../../tests/unit/tracker/test_init.cpp) `[tracker]` |
| <a id="tst-trk-007"></a>TST-TRK-007 | Class noise scales and resulting process noise entries | Exact scales and [TV-TRK-022](#tv-trk-022) | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[tracker]` |
| <a id="tst-trk-008"></a>TST-TRK-008 | Coordinated turn and coefficient branches | [TV-TRK-003](#tv-trk-003) and [TV-TRK-004](#tv-trk-004) | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-003]`, `[TV-TRK-004]` |
| <a id="tst-trk-009"></a>TST-TRK-009 | Mode transitions and stationarity | [TV-TRK-002](#tv-trk-002) | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TST-TRK-009]` |
| <a id="tst-trk-010"></a>TST-TRK-010 | Both IMM mixing rules over the same measurements for `CV-CT` and for the experimental sets `CV-CT-CA` and `CV-CA`, and the mode probability floor | [TV-TRK-006](#tv-trk-006) and [TV-TRK-007](#tv-trk-007). For the experimental sets, absolute `1e-9` for mode probabilities, scaled `1e-9` for the combined state and relative `1e-9` otherwise (absolute at zero). Exact at the floor, relative `1e-15` above it | [test_imm.cpp](../../tests/unit/tracker/test_imm.cpp) `[TV-TRK-006]`, `[TV-TRK-007]`, `[MDL-TRK-IMM-v1]` |
| <a id="tst-trk-011"></a>TST-TRK-011 | Gate thresholds, all three forms, random reference cases and track manager records | [TV-TRK-001](#tv-trk-001) and [TV-TRK-029](#tv-trk-029) through [TV-TRK-033](#tv-trk-033), relative `1e-9` for random statistics and absolute `1e-9` for log determinants, exact decisions | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TST-TRK-011]`, [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TST-TRK-011]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TST-TRK-011]` |
| <a id="tst-trk-012"></a>TST-TRK-012 | Assignment vectors and `MAHAL` cost against exhaustive search on 2,000 matrices with one to six rows and columns | [TV-TRK-008](#tv-trk-008) and [TV-TRK-027](#tv-trk-027), absolute `1e-9` for random costs | [test_assoc.cpp](../../tests/unit/tracker/test_assoc.cpp) `[tracker]` |
| <a id="tst-trk-013"></a>TST-TRK-013 | Range reduction at the boundary and on random dwells, then reduced versus exhaustive assignment in the 300-target run under `MODE-UNION` and `COMBINED` | No rejected row containing a passing pair on random dwells, no lost gated pairs or differing assignments in either run | [test_gate.cpp](../../tests/unit/tracker/test_gate.cpp) `[TST-TRK-013]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TST-TRK-013]`, [test_candidate_reduction.cpp](../../tests/unit/tracker/test_candidate_reduction.cpp) `[TST-TRK-013]` |
| <a id="tst-trk-014"></a>TST-TRK-014 | Own and opportunistic counters for two tracks and final totals after discarded and canceled jobs | Exact counts | [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[manager]`, [test_rows.cpp](../../tests/unit/tracker/test_rows.cpp) `[rows]` |
| <a id="tst-trk-015"></a>TST-TRK-015 | Initial estimates, acquisition decisions and fix counting | [TV-TRK-018](#tv-trk-018) and acquisition cases of [TV-TRK-024](#tv-trk-024) | [test_init.cpp](../../tests/unit/tracker/test_init.cpp) `[TST-TRK-015]`, [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[TST-TRK-015]` |
| <a id="tst-trk-016"></a>TST-TRK-016 | Immediate, count-based and existence-based confirmation, failure and notification times | Exact transitions and checked times, [TV-TRK-024](#tv-trk-024) for probabilities | [test_init.cpp](../../tests/unit/tracker/test_init.cpp) `[TST-TRK-016]`, [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[TST-TRK-016]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TST-TRK-016]` |
| <a id="tst-trk-017"></a>TST-TRK-017 | Existence recursions and dynamic programming without false alarms, and density, association and update examples with false alarms | [TV-TRK-009](#tv-trk-009) through [TV-TRK-011](#tv-trk-011), [TV-TRK-021](#tv-trk-021), [TV-TRK-023](#tv-trk-023) and [TV-TRK-028](#tv-trk-028) | [test_exist.cpp](../../tests/unit/tracker/test_exist.cpp) `[tracker]`, [test_pda.cpp](../../tests/unit/tracker/test_pda.cpp) `[tracker]` |
| <a id="tst-trk-018"></a>TST-TRK-018 | Single target under `NCI` at 50, 90, 110 and 130 km, periods of 0.5, 1, 1.5 and 2 s, and $`k=1,2,3,5`$. The analyzer requires all 64 [`W2` campaigns](../../tests/campaigns/gate_confirm_gc6_w2_c00.toml) and a matching release executable for a pass. | [REQ-TRK-020](#req-trk-020), 20 such outcomes in 3,000 runs pass and 21 fail | [gate_confirm.py](../../tools/exp/gate_confirm.py) `item4_report` and [test_gate_confirm.py](../../tools/exp/test_gate_confirm.py) `test_cp_upper_tst_trk_018_threshold` |
| <a id="tst-trk-020"></a>TST-TRK-020 | Window eviction, holding and release | [TV-TRK-025](#tv-trk-025) | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TST-TRK-020]` |
| <a id="tst-trk-021"></a>TST-TRK-021 | Statistic distributions and estimator results | [TV-TRK-012](#tv-trk-012), [TV-TRK-013](#tv-trk-013), [TV-TRK-015](#tv-trk-015) and the five-sample case of [TV-TRK-016](#tv-trk-016) | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TST-TRK-021]` |
| <a id="tst-trk-022"></a>TST-TRK-022 | Safeguard, deletion order and the running-look exception | [TV-TRK-019](#tv-trk-019) and [TV-TRK-026](#tv-trk-026), exact skip decision | [test_delete.cpp](../../tests/unit/tracker/test_delete.cpp) `[TST-TRK-022]`, [test_manager_rules.cpp](../../tests/unit/tracker/test_manager_rules.cpp) `[TST-TRK-022]`, [test_manager.cpp](../../tests/unit/tracker/test_manager.cpp) `[TST-TRK-022]` |
| <a id="tst-trk-023"></a>TST-TRK-023 | Direct coverage decisions at the supplied positions | [TV-TRK-020](#tv-trk-020) | [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-020]` |
| <a id="tst-pln-001"></a>TST-PLN-001 | Detection probability and expected SNR | [TV-TRK-014](#tv-trk-014) and [TV-TRK-017](#tv-trk-017) | [test_pdest.cpp](../../tests/unit/tracker/test_pdest.cpp) `[TV-TRK-014]`, [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-017]` |

### 7.14.3 MATLAB oracle procedures

The [validation report](../validation.md#tracking-filter) describes the MATLAB filter replay using the detections assigned by PHAROS.

### 7.14.4 Open-loop Monte Carlo

The open-loop Monte Carlo comparison of false deletions and deletion delays has no public text.

### 7.14.5 NEES/NIS consistency test (TST-TRK-024)

No public test checks filter consistency for motion that follows the filter's model ([CH14 14.5.10](14_verification_validation.md#14510-neesnis-consistency)).

## 7.15 Open items

The list of open review questions has no public text.
