<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 05 Target models

Describes PHAROS v1.0.1.

## 5.0 Scope and conventions

**Truth** is the simulated state of a target. The radar sensor uses truth to form echoes. The evaluator compares truth with a **track**, the tracker's estimate of the target's position and motion.

A **look** is one observation job on the antenna. It contains one or more **dwells**, each a transmit-and-receive interval. At each dwell start the sensor asks where the target is and whether it is in [coverage](04_coordinates_earth.md#eq-04-038).

For a given geometry and radar setting, the target's **radar cross section** (RCS) sets the strength of its echo. PHAROS models this effective reflecting area as a mean and a fluctuation about that mean. [CH06](06_radar_sensor_model.md) follows the echo through detection and measurement.

Tracking starts with a [cue](#mdl-tgt-cue-v1), an approximate position report that stands in for a search detection. A target can supply a cue even when the scheduler spends no beam time on search.

### 5.0.1 Model items

The scenario selects a motion input for each target. The run selects one variant per model, as [CH00 0.6.3](00_document_guide.md#063-model-items-versions-and-variants) explains. The [target registry](../../registry/tgt.toml) gives the defaults.

| Scenario input | How it supplies motion | Models used |
|---|---|---|
| `AIRCRAFT-SEGMENTS` | Supply initial conditions and controls directly | [MDL-TGT-AIRSEG-v1](#mdl-tgt-airseg-v1) (segment model) |
| `AIRCRAFT-ARC` | Resolve an arc into initial conditions and controls ([CH10](10_scenarios.md)) | Segment model |
| `BLAIR-PRESET` | Select one of T1 through T6 | [MDL-TGT-BLAIR6-v1](#mdl-tgt-blair6-v1), then the segment model |
| `AIRCRAFT-RANDOM` | Supply initial conditions and generate the maneuver | [MDL-TGT-AIRRAND-v1](#mdl-tgt-airrand-v1) and the segment model |
| `[[target_group]]` of kind `AIRCRAFT` | Sample members as in [5.11](#511-target-population-sampling) | Segment model, with [MDL-TGT-AIRRAND-v1](#mdl-tgt-airrand-v1) for `RANDOM` |
| All of the above | Compute truth, set echo strength and supply the first report | [MDL-TGT-TRUTHGRID-v1](#mdl-tgt-truthgrid-v1), [MDL-TGT-RCSMEAN-v1](#mdl-tgt-rcsmean-v1), [MDL-TGT-RCSFLUCT-v1](#mdl-tgt-rcsfluct-v1), [MDL-TGT-RCSCORR-v1](#mdl-tgt-rcscorr-v1) and [MDL-TGT-CUE-v1](#mdl-tgt-cue-v1) |

The [test index](#512-test-vectors) lists the checks and their tolerances. The [validation report](../validation.md#target-trajectories) gives path errors, peak accelerations and measured integration errors.

### 5.0.2 Symbols

PHAROS expresses event times and scenario offsets in integer microseconds. For motion calculations, $`\mathrm{sec}(d)`$ converts the integer difference $`d`$ to binary64 and divides by `1e6` ([CH00 0.9](00_document_guide.md#09-time-and-coordinate-conventions)). Preserve the grouping of floating-point operations shown here. On Windows, PHAROS calls `_set_FMA3_enable(0)` before any math calls because the C runtime's FMA3 path can change the last bits of trigonometric results.

| Symbol | Meaning | Unit |
|---|---|---|
| $`t_{\rm sp},t_f`$ | Spawn and stop times | µs |
| $`t_s`$ | Look start, the start of the first dwell | µs |
| $`\mathbf p,\mathbf v,\mathbf a`$ | Position, velocity and kinematic acceleration in the indicated frame | m, m/s, m/s² |
| $`v,\chi,\gamma`$ | Speed, course clockwise from local north and flight-path angle above the local horizontal | m/s, rad, rad |
| $`g_0`$ | [Standard gravity](00_document_guide.md#08a-inf-const-v1-physical-constants) | m/s² |
| $`\bar\sigma,\sigma`$ | Mean RCS and sampled RCS | m² |
| $`k,i`$ | Dwell count in a look and dwell index starting at zero | — |
| $`R,B,E`$ | True slant range, bearing from the face direction and elevation above the site horizontal | m, rad, rad |

Here $`\gamma`$ denotes flight-path angle and $`\theta_0`$ initial weave phase, while $`\gamma`$ in [CH04](04_coordinates_earth.md#401-symbols) measures the angle from the commanded beam and $`\theta_0`$ in CH04 and [CH06](06_radar_sensor_model.md#mdl-rad-scanloss-v1) measures the angle from the face normal.

**Random streams.** `RNG(master, run, purpose, entity, index)` denotes one INF-RNG-v1 stream ([CH03 3.6](03_execution_semantics.md#36-purpose-codes-and-crn-keys)). The first two fields are the master seed and run index. Purpose 1 samples target groups, 2 generates maneuvers, 3 samples RCS and 9 generates cues. Draw from each stream in the order given. Each `uniform01()` draw $`U`$ lies in $`[0,1)`$.

## 5.1 Target objects and truth states

### 5.1.1 Target objects

Every target has an unsigned 32-bit [`TargetId`](../../src/world/ids.hpp). The scenario field `kind` selects [how to construct its motion](#501-model-items), while `track_class` selects tracker settings without changing that motion. Every target has the same simulated class, `TargetClass::AIRCRAFT` (8-bit code 1).

For explicit targets, supply a unique ID for each one or omit all IDs to number them from zero in file order. An ID lies between 0 and 4,294,967,294 (`E-CFG`, `CFG_RANGE`). The next value, `0xFFFFFFFF`, means [no target](06_radar_sensor_model.md#mdl-rad-multitgt-v1). When groups are present, explicit targets can use only IDs 0 through 65,535, for at most 65,536 explicit targets. Any other violation gives `E-CFG`, `SCN_TARGET_ID`.

Before the run, PHAROS builds one trajectory per resolved target in ascending ID order. Each target has its own lifetime, mean RCS and cue range. The fluctuation and correlation models apply to the whole run, but each target has its own correlation time under [`OU-GRID`](#mdl-tgt-rcscorr-v1).

### 5.1.2 Truth state (EQ-05-001)

PHAROS computes motion in site east, north and up coordinates (ENU) on both Earth models. [`TruthStateEnu` and `TruthState`](../../src/world/target/target_api.hpp) expose the native ENU state and its Earth-centered, Earth-fixed (ECEF) equivalent.

<a id="eq-05-001"></a>
**EQ-05-001 Earth-fixed motion** [D]

```math
\mathbf p(t),\qquad \mathbf v(t)=\dot{\mathbf p}(t),\qquad
\mathbf a(t)=\ddot{\mathbf p}(t).
```

Position $`\mathbf p`$ and its first two derivatives with respect to seconds give the motion within a segment. At a change of motion law use the [segment boundary rule](#51a1-grid-eq-05-002). For ECEF apply [EQ-04-007](04_coordinates_earth.md#eq-04-007) to position and only its rotation to velocity and acceleration.

The ECEF fields are `p_ecef_m`, `v_ecef_mps` and `a_ecef_mps2`. In ENU replace `ecef` with `enu`. Both views carry the requested `t_us`, `target_id`, `cls`, `alive` and the same `rcs_mean_m2`.

### 5.1.3 Query API

The sensor and evaluator read truth through [`ITargetSim`](../../src/world/target/target_api.hpp) (CH02 2.4.2).

- `target_count()` counts all targets. The simulator owns the fixed `target_ids()` span, which lists them in strictly increasing order, including those yet to spawn and those already stopped. IDs can have gaps.
- `lifetime(id)` returns `t_spawn_us` and `t_stop_us`. Both `query_enu(id,t)` and `query(id,t)` set `alive` exactly on $`[t_{\rm sp},t_f)`$. Before spawn they return the motion at spawn. At and after stop they return the motion at stop.
- Use `query_enu` for ENU and `query` for ECEF. Converting the ECEF result back to ENU can change the last bits [D].
- `cue(id)` returns an optional copy of `CueEvent` containing the target ID, event time and report ([5.9.2](#mdl-tgt-cue-v1)).

The target simulator aborts with `E-RES`, `INTERNAL` if a lookup uses an unknown ID. The same error applies at construction to duplicate IDs and spawn times outside $`[0,T_{\rm end})`$, where $`T_{\rm end}`$ is the scenario end time.

A policy has no target lookup. With `oracle.enabled`, the experimental `oracle_accel(track,t)` can return ENU acceleration for a visible track bound to a target alive at $`t`$, with $`t`$ at or before the current time ([CH08 8.7](08_resource_management.md#87-truth-barrier-and-the-oracle-exception)).

### 5.1.4 Truth logging

Evaluation ticks start at zero and recur every 50,000 µs through scenario end. At each `EVAL_TICK`, query targets in ID order and record only live states before calling the evaluator.

The `truth/1` sample hashes the target ID, time and three ENU vectors in position, velocity, acceleration order. At level `L2` or higher [`truth.csv`](../../schemas/truth.schema.toml) also gives range, bearing, elevation, coverage and mean RCS ([CH12 12.6.3](12_logs_manifest.md#1263-truthcsv)).

<a id="mdl-tgt-truthgrid-v1"></a>
## 5.1a MDL-TGT-TRUTHGRID-v1 Policy-independent truth generation

The truth grid returns a target's state at any microsecond of the run. For a fixed scenario, seed and run index, the motion is the same under every scheduling policy because the trajectory is fixed before the first look and a query never adds an integration step.

PHAROS divides the lifetime into segments. Where possible it evaluates the state directly from a [closed-form solution](#525-closed-form-segments-eq-05-013-eq-05-014). Otherwise it integrates at fixed times called nodes and interpolates between them.

### 5.1a.1 Grid (EQ-05-002)

Start with $`t_{\rm sp}`$ and $`t_f`$ from [EQ-05-059](#eq-05-059). Add spawn time to each [control breakpoint](#522-control-channels-eq-05-011) and each [weave boundary](#544-weave-experimental-eq-05-027). Add only the resulting times strictly inside the lifetime to the list, then sort it and remove duplicates. Consecutive entries $`b_j,b_{j+1}`$ delimit segment $`j`$.

<a id="eq-05-002"></a>
**EQ-05-002 Grid restarted at each breakpoint** [A] to keep each step within one motion law (ADR-0047)

```math
t_{j,0}=b_j,\qquad
d_i=\min(h,b_{j+1}-t_{j,i}),\qquad
t_{j,i+1}=t_{j,i}+d_i .
```

On a numerical segment, repeat while $`t_{j,i}<b_{j+1}`$. The nominal step $`h`$ and actual step $`d_i`$ are in µs. Only the last step can be short. Use segment $`j`$ on $`[b_j,b_{j+1})`$ and the last segment also at $`t_f`$.

### 5.1a.2 Integration (EQ-05-003)

Write $`t_i=t_{j,i}`$ and $`\mathbf y_i=(\mathbf p_i,\mathbf v_i)`$ in ENU component order. Let $`f(\tau,\mathbf y)=(\mathbf v,\mathbf a)`$ use segment $`j`$ and [EQ-05-009](#eq-05-009). Set $`\tau=\mathrm{sec}(t_i-b_j)`$, $`\Delta=\mathrm{sec}(d_i)`$, $`m=0.5\Delta`$ and $`\tau_+=\mathrm{sec}((t_i-b_j)+d_i)`$.

Form the midpoint time by one addition $`\tau+m`$. Compute the final time from the integer sum. At each stage apply the [within-segment ramp](#522-control-channels-eq-05-011) and any [weave](#544-weave-experimental-eq-05-027) at the stage time and state.

<a id="eq-05-003"></a>
**EQ-05-003 Classical fourth-order Runge–Kutta step (RK4)** [D]

```math
\begin{aligned}
\mathbf k_1&=f(\tau,\mathbf y_i),\\
\mathbf k_2&=f(\tau+m,\mathbf y_i+m\mathbf k_1),\\
\mathbf k_3&=f(\tau+m,\mathbf y_i+m\mathbf k_2),\\
\mathbf k_4&=f(\tau_+,\mathbf y_i+\Delta\mathbf k_3),\\
\mathbf y_{i+1}&=\mathbf y_i+(\Delta/6)
 (((\mathbf k_1+2\mathbf k_2)+2\mathbf k_3)+\mathbf k_4).
\end{aligned}
```

Evaluate acceleration at each node, including the last, using the node state and segment-local time. The fourth stage uses a trial state, so it cannot supply this value. Pass the end position and velocity to the next segment. Its starting acceleration can differ from the previous segment's final acceleration.

### 5.1a.3 Interpolation (EQ-05-004 – EQ-05-006)

Use adjacent nodes $`a,b`$ of **one** segment. Form $`D=\mathrm{sec}(t_b-t_a)`$, $`D^2=D\,D`$ and $`\xi=\mathrm{sec}(t-t_a)/D`$. Starting with $`\xi^2=\xi\,\xi`$, multiply the preceding power by $`\xi`$ through degree five.

<a id="eq-05-004"></a>
**EQ-05-004 Quintic Hermite basis** [D]

```math
\begin{aligned}
H_0&=1-10\xi^3+15\xi^4-6\xi^5,\\
H_1&=\xi-6\xi^3+8\xi^4-3\xi^5,\\
H_2&=0.5\xi^2-1.5\xi^3+1.5\xi^4-0.5\xi^5,\\
H_3&=0.5\xi^3-\xi^4+0.5\xi^5,\\
H_4&=-4\xi^3+7\xi^4-3\xi^5,\\
H_5&=10\xi^3-15\xi^4+6\xi^5 .
\end{aligned}
```

<a id="eq-05-005"></a>
**EQ-05-005 Position from the two endpoint states** [D]

```math
\begin{aligned}
\mathbf p(t)={}&H_0\mathbf p_a+(H_1D)\mathbf v_a+(H_2D^2)\mathbf a_a\\
 &+H_5\mathbf p_b+(H_4D)\mathbf v_b+(H_3D^2)\mathbf a_b .
\end{aligned}
```

<a id="eq-05-006"></a>
**EQ-05-006 Velocity and acceleration** [D]

```math
\mathbf v(t)=\frac{d\mathbf p/d\xi}{D},\qquad
\mathbf a(t)=\frac{d^2\mathbf p/d\xi^2}{D^2}.
```

Primes denote derivatives with respect to $`\xi`$. Use each derivative in the same position as its basis function in [EQ-05-005](#eq-05-005).

```math
\begin{aligned}
H'_0&=-30\xi^2+60\xi^3-30\xi^4,&H''_0&=-60\xi+180\xi^2-120\xi^3,\\
H'_1&=1-18\xi^2+32\xi^3-15\xi^4,&H''_1&=-36\xi+96\xi^2-60\xi^3,\\
H'_2&=\xi-4.5\xi^2+6\xi^3-2.5\xi^4,&H''_2&=1-9\xi+18\xi^2-10\xi^3,\\
H'_3&=1.5\xi^2-4\xi^3+2.5\xi^4,&H''_3&=3\xi-12\xi^2+10\xi^3,\\
H'_4&=-12\xi^2+28\xi^3-15\xi^4,&H''_4&=-24\xi+84\xi^2-60\xi^3,\\
H'_5&=30\xi^2-60\xi^3+30\xi^4,&H''_5&=60\xi-180\xi^2+120\xi^3 .
\end{aligned}
```

Evaluate each polynomial from left to right. Form each scalar coefficient before multiplying a vector component. Sum the products from left to right in the order $`0,1,2,5,4,3`$. Divide the completed derivative sums once by $`D`$ and $`D^2`$, respectively. Return the node directly at a regular grid time. The [short final step](#51a7-pseudocode) is the exception at stop.

### 5.1a.4 Altitude check

During scenario resolution, check every numerical node and the start of every closed-form segment. Also check the end of each `FLAT_LINE` because its altitude can change linearly. First apply the [finite-state check](#523-motion-law-eq-05-009-eq-05-015).

On `FLAT`, altitude is site height plus the ENU up component. On `CURVED-SPHERE`, it is distance from the [sphere center](04_coordinates_earth.md#eq-04-022) minus the sphere radius. Record the minimum altitude and report the first checked time below 0 m (`E-CFG`, `SCN_ALT_NEG`).

### 5.1a.5 Step size and error bounds (EQ-05-008)

With a 50 ms step on the flat [`RECON-FIG` paths](#mdl-tgt-blair6-v1) T1, T4, T5 and T6, the [validation report](../validation.md#target-trajectories) gives maximum differences of $`1.199\times10^{-5}`$ m, $`3.473\times10^{-7}`$ m/s and $`1.392\times10^{-5}`$ m/s² from an independent Dormand–Prince 5(4) solution [D]. The comparison uses 3,000 random times per target. [TV-TGT-003](#tv-tgt-003) gives the acceptance limits.

<a id="eq-05-008"></a>
**EQ-05-008 Maximum sampled position difference** [D]

```math
e_p(h)=\max_{t}\|\mathbf p_{\rm grid}(t)-\mathbf p_{\rm ref}(t)\|_2 .
```

Here $`h`$ is the step in [EQ-05-002](#eq-05-002). At each sampled time take the Euclidean distance between the grid and reference positions, then take the largest distance. Apply the same measure to velocity and acceleration.

### 5.1a.6 Storage and recomputation

To limit memory, PHAROS saves $`\mathbf y`$ at node zero and every 4,096 nodes thereafter in each numerical segment [A]. It recomputes intervening nodes on demand with the same steps, preserving every result bit ([REQ-TGT-002](#req-tgt-002)).

### 5.1a.7 Pseudocode

`BuildSegmentGrid` visits and checks every node of a numerical segment.

```text
BuildSegmentGrid(j, b, e, y):
    i = 0
    t = b
    repeat:
        visit(i, t, y, accel(j, sec(t - b), y))
        if t == e: return y
        d = min(h, e - t)
        y = RK4(j, t - b, d, y)
        t = checked_add(t, d)
        i = i + 1
```

`QueryMotion` takes absolute µs. For the selected numerical segment let $`N`$ be the last node index. A closed segment takes elapsed µs from its own start.

```text
QueryMotion(t):
    t = clamp(t, spawn, stop)
    j = last segment with begin <= t
    b = begin[j]
    if closed[j]: return closed_state(j, t - b)
    i = min((t - b) div h, N)
    ti = end[j] if i == N else b + i*h
    if t == ti: return node(j, i)
    return hermite5(t, node(j, i), node(j, i + 1))
```

**Short final step.** For example, with a 50,000 µs step, a last segment from 120,000 to 300,000 µs has nodes at 120,000, 170,000, 220,000, 270,000 and 300,000 µs. At stop, integer division gives index 3. PHAROS evaluates Hermite at $`\xi=1`$ and can round velocity or acceleration differently from a direct return of node 4. A full last step selects the last node directly.

### 5.1a.8 Parameters

The integration step is an internal constant with no configuration key.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target_model.aircraft.truth_step_us` | $`h`$ | Nominal integration step | µs | `int64` | 50000 | — | Fixed for repeatable queries, ADR-0047 | [A] | `INTERNAL` |

**Record of MDL-TGT-TRUTHGRID-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | `RK4-HERMITE5` (default, fixed) |
| Numerical method | INF-NUM-v1 N9 (EQ-03-043) with [quintic interpolation](#eq-05-004). |
| Code | [truth_grid.cpp](../../src/world/target/truth_grid.cpp), [rk4.hpp](../../src/core/num/rk4.hpp) |
| Tests | [TV-TGT-001](#tv-tgt-001), [TV-TGT-003](#tv-tgt-003), [TV-TGT-005](#tv-tgt-005), [grid replay](#grid-replay) |

<a id="mdl-tgt-airseg-v1"></a>
## 5.2 MDL-TGT-AIRSEG-v1 Aircraft segment motion

The segment model advances a point target in site ENU. It turns three controls into the acceleration used by the [truth grid](#mdl-tgt-truthgrid-v1). The controls can come from explicit lists, short maneuver instructions called *macros*, a preset or a generator.

### 5.2.1 State and local frame (EQ-05-010)

The state $`(\mathbf p,\mathbf v)`$ uses fixed site axes, while the directions in which the controls act move with the target. Local up $`\mathbf u`$ and curvature $`\kappa`$ depend on the Earth model.

- On `FLAT`, set $`\mathbf u=(0,0,1)`$ and $`\kappa=0`$.
- On `CURVED-SPHERE`, use the [sphere center](04_coordinates_earth.md#eq-04-022) $`\mathbf c_G=(0,0,-(R_G+h_s))`$ for radius $`R_G`$ and site height $`h_s`$. Let $`\mathbf d=\mathbf p-\mathbf c_G`$ and $`r=\|\mathbf d\|`$ be the displacement and distance from the center. Set $`\mathbf u=\mathbf d/r`$ and $`\kappa=1/r`$.

<a id="eq-05-010"></a>
**EQ-05-010 Directions at the current state** [D]

```math
\begin{aligned}
v&=\|\mathbf v\|,& v_u&=\mathbf v\cdot\mathbf u,\\
\mathbf v_h&=\mathbf v-v_u\mathbf u,&v_h&=\|\mathbf v_h\|,\\
\mathbf e_h&=\mathbf v_h/v_h,&\mathbf n_r&=\mathbf e_h\times\mathbf u,\\
s_\gamma&=v_u/v,&c_\gamma&=v_h/v,\\
\mathbf n_\gamma&=(-s_\gamma)\mathbf e_h+c_\gamma\mathbf u,&
\mathbf u_v&=\mathbf v/v .
\end{aligned}
```

$`\mathbf e_h`$ points horizontally forward, $`\mathbf n_r`$ right, $`\mathbf n_\gamma`$ toward increasing flight-path angle and $`\mathbf u_v`$ along the velocity. $`s_\gamma`$ and $`c_\gamma`$ are the sine and cosine of $`\gamma`$. Use $`\mathrm{atan2}(v_u,v_h)`$ for the angle itself.

Evaluate dot products as $`(x_1x_2+y_1y_2)+z_1z_2`$ and norms as the square root of the self dot product. Divide each component directly when normalizing. In a three-vector linear combination form each product first and add the first two before the third.

### 5.2.2 Control channels (EQ-05-011)

The three channels specify tangential acceleration $`a_t`$ and horizontal rightward acceleration $`a_h`$ in m/s², and pitch rate $`q`$ in rad/s. Each channel is a list of `[t_us, value]` pairs called knots. **Use nonnegative offsets from spawn in strictly increasing order.** A negative offset fails [time addition](00_document_guide.md#09-time-and-coordinate-conventions) with `E-RES`.

An empty channel gives zero. For knots $`(t_i,c_i)`$, $`i=0,\ldots,L`$, evaluate the channel at integer offset $`t`$ as follows.

<a id="eq-05-011"></a>
**EQ-05-011 Channel value at a breakpoint or between breakpoints** [A] to ramp between commands and hold the end values

```math
c(t)=
\begin{cases}
c_0 & t\le t_0,\\
c_i & t=t_i,\\
c_i+(c_{i+1}-c_i)w & t_i\lt t\lt t_{i+1},\\
c_L & t\ge t_L,
\end{cases}
\qquad w=\frac{t-t_i}{t_{i+1}-t_i}.
```

For $`w`$, take both differences in integer µs, convert each to binary64, then divide. Keep knots after stop because a ramp can cross the end of the lifetime.

**Combining inputs (EQ-10-007).** Without macros, PHAROS takes the lists as written and does not check their order. With [macros](#527-maneuver-macros-eq-05-017-eq-05-019), it checks all three lists for strictly increasing times and copies $`a_t`$ unchanged.

When expanding macros for each of $`q`$ and $`a_h`$, sort the union of explicit and expanded knot times and remove duplicates. At each time start with the explicit channel value and add the macros in input order, using zero outside each macro's span. Write the resulting channels to the resolved target and clear `segments.macros`.

For example, let the explicit channel hold $`a_h=1`$ m/s². Add a right turn starting at 10 s with a plateau of 30 m/s² and a fall starting at 20 s. With the default ramps, the sum is 31 m/s² at 15 s and 1 m/s² at 5 s and 60 s [D].

**Inside a segment.** Use [EQ-05-011](#eq-05-011) once at each end of the segment to get channel values $`c_0,c_1`$. For segment duration $`T=\mathrm{sec}(b_{j+1}-b_j)`$ and local time $`\tau`$ in seconds, use $`c_0+((c_1-c_0)\tau)/T`$ at every RK4 stage and node. Here multiply before dividing. Then add any [weave acceleration](#eq-05-027).

### 5.2.3 Motion law (EQ-05-009, EQ-05-015)

At each evaluation compute the controls, construct the frame from the current state and resolve the acceleration along its three directions.

<a id="eq-05-009"></a>
**EQ-05-009 Cartesian acceleration** [D]

```math
\mathbf a=(a_t\mathbf u_v+a_h\mathbf n_r)
       +\big(vq-(\kappa(vv))c_\gamma\big)\mathbf n_\gamma .
```

The last coefficient compensates for the rotation of local up. On the sphere the component of $`d\mathbf u/dt`$ along $`\mathbf e_h`$ is $`v_h/r`$. Subtracting $`v(v_h/r)`$ from $`vq`$ leaves the requested pitch rate relative to the moving horizontal [D].

<a id="eq-05-015"></a>
**EQ-05-015 Scalar rates in a fixed flat frame** [D]

```math
\dot v=a_t,\qquad \dot\gamma=q,\qquad
\dot\chi=\frac{a_h}{v\cos\gamma}.
```

On the sphere the first two relations still hold, but local north also rotates. To obtain course at a position, recompute east $`\mathbf E`$ and north $`\mathbf N`$ with [EQ-04-025](04_coordinates_earth.md#eq-04-025) and take $`\mathrm{atan2}(\mathbf e_h\cdot\mathbf E,\mathbf e_h\cdot\mathbf N)`$. On `FLAT` take `atan2` of the east and north components of $`\mathbf e_h`$ directly.

**State check.** At each [altitude check time](#51a4-altitude-check), test all six position and velocity components for finiteness. A nonfinite state counts as a domain failure. Record the first such time and skip the remaining checks for that state. Continue checking later states.

For finite states, update the extrema and check altitude, speed $`v\ge50`$ m/s and $`\lvert\gamma\rvert\le80^\circ`$, then the class limits in [5.2.8](#528-class-limits-eq-05-021). The speed and angle bounds keep the denominators in [EQ-05-010](#eq-05-010) away from zero [A] (ADR-0055). At a turn or sphere start treated as level in [5.2.5](#525-closed-form-segments-eq-05-013-eq-05-014), use zero for the angle check. Check the actual angle at both ends of a flat straight line.

### 5.2.4 Initial state (EQ-05-012)

The initial inputs are horizontal coordinates $`x_0,y_0`$, altitude $`h_0`$, speed $`v_0`$, course $`\chi_0`$ and flight-path angle $`\gamma_0`$. Convert degree inputs with [EQ-04-012](04_coordinates_earth.md#eq-04-012).

<a id="eq-05-012"></a>
**EQ-05-012 Initial position and velocity** [D]

```math
\begin{aligned}
s&=\sqrt{x_0x_0+y_0y_0},\qquad \alpha=\mathrm{atan2}(x_0,y_0),\\
\mathbf p_0&=\begin{cases}
(x_0,y_0,h_0-h_s)&\text{flat},\\
\mathrm{sphere\_to\_enu}(\mathrm{site},s,\alpha,h_0)&\text{sphere},
\end{cases}\\
\mathbf v_0&=v_0\big(\cos\gamma_0
 (\sin\chi_0\,\mathbf E_0+\cos\chi_0\,\mathbf N_0)
 +\sin\gamma_0\,\mathbf u_0\big).
\end{aligned}
```

On the sphere interpret $`s`$ as ground arc distance and $`\alpha`$ as azimuth to preserve the input distance and direction from the site [A]. Use [EQ-04-024](04_coordinates_earth.md#eq-04-024), then compute $`\mathbf u_0`$ from $`\mathbf p_0`$ and the local east and north vectors at that point. On `FLAT` use the three site unit axes. Evaluate the velocity component by component with the grouping shown.

### 5.2.5 Closed-form segments (EQ-05-013, EQ-05-014)

Select the formula at the start of **each** segment in this order.

1. Use RK4 if a weave is active, either endpoint has nonzero $`a_t`$ or $`q`$, or the two values of $`a_h`$ differ. These comparisons are exact.
2. On `FLAT` with $`a_h=0`$, use `FLAT_LINE`. For elapsed time $`d`$ in seconds return $`\mathbf p_s+\mathbf v_s d`$, $`\mathbf v_s`$ and zero acceleration. Keep the incoming velocity, including any vertical component.
3. Otherwise require $`\lvert\mathbf v_s\cdot\mathbf u_s\rvert\le\varepsilon_{vz}`$ for a closed form. If this fails, use RK4. If it passes, take the incoming speed $`v_s`$ and horizontal direction $`\mathbf e_{h,s}`$ as level initial data for `FLAT_TURN` or `SPHERE_ROTATION`. Evaluate the chosen formula even at $`d=0`$.

Here the subscript $`s`$ denotes the segment start. Set $`d=\mathrm{sec}(t-b_j)`$. For a flat turn take $`\chi_s=\mathrm{atan2}(e_{h,s,x},e_{h,s,y})`$, $`\omega_s=a_h/v_s`$, $`\chi=\chi_s+\omega_s d`$ and signed radius $`\rho=v_s/\omega_s`$.

<a id="eq-05-013"></a>
**EQ-05-013 Constant-speed flat turn** [D]

```math
\begin{aligned}
\mathbf p&=(x_s+\rho(\cos\chi_s-\cos\chi),\
             y_s+\rho(\sin\chi-\sin\chi_s),\ z_s),\\
\mathbf v&=(v_s\sin\chi,\ v_s\cos\chi,\ 0),\\
\mathbf a&=(a_h\cos\chi,\ a_h(-\sin\chi),\ 0).
\end{aligned}
```

On the sphere let $`\mathbf w_0=\mathbf p_s-\mathbf c_G`$ and $`r=\|\mathbf w_0\|`$. Form the constant angular velocity $`\boldsymbol\omega`$, its unit axis $`\mathbf k`$ and the rotation angle $`\theta`$ below.

<a id="eq-05-014"></a>
**EQ-05-014 Rotation about an axis through the sphere center** [D]

```math
\begin{aligned}
\boldsymbol\omega&=(v_s/r)(\mathbf u_s\times\mathbf e_{h,s})+
                    (-(a_h/v_s))\mathbf u_s,\\
\mathbf k&=\boldsymbol\omega/\|\boldsymbol\omega\|,\quad
 \theta=\|\boldsymbol\omega\|d,\\
\mathbf w&=(\cos\theta\,\mathbf w_0+\sin\theta\,(\mathbf k\times\mathbf w_0))
 +(1-\cos\theta)((\mathbf k\cdot\mathbf w_0)\mathbf k),\\
\mathbf p&=\mathbf c_G+\mathbf w,\quad
\mathbf v=\boldsymbol\omega\times\mathbf w,\quad
\mathbf a=\boldsymbol\omega\times\mathbf v .
\end{aligned}
```

On the sphere, zero lateral acceleration gives a great circle and a nonzero value gives a small circle [D]. For all closed forms, pass the position and velocity at the full segment duration to the next segment.

### 5.2.6 Interpreting an "n-g turn" (EQ-05-016)

For a turn of $`n`$ standard gravities, compute the unsigned acceleration in m/s² before applying the direction. `LOADFACTOR` requires $`n\ge1`$.

<a id="eq-05-016"></a>
**EQ-05-016 Two readings of the turn magnitude** [A] to distinguish lateral acceleration from total load

```math
a(n)=
\begin{cases}
n g_0 & \text{LATERAL},\\
g_0\sqrt{n n-1} & \text{LOADFACTOR}.
\end{cases}
```

`LATERAL` treats the limit in [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1, as a lateral acceleration [A] (ADR-0030). `LOADFACTOR` reserves one gravity of the total load for vertical support in a level turn [A]. For example, at $`n=2`$ the two values are 19.6133 and about 16.9856 m/s² [D]. The [figure reconstruction](#534-recon-fig-reconstruction-rules) uses both formulas for different parts of one turn.

### 5.2.7 Maneuver macros (EQ-05-017, EQ-05-019)

Each entry of `target.segments.macros` has a `type` and spawn-relative integer times. The following fields define its shape.

| `type` | Time fields, in order | Other fields |
|---|---|---|
| `TURN` | `t_on_us`, `t_off_us` | `dir` is `RIGHT` or `LEFT`. Supply exactly one of `a_pl_mps2` and `n_g`. Optional `a_pk_mps2` requires `a_pl_mps2` and must be at least as large. |
| `PITCH-TRI` | `t0_us`, `tp_us`, `t1_us` | Supply either `dgamma_deg` or `level = true`. |
| `PITCH-TRAP` | `t0_us`, `t1_us`, `t2_us`, `t3_us` | Same angle rule as for `PITCH-TRI`. |

**Turn.** Let $`s=+1`$ for right and $`-1`$ for left, $`P`$ be the plateau acceleration supplied directly or by [EQ-05-016](#eq-05-016) and $`A`$ the optional peak. Write $`r=t_{\rm on}+\tau_r`$ for the end of the rise and $`f=t_{\rm off}+\tau_f`$ for the end of the fall. Here $`\tau_r,\tau_f`$ are the rise and fall durations and the overshoot duration is $`\tau_o`$. Use checked integer time addition.

<a id="eq-05-017"></a>
**EQ-05-017 Turn contribution to the horizontal channel** [A] to join the plateau to zero with finite ramps

```math
\begin{aligned}
\text{No peak}\quad &(t_{\rm on},0),\ (r,sP),\ (t_{\rm off},sP),\ (f,0),\\
\text{Peak}\quad &(t_{\rm on},0),\ (r,sA),\ (r+\tau_o,sP),\
 (t_{\rm off},sP),\ (f,0).
\end{aligned}
```

The plateau must start by $`t_{\rm off}`$. A peak requires $`\tau_o>0`$. Store coincident identical knots only once. Sort the turn spans by onset to check for overlap. A turn may start at the preceding $`f`$, never earlier. Keep the original input order for summation.

**Pitch.** Require strictly increasing times within each pulse. For a specified angle change $`\Delta\gamma`$ convert degrees to radians. A triangular pulse peaks at $`t_p`$ and a trapezoid holds its peak from $`t_1`$ to $`t_2`$.

<a id="eq-05-019"></a>
**EQ-05-019 Pitch-rate pulses and leveling** [D]

```math
\begin{aligned}
Q_{\rm tri}&=\frac{2\Delta\gamma}{\mathrm{sec}(t_1-t_0)},\\
Q_{\rm trap}&=\frac{2\Delta\gamma}
 {\mathrm{sec}((t_3-t_0)+(t_2-t_1))},\\
\Delta\gamma_{\rm level}&=-\left(\gamma_0+
 \int_0^{\mathrm{sec}(t_0)} q_{\rm other}(u)\,du\right).
\end{aligned}
```

Use values $`(0,Q_{\rm tri},0)`$ or $`(0,Q_{\rm trap},Q_{\rm trap},0)`$ in the table's time order. For a trapezoid add the two integer durations before converting.

1. Expand all specified-angle pulses first. Process leveling pulses by increasing start time, preserving input order on ties.
2. Compose $`q_{\rm other}`$ from the explicit list and every pulse already known, in original input order. Split the integral at its interior knots. Starting at zero, add $`(0.5(q_a+q_b))\,\mathrm{sec}(t_b-t_a)`$ for each successive pair of endpoints. Here $`q_a,q_b`$ are their channel values.
3. Expand the current pulse using $`\Delta\gamma_{\rm level}`$. This cancels the angle accumulated before entry. Other pitch inputs during the pulse still contribute. Finally compose all pulses with the explicit channel.

### 5.2.8 Class limits (EQ-05-021)

At each finite state checked in [5.2.3](#523-motion-law-eq-05-009-eq-05-015), compare the commanded normal and tangential accelerations with the class limits. Include $`vq`$ in normal acceleration because pitch changes the direction of motion [A]. Leave out the term for Earth curvature.

<a id="eq-05-021"></a>
**EQ-05-021 Class limits** [D]

```math
a_n=\sqrt{a_h a_h+(vq)(vq)}\le a_{\rm lat,max},\qquad
\lvert a_t\rvert\le a_{\rm lon,max}.
```

Form $`vq`$ once and multiply each limit by $`1+10^{-9}`$ for the comparison. For each target that exceeds a limit, report the first failing sample time and the two maxima once, without interpolating a crossing time.

The normal limit applies to the command $`a_n`$, while the [benchmark peak](#eq-05-023) includes the entire acceleration vector. For example, T5 reaches 68.651 m/s² without a warning because its commanded normal acceleration peaks at $`7g_0=68.64655`$ m/s² [D].

### 5.2.9 Parameters

The ramp times apply to scenario turns. The benchmark uses [fixed transition times](#534-recon-fig-reconstruction-rules).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target_model.aircraft.rise_us` | $`\tau_r`$ | Turn entry | µs | `int64` | 1900000 | [100000, 10000000] | Finite rise to avoid a step, ADR-0055 | [A] | `REFERENCE` |
| `target_model.aircraft.overshoot_us` | $`\tau_o`$ | Peak to plateau | µs | `int64` | 1500000 | [0, 10000000] | Allows a distinct peak, ADR-0055 | [A] | `REFERENCE` |
| `target_model.aircraft.fall_us` | $`\tau_f`$ | Turn exit | µs | `int64` | 3500000 | [100000, 10000000] | Finite return to zero, ADR-0055 | [A] | `REFERENCE` |
| `target_model.aircraft.lat_limit_mps2` | $`a_{\rm lat,max}`$ | Normal acceleration limit | m/s² | `float64` | 68.64655 | 68.64655 (fixed) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 | [P] | `REFERENCE` |
| `target_model.aircraft.lon_limit_mps2` | $`a_{\rm lon,max}`$ | Tangential acceleration limit | m/s² | `float64` | 19.6133 | 19.6133 (fixed) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 | [P] | `REFERENCE` |

The following speed limits are internal constants with no configuration keys.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target_model.aircraft.min_speed_mps` | $`v_{\min}`$ | Minimum speed | m/s | `float64` | 50.0 | — | Keeps velocity normalization defined, ADR-0055 | [A] | `INTERNAL` |
| `target_model.aircraft.level_vz_tol_mps` | $`\varepsilon_{vz}`$ | Vertical-speed tolerance | m/s | `float64` | 1.0e-6 | — | Admits near-level starts despite rounding, ADR-0055 | [A] | `INTERNAL` |

The ranges below apply to individual fields. The [joint checks](#510-domain-and-error-rules) further restrict the initial state.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target.segments.x0_m` | $`x_0`$ | Initial east ground coordinate | m | `float64` | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [-200000, 200000] | — | — | `SCENARIO` |
| `target.segments.y0_m` | $`y_0`$ | Initial north ground coordinate | m | `float64` | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [-200000, 200000] | — | — | `SCENARIO` |
| `target.segments.alt_m` | $`h_0`$ | Initial altitude | m | `float64` | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [0, 20000] | — | — | `SCENARIO` |
| `target.segments.speed_mps` | $`v_0`$ | Initial speed | m/s | `float64` | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | (0, 1000] | — | — | `SCENARIO` |
| `target.segments.course_deg` | $`\chi_0`$ | Initial course | deg | `float64` | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` | [0, 360) | — | — | `SCENARIO` |
| `target.segments.path_angle_deg` | $`\gamma_0`$ | Initial flight-path angle | deg | `float64` | 0.0 if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM`; otherwise none | [-60, 60] | Start level unless a climb or descent is specified | [A] | `SCENARIO` |
| `target.segments.a_t` | $`a_t`$ | Tangential channel | µs, m/s² | `breakpoints` | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | No acceleration input by default | [A] | `SCENARIO` |
| `target.segments.a_h` | $`a_h`$ | Horizontal channel | µs, m/s² | `breakpoints` | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | No turn input by default | [A] | `SCENARIO` |
| `target.segments.q` | $`q`$ | Pitch channel | µs, rad/s | `breakpoints` | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | No pitch input by default | [A] | `SCENARIO` |
| `target.segments.macros` | — | Maneuver list | — | `macro-list` | [] if `kind = AIRCRAFT-SEGMENTS`; otherwise none | — | Allows direct channel input alone | [A] | `SCENARIO` |

### 5.2.10 Item summary

**Record of MDL-TGT-AIRSEG-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | [`LATERAL` and `LOADFACTOR`](#eq-05-016) differ in the meaning of `n_g`. `LATERAL` is the default and `LOADFACTOR` is experimental. |
| Domain and errors | `E-CFG` for invalid expansion (`SCN_MACRO`), speed or angle failure (`SCN_AIRCRAFT_DOMAIN`) or [negative altitude](#51a4-altitude-check). Exceeding a [class limit](#eq-05-021) gives `W-AIRLIM` (`SCN_AIRLIM`). Local basis failure gives `E-NUM`, `GEO_BASIS_POLE`. |
| Numerical method | [5.2.5](#525-closed-form-segments-eq-05-013-eq-05-014) selects the closed form or the [truth grid](#mdl-tgt-truthgrid-v1) for each segment. |
| Deviations | PRM-501 distinguishes turn magnitude from the figure plateau. PRM-510 omits attitude dynamics. |
| Code | [aircraft_seg.cpp](../../src/world/target/aircraft_seg.cpp), [vec3.hpp](../../src/world/target/vec3.hpp), [element.cpp](../../src/world/scenario/element.cpp) |
| Tests | [TV-TGT-005](#tv-tgt-005), [TV-TGT-006](#tv-tgt-006), [TV-TGT-007](#tv-tgt-007), [TV-TGT-010](#tv-tgt-010) |

<a id="mdl-tgt-blair6-v1"></a>
## 5.3 MDL-TGT-BLAIR6-v1 Blair T1–T6 reconstruction

A `BLAIR-PRESET` target follows one of six reconstructed paths. Use the [tables in 5.3.5](#535-recon-fig-tables) to reproduce the motion and the [criteria in 5.3.7](#537-acceptance-criteria-and-recorded-results-eq-05-023) to compare it with the figures and table used for reconstruction.

### 5.3.1 What the source specifies

[Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1, give [Swerling case 3](#eq-05-052), limits of 7 g laterally and 2 g tangentially, range 20–120 km, elevation 2°–80° and bearing within ±60° [P]. The report treats the targets as points with fluctuations independent of aspect (p. 7-1) [P].

The table summarizes section 4 of the report [P]. Speed and altitude are initial values where given. The turn labels are the report's multiples of standard gravity.

| Target | Sequence in the report | Speed (m/s) | Altitude (km) | Page |
|---|---|---|---|---|
| T1 | From 80 km, fly straight for 1 min, turn at 2 g, fly straight for 30 s, turn at 3 g and recede to 70 km. | 290 | 1.26 | 4-1 |
| T2 | From 63 km, turn 90° at 2.5 g, descend toward 3.05 km, turn at 4 g and level out. End near 28 km. | 305 | 4.57 | 4-1 |
| T3 | After 30 s, turn 45° at 4 g. After another 30 s straight, turn 90° at 4 g while slowing to 274 m/s. | 457 | — | 4-2 |
| T4 | After 30 s, turn 45° at 4 g. After another 30 s, turn at 6 g under maximum thrust, climb to 4.57 km and level out. | 251 | 2.29 | 4-2, 4-6 |
| T5 | Accelerate into a 5 g turn after 30 s. Turn at 7 g after 20 s. After 30 s straight, turn at 6 g while climbing to 4.45 km, then level out. | — | 1.50 | 4-6 |
| T6 | Fly straight for 30 s, turn at 7 g, then 30 s later turn at 6 g while slowing and pitching down. After 30 s at 0.79 km turn at 6 g, then about 30 s later at 7 g. | 426 | 1.55 | 4-6 |

Section 4 gives the mean cross sections. Table 6.1, p. 6-2, gives durations, peak accelerations and maneuver densities [P]. The report defines maneuver density as the percentage of time with acceleration above 5 m/s². [Section 5.3.8](#538-differences-from-the-source) compares the reported densities below with the reconstruction.

| Target | Mean RCS (m²) | Duration (s) | Peak (m/s²) | Density (%) |
|---|---|---|---|---|
| T1 | 4 | 165 | 31 | 29 |
| T2 | 2 | 150 | 39 | 34 |
| T3 | 1.5 | 145 | 42 | 36 |
| T4 | 1.7 | 185 | 58 | 46 |
| T5 | 1.2 | 182 | 68 | 70 |
| T6 | 1.9 | 188 | 70 | 59 |

### 5.3.2 Blair coordinates and site `ENU` (EQ-05-022)

In the benchmark geometry, the face points north and the site height is zero. [EQ-04-020](04_coordinates_earth.md#eq-04-020) maps the figure coordinates $`(X_B,Y_B,Z_B)`$ to site ENU [A] (ADR-0402). The same mapping gives the bearing.

<a id="eq-05-022"></a>
**EQ-05-022 Figure coordinates to ENU and bearing** [D]

```math
x=-Y_B,\qquad y=X_B,\qquad z=Z_B,\qquad
B=\mathrm{atan2}(x,y).
```

Thus $`B`$ is the negative of the figure angle $`\mathrm{atan2}(Y_B,X_B)`$, subject to [angle wrapping](04_coordinates_earth.md#eq-04-011).

For example, the point $`(70000,20000,1260)`$ m in [TV-TGT-035](#tv-tgt-035) maps to $`(-20000,70000,1260)`$ m, bearing $`-15.945396^\circ`$ and elevation $`0.991544^\circ`$ [D].

The [benchmark geometry preset](../../presets/blair96_geometry.toml) selects `FLAT` and line of sight `NONE` for comparison in the figure plane [A] (ADR-0020). On the 50 ms grid the six `RECON-FIG` paths together span 21.2–90.9 km in range, −56.0° to 51.6° in bearing and 0.92° to 10.5° in elevation [D].

On `CURVED-SPHERE`, interpret the initial ground coordinates by [EQ-05-012](#eq-05-012). PHAROS emits `W-BLAIRGEO` (`SCN_BLAIRGEO`) and marks the combination experimental. Rereading the expanded target with `origin.kind = "BLAIR-PRESET"` preserves that warning and mark.

### 5.3.3 Figure digitization

The public [figure data](../../tests/unit/targets/data) are six horizontal point sets, `blair_XY_T1.csv` through `blair_XY_T6.csv`, from [Blair and Watson (1996)](C_references.md#blair1996tr), figs. 4.1–4.6. Each row after the header gives $`X_B,Y_B`$ in km. The points carry no time tags.

### 5.3.4 `RECON-FIG` reconstruction rules

The figure reconstruction represents the plotted motion with a starting state, turn ramps, a tangential acceleration channel and pitch pulses so the segment solver can evaluate the same controls at any requested time [A].

1. Copy the selected initial state and $`a_t`$ knots. Set $`\gamma_0=0`$. In **both** reconstructions use 1,900,000 µs rise, 1,500,000 µs overshoot and 3,500,000 µs fall, overriding the run's ramp settings.
2. Append the turns in table order. For a labeled magnitude $`n`$ compute the plateau with `LOADFACTOR` and the peak with `LATERAL` regardless of the run's turn interpretation. The second T6 turn has only a specified plateau of 45.51 m/s².
3. Append the pitch pulses in table order. Convert each specified change to radians once. Resolve the leveling pulses and turns by [5.2.7](#527-maneuver-macros-eq-05-017-eq-05-019) with empty explicit $`a_h`$ and $`q`$ lists.
4. Write `AIRCRAFT-SEGMENTS` with the expanded channels, an empty macro list and the input course in degrees. Save `origin.kind`, `origin.preset` and `origin.variant`.

For example, T1's first left turn starts at 59.57 s. Its horizontal channel reaches $`-2g_0`$ at 61.47 s, settles to $`-g_0\sqrt{3}`$ at 62.97 s, holds through 77.28 s and returns to zero at 80.78 s [D].

### 5.3.5 `RECON-FIG` tables

**All times are integer µs relative to spawn.** The first table gives initial conditions and preset defaults. The positions and courses belong to the reconstruction. T3 takes T4's altitude to supply the missing initial height [A] (ADR-0056).

| Target | $`x_0`$ (m) | $`y_0`$ (m) | $`h_0`$ (m) | $`v_0`$ (m/s) | $`\chi_0`$ (deg) | $`\bar\sigma`$ (m²) | Duration (µs) |
|---|---|---|---|---|---|---|---|
| T1 | -29460.0 | 72940.0 | 1260.0 | 290.0 | 153.35 | 4.0 | 165000000 |
| T2 | 43220.0 | 44950.0 | 4570.0 | 305.0 | 182.77 | 2.0 | 150000000 |
| T3 | -60970.0 | 61050.0 | 2290.0 | 457.0 | 135.03 | 1.5 | 145000000 |
| T4 | -9010.0 | 30510.0 | 2290.0 | 272.9 | 90.34 | 1.7 | 185000000 |
| T5 | -1210.0 | 81190.0 | 1500.0 | 331.4 | 222.24 | 1.2 | 182000000 |
| T6 | -29790.0 | 65840.0 | 1550.0 | 426.65 | 178.01 | 1.9 | 188000000 |

**Turns.** The sign multiplies the unsigned plateau and peak in m/s². Use [EQ-05-017](#eq-05-017). The dash selects the no-peak case.

| Target | On | Off | Sign | $`n`$ | Plateau | Peak |
|---|---|---|---|---|---|---|
| T1 | 59570000 | 77280000 | -1 | 2.0 | $`g_0\sqrt{3}`$ | $`2g_0`$ |
| T1 | 109430000 | 128600000 | -1 | 3.0 | $`g_0\sqrt{8}`$ | $`3g_0`$ |
| T2 | 29400000 | 49790000 | +1 | 2.5 | $`g_0\sqrt{5.25}`$ | $`2.5g_0`$ |
| T2 | 99320000 | 111460000 | -1 | 4.0 | $`g_0\sqrt{15}`$ | $`4g_0`$ |
| T3 | 29940000 | 38520000 | -1 | 4.0 | $`g_0\sqrt{15}`$ | $`4g_0`$ |
| T3 | 74780000 | 89170000 | +1 | 4.0 | $`g_0\sqrt{15}`$ | $`4g_0`$ |
| T4 | 29590000 | 34290000 | +1 | 4.0 | $`g_0\sqrt{15}`$ | $`4g_0`$ |
| T4 | 69950000 | 80250000 | +1 | 6.0 | $`g_0\sqrt{35}`$ | $`6g_0`$ |
| T5 | 29600000 | 35160000 | -1 | 5.0 | $`g_0\sqrt{24}`$ | $`5g_0`$ |
| T5 | 59750000 | 69090000 | +1 | 7.0 | $`g_0\sqrt{48}`$ | $`7g_0`$ |
| T5 | 116650000 | 127290000 | +1 | 6.0 | $`g_0\sqrt{35}`$ | $`6g_0`$ |
| T6 | 29590000 | 38230000 | -1 | 7.0 | $`g_0\sqrt{48}`$ | $`7g_0`$ |
| T6 | 69470000 | 81170000 | +1 | 6.0 | 45.51 | — |
| T6 | 114480000 | 123730000 | -1 | 6.0 | $`g_0\sqrt{35}`$ | $`6g_0`$ |
| T6 | 149710000 | 153860000 | +1 | 7.0 | $`g_0\sqrt{48}`$ | $`7g_0`$ |

**Tangential acceleration.** Read successive rows for one target as a single list of (offset in µs, value in m/s²) pairs.

| Target | Knots in time order |
|---|---|
| T1, T2 | Empty |
| T3 | (75000000, 0.0), (76500000, -9.55), (90000000, -9.55), (92000000, -1.68) |
| T3 | (111500000, -1.88), (112500000, 0.0) |
| T4 | (82500000, 0.0), (84000000, 3.94), (86000000, 2.28), (89500000, 1.89) |
| T4 | (93500000, 6.06), (95000000, 4.25), (99000000, 3.31), (105000000, 2.36) |
| T4 | (110000000, 1.89), (120000000, 1.42), (135000000, 1.26), (141000000, 0.0) |
| T5 | (0, 3.48), (2000000, 3.43), (4000000, 3.28), (6000000, 2.53) |
| T5 | (8000000, 2.29), (10000000, 2.09), (13000000, 1.89), (16000000, 1.69) |
| T5 | (20000000, 1.39), (29000000, 1.24), (40000000, 1.19), (45000000, 1.19) |
| T5 | (50000000, 0.99), (59500000, 0.89), (73000000, 0.0), (152000000, 0.0) |
| T5 | (154000000, 1.39), (167500000, 1.34), (168500000, 0.0) |
| T6 | (29500000, 0.0), (31000000, -3.15), (39500000, -1.86), (41000000, 3.43) |
| T6 | (49500000, 1.48), (51000000, 0.0), (69500000, 0.0), (71000000, -10.06) |
| T6 | (82500000, -7.35), (84500000, -2.17), (114500000, -1.48), (116000000, -4.39) |
| T6 | (125000000, -3.89), (127000000, 2.59), (130000000, 6.42), (141000000, 7.30) |
| T6 | (149500000, 3.89), (151000000, 0.0), (156500000, 3.83), (158000000, 0.0) |

**Pitch.** Use the time fields in [5.2.7](#527-maneuver-macros-eq-05-017-eq-05-019) and [EQ-05-019](#eq-05-019). T1 and T3 have no pitch pulses.

| Target | Type | Times (µs) | Change (deg) or leveling instruction |
|---|---|---|---|
| T2 | `PITCH-TRI` | 54800000, 58300000, 61800000 | -6.51 |
| T2 | `PITCH-TRI` | 95270000, 102770000, 110270000 | `level = true` |
| T4 | `PITCH-TRI` | 89600000, 91600000, 93600000 | 7.95 |
| T4 | `PITCH-TRI` | 134650000, 137400000, 140150000 | `level = true` |
| T5 | `PITCH-TRAP` | 131800000, 133000000, 138600000, 139800000 | 39.45 |
| T5 | `PITCH-TRI` | 142500000, 143800000, 153000000 | `level = true` |
| T6 | `PITCH-TRI` | 70300000, 71800000, 73300000 | -10.73 |
| T6 | `PITCH-TRI` | 81500000, 83000000, 84500000 | `level = true` |

### 5.3.6 Experimental `RECON-TEXT` rules (EQ-05-018)

`RECON-TEXT` uses the turn description to set the plateau and uses the figure trajectory to estimate the duration needed to keep its course change [A]. Apply the following changes **in order**, before writing the expanded target.

**1. Replace the peaked turns.** First build the entire `RECON-FIG` trajectory for the selected site and Earth model, starting at local time zero and ending at the full preset duration, even for a shortened target. Use this unchanged trajectory for every turn. Skip the second T6 turn.

For an original turn let $`t_e=t_{\rm off}^{\rm FIG}+\tau_f`$ include its fall. At $`t_{\rm on}`$ and $`t_e`$ query the original states and compute their local courses. Take $`d_\chi=\lvert\mathrm{wrap}(\chi_e-\chi_{\rm on})\rvert`$ by [EQ-04-011](04_coordinates_earth.md#eq-04-011).

Compute the mean speed $`\bar v`$ over that same interval. Sort and deduplicate zero, $`t_{\rm on}`$, $`t_e`$ and all original tangential knots strictly between zero and $`t_e`$. Start with the original $`v_0`$ and zero distance. For each successive piece of duration $`h`$ in seconds, evaluate its endpoint accelerations $`a,b`$ with [EQ-05-011](#eq-05-011). Integrate the quadratic speed in this order.

```text
if piece_start >= t_on:
    distance = distance + ((v*h + ((a*h)*h)/2) + (((b-a)*h)*h)/6)
v = v + ((a+b)/2)*h
```

After the last piece divide distance by $`\mathrm{sec}(t_e-t_{\rm on})`$. For the new plateau $`P`$ apply the run's [EQ-05-016](#eq-05-016) variant to $`n`$. At constant speed and zero path angle an unpeaked turn changes course by its signed acceleration area divided by speed [D]. Use $`\bar v`$ in this approximation.

<a id="eq-05-018"></a>
**EQ-05-018 New start of the fall** [D]

```math
x=\frac{d_\chi\bar v}{P}-\frac{\mathrm{sec}(\tau_f-\tau_r)}{2},
\qquad t_{\rm off}=t_{\rm on}+\mathrm{llround}(x\,10^6).
```

Use [`to_us`](00_document_guide.md#09-time-and-coordinate-conventions) for the duration $`x`$ in seconds. Keep onset and direction, add the rounded duration with checked addition and omit the peak.

**2. Change T4's initial speed** to 251 m/s. T6 keeps 426.65 m/s in both variants, although the [report](#531-what-the-source-specifies) gives 426 m/s [A] (ADR-0056).

**3. Shift late T5 inputs.** Shorten the straight interval toward the 30 s in the report [A] (ADR-0056). For every macro starting at or after 116,650,000 µs subtract 14,000,000 µs from **all** its time fields. This includes the third turn's recalculated off time and both pitch pulses. Shift each tangential knot at or after the same cutoff by the same amount. Keep the preset duration. Expand the resulting macros once with the modified inputs.

### 5.3.7 Acceptance criteria and recorded results (EQ-05-023)

For the six complete, flat `RECON-FIG` paths let $`M`$ be the preset duration in µs divided by 50,000 and $`t_m=50000m`$ µs. Compute acceleration norms in ENU. The acceleration comparison **excludes** the endpoint.

<a id="eq-05-023"></a>
**EQ-05-023 Peak acceleration and maneuver density** [D]

```math
A_{\max}=\max_{0\le m\lt M}\|\mathbf a(t_m)\|,\qquad
D_c=\frac{100\,\#\{0\le m\lt M:\|\mathbf a(t_m)\|>c\}}{M}.
```

$`D_c`$ is the percentage of samples above threshold $`c`$. Use 5 and 1 m/s².

For the horizontal comparison, **include** $`m=M`$. At each of the $`M+1`$ times convert ENU $`(x,y)`$ in meters to figure coordinates $`(X_B,Y_B)=(y/1000,-x/1000)`$ in km. Find the smallest squared Euclidean distance to any point in the target's [figure data](#533-figure-digitization). Sum in time order, divide by $`M+1`$ and take the square root. This root mean square (RMS) measures distance to the path without matching times.

[TV-TGT-008](#tv-tgt-008) and [TV-TGT-009](#tv-tgt-009) apply four acceptance criteria.

1. Duration equals the report's table 6.1 duration in integer µs.
2. $`A_{\max}`$ differs from the figure peak by at most 5% of that peak.
3. $`A_{\max}`$ differs from the table peak by at most 5% of the table value, except that T1 permits a difference down to −6%.
4. Horizontal RMS is at most 0.5 km.

All six paths [pass these criteria](../validation.md#target-trajectories). The two densities are regression checks against the reconstruction. Agreement with the report's densities is not an acceptance criterion.

The criteria apply only to `RECON-FIG`. With `RECON-TEXT` and `LATERAL`, horizontal RMS is 4.38 km for T4 and 3.76 km for T5, compared with at most 0.25 km for the other four [D]. These are the two paths for which [5.3.6](#536-experimental-recon-text-rules-eq-05-018) changes the initial speed or the straight interval to follow the text.

### 5.3.8 Differences from the source

**Maneuver density.** At the report's threshold of 5 m/s², all six reconstructed densities fall below [table 6.1](#531-what-the-source-specifies). For T1 through T6 they are 25.1%, 27.4%, 19.7%, 15.9%, 28.5% and 34.0%, respectively [D]. The largest gap is T5, at 28.5% compared with 70%. Lowering the threshold to 1 m/s² gives 26.3%, 31.9%, 33.9%, 42.2%, 60.0% and 57.7%, closer to the table in every case [D] (PRM-503).

**T1 peak.** The reconstructed peak of 29.398 m/s² is 0.7% below the figure peak of 29.6 m/s² and 5.2% below the table value of 31 m/s² [D]. [Criterion 3](#537-acceptance-criteria-and-recorded-results-eq-05-023) therefore allows −6% for T1.

**Initial elevation.** Four paths start below the report's 2° lower limit. With the flat preset, $`\mathrm{atan2}(h_0,\sqrt{x_0^2+y_0^2})`$ gives about 0.92°, 1.52°, 1.06° and 1.23° for T1, T3, T5 and T6, respectively [D]. Use [CH04 coverage](04_coordinates_earth.md#eq-04-038) for visibility.

### 5.3.9 Item summary

`target.preset` selects a row of the [initial-state table](#535-recon-fig-tables). Its mean RCS and duration supply missing `target.rcs_mean_m2` and `target.life_us` values. Section [5.9.1](#591-lifetime-eq-05-059) gives the lifetime limit.

**Record of MDL-TGT-BLAIR6-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | `RECON-FIG` (default) follows the plotted paths. `RECON-TEXT` (experimental) modifies turns, T4 speed and T5 timing. |
| Domain and errors | `E-CFG` with `CFG_ENUM` for a preset outside `T1` through `T6`, `CFG_REQUIRED` for a missing preset or `CFG_COMBINATION` for nonzero `site.face_azimuth_deg`. |
| Deviations | PRM-501 separates peaks and plateaus. PRM-502 relaxes the T1 lower peak bound. PRM-503 compares two density thresholds. PRM-504 distinguishes T4 speeds. PRM-505 shifts the late T5 sequence. PRM-506 supplies T5 speed and tangential controls. PRM-507 retains low initial elevations. PRM-508 fixes the figure frame and benchmark site height. PRM-509 supplies T3 altitude and the T6 pitch profile. |
| Code | [blair6.cpp](../../src/world/target/blair6.cpp), [resolver.cpp](../../src/world/scenario/resolver.cpp), [fill.cpp](../../src/core/config/fill.cpp) |
| Tests | [TV-TGT-007](#tv-tgt-007), [TV-TGT-008](#tv-tgt-008), [TV-TGT-009](#tv-tgt-009), [TV-TGT-035](#tv-tgt-035), [T1 envelope](#t1-envelope), [preset replay](#preset-replay), [text reconstruction](#text-reconstruction) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), sec. 4, figs. 4.1–4.6, table 6.1 and p. 7-1. |

<a id="mdl-tgt-airrand-v1"></a>
## 5.4 MDL-TGT-AIRRAND-v1: Random aircraft maneuvers

For an `AIRCRAFT-RANDOM` target or a member of a `RANDOM` group, this model supplies the horizontal acceleration to the [segment model](#mdl-tgt-airseg-v1). The generator can choose a sequence of turns, sample a correlated acceleration or prescribe an oscillation.

### 5.4.1 Common rules

An explicit random target takes its initial conditions from `target.segments`. The resolver rejects explicit `a_t`, `a_h`, `q` or `macros` for this kind. A group accepts `aircraft` settings only with `maneuver = "RANDOM"`.

All three generators set $`a_t=q=0`$, so the motion law keeps speed and flight-path angle constant. An explicit target that starts with a nonzero flight-path angle still changes altitude.

During resolution `MARKOV-CT` expands to `AIRCRAFT-SEGMENTS`. With `SINGER-LAT` or `WEAVE`, the resolved target retains its `AIRCRAFT-RANDOM` parameters for trajectory construction.

### 5.4.2 `MARKOV-CT` (EQ-05-024)

Each cycle begins with a straight wait of $`D_{\rm cv}`$ seconds. The turn duration $`D_{\rm ct}`$ runs from the start of the rise to the start of the fall. The next wait begins when the lateral acceleration returns to zero. The [joint checks](#510-domain-and-error-rules) limit duration and acceleration.

The upper magnitude $`a_{\max,i}`$ is the configured $`a_{\max}`$ except for a group member with a bound turn magnitude $`n_i`$. For that member use $`\min(a_{\max},a(n_i))`$ with [EQ-05-016](#eq-05-016). The [group check](#5112-aircraft-eq-05-063) covers every possible type before sampling.

<a id="eq-05-024"></a>
**EQ-05-024 One turn cycle** [A] to vary onset, duration, magnitude and direction independently

```math
\begin{aligned}
D_{\rm cv}&=(-\log(1-U_1))\mu_{\rm cv},\\
D_{\rm ct}&=D_{\min}+(D_{\max}-D_{\min})U_2,\\
a&=a_{\min}+(a_{\max,i}-a_{\min})U_3,\\
s&=\begin{cases}+1& U_4<0.5,\\-1& U_4\ge0.5.\end{cases}
\end{aligned}
```

The mean wait $`\mu_{\rm cv}`$ defaults to 30 s, using the intervals in [5.3.1](#531-what-the-source-specifies) as a mean so that the spacing of turns can vary [A]. Draw $`U_1`$ through $`U_4`$ every cycle, including the last, even for equal bounds. Use the natural logarithm for $`D_{\rm cv}`$. The sign $`s`$ selects a right (+1) or left (−1) turn with plateau magnitude $`a`$ in m/s².

1. Start the cursor $`t`$ at spawn. After the four draws, round $`D_{\rm cv}`$ to µs with `to_us` and add it to $`t`$ to obtain $`t_{\rm on}`$.
2. Stop if $`t_{\rm on}\ge t_f`$. Otherwise convert $`D_{\rm ct}`$ the same way and add it to $`t_{\rm on}`$ to obtain $`t_{\rm off}`$.
3. Append an unpeaked turn of sign $`s`$ and plateau $`a`$, subtracting spawn time from both absolute times. Set $`t=t_{\rm off}+\tau_f`$ and repeat from the draws. A turn may extend past stop. Conversion and additions are checked before using their results.

Expand the list by [EQ-05-017](#eq-05-017). Store the spawn-relative `segments.a_h` pairs with empty tangential, pitch and macro lists.

### 5.4.3 `SINGER-LAT` (experimental; EQ-05-025, EQ-05-026)

For correlated maneuvers, apply a first-order Gauss–Markov process ([Singer (1970)](C_references.md#singer1970estimating) [B]) to lateral acceleration. Its raw standard deviation is $`\sigma_m`$ in m/s² and correlation time $`\tau_m`$ in seconds. Let $`H=\mathrm{sec}(h)`$ for the fixed integration step and $`M_s=\lceil(t_f-t_{\rm sp})/h\rceil`$.

<a id="eq-05-025"></a>
**EQ-05-025 Raw acceleration and clipped channel** [D]

```math
\begin{aligned}
\phi&=\exp(-H/\tau_m),&B_m&=\sigma_m\sqrt{1-\phi\phi},\\
X_0&=\sigma_m\zeta_0,&X_n&=\phi X_{n-1}+B_m\zeta_n\quad(n\ge1),\\
a_h(nh)&=\mathrm{clamp}(X_n,-a_{\rm lat,max},a_{\rm lat,max}).
\end{aligned}
```

Compute $`\phi`$ and $`B_m`$ once. For $`n=0,\ldots,M_s`$ draw one standard normal $`\zeta_n`$ even when $`\sigma_m=0`$. Feed **the raw value** into the next step and put only the clipped copy at offset $`nh`$. Interpolate by [EQ-05-011](#eq-05-011). If the lifetime ends between knots, generate the knot beyond stop as well.

Clipping changes the marginal distribution. For $`\sigma_m>0`$ the probability of clipping a stationary raw draw is $`2(1-\Phi(a_{\rm lat,max}/\sigma_m))`$, where $`\Phi`$ is the standard normal cumulative distribution function [D]. For example, at a limit of three standard deviations this is about 0.27% per draw.

A fixed-axis acceleration would also change speed. To quantify that effect, let $`a_x`$ be an unclipped stationary process on one Cartesian axis. Integrating its covariance $`\sigma_m^2\exp(-\lvert t-u\rvert/\tau_m)`$ over the square $`[0,T]^2`$ gives the velocity variance after $`T`$ seconds.

<a id="eq-05-026"></a>
**EQ-05-026 Fixed-axis comparison** [D]

```math
\mathrm{Var}\left(\int_0^T a_x(t)\,dt\right)=
2\sigma_m^2\tau_m\left[T-\tau_m(1-e^{-T/\tau_m})\right].
```

For example, with $`\sigma_m=30`$ m/s² and $`\tau_m=20`$ s the standard deviation reaches about 1,215 m/s at 60 s ([TV-TGT-014](#tv-tgt-014)). PHAROS applies the acceleration perpendicular to velocity to preserve speed [A].

### 5.4.4 `WEAVE` (experimental; EQ-05-027)

To vary the turn rate without changing the speed command, a weave adds sinusoidal rightward acceleration over a specified window [A]. Convert `target.aircraft.weave.start_us` and `target.aircraft.weave.end_us` from spawn offsets to absolute times $`t_w`$ and $`t_w^{\rm end}`$. Activate a segment when $`t_w\le b_j`$ and $`b_{j+1}\le t_w^{\rm end}`$. Use RK4 for that segment.

<a id="eq-05-027"></a>
**EQ-05-027 Weave contribution and flat level course** [D]

```math
\begin{aligned}
u&=\mathrm{sec}(b_j-t_w)+\tau,\\
a_h^{\rm weave}&=(v A_w)\cos(\omega_w u+\theta_0),\\
\chi(t)&=\chi(t_w)+(A_w/\omega_w)
 [\sin(\omega_w u+\theta_0)-\sin\theta_0].
\end{aligned}
```

Here $`u`$ is time since weave onset in seconds, $`A_w`$ is the rate amplitude, $`\omega_w`$ the angular frequency and $`\theta_0`$ the initial phase. Compute $`v`$ from the state at each evaluation, including each RK4 stage. Positive acceleration is toward $`\mathbf e_h\times\mathbf u`$. The last line integrates [EQ-05-015](#eq-05-015) for level motion in a fixed flat frame [D].

The contribution is zero outside active segments and can jump at a window boundary. At an interior end the next segment supplies the answer. If the weave ends at stop, the last segment still supplies the endpoint acceleration, subject to the [short-step rule](#51a7-pseudocode). Queries after stop hold that result.

### 5.4.5 Parameters

The table gives the paths for explicit targets. For a random group, supply the selected variant's settings under `target_group.aircraft` ([CH10 10.3.7](10_scenarios.md#1037-target-group-schema)).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target.aircraft.markov.mean_straight_s` | $`\mu_{\rm cv}`$ | Mean straight wait | s | `float64` | 30.0 if `kind = AIRCRAFT-RANDOM`; otherwise none | [0.5, 3600] | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 4-1, 4-2 and 4-6 (30 s intervals) | [P] | `REFERENCE` |
| `target.aircraft.markov.turn_min_s` | $`D_{\min}`$ | Minimum turn duration | s | `float64` | 5.0 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | Rounded lower duration from [5.3.5](#535-recon-fig-tables), ADR-0057 | [A] | `REFERENCE` |
| `target.aircraft.markov.turn_max_s` | $`D_{\max}`$ | Maximum turn duration | s | `float64` | 20.0 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | Rounded upper duration from [5.3.5](#535-recon-fig-tables), ADR-0057 | [A] | `REFERENCE` |
| `target.aircraft.markov.accel_min_mps2` | $`a_{\min}`$ | Minimum turn magnitude | m/s² | `float64` | 19.6133 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 (T1) | [P] | `REFERENCE` |
| `target.aircraft.markov.accel_max_mps2` | $`a_{\max}`$ | Maximum turn magnitude | m/s² | `float64` | 68.64655 if `kind = AIRCRAFT-RANDOM`; otherwise none | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 (limit) | [P] | `REFERENCE` |
| `target.aircraft.singer.sigma_mps2` | $`\sigma_m`$ | Raw acceleration standard deviation | m/s² | `float64` | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = SINGER-LAT` | [0, inf) | [Cox and van Rossum (2025)](C_references.md#cox2025split), table I | [S] | `REFERENCE · experimental` |
| `target.aircraft.singer.tau_s` | $`\tau_m`$ | Acceleration correlation time | s | `float64` | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = SINGER-LAT` | [0.1, 600] | [Cox and van Rossum (2025)](C_references.md#cox2025split), table I | [S] | `REFERENCE · experimental` |
| `target.aircraft.weave.amp_radps` | $`A_w`$ | Rate amplitude | rad/s | `float64` | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE` | (0, inf) | [U.S. Naval Research Laboratory (n.d.)](C_references.md#nrl-tcl), weave model | [P] | `REFERENCE · experimental` |
| `target.aircraft.weave.freq_radps` | $`\omega_w`$ | Angular frequency | rad/s | `float64` | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE` | (0, inf) | [U.S. Naval Research Laboratory (n.d.)](C_references.md#nrl-tcl), weave model | [P] | `REFERENCE · experimental` |
| `target.aircraft.weave.phase_rad` | $`\theta_0`$ | Initial phase | rad | `float64` | 0.0 if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE`; otherwise none | [-3.141592653589793, 3.141592653589793] | [U.S. Naval Research Laboratory (n.d.)](C_references.md#nrl-tcl), weave model | [P] | `REFERENCE · experimental` |
| `target.aircraft.weave.start_us` | — | Weave start offset | µs | `int64` | 0 if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE`; otherwise none | [0, inf) | Start at spawn unless delayed | [A] | `SCENARIO · experimental` |
| `target.aircraft.weave.end_us` | — | Weave end offset | µs | `int64` | None; required if `kind = AIRCRAFT-RANDOM` and `MDL-TGT-AIRRAND-v1 = WEAVE` | (0, inf) | — | — | `SCENARIO · experimental` |

### 5.4.6 Model summary

**Record of MDL-TGT-AIRRAND-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | `MARKOV-CT` (default) alternates waits and turns. `SINGER-LAT` (experimental) interpolates random samples. `WEAVE` (experimental) evaluates a periodic command. |
| Domain and errors | [Joint and initial speed checks](#510-domain-and-error-rules) give `E-CFG` (`CFG_CROSS_KEY` or `SCN_GEN_PARAM`). A generated time overflow gives `E-RES`, `TIME_OVERFLOW`. |
| Random draws | `TRAJECTORY` key `(master, run, 2, TargetId, 0)`. Four uniforms per turn cycle, two per Singer normal, none for a weave. |
| Code | [aircraft_rand.cpp](../../src/world/target/aircraft_rand.cpp), [aircraft_seg.cpp](../../src/world/target/aircraft_seg.cpp), [generator.cpp](../../src/world/scenario/generator.cpp) |
| Tests | [TV-TGT-002](#tv-tgt-002), [TV-TGT-011](#tv-tgt-011), [TV-TGT-012](#tv-tgt-012), [TV-TGT-013](#tv-tgt-013), [TV-TGT-014](#tv-tgt-014), [Singer clipping](#singer-clipping), [weave window](#weave-window) |
| Sources | [Singer (1970)](C_references.md#singer1970estimating) [B] for the process. [U.S. Naval Research Laboratory (n.d.)](C_references.md#nrl-tcl) for the weave model. |

<a id="mdl-tgt-rcsmean-v1"></a>
## 5.7 MDL-TGT-RCSMEAN-v1: Mean RCS

The sensor uses mean RCS for the mean signal-to-noise ratio (SNR) in [EQ-06-007](06_radar_sensor_model.md#eq-06-007) and sampled RCS for echo amplitude in [EQ-06-009](06_radar_sensor_model.md#eq-06-009).

### 5.7.1 `DECLARED`

The resolved `rcs_mean_m2` is constant over time and viewing direction. Supply it for explicit segments, arcs and random targets. A benchmark preset supplies a [default](#535-recon-fig-tables), while a [group](#5112-aircraft-eq-05-063) supplies a common value or samples a type.

At a target's [first qualifying dwell](#mdl-tgt-rcscorr-v1), read its mean RCS at look start $`t_s`$ (`DwellCommand.look_start_us`). Use that reference area for the entire look, even though the sensor checks position anew at each dwell start [A] (ADR-9012). The mean also enters the contribution power test for `W-SAMEBIN` in [CH06 6.6a](06_radar_sensor_model.md#mdl-rad-multitgt-v1).

### 5.7.3 Parameters

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target.rcs_mean_m2` | $`\bar\sigma`$ | Declared mean RCS | m² | `float64` | None; required if `kind = AIRCRAFT-SEGMENTS` or `kind = AIRCRAFT-RANDOM` or `kind = AIRCRAFT-ARC` | [1e-6, 1e4] | [Blair and Watson (1996)](C_references.md#blair1996tr), sec. 4 for preset values. Positive range to keep a nonzero reference return | [P] + [A] | `SCENARIO` |

### 5.7.4 Model summary

**Record of MDL-TGT-RCSMEAN-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | `DECLARED` (default, fixed) [P] |
| Domain and errors | A scenario value outside the [allowed range](#573-parameters) or a negative resolved mean gives `E-CFG`, `CFG_RANGE`. |
| Code | [rcs_mean.cpp](../../src/world/target/rcs_mean.cpp), [target_sim.cpp](../../src/world/target/target_sim.cpp), [radar_sensor.cpp](../../src/world/radar/radar_sensor.cpp) |
| Tests | [TST-TGT-020](#test-mean-rcs), [TV-TGT-028](#tv-tgt-028) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), sec. 4 and p. 7-1. |

## 5.8 RCS fluctuation and correlation

Two choices determine which RCS sample goes into a dwell. The fluctuation model specifies the distribution and sharing **within** a look. The correlation model specifies how samples in **different** looks are related.

<a id="mdl-tgt-rcsfluct-v1"></a>
### 5.8.1 MDL-TGT-RCSFLUCT-v1: RCS fluctuation distribution

For each dwell, the fluctuation model turns the mean RCS into a sampled area. The [Swerling (1960)](C_references.md#swerling1960probability) cases [B] distinguish one common value for a scan from fresh values for individual pulses. PHAROS treats one look as the scan and one dwell as the pulse interval [A].

For a fluctuating target let $`K`$ be the gamma shape, equal to half the chi-square degrees of freedom.

<a id="eq-05-050"></a>
**EQ-05-050 Marginal distribution for a positive mean** [D]

```math
G\sim\mathrm{Gamma}(K,1),\qquad
\sigma=\frac{\bar\sigma G}{K},\qquad
\frac{\sigma}{\bar\sigma}\sim\frac{\chi^2_{2K}}{2K}.
```

The second gamma parameter is scale. The sample has mean $`\bar\sigma`$ and variance $`\bar\sigma^2/K`$ [D]. In a scan case use one $`\sigma`$ across the look. In a pulse case use independent unit-scale gamma variables $`G_i`$ in dwell order.

<a id="eq-05-051"></a>
**EQ-05-051 RCS in dwell $`i`$** [A] to specify sharing within a look (PRM-516)

```math
K=\begin{cases}
1 & \text{SW1, SW2},\\
2 & \text{SW3, SW4},
\end{cases}
\qquad
\sigma_i=\begin{cases}
\bar\sigma & \text{SW0},\\
\sigma & \text{SW1, SW3},\\
(\bar\sigma G_i)/K & \text{SW2, SW4}.
\end{cases}
```

For `SW3`, write $`s\ge0`$ for an area in m². The benchmark gives its probability density $`f`$ and cumulative distribution function $`F`$.

<a id="eq-05-052"></a>
**EQ-05-052 Swerling 3 density and cumulative probability, [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.9) and (2.10)** [P]

```math
f(s)=\frac{4s}{\bar\sigma^2}\exp(-2s/\bar\sigma),\qquad
F(s)=1-(1+2s/\bar\sigma)\exp(-2s/\bar\sigma).
```

The independent sampler generates the gamma variable directly. Source eq. (2.11) uses inverse transformation.

**Record of MDL-TGT-RCSFLUCT-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | `SW3` (default) and `SW1` share a sample. `SW4` and `SW2` resample per dwell. `SW0` is constant. [EQ-05-051](#eq-05-051) gives the shapes. |
| Domain and errors | A zero sample gives zero signal. The [scenario input](#573-parameters) requires a positive mean. |
| Random draws | The [correlation rule](#mdl-tgt-rcscorr-v1) supplies the variates. |
| Deviations | PRM-516 specifies the sharing interval for a multi-dwell look. |
| Code | [rcs_fluct.cpp](../../src/world/target/rcs_fluct.cpp) |
| Tests | [TV-TGT-028](#tv-tgt-028), [TV-TGT-029](#tv-tgt-029) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-3–2-4 and p. 4-1 (benchmark case). |

<a id="mdl-tgt-rcscorr-v1"></a>
### 5.8.2 MDL-TGT-RCSCORR-v1: Correlation between looks and random-stream keys

The correlation model determines which sample a look receives. For fluctuating targets, the default `INDEPENDENT` gives a fresh draw each time a look illuminates the target. The experimental `OU-GRID` correlates looks by their start times.

**Which looks count.** An *illumination* is a look in which the target qualifies in at least one dwell. Only `INIT`, `CONFIRM` and `TRACK` jobs reach the sensor, so `SEARCH` never counts. At each [dwell start](06_radar_sensor_model.md#eq-06-013), visit target IDs in ascending order. A target qualifies if it passes these tests in order.

1. The target is alive at that dwell start.
2. Its ENU position passes [coverage](04_coordinates_earth.md#eq-04-038) for the dwell waveform.
3. It passes the [range-gate test](06_radar_sensor_model.md#mdl-rad-range-v1) for the dwell command and receives a bin number.

A neighbor in a sidelobe can therefore qualify even when the look is intended for another track. Each qualifying target contributes under [`SUPERPOSE-ALL`](06_radar_sensor_model.md#mdl-rad-multitgt-v1), regardless of echo power or detection outcome.

**Illumination counter.** Start a separate unsigned 32-bit counter $`\ell`$ at zero for each target. It wraps modulo $`2^{32}`$. On the first qualifying dwell, use its current value and the [look-start mean](#571-declared) to generate all $`k`$ RCS samples once. Dwell $`i`$ uses sample $`i`$ if it qualifies, even when earlier samples went unused [A] (ADR-9012). Each contribution's truth row records $`\ell`$.

At `LOOK_END`, after forming detections, increment the counter once for each target that qualified ([REQ-RAD-030](06_radar_sensor_model.md#req-rad-030)). This rule applies under either correlation model, including for a constant return.

**Independent draws.** [Van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), p. 190 [P], assume decorrelation by frequency changes between looks. Under `INDEPENDENT` even an immediate revisit starts a new stream for a fluctuating target.

With the same seed and run index, the same numbered illumination of a target uses the same stream under every policy. The look can occur at a different time or serve a different track because neither enters the key.

<a id="eq-05-053"></a>
**EQ-05-053 Independent RCS stream** [A] to pair draws by illumination

```math
\mathrm{RNG}(\mathrm{master},\mathrm{run},3,\mathrm{TargetId},\ell).
```

Use the INF-RNG-v1 `gamma(K)` sampler. It uses rejection sampling with `1 - uniform01()` for the acceptance draw. The draw count can therefore vary. Multiply the mean by each gamma draw **before** dividing by $`K`$.

For example, suppose target 5 first qualifies in dwell 1 of a three-dwell look, after two previous illuminations. Use `(master, run, 3, 5, 2)`. With `SW4` generate three gamma values and use the second for dwell 1. With `SW3` use the first value for every qualifying dwell. In either case the next illumination uses index 3.

**Correlated cells.** For `SW1` and `SW3`, `OU-GRID` samples a stationary complex Ornstein–Uhlenbeck process on a fixed grid for each target. Looks starting in the same cell share the same fluctuation. The first dwell sets the cell for the entire look, even if a later dwell crosses a boundary.

<a id="eq-05-057"></a>
**EQ-05-057 Cell containing the first dwell start** [A] to share a single cell across the look

```math
n=\max\left(0,\left\lfloor\frac{t_s-t_{\rm sp}}{h_c}\right\rfloor\right).
```

Use integer µs for look start $`t_s`$, spawn $`t_{\rm sp}`$ and cell spacing $`h_c`$. A look starting before spawn can qualify in a later dwell. In that case use cell zero and the mean at spawn.

Set $`H_c=\mathrm{sec}(h_c)`$ and let $`\tau_c`$ be the target's power correlation time in seconds. For each cell $`n`$, open `RNG(master, run, 3, TargetId, n)`. In increasing order $`j=1,\ldots,K`$ draw $`w_{j,n}`$ with `complex_normal()`. It draws the real normal first, then the imaginary normal, and multiplies each by the stored binary64 constant `INV_SQRT2` for $`1/\sqrt 2`$ (`0x1.6a09e667f3bcdp-1`).

<a id="eq-05-054"></a>
**EQ-05-054 Complex recurrence** [A] to preserve the gamma marginal while correlating successive looks

```math
\begin{aligned}
a&=\exp(-H_c/(2\tau_c)),\qquad B_c=\sqrt{1-aa},\\
z_{j,0}&=w_{j,0},\\
z_{j,n+1}&=a z_{j,n}+B_c w_{j,n+1}.
\end{aligned}
```

Compute $`a,B_c`$ once for the target. Apply the recurrence separately to real and imaginary components.

<a id="eq-05-055"></a>
**EQ-05-055 Power sample in a cell** [D]

```math
\sigma_n=(\bar\sigma/K)\sum_{j=1}^K
 \left((\Re z_{j,n})^2+(\Im z_{j,n})^2\right).
```

Divide the mean by $`K`$ first. Sum from zero in increasing $`j`$, adding each pair of squares before accumulating. Multiply the finished sum by the scale.

Advance from cell zero without skipping cells. PHAROS keeps the latest state and a checkpoint every 4,096 cells. To recover an earlier cell, replay from the checkpoint at or before it with the same keys. This reproduces the same bits.

<a id="eq-05-056"></a>
**EQ-05-056 Marginal law and power correlation** [D]

```math
\sigma_n\sim(\bar\sigma/K)\,\mathrm{Gamma}(K,1),\qquad
\mathrm{corr}(\sigma_n,\sigma_m)=\exp(-\lvert n-m\rvert H_c/\tau_c).
```

Each $`z`$ remains circular complex Gaussian with mean power one because $`a^2+B_c^2=1`$. Its squared magnitude is unit exponential. Summing $`K`$ independent squared magnitudes yields the gamma law. For two cells, the covariance of the squared magnitudes equals the squared magnitude of the complex correlation, $`a^{2\lvert n-m\rvert}`$, giving [EQ-05-056](#eq-05-056).

[Van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), p. 187, eq. (6), use an amplitude correlation time $`\vartheta`$ [P]. Squaring the exponential correlation gives the conversion to PHAROS units.

<a id="eq-05-058"></a>
**EQ-05-058 Power correlation time from amplitude correlation time** [D]

```math
\tau_c=\vartheta/2 .
```

For example, their 0.5 s amplitude time scale (p. 193) corresponds to 0.25 s for power [D]. For a given target, the correlation depends only on the number of cells between look starts.

**Exceptions.** Pulse cases `SW2` and `SW4` require `INDEPENDENT`. `SW0` copies the mean into every dwell and consumes no RCS draws.

### 5.8.3 Parameters

With `OU-GRID`, supply a power correlation time for every resolved target, including `SW0`.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target.rcs.tau_c_s` | $`\tau_c`$ | Power correlation time | s | `float64` | None; required if `MDL-TGT-RCSCORR-v1 = OU-GRID` | [0.25, 1000] | [Van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), eq. (6) and p. 193, with [EQ-05-058](#eq-05-058) | [P] | `REFERENCE · experimental` |

The cell spacing is an internal constant with no configuration key.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target_model.rcs.ou_step_us` | $`h_c`$ | Cell spacing | µs | `int64` | 10000 | — | Fixed cells to share samples at nearby times, ADR-0032 | [A] | `INTERNAL` |

### 5.8.4 Model summary

**Record of MDL-TGT-RCSCORR-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | `INDEPENDENT` (default) decorrelates looks. `OU-GRID` (experimental) correlates the amplitudes by elapsed time. |
| Domain and errors | `E-CFG` for incompatible variants (`CFG_COMBINATION`) or missing time constant (`CFG_REQUIRED`). |
| Random draws | For fluctuating targets [EQ-05-053](#eq-05-053) uses one gamma per scan-type look or $`k`$ per pulse-type look. [EQ-05-054](#eq-05-054) uses $`K`$ complex normals ($`4K`$ uniforms) per generated cell. |
| Code | [rcs_fluct.cpp](../../src/world/target/rcs_fluct.cpp), [radar_sensor.cpp](../../src/world/radar/radar_sensor.cpp), [stream.cpp](../../src/core/rng/stream.cpp) |
| Tests | [TV-TGT-028](#tv-tgt-028), [TV-TGT-030](#tv-tgt-030), [TV-TGT-031](#tv-tgt-031), [OU exceptions](#ou-exceptions) |
| Sources | [Van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), pp. 187, 190 and 193. |

## 5.9 Target lifetime and cues

### 5.9.1 Lifetime (EQ-05-059)

An explicit target spawns at `target.spawn_us` (default 0). The spawn time, or the upper endpoint of a group's spawn interval, must precede `run.end_us` (`E-CFG`, `SCN_SPAWN_TIME`). A declared `life_us` is a duration in $`(0,2251799813685247]`$ µs. You can shorten the [preset duration](#535-recon-fig-tables). A longer duration gives `E-CFG`, `CFG_RANGE`.

<a id="eq-05-059"></a>
**EQ-05-059 Stop time** [D]

```math
t_f =
\begin{cases}
\min(t_{\rm sp}+L,T_{\rm end}) & L\ \text{specified},\\
T_{\rm end} & \text{otherwise}.
\end{cases}
```

Here $`L`$ is the resolved duration and $`T_{\rm end}`$ is scenario end, both in µs.

At `TRUTH_SPAWN`, queue `TRUTH_END` with reason `DECLARED_END` only for $`t_f<T_{\rm end}`$. At equality `SCENARIO_END` handles termination so the target ends once [A] (ADR-0051).

<a id="mdl-tgt-cue-v1"></a>
### 5.9.2 MDL-TGT-CUE-v1: Cue generation (EQ-05-060 – EQ-05-062)

A cue is the first position report of a target and the only report that can start a track on it. The model determines when the report arrives and what it contains.

- **When.** The first 50 ms grid time at which the target is alive, in coverage and within its cue range.
- **What.** Slant range rounded to a range bin, with bearing and elevation perturbed within one search cell.

For a fixed scenario, seed and run index, every policy gets the same opportunity to start a track because neither the cue time nor the pointing errors depend on the schedule [A] (ADR-0033). [Blair and Watson (1996)](C_references.md#blair1996tr), p. 5-1 [P], likewise give the first measurement as range and search beam pointing without monopulse correction.

**Resolve the range threshold.** With `target.cue_range_rule` set to `DECLARED`, use `target.cue_range_m` as $`R_{\rm cue}`$. The default `PD-LEVEL` derives the range from the requested detection probability $`p_*`$ for one dwell at the target's mean RCS, ignoring antenna pattern loss [A] (ADR-1008).

Use `radar.waveform.id` minus one to index the [search waveform](06_radar_sensor_model.md#mdl-rad-waveform-v1) arrays `radar.waveform.tau_e_s` and `radar.waveform.dr_m`. They give the full pulse duration $`\tau_e`$ in seconds and bin spacing $`\Delta r`$ in meters. For `PD-LEVEL`, apply these three steps ([CH10 10.3.8](10_scenarios.md#1038-cue-range-rule-pd-level-eq-10-013)).

1. **Detection probability.** Set $`\eta=-\ln P_{fa}`$ using the false-alarm probability `radar_control.pfa_lin`. Let $`P(S)`$ be the one-dwell detection probability at linear mean SNR $`S`$. It equals $`P_1`$ of [EQ-06-066](06_radar_sensor_model.md#eq-06-066) for `SW1` and `SW2`, $`P_3`$ of that equation for `SW3` and `SW4`, and [EQ-06-064](06_radar_sensor_model.md#eq-06-064) with one dwell and $`\bar X=S`$ for `SW0`. Evaluate it with the numerical method in the model record below.
2. **Required SNR.** Use bisection to find the smallest $`x`$ in dB for which $`P(10^{x/10})\ge p_*`$. Start at $`l=-30`$ and $`u=80`$ dB. The probability must be below $`p_*`$ at $`l`$ and at least $`p_*`$ at $`u`$. Evaluate at $`x=l+0.5(u-l)`$. If the probability reaches $`p_*`$, replace $`u`$ by $`x`$. Otherwise replace $`l`$ by $`x`$. Stop when $`u-l\le10^{-9}`$ dB or after 200 halvings. The required linear SNR is $`S_{\rm req}=10^{u/10}`$.
3. **Range.** With the linear [link constant](06_radar_sensor_model.md#mdl-rad-link-v1) $`\Omega_0`$, form the echo strength $`Q=(\Omega_0\tau_e)\bar\sigma`$ and the range $`r_4=(Q/S_{\rm req})^{0.25}`$. Apply [sensitivity time control](06_radar_sensor_model.md#eq-06-002) (STC) with range $`R_{stc}`$ (`radar.stc.range_m`) and exponent $`e`$ (`radar.stc.exponent`) to obtain the raw range $`R_*`$ in meters (EQ-10-013).

```math
R_* =
\begin{cases}
 r_4 & r_4\ge R_{stc},\\
 Q/(S_{\rm req}((R_{stc}R_{stc})R_{stc})) & r_4\lt R_{stc},\ e=3,\\
 (Q/(S_{\rm req}R_{stc}^e))^{1/(4-e)} & r_4\lt R_{stc},\ e<4,\ e\ne3,\\
 0 & r_4\lt R_{stc},\ e\ge4 .
\end{cases}
```

Compute $`R_{stc}^e`$ by left-to-right multiplication, using 1 at $`e=0`$, and use `pow` for fractional powers. Clamp $`R_*`$ to $`[1000,200000]`$ m to obtain $`R_{\rm cue}`$. A change gives `W-CUECLAMP` (`SCN_CUECLAMP`). Save the original rule and level in `origin.cue_range_rule` and `origin.cue_pd`, remove `cue_pd` and write the result as `DECLARED` with `cue_range_m`.

For example, with `SW3`, $`P_{fa}=10^{-6}`$ and $`p_*=0.9`$, 37 halvings give 17.296 dB, or $`S_{\rm req}\approx53.653`$. With the `PUBLISHED` link constant, waveform 8, a mean RCS of 1 m² and a 30 km STC range, $`r_4\approx100.097`$ km exceeds the STC range and becomes the cue range [D].

**Find the first report.** Starting at the first multiple of 50,000 µs at or after spawn, test [coverage](04_coordinates_earth.md#eq-04-038) $`C`$ with the search pulse and zero margin. Only if coverage passes, compare the **unrounded** slant range with the cue range.

<a id="eq-05-060"></a>
**EQ-05-060 Cue time** [A] to align search opportunities with evaluation ticks (ADR-0033)

```math
t_{\rm cue}=\min\{t=50000m:\ m\in\mathbb Z_{\ge0},\quad
t_{\rm sp}\le t\lt t_f,\ C(\mathbf p(t);\tau_e,0),\ R(t)\le R_{\rm cue}\}.
```

Here $`m`$ is the nonnegative tick index, $`\mathbf p(t)`$ is site ENU truth and $`R(t)`$ is its range from the site.

For example, a target spawning at 75,000 µs and stopping at 150,000 µs has just one opportunity, at 100,000 µs [D].

If no time qualifies, the scenario preview records $`-1`$ and resolution issues `W-NOCUE` (`SCN_NOCUE`) once. The target supplies no cue and consumes no cue draws.

**Generate the report.** At $`t_{\rm cue}`$ obtain true range $`R`$, bearing $`B`$ and elevation $`E`$. The search cell is centered on the true angles. Fix its widths $`s_b,s_e`$ in radians. `BEAMWIDTH` uses the [one-way 3 dB widths](06_radar_sensor_model.md#eq-06-027) at $`\lvert B\rvert`$ and $`\lvert E-e_b\rvert`$, where $`e_b`$ is face tilt [A] (ADR-0033). `DECLARED` sets both widths to $`s_{\rm dec}`$.

On each attempt draw two uniforms from the same cue stream in order, $`u_1`$ for bearing and $`u_2`$ for elevation. Form all three candidate coordinates before testing either angle.

<a id="eq-05-061"></a>
**EQ-05-061 Reported range** [A] to place the report at a search range bin (ADR-0033)

```math
r_{\rm cue}=\Delta r\,\mathrm{llround}(R/\Delta r).
```

Round to the nearest integer with ties away from zero. Convert the integer to binary64 before multiplying.

<a id="eq-05-062"></a>
**EQ-05-062 Candidate pointing** [A] to sample uniformly within the search cell (ADR-0033)

```math
B'=B+s_b(u_1-0.5),\qquad E'=E+s_e(u_2-0.5).
```

1. Apply the [angular test](04_coordinates_earth.md#eq-04-036) to $`B',E'`$. If it passes, convert $`(r_{\rm cue},B',E')`$ to [ENU](04_coordinates_earth.md#eq-04-010) and test [line of sight](04_coordinates_earth.md#eq-04-030). Use the **rounded** range here. Neither the receive window nor $`R_{\rm cue}`$ is tested again.
2. Accept the first pair passing both tests. On rejection draw a fresh pair from the same stream, keeping the widths fixed.
3. Attempt 64 can succeed. After 64 rejections keep $`r_{\rm cue}`$ and substitute both true angles $`B,E`$ without another visibility check.

For example, take a target on the face normal at 60,000 m with waveform 8 and `BEAMWIDTH` spacing. Since $`60{,}000/90\approx666.67`$, the report uses bin 667 and range 60,030 m. The one-way width is about 2.224° on each axis, so each candidate angle has a uniform error within ±1.112°. A draw of $`u_1=0.25`$ shifts the bearing by −0.556° [D].

**Deliver the cue.** The [`Cue`](../../src/core/messages.hpp) carries `cue_id`, `t_us`, `range_m`, `bearing_rad`, `elevation_rad`, `search_waveform` and the declared track `class_id`. At spawn, after queuing any end event, queue `CUE` at $`t_{\rm cue}`$ (processing class 5). Process ties in ascending `TargetId` order. Number cues from zero in processing order, assigning `cue_id` to the dispatch copy.

Record the event and give the evaluator the association between `TargetId` and `cue_id`. Track management receives the cue and time without `TargetId`. For the initial fix, the tracker evaluates spacing at the **reported** angles and uses the nominal diagonal variances $`(\Delta r)^2/12,s_b^2/12,s_e^2/12`$ ([CH07 EQ-07-004](07_tracker_track_management.md#eq-07-004)).

Selecting `DECLARED` for **angular spacing** marks the run with both [`REFERENCE_CHANGED` and `EXPERIMENTAL_VARIANT`](00_document_guide.md#07-parameter-tables).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target.cue_range_rule` | — | Range threshold rule | — | `enum{DECLARED, PD-LEVEL}` | PD-LEVEL | — | [CH10 10.3.8](10_scenarios.md#1038-cue-range-rule-pd-level-eq-10-013) | — | `SCENARIO` |
| `target.cue_pd` | $`p_*`$ | Single-dwell probability for the threshold | — | `float64` | 0.9 if `cue_range_rule = PD-LEVEL`; otherwise none | [0.5, 0.999] | [CH10 10.3.8](10_scenarios.md#1038-cue-range-rule-pd-level-eq-10-013) | — | `REFERENCE` |
| `target.cue_range_m` | $`R_{\rm cue}`$ | Resolved search threshold | m | `float64` | None; required if `cue_range_rule = DECLARED` | [1000, 200000] | Scenario | — | `SCENARIO` |
| `cue.beam_spacing_mode` | — | Angular cell width rule | — | `enum{BEAMWIDTH, DECLARED}` | BEAMWIDTH | — | Match the search beam, ADR-0033 | [A] | `REFERENCE` |
| `cue.beam_spacing_rad` | $`s_{\rm dec}`$ | Common declared width | rad | `float64` | None; required if `cue.beam_spacing_mode = DECLARED` | [1e-4, 0.2] | Scenario | — | `REFERENCE · experimental` |

**Record of MDL-TGT-CUE-v1** ([registry](../../registry/tgt.toml))

| Field | Specification |
|---|---|
| Variants | `SEARCH-FIRST` (default) supplies at most one first report per target. |
| Domain and errors | `E-CFG` for a missing declared range (`CFG_REQUIRED`), a range supplied with `PD-LEVEL` (`SCN_TARGET_FIELD`) or either error in a group (`SCN_GEN_PARAM`). A failed probability evaluation or invalid bracket aborts with `E-RES`, `INTERNAL`. |
| Random draws | `(master, run, 9, TargetId, 0)`, two uniforms per attempt. |
| Numerical method | For the probabilities in [EQ-06-064](06_radar_sensor_model.md#eq-06-064) and [EQ-06-066](06_radar_sensor_model.md#eq-06-066), `pd_nci` uses the N5 mixture series ([CH03 3.10.5](03_execution_semantics.md#3105-n5-pd-mixture-series-detection-probability)). For `SW0` it returns 1 directly if $`S>700`$. Reuse the bisection result for a given $`p_*`$ within the run. |
| Deviations | PRM-517 omits probabilistic search detection, delay and false-alarm cues. |
| Code | [cue_level.cpp](../../src/world/scenario/cue_level.cpp), [pd_series.cpp](../../src/core/num/pd_series.cpp), [s3_checks.cpp](../../src/world/scenario/s3_checks.cpp), [cue.cpp](../../src/world/target/cue.cpp), [target_sim.cpp](../../src/world/target/target_sim.cpp), [run_context.cpp](../../src/app/run_context.cpp) |
| Tests | [TV-TGT-032](#tv-tgt-032), [TV-SCN-008](#tv-scn-008), [cue boundaries](#cue-boundaries), [member warnings](#member-warnings) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 5-1. |

## 5.10 Domain and error rules

First check each key against the [schema](../../schemas/config.schema.toml). Then check the relations below. A failed joint check gives `E-CFG`, `CFG_CROSS_KEY`. The last three rows apply to the `aircraft` settings of both explicit targets and groups.

| Input | Required relation |
|---|---|
| Explicit `AIRCRAFT-SEGMENTS`, `AIRCRAFT-RANDOM` or `AIRCRAFT-ARC` | Initial speed at least 50 m/s. For segments and random targets, $`\sqrt{x_0^2+y_0^2}\le200000`$ m. For an arc, $`r_0>\lvert h_0-h_s\rvert`$ with initial slant range $`r_0`$, altitude $`h_0`$ and site height $`h_s`$. See also the [sphere check during arc expansion](#eq-05-063). |
| `MARKOV-CT` | Minimum duration at least the rise time in seconds and at most the maximum duration. Positive minimum acceleration at most the maximum, which cannot exceed the lateral limit. |
| `SINGER-LAT` | Standard deviation between zero and the lateral limit inclusive, positive time constant. |
| `WEAVE` | End strictly after start. Positive frequency $`\omega_w`$ and amplitude $`0<A_w<\omega_w(\pi/2)`$. |

During scenario resolution, a weave also requires $`A_w v_0\le a_{\rm lat,max}`$ (`E-CFG`, `SCN_GEN_PARAM`). For a group use each member's sampled speed. [Section 5.11.2](#5112-aircraft-eq-05-063) gives the other group checks. An unknown track class gives `E-CFG`, `SCN_TRACK_CLASS`.

An explicit target has two independent coverage checks.

1. Test [coverage](04_coordinates_earth.md#eq-04-038) at the actual spawn time, even off the grid. Failure gives `E-CFG`, `SCN_SPAWN_COVERAGE`, or `W-SPAWNOUT` if `spawn_outside_ok` is true.
2. Unless the target has `GROUP` origin, require at least one covered sample on the absolute 50,000 µs grid during its lifetime (`E-CFG`, `SCN_NEVER_COVERED`). This check can fail even when spawn passes. Cue range does not enter either check.

The scenario grid uses the [cue time grid](#eq-05-060) and coverage settings. For a sample below 1 m in range it keeps the computed range and records both angles as zero.

For checks along the trajectory, see [altitude](#51a4-altitude-check), [speed and flight-path angle](#523-motion-law-eq-05-009-eq-05-015) and [class limits](#eq-05-021). The model records give the [mean RCS](#574-model-summary) and [cue range](#mdl-tgt-cue-v1) errors.

## 5.11 Target-population sampling

A `[[target_group]]` describes many aircraft by a count and intervals for spawn time, initial range, bearing, altitude, speed and course offset. Before the run, PHAROS samples each member, checks it and writes it as an ordinary target. By default, it redraws a placement that starts outside coverage or comes too close to an earlier target.

A scenario can hold at most 65,534 groups (`E-CFG`, `SCN_TARGET_ID`). Process explicit targets first, then groups in file order. Number groups $`g`$ and members $`m`$ from zero. Generate members in increasing order for $`0\le m<\mathrm{count}`$. Assign ID $`(g+1)65536+m`$ (EQ-10-006) and append a hyphen and the decimal member number to the group name.

Reject a repeated group name before generating that group. Check each member name against target names immediately after drawing its spawn time. Either name conflict gives `E-CFG`, `SCN_TARGET_NAME`.

### 5.11.1 Random-stream rules

Give each active parameter number $`j`$ its own stream `RNG(master, run, 1, TargetId, j)` so redrawing one parameter leaves the other streams in place [A] (ADR-1002). Take one uniform from each in the following order, even for a zero-width interval.

| $`j`$ | Draw | Input to the draw |
|---|---|---|
| 0 | Spawn time (µs) | `spawn_us` |
| 1 | Slant range $`r_0`$ (m) | `slant_range_m` |
| 2 | Bearing $`B_{0,\rm deg}`$ (degrees) | Symmetric about zero with half-width `bearing_max_deg` |
| 3 | Altitude $`h_0`$ (m) | `alt_m` |
| 4 | Speed $`v_0`$ (m/s) | `speed_mps` |
| 5 | Course offset $`\delta\chi`$ (degrees) | Symmetric about zero with half-width `course_spread_deg` |
| 6 | Zero-based type index $`i`$ | Only with `rcs_set_m2`, including a one-element set |
| 7 | Reserved | No draw |

For endpoints $`l,u`$ and uniform $`U`$, compute $`l+(u-l)U`$. For spawn time first convert both endpoints to binary64 and apply `llround` to the result. For $`N`$ types take $`\min(\lfloor UN\rfloor,N-1)`$. Every redraw consumes the next uniform of the same stream.

### 5.11.2 Aircraft (EQ-05-063)

**Check the input.** For spawn, slant range, altitude and speed, use two endpoints in nondecreasing order. The subscripts “lo” and “hi” denote the lower and upper endpoints. Require $`r_{\rm lo}>\max(h_{\rm hi}-h_s,h_s-h_{\rm lo})`$ so every sampled altitude admits a ground point. After defaults, require exactly one fixed mean RCS or one nonempty RCS set. Invalid group parameters give `E-CFG`, `SCN_GEN_PARAM`.

A set holds 1 to 64 mean areas. If present, `turn_g_set` requires an RCS set of the same length. Use the same type index $`i`$ for both so the turn limit can depend on type [A] (ADR-1002). The default pairs follow T1 through T6 in order ([Blair and Watson (1996)](C_references.md#blair1996tr), pp. 4-1, 4-2 and 4-6). They apply when neither RCS key is declared. Explicitly supplying even the same RCS set removes the default turns.

**Set the maneuver.** For `RANDOM` with `MARKOV-CT`, require $`a(n_i)\ge a_{\min}`$ for **every** listed turn limit. If the group supplies turn limits, apply the [cap](#542-markov-ct-eq-05-024) to the selected type. Expand the turns once using the member's ID, spawn and stop. Only `MARKOV-CT` uses this cap. For `WEAVE`, check the [initial speed constraint](#510-domain-and-error-rules). `NONE` supplies empty channels.

Apply target defaults and resolve the [cue range](#mdl-tgt-cue-v1) once. The maneuver, speed, type and lifetime stay fixed across attempts.

[Blair and Watson (1996)](C_references.md#blair1996tr), p. 4-1 [P], require sufficient mean RCS for 18 dB mean SNR with the highest-energy waveform. Group admission omits that test (PRM-518).

**From slant range to ground coordinates.** An explicit [arc](../../src/world/scenario/arc.cpp) and a generated target both start from slant range $`r_0>\lvert h_0-h_s\rvert`$. Compute the ground distance $`s_0`$ in meters using $`d=h_0-h_s`$. On the sphere, form the target and site radii $`R_t=R_G+h_0`$ and $`R_s=R_G+h_s`$ using the [Gaussian radius](04_coordinates_earth.md#eq-04-021) $`R_G`$.

For a group member, add face azimuth $`\alpha_{f,\rm deg}`$ and sampled bearing $`B_{0,\rm deg}`$, both in degrees, before converting to initial azimuth $`\alpha_0`$ in radians with [EQ-04-012](04_coordinates_earth.md#eq-04-012). For an arc, use the starting azimuth from the arc expansion ([CH10](10_scenarios.md)).

<a id="eq-05-063"></a>
**EQ-05-063 Ground distance and initial ground point** [D]

```math
\begin{aligned}
C&=((R_t R_t+R_s R_s)-r_0 r_0)/((2R_t)R_s),\\
s_0&=\begin{cases}
\sqrt{r_0 r_0-dd} & \text{FLAT},\\
R_G\arccos C & \text{CURVED-SPHERE},
\end{cases}\\
\alpha_0&=(\alpha_{f,\rm deg}+B_{0,\rm deg})K_{\mathrm{d2r}}\quad\text{(group member)},\\
x_0&=s_0\sin\alpha_0,\qquad y_0=s_0\cos\alpha_0 .
\end{aligned}
```

Compute the cosine $`C`$ only on the sphere. Arc expansion requires $`-1<C<1`$ (`E-CFG`, `SCN_TEMPLATE`). The [group generator](../../src/world/scenario/generator.cpp) accepts $`-1\le C\le1`$. Even a rounding excursion outside that interval stops the member with `E-CFG`, `SCN_GEN_PARAM`. Both paths form $`x_0,y_0`$ first and recover distance and azimuth from them for [placement](#eq-05-012).

For a group member, form the course in degrees as $`((\alpha_{f,\rm deg}+B_{0,\rm deg})+180)+\delta\chi`$. Subtract 360 once if the result is at least 360, add 360 if negative, then replace an exact 360 by zero. Set the flight-path angle to zero.

**Accept or redraw.** Count the initial draw as attempt 1.

1. Test [coverage](04_coordinates_earth.md#eq-04-038) at the computed spawn position with the search pulse and zero margin. If covered, require elevation at least `scenario.min_elev_deg` converted to radians. On failure redraw range, bearing and altitude ($`j=1,2,3`$, in order) and restart with the new ground point.
2. Build truth and its [coverage grid](#510-domain-and-error-rules). If the check produces no grid, report the findings and stop this member. The two explicit-target checks in [5.10](#510-domain-and-error-rules) do not apply.
3. Check separation from the targets already accepted at common grid times when both are covered. In `REDRAW` (default), a conflict discards the attempt's findings and redraws range, bearing, altitude and course offset ($`j=1,2,3,5`$, in order). Restart with those values. In `WARN`, keep the member with one `W-MINSEP` (`SCN_MINSEP`). In `OFF` (experimental), skip separation.
4. On acceptance write `origin.kind = "GROUP"`, group name, member number, attempt count and maneuver, plus `type_index` and `turn_g` when present. Write the computed spawn range, bearing and elevation as `derived.spawn_range_m`, `derived.spawn_bearing_deg` and `derived.spawn_elev_deg`. Report the cue and accepted attempt findings and retain this member for later comparisons.

If attempt 100 requires another redraw, report `E-CFG`, `SCN_REDRAW_LIMIT` and continue with the next member.

**Separation.** A conflict requires **all three** differences to be strictly below their limits at the same grid time ([CH10 EQ-10-017](10_scenarios.md#eq-10-017)).

| Absolute difference | Limit |
|---|---|
| Slant range | `scenario.minsep.range_bins` (default 2) times the waveform bin spacing |
| [Wrapped bearing difference](04_coordinates_earth.md#eq-04-011) | Larger of the two beamwidths at the targets' bearings |
| Elevation | Larger of the two beamwidths evaluated at $`E-e_b`$ for each target |

Use the [beamwidth table](06_radar_sensor_model.md#eq-06-027) selected by `MDL-SCN-MINSEP-v1` (`ONE-WAY` by default, or `TWO-WAY`) for both angles. Among conflicts choose the lowest earlier target ID and its first conflicting time. For two explicit targets, either enabled mode warns once per conflicting pair against the larger ID.

Increasing the count leaves earlier members of that group unchanged if the other group inputs and the earlier targets stay the same [D].

The [group schema](../../schemas/config.schema.toml) gives the following sampling parameters. Ranges on arrays apply per element.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `target_group.count` | — | Member count | — | `int64` | None; required | [0, 65535] | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `EXPERIMENT` |
| `target_group.spawn_us` | — | Spawn interval | µs | `array<int64>` | None; required | [0, 2251799813685247]; Length 2 | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `SCENARIO` |
| `target_group.slant_range_m` | $`r_0`$ | Initial slant range interval | m | `array<float64>` | None; required if `kind = AIRCRAFT` | (0, 200000]; Length 2 | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `SCENARIO` |
| `target_group.bearing_max_deg` | — | Bearing half-width | deg | `float64` | None; required if `kind = AIRCRAFT` | (0, 60] | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `SCENARIO` |
| `target_group.alt_m` | $`h_0`$ | Initial altitude interval | m | `array<float64>` | [790.0, 4570.0] if `kind = AIRCRAFT`; otherwise none | [0, 20000]; Length 2 | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `REFERENCE` |
| `target_group.speed_mps` | $`v_0`$ | Initial speed interval | m/s | `array<float64>` | [251.0, 457.0] if `kind = AIRCRAFT`; otherwise none | (0, 1000]; Length 2 | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `REFERENCE` |
| `target_group.course_spread_deg` | — | Course half-width | deg | `float64` | None; required if `kind = AIRCRAFT` | [0, 180] | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `SCENARIO` |
| `target_group.rcs_mean_m2` | $`\bar\sigma`$ | Fixed mean RCS | m² | `float64` | None | [1e-6, 1e4] | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `REFERENCE` |
| `target_group.rcs_set_m2` | $`\bar\sigma_i`$ | Mean RCS choices | m² | `array<float64>` | [4.0, 2.0, 1.5, 1.7, 1.2, 1.9] if `kind = AIRCRAFT` and `rcs_mean_m2` is undeclared; otherwise none | [1e-6, 1e4]; Length 1 to 64 | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `REFERENCE` |
| `target_group.turn_g_set` | $`n_i`$ | Matching turn limits | — | `array<float64>` | [3.0, 4.0, 4.0, 6.0, 7.0, 7.0] if `kind = AIRCRAFT` and neither `rcs_set_m2` nor `rcs_mean_m2` is declared; otherwise none | [1, inf); Length of `target_group.rcs_set_m2` | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `REFERENCE` |
| `target_group.maneuver` | — | Maneuver selection | — | `enum{NONE, RANDOM}` | NONE if `kind = AIRCRAFT`; otherwise none | — | [CH10 10.3.7](10_scenarios.md#1037-target-group-schema) | — | `SCENARIO` |
| `scenario.min_elev_deg` | — | Minimum spawn elevation | deg | `float64` | 0.5 | [-45, 75] | [CH10 10.2.3](10_scenarios.md#1023-run-and-scenario) | — | `REFERENCE` |

### 5.11.4 Target classes and an aircraft-group example

The group passes its `track_class` to each member (default `aircraft`). The class selects tracker settings and has no influence on the draws or their defaults [A] (ADR-0502).

For example, the group `ac` in [TV-SCN-009](#tv-scn-009) has three members. It uses a spawn interval of 0–60 s, a range of 20–100 km, bearings within ±60° and courses within ±45° of inbound. It takes the default altitude and speed intervals, explicitly lists the six default RCS values and uses `NONE` with `PD-LEVEL` at 0.9.

The first member, `ac-0` (ID 65536), spawns at 55,471,319 µs. Its range is 30,775.339 m, bearing 9.542276°, altitude 2,288.716 m, speed 435.039 m/s, course 198.331129° and mean RCS 1.5 m². Both Earth models accept it on attempt 1. The draws agree, but [EQ-05-063](#eq-05-063) gives different ground points, about (5,087.66, 30,265.47) m on `FLAT` and (5,086.75, 30,260.06) m on `CURVED-SPHERE` [D].

## 5.12 Test vectors

Use the tags in the last column to select cases in the linked files. Errors are absolute unless labeled relative. Regression limits compare results with stored values [D].

### 5.12.1 Truth grid and aircraft

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-tgt-001"></a>TV-TGT-001 | Quintic polynomial and its first two derivatives at an interior time | $`10^{-12}`$ per component in SI units, $`4\times10^{-15}`$ m for the first position component | [test_truth_grid.cpp](../../tests/unit/targets/test_truth_grid.cpp) `[TV-TGT-001]` |
| <a id="tv-tgt-002"></a>TV-TGT-002 | Six stream keys across purposes 1, 2, 3 and 9 and their first uniforms | Exact keys and bits | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[TV-TGT-002]` |
| <a id="tv-tgt-003"></a>TV-TGT-003 | Maximum Euclidean errors against a Dormand–Prince solution at 3,000 random times each for T1, T4, T5 and T6 | $`10^{-4}`$ m, $`10^{-5}`$ m/s, $`10^{-4}`$ m/s² | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-003]` |
| <a id="tv-tgt-005"></a>TV-TGT-005 | Flat turn state, position against the formula at 301 times and forced RK4 against the closed form | State components $`10^{-6}`$ m and $`10^{-6}`$ m/s. Formula $`10^{-9}`$ m. RK4 maximum between $`10^{-7}`$ and $`10^{-6}`$ m | [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[TV-TGT-005]` |
| <a id="tv-tgt-006"></a>TV-TGT-006 | Level great and small circles, 600 and 60 s. Endpoint coordinates, altitude drift and RK4 versus rotation | Endpoint and altitude $`10^{-6}`$ m. Position difference at most $`2.5\times10^{-7}`$ and $`8.7\times10^{-7}`$ m respectively | [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[TV-TGT-006]` |
| <a id="tv-tgt-007"></a>TV-TGT-007 | `RECON-FIG` ENU states for all six targets at 0, 60, 120 s and the endpoint | Per component 0.01 m, 0.001 m/s, 0.001 m/s² | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-007]` |
| <a id="tv-tgt-008"></a>TV-TGT-008 | Peak, both densities and [criteria 1–3](#537-acceptance-criteria-and-recorded-results-eq-05-023) | Regression 0.01 m/s² and 0.05 percentage points. Duration exact and peak limits as in the criteria | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-008]` |
| <a id="tv-tgt-009"></a>TV-TGT-009 | Horizontal RMS for each target against more than 1,000 figure points and [criterion 4](#537-acceptance-criteria-and-recorded-results-eq-05-023) | Regression 0.0006 km and RMS at most 0.5 km | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-009]` |
| <a id="tv-tgt-035"></a>TV-TGT-035 | Figure-coordinate conversion, [EQ-05-022](#eq-05-022) | — | Not tested in v1.0.1. |
| <a id="tv-tgt-010"></a>TV-TGT-010 | Both turn interpretations at seven load values and two illustrative ratios | $`10^{-9}`$ m/s², ratio errors below 0.0005 | [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[TV-TGT-010]` |
| <a id="tv-tgt-011"></a>TV-TGT-011 | Six unpeaked Markov turns, shifted spawn, defaults and domain checks | Exact times, directions and 28 uniforms consumed. Magnitudes relative $`10^{-12}`$, unchanged bits under time shift | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[TV-TGT-011]` |
| <a id="tv-tgt-012"></a>TV-TGT-012 | First four Singer values, then raw standard deviation and lag-400 correlation on 400,000 nodes | Times exact, values relative $`10^{-12}`$. Theory 3 m/s² and 0.05. Regression 0.01 m/s² and 0.001 | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[TV-TGT-012]` |
| <a id="tv-tgt-013"></a>TV-TGT-013 | Weave course and speed every 10 ms for 30 s, endpoint and initial acceleration magnitude | $`10^{-9}`$ rad, $`10^{-6}`$ m/s, 0.001 m per axis and $`10^{-9}`$ m/s² | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[TV-TGT-013]` |
| <a id="tv-tgt-014"></a>TV-TGT-014 | Fixed-axis velocity standard deviation from [EQ-05-026](#eq-05-026) at 60 and 180 s | 0.1 m/s | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[TV-TGT-014]` |
| <a id="grid-replay"></a>Grid replay | Interpolation operation order, restart, endpoint ownership and recomputation from checkpoints | Integer times and binary64 bits exact | [test_truth_grid.cpp](../../tests/unit/targets/test_truth_grid.cpp) `[truthgrid]` |
| <a id="preset-replay"></a>Preset replay | All nine ENU components at 12,347 µs intervals and the endpoint of each figure preset | Exact sample counts and SHA-256 digests | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[blair][bits]` |
| <a id="text-reconstruction"></a>Text reconstruction | Both peak variants, horizontal RMS with `LATERAL` and T4 course changes | 0.006 m/s², 0.006 km, 0.006° | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[blair][recon-text]` |
| <a id="t1-envelope"></a>T1 envelope | All 3,300 recorded T1 positions lie inside the [six-path envelope](#532-blair-coordinates-and-site-enu-eq-05-022) | 50 m in range and 0.05° in angle except 0.005° at the lower elevation limit | [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]` |
| <a id="singer-clipping"></a>Singer clipping | Raw sequence and clipped lateral channel | Bit comparisons | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[airrand]` |
| <a id="weave-window"></a>Weave window | Course with off-grid spawn and a 5–20 s window, acceleration at its boundaries | $`10^{-9}`$ rad and $`10^{-9}`$ m/s² at entry, exact zero acceleration 1 µs before entry and at exit | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[airrand]` |

### 5.12.3 RCS and cues

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="test-mean-rcs"></a>TST-TGT-020 | Declared mean and a three-dwell `SW0` look | Exact area in m² and identical bits across dwells | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[TST-TGT-020]` |
| <a id="tv-tgt-028"></a>TV-TGT-028 | Independent samples for SW1–SW4, sharing, SW0 and 100 reverse-order comparisons after different histories | Relative $`10^{-12}`$ for samples, exact sharing and bitwise replay | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[TV-TGT-028]` |
| <a id="tv-tgt-029"></a>TV-TGT-029 | Mean, variance and Kolmogorov–Smirnov test on 200,000 samples each of SW1 and SW3 at 1 m². SW3 cumulative distribution at the 60,001 endpoints of 60,000 equal intervals over $`[0,6]`$ | Mean 0.0112 and 0.0079 m² respectively, variance 3% relative, $`p>0.01`$. Regression $`10^{-5}`$ for moments and 0.02 for $`p`$. Distribution differences below $`10^{-15}`$ closed form and $`2\times10^{-15}`$ series | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[TV-TGT-029]` |
| <a id="tv-tgt-030"></a>TV-TGT-030 | First six OU cells, look sharing, boundary and replay after distant queries | Relative $`10^{-12}`$ for samples, exact bits for stored binary values and replay | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[TV-TGT-030]` |
| <a id="tv-tgt-031"></a>TV-TGT-031 | OU mean, variance and within-target correlations at lags 10, 50, 100 and 300, pooled over 400 targets with 3,000 cells each | 0.03 against theory, 0.00006 for regression, in m², m⁴ and dimensionless units respectively | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[TV-TGT-031]` |
| <a id="tv-tgt-032"></a>TV-TGT-032 | One cue candidate and broadside table lookup | Exact two uniform bit patterns, range and widths. Relative $`10^{-15}`$ for angles | [test_cue_sim.cpp](../../tests/unit/targets/test_cue_sim.cpp) `[TV-TGT-032]` |
| <a id="ou-exceptions"></a>OU exceptions | Look starting before spawn and per-target correlation time | Cell and sample equality | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[rcs]` |
| <a id="cue-boundaries"></a>Cue boundaries | Half-bin tie, lifetime, range equality, scan edge and horizon. First acceptable pair, final attempt and fallback | Exact time, draw counts and selected angle bits in the replay cases | [test_cue_sim.cpp](../../tests/unit/targets/test_cue_sim.cpp) `[cue]` |
| <a id="tv-scn-008"></a>TV-SCN-008 | Detection level inversion, waveform dependence, lower clamp and resolved fields | Relative $`10^{-12}`$ for the thresholds in dB and $`10^{-9}`$ for linear signal-to-noise ratio and ranges. Exact clamp | [test_cue_arc.cpp](../../tests/unit/scenario/test_cue_arc.cpp) `[scenario][tv]` |
| <a id="member-warnings"></a>Member warnings | Upper clamp and reporting of `W-CUECLAMP` and `W-NOCUE` | Exact range and warning counts | [test_rules.cpp](../../tests/unit/scenario/test_rules.cpp) `[scenario]` |
| <a id="tv-scn-009"></a>TV-SCN-009 | Sampled fields and ground points of three members on both Earth models | Exact spawn times and mean RCS, relative $`10^{-12}`$ for geometry and speed | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario][tv][TST-SCN-011]` |
| <a id="tv-scn-015"></a>TV-SCN-015 | One redraw after a failed spawn check and one after a separation conflict | Exact checked fields, conflict time and attempt counts | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario][tv][TST-SCN-011]` |

## 5.13 Requirements

Each `REQ` identifies a requirement and its `TST` identifies the verification task. The last column names the public tests that check the stated acceptance criteria.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-tgt-001"></a>REQ-TGT-001<br><a id="tst-tgt-001"></a>TST-TGT-001 | The target simulator shall return the [truth state](#eq-05-001) at any integer µs using the [lifetime rules](#513-query-api). | Exact live flags, the two checked endpoint coordinates and mean RCS in the boundary cases. ECEF round trip within $`10^{-6}`$ m, $`10^{-9}`$ m/s and $`10^{-9}`$ m/s² | [test_cue_sim.cpp](../../tests/unit/targets/test_cue_sim.cpp) `[targetsim][TST-TGT-020]` |
| <a id="req-tgt-002"></a>REQ-TGT-002<br><a id="tst-tgt-002"></a>TST-TGT-002 | Truth shall be independent of query order, count and cache size. | Zero differing component bits for 10,000 T6 queries in ascending, descending and shuffled order against draw order with a different cache size | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[REQ-TGT-002]` |
| <a id="req-tgt-003"></a>REQ-TGT-003<br><a id="tst-tgt-003"></a>TST-TGT-003 | The recorder shall sample each live target on the absolute 50,000 µs grid. | Exact per-target times and 3,300 T1 rows with position, velocity and acceleration bit-identical to `query_enu` | [test_multi_target.cpp](../../tests/unit/app/test_multi_target.cpp) `[app][multi]`, [test_closed_loop.cpp](../../tests/unit/app/test_closed_loop.cpp) `[app][loop]` |
| <a id="req-tgt-004"></a>REQ-TGT-004<br><a id="tst-tgt-004"></a>TST-TGT-004 | Numerical segments shall restart the [EQ-05-002](#eq-05-002) grid at each boundary and integrate by [EQ-05-003](#eq-05-003). | Exact µs in the two-segment restart test and the three norm bounds in [TV-TGT-003](#tv-tgt-003) | [test_truth_grid.cpp](../../tests/unit/targets/test_truth_grid.cpp) `[truthgrid]`, [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-003]` |
| <a id="req-tgt-005"></a>REQ-TGT-005<br><a id="tst-tgt-005"></a>TST-TGT-005 | Queries strictly between numerical nodes shall use [EQ-05-004](#eq-05-004) through [EQ-05-006](#eq-05-006). | [TV-TGT-001](#tv-tgt-001) within $`10^{-12}`$ per component and zero bit differences in the operation-order check | [test_truth_grid.cpp](../../tests/unit/targets/test_truth_grid.cpp) `[truthgrid]` |
| <a id="req-tgt-007"></a>REQ-TGT-007<br><a id="tst-tgt-007"></a>TST-TGT-007 | The segment motion law shall compute kinematic acceleration by [EQ-05-009](#eq-05-009). | [TV-TGT-007](#tv-tgt-007) acceleration within 0.001 m/s² per axis and [TV-TGT-006](#tv-tgt-006) altitude drift at most $`10^{-6}`$ m | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-007]`, [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[TV-TGT-006]` |
| <a id="req-tgt-008"></a>REQ-TGT-008<br><a id="tst-tgt-008"></a>TST-TGT-008 | The selected turn convention shall map $`n`$ to acceleration by [EQ-05-016](#eq-05-016). | Both variants within $`10^{-9}`$ m/s² at all seven values | [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[TV-TGT-010]` |
| <a id="req-tgt-009"></a>REQ-TGT-009<br><a id="tst-tgt-009"></a>TST-TGT-009 | Eligible segments shall use the corresponding [closed form](#525-closed-form-segments-eq-05-013-eq-05-014). | Flat turn within $`10^{-9}`$ m of [EQ-05-013](#eq-05-013). Spherical endpoints within $`10^{-6}`$ m per axis | [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[TV-TGT-005]`, `[TV-TGT-006]` |
| <a id="req-tgt-010"></a>REQ-TGT-010<br><a id="tst-tgt-010"></a>TST-TGT-010 | Scenario resolution shall [expand macros](#527-maneuver-macros-eq-05-017-eq-05-019) and write the composed channels. | T1 lateral times exact in µs and values bit-identical after normalizing signed zero in TV-SCN-006. Integrated pitch within $`10^{-15}`$ rad at 8 s and $`10^{-16}`$ rad at 40 s. Identical resolved bytes and scenario hash on reread | [test_resolver.cpp](../../tests/unit/scenario/test_resolver.cpp) `[scenario]`, [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[airseg][macro]` |
| <a id="req-tgt-011"></a>REQ-TGT-011<br><a id="tst-tgt-011"></a>TST-TGT-011 | Scenario resolution shall check [EQ-05-021](#eq-05-021) at the [specified samples](#51a4-altitude-check) and warn once per violating target. | One warning and no error for the 70 m/s² plateau, zero warnings at $`7g_0`$ or on the six figure presets | [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[airseg][checks]`, [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[targets][blair]` |
| <a id="req-tgt-012"></a>REQ-TGT-012<br><a id="tst-tgt-012"></a>TST-TGT-012 | Presets shall use the [tables in 5.3.5](#535-recon-fig-tables) with the [changes in 5.3.6](#536-experimental-recon-text-rules-eq-05-018) for `RECON-TEXT`. | All 24 figure states within [TV-TGT-007](#tv-tgt-007) limits. Text checks within 0.006 m/s², 0.006 km and 0.006° | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-007]`, `[blair][recon-text]` |
| <a id="req-tgt-013"></a>REQ-TGT-013<br><a id="tst-tgt-013"></a>TST-TGT-013 | `RECON-FIG` shall meet [criteria 1–4](#537-acceptance-criteria-and-recorded-results-eq-05-023). | All six durations exact in µs, peaks within 5% except T1's −6% table bound, horizontal RMS at most 0.5 km | [test_blair6.cpp](../../tests/unit/targets/test_blair6.cpp) `[TV-TGT-008][TV-TGT-009]` |
| <a id="req-tgt-014"></a>REQ-TGT-014<br><a id="tst-tgt-014"></a>TST-TGT-014 | Random maneuvers shall take their variates from purpose 2, target ID, index 0 in the [specified order](#mdl-tgt-airrand-v1). | [TV-TGT-011](#tv-tgt-011) exact times in µs and 28 draws. Turn magnitudes and the first four [TV-TGT-012](#tv-tgt-012) raw accelerations within $`10^{-12}`$ relative | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[TV-TGT-011]`, `[TV-TGT-012]` |
| <a id="req-tgt-015"></a>REQ-TGT-015<br><a id="tst-tgt-015"></a>TST-TGT-015 | `WEAVE` shall use [EQ-05-027](#eq-05-027) inside its active interval. | In flat level flight over 30 s, course within $`10^{-9}`$ rad and speed within $`10^{-6}`$ m/s. For a 5–20 s window, course within $`10^{-9}`$ rad and zero acceleration 1 µs before entry and at exit | [test_aircraft_rand.cpp](../../tests/unit/targets/test_aircraft_rand.cpp) `[TV-TGT-013]`, `[airrand]` |
| <a id="req-tgt-020"></a>REQ-TGT-020<br><a id="tst-tgt-020"></a>TST-TGT-020 | For each qualifying target the sensor shall use its declared mean at the first dwell start throughout the look. | All three SW0 dwell RCS values and the simultaneous start query agree bit for bit with the declared area in m² | [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[TST-TGT-020]` |
| <a id="req-tgt-021"></a>REQ-TGT-021<br><a id="tst-tgt-021"></a>TST-TGT-021 | Fluctuating independent samples shall use the [specified shape and scale](#eq-05-050). | [TV-TGT-028](#tv-tgt-028) within $`10^{-12}`$ relative, [TV-TGT-029](#tv-tgt-029) moment and distribution limits for 200,000 samples per tested law | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[TV-TGT-028]`, `[TV-TGT-029]` |
| <a id="req-tgt-022"></a>REQ-TGT-022<br><a id="tst-tgt-022"></a>TST-TGT-022 | `INDEPENDENT` shall key each fluctuating stream by target and illumination index. | Zero bit differences for 100 indices after different histories. Two targets in 50 three-dwell looks give 50 illuminations each and 100 streams | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[TV-TGT-028]`, [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-030]` |
| <a id="req-tgt-023"></a>REQ-TGT-023<br><a id="tst-tgt-023"></a>TST-TGT-023 | `OU-GRID` shall share the [EQ-05-057](#eq-05-057) cell across a look and evolve by [EQ-05-054](#eq-05-054) through [EQ-05-056](#eq-05-056). | [TV-TGT-030](#tv-tgt-030) within $`10^{-12}`$ relative and exact boundary bits. [TV-TGT-031](#tv-tgt-031) within 0.03 of theory | [test_rcs.cpp](../../tests/unit/targets/test_rcs.cpp) `[TV-TGT-030]`, `[TV-TGT-031]` |
| <a id="req-tgt-024"></a>REQ-TGT-024<br><a id="tst-tgt-024"></a>TST-TGT-024 | The cue shall use [EQ-05-060](#eq-05-060), the candidates of [EQ-05-061](#eq-05-061) and [EQ-05-062](#eq-05-062) and the [selection rule](#mdl-tgt-cue-v1). The `Cue` sent to track management shall omit the target ID. | Exact µs and range in m, [TV-TGT-032](#tv-tgt-032) angles within $`10^{-15}`$ relative and exact replay through attempt 64. Compile-time check for fields `target`, `target_id` and `tid` | [test_cue_sim.cpp](../../tests/unit/targets/test_cue_sim.cpp) `[targets][cue]` |
| <a id="req-tgt-025"></a>REQ-TGT-025<br><a id="tst-tgt-025"></a>TST-TGT-025 | The generator shall use a separate stream for each parameter and redraw only the [specified fields](#5112-aircraft-eq-05-063). | Exact spawn times in µs and relative $`10^{-12}`$ for sampled geometry in [TV-SCN-009](#tv-scn-009). Identical first eight members at counts 8 and 20 and identical serialized members 65536–65585 at counts 50 and 100. Exact redrawn fields in [TV-SCN-015](#tv-scn-015) | [test_generator.cpp](../../tests/unit/scenario/test_generator.cpp) `[scenario][tv][TST-SCN-011]`, `[scenario]` |

## 5.14 Open items

This section covered open model questions and has no public text.
