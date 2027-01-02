<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# What PHAROS models: from a scheduling decision to a tracking result

Describes PHAROS v1.1.0.

How can an observation finish on time yet leave a track without a measurement? Follow one job from the scheduling request to the tracking result.

1. [The loop in one page](#the-loop-in-one-page)
2. [Real-time terms in radar words](#real-time-terms-in-radar-words)
3. [One observation, step by step](#one-observation-step-by-step)
4. [How a track starts and ends](#how-a-track-starts-and-ends)
5. [What a policy can read](#what-a-policy-can-read)
6. [From decisions to outcomes](#from-decisions-to-outcomes)
7. [Time, order and common random numbers](#time-order-and-common-random-numbers)
8. [What is modeled, simplified and not modeled](#what-is-modeled-simplified-and-not-modeled)
9. [Sources](#sources)

## The loop in one page

PHAROS has one antenna that points its beam in one direction at a time. Each observation job, or *look*, consists of one or more transmit-and-receive intervals called *dwells*.

A *track* is the tracker's estimate of a target's position and motion. The policy uses it to request a *revisit*, another look at that track. The target keeps moving while the job waits, so at job start the tracker predicts where to point the beam. A strong enough echo yields a *detection*, a measurement of range and direction.

```mermaid
flowchart LR
    P[Policy] --> J[Observation job]
    J --> A[Antenna points the beam]
    A --> D[Detections or none]
    D --> T[Tracker]
    T --> V[Track view]
    V --> P
```

The tracker updates its estimate with a matching detection or continues by prediction. Because a track can drift onto another target, the evaluator checks the estimate against *truth*.

| Object | What it describes | Who uses it |
|---|---|---|
| Truth | The simulated target state, including position and velocity. | The sensor generates echoes from truth. The evaluator scores tracks against it. |
| Detection | A measurement from one look. | The tracker decides which track, if any, gets it. |
| Track | An estimate based on observations over time. | The policy reads a *track view*, a snapshot of the estimate and its history. |
| Evaluation result | Tracking errors and failures. | Researchers compare policies using the run records. |

A scheduling policy has three layers. A [plug-in](policy_guide.md) that implements a layer is its *owner*. The simulator is the *host*.

- **L1** requests tracking looks and sets their timing and dwell count.
- **L2** chooses the next eligible job when the antenna is free.
- **L3** controls admission and resources. A track is *tentative* until the tracker has enough evidence to confirm it. L3 then decides whether to admit it for regular service.

The policy sees radar settings, jobs and estimates. The interface omits target IDs, true trajectories and the run end time.

## Real-time terms in radar words

[Search and tracking](user_guide.md#what-pharos-simulates) share the antenna like tasks on a single processor. Execution is **non-preemptive**, so once a job starts, no other job can interrupt it.

| Real-time term | Rule in PHAROS | Effect on observations |
|---|---|---|
| Task | Each confirmed track in service generates a stream of `TRACK` jobs. The host supplies `INIT` jobs to establish tentative tracks and `CONFIRM` jobs if confirmation requires extra looks. | As tracks start and end, the set of tasks changes. |
| Search task | With scheduled search, the host creates `search.dwells_per_frame` recurring `SEARCH` tasks. First releases are evenly spaced over a frame (`search.frame_us`). | Each job requests one shortest dwell with a relative deadline of one frame. Reserved search takes fixed blocks of time. |
| Job | A job waits for release (`PENDING`), competes (`RELEASED`) and runs (`RUNNING`) to completion (`DONE`). | An unstarted job can expire (`DISCARDED`) or be canceled (`CANCELLED`) at the policy's request or when its track ends. |
| Execution time $C$ | One switch plus $k$ times the length of a dwell **in this look**. Read `JobView::exec_us`. The dwell count $k$ ranges from 1 to 5 by default. | The job holds the antenna through the switch and all dwells. |
| Release $r$ | For a tracking job the effective release `release_us` is the later of the requested release $r_{\rm req}$ (`release_req_us`) and the preceding look start plus the minimum revisit interval $T_{\min}$. | The default $T_{\min}$ is 100,000 µs (100 ms). |
| Deadline $d$ | For a periodic request the host sets $d=r_{\rm req}+T$, where $T$ is the requested period. Delaying the release to enforce $T_{\min}$ leaves this deadline in place. | Earliest deadline first (EDF) orders eligible jobs by $d$ (`deadline_us`). A late look can still yield a measurement. |
| Start $s$ and finish $f$ | The job waits $s-r$ and finishes at $f=s+C$. The first dwell starts after the switch. | The realized revisit interval is the time between successive look starts. The tracker predicts to the first dwell start. |
| Dispatch | Without an L2 owner the host uses EDF, breaking ties by effective release and then job ID. An L2 owner can supply priority keys or select an eligible job. | Dispatch also determines how long initiation and scheduled search jobs wait. |
| Overload | Under `DEFER-MINREV`, the next periodic request after a completed job uses $r_{\rm req}=\max(d,f,s+T_{\min})$ with the preceding job's times. | A late finish can delay the next release and deadline, increasing the spacing even with a fixed period. |
| Requested utilization | `nominal_utilization()` adds the fraction of time requested for search and $C/\max(d-r_{\rm req},C)$ for each track visible to L1, using its current cost for the latest uncanceled tracking job if any. | Demand can exceed 1. Occupancy measures the fraction of time actually spent. |

### Why dwell length depends on range

In each dwell the radar sends one 93.6 µs pulse. It must then listen until the entire echo has returned. The farther away the target, the longer the round trip takes. Listening longer adds no energy to the pulse, so the echo gets no stronger.

For example, at 150 km the leading edge of the echo returns about 1 ms after transmission starts. The trailing edge follows 93.6 µs later. The 1 ms dwell from Blair and Watson (1996) would end too early. PHAROS selects 1.5 ms, so a two-dwell look with no switching delay takes 3 ms. At 60 km two dwells take 2 ms of antenna time.

**The radar alone sets the length.** The default [range rule](spec/06_radar_sensor_model.md#eq-06-092) chooses 1, 1.5 or 2 ms from the predicted distance. Every dwell in a look has that length. With the default zero switching time, one five-dwell look can therefore block another job for up to 10 ms. Scheduled search always uses the shortest dwell. Reserved search uses blocks whose length and period are multiples of it. Both consume antenna time without producing measurements.

For a fair comparison, keep the waveform, dwell rule, search, sensor and tracker the same for every policy. Through the plug-in interface, a policy chooses the release, deadline and dwell count of a tracking look. It can also decide which eligible job runs next and whether to retry or stop. Earlier choices can change what the tracker predicts for a later request.

In the default **Static+EDF** policy, `ALG-EDF-v1` reads the scenario's [static revisit table](user_guide.md#where-the-static-observation-periods-come-from) for L1 and the host supplies EDF dispatch (Jeffay, Stanat and Martel, 1991).

## One observation, step by step

Consider a confirmed track at a predicted *slant range* of 60 km, the straight-line distance from the radar. As in [the load scenario](../scenarios/scn_load_base.toml), its class specifies two dwells per look. Names such as `LOOK-START` identify model variants. We use the defaults unless noted.

### 3.1 The request

The L1 owner calls [`request_look`](policy_guide.md#l1-requesting-tracking-jobs) with a period (`PERIODIC`) or a requested release and deadline (`EXPLICIT`). With `k = 0`, the host uses `track_class.<class>.dwells`, two in this example. By default, the policy can request any count from one through `radar.max_dwells_per_look`. If the scenario omits `K` from an explicit `radar_control.policy_may_change` list, the policy must use the class count.

The host rejects periods below the minimum revisit interval, which applies even after an initiation look. If this track already has an unstarted tracking job, a second request returns `ERR_PENDING_EXISTS`.

The host predicts the distance at the effective release or the current time, whichever is later. It sets the dwell length when it creates the job. Only an accepted edit that moves the effective release causes a new selection. A count change alone reuses the length. A policy can [preview the execution time](policy_guide.md#checking-a-look-before-requesting-it).

### 3.2 Waiting and dispatch

From its effective release, an unexpired job is eligible if it can finish by run end and no later than the start of any upcoming reserved block.

A job can start after its deadline. In either request mode, L1 can set an inclusive latest start (`latest_start_us`). A job still waiting one microsecond after that limit expires.

In our example the host dispatches as soon as the antenna is free and a job is eligible. The two-dwell look starts at $s$ and holds the antenna for 2,000 µs.

### 3.3 Pointing and the range gate

Under `LOOK-START` both dwells use the position predicted for the first dwell start. The host points the beam in *bearing* (horizontal angle from the face direction) and *elevation* (angle above the local horizontal), clipping both to the field of view.

The **range gate** is the interval of distances the look examines. Its half-length, `radar.range.track_gate_half_m`, is 775 m. A prediction of 60,000 m therefore admits ranges from 59,225 to 60,775 m.

A late start can move the gate beyond the distance used to choose the dwell length. PHAROS allows 5 km of extra range when choosing that length. After allowing 775 m for the far half of the gate, about 4.2 km remains for outward motion and prediction error. Waiting, switching and the time between dwells all matter. The 2 ms limit reduces this allowance beyond about 280.8 km. The margin does not widen the gate.

The sensor divides range into **range bins** with centers 90 m apart for the default pulse configuration (waveform 8). Since $775/90$ rounds to 9, the gate covers 19 bins including the center.

Even at the right range, an angular error can weaken the echo. This reduction relative to the beam center is **pointing loss**. The **beamwidth** is the full angle between the two directions where power falls to half its peak. One-way beamwidth describes transmission or reception alone, while two-way beamwidth includes both. On either axis the two-way width grows from 1.59° at *broadside*, perpendicular to the radar face, to 3.19° at 60° off broadside.

### 3.4 Which targets return an echo

By default the sensor considers every live target at each dwell start, including neighbors. To contribute an echo, a target must be inside the range gate and pass all three tests for radar coverage.

| Test | Default requirement |
|---|---|
| Field of view | Bearing must be within ±60° of the face direction and elevation within ±60° of the 15° face tilt. |
| Receive window | The whole echo must return after transmission and by the end of **this dwell**. The nearest range is 14.03 km. At 1, 1.5 and 2 ms the far limits are about 135.87, 210.81 and 285.76 km, respectively. |
| Line of sight | The straight path from the radar to the target must clear the spherical Earth. |

A real radar can receive a late echo in a later dwell and assign it the wrong range. PHAROS discards it. The 0.5 ms step, 2 ms maximum and 5 km allowance are engineering choices. Even when an echo fits, detection near 280 km depends on how strongly the target reflects the pulse and how many dwells the look combines.

Weaker peaks in the antenna response, called **side lobes**, let targets well away from the beam center contribute echoes. Within a bin, `SUPERPOSE-ALL` adds echoes as complex amplitudes, so they reinforce or weaken each other depending on their relative phases. Two targets can therefore produce a single detection.

<a id="own-echo"></a>
**Isolating the effect of scheduling.** To check a schedulability analysis that assumes each track depends only on its own looks, set `MDL-RAD-MULTITGT-v1 = "OWN-ECHO"` under `[models]`. In an editable scenario, open **Radar model** in **Setup**, enable **Edit reference values** and set **Target echoes** to **Own echo only**.

Only the target whose cue (the scenario's first measurement of it) opened the scheduled track can contribute an echo, and only that track can use a detection. Other tracks still compete for antenna time. The coverage and range tests, receiver noise and any enabled false alarms still apply.

This [validation setting](spec/06_radar_sensor_model.md#mdl-rad-multitgt-v1) removes real interference between targets and can change the ranking of policies. **Use the default `SUPERPOSE-ALL` as the reference for policy comparisons.** Outside scenarios with `purpose = "VALIDATION"` or `"TEST"`, the manifest [marks the run exploratory](user_guide.md#what-a-change-does-to-the-standing-of-a-run) with `VALIDATION_VARIANT`.

### 3.5 Detection

A target's **radar cross section (RCS)** is its effective reflecting area. The **signal-to-noise ratio (SNR)** compares echo power with noise power. For fixed pointing geometry, mean linear SNR is proportional to mean RCS and falls as $1/R^4$ with range $R$ beyond 30 km. At shorter ranges, *sensitivity time control (STC)* multiplies echo power by $(R/30\ \mathrm{km})^3$ while noise stays fixed, so SNR falls as $1/R$. Steering away from broadside also reduces gain, an effect called *scan loss*.

A look that receives an echo from a target counts as one *illumination* of that target. Under `SW3` (Swerling case 3), both dwells share one RCS draw. With `INDEPENDENT`, the next illumination gets a fresh draw even if it comes from another track's look.

The receiver adds noise in each dwell. For each bin, the default *look rule*, **noncoherent integration (NCI)**, sums the observed powers $y_i$ across $k$ dwells in units of noise power. The bin produces a detection when the sum $Z$ exceeds the **detection threshold** $\eta_k$.

$$
Z=\sum_{i=0}^{k-1} y_i,\qquad Z>\eta_k .
$$

A **false alarm** is a detection from noise alone. To keep the design false-alarm probability at $10^{-6}$ per bin decision, the threshold rises from 13.82 for one dwell to 16.69 for two. False alarms are `OFF` by default, so the sensor tests only bins that hold an echo in at least one dwell.

Even if the look is on time and the target is inside the gate, $Z$ can fall short of the threshold. The tracker [estimates the probability of detection](#detection-probability-estimate).

The single-target benchmark preset [blair96_radar](../presets/blair96_radar.toml) selects `BLAIR-OR`, which tests each dwell separately so that any dwell can yield a detection. It also selects `BLAIR`, one dwell length for every range.

### 3.6 The measurement

A detection reports range in meters (`range_m`) and bearing and elevation in radians (`b_rad`, `e_rad`). The standard deviations `sigma_r_m`, `sigma_b_rad` and `sigma_e_rad` express uncertainty in each coordinate.

Under `GATE-RELATIVE` the reported range is the absolute range of the bin center. A target at 60,030 m falls in our center bin, so the sensor reports 60,000 m. For any dwell count the range standard deviation is $90/\sqrt{12}$ m, about 26 m. Because the bins move with the prediction, the errors of successive looks are not independent. The filter treats them as independent and can [understate its range error](spec/07_tracker_track_management.md#mdl-trk-meas-v1).

**Monopulse** estimates angular offset by comparing the same echo in two beams tilted slightly to either side of the pointing direction. For each axis it takes the ratio of the difference between the signals to their sum. `BLAIR-CAL` converts that ratio to an angle by inverting the antenna pattern's ratio curve.

Other things equal, a larger $Z$ reduces the reported angular standard deviation. If `domain_warn` flags a conversion outside its reliable range, the default NCI update uses only the range for a confirmed track.

For NCI, `snr_lin` holds $Z$ and `t_meas_us` tags the measurement with the mean of the dwell starts, rounded down to whole microseconds. The tracker receives it at look end.

```text
s              first dwell starts
s +   500 µs   measurement time tag
s + 1,000 µs   second dwell starts at the same pointing
s + 2,000 µs   look ends and detections reach the tracker
```

### 3.7 Association and update

Which track gets a detection? By default every live track, tentative or confirmed, is a candidate. With [`OWN-ECHO`](#own-echo) the scheduled track is the only candidate. For each candidate the tracker predicts the measurement at the detection's time tag. The **innovation** is the measured range and angles minus that prediction. Its **covariance** combines prediction uncertainty and measurement noise to describe how the three differences vary together.

To test whether a detection is consistent with a prediction, the **association gate** uses the **normalized innovation squared**, a distance measure that scales the innovation by its covariance. The `MODE-UNION` gate accepts a pair if this value is at most 16 for at least one of the tracker's [motion models](#imm-mode-probabilities).

Among the pairs that pass, *global nearest neighbor* (`GNN`) finds a minimum-cost one-to-one assignment, allowing tracks and detections to remain unmatched (Munkres, 1957). It runs once per NCI look or, under `BLAIR-OR`, once per dwell with detections.

As the [example in section 7.6.4](spec/07_tracker_track_management.md#764-association-for-one-dwell) shows, the default cost (`MAHAL`) can favor the less certain prediction. With `SUPERPOSE-ALL` a track that has lost its target can therefore take detections from a new target a few hundred meters away. The new track can then fail to start (`INIT_FAIL`). Because the scenario supplies the first measurement of each target only once, no second track starts, and the evaluator records [failure `F0`](user_guide.md#target-loss-and-accuracy) when it stops scoring the target. The experimental cost `tracker.assoc.cost = "MAHAL-LOGDET"` penalizes uncertain predictions and can prevent this failure.

A track's **own look** is one scheduled for it. If our confirmed track receives an assigned detection on its own look, it records a **hit** and updates its estimate. Otherwise it records a **missed detection**, leaving its motion estimate and time tag unchanged. The tracker must then predict farther ahead, so uncertainty can grow.

Suppose our look yields one detection and the tracker assigns it to a confirmed neighbor. Our track records a missed detection, but the neighbor gets an **opportunistic update**. This update from another track's look is enabled by default and clears the neighbor's consecutive missed detections without counting an own look or hit.

### 3.8 Track management after the look

After a confirmed track's own look, the track manager updates the **existence probability**, its estimate of whether the track still follows a target. It then checks for deletion in this order.

1. Does the predicted position lie outside potential coverage, tested with the longest dwell?
2. Is existence probability below the deletion threshold of 0.1?
3. Does predicted position uncertainty exceed the *covariance guard*?

The guard scales bearing and elevation uncertainty by their respective two-way beamwidths. It trips if the standard deviation along the widest axis of the resulting uncertainty ellipse exceeds one, or if the range standard deviation exceeds 1.5 times the full length of the range gate ($2 \times 775 = 1{,}550$ m).

Because the manager also checks predicted coverage and the guard every 50 ms, a track can end while waiting for its next look. These checks skip the track whose look is running.

### 3.9 What the evaluator records

The evaluator links a tentative track to the target that supplied its *cue*, the scenario's first measurement of that target. If confirmed while the target is still being scored, the track becomes its *primary track*. The link persists even if a neighbor supplies a later detection.

By default the evaluator compares the primary track with truth on a 50 ms grid (`GRID`), at the first dwell start of its own look (`PREPOINT`), just before an opportunistic update (`PREUPDATE`), at track termination (`TERM`) and at run end if scoring is still open (`END`). Only the first failure counts.

The evaluator uses the errors between estimate and truth in two tests.

- **F1 · Position-error loss.** Under `AXIS`, an absolute bearing or elevation error above one two-way beamwidth at the estimated direction, or a range error above $1.5 \times 1{,}575 = 2{,}362.5$ m, causes loss. The 1,575 m benchmark length (`evaluation.lost.gate_len_m`) is independent of the 1,550 m range gate (Blair and Watson, 1996). F1 can occur while the track is still alive.
- **F2A and F2B · Visibility at deletion.** For deletion by the existence check or covariance guard, F2A requires range error within `evaluation.fail.vis_range_m` (775 m) and both angular errors within half their two-way beamwidths. Otherwise the result is F2B. The target is in radar coverage in either case.

While the target is in coverage, F1 takes precedence over the cause of termination. Rejection or withdrawal of service (*shedding*) can lead to F3. For all causes and censoring rules, see [Target loss and accuracy](user_guide.md#target-loss-and-accuracy).

## How a track starts and ends

Where did the track in the example come from? A scenario cue stands in for a search detection, even when search is disabled. Under `SEARCH-FIRST` the target gets its cue at the first 50 ms grid instant when it is alive, in coverage and within cue range.
Cue eligibility, target generation, the coverage flag in `truth.csv`, the coverage check for scoring a target and predicted track exit all use the longest dwell. A particular look can have a shorter receive window.

By default, `PD-LEVEL` computes the distance at which the single-dwell detection probability, ignoring antenna pattern loss, equals `cue_pd`, 0.9 in the load scenario. The automatic cue distance is limited to a minimum of 1 km and a maximum of 500 km under `BY-RANGE` or 200 km under `BLAIR`. The six single-target benchmark scenarios declare 200 km, which includes all six starting positions.

The cue gives a rough position. PHAROS rounds range to the nearest bin on a grid measured from the radar and draws each angular error uniformly over a one-way beamwidth centered on zero. If the cued direction falls outside the scan limits or has no line of sight, PHAROS redraws both errors. If all 64 draws fail, it uses the true angles.

Under `CUE-LS` this position starts a tentative track and seeds a least-squares fit of position and velocity. The host requests a one-dwell `INIT` look at cue time, then releases each subsequent look one minimum revisit interval after the preceding start. Each deadline falls 100 ms after the requested release.

Each initiation look with usable angles can add one position measurement to the fit. Initiation requires eight such measurements in at most twelve looks, excluding the cue. With `IMMEDIATE`, the eighth confirms the track.
The evaluator uses the shortest dwell for its [minimum time from cue to confirmation](spec/11_evaluation_metrics.md#eq-11-002). A distant target can need more time even with a free antenna.

At confirmation, L3 can admit the track, reject it or [defer the decision](policy_guide.md#one-object-for-several-roles). Without an L3 owner the host admits it. Admission lets L1 request tracking looks.

| End reason | What ends the track |
|---|---|
| `INIT_FAIL` | The tentative track fails initiation or a subsequent confirmation test. |
| `COVERAGE_EXIT` | The predicted position leaves radar coverage. The evaluator checks the target's actual position separately. |
| `EXISTENCE` or `COVARIANCE` | The track fails the [existence or uncertainty check](#38-track-management-after-the-look). |
| `COUNT_K`, `SCORE` or `NO_UPDATE` | The track fails the experimental deletion rule selected in place of the existence check. |
| `REJECT` or `SHED` | L3 refuses admission or ends service for an admitted track. Both actions are allowed by default. A scenario can withhold `REJECT` or `SHED` independently. |
| `SCENARIO_END` | The run ends with the track still present. |

When a track ends during the run, the host cancels its unstarted jobs. Demand can therefore fall as failures accumulate. At the end of the run, unstarted jobs stay in their current states and are recorded as unserved.

## What a policy can read

Through the [policy interface](policy_guide.md#jobs-estimates-and-shared-reads), a policy can read the current [`TrackView`](../include/pharos/track_view.hpp), request predictions and receive look results in `LookOutcome`. It sees confirmed, admitted tracks. The L3 owner also sees the current offer and tracks it has deferred.

### State estimate and covariance

The **posterior** is the estimate after the last measurement update, whose time tag is `t_last_update_us`. The state `x_upd` holds east, north and up positions in meters followed by velocities in m/s, and `p_upd` holds its $6 \times 6$ covariance.

The same position appears as slant range, bearing and elevation in `range_upd_m`, `b_upd_rad` and `e_upd_rad`. Bearing runs clockwise from the face direction and wraps to $(-\pi,\pi]$. The angles off broadside are bearing (`b_bs_upd_rad`) and elevation minus face tilt (`e_bs_upd_rad`). All five fields are `NaN` (unavailable) for an estimated range below 1 m.

For a chosen time, `predict_state` returns the predicted state `x_pred` and covariance `p_pred`. For position alone, `predict_pos_cov` gives the prediction and its covariance in local coordinates (`p_enu_m`, `p_cov_m2`) and in range, bearing and elevation (`r_m`, `b_rad`, `e_rad`, `s_rbe`).

Covariance describes uncertainty under the tracker's motion models, so a maneuver outside those models can produce a larger error than the prediction suggests.

### IMM mode probabilities

The **interacting multiple model (IMM)** filter mixes estimates from several motion models, called modes (Blom and Bar-Shalom, 1988). The default pair represents constant velocity (`CV`) and a coordinated turn (`CT`), in which the horizontal velocity rotates at a turn rate.

A **mode probability** is a mode's weight in the estimate. For the `n_modes` active modes, `mode_names` gives the names and `mu` the posterior weights. `mode_x` and `mode_p` hold each state and covariance in a common layout with three components each for position, velocity and acceleration, plus turn rate. Unused names are `NONE`, and unused weights and absent state components are `NaN`.

An update adjusts the predicted weights according to how well each mode explains the measurement. Between updates `mu` stays fixed, but `predict_state` returns predicted weights `mu_pred` that depend on the prediction interval. As the interval grows, they approach 0.75 for CV and 0.25 for CT because the mean times in those modes are 30 s and 10 s. A high CT weight favors the turn model without proving a turn.

`accel_estimate` combines the modes' predicted accelerations.

### Existence probability

`p_exist` gives the current existence probability $p$ and `p_exist_after` its value after an own look. Both are `NaN` when the tracker keeps no such estimate. PHAROS bases its update on integrated probabilistic data association (Mušicki, Evans and Stanković, 1994). With false alarms off, a hit or opportunistic update restores $p$ to the numerical upper limit $1-10^{-12}$. With `SUPERPOSE-ALL` a neighbor may have supplied that detection.

The tracker dates evidence at the first dwell start for an own look and at the measurement time tag for an opportunistic update. If $\Delta t$ seconds have elapsed since the preceding evidence, it first applies $p \leftarrow (1-\lambda)^{\Delta t}p$, with $\lambda=0.0005$, the probability of disappearance in one second. On a missed detection it then applies

$$
q=\hat P_D P_G,\qquad p \leftarrow \frac{p(1-q)}{1-qp}.
$$

Here $\hat P_D$ is the estimated detection probability for this look and $P_G=0.99$ is the assumed probability of assigning a target detection to the track. The more likely a detection seemed, the more a missed detection reduces $p$.

After a hit with false alarms off, suppose the first missed detection comes 1 s later. How many consecutive missed detections bring $p$ below 0.1 if $\hat P_D$ stays fixed and no other updates or deletion rules intervene?

| Assumed $\hat P_D$ | 0.99 | 0.90 | 0.70 | 0.50 |
|---|---:|---:|---:|---:|
| Missed detections to deletion, repeats every 1 s | 3 | 5 | 8 | 14 |
| Missed detections to deletion, repeats every 0.1 s | 3 | 5 | 9 | 15 |

Shortening the repeat interval tenfold barely changes the count because each missed detection reduces $p$ even when little time has passed. At $\hat P_D=0.99$, missed detections at 1.0, 1.1 and 1.2 s after the hit end the track just 0.2 s after the first of them. If the first one comes 0.1 s after the hit and all looks stay 0.1 s apart, the fourth ends the track 0.3 s after the first.

### Detection probability estimate

How can the tracker estimate $\hat P_D$ without knowing the target's RCS? The default `CMLE-LB` estimator uses up to 20 own looks to fit mean single-dwell SNR at a reference range of 100 km. Under NCI a hit supplies the observed sum $Z$, while a missed detection enters as “below threshold” even if a detection went to another track.

After a missed detection the fit stays fixed until a hit or opportunistic update triggers a refit. An opportunistic update adds no sample of its own.

The fit gives a maximum likelihood estimate of mean SNR and a one-sided 90% lower bound. By default the model uses Swerling case 3 and scales SNR for range, STC and scan gain. Even with the same fit, the estimated probability can therefore change with predicted range, direction or dwell count. The calculation omits pointing loss and the chance of losing a detection during assignment.

| Value | Reference SNR and probability rule | Which look it describes |
|---|---|---|
| `pd_hat` | Uses the lower bound and caps the probability at 0.99. | Prediction at the last event that changed the track, using its declared dwell count. |
| `pd_hat_used` | Uses the same bound and cap before the fit incorporates this look. | Actual aim and dwell count of the completed look, used in the existence update. |
| `plan_pd` | `basis` 0 selects the maximum likelihood estimate and 1 the lower bound. Neither uses the 0.99 cap. | Predicted position at the requested time with the proposed dwell count. |
| `expected_snr_db` | Maximum likelihood estimate in decibels (dB). | For the proposed look, `snr1_db` is for one dwell. `snrk_db` adds $10\log_{10} k$ for the sum over $k$ dwells. |

Without a fit, the probabilities are `NaN` and `expected_snr_db` returns `NO_ESTIMATE`.

### Normalized innovation

`nis_last` is the last filter update's normalized innovation squared, $\nu^\top S^{-1}\nu$, for innovation $\nu$ and covariance $S$ of the combined prediction and measurement noise. It can exceed 16 because a single mode can pass the association gate even when the combined prediction is far from the detection. One large value alone cannot identify a maneuver.

Before the first IMM update, `nis_last` is `NaN` and `nis_dim` is zero. After an update, the gate statistic covers all three coordinates even when the filter uses only range or only the angles. On a missed detection `nis_last` stays unchanged while the look outcome's `nis` is `NaN`. The evaluator computes [`NIS_MEAN`](spec/11_evaluation_metrics.md#eq-11-021) over the components used in each update.

### SNR history

`snr_hist` holds up to 20 own looks, oldest first. `n_snr_hist` counts the valid entries. Each `SnrSample` records the first dwell start (`t_start_us`), dwell count `k`, `waveform`, look rule `comb` and observed linear statistics `y`. On a hit, NCI puts $Z$ in `y[0]`, while `BLAIR-OR` uses one slot per dwell. Within `y`, missed detections and unused slots give `NaN`.

Averaging the finite values omits missed detections and includes receiver noise, so use `expected_snr_db` for the estimated mean signal strength.

### Look outcome

A *hook* is a function the host calls to notify a policy. The host can pass a tracking look's `LookOutcome` to a hook even if the look itself causes deletion. [Hooks and looks without an outcome](policy_guide.md#one-object-for-several-roles)

| Fields | What to read |
|---|---|
| `job_id`, `track_id`, `kind` | Which job ran and for which track. |
| `t_start_us`, `t_first_dwell_us`, `t_end_us` | Job start, first dwell start and result delivery. |
| `k`, `waveform`, `comb`, `eta` | Dwell count, waveform per dwell, look rule and linear detection threshold. |
| `aim_range_m`, `aim_b_rad`, `aim_e_rad` | Commanded range, bearing and elevation at the first dwell. |
| `detected`, `y_dwell`, `nis` | An own hit, its assigned statistics and the normalized innovation squared for the first assignment under `GNN`. Under NCI only the first slot can hold a value, $Z$. |
| `pd_hat_used`, `p_exist_after`, `consecutive_misses_after` | The detection probability used, the resulting existence probability and the number of consecutive missed detections. |
| `n_opp_updates` | Number of other tracks opportunistically updated by this look. It can be positive even on a missed detection. It is always zero with [`OWN-ECHO`](#own-echo). |
| `deleted`, `delete_reason`, `view_after` | Whether the look ended the track, why it ended and the track view after the look. |

### Counters, class data and declared settings

In `TrackView`, `id` and `status` identify the track and its stage, while `t_created_us` and `t_confirmed_us` date initiation and confirmation. `n_looks` and `n_hits` count own looks and hits, including initiation. `n_opp` counts looks for other tracks that updated this track. Such a look resets `consecutive_misses` just as a hit does.

`t_last_look_us` gives the first dwell start of the last own look, or −1 before any. This differs from the job start when switching takes time. `meas_last` holds the time, range and standard deviations of the last three-coordinate measurement used in an own look. For an unstarted tracking job, `pending` gives its release, deadline and dwell count.

`cls` gives the scenario's class ID, weight, speed limits and lateral and longitudinal acceleration bounds, while `waveform_decl` and `k_decl` give the declared waveform and dwell count.

### Radar constants and planning services

To judge a proposed look, take the square roots of the diagonal entries of `s_rbe` from `predict_pos_cov`. Compare the range standard deviation with the gate half-length and the two angular standard deviations with the corresponding beamwidths. The interface omits the full pointing-loss function.

| Service | Quantity |
|---|---|
| `dwell_us()`, `dwell_max_us()`, `dwell_us_at(range_m)` | Shortest dwell, longest dwell and dwell length for a supplied slant range in meters, all in µs. |
| `beamwidth_rad` | Full one-way or two-way width in radians at the supplied angle off broadside on the chosen axis. |
| `track_gate_half_m()` | Distance from the commanded range to either gate edge. |
| `threshold_lin` | Linear threshold for this dwell count and look rule. |
| `scan_gain_db`, `scan_loss_amp_lin`, `stc_gain_lin` | Two-way scan gain in dB, the additional scan amplitude factor and the range-dependent STC gain. |
| `sim::geo::coverage` with the radar's `geo()` | Potential coverage with the longest dwell at a supplied position for a pulse duration and range margin. [Geometry interface](../include/pharos/geo.hpp) |

## From decisions to outcomes

Suppose two policies start with the same estimate but one serves another job first. If the target turns during the extra wait, the beam can point away from it or the target can fall outside the range gate. After a missed detection, L1 bases its next request on an older estimate. Dispatch can thus change the workload itself.

The table relates each change to the policy's choices and the [run records](user_guide.md#record-files-and-main-columns) you can check. Recording level `L3` saves them all.

| What changed | What the policy can consider | What to check in the run |
|---|---|---|
| Revisit timing | L1 sets the window and L2 orders jobs. Compare [predicted uncertainty](#state-estimate-and-covariance) at possible starts. | In `looks.csv`, compare `dwell_us`, release, start and pointing error. In `dwells.csv`, check whether the target was inside the gate. |
| Dwells per look | Compare `plan_pd` for two counts. Another dwell can improve detection and angular precision but occupies the antenna longer. | Check [measurement](#36-the-measurement) uncertainty and other tracks' revisit intervals. Extra dwells cannot recover an echo from a target outside the gate throughout the look. |
| Consecutive missed detections | L1 decides whether to retry when the completion hook reports a missed detection. L1 can shorten the next interval down to $T_{\min}$ as [existence probability](#existence-probability) falls. | Follow `detected`, `pd_hat_used` and `p_exist` in `looks.csv`. Compare the deletion time with the target's first failure. |
| Maneuver | Compare the [mode probabilities](#imm-mode-probabilities), estimated acceleration and [innovation](#normalized-innovation) with the track's recent history. | Around an update that raises the CT weight, compare the preceding and following revisit intervals. Check the turn against truth. |
| Coverage and competing work | [Coverage](#radar-constants-and-planning-services) limits when a target can be observed. Serving search sooner cannot advance its cue. L2 can change the wait after the cue and L3 can change the number of tracks in service. | Compare cue and confirmation times in `targets.csv` and search occupancy in [Deadlines, revisit timing and beam demand](user_guide.md#deadlines-revisit-timing-and-beam-demand). |

## Time, order and common random numbers

PHAROS advances simulated time in whole microseconds. Computing a prediction or drawing noise takes no simulated time.

At a shared timestamp, the look end and tracker update precede the evaluation tick. The look-end hook follows the tick but precedes timers, job releases and dispatch, so it can affect dispatch even after the evaluator has scored that instant.

**Common random numbers** let two policies share random inputs without having to make the same sequence of calls. The seed, run index, purpose and identifiers below select a stream.

| Random input | What selects the stream |
|---|---|
| Target maneuvers and cue errors | Target ID for the generated turns and, separately, for the cue. |
| RCS fluctuation | Under `INDEPENDENT`, target ID and illumination count. The same numbered illumination can occur at different times in the two runs. |
| Echo phase | Target ID and dwell start time. |
| Receiver noise | Dwell start time, dwell index within the look and bin index within the gate. |
| Policy draws | Lowest-numbered layer the plug-in owns and the stream index it requests. |

Changing dispatch can change noise samples while leaving target trajectories unchanged. For the checks on paired runs, see [What a pair of runs must share](user_guide.md#what-a-pair-of-runs-must-share).

## What is modeled, simplified and not modeled

The [registry](../registry/) describes the variants and their assumptions. [`--list models`](user_guide.md#the-command-line) prints model IDs, status and defaults.

### Modeled

| Area | What PHAROS computes |
|---|---|
| [Target motion](../registry/tgt.toml) | Prescribed segments, random turns (`MARKOV-CT` in the load scenario) and six trajectories reconstructed from Blair and Watson (1996). Some level segments have closed-form solutions. Elsewhere PHAROS integrates motion in steps of up to 50 ms and interpolates between samples. |
| [Geometry](../registry/geo.toml) | A site on the WGS-84 reference ellipsoid, local coordinates, Earth curvature, field of view, receive window and line of sight. The benchmark preset [blair96_geometry](../presets/blair96_geometry.toml) selects flat Earth and disables Earth blockage. |
| [Radar](../registry/rad.toml) | The radar equation gives mean echo strength. The sensor models RCS fluctuations (Swerling, 1960), antenna response, overlapping echoes, noise, detection and range and angle measurements. |
| [Tracking](../registry/trk.toml) | Cue-based initiation, confirmation, assignment, IMM estimation and deletion. Each mode uses an extended Kalman filter, which approximates the relation between position and measured coordinates locally by a linear function. |
| [Antenna time](../registry/rrm.toml) | Non-preemptive jobs, minimum revisit interval, periodic releases, admission and scheduled, reserved or disabled search. |
| [Evaluation](../registry/evl.toml) | Timing, accuracy and first failure by cause. The evaluator can identify which target supplied a cue independently of the tracker's later assignments. |

### Four simplifications a radar reader asks about first

**False alarms are off.** The expected number of noise-only detections omitted per NCI look is at most $19 \times 10^{-6}$ for the default 19-bin gate. The experimental `ON` variant generates them.

**Search takes time without detecting targets.** Search jobs and reserved blocks consume capacity, but the model omits discovery delay, search detection probability and false cues.

**A target supplies at most one cue.** Neither failed initiation nor deletion leads to reacquisition.

**A merged return can update only one track.** The default sensor cannot separate echoes in the same bin. With one target initially 200 to 760 m behind the other, the upper confidence bounds on added failures and track swaps (a track changing from one target to another) exceeded their [limits](spec/14_verification_validation.md#14512-gate-confirmation-runs) in some paired tests of the default association gate. [`OWN-ECHO`](#own-echo) removes this source of interference. The [swap counter](spec/11_evaluation_metrics.md#eq-11-005) can still change when estimated positions cross.

The effect of these simplifications and those below on policy comparisons is **not measured** in the published experiments. [What is not validated](validation.md#what-is-not-validated)

### Other simplifications

| Area | Assumption and consequence |
|---|---|
| Target motion | Point targets follow prescribed or sampled motion without attitude, thrust or drag dynamics. The benchmark paths come from figures and a table. Their differences from the original trajectory files are unknown. |
| Scenario generation | Acceptance checks can change the distribution of generated groups. The separation check examines grid instants only, so a brief conflict can fall between checks. |
| Propagation | The default uses a straight line of sight without refraction or atmospheric gas absorption. The sphere fitted at the site differs in height from the ellipsoid by at most 4.83 m at 135 km from the site and 21.62 m at 286 km in the checked samples (three site latitudes). |
| Antenna | The default treats bearing and elevation minus tilt as separate axes. Steering loses about 0.77 dB in two-way gain at 60° on one axis. By default the model omits the loss from the smaller projected antenna area (about 6 dB more at that angle), element coupling and changes in active reflection. The experimental option `models.MDL-RAD-SCANLOSS-v1 = "PROJECTED"` adds the projected-area loss. |
| Waveform and power | All dwells use waveform 8 at the configured power. The [dwell rule](#why-dwell-length-depends-on-range) controls listening time. |
| Motion within a look | Pointing stays fixed while the sensor samples truth at each dwell start. It ignores motion during the pulse and echo travel and discards partial echoes. |
| Echo strength | By default successive illuminations fluctuate independently, however close in time. The model omits changes in fluctuation correlation with viewing angle. |
| Range | Each contributing target occupies one bin per dwell without leakage or loss between bin centers. Motion across bins can split energy during a look. The filter treats range quantization error as independent noise. |
| Angles | The calibrated conversion extends the ratio curve linearly past its edges. Bias at finite SNR remains. The Gaussian uncertainty approximation can understate angular uncertainty away from the beam center. |
| Initiation and turns | The initial fit assumes constant velocity and uses a linear approximation to convert measurement uncertainty into position uncertainty. The CT model turns in the site's horizontal plane, ignoring the difference between that plane and the target's local horizontal. |
| Filter uncertainty | Combining modes into a mean and covariance can hide separate peaks. Linearization can bias predicted range by about 39 m at 100 km for an angular standard deviation of one broadside two-way beamwidth on one axis. |
| Process noise and update interval | The [default process noise](spec/07_tracker_track_management.md#eq-07-007) (`DWNA`) adds velocity variance in proportion to the square of the interval between updates. At intervals of about 0.25 s or less, the filter can trust its prediction too much. When a target reverses a hard turn, the gate can then reject detections and the track can be lost despite more frequent looks. Above 2 s, the standard deviation of the added turn-rate noise exceeds the maximum turn rate assumed for the default aircraft class. The filter does not cap the estimated turn rate. |
| Association and existence | The turn model's wider gate can admit detections far outside the gate for the combined prediction. With the [default cost](#37-association-and-update), a track that has lost its target can take a new target's detections and prevent the new track from starting. The existence calculation assumes a fixed association probability and independent look outcomes. Persistent pointing errors can affect successive looks. |
| Detection probability | The SNR fit ignores pointing loss, which can depress the fitted mean. With `BLAIR-OR` it uses only the first dwell. A detection assigned only on a later dwell counts as a hit but enters the fit as below threshold. |
| Timing | By default policy computation takes zero simulated time. Declared overhead uses fixed costs. There is no further processing or command delay between result delivery and the next dispatch. |
| Deletion and scoring | The coverage check uses only the predicted mean. The evaluator checks for [position-error loss](#39-what-the-evaluator-records) only at set times, so a brief threshold crossing between checks can go unrecorded. |

### Not modeled

- Clutter (unwanted echoes from the surroundings) and thresholds that adapt to it.
- Velocity bins or a measurement of range rate from Doppler shifts (frequency changes due to motion). By default PHAROS assumes the receiver matches each target's Doppler shift without loss. It omits range–Doppler coupling.
- Terrain screening, multipath propagation and atmospheric ducting.
- The benchmark's standoff jammer and range-gate pull-off.
- Multiple radars or multiple radar faces.
- Preemption, execution-time overruns and deliberate idling with eligible work.

## Sources

- W. D. Blair and G. A. Watson (1996). *Benchmark Problem for Radar Resource Allocation and Tracking Maneuvering Targets in the Presence of ECM*.
- K. Jeffay, D. F. Stanat and C. U. Martel (1991). *On Non-Preemptive Scheduling of Periodic and Sporadic Tasks*.
- P. Swerling (1960). *Probability of Detection for Fluctuating Targets*.
- J. Munkres (1957). *Algorithms for the Assignment and Transportation Problems*.
- H. A. P. Blom and Y. Bar-Shalom (1988). *The Interacting Multiple Model Algorithm for Systems with Markovian Switching Coefficients*.
- D. Mušicki, R. Evans and S. Stanković (1994). *Integrated Probabilistic Data Association*.
