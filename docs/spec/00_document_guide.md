<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 00 Document guide

Describes PHAROS v1.1.0.

## 0.1 Purpose

The design specification defines what PHAROS computes and in what order. It gives the models, equations, parameters and event rules needed to implement the simulator.
Use this chapter to trace an identifier from the code or a run, read a parameter table or check a calculation against its source.

PHAROS compares real-time policies for scheduling observation jobs on one phased-array radar antenna.
Each job, or *look*, holds the antenna from start to finish and includes one or more transmit-and-receive intervals called *dwells*. The [radar](06_radar_sensor_model.md#mdl-rad-dwell-v1) sets one duration for all dwells in a look. It can differ between looks.
The tracker uses observations to update a *track*, its estimate of a target's position and motion.

## 0.2 Scope

The [model guide](../model_guide.md#what-is-modeled-simplified-and-not-modeled) lists the modeled effects, simplifications and omissions.

The six benchmark scenarios `SCN-BLAIR-T1` through `SCN-BLAIR-T6` each follow one target with false alarms `OFF` (PRM-620). PHAROS does not model the benchmark's standoff jammer (SOJ) or range-gate pull-off (RGPO).

## 0.2a Exclusions and deferred work

The registry lists the models, algorithms and infrastructure in PHAROS. The two entries with [status](#063-model-items-versions-and-variants) `DEFERRED`, [ALG-QRAM-v1](../../registry/alg.toml) and [INF-PERF-v1](../../registry/arc.toml), have no implementation and cannot be selected.

## 0.3 Readers and reading paths

| Starting point | Where to look |
|---|---|
| A radar model to verify | Follow [one observation](../model_guide.md#one-observation-step-by-step). The model's [registry entry](#063-model-items-versions-and-variants) lists its equations, sources, code and tests. The [validation and verification report](../validation.md#summary-of-the-checks) gives the results of the checks. |
| An identifier in the code, a run's model card (`model_card.md`) or its manifest (`manifest.json`) | Find its prefix in [0.6](#06-identifiers). |
| A configuration key | Find the key in the [key index](10_scenarios.md#1027-key-index) or the [configuration schema](../../schemas/config.schema.toml) and read its fields with [0.7](#07-parameter-tables). |
| A scheduling policy | The [policy guide](../policy_guide.md#the-model-in-scheduling-terms) explains how a policy requests observations (L1), dispatches jobs (L2) and controls admission and resources (L3). |
| A file or column of a run or campaign | The [run files](12_logs_manifest.md#1212-files-in-a-run-folder) and [campaign files](12_logs_manifest.md#1210-campaign-outputs) lead to the description of each column. |
| Two runs to compare | Start with the [first comparison](../user_guide.md#a-first-comparison-in-the-gui). |

## 0.4 Reference-document catalogue

A row without a link has no public text. Search the repository for the full identifier, though some IDs appear only as labels.
For example, the [radar registry](../../registry/rad.toml) lists the [dwell rule](06_radar_sensor_model.md#eq-06-092) and [EQ-06-012](06_radar_sensor_model.md#eq-06-012) under `MDL-RAD-DWELL-v1`, and [dwell.hpp](../../src/world/radar/dwell.hpp) cites the latter.
Numbers of sections, equations, requirements and test vectors never change. A number missing from a sequence is unused.

| ID | What to look up |
|---|---|
| [CH00](#00-document-guide) | Identifiers, table columns, units, constants, evidence and citations |
| [CH01](01_requirements.md) | Use cases, requirements and acceptance criteria |
| [CH02](02_system_architecture.md) | Components, information boundaries, plug-in host, registry and errors |
| [CH03](03_execution_semantics.md) | Event order, time, random draws, numerical methods and determinism |
| [CH04](04_coordinates_earth.md) | Coordinate frames, Earth model, line of sight and field of view |
| [CH05](05_target_models.md) | Target motion, radar cross section, fluctuations and cues |
| [CH06](06_radar_sensor_model.md) | Radar signal, antenna pattern, detection and measurements |
| [CH07](07_tracker_track_management.md) | Track initiation, filtering, association, confirmation and deletion |
| [CH08](08_resource_management.md) | Jobs, beam timeline, search load and the policy interface |
| [CH09](09_scheduling_algorithms.md) | Built-in scheduling algorithms |
| [CH10](10_scenarios.md) | Scenarios, presets, campaigns and configuration checks |
| [CH11](11_evaluation_metrics.md) | Tracking failures, accuracy, deadline misses and statistics |
| [CH12](12_logs_manifest.md) | Recorded data, manifests, model cards and result hashes |
| [CH13](13_gui.md) | GUI workspaces, controls and displays |
| [CH14](14_verification_validation.md) | Verification, validation, test vectors and decision rules |
| [CH15](15_experiment_protocol.md) | Experiment design, common settings and policy comparisons |
| APPA | Symbols, units and definitions |
| APPB | Glossary |
| [APPC](C_references.md) | Sources by citation key |
| APPD | Design decisions (ADR) |
| APPE | Deviations from sources and choices the sources leave open (PRM) |
| APPF | Publication checks |
| APPG | Plug-in development, covered by the [policy guide](../policy_guide.md) |

## 0.5 Normative wording

**Shall** marks a requirement and **shall not** a prohibition. **Should** gives a recommendation and **may** gives permission.
Definitions, equations and tables specify behavior directly. `[INFO]` marks an explanation or example.

## 0.6 Identifiers

Find the prefix in the first column. Angle brackets mark placeholders. Each `n` in `<nn>`, `<nnn>` or `<nnnn>` stands for one decimal digit. A single `<n>` can have several digits.
In [CH08 8.3](08_resource_management.md#83-beam-timeline-semantics-mdl-rrm-timeline-v1), `08` is the chapter and `8.3` the section. Code comments also use `00 0.9` for CH00 0.9.

| Form | What it names | Where to look | Example |
|---|---|---|---|
| `CH<nn>`, `APP<letter>` | Chapter or appendix | [Chapter list](#04-reference-document-catalogue) | CH08 8.3, APPC |
| `REQ-<area>-<nnn>` | Requirement | [CH01](01_requirements.md), the chapter for the [area](#061-common-rules) or a [test](#062-requirement-format) | REQ-RAD-003 |
| `TST-<area>-<nnn>` | Test identifier | The test index of the chapter for the [area](#061-common-rules) ([list](14_verification_validation.md#1410-test-definitions)) or [test tags](../validation.md#finding-a-test) on one or more tests | TST-RAD-004 |
| `TV-<area>-<nnn>` | Test vector with inputs and expected results | Look for a file in [tests/vectors](../../tests/vectors/README.md) or search the tests for the ID in a name or [tag](../validation.md#finding-a-test). | TV-EXE-007 (file), TV-RAD-006 (tag) |
| `MDL-<area>-<name>-v<k>` | Model | [Registry entry](#063-model-items-versions-and-variants) | MDL-RAD-DWELL-v1 |
| `ALG-<name>-v<k>` | Scheduling algorithm | [Algorithm registry](../../registry/alg.toml), [CH09](09_scheduling_algorithms.md) or the extension's README | ALG-EDF-v1 |
| `INF-<name>-v<k>` | Infrastructure item | [Registry lookup](#061-common-rules) | [INF-CONST-v1](#08a-inf-const-v1-physical-constants) |
| `<item_id>:<variant>` | One choice within an item | Variant records (`[[entry.variant]]`) in the [registry entry](#063-model-items-versions-and-variants) | MDL-RAD-LINK-v1:EXACT |
| `EQ-<chapter>-<nnn>` | Equation | [Chapter or appendix in the ID](#064-equation-numbers) | EQ-06-012 |
| `<section>.<key>` | Parameter, possibly nested | [Parameter tables](#07-parameter-tables) and configuration schema | `radar.dwell_time_us` |
| `SCN-<name>` | Scenario | [CH10](10_scenarios.md) or `meta.id` in the [scenario file](../../scenarios/scn_blair_t1.toml) | SCN-BLAIR-T1 |
| `EXP-<name>` | Experiment or associated campaign | [CH15](15_experiment_protocol.md) or `campaign.id` in the [campaign file](../../campaigns/exp_alg_ladder_paper.toml) | EXP-ALG-LADDER-PAPER |
| `H-<exp>-<n>` | Comparison within an experiment | [CH15](15_experiment_protocol.md#1537a-reduced-paper-campaigns) or the comparison label `pair.hypothesis` in a [campaign](../../campaigns/exp_alg_ladder_paper.toml) | H-ALG-102 |
| `UC-<nn>` | Use case | [CH01](01_requirements.md#12-use-cases-ucs) | UC-01 |
| `ADR-<nnnn>` | Design decision | APPD | ADR-0081 |
| `PRM-<nnn>` | Deviation from a source or a choice it leaves open | APPE or the [registry entry](#063-model-items-versions-and-variants) | PRM-604 |
| `EXT:<label>` | Decision local to an extension | Plug-in README | `EXT:rule` |
| `E-<category>`, `W-<category>` | Error or warning class | [CH02](02_system_architecture.md#24b-error-handling) and [messages](../user_guide.md#messages-and-troubleshooting) | `E-CFG`, `W-CFGUNKNOWN` |
| Record token | Event, status or rule in a record | [CH02](02_system_architecture.md#24b-error-handling) or [CH12](12_logs_manifest.md). The run's `README.txt` explains the events. | `CFG_WARNING` |

### 0.6.1 Common rules

**Area codes**

| Code | Area | Code | Area |
|---|---|---|---|
| `DOC` | Document conventions | `SYS` | System requirements |
| `ARC` | Architecture | `EXE` | Execution |
| `GEO` | Geometry and Earth | `TGT` | Targets |
| `RAD` | Radar sensor | `TRK` | Tracker and track management |
| `RRM` | Radar resource management | `PLN` | Planning models |
| `ALG` | Scheduling algorithms | `SCN` | Scenarios and campaigns |
| `EVL` | Evaluation | `LOG` | Logs and manifests |
| `GUI` | User interface | `VV` | Verification and validation |
| `EXP` | Experiments | `PUB` | Publication |

For a model, use the lowercase area code as the registry file name. For example, `MDL-RAD-DWELL-v1` is in [rad.toml](../../registry/rad.toml). All `ALG` items are in [alg.toml](../../registry/alg.toml).
An `INF` ID has no area code, so search the `registry` folder for it. For example, `INF-CONST-v1` belongs to `DOC` in [doc.toml](../../registry/doc.toml).

### 0.6.1a Format checks

Use these forms to write identifiers or check them in a program. The regular expressions match the entire string and use case-sensitive ASCII letters.

| Part or field | Accepted form |
|---|---|
| Chapter or appendix | `CH00` through `CH15` or `APPA` through `APPG` |
| `<name>` in a model, algorithm, infrastructure or scenario ID | `[A-Z0-9]+(-[A-Z0-9]+)*` |
| Item version `<k>` after lowercase `-v` | `[1-9][0-9]{0,17}`. The entry's `version` field must equal `<k>`. |
| Variant | `[A-Z][A-Z0-9]*(-[A-Z0-9]+)*` |
| `TV` and `TST` IDs | Prefix, [area code](#061-common-rules) and three digits, separated by hyphens |
| `ADR` and `PRM` IDs | `ADR-` and four digits or `PRM-` and three digits |
| Equation ID | `EQ-`, two digits or one letter `A` through `F`, a hyphen and three digits |
| Parameter key after [class substitution](#07-parameter-tables) | `[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*)+`, as in `radar.dwell_time_us` |
| [Model selector](#063-model-items-versions-and-variants) | `models.` followed by the item ID in its original case, as in `models.MDL-RAD-LINK-v1` |
| Record token | `[A-Z][A-Z0-9]*(_[A-Z0-9]+)*`. Variant names such as `BLAIR-OR` keep their hyphens. |
| Error or warning category after `E-` or `W-` | `[A-Z][A-Z0-9]*` |
| Extension decision label after `EXT:` | `[A-Za-z0-9_-]{1,32}` |
| Comparison ID | `H-[A-Z0-9-]+-[0-9]+`. In `H-ALG-102`, `ALG` is the experiment and `102` the comparison. |
| Campaign ID `campaign.id` | `[A-Za-z0-9][A-Za-z0-9-]{0,63}`, as in `LOAD-LADDER`. No prefix is required. |
| Campaign comparison label `pair.hypothesis` | `[A-Za-z0-9][A-Za-z0-9_.:+-]{0,63}` |
| File version `meta.format_version` | Two decimal integers separated by a dot, without leading zeros. Scenario, preset and campaign files require `"1.0"`. |

The [registry parser](../../src/core/registry/ids.cpp) checks the forms used in registry entries.
An en dash marks an inclusive range, as in ADR-0131–ADR-0138.

### 0.6.2 Requirement format

Each chapter lists its requirements in tables. The sentence with "shall" is the obligation, **Acceptance** states the condition to check, and **Test** names the public test that checks it by file and tag. "Not tested in the public suite." means that no public test checks the condition.

For example, the [timing test](../../tests/unit/radar/test_link_waveform.cpp) carries both [`REQ-RAD-003`](06_radar_sensor_model.md#req-rad-003) and `TST-RAD-004`. For dwell counts $k$ from 1 to 5, it checks that [`look_end_us`](../../src/world/radar/dwell.cpp) adds $k \times 1000$ µs to the first dwell start.

### 0.6.3 Model items, versions, and variants

An **item** is a model, scheduling algorithm or infrastructure component. Its ID includes a version number starting at 1. A **variant** is one choice of behavior within that version. A run selects one variant per item it uses, even when parameters vary by target.

The registry connects each item to its chapter, code, parameters and tests. Here is how to read `MDL-RAD-DWELL-v1` in the [radar registry](../../registry/rad.toml).

| Fields in the entry | What they tell you |
|---|---|
| `chapter = "CH06"`, `role = "WORLD"`, `result_impact = "RESULT"` | CH06 defines the radar model for dwell timing, which can affect the result. |
| `status = "ACTIVE"`, `used_if = "always"` | The item is available and every run uses it. |
| `default_variant = "BY-RANGE"` | The default uses predicted slant range. Select `MDL-RAD-DWELL-v1 = "BLAIR"` in `[models]` for a fixed length. Both variants are `STANDARD`. |
| `equations`, `code` | [dwell_rule.hpp](../../src/core/dwell_rule.hpp) implements [EQ-06-092](06_radar_sensor_model.md#eq-06-092) for the duration per dwell. [dwell.cpp](../../src/world/radar/dwell.cpp) implements EQ-06-012 for the look end time. |
| `validation.tv`, `validation.tst` | [TV-RAD-006](../../tests/unit/radar/test_link_waveform.cpp) checks timing within a look. TST-RAD-004 tags several tests, including the [duration test](#062-requirement-format). |
| `basis = "DESIGN"`, `deviation = ["PRM-604"]` | [Blair and Watson (1996)](C_references.md#blair1996tr) use a fixed 1 ms interval. Selecting the duration from range is a [design choice](#010-evidence-tags-and-evidence-types) of PHAROS. [CH06](06_radar_sensor_model.md#mdl-rad-dwell-v1) explains it and PRM-604. |

Every entry also states its domain of validity (`domain`), numerical methods (`numeric`), random draws (`rng`) and approximations (`approx`).

**Deviations in a run.** The model card lists under **Deviations** what `deviation` holds in the registry entry of each item, including deviations of variants that the run does not use. The [run manifest](../../schemas/manifest.schema.json) keeps the same list in `models[].deviations`.

Use the following fields to determine whether and how a run uses an item.

| Question | Field | How to read it |
|---|---|---|
| What does the item do? | `role` | `WORLD` generates simulated target states (*truth*) or sensor outputs. `CONTROL` manages tracks and jobs. `PLAN` estimates quantities for control decisions. `EVAL` scores the run against truth. `INF` supplies shared services such as timing, coordinate frames and logging. A model (`MDL`) can have this role. |
| Can it change a result? | `result_impact` | `RESULT` can affect the run's result hash or campaign statistics. `ORACLE` supplies a test reference. `NONE` covers work such as display or log formatting that leaves the result unchanged. |
| Is the item available? | `status` | Only `ACTIVE` items can be selected. `DEFERRED` and `DEPRECATED` are unavailable. |
| Is the variant available? | `implemented` | `true` means this build includes the variant's code. |
| Which variant applies if I omit the choice? | `default_variant` | PHAROS uses the named variant. |
| When does the item apply? | `used_if` | Only active items have this condition. For example, `always` applies to every run and `plugin ALG-DM-v1` requires that plug-in. |
| Can the variant mark a run [exploratory](../user_guide.md#what-a-change-does-to-the-standing-of-a-run)? | `class` | `STANDARD` adds no reason. `VALIDATION` and `EXPERIMENTAL` follow [0.7](#07-parameter-tables). A default variant can be experimental, as in `ALG-MWMR-v1:DOC`. |

**Selecting a variant.** In `[models]`, give the item ID and variant name, as in `MDL-RRM-SEARCH-v1 = "NONE"`. The item must be active. Naming its only variant is valid and adds no entry to the resolved `[models]` table. PHAROS rejects a variant without code, such as `MDL-RRM-TIMELINE-v1:PLANNED`, with `CFG_MODEL_ID`.

**Items in a run.** A run uses an active item when its `used_if` condition holds. Test references (`ORACLE`) are always excluded. The manifest's `models` array lists the items used.

For a parameter, a `class` string applies to the whole key. A `class` table assigns classes to individual enumeration values. Unlisted values are `STANDARD`.

**Extensions.** The prefix `ALG-EXT-` identifies an extension plug-in. Its registry entry can give `EXT` as the chapter and a local label such as `EXT:rule` as its decision.

### 0.6.4 Equation numbers

In [EQ-06-012](06_radar_sensor_model.md#eq-06-012), `06` points to CH06 and `012` identifies the equation there. It gives the look end time as the first dwell start plus $k t_{d,J}$, where $k$ is the dwell count and $t_{d,J}$ is the duration of each dwell in job $J$. A number next to a citation, such as `eq. (2.8)`, belongs to the cited work.

### 0.6.5 Normative sources

| What you need | Where it is defined |
|---|---|
| Model equations, procedures and assumptions | The chapter named in the registry entry's `chapter` field. For an extension, use the plug-in's README, as in [ALG-EXT-CLASSFP-v1](../../src/plugins/ext_classfp/README.md). |
| Item IDs, versions, variants, conditions, evidence and parameter declarations | The area files `registry/<area>.toml`, with lowercase file names |
| Structural keys such as `meta.id`, `target.kind`, `target_group.track_class` and `campaign.id` | [structure.toml](../../schemas/structure.toml) |
| Configuration keys, including model selectors | [config.schema.toml](../../schemas/config.schema.toml), derived from the registry and structure declarations |
| Run and campaign manifest fields | [Run schema](../../schemas/manifest.schema.json) and [campaign schema](../../schemas/campaign_manifest.schema.json) |
| Columns of the record CSV files | `schemas/<record>.schema.toml`, as in [looks.schema.toml](../../schemas/looks.schema.toml) |

The executable contains the registry and configuration schema as they were at build time. Rebuild it after editing them.

`pharos.exe --version` reports the release (`tool.code.tag`, or `tool.code.commit` for an untagged revision), the specification (`tool.spec_version`, default `1.0.0`) and the plug-in interface (`plugin_api`, `1.1`).

## 0.7 Parameter tables

A parameter's **layer** tells you what you are changing. The layer and the **class** of the key or value together determine whether a change can mark a run exploratory.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.dwell_time_us` | $t_{\min}$ | Shortest dwell, or fixed length for `BLAIR` | µs | `int64` | 1000 | [1, 1000000] | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 6-1 | [P] | `REFERENCE` |

**Read across the row.** The key names the setting in the configuration and the symbol names it in equations. The default shortest dwell is 1000 µs (1 ms). The schema permits 1 to 1,000,000 µs. The [receive window](04_coordinates_earth.md#452-range-window) also has to fit a full echo, so waveform 8 requires at least 188 µs.

With the default [range rule](06_radar_sensor_model.md#eq-06-092) and zero switching time, a two-dwell job holds the antenna for 2000 µs at a predicted range of 100 km and 3000 µs at 150 km.

**Source** gives the [citation or design decision](#011-citations) behind the setting. The [evidence tag](#010-evidence-tags-and-evidence-types) [P] means the primary source gives the value directly.
For a registry parameter, **Unit**, **Type**, **Default**, **Allowed range**, **Tag** and **Layer** come from the [declaration](../../registry/rad.toml).

**Which settings does a layer cover?**

| Layer | What it describes | Example |
|---|---|---|
| `EXPERIMENT` | Study variables | Track weight and dwells per look |
| `SCENARIO` | Target motion and geometry | `target.arc.alt_m` |
| `REFERENCE` | A reference model setting | `radar.dwell_time_us` |
| `USER-PREFERENCE` | Recording preferences | `logging.level` |
| `FILE-FORMAT` | File structure and identifiers | `meta.id` |

In a cell such as `REFERENCE · experimental`, the qualifier marks a key with `class = "EXPERIMENTAL"`. `INTERNAL` identifies constants in the implementation, such as the [physical constants](#08a-inf-const-v1-physical-constants).

**How do I find a key?**

Find the key in the [configuration schema](../../schemas/config.schema.toml). Constants, keys for other files (`session.` for GUI sessions, `edfcal.` for calibration) and placeholders such as `alg.<s>.<key>` have no literal entry.

A *track class* groups tracks that share settings. Substitute its name for `<class>` in a registry key or `*` in the corresponding schema path.
For example, `track_class.<class>.dwells` in the registry and `track_class.*.dwells` in the schema become `track_class.aircraft.dwells` for `aircraft`. Class names match `[a-z][a-z0-9_]{0,31}`. The same substitution applies to `alg.edf.<class>.period_us`.

To form `<s>` in a plug-in key, drop `ALG-` and the version suffix from the algorithm ID, lowercase the name and replace hyphens with underscores. For `ALG-EXT-DEMO-v1`, use `alg.ext_demo.` as the prefix.

`scope` identifies the object the key belongs to. `files` lists the places that accept it. For example, the shortest dwell setting is global and can come from a scenario, a preset, a campaign override or the command line.

Open `config.resolved.toml` for the complete configuration a run used. The model card lists selected parameters. An asterisk (`*`) means PHAROS detected a change from the default.

**When does a key apply?**

Settings of a track class apply only if a target or target group uses the class. Then follow these steps.

1. If the schema gives a condition (`used_if`), it must hold. Otherwise, at least one of the items listed under `item` must be in use.
2. Check the allowed `variants` against the selected variant of the first item (`item[0]`), which defines the key. `["*"]` means all variants.
3. Read **Default** and any condition next to it. A required value must be present after the inputs are combined. For example, `search.frame_us` applies only to `SCHEDULED` search and is required there.

PHAROS omits an inactive key and warns with `CFG_INACTIVE_KEY` if you set it explicitly.

Read conditions in the schema with `and` taking precedence over `or`.

| Default cell or field | How to read it |
|---|---|
| Value | Fills an omitted setting. An explicit value takes precedence. |
| `None` | No default in the declaration. The setting is optional. |
| `None; required` | No default. Supply a value when the key applies. |
| `required_if` | A condition makes the value mandatory. For example, supply `cue.beam_spacing_rad` when `cue.beam_spacing_mode = "DECLARED"`. |
| `default_if` | The first matching condition supplies the value. Otherwise the unconditional default applies if present. |
| `class_values` | A listed track class has its own range and default. Other classes use the key's range and default. A class that inherits from `aircraft` must also stay within the range of `aircraft`. If there is no default, the class must inherit or declare a value. |

An optional setting can have a fallback in the code. For example, `policy.admission_defer_max_us` has no configuration default. When you omit it, PHAROS limits admission deferral to 1,000,000 µs.

**What values fit?**

| Type | Accepted value |
|---|---|
| `int64` | Signed 64-bit integer. PHAROS rejects `1.0`. |
| `float64` | Finite floating-point value or an integer from $-2^{53}$ through $2^{53}$ |
| `bool`, `string` | Boolean, text |
| `enum{...}` | One of the listed strings, such as `"ZERO-FILL"` |
| `array<T>` | List of values of type `T`. In `array<any>` the elements can have any type. |
| `table` | Named fields |
| `breakpoints` | List of `[t_us, value]` pairs |
| `macro-list`, `turn-list`, `set-list` | List of trajectory instructions, turns or setting overrides, respectively |

In **Allowed range**, a square bracket includes the endpoint and a parenthesis excludes it. For example, `(0, 100]` permits 100 but excludes 0. A single number fixes the value, braces list permitted values and `-inf` or `inf` leaves an end open. PHAROS rejects out-of-range values. A length limit or text pattern can also apply.

**When does a setting make a run exploratory?**

An exploratory run can still finish and be scored. The manifest lists the reasons under `flags.exploratory_reasons`. [CH12](12_logs_manifest.md) and the [user guide](../user_guide.md#what-a-change-does-to-the-standing-of-a-run) cover the full list.

| Choice in use | Reason |
|---|---|
| `VALIDATION` variant or enumeration value | `VALIDATION_VARIANT` unless the scenario purpose (`meta.purpose`) is `VALIDATION` or `TEST` |
| `EXPERIMENTAL` variant or enumeration value | `EXPERIMENTAL_VARIANT` for any purpose |
| Key with `class = "EXPERIMENTAL"` | `EXPERIMENTAL_VARIANT` when the value differs from its applicable default or is present without one |
| `BLAIR-PRESET` target with `MDL-GEO-EARTH-v1 = "CURVED-SPHERE"` | `EXPERIMENTAL_VARIANT` for any purpose |
| Changed `REFERENCE` parameter | `REFERENCE_CHANGED` if the value differs from its applicable default, with the exceptions below |

A validation or experimental **variant or enumeration value** never adds `REFERENCE_CHANGED`. For example, `tracker.imm.mixing = "ZERO-FILL"` adds only `VALIDATION_VARIANT` in an experiment and no reason in a `VALIDATION` or `TEST` scenario.

A change to an experimental **key** can add two reasons. Setting `evaluation.acc.maneuver_hold_us` to `5` changes its reference default of `0` and adds both `EXPERIMENTAL_VARIANT` and `REFERENCE_CHANGED`.

## 0.8 Units and numeric notation

A key's suffix usually indicates its unit, as in `radar.dwell_time_us`. Use the **Unit** column to confirm it. A dash (`-` in the registry, — in a table) means no unit. Comma-separated units follow the component order. For example, `us,mps2` pairs a time in microseconds with an acceleration in m/s².

| Suffixes in keys and test vectors | Units in the same order |
|---|---|
| `_us`, `_s` | µs, s |
| `_m`, `_km`, `_m2` | m, km, m² |
| `_mps`, `_mps2`, `_mps3` | m/s, m/s², m/s³ |
| `_rad`, `_deg`, `_radps` | rad, degrees, rad/s |
| `_prad`, `_perm`, `_per_s` | rad⁻¹, m⁻¹, s⁻¹ |
| `_m3ps2`, `_m2ps4`, `_rad2ps2` | m³/s², m²/s⁴, rad²/s² |
| `_hz`, `_j`, `_w`, `_k`, `_jpk` | Hz, J, W, K, J/K |
| `_kgpm2`, `_bytes` | kg/m², bytes |
| `_db`, `_dbsm` | dB, dB relative to 1 m² |

Use the longest matching suffix that leaves at least one character before it. In `track_mgmt.delete.count_k`, `_k` is part of a count's name. `_lin` marks a linear scale, as in the unitless `radar.gain_lin`.

The signal-to-noise ratio (SNR) is a power ratio. A power ratio $p$ is $10\log_{10}p$ dB and an amplitude ratio of magnitude $a$ is $20\log_{10}a$ dB. A loss of $L$ dB multiplies power by $10^{-L/10}$.

### 0.8a INF-CONST-v1: Physical constants

[INF-CONST-v1](../../registry/doc.toml) has role `INF`, status `ACTIVE`, result impact `RESULT` and basis `SOURCE`. It applies to every run. With `STANDARD` as its only variant, it needs no entry in `[models]`.
The table gives the 64-bit floating-point (binary64) values in [constants.hpp](../../src/core/constants.hpp). For the C++ name, replace `const.` with `sim::constants::` and each remaining dot with `::`.

| Constant | Symbol | Meaning | Unit | Value | Source |
|---|---|---|---|---|---|
| `const.c_mps` | $c$ | Speed of light in vacuum | m/s | `299792458.0` | [BIPM (2019)](C_references.md#bipm-si-2019), sec. 2.2, table 1 [P] |
| `const.g0_mps2` | $g_0$ | Standard gravity | m/s² | `9.80665` | [Thompson and Taylor (2008)](C_references.md#nist-sp811), app. B.8 [P] |
| `const.wgs84.a_m` | $a$ | WGS 84 semimajor axis | m | `6378137.0` | [NIMA (2000)](C_references.md#nima2000wgs84), table 3.1 [P] |
| `const.wgs84.inv_f` | $1/f$ | WGS 84 inverse flattening | — | `298.257223563` | [NIMA (2000)](C_references.md#nima2000wgs84), table 3.1 [P] |

`[INFO]` **Range example.** PHAROS uses $c$ from the table for the [receive window](../../src/core/geo/coverage.cpp). It keeps the benchmark's tabulated [range bin widths](../../src/world/radar/waveform.cpp), which correspond to $3 \times 10^8$ m/s (PRM-603).
For waveform 8 the pulse duration $\tau_e$ is 93.6 µs. With the default shortest dwell length $t_d$ of 1000 µs, the window extends from $c\tau_e/2 \approx 14{,}030.3$ m to $c(t_d-\tau_e)/2 \approx 135{,}865.9$ m. The full dwell corresponds to $ct_d/2 \approx 149{,}896.2$ m [D].

The [constants tests](../../tests/unit/base/test_constants.cpp) tagged `[base][const]` compare all four values bit for bit and check the three distances to within 0.05 m.
The registry lists TST-GEO-002 for this item. It checks a [coordinate conversion](../../tests/unit/geo/test_frames.cpp) that uses both WGS 84 values, $a$ and $1/f$ (TV-GEO-001).

## 0.9 Time and coordinate conventions

**Time.** PHAROS stores time since run start as a signed 64-bit count of microseconds (`Time`). Valid times lie in $[0,2^{62})$ µs. In an optional job time field, `kNoTime` (−1) means no time is set.

For [time arithmetic](../../src/core/time.hpp), both addends and their sum must lie in that range. Each multiplication factor must lie in $[0,2^{31})$. `time_add` and `time_mul` return −1 for an invalid sum, product or operand. On that return value, the [wrappers](../../src/core/errors.hpp) `time_add_or_abort` and `time_mul_or_abort` stop the run with `E-RES` and rule `TIME_OVERFLOW`.

Use the [time conversions](../../include/pharos/types.hpp) at the boundary between the timeline and physical calculations. For example, `target.rcs.tau_c_s` is a correlation time in floating-point seconds.

| Conversion | Rule |
|---|---|
| `sim::to_seconds(t_us)` | Convert the integer to binary64 and divide once by `1e6`. |
| `sim::to_us(x_s)` | Compute `y = x_s * 1e6` in binary64. For $-0.5 < y < 2^{62}$, return `ok = true` and `std::llround(y)`, rounding halfway cases away from zero. Otherwise, including for a nonfinite input, return `ok = false` and `t_us = -1`. |

For integer inputs from 1 through 5,000,000 µs, multiplying by `1e-6` instead of dividing by `1e6` changes the rounding in 1,452,029 cases [D] ([time tests](../../tests/unit/base/test_time.cpp)).
Converting a time to seconds and back returns the same integer up to $2^{51}-1$ µs (about 71 years). A larger time can come back one microsecond later.

**Coordinates.** The [geometry types](../../include/pharos/geo_types.hpp) use meters and radians. [CH04](04_coordinates_earth.md) defines the transformations.

| Name | How to read a position or direction |
|---|---|
| `LLA` | Geodetic latitude, longitude and height above the WGS 84 ellipsoid. |
| `ECEF` | Earth-centered, Earth-fixed Cartesian coordinates. |
| `ENU` | East, north and up at the radar site. Truth records give position in m, velocity in m/s and acceleration in m/s². The track state gives position followed by velocity. The GUI plan view shows north up and east to the right. |
| `BE` | Bearing and elevation. `Rbe` puts slant range first. Elevation is positive above the site horizontal and lies in $[-\pi/2,\pi/2]$. |
| `FACE`, `UV` | The face axes point right, along the face normal and up the face. Dividing those components by slant range gives $(u,w,v)$. The `Uvw` structure stores $(u,v,w)$. |

For a slant range of at least 1 m, PHAROS converts ENU coordinates $(x,y,z)$ to range, bearing and elevation. Azimuth increases from north toward east. Use `atan2(x, y)`, taking azimuth as zero when $x^2+y^2=0$. Bearing is the azimuth minus the face-normal azimuth, wrapped to $(-\pi,\pi]$. Use `std::remainder` with divisor $2\pi$ and map $-\pi$ to $\pi$.

## 0.10 Evidence tags and evidence types

Evidence tags tell you what supports a statement or value. The letters in brackets have the same meaning in the specification and in the registry fields `tag` and `tags`.

| Tag | Meaning |
|---|---|
| [P] | Direct support from a primary source |
| [S] | Support from a secondary source, such as another work's account of the original |
| [B] | Attribution of a method or concept only, with no support for a value |
| [A] | Design assumption, with its reason alongside |
| [D] | Derived, calculated or checked by a public test |
| `U` | Unverified (registry only) |

A plus sign joins the parts of mixed evidence. For [MDL-RAD-LINK-v1:EXACT](../../registry/rad.toml), [P] + [D] means the benchmark supplies the reference inputs and PHAROS calculates the radar equation constant (EQ-06-006).

The registry lists the parts in `tags = ["P", "D"]`. The single `tag` gives the weakest part, here `D`. From weakest to strongest the order is `U`, `B`, `A`, `D`, `S`, `P`.
No parameter default rests on `U` or `B` alone.

**What does `basis` describe?** It summarizes how the default variant's equations and values relate to their sources. For mixed evidence, read the first applicable row from the top.

| `basis` | What PHAROS uses |
|---|---|
| `DESIGN` | A rule or value the source leaves open |
| `CORRECTED` | A correction to an inconsistency or error in the source |
| `DERIVED` | A result derived from the source |
| `SOURCE` | The source rule or value as given |

A tie rule alone does not change the basis. For example, `MDL-RRM-DISPATCH-v1` has basis `SOURCE` and records its tie decision separately. Selecting another variant also leaves the item's `basis` unchanged.

## 0.11 Citations

A chapter cites a work by author and year. A locator identifies the part of the work. For example, [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1 refers to page 2-1 of the benchmark report.

The registry writes `blair1996tr, p. 2-1`. To find the work from a registry entry, model card or manifest, look up the key at the start of the citation in [appendix C](C_references.md). Each key is also the entry's link anchor.

| Where the label occurs | How to read it |
|---|---|
| Entry `citations` | Each string contains one or more citations. Each citation is a key alone or a key followed by a comma, a space and a locator. |
| Variant or parameter `source` | Each element can be a citation or an ADR. Only extensions also accept `EXT:<label>`. |
| Manifest `models[].citations` and model card **Source** | These give the entry's citations. Check the registry for the source of a particular variant or parameter. |

Within one string the separator is a semicolon followed by one space (`"; "`). For example, `blair1996tr, p. 2-1; vankeuk1993phased, p. 191` cites two works.

A key matches `[a-z][a-z0-9]*([-.][a-z0-9]+)*`. A locator must contain at least one character and cannot contain `;` or `]`. Further commas belong to the locator, as in `sec. 2.2, tab. 1`.
Common labels are `p.` for page, `sec.` for section, `eq.` for equation, `tab.` for table, `fig.` for figure and `app.` for appendix.

## 0.12 Document versions and change control

[Section 0.6.5](#065-normative-sources) explains the version numbers, and the editorial change procedure has no public text.

## 0.13 Language policy

The writing and translation rules have no public text.

## 0.14 Publication policy

The publication review procedure has no public text.

## 0.15 Author identity and nonpublic work

The rules for attribution and handling nonpublic material have no public text.

## 0.16 Licenses

The [license summary](../../README.md#license) covers the code, data, documentation and third-party components.

## 0.17 Example notation

For worked examples of the notation, read the [registry entry in 0.6.3](#063-model-items-versions-and-variants) and the [parameter row in 0.7](#07-parameter-tables).
